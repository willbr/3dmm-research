/* Licensed under the MIT License. */
#ifndef KAUAI_GRAPHICS_GDI_TRANSFER_H
#define KAUAI_GRAPHICS_GDI_TRANSFER_H
#include "mm/masked_bitmap.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMGdiCopySource
{
    void *context;
    void (*ensure_palette)(void *);
    int (*prepare)(void *, void **dc);
} MMGdiCopySource;

/* Return whether GDI was called. A submitted copy may read the source
 * until the next flush, regardless of the driver's return value. */
int mm_gdi_copy_pixels(void *dc, const MMPixelRect *destination, const MMPixelRect *source, const MMGdiCopySource *);
void mm_gdi_draw_dib(void *drawdib, void *dc, void *bitmap_info, const MMPixelRect *destination);
/* Scroll within these bounds as both the source and destination limit.
 * The selected DC clip supplies any further destination restriction. */
void mm_gdi_scroll(void *dc, const MMPixelRect *rectangle, MMI32 dx, MMI32 dy);

typedef enum MMGdiMaskedResult
{
    MM_GDI_MASKED_COMPLETE,
    MM_GDI_MASKED_SKIPPED,
    MM_GDI_MASKED_NO_SURFACE
} MMGdiMaskedResult;

typedef struct MMGdiTransferSurface
{
    void *owner, *dc;
    unsigned char *pixels;
    MMI32 pitch;
} MMGdiTransferSurface;

typedef struct MMGdiMaskedTransfer
{
    void *context;
    /* On success, transfer an offscreen surface to the caller. A failed
     * open cleans up any partial allocation before returning. */
    MMGdiMaskedResult (*open_surface)(const MMPixelRect *, int depth, MMGdiTransferSurface *);
    void (*upload_surface)(MMGdiTransferSurface *); /* Optional CPU mirror sync. */
    void (*surface_drawn)(void *surface_owner); /* Optional CPU mirror sync. */
    void (*close_surface)(void *surface_owner);
    void *(*clip_target)(void *);
    void (*flush)(void);
    void (*target_drawn)(void *);
} MMGdiMaskedTransfer;

/* Prepare a monochrome mask and indexed colour surface in sequence. The
 * target's current stretch mode applies to both passes. */
MMGdiMaskedResult mm_gdi_draw_masked(const MMMaskedBitmap *, const MMPixelRect *destination,
                                     const MMPixelRect *source, const MMGdiMaskedTransfer *);

#ifdef __cplusplus
}
#endif
#endif
