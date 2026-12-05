/* Brush and shape policy converted from Kauai pixel_canvas.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/pixel_paint.h"
#include "mm/font_paint.h"
#include "mm/wide.h"
#include <stdlib.h>
#include <string.h>

#define RGB_BITS 0xffffffUL
#define WORD_BITS ((MMU32)0xffffffffUL)

static const MMPixelMono default_mono = {RGB_BITS, 0, 0, 0, 1};

int mm_pixel_logical_colour_mode(MMU32 colour)
{
    if (colour == MM_PIXEL_LOGICAL_CLEAR)
        return MM_PIXEL_CLEAR;
    return colour == MM_PIXEL_LOGICAL_INVERT ? MM_PIXEL_INVERT : MM_PIXEL_COLOR;
}

int mm_pixel_resolve_logical_ink(MMU32 colour, const unsigned char *palette, MMI32 count, MMPixelColorInk *ink)
{
    MMPixelColorInk resolved;

    resolved.rgb = 0;
    resolved.mode = mm_pixel_logical_colour_mode(colour);
    if (resolved.mode == MM_PIXEL_COLOR)
    {
        if ((colour >> 24) == MM_PIXEL_LOGICAL_INDEX_TAG)
        {
            const MMI32 index = (MMI32)(colour & 255U);
            if (!palette || index >= count)
                return 0;
            resolved.rgb = mm_pixel_rgb(palette + 4 * index);
        }
        else
            resolved.rgb = colour & RGB_BITS;
    }
    *ink = resolved;
    return 1;
}

int mm_pixel_resolve_logical_brush(const MMPixelLogicalBrush *brush, const unsigned char *palette, MMI32 colours,
                                   MMPixelColorBrush *out)
{
    MMPixelColorBrush resolved = {{0, MM_PIXEL_COLOR}, {0, MM_PIXEL_COLOR}, {0}};
    if (!mm_pixel_resolve_logical_ink(brush->foreground, palette, colours, &resolved.foreground))
        return 0;
    if (brush->pattern)
    {
        if (!mm_pixel_resolve_logical_ink(brush->background, palette, colours, &resolved.background))
            return 0;
        memcpy(resolved.pattern, brush->pattern, sizeof(resolved.pattern));
    }
    else
        memset(resolved.pattern, 255, sizeof(resolved.pattern));
    *out = resolved;
    return 1;
}

static MMPixelInk ink(MMU32 and_mask, MMU32 xor_mask)
{
    MMPixelInk result;
    result.and_mask = and_mask;
    result.xor_mask = xor_mask;
    return result;
}

static MMPixelInk rgb_ink(const MMPixelColorInk *colour)
{
    if (colour->mode == MM_PIXEL_CLEAR)
        return ink(WORD_BITS, 0);
    if (colour->mode == MM_PIXEL_INVERT)
        return ink(WORD_BITS, RGB_BITS);
    return ink(0, colour->rgb & RGB_BITS);
}

void mm_pixel_resolve_rgb(const MMPixelColorBrush *source, MMPixelBrush *result)
{
    result->foreground = rgb_ink(&source->foreground);
    result->background = rgb_ink(&source->background);
    memcpy(result->pattern, source->pattern, sizeof(result->pattern));
}

static void solid_pattern(MMPixelBrush *brush)
{
    brush->foreground = brush->background = ink(0, 0);
    memset(brush->pattern, 255, sizeof(brush->pattern));
}

static void pattern_extremes(const unsigned char *pattern, int *all_fore, int *all_back)
{
    unsigned i;
    *all_fore = *all_back = 1;
    for (i = 0; i < 8; ++i)
    {
        *all_fore &= pattern[i] == 255;
        *all_back &= pattern[i] == 0;
    }
}

MMPixelMono mm_pixel_mono_brush(MMPixelMonoBrushCache *cache, MMU32 background, MMU32 foreground, MMU32 alternate,
                                const unsigned char *pattern)
{
    MMPixelMono state = default_mono;
    const int equal = foreground == alternate;
    int solid = 1;

    if (cache)
    {
        if (pattern && !equal)
        {
            int all_back;
            pattern_extremes(pattern, &solid, &all_back);
            if (all_back)
            {
                foreground = alternate;
                solid = 1;
            }
        }
        if (!solid || foreground == MM_PIXEL_LOGICAL_INVERT)
            cache->valid = 0;
        else if (foreground != MM_PIXEL_LOGICAL_CLEAR)
        {
            if (!cache->valid || cache->colour != foreground)
            {
                cache->colour = foreground;
                cache->background = background;
                cache->valid = 1;
            }
            background = cache->background;
        }
    }
    state.background_rgb = ((background & 255U) << 16) | (background & 0xff00U) | ((background >> 16) & 255U);
    state.background_reference = (unsigned char)(background >> 24);
    state.collapse_equal_colours = pattern && equal;
    return state;
}

int mm_pixel_normalize_brush(MMPixelColorBrush *brush)
{
    const int same = brush->foreground.mode == brush->background.mode &&
                     (brush->foreground.mode != MM_PIXEL_COLOR || brush->foreground.rgb == brush->background.rgb);
    int all_fore, all_back;
    unsigned i;
    pattern_extremes(brush->pattern, &all_fore, &all_back);
    if (all_fore || same)
        return 0;
    if (all_back)
    {
        brush->foreground = brush->background;
        return 0;
    }
    if (brush->background.mode == MM_PIXEL_INVERT ||
        (brush->background.mode == MM_PIXEL_CLEAR && brush->foreground.mode != MM_PIXEL_INVERT))
    {
        const MMPixelColorInk former_foreground = brush->foreground;
        brush->foreground = brush->background;
        brush->background = former_foreground;
        for (i = 0; i < sizeof(brush->pattern); ++i)
            brush->pattern[i] ^= 255;
    }
    return 1;
}

static MMU32 quantise(MMI32 depth, const unsigned char *palette, MMI32 count, MMU32 rgb)
{
    if (depth <= 8)
        return mm_pixel_nearest(palette, count, rgb);
    return depth == 16 ? mm_pixel_rgb555(rgb) : rgb & RGB_BITS;
}

static MMPixelInk solid_ink(const MMPixelColorInk *colour, MMI32 depth, const unsigned char *palette, MMI32 count,
                            MMU32 full, MMU32 white)
{
    if (colour->mode == MM_PIXEL_CLEAR)
        return ink(full, 0);
    if (colour->mode == MM_PIXEL_INVERT)
        return ink(full, white);
    return ink(0, quantise(depth, palette, count, colour->rgb));
}

static MMU32 map_sample(const MMPixelColorBrush *brush, MMU32 before, MMU32 mask, MMU32 colour)
{
    if (brush->foreground.mode == MM_PIXEL_INVERT)
    {
        before ^= mask;
        if (brush->background.mode == MM_PIXEL_CLEAR)
            return before;
    }
    if (brush->foreground.mode == MM_PIXEL_CLEAR || brush->foreground.mode == MM_PIXEL_INVERT)
        return (before | ~mask) & colour;
    return colour;
}

static MMPixelInk map_ink(const MMPixelColorBrush *brush, MMU32 full, MMU32 mask, MMU32 colour)
{
    MMU32 zero = map_sample(brush, 0, mask, colour);
    return ink(zero ^ map_sample(brush, full, mask, colour), zero);
}

static void resolve_palette_brush(const MMPixelColorBrush *source, MMI32 depth, const unsigned char *palette,
                                  MMI32 count, int highlight, MMPixelBrush *result)
{
    const MMU32 full = depth == 8 ? 255 : WORD_BITS;
    MMU32 white, black, fore, back;
    MMPixelColorBrush brush;
    solid_pattern(result);
    if (highlight)
    {
        result->foreground = ink(full, full);
        return;
    }
    white = quantise(depth, palette, count, RGB_BITS);
    black = quantise(depth, palette, count, 0);
    brush = *source;
    if (!mm_pixel_normalize_brush(&brush))
    {
        result->foreground = solid_ink(&brush.foreground, depth, palette, count, full, white);
        return;
    }

    memcpy(result->pattern, brush.pattern, sizeof(result->pattern));
    fore = brush.foreground.mode == MM_PIXEL_CLEAR || brush.foreground.mode == MM_PIXEL_INVERT
             ? white : quantise(depth, palette, count, brush.foreground.rgb);
    back = quantise(depth, palette, count, brush.background.rgb);
    result->foreground = map_ink(&brush, full, white, fore);
    result->background = map_ink(&brush, full, black, back);
}

int mm_pixel_resolve_indexed(const MMPixelColorBrush *source, const unsigned char *palette, MMI32 count,
                             int highlight, MMPixelBrush *result)
{
    if (!palette || count < 1 || count > 256)
        return 0;
    resolve_palette_brush(source, 8, palette, count, highlight, result);
    return 1;
}

unsigned char mm_pixel_monochrome_colour(MMU32 rgb, unsigned char reference, const MMPixelMono *state,
                                        const unsigned char *palette)
{
    static const unsigned char black_white[] = {0, 0, 0, 0, 255, 255, 255, 0};
    unsigned char background;
    if (!state)
        state = &default_mono;
    if (!palette)
        palette = black_white;
    rgb &= RGB_BITS;
    if (rgb == mm_pixel_rgb(palette))
        return 0;
    if (rgb == mm_pixel_rgb(palette + 4))
        return 1;
    background = mm_pixel_nearest(palette, 2, state->background_rgb);
    return rgb == (state->background_rgb & RGB_BITS) && reference == state->background_reference
           ? background : (unsigned char)(1 - background);
}

int mm_pixel_resolve_packed(const MMPixelImage *image, const MMPixelColorBrush *brush, const MMPixelMono *state,
                            MMPixelBrush *result)
{
    MMI32 depth = image->surface.depth;
    int all_fore, all_back, same, alternate;
    unsigned char reference;
    const MMPixelColorInk *colour;
    if (!mm_pixel_image_valid(image) || (depth != 1 && depth != 4 && depth != 16 && depth != 24))
        return 0;
    if (depth != 1)
    {
        resolve_palette_brush(brush, depth, image->palette, image->colours, 0, result);
        return 1;
    }

    if (!state)
        state = &default_mono;
    pattern_extremes(brush->pattern, &all_fore, &all_back);
    same = brush->foreground.mode == brush->background.mode &&
           (brush->foreground.mode != MM_PIXEL_COLOR ||
            (state->collapse_equal_colours && brush->foreground.rgb == brush->background.rgb &&
             state->foreground_reference == state->alternate_reference));
    if (!all_fore && !all_back && !same)
        return 0;
    alternate = all_back && !same;
    colour = alternate ? &brush->background : &brush->foreground;
    reference = alternate ? state->alternate_reference : state->foreground_reference;
    solid_pattern(result);
    if (colour->mode == MM_PIXEL_CLEAR)
        result->foreground = ink(WORD_BITS, 0);
    else if (colour->mode == MM_PIXEL_INVERT)
        result->foreground = ink(WORD_BITS, mm_pixel_monochrome_colour(RGB_BITS, 0, state, image->palette));
    else
        result->foreground = ink(0, mm_pixel_monochrome_colour(colour->rgb, reference, state, image->palette));
    return 1;
}

void mm_pixel_paint_span(const MMPixelSurface *surface, const MMPixelBrush *brush, MMI32 y, MMI32 left, MMI32 right)
{
    unsigned char *row = (unsigned char *)surface->pixels + (size_t)y * (size_t)surface->pitch;
    const unsigned char pattern = brush->pattern[y & 7];
    const MMPixelInk *choice;
    MMI32 x;
    MMU32 raw;
    for (x = left; x < right; ++x)
    {
        choice = (pattern & (128 >> (x & 7))) ? &brush->foreground : &brush->background;
        raw = 0;
        if (surface->depth == 32)
        {
            if (choice->and_mask == WORD_BITS && !choice->xor_mask)
                continue;
            if (choice->and_mask)
                memcpy(&raw, row + (size_t)x * 4, 4);
            raw = (raw & choice->and_mask) ^ choice->xor_mask;
            memcpy(row + (size_t)x * 4, &raw, 4);
        }
        else
        {
            if (choice->and_mask)
                raw = mm_pixel_read(row, x, surface->depth);
            raw = (raw & choice->and_mask) ^ choice->xor_mask;
            mm_pixel_write(row, x, surface->depth, raw);
        }
    }
}

typedef struct RectPaint
{
    const MMPixelSurface *surface;
    const MMPixelBrush *brush;
    MMPixelRect inset;
} RectPaint;

static void paint_rect_span(void *context, MMI32 y, MMI32 left, MMI32 right)
{
    const RectPaint *paint = (const RectPaint *)context;
    if (y < paint->inset.top || y >= paint->inset.bottom)
        mm_pixel_paint_span(paint->surface, paint->brush, y, left, right);
    else
    {
        if (left < paint->inset.left)
            mm_pixel_paint_span(paint->surface, paint->brush, y, left,
                                right < paint->inset.left ? right : paint->inset.left);
        if (right > paint->inset.right)
            mm_pixel_paint_span(paint->surface, paint->brush, y,
                                left > paint->inset.right ? left : paint->inset.right, right);
    }
}

void mm_pixel_fill_rect(const MMPixelSurface *surface, const MMPixelBrush *brush, const MMPixelRect *rect,
                        const MMPixelRect *clip, const struct MMRegion *region, MMI32 frame_x, MMI32 frame_y)
{
    RectPaint paint;
    MMPixelRect bounds;
    if (!mm_pixel_surface_valid(surface) || !mm_pixel_visible_rect(surface, rect, clip, &bounds))
        return;
    paint.surface = surface;
    paint.brush = brush;
    paint.inset.top = paint.inset.bottom = 0;
    if (frame_x >= 0 && frame_y >= 0 &&
        2 * (MMU32)frame_x < (MMU32)rect->right - (MMU32)rect->left &&
        2 * (MMU32)frame_y < (MMU32)rect->bottom - (MMU32)rect->top)
    {
        paint.inset.left = rect->left + frame_x;
        paint.inset.top = rect->top + frame_y;
        paint.inset.right = rect->right - frame_x;
        paint.inset.bottom = rect->bottom - frame_y;
    }
    mm_pixel_visit_spans(&bounds, region, paint_rect_span, &paint);
}

int mm_pixel_invert_packed_rect(const MMPixelImage *image, const MMPixelRect *rect, const MMPixelRect *clip,
                                const struct MMRegion *region)
{
    static const MMPixelBrush brush = {{WORD_BITS, WORD_BITS}, {0, 0}, {255, 255, 255, 255, 255, 255, 255, 255}};
    MMI32 depth = image->surface.depth;
    if (!mm_pixel_surface_valid(&image->surface) || (depth != 1 && depth != 4 && depth != 16 && depth != 24))
        return 0;
    /* Keep the packed fill's palette admission even though inversion is raw. */
    if (mm_pixel_image_valid(image))
        mm_pixel_fill_rect(&image->surface, &brush, rect, clip, region, -1, -1);
    return 1;
}

typedef struct CoveragePaint
{
    const MMPixelSurface *target;
    const MMPixelCoverage *mask;
    MMI32 x, y;
    MMU32 sample;
    int blend_rgb;
} CoveragePaint;

static MMU32 blend_rgb32(MMU32 previous, MMU32 colour, MMU32 alpha)
{
    MMU32 result = 0, from, to;
    unsigned shift;
    if (!alpha)
        return previous;
    if (alpha == 255)
        return colour & RGB_BITS;
    for (shift = 0; shift < 24; shift += 8)
    {
        from = (previous >> shift) & 255;
        to = (colour >> shift) & 255;
        result |= ((from * (255 - alpha) + to * alpha + 127) / 255) << shift;
    }
    return result;
}

static void paint_coverage_span(void *context, MMI32 y, MMI32 left, MMI32 right)
{
    const CoveragePaint *paint = (const CoveragePaint *)context;
    const unsigned char *source = paint->mask->pixels + (size_t)(y - paint->y) * (size_t)paint->mask->pitch;
    unsigned char *row = (unsigned char *)paint->target->pixels + (size_t)y * (size_t)paint->target->pitch;
    MMI32 x;
    MMU32 alpha, result, previous;
    for (x = left; x < right; ++x)
    {
        alpha = source[x - paint->x];
        if (!paint->blend_rgb)
        {
            if (alpha >= 128)
                mm_pixel_write(row, x, paint->target->depth, paint->sample);
        }
        else if (alpha)
        {
            previous = 0;
            if (alpha != 255)
                memcpy(&previous, row + (size_t)x * 4, 4);
            result = blend_rgb32(previous, paint->sample, alpha);
            memcpy(row + (size_t)x * 4, &result, 4);
        }
    }
}

static int valid_font_mask(const MMFontPaintMask *mask)
{
    size_t bytes;
    if (mask->bounds.width < 0 || mask->bounds.height < 0 || mask->pitch < mask->bounds.width ||
        (size_t)mask->pitch != (MMU32)mask->pitch || (size_t)mask->bounds.height != (MMU32)mask->bounds.height ||
        (mask->pitch && (size_t)mask->bounds.height > (size_t)-1 / (size_t)mask->pitch))
        return 0;
    bytes = (size_t)mask->pitch * (size_t)mask->bounds.height;
    return bytes <= mask->ink_bytes && (!bytes || mask->ink) &&
           (!mask->paper_bytes || (mask->paper && bytes <= mask->paper_bytes));
}

static MMI32 clip_font_edge(MMWide edge, MMI32 limit)
{
    if (edge.high < 0)
        return 0;
    if (edge.high > 0 || edge.low > (MMU32)limit)
        return limit;
    return (MMI32)edge.low;
}

static int in_font_rect(const MMPixelRect *rect, MMI32 x, MMI32 y)
{
    return x >= rect->left && x < rect->right && y >= rect->top && y < rect->bottom;
}

int mm_font_gdi_mask_surface(MMI32 advance, MMI32 cell_height, MMPixelSurface *out, MMI32 *origin)
{
    const MMI32 padding = cell_height > 2 ? cell_height : 2;
    MMPixelSurface surface;
    MMI32 margin;
    if (padding > 2147483647L / 3)
        return 0;
    margin = padding * 2;
    if (advance <= -margin || advance > 2147483647L / 4 - margin || cell_height <= -margin)
        return 0;
    surface.pixels = NULL;
    surface.width = advance + margin;
    surface.height = cell_height + margin;
    surface.pitch = surface.width * 4;
    surface.depth = 32;
    if ((size_t)surface.pitch != (MMU32)surface.pitch || (size_t)surface.height != (MMU32)surface.height ||
        (size_t)surface.height > (size_t)-1 / (size_t)surface.pitch)
        return 0;
    *out = surface;
    *origin = padding;
    return 1;
}

static unsigned char gdi_coverage(const unsigned char *pixel)
{
    return (pixel[0] | pixel[1] | pixel[2]) ? 255 : 0;
}

static void gdi_mask_copy(const MMPixelSurface *surface, const MMPixelRect *rect, unsigned char *plane)
{
    MMI32 x, y;
    const unsigned char *row;
    for (y = rect->top; y < rect->bottom; ++y)
    {
        row = (const unsigned char *)surface->pixels + (size_t)y * surface->pitch;
        for (x = rect->left; x < rect->right; ++x)
            *plane++ = gdi_coverage(row + (size_t)x * 4);
    }
}

static int gdi_mask_crop(const MMPixelSurface *surface, MMI32 origin, const unsigned char *ink,
                         const MMFontGdiMask *services, MMGlyphBounds *out)
{
    MMPixelRect crop;
    MMGlyphBounds bounds = {0, 0, 0, 0};
    MMGlyphPlanes planes = {NULL, NULL};
    const unsigned char *row;
    size_t bytes;
    MMI32 x, y;

    crop.left = surface->width;
    crop.top = surface->height;
    crop.right = crop.bottom = 0;
    for (y = 0; y < surface->height; ++y)
    {
        row = (const unsigned char *)surface->pixels + (size_t)y * surface->pitch;
        for (x = 0; x < surface->width; ++x)
            if (gdi_coverage(row + (size_t)x * 4))
            {
                if (x < crop.left) crop.left = x;
                if (x >= crop.right) crop.right = x + 1;
                if (y < crop.top) crop.top = y;
                crop.bottom = y + 1;
            }
    }
    if (crop.left < crop.right && crop.top < crop.bottom)
    {
        bounds.left = crop.left - origin;
        bounds.top = crop.top - origin;
        bounds.width = crop.right - crop.left;
        bounds.height = crop.bottom - crop.top;
        bytes = (size_t)bounds.width * bounds.height;
        if (!services->allocate(services->context, bytes, ink != NULL, &planes) ||
            !planes.coverage || (ink && !planes.background))
            return 0;
        gdi_mask_copy(surface, &crop, ink ? planes.background : planes.coverage);
        if (ink)
            for (y = crop.top; y < crop.bottom; ++y)
                memcpy(planes.coverage + (size_t)(y - crop.top) * bounds.width,
                       ink + (size_t)y * surface->width + crop.left, (size_t)bounds.width);
    }
    *out = bounds;
    return 1;
}

int mm_font_gdi_raster_mask(const MMPixelSurface *surface, MMI32 origin, int opaque,
                            const MMFontGdiMask *services, MMGlyphBounds *out)
{
    unsigned char *ink = NULL;
    size_t bytes;
    MMPixelRect full;
    int drawn = 1, ok;

    if (origin < 0 || surface->depth != 32 || !mm_pixel_surface_valid(surface))
        return 0;
    bytes = (size_t)surface->pitch * surface->height;
    memset(surface->pixels, 0, bytes);
    if (!services->draw(services->context, 0))
        return 0;
    if (opaque)
    {
        ink = malloc((size_t)surface->width * surface->height);
        if (!ink)
            return 0;
        full.left = full.top = 0;
        full.right = surface->width;
        full.bottom = surface->height;
        gdi_mask_copy(surface, &full, ink);
        memset(surface->pixels, 0, bytes);
        drawn = services->draw(services->context, 1);
    }
    ok = drawn && gdi_mask_crop(surface, origin, ink, services, out);
    free(ink);
    return ok;
}

static void invert_gdi_patch(const MMPixelSurface *bitmap, const MMPixelRect *bounds, const MMPixelRect *logical)
{
    static const MMPixelBrush invert = {
        {WORD_BITS, RGB_BITS}, {0, 0}, {255, 255, 255, 255, 255, 255, 255, 255}
    };
    MMPixelRect fill = *logical;
    mm_pixel_rect_intersect(&fill, bounds);
    if (fill.left >= fill.right || fill.top >= fill.bottom)
        return;
    fill.left -= bounds->left;
    fill.right -= bounds->left;
    fill.top -= bounds->top;
    fill.bottom -= bounds->top;
    mm_pixel_fill_rect(bitmap, &invert, &fill, NULL, NULL, -1, -1);
}

int mm_font_gdi_paint32(const MMPixelSurface *source, const MMFontPlacement *placement, MMI32 cell_height,
                        MMI32 leading, int mode, const MMFontGdiPaint *services, MMPixelRect *out)
{
    const MMWide padding = mm_wide_i32(cell_height > 2 ? cell_height : 2);
    MMPixelRect bounds;
    MMPixelSurface bitmap = {0};
    unsigned char *target;
    MMI32 width, height, pitch, y;
    size_t bytes;

    if (source->depth != 32 || !mm_pixel_surface_valid(source))
        return 0;
    bounds.left = clip_font_edge(mm_wide_subtract(mm_wide_i32(placement->cell.left), padding), source->width);
    bounds.top = clip_font_edge(mm_wide_subtract(mm_wide_i32(placement->cell.top), padding), source->height);
    bounds.right = clip_font_edge(mm_wide_add(mm_wide_i32(placement->cell.right), padding), source->width);
    bounds.bottom = clip_font_edge(mm_wide_add(mm_wide_i32(placement->cell.bottom),
                                               mm_wide_add(mm_wide_i32(leading), padding)), source->height);
    width = bounds.right - bounds.left;
    height = bounds.bottom - bounds.top;
    if (width <= 0 || height <= 0)
    {
        out->left = out->top = out->right = out->bottom = 0;
        return 1;
    }
    pitch = width * 4;
    bytes = (size_t)pitch * height;
    target = services->allocate(services->context, bytes / 4);
    if (!target || !services->scratch(services->context, width, height, &bitmap) ||
        !bitmap.pixels || bitmap.width != width || bitmap.height != height || bitmap.depth != 32 ||
        bitmap.pitch != pitch)
        return 0;
    for (y = 0; y < height; ++y)
        memcpy((unsigned char *)bitmap.pixels + (size_t)y * pitch,
               (const unsigned char *)source->pixels + (size_t)(y + bounds.top) * source->pitch +
                   (size_t)bounds.left * 4,
               (size_t)pitch);
    if (mode == MM_FONT_PAINT_INVERT)
        invert_gdi_patch(&bitmap, &bounds, &placement->logical);
    if (!services->draw(services->context, placement->cell.left - bounds.left, placement->cell.top - bounds.top,
                        mode == MM_FONT_PAINT_OPAQUE))
        return 0;
    memcpy(target, bitmap.pixels, bytes);
    *out = bounds;
    return 1;
}

int mm_font_paint32(const MMPixelSurface *source, const MMFontPlacement *placement, const MMFontPaintMask *mask,
                     MMU32 ink, int mode, MMU32 paper, void *context, void *(*allocate)(void *, size_t),
                     MMPixelRect *out)
{
    MMWide origin_x, origin_y;
    MMPixelRect glyph, bounds, surface;
    const MMPixelRect *fill = NULL;
    const unsigned char *src;
    unsigned char *target;
    MMI32 x, y;
    size_t mask_x = 0, mask_y = 0, row_offset, offset, count;
    MMU32 pixel, alpha;
    int glyph_visible, covered;
    if (source->depth != 32 || !mm_pixel_surface_valid(source) || !valid_font_mask(mask) ||
        (mode != MM_FONT_PAINT_TRANSPARENT && mode != MM_FONT_PAINT_OPAQUE && mode != MM_FONT_PAINT_INVERT))
        return 0;
    origin_x = mm_wide_add(mm_wide_i32(placement->cell.left), mm_wide_i32(mask->bounds.left));
    origin_y = mm_wide_add(mm_wide_i32(placement->cell.top), mm_wide_i32(mask->bounds.top));
    glyph.left = clip_font_edge(origin_x, source->width);
    glyph.top = clip_font_edge(origin_y, source->height);
    glyph.right = clip_font_edge(mm_wide_add(origin_x, mm_wide_i32(mask->bounds.width)), source->width);
    glyph.bottom = clip_font_edge(mm_wide_add(origin_y, mm_wide_i32(mask->bounds.height)), source->height);
    bounds = glyph;
    if (mode == MM_FONT_PAINT_INVERT || (mode == MM_FONT_PAINT_OPAQUE && !mask->paper_bytes))
    {
        fill = mode == MM_FONT_PAINT_INVERT ? &placement->logical : &placement->cell;
        if (fill->left < bounds.left) bounds.left = fill->left;
        if (fill->top < bounds.top) bounds.top = fill->top;
        if (fill->right > bounds.right) bounds.right = fill->right;
        if (fill->bottom > bounds.bottom) bounds.bottom = fill->bottom;
    }
    surface.left = surface.top = 0;
    surface.right = source->width;
    surface.bottom = source->height;
    mm_pixel_rect_intersect(&bounds, &surface);
    if (bounds.left >= bounds.right || bounds.top >= bounds.bottom)
    {
        out->left = out->top = out->right = out->bottom = 0;
        return 1;
    }
    /* The validated source has room for at least this many 32-bit pixels. */
    count = (size_t)(bounds.right - bounds.left) * (size_t)(bounds.bottom - bounds.top);
    target = allocate(context, count);
    if (!target)
        return 0;
    glyph_visible = glyph.left < glyph.right && glyph.top < glyph.bottom;
    if (glyph_visible)
    {
        mask_x = mm_wide_subtract(mm_wide_i32(glyph.left), origin_x).low;
        mask_y = mm_wide_subtract(mm_wide_i32(glyph.top), origin_y).low;
    }
    for (y = bounds.top; y < bounds.bottom; ++y)
    {
        src = (const unsigned char *)source->pixels + (size_t)y * (size_t)source->pitch;
        row_offset = glyph_visible && y >= glyph.top && y < glyph.bottom
                         ? (mask_y + (size_t)(y - glyph.top)) * (size_t)mask->pitch + mask_x : 0;
        for (x = bounds.left; x < bounds.right; ++x)
        {
            covered = glyph_visible && in_font_rect(&glyph, x, y);
            offset = covered ? row_offset + (size_t)(x - glyph.left) : 0;
            memcpy(&pixel, src + (size_t)x * 4, 4);
            if (mode == MM_FONT_PAINT_INVERT && in_font_rect(fill, x, y))
                pixel ^= RGB_BITS;
            if (mode == MM_FONT_PAINT_OPAQUE)
            {
                alpha = fill ? (in_font_rect(fill, x, y) ? 255 : 0) : covered ? mask->paper[offset] : 0;
                pixel = blend_rgb32(pixel, paper, alpha);
            }
            if (covered)
                pixel = blend_rgb32(pixel, ink, mask->ink[offset]);
            memcpy(target, &pixel, 4);
            target += 4;
        }
    }
    *out = bounds;
    return 1;
}

static int disjoint_font_pixels(const void *source, size_t source_bytes, const void *target, size_t target_bytes)
{
    (void)source;
    (void)source_bytes;
    (void)target;
    (void)target_bytes;
    return 0;
}

static int copy_font_pixels(const MMPixelSurface *dst, const MMPixelSurface *src, const MMPixelRect *bounds,
                            const MMPixelRect *clip, const struct MMRegion *region)
{
    MMPixelImage from = {0}, to = {0};
    MMPixelRect source;
    from.surface = *src;
    to.surface = *dst;
    source.left = source.top = 0;
    source.right = src->width;
    source.bottom = src->height;
    return mm_pixel_copy(&to, &from, &source, bounds, clip, region, MM_PIXEL_COPY_ALLOW_EMPTY, disjoint_font_pixels);
}

static int font_scratch(const MMFontPackedPaint *services, MMI32 width, MMI32 height, MMI32 depth, MMPixelSurface *out)
{
    return services->scratch(services->context, width, height, depth, out) &&
           out->width == width && out->height == height && out->depth == depth && mm_pixel_surface_valid(out);
}

/* Carry the RGB555 reserved bit in the high byte of the native-order XRGB
 * word so inversion and transparent coverage preserve it. */
static void mark_font_555(const MMPixelSurface *src, const MMPixelSurface *dst)
{
    MMI32 x, y;
    MMU32 rgb;
    for (y = 0; y < src->height; ++y)
    {
        const unsigned char *in = (const unsigned char *)src->pixels + (size_t)y * (size_t)src->pitch;
        unsigned char *row = (unsigned char *)dst->pixels + (size_t)y * (size_t)dst->pitch;
        for (x = 0; x < src->width; ++x)
        {
            unsigned char *word = row + (size_t)x * 4;
            memcpy(&rgb, word, 4);
            rgb |= (mm_pixel_read(in, x, 16) & 0x8000UL) << 16;
            memcpy(word, &rgb, 4);
        }
    }
}

static void pack_font_555(const MMPixelSurface *src, const MMPixelSurface *dst)
{
    MMI32 x, y;
    MMU32 rgb;
    for (y = 0; y < src->height; ++y)
    {
        const unsigned char *in = (const unsigned char *)src->pixels + (size_t)y * (size_t)src->pitch;
        unsigned char *row = (unsigned char *)dst->pixels + (size_t)y * (size_t)dst->pitch;
        for (x = 0; x < src->width; ++x)
        {
            memcpy(&rgb, in + (size_t)x * 4, 4);
            mm_pixel_write(row, x, 16, mm_pixel_rgb555(rgb) | ((rgb >> 16) & 0x8000UL));
        }
    }
}

int mm_font_draw_packed(const MMPixelSurface *dst, const MMPixelRect *clip, const struct MMRegion *region,
                         const MMFontPackedPaint *services)
{
    MMPixelSurface snapshot, patch, words;
    MMFontPaintImage image = {0};
    MMPixelRect bounds;
    if (dst->depth != 16 && dst->depth != 24 && dst->depth != 32)
        return 0;
    snapshot = *dst;
    if (dst->depth != 32)
    {
        bounds.left = bounds.top = 0;
        bounds.right = dst->width;
        bounds.bottom = dst->height;
        if (!font_scratch(services, dst->width, dst->height, 32, &snapshot) ||
            !copy_font_pixels(&snapshot, dst, &bounds, NULL, NULL))
            return 0;
        if (dst->depth == 16)
            mark_font_555(dst, &snapshot);
    }
    if (!services->paint(services->context, &snapshot, &image) ||
        image.width < 0 || image.height < 0 || image.width > 2147483647L / 4 ||
        image.left > 2147483647L - image.width || image.top > 2147483647L - image.height)
        return 0;
    if (!image.width || !image.height)
        return 1;
    if (!image.pixels || (size_t)image.width != (MMU32)image.width ||
        (size_t)image.height != (MMU32)image.height || (size_t)image.height > image.count / (size_t)image.width)
        return 0;
    bounds.left = image.left;
    bounds.top = image.top;
    bounds.right = image.left + image.width;
    bounds.bottom = image.top + image.height;
    patch.pixels = (void *)image.pixels;
    patch.width = image.width;
    patch.height = image.height;
    patch.pitch = image.width * 4;
    patch.depth = 32;
    if (!mm_pixel_surface_valid(&patch))
        return 0;
    if (dst->depth == 16)
    {
        if (!font_scratch(services, image.width, image.height, 16, &words))
            return 0;
        pack_font_555(&patch, &words);
        patch = words;
    }
    return copy_font_pixels(dst, &patch, &bounds, clip, region);
}

static unsigned char indexed_font_colour(const MMPixelImage *target, MMU32 rgb, unsigned char reference,
                                          const MMPixelMono *mono)
{
    return target->surface.depth == 1 ? mm_pixel_monochrome_colour(rgb, reference, mono, target->palette)
                                      : mm_pixel_nearest(target->palette, target->colours, rgb);
}

int mm_font_draw_indexed(const MMPixelImage *target, const MMFontPlacement *placement, const MMFontPaintMask *mask,
                          MMU32 ink_rgb, int mode, MMU32 paper_rgb, const MMPixelRect *clip,
                          const struct MMRegion *region, const MMFontIndexedPaint *services)
{
    const MMPixelSurface *surface = &target->surface;
    MMPixelMono mono = default_mono;
    unsigned char paper_reference = 0;
    MMPixelCoverage coverage;
    MMWide origin_x, origin_y;
    MMI32 x, y;
    if ((surface->depth != 1 && surface->depth != 4 && surface->depth != 8) || !mm_pixel_image_valid(target) ||
        !valid_font_mask(mask) ||
        (mode != MM_FONT_PAINT_TRANSPARENT && mode != MM_FONT_PAINT_OPAQUE && mode != MM_FONT_PAINT_INVERT))
        return 0;
    origin_x = mm_wide_add(mm_wide_i32(placement->cell.left), mm_wide_i32(mask->bounds.left));
    origin_y = mm_wide_add(mm_wide_i32(placement->cell.top), mm_wide_i32(mask->bounds.top));
    x = mm_signed_word(origin_x.low);
    y = mm_signed_word(origin_y.low);
    if (origin_x.high != (x < 0 ? -1 : 0) || origin_y.high != (y < 0 ? -1 : 0))
        return 0;

    if (mode == MM_FONT_PAINT_INVERT || (mode == MM_FONT_PAINT_OPAQUE && !mask->paper_bytes))
        services->fill(services->context, mode == MM_FONT_PAINT_INVERT ? &placement->logical : &placement->cell);
    services->prepare(services->context, &mono, &paper_reference);
    if (surface->depth == 1 && mode == MM_FONT_PAINT_OPAQUE)
    {
        mono.background_rgb = paper_rgb;
        mono.background_reference = paper_reference;
    }
    coverage.width = mask->bounds.width;
    coverage.height = mask->bounds.height;
    coverage.pitch = mask->pitch;
    if (mode == MM_FONT_PAINT_OPAQUE && mask->paper_bytes)
    {
        coverage.pixels = mask->paper;
        mm_pixel_draw_coverage(surface, &coverage, x, y, indexed_font_colour(target, paper_rgb, paper_reference, &mono),
                               0, clip, region);
    }
    coverage.pixels = mask->ink;
    mm_pixel_draw_coverage(surface, &coverage, x, y, indexed_font_colour(target, ink_rgb, mono.foreground_reference, &mono),
                           0, clip, region);
    if (surface->depth == 1 && mode == MM_FONT_PAINT_OPAQUE)
    {
        const MMU32 bgr = ((paper_rgb & 255) << 16) | (paper_rgb & 0xff00UL) | ((paper_rgb >> 16) & 255);
        services->background(services->context, ((MMU32)paper_reference << 24) | bgr);
    }
    return 1;
}

int mm_font_draw_run(MMI32 depth, int ink_mode, int paper_mode, const MMFontDrawRun *services)
{
    MMFontRunPainter draw;
    MMFontPlacement placement;
    MMU32 ink_rgb, paper_rgb = 0;
    int indexed, opaque, mode;

    if (ink_mode != MM_PIXEL_COLOR)
        return 0;
    indexed = depth == 1 || depth == 4 || depth == 8;
    if (!indexed && depth != 16 && depth != 24 && depth != 32)
        return 0;
    if (depth == 16 && !services->supports_rgb555(services->context))
        return 0;

    opaque = paper_mode == MM_PIXEL_COLOR;
    mode = opaque ? MM_FONT_PAINT_OPAQUE
                  : paper_mode == MM_PIXEL_INVERT ? MM_FONT_PAINT_INVERT : MM_FONT_PAINT_TRANSPARENT;
    draw = indexed ? services->indexed : services->packed;
    if (!services->resolve_rgb(services->context, 0, &ink_rgb) ||
        !services->layout(services->context, indexed, opaque, &placement) ||
        (opaque && !services->resolve_rgb(services->context, 1, &paper_rgb)) ||
        !draw(services->context, &placement, ink_rgb, mode, paper_rgb))
        return 0;
    if (services->outline)
        services->outline(services->context, &placement.logical);
    return 1;
}

int mm_font_draw_native(MMI32 x, MMI32 y, int vertical, int ink, int paper, const MMFontNativeDraw *services)
{
    MMPixelRect bounds;
    void *context = services->context;
    if (!services->clip(context))
        return 0;
    if (paper == MM_PIXEL_INVERT || services->outline || vertical == MM_FONT_ALIGN_MIDDLE)
    {
        if (!services->bounds(context, &bounds))
            return 0;
        if (paper == MM_PIXEL_INVERT && !services->invert_and_sync(context, &bounds))
            return 0;
        if (vertical == MM_FONT_ALIGN_MIDDLE)
            y = bounds.top;
    }
    else if (!services->select_font(context))
        return 0;
    if (!services->output_and_flush(context, x, y, paper == MM_PIXEL_COLOR, ink != MM_PIXEL_COLOR))
        return 0;
    if (services->outline)
        services->outline(context, &bounds);
    return 1;
}

int mm_pixel_draw_coverage(const MMPixelSurface *target, const MMPixelCoverage *mask, MMI32 x, MMI32 y, MMU32 sample,
                            int blend_rgb, const MMPixelRect *clip, const struct MMRegion *region)
{
    MMPixelSurface input;
    MMPixelRect shape, bounds;
    CoveragePaint paint;
    input.pixels = (void *)mask->pixels;
    input.width = mask->width;
    input.height = mask->height;
    input.pitch = mask->pitch;
    input.depth = 8;
    if (!mm_pixel_surface_valid(target) || !mm_pixel_surface_valid(&input) || (blend_rgb && target->depth != 32))
        return 0;
    shape.left = x;
    shape.top = y;
    shape.right = x > 2147483647L - mask->width ? 2147483647L : x + mask->width;
    shape.bottom = y > 2147483647L - mask->height ? 2147483647L : y + mask->height;
    if (!mm_pixel_visible_rect(target, &shape, clip, &bounds))
        return 1;
    paint.target = target;
    paint.mask = mask;
    paint.x = x;
    paint.y = y;
    paint.sample = sample;
    paint.blend_rgb = blend_rgb;
    mm_pixel_visit_spans(&bounds, region, paint_coverage_span, &paint);
    return 1;
}

typedef struct Crossing
{
    MMI32 x;
    int ascending;
} Crossing;

typedef struct PolygonPaint
{
    const MMPixelSurface *surface;
    const MMPixelBrush *brush;
    const MMPixelPoint *points;
    size_t count;
    Crossing *crossings;
    size_t used;
    MMI32 last_row;
} PolygonPaint;

static int compare_crossings(const void *left, const void *right)
{
    MMI32 a = ((const Crossing *)left)->x, b = ((const Crossing *)right)->x;
    return a < b ? -1 : a > b;
}

static void collect_crossings(PolygonPaint *paint, MMI32 y)
{
    const MMPixelPoint *a, *b, *swap;
    Crossing *next;
    size_t i;
    int ascending;
    paint->used = 0;
    paint->last_row = y;
    for (i = 0; i < paint->count; ++i)
    {
        a = paint->points + i;
        b = paint->points + (i + 1 == paint->count ? 0 : i + 1);
        ascending = a->y < b->y;
        if (!ascending)
        {
            swap = a;
            a = b;
            b = swap;
        }
        if (y < a->y || y >= b->y)
            continue;
        next = paint->crossings + paint->used++;
        next->x = mm_pixel_edge_ceil(a->x, a->y, b->x, b->y, y);
        next->ascending = ascending;
    }
    qsort(paint->crossings, paint->used, sizeof(*paint->crossings), compare_crossings);
}

static void paint_polygon_span(void *context, MMI32 y, MMI32 left, MMI32 right)
{
    PolygonPaint *paint = (PolygonPaint *)context;
    size_t up = 0, down = 0, i = 0;
    MMI32 cut, start = 0, first, limit;
    int inside;
    if (paint->last_row != y)
        collect_crossings(paint, y);
    while (i < paint->used)
    {
        cut = paint->crossings[i].x;
        inside = up != down;
        do
        {
            if (paint->crossings[i++].ascending)
                ++up;
            else
                ++down;
        } while (i < paint->used && paint->crossings[i].x == cut);
        if (!inside && up != down)
            start = cut;
        if (inside && up == down)
        {
            first = left > start ? left : start;
            limit = right < cut ? right : cut;
            if (first < limit)
                mm_pixel_paint_span(paint->surface, paint->brush, y, first, limit);
        }
    }
}

int mm_pixel_fill_polygon(const MMPixelSurface *surface, const MMPixelBrush *brush, const MMPixelPoint *points,
                          size_t count, const MMPixelRect *clip, const struct MMRegion *region)
{
    MMPixelRect shape, bounds;
    PolygonPaint paint;
    size_t i;
    if (!mm_pixel_surface_valid(surface) || (!points && count) || count > (size_t)-1 / sizeof(Crossing))
        return 0;
    if (count < 3)
        return 1;
    shape.left = shape.right = points[0].x;
    shape.top = shape.bottom = points[0].y;
    for (i = 1; i < count; ++i)
    {
        if (points[i].x < shape.left)
            shape.left = points[i].x;
        if (points[i].x > shape.right)
            shape.right = points[i].x;
        if (points[i].y < shape.top)
            shape.top = points[i].y;
        if (points[i].y > shape.bottom)
            shape.bottom = points[i].y;
    }
    if (!mm_pixel_visible_rect(surface, &shape, clip, &bounds))
        return 1;
    paint.crossings = (Crossing *)malloc(count * sizeof(*paint.crossings));
    if (!paint.crossings)
        return 0;
    paint.surface = surface;
    paint.brush = brush;
    paint.points = points;
    paint.count = count;
    paint.used = 0;
    paint.last_row = -1;
    mm_pixel_visit_spans(&bounds, region, paint_polygon_span, &paint);
    free(paint.crossings);
    return 1;
}

static int paint_shape(const MMPixelImage *target, const MMPixelShape *shape, const MMPixelShapePaint *paint,
                       const MMPixelRect *clip, const struct MMRegion *region, const MMPixelShapeServices *services,
                       const MMPixelColorBrush *colours, const MMPixelPoint *points)
{
    const MMPixelSurface *surface = &target->surface;
    const int frame = paint->frame && !paint->highlight;
    const MMI32 frame_x = frame ? paint->pen_x : -1;
    const MMI32 frame_y = frame ? paint->pen_y : -1;
    MMPixelBrush brush;

    if (surface->depth == 8 && !mm_pixel_resolve_indexed(colours, target->palette, target->colours,
                                                        paint->highlight, &brush))
        return 0;
    if (services->flush)
        services->flush(services->context);

    if (surface->depth == 32)
        mm_pixel_resolve_rgb(colours, &brush);
    else if (surface->depth != 8)
    {
        MMPixelMono mono = default_mono;
        if (paint->highlight)
            return mm_pixel_invert_packed_rect(target, &shape->bounds, clip, region);
        if (surface->depth == 1 && services->monochrome && !services->monochrome(services->context, &mono))
            return 0;
        if (!mm_pixel_resolve_packed(target, colours, &mono, &brush))
            return 0;
    }

    if (shape->kind == MM_PIXEL_SHAPE_POLYGON)
        return mm_pixel_fill_polygon(surface, &brush, points, shape->count, clip, region);
    if (shape->kind == MM_PIXEL_SHAPE_OVAL)
        return mm_pixel_fill_oval(surface, &brush, &shape->bounds, clip, region, frame_x, frame_y);
    mm_pixel_fill_rect(surface, &brush, &shape->bounds, clip, region, frame_x, frame_y);
    return 1;
}

int mm_pixel_draw_shape(const MMPixelImage *target, const MMPixelShape *shape, const MMPixelShapePaint *paint,
                        const MMPixelRect *clip, const struct MMRegion *region, const MMPixelShapeServices *services)
{
    static const MMPixelLogicalBrush highlight = {MM_PIXEL_LOGICAL_INVERT, 0, NULL};
    MMPixelColorBrush colours;
    MMPixelPoint local[32], *points = local;
    size_t i;
    int drawn;

    if (!target->surface.pixels || shape->kind < MM_PIXEL_SHAPE_RECT || shape->kind > MM_PIXEL_SHAPE_POLYGON ||
        (paint->highlight && shape->kind != MM_PIXEL_SHAPE_RECT) ||
        !mm_pixel_resolve_logical_brush(paint->highlight ? &highlight : &paint->brush,
                                        paint->palette, paint->colours, &colours))
        return 0;
    if (shape->kind != MM_PIXEL_SHAPE_POLYGON)
        return paint_shape(target, shape, paint, clip, region, services, &colours, NULL);
    if ((shape->count && (!shape->points || !shape->read_point)) || shape->count > (size_t)-1 / sizeof(*points))
        return 0;
    if (shape->count > sizeof(local) / sizeof(*local))
    {
        points = malloc(shape->count * sizeof(*points));
        if (!points)
            return 0;
    }
    for (i = 0; i < shape->count; ++i)
        shape->read_point(shape->points, i, points + i);
    drawn = paint_shape(target, shape, paint, clip, region, services, &colours, points);
    if (points != local)
        free(points);
    return drawn;
}
