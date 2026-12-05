/* Windows clip selection moved from Kauai gfxwin.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "graphics_gdi_clip.h"
#include <windows.h>

/* The Windows port uses RC::Max (klwMin / 2 and klwMax / 2). */
static const MMPixelRect open_clip = {-1073741823L, -1073741823L, 1073741823L, 1073741823L};
static const MMPixelRect empty_clip = {0, 0, 0, 0};

static int empty(const MMPixelRect *rect)
{
    return rect->left >= rect->right || rect->top >= rect->bottom;
}

static int equal(const MMPixelRect *left, const MMPixelRect *right)
{
    return (left->left == right->left && left->top == right->top &&
            left->right == right->right && left->bottom == right->bottom) ||
           (empty(left) && empty(right));
}

static void intersect(MMPixelRect *rect, const MMPixelRect *bounds)
{
    mm_pixel_rect_intersect(rect, bounds);
    if (empty(rect))
        *rect = empty_clip;
}

void mm_gdi_clip_init(MMGdiClip *clip, void *native_dc)
{
    clip->rectangle = open_clip;
    clip->region_dirty = 0;
    SelectClipRgn(native_dc, NULL);
}

void mm_gdi_clip_invalidate(MMGdiClip *clip)
{
    clip->region_dirty = 1;
}

void mm_gdi_clip_set(MMGdiClip *clip, void *native_dc, const MMPixelRect *request,
                     const MMPixelRect *metafile_bounds, const MMRegion *region, MMGdiClipRegion ensure_region,
                     void *context)
{
    MMPixelRect rectangle = request ? *request : open_clip;
    MMPixelRect region_clip;
    const MMPixelRect *filter;

    if (metafile_bounds)
        intersect(&rectangle, metafile_bounds);
    if (!clip->region_dirty && equal(&rectangle, &clip->rectangle))
        return;

    filter = equal(&rectangle, &open_clip) ? NULL : &rectangle;
    if (clip->region_dirty || !equal(&clip->rectangle, &open_clip))
    {
        HRGN native_region = region && region->bands && ensure_region ? ensure_region(context) : NULL;
        SelectClipRgn(native_dc, native_region);
        if (region && !native_region)
        {
            region_clip = region->bounds;
            intersect(&region_clip, &rectangle);
            filter = &region_clip;
        }
    }
    if (filter)
        IntersectClipRect(native_dc, filter->left, filter->top, filter->right, filter->bottom);
    clip->rectangle = rectangle;
    clip->region_dirty = 0;
}
