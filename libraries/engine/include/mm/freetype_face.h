/* Licensed under the MIT License. */
#ifndef MM_ENGINE_FREETYPE_FACE_H
#define MM_ENGINE_FREETYPE_FACE_H
#include "font_metrics.h"
#include "font_sources.h"
#include "glyph_bitmap.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMFreeTypeFace MMFreeTypeFace;

typedef struct MMFreeTypeRequest
{
    MMI32 pixels, face_index, bitmap_scale;
    int bold, italic, monochrome, legacy_cell;
    const MMFontCellMetrics *cell_override;
} MMFreeTypeRequest;

typedef struct MMFreeTypeRun
{
    MMFontCellMetrics cell;
    MMGlyphLayout layout;
    int byte_charmap;
} MMFreeTypeRun;

/* Family bytes are borrowed during each callback. The callback must not throw. */
int mm_freetype_inspect(const unsigned char *, size_t, int (*report)(void *, const MMFontSourceInfo *), void *);

/* The face borrows the font bytes until close. The request is read during open. */
MMFreeTypeFace *mm_freetype_open(const unsigned char *, size_t, const MMFreeTypeRequest *);
void mm_freetype_close(MMFreeTypeFace *);
void mm_freetype_begin_run(const MMFreeTypeFace *, MMFreeTypeRun *);

/* Pass both position and mask to render, or neither to measure. The mask must
 * be zeroed or owned. Failure leaves the layout, position and mask intact. */
int mm_freetype_glyph(MMFreeTypeFace *, MMU32 character, MMGlyphLayout *, MMGlyphPosition *, MMGlyphMask *);

#ifdef __cplusplus
}
#endif
#endif
