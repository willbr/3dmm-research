#ifndef MM_ENGINE_KIDSPACE_BITMAP_H
#define MM_ENGINE_KIDSPACE_BITMAP_H
#include "masked_bitmap.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A representation owns one cache reference. Initialize once, then dispose. */
typedef struct MMKidspaceBitmap
{
    MMResourceCache *cache;
    MMU32 type, number;
    MMResourceBlockReader reader;
    int streaming;
} MMKidspaceBitmap;

void mm_kidspace_bitmap_init(MMKidspaceBitmap *, MMResourceCache *, MMU32 type, MMU32 number, MMResourceBlockReader);
void mm_kidspace_bitmap_dispose(MMKidspaceBitmap *);
/* Fetch the bitmap with an owned reference. Release with mm_masked_owner_release. */
MMMaskedOwner *mm_kidspace_bitmap_fetch(const MMKidspaceBitmap *);

enum { MM_KIDSPACE_BITMAP_MISSING = -1 };

/* Draw borrows the decoded bitmap for the call. The callback must not throw.
 * Only MBMP issues a draw, at the bitmap's unscaled local destination. */
typedef void (*MMKidspaceBitmapDraw)(void *context, MMMaskedOwner *, const MMPixelRect *destination);
int mm_kidspace_bitmap_draw(const MMKidspaceBitmap *, MMKidspaceBitmapDraw, void *context);
/* A missing resource reports MISSING and counts as a hit. Both MBMP and
 * MASK use their translated opaque pixels when the resource is present. */
int mm_kidspace_bitmap_hit(const MMKidspaceBitmap *, MMI32 x, MMI32 y);
/* Publish registered bounds or zero-based content bounds. A missing
 * resource reports MISSING and publishes a zero rectangle. */
int mm_kidspace_bitmap_bounds(const MMKidspaceBitmap *, int content, MMPixelRect *);

#ifdef __cplusplus
}
#endif
#endif
