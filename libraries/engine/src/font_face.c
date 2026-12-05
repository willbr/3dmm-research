/* Licensed under the MIT License. */
#include "mm/font_face.h"
#include "mm/pixel_storage.h"

void mm_font_face_close(MMFontFace *face)
{
    if (face)
        face->ops->close(face->context);
}

int mm_font_face_measure(MMFontFace *face, MMFontText text, MMFontFaceMetrics *out)
{
    return face->ops->measure(face->context, text, out);
}

int mm_font_face_rasterize(MMFontFace *face, MMFontText text, int opaque, MMFontMaskBuffer *out)
{
    return face->ops->rasterize(face->context, text, opaque, out);
}

int mm_font_face_paint32(MMFontFace *face, MMFontText text, const MMPixelSurface *surface,
                         const MMFontPlacement *placement, MMU32 ink, int mode, MMU32 paper,
                         MMFontImageBuffer *out)
{
    MMFontMaskBuffer mask = {0};
    int painted = 0;

    if (face->ops->paint32)
        return face->ops->paint32(face->context, text, surface, placement, ink, mode, paper, out);

    mm_font_image_clear(out);
    if (surface->depth != 32 || !mm_pixel_surface_valid(surface) ||
        (mode != MM_FONT_PAINT_TRANSPARENT && mode != MM_FONT_PAINT_OPAQUE && mode != MM_FONT_PAINT_INVERT))
        return 0;
    if (mm_font_face_rasterize(face, text, mode == MM_FONT_PAINT_OPAQUE, &mask))
        painted = mm_font_paint32_owned(surface, placement, &mask, ink, mode, paper, out);
    mm_font_mask_clear(&mask);
    return painted;
}

typedef struct PackedFacePaint
{
    MMFontFace *face;
    MMFontText text;
    const MMFontPlacement *placement;
    MMU32 ink, paper;
    int mode;
    MMFontScratchChanged scratch_changed;
    MMPixelBuffer snapshot, words;
    MMFontImageBuffer image;
} PackedFacePaint;

static int create_packed_scratch(void *context, MMI32 width, MMI32 height, MMI32 depth, MMPixelSurface *out)
{
    PackedFacePaint *paint = context;
    MMPixelBuffer *buffer = depth == 32 ? &paint->snapshot : &paint->words;
    size_t previous = buffer->bytes;
    if (!mm_pixel_buffer_init(buffer, width, height, depth, 4))
        return 0;
    if (paint->scratch_changed)
        paint->scratch_changed(previous, buffer->bytes);
    *out = buffer->surface;
    return 1;
}

static void release_packed_scratch(MMPixelBuffer *buffer, MMFontScratchChanged changed)
{
    size_t bytes = buffer->bytes;
    mm_pixel_buffer_reset(buffer);
    if (changed && bytes)
        changed(bytes, 0);
}

static int paint_packed_face(void *context, const MMPixelSurface *source, MMFontPaintImage *out)
{
    PackedFacePaint *paint = context;
    if (!mm_font_face_paint32(paint->face, paint->text, source, paint->placement,
                              paint->ink, paint->mode, paint->paper, &paint->image))
        return 0;
    *out = paint->image.view;
    return 1;
}

int mm_font_face_draw_packed(MMFontFace *face, MMFontText text, const MMPixelSurface *surface,
                             const MMFontPlacement *placement, MMU32 ink, int mode, MMU32 paper,
                             const MMPixelRect *clip, const struct MMRegion *region, MMFontScratchChanged changed)
{
    PackedFacePaint paint = {0};
    MMFontPackedPaint services = {NULL, create_packed_scratch, paint_packed_face};
    int drawn;

    paint.face = face;
    paint.text = text;
    paint.placement = placement;
    paint.ink = ink;
    paint.paper = paper;
    paint.mode = mode;
    paint.scratch_changed = changed;
    services.context = &paint;
    drawn = mm_font_draw_packed(surface, clip, region, &services);
    mm_font_image_clear(&paint.image);
    release_packed_scratch(&paint.words, changed);
    release_packed_scratch(&paint.snapshot, changed);
    return drawn;
}

int mm_font_face_layout(MMFontFace *face, MMFontText text, MMI32 x, MMI32 y, int horizontal, int vertical,
                        int opaque, MMFontPlacement *out, MMFontMaskBuffer *mask)
{
    MMFontFaceMetrics metrics;
    if (!mm_font_face_measure(face, text, &metrics) ||
        !mm_font_place(&metrics.cell, metrics.advance, x, y, horizontal, vertical, out))
        return 0;
    return !mask || mm_font_face_rasterize(face, text, opaque, mask);
}
