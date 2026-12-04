#ifndef MM_ENGINE_BACKGROUND_IMAGE_H
#define MM_ENGINE_BACKGROUND_IMAGE_H
#include "depth_bitmap.h"
#include "masked_bitmap.h"
#ifdef __cplusplus
extern "C"
{
#endif
    /* Targets use a zero-based viewport with room for height rows of the given
     * pitch. Draw indices at (left, top), preserving transparent target pixels
     * and row padding. Depth keeps the stored coordinates and completed spans
     * when a later source span is missing. The caller supplies the fill. */
    void mm_background_draw_colour(const MMMaskedBitmap *, unsigned char *pixels, MMI32 pitch,
                                   MMI32 width, MMI32 height, MMI32 left, MMI32 top);
    void mm_background_draw_depth(const MMDepthBitmap *, void *pixels, MMI32 pitch, MMI32 width, MMI32 height);
#ifdef __cplusplus
}
#endif
#endif
