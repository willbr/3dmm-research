/* Licensed under the MIT License. */
#include "mm/font_paint.h"
#include <stdlib.h>

void mm_font_mask_clear(MMFontMaskBuffer *buffer)
{
    static const MMFontMaskBuffer empty = {0};
    free(buffer->planes.coverage);
    *buffer = empty;
}

int mm_font_mask_allocate(void *context, size_t bytes, int opaque, MMGlyphPlanes *planes)
{
    MMFontMaskBuffer *buffer = context;
    const size_t count = opaque ? 2 : 1;
    unsigned char *pixels;

    if (!bytes || bytes > (size_t)-1 / count)
        return 0;
    pixels = calloc(count, bytes);
    if (!pixels)
        return 0;
    mm_font_mask_clear(buffer);
    buffer->planes.coverage = pixels;
    buffer->planes.background = opaque ? pixels + bytes : NULL;
    buffer->bytes = bytes;
    *planes = buffer->planes;
    return 1;
}

MMFontPaintMask mm_font_mask_view(const MMFontMaskBuffer *buffer)
{
    MMFontPaintMask view;
    view.bounds = buffer->bounds;
    view.pitch = buffer->bounds.width;
    view.ink = buffer->planes.coverage;
    view.paper = buffer->planes.background;
    view.ink_bytes = buffer->bytes;
    view.paper_bytes = view.paper ? buffer->bytes : 0;
    return view;
}

void mm_font_image_clear(MMFontImageBuffer *buffer)
{
    static const MMFontImageBuffer empty = {0};
    free((void *)buffer->view.pixels);
    *buffer = empty;
}

void *mm_font_image_allocate(void *context, size_t count)
{
    MMFontImageBuffer *buffer = context;
    void *pixels;

    if (!count || count > (size_t)-1 / sizeof(MMU32))
        return NULL;
    pixels = malloc(count * sizeof(MMU32));
    if (!pixels)
        return NULL;
    mm_font_image_clear(buffer);
    buffer->view.pixels = pixels;
    buffer->view.count = count;
    return pixels;
}

void mm_font_image_set_bounds(MMFontImageBuffer *buffer, const MMPixelRect *bounds)
{
    buffer->view.left = bounds->left;
    buffer->view.top = bounds->top;
    buffer->view.width = bounds->right - bounds->left;
    buffer->view.height = bounds->bottom - bounds->top;
}

int mm_font_paint32_owned(const MMPixelSurface *source, const MMFontPlacement *placement,
                          const MMFontMaskBuffer *mask, MMU32 ink, int mode, MMU32 paper, MMFontImageBuffer *out)
{
    const MMFontPaintMask view = mm_font_mask_view(mask);
    MMPixelRect bounds;
    mm_font_image_clear(out);
    if (!mm_font_paint32(source, placement, &view, ink, mode, paper, out, mm_font_image_allocate, &bounds))
        return 0;
    mm_font_image_set_bounds(out, &bounds);
    return 1;
}
