/* Licensed under the MIT License. */
#ifndef KAUAI_FONT_GDI_RASTER_H
#define KAUAI_FONT_GDI_RASTER_H
#include "mm/font_paint.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMGdiFace MMGdiFace;

typedef struct MMGdiText
{
    const void *data;
    size_t count;
    unsigned unit; /* One-byte ANSI or native-endian UTF-16. */
} MMGdiText;

/* Clone the borrowed HFONT. The face owns its fonts and drawing context. */
MMGdiFace *mm_gdi_face_open(void *native_font);
void mm_gdi_face_close(MMGdiFace *);

/* Counted text preserves embedded zeros. Failure leaves both outputs intact. */
int mm_gdi_face_measure(MMGdiFace *, MMGdiText, MMFontCellMetrics *, MMI32 *advance);

/* Allocators lend output storage and must not throw. Empty runs succeed
 * with zero bounds; failure leaves bounds intact. Ink and paper are RGB. */
int mm_gdi_face_rasterize(MMGdiFace *, MMGdiText, int opaque, MMGlyphBounds *, void *,
                          int (*allocate)(void *, size_t, int, MMGlyphPlanes *));
int mm_gdi_face_paint32(MMGdiFace *, MMGdiText, const MMPixelSurface *, const MMFontPlacement *,
                       MMU32 ink, int mode, MMU32 paper, MMPixelRect *, void *,
                       void *(*allocate)(void *, size_t));

#ifdef __cplusplus
}
#endif
#endif
