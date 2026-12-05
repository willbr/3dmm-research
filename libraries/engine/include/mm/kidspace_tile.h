#ifndef MM_ENGINE_KIDSPACE_TILE_H
#define MM_ENGINE_KIDSPACE_TILE_H
#include "studio_resource.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMKidspaceTileAxis
{
    short parts[MM_KIDSPACE_TILE_PARTS];
    MMI32 extent, left_flex, right_flex;
} MMKidspaceTileAxis;

typedef struct MMKidspaceTileLayout
{
    MMKidspaceTileAxis horizontal, vertical;
} MMKidspaceTileLayout;

/* Initialize from a validated TILE record. */
void mm_kidspace_tile_init(MMKidspaceTileLayout *, const MMKidspaceTile *);
/* The preferred interior dimensions are nonnegative and less than 0x08000000.
 * Resizing rounds the left flex extent before assigning the remainder. */
void mm_kidspace_tile_resize(MMKidspaceTileLayout *, MMI32 width, MMI32 height);
void mm_kidspace_tile_content_bounds(const MMKidspaceTileLayout *, MMPixelRect *);
/* A bitmap's origin sets the registration point, scaled within each flex portion.
 * A null bitmap selects unregistered bounds. */
void mm_kidspace_tile_bounds(const MMKidspaceTileLayout *, const MMPixelRect *bitmap, MMPixelRect *);
/* Coordinates outside the displayed tile leave the zero-based source outputs intact. */
int mm_kidspace_tile_sample(const MMKidspaceTileLayout *, MMI32 x, MMI32 y, MMI32 *source_x, MMI32 *source_y);

#ifdef __cplusplus
}
#endif
#endif
