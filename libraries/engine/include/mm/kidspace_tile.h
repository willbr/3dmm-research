#ifndef MM_ENGINE_KIDSPACE_TILE_H
#define MM_ENGINE_KIDSPACE_TILE_H
#include "kidspace_bitmap.h"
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

typedef int (*MMKidspaceTileDraw)(void *context, const MMPixelRect *clip, const MMPixelRect *destination);
/* Visit visible cells in draw order. Each callback receives its cell clip and
 * the full bitmap destination. Return zero to halt the walk. */
void mm_kidspace_tile_draw(const MMKidspaceTileLayout *, const MMPixelRect *bitmap, const MMPixelRect *clip,
                           MMKidspaceTileDraw, void *context);

typedef struct MMKidspaceTiledBitmap
{
    MMKidspaceTileLayout layout;
    MMKidspaceBitmap bitmap;
} MMKidspaceTiledBitmap;

/* Initialize from a validated TILE record. Dispose the owned bitmap with
 * mm_kidspace_bitmap_dispose. Loading remains lazy. */
void mm_kidspace_tiled_bitmap_init(MMKidspaceTiledBitmap *, const MMKidspaceTile *, MMResourceCache *,
                                   MMResourceBlockReader);
/* An outside point misses before lookup. A missing bitmap for an inside
 * point reports MISSING and counts as a hit. */
int mm_kidspace_tiled_bitmap_hit(const MMKidspaceTiledBitmap *, MMI32 x, MMI32 y);
/* A missing bitmap reports MISSING and supplies unregistered tile bounds. */
int mm_kidspace_tiled_bitmap_bounds(const MMKidspaceTiledBitmap *, MMPixelRect *);

/* Each callback borrows the same decoded bitmap. Return zero to stop the
 * walk. Callbacks must not throw. */
typedef int (*MMKidspaceTiledBitmapDraw)(void *context, MMMaskedOwner *, const MMPixelRect *clip,
                                        const MMPixelRect *destination);
/* A missing bitmap reports MISSING before testing the clip. Success means
 * the bitmap loaded, even when the clip excludes every cell. */
int mm_kidspace_tiled_bitmap_draw(const MMKidspaceTiledBitmap *, const MMPixelRect *clip,
                                  MMKidspaceTiledBitmapDraw, void *context);

#ifdef __cplusplus
}
#endif
#endif
