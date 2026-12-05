/* Licensed under the MIT License. */
#ifndef MM_ENGINE_GLYPH_BITMAP_H
#define MM_ENGINE_GLYPH_BITMAP_H
#include "types.h"
#include <stddef.h>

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

typedef struct MMGlyphLayout
{
    MMI32 pen, ascent, scale;
    int legacy_bold;
} MMGlyphLayout;

typedef struct MMGlyphPosition
{
    MMI32 x, y;
} MMGlyphPosition;

/* The pen and ascent are nonnegative pixel coordinates. The scale is positive
 * and the advance uses signed 26.6 units. The optional position uses the pen
 * before this glyph's advance. Pass NULL to measure without checking bearings.
 * Failure leaves the pen and position intact. */
int mm_glyph_layout_step(MMGlyphLayout *, long advance, MMI32 left, MMI32 top, MMGlyphPosition *);

typedef struct MMPositionedGlyph
{
    MMI32 x, y;
    const MMGlyphMask *mask;
} MMPositionedGlyph;

typedef struct MMGlyphRun
{
    MMI32 advance, ascent, cell_height;
    int opaque, underline;
    size_t count;
    const void *context;
    void (*glyph)(const void *, size_t, MMPositionedGlyph *);
} MMGlyphRun;

typedef struct MMGlyphBounds
{
    MMI32 left, top, width, height;
} MMGlyphBounds;

typedef struct MMGlyphPlanes
{
    unsigned char *coverage, *background;
} MMGlyphPlanes;

typedef struct MMFontMaskBuffer
{
    MMGlyphBounds bounds;
    MMGlyphPlanes planes;
    size_t bytes; /* Per plane, tightly packed. Coverage owns both planes. */
} MMFontMaskBuffer;

/* Start with a zeroed or owned buffer. Allocation replaces it with zeroed
 * planes and empty bounds. Failure preserves the old buffer. */
int mm_font_mask_allocate(void *, size_t bytes, int opaque, MMGlyphPlanes *);
void mm_font_mask_clear(MMFontMaskBuffer *);

/* Glyphs lend tightly packed masks and remain stable across both passes.
 * The allocator provides zeroed width-times-height planes, with a background
 * plane only for opaque runs. Empty bounds succeed without allocation.
 * Failure leaves the published bounds intact. Callbacks must not throw. */
int mm_glyph_run_compose(const MMGlyphRun *, MMGlyphBounds *,
                         void *, int (*allocate)(void *, size_t bytes, int opaque, MMGlyphPlanes *));

#ifdef __cplusplus
}
#endif
#endif
