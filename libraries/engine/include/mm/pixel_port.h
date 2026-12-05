#ifndef MM_ENGINE_PIXEL_PORT_H
#define MM_ENGINE_PIXEL_PORT_H
#include "pixel_raster.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMPixelCopyView
{
    const MMPixelRect *source, *target, *clip;
    const struct MMRegion *region;
} MMPixelCopyView;

typedef int (*MMPixelPortBlit)(const MMPixelImage *target, const MMPixelImage *source,
                               const MMPixelRect *source_rect, const MMPixelRect *target_rect,
                               const MMPixelRect *clips, size_t clip_count);

typedef struct MMPixelPortCopyServices
{
    void *context;
    int (*prepare)(void *); /* Realize palettes for the general copy. */
    void (*flush)(void *);
    MMPixelOverlap overlaps;
    MMPixelPortBlit blit;
} MMPixelPortCopyServices;

/* Legacy raw-index doubling uses the full drawable row pitch. Zero means
 * the geometry is ineligible. A clipped-away copy succeeds without flush. */
int mm_pixel_port_double_indexed(const MMPixelSurface *target, const MMPixelSurface *source,
                                 const MMPixelCopyView *, void (*flush)(void *), void *context);

/* Try the shared-palette doubling path, then the host's exact blit and
 * finally the overlap-safe packed sampler. If supplied, prepare runs once
 * before the general copy. Services must not throw. */
int mm_pixel_port_copy(const MMPixelImage *target, const MMPixelImage *source, const MMPixelCopyView *,
                       int shared_indexed_palette, const MMPixelPortCopyServices *);

/* Scroll CPU storage. Reversed rectangles retain the host fallback. The
 * legacy monochrome byte-edge order is used for port drawing. */
int mm_pixel_port_scroll(const MMPixelSurface *, const MMPixelRect *rectangle, MMI32 dx, MMI32 dy,
                         const MMPixelRect *clip, const struct MMRegion *, void (*flush)(void *), void *context);

#ifdef __cplusplus
}
#endif
#endif
