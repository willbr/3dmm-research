/* Licensed under the MIT License. */
#include "mm/font_face.h"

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

int mm_font_face_layout(MMFontFace *face, MMFontText text, MMI32 x, MMI32 y, int horizontal, int vertical,
                        int opaque, MMFontPlacement *out, MMFontMaskBuffer *mask)
{
    MMFontFaceMetrics metrics;
    if (!mm_font_face_measure(face, text, &metrics) ||
        !mm_font_place(&metrics.cell, metrics.advance, x, y, horizontal, vertical, out))
        return 0;
    return !mask || mm_font_face_rasterize(face, text, opaque, mask);
}
