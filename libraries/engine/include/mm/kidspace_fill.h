#ifndef MM_ENGINE_KIDSPACE_FILL_H
#define MM_ENGINE_KIDSPACE_FILL_H
#include "studio_resource.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMKidspaceFillLayout
{
    MMPixelRect natural;
    MMI32 width, height;
    int paints;
} MMKidspaceFillLayout;

void mm_kidspace_fill_init(MMKidspaceFillLayout *, const MMKidspaceFill *);
/* Zero restores the resource's natural size on that axis. */
void mm_kidspace_fill_resize(MMKidspaceFillLayout *, MMI32 width, MMI32 height);
/* Registered bounds center the fitted rectangle on the resource rectangle. */
void mm_kidspace_fill_bounds(const MMKidspaceFillLayout *, MMPixelRect *);
void mm_kidspace_fill_content_bounds(const MMKidspaceFillLayout *, MMPixelRect *);
int mm_kidspace_fill_contains(const MMKidspaceFillLayout *, MMI32 x, MMI32 y);
/* Publish the intersection with the clip for a drawable fill. Leave the
 * output intact if the clip misses or both inks are clear. */
int mm_kidspace_fill_draw_rect(const MMKidspaceFillLayout *, const MMPixelRect *clip, MMPixelRect *);

#ifdef __cplusplus
}
#endif
#endif
