/* Licensed under the MIT License. */
#ifndef MM_ENGINE_GLYPH_BITMAP_H
#define MM_ENGINE_GLYPH_BITMAP_H
#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { MM_GLYPH_BITMAP_MONO = 1, MM_GLYPH_BITMAP_GRAY };

typedef struct MMGlyphBitmap
{
    const unsigned char *pixels;
    MMU32 width, rows;
    MMI32 pitch;
    unsigned mode, grays;
} MMGlyphBitmap;

typedef struct MMGlyphMask
{
    unsigned char *coverage;
    MMI32 width, height;
} MMGlyphMask;

/* Pixels are packed MSB-first for mono, or one byte per grayscale sample.
 * The buffer starts at its lowest address. Negative pitch reverses the row
 * order. Each row must contain its samples and any intervening padding.
 * Start with a zeroed or owned mask. Success replaces it with tightly packed
 * top-down coverage, applying integer scaling, bitmap italic skew and the
 * requested horizontal bold overstrike. Failure leaves the mask intact. */
int mm_glyph_bitmap_prepare(const MMGlyphBitmap *, MMI32 scale, int italic, MMI32 overstrike, MMGlyphMask *);
void mm_glyph_mask_clear(MMGlyphMask *);

#ifdef __cplusplus
}
#endif
#endif
