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

typedef struct MMFontPaintImage
{
    const void *pixels; /* Tightly packed native-order XRGB32 words. */
    size_t count;
    MMI32 left, top, width, height;
} MMFontPaintImage;

typedef struct MMFontPackedPaint
{
    void *context;
    int (*scratch)(void *, MMI32 width, MMI32 height, MMI32 depth, MMPixelSurface *);
    int (*paint)(void *, const MMPixelSurface *, MMFontPaintImage *);
} MMFontPackedPaint;

/* Paint against the XRGB32 view of a 16/24/32-bit surface, then publish the
 * returned patch through the optional clip and region. Scratch buffers and
 * the painted image must be separate from each other and the destination,
 * and remain live through the call. Callbacks must not throw. */
int mm_font_draw_packed(const MMPixelSurface *, const MMPixelRect *, const struct MMRegion *,
                         const MMFontPackedPaint *);

#ifdef __cplusplus
}
#endif
#endif
