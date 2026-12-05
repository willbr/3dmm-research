/* Licensed under the MIT License. */
#ifndef MM_ENGINE_FREETYPE_FACE_H
#define MM_ENGINE_FREETYPE_FACE_H
#include "font_face.h"
#include "font_sources.h"
#include "glyph_bitmap.h"
#include "text.h"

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

typedef struct MMFreeTypeData
{
    const unsigned char *bytes;
    size_t size;
    void *owner;
    void (*release)(void *);
} MMFreeTypeData;

/* Family bytes are borrowed during each callback. The callback must not throw. */
int mm_freetype_inspect(const unsigned char *, size_t, int (*report)(void *, const MMFontSourceInfo *), void *);

/* The face borrows the font bytes until close. The request is read during open. */
MMFreeTypeFace *mm_freetype_open(const unsigned char *, size_t, const MMFreeTypeRequest *);
/* A descriptor with a release callback is cleared and consumed even on failure.
 * The callback runs after the face stops using the bytes and must not throw. */
MMFreeTypeFace *mm_freetype_open_owned(MMFreeTypeData *, const MMFreeTypeRequest *);
/* Consume a C-owned font file buffer, including on failure. */
MMFreeTypeFace *mm_freetype_open_bytes(MMFontBytes *, const MMFreeTypeRequest *);
/* Use the source's collection index and retain independently owned font bytes. */
MMFreeTypeFace *mm_freetype_open_source(const MMFontSource *, const MMFreeTypeRequest *);
/* Open a monochrome source with legacy cell metrics and an unscaled bitmap. */
MMFreeTypeFace *mm_freetype_open_legacy_source(const MMFontSource *, MMI32 pixels, int bold, int italic);
void mm_freetype_close(MMFreeTypeFace *);
void mm_freetype_begin_run(const MMFreeTypeFace *, MMFreeTypeRun *);

/* Pass both position and mask to render, or neither to measure. The mask must
 * be zeroed or owned. Failure leaves the layout, position and mask intact. */
int mm_freetype_glyph(MMFreeTypeFace *, MMU32 character, MMGlyphLayout *, MMGlyphPosition *, MMGlyphMask *);

typedef MMFontText MMFreeTypeText;
typedef MMFontFaceMetrics MMFreeTypeMetrics;

/* Transfer an open FreeType face into the shared font interface. The text
 * host is borrowed until close. Close the returned handle through the interface. */
MMFontFace *mm_freetype_bind_face(MMFreeTypeFace *, const MMTextHost *, int underline);

/* On failure, publish the face's cell metrics with zero advance. */
int mm_freetype_measure(MMFreeTypeFace *, const MMTextHost *, const MMFreeTypeText *, MMFreeTypeMetrics *);

/* Decode, position and compose a run. The allocator provides zeroed planes
 * as for mm_glyph_run_compose and must not throw. Failure leaves bounds intact.
 * Temporary glyph masks are released before returning, including on failure. */
int mm_freetype_rasterize(MMFreeTypeFace *, const MMTextHost *, const MMFreeTypeText *, int opaque, int underline,
                          MMGlyphBounds *, void *, int (*allocate)(void *, size_t, int, MMGlyphPlanes *));

/* Replace an owned mask with the rendered run, or empty it on failure. */
int mm_freetype_rasterize_owned(MMFreeTypeFace *, const MMTextHost *, const MMFreeTypeText *,
                                int opaque, int underline, MMFontMaskBuffer *);

#ifdef __cplusplus
}
#endif
#endif
