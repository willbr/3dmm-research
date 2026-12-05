/* Licensed under the MIT License. */
#ifndef KAUAI_GRAPHICS_GDI_CLIP_H
#define KAUAI_GRAPHICS_GDI_CLIP_H
#include "mm/region.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMGdiClip
{
    MMPixelRect rectangle;
    int region_dirty;
} MMGdiClip;

typedef void *(*MMGdiClipRegion)(void *context);

void mm_gdi_clip_init(MMGdiClip *, void *native_dc);
void mm_gdi_clip_invalidate(MMGdiClip *);

/* Realize borrowed region geometry on the DC. The callback borrows a native
 * handle for a complex region. A failed realization uses the region bounds. */
void mm_gdi_clip_set(MMGdiClip *, void *native_dc, const MMPixelRect *request,
                     const MMPixelRect *metafile_bounds, const MMRegion *, MMGdiClipRegion, void *context);

#ifdef __cplusplus
}
#endif
#endif
