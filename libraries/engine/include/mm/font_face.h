/* Licensed under the MIT License. */
#ifndef MM_ENGINE_FONT_FACE_H
#define MM_ENGINE_FONT_FACE_H
#include "font_paint.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMFontText
{
    const void *data;
    size_t count;
    unsigned unit; /* One-byte ANSI or native-endian UTF-16. */
} MMFontText;

typedef struct MMFontFaceMetrics
{
    MMFontCellMetrics cell;
    MMI32 advance;
} MMFontFaceMetrics;

typedef struct MMFontFaceOps
{
    void (*close)(void *);
    int (*measure)(void *, MMFontText, MMFontFaceMetrics *);
    int (*rasterize)(void *, MMFontText, int opaque, MMFontMaskBuffer *);
    int (*paint32)(void *, MMFontText, const MMPixelSurface *, const MMFontPlacement *,
                   MMU32 ink, int mode, MMU32 paper, MMFontImageBuffer *); /* Optional. */
} MMFontFaceOps;

/* The provider owns this record and its state. Callbacks must not throw. */
typedef struct MMFontFace
{
    void *context;
    const MMFontFaceOps *ops;
} MMFontFace;

void mm_font_face_close(MMFontFace *);
int mm_font_face_measure(MMFontFace *, MMFontText, MMFontFaceMetrics *);
int mm_font_face_rasterize(MMFontFace *, MMFontText, int opaque, MMFontMaskBuffer *);

/* Paint on a borrowed XRGB32 surface. Output owns a separate patch and is
 * cleared on failure. Without a native paint callback, compose the masks. */
int mm_font_face_paint32(MMFontFace *, MMFontText, const MMPixelSurface *, const MMFontPlacement *,
                         MMU32 ink, int mode, MMU32 paper, MMFontImageBuffer *);

typedef void (*MMFontScratchChanged)(size_t previous_bytes, size_t current_bytes);

/* Paint and clip into a packed 16/24/32-bit surface. The destination is
 * preserved on failure. An optional observer reports scratch storage only. */
int mm_font_face_draw_packed(MMFontFace *, MMFontText, const MMPixelSurface *, const MMFontPlacement *,
                             MMU32 ink, int mode, MMU32 paper, const MMPixelRect *, const struct MMRegion *,
                             MMFontScratchChanged);

/* Measure and place a run, then request a mask if one is supplied. Placement
 * remains available if rasterization fails after successful layout. */
int mm_font_face_layout(MMFontFace *, MMFontText, MMI32 x, MMI32 y, int horizontal, int vertical,
                        int opaque, MMFontPlacement *, MMFontMaskBuffer *);

#ifdef __cplusplus
}
#endif
#endif
