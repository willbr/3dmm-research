#ifndef MM_CAPTION_RASTER_H
#define MM_CAPTION_RASTER_H

#include "caption_runs.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMCaptionRasterCache
{
    struct MMCaptionRasterEntry **entries;
    size_t count, capacity, bytes;
} MMCaptionRasterCache;

enum { MM_CAPTION_RASTER_OK, MM_CAPTION_RASTER_METRICS,
       MM_CAPTION_RASTER_SOURCE, MM_CAPTION_RASTER_MEMORY };

void mm_caption_raster_clear(MMCaptionRasterCache *);
/* Start with a zeroed cache. Scale exceeds one and the budget is fixed for the
 * cache's lifetime. Success lends the mask planes until the next cache mutation.
 * Failure leaves the existing cache and output unchanged. Present source planes
 * contain pitch times height bytes. */
int mm_caption_raster_get(MMCaptionRasterCache *, const MMCaptionRun *, int scale,
                              size_t budget, const MMCaptionFonts *, MMCaptionRaster *);

#ifdef __cplusplus
}
#endif
#endif
