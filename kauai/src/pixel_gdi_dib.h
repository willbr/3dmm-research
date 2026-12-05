/* Licensed under the MIT License. */
#ifndef KAUAI_PIXEL_GDI_DIB_H
#define KAUAI_PIXEL_GDI_DIB_H
#include "mm/pixel_storage.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMGdiDib
{
    void *bitmap;
    MMPixelSurface surface;
} MMGdiDib;

typedef struct MMGdiOffscreen
{
    void *dc;
    MMGdiDib dib;
} MMGdiOffscreen;

/* Stage a compatible DC and an unselected top-down bitmap using a temporary
 * screen DC. The palette callback is required at 4 and 8 bits. A null colour
 * table uses palette indices at those depths and black/white at 1 bit. */
int mm_gdi_offscreen_open(MMGdiOffscreen *, void *reference_dc, const MMPixelRect *, MMI32 depth,
                          const void *colours, MMI32 colour_count, int (*ensure_palette)(void));
void mm_gdi_offscreen_close(MMGdiOffscreen *);

/* Select into an owned memory DC and discard its previous bitmap. */
int mm_gdi_dib_select(const MMGdiDib *, void *dc);
/* Create and select a mirror for the CPU layout. Colours are a full RGBQUAD
 * table for indexed depths. Failure leaves the DC's bitmap and output intact. */
int mm_gdi_mirror_create(MMGdiDib *, void *dc, const MMPixelSurface *, const void *colours);
/* Release a deselected bitmap and clear the descriptor. */
void mm_gdi_dib_clear(MMGdiDib *);

#ifdef __cplusplus
}
#endif
#endif
