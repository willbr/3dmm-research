/* Packed port transfer setup moved from Kauai gfx_pixels.cpp and gfx_port.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/pixel_port.h"
#include "mm/indexed_display.h"
#include "mm/region.h"
#include <stdlib.h>
#include <string.h>

int mm_pixel_port_double_indexed(const MMPixelSurface *target, const MMPixelSurface *source,
                                 const MMPixelCopyView *view, void (*flush)(void *), void *context)
{
    MMPixelRect bounds, cropped, clip;
    MMPixelSurface from, to;
    int mode;

    if (target->depth != 8 || source->depth != 8)
        return 0;
    bounds.left = bounds.top = 0;
    bounds.right = source->width;
    bounds.bottom = source->height;
    mode = mm_indexed_double_plan(&bounds, view->source, view->target, view->clip, &cropped, &clip);
    if (mode == MM_DOUBLE_UNAVAILABLE)
        return 0;
    if (mode == MM_DOUBLE_CLIPPED)
        return 1;

    if (flush)
        flush(context);
    from = *source;
    to = *target;
    from.width = from.pitch;
    to.width = to.pitch;
    mm_indexed_double_draw(&to, &from, &cropped, view->target->left, view->target->top,
                           mode == MM_DOUBLE_BOTH, &clip, view->region);
    return 1;
}

typedef struct BlitClips
{
    MMPixelRect local[8];
    MMPixelRect *items;
    size_t count, capacity;
} BlitClips;

static int collect_clip(void *context, const MMPixelRect *clip)
{
    BlitClips *clips = context;
    MMPixelRect *items;
    size_t capacity;

    if (clips->count == clips->capacity)
    {
        if (clips->capacity > ((size_t)-1 / sizeof(*items)) / 2)
            return 0;
        capacity = clips->capacity * 2;
        if (clips->items == clips->local)
        {
            items = malloc(capacity * sizeof(*items));
            if (items)
                memcpy(items, clips->local, sizeof(clips->local));
        }
        else
            items = realloc(clips->items, capacity * sizeof(*items));
        if (!items)
            return 0;
        clips->items = items;
        clips->capacity = capacity;
    }
    clips->items[clips->count++] = *clip;
    return 1;
}

static int try_blit(const MMPixelImage *target, const MMPixelImage *source, const MMPixelCopyView *view,
                    MMPixelPortBlit blit)
{
    MMPixelRect area;
    MMI32 sw, sh, tw, th;
    BlitClips clips;
    int done;

    if (!blit || (source->surface.depth != 8 && source->surface.depth != 32) ||
        (target->surface.depth != 8 && target->surface.depth != 32) ||
        !mm_pixel_rect_extent(view->source, &sw, &sh) || !mm_pixel_rect_extent(view->target, &tw, &th) ||
        !sw || !sh || sw != tw || sh != th)
        return 0;

    area.left = area.top = 0;
    area.right = target->surface.width;
    area.bottom = target->surface.height;
    mm_pixel_rect_intersect(&area, view->target);
    if (view->clip)
        mm_pixel_rect_intersect(&area, view->clip);
    if (area.left >= area.right || area.top >= area.bottom)
        return 1;

    clips.items = clips.local;
    clips.count = 0;
    clips.capacity = sizeof(clips.local) / sizeof(*clips.local);
    done = mm_region_visit_rectangles(view->region, &area, collect_clip, &clips) &&
           (!clips.count || blit(target, source, view->source, view->target, clips.items, clips.count));
    if (clips.items != clips.local)
        free(clips.items);
    return done;
}

int mm_pixel_port_copy(const MMPixelImage *target, const MMPixelImage *source, const MMPixelCopyView *view,
                       int shared_indexed_palette, const MMPixelPortCopyServices *services)
{
    if (!target->surface.pixels || !source->surface.pixels)
        return 0;
    if (shared_indexed_palette && mm_pixel_port_double_indexed(&target->surface, &source->surface, view,
                                                                services->flush, services->context))
        return 1;
    if (services->prepare && !services->prepare(services->context))
        return 0;
    if (services->flush)
        services->flush(services->context);
    if (try_blit(target, source, view, services->blit))
        return 1;
    return mm_pixel_copy(target, source, view->source, view->target, view->clip, view->region,
                         MM_PIXEL_COPY_ALLOW_EMPTY | MM_PIXEL_COPY_NEAR_SIZE, services->overlaps);
}

int mm_pixel_port_scroll(const MMPixelSurface *surface, const MMPixelRect *rectangle, MMI32 dx, MMI32 dy,
                         const MMPixelRect *clip, const struct MMRegion *region, void (*flush)(void *), void *context)
{
    if (!surface->pixels || rectangle->left > rectangle->right || rectangle->top > rectangle->bottom)
        return 0;
    if (flush)
        flush(context);
    return mm_pixel_scroll(surface, rectangle, dx, dy, clip, region, 1);
}
