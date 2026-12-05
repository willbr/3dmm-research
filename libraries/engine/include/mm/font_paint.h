/* Licensed under the MIT License. */
#ifndef MM_ENGINE_FONT_PAINT_H
#define MM_ENGINE_FONT_PAINT_H
#include "font_metrics.h"
#include "glyph_bitmap.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { MM_FONT_PAINT_TRANSPARENT, MM_FONT_PAINT_OPAQUE, MM_FONT_PAINT_INVERT };

typedef struct MMFontPaintMask
{
    MMGlyphBounds bounds; /* Relative to the glyph cell origin. */
    MMI32 pitch;
    const unsigned char *ink, *paper;
    size_t ink_bytes, paper_bytes;
} MMFontPaintMask;

/* Compose the clipped patch against borrowed native-order XRGB32 pixels.
 * The allocator lends count contiguous output pixels disjoint from the
 * inputs. A zero paper count uses the glyph cell for opaque fills.
 * Empty output requires no allocation. Failure leaves out untouched. */
int mm_font_paint32(const MMPixelSurface *, const MMFontPlacement *, const MMFontPaintMask *,
                     MMU32 ink, int mode, MMU32 paper, void *, void *(*allocate)(void *, size_t count),
                     MMPixelRect *out);

#ifdef __cplusplus
}
#endif
#endif
