/* Kidspace representation placement converted from Kauai kidspace.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/kidspace_placement.h"
#include "mm/kidspace_animation.h"
#include "mm/script_kidspace.h"
#include "mm/wide.h"

enum MMKidspacePlacementDeferral mm_kidspace_placement_defer(MMKidspacePlacement *placement, int defer)
{
    if (defer)
    {
        ++placement->defer_depth;
        return MM_KIDSPACE_PLACEMENT_KEEP;
    }
    if (placement->defer_depth <= 0)
        return MM_KIDSPACE_PLACEMENT_UNBALANCED;
    --placement->defer_depth;
    return placement->defer_depth == 0 && placement->dirty ? MM_KIDSPACE_PLACEMENT_REFRESH : MM_KIDSPACE_PLACEMENT_KEEP;
}

void mm_kidspace_placement_registration(const MMKidspacePlacement *placement, MMI32 left, MMI32 top,
                                        MMI32 *x, MMI32 *y)
{
    *x = mm_signed_word((MMU32)left + (MMU32)placement->registration_x);
    *y = mm_signed_word((MMU32)top + (MMU32)placement->registration_y);
}

void mm_kidspace_placement_release(MMKidspacePlacement *placement, const MMKidspacePlacementServices *host,
                                   void *context)
{
    if (placement->representation)
    {
        host->release(context, placement->representation);
        placement->representation = NULL;
    }
}

int mm_kidspace_placement_set(MMKidspacePlacement *placement, void *representation, MMI32 dx, MMI32 dy,
                              const MMKidspacePlacementServices *host, void *context)
{
    const int deferred = placement->defer_depth > 0;
    MMPixelRect bounds = {0, 0, 0, 0};
    MMPixelRect parent, position;
    MMU32 x, y;
    if (representation)
    {
        host->retain(context, representation);
        if (!host->stream(context, representation, placement->streaming) ||
            (!deferred && !host->measure(context, representation, placement->preferred_width,
                                         placement->preferred_height, &bounds)))
        {
            host->release(context, representation);
            return 0;
        }
    }
    mm_kidspace_placement_release(placement, host, context);
    placement->representation = representation;
    if (!host->parent_bounds(context, &parent))
        return 0;

    x = (MMU32)parent.left + (MMU32)placement->registration_x + (MMU32)dx;
    y = (MMU32)parent.top + (MMU32)placement->registration_y + (MMU32)dy;
    position.left = mm_signed_word(x + (MMU32)bounds.left);
    position.top = mm_signed_word(y + (MMU32)bounds.top);
    position.right = mm_signed_word(x + (MMU32)bounds.right);
    position.bottom = mm_signed_word(y + (MMU32)bounds.bottom);
    placement->registration_x = mm_signed_word((MMU32)0 - (MMU32)bounds.left);
    placement->registration_y = mm_signed_word((MMU32)0 - (MMU32)bounds.top);
    if (!host->position(context, &position))
        return 0;

    /* Positioning and rewinding can call back into the host. Read the
     * current representation again before starting playback. */
    if (!deferred && placement->representation &&
        (!host->rewind(context, placement->representation) ||
         (placement->representation && !host->play(context, placement->representation))))
        return 0;
    placement->dirty = deferred;
    return 1;
}

int mm_kidspace_placement_stream(MMKidspacePlacement *placement, int streaming,
                                 const MMKidspacePlacementServices *host, void *context)
{
    placement->streaming = streaming != 0;
    return !placement->representation || host->stream(context, placement->representation, placement->streaming);
}

int mm_kidspace_rep_change(MMKidspacePlacement *placement, MMKidspaceAnimation *animation, MMResourceCache *cache,
                           const MMResourceObject *descriptor, const MMKidspaceRepresentationRequest *request,
                           const MMKidspaceAnimationServices *scripts, const MMKidspaceRepresentationServices *host,
                           void *context, int *selected)
{
    MMI32 dx = request->dx, dy = request->dy;
    int status, animation_selected = 0, graphic_selected = 0;
    if (request->slot != MM_KIDSPACE_ANIMATION_NO_SLOT)
    {
        status = mm_kidspace_animation_select(animation, cache, descriptor->type, descriptor->number,
                                                request->slot, request->type, request->flags, scripts, context);
        if (status == MM_KIDSPACE_ANIMATION_OBJECT_GONE)
            return 0;
        if (status == MM_KIDSPACE_ANIMATION_ERROR)
            return -1;
        animation_selected = status == MM_KIDSPACE_ANIMATION_SELECTED;
        if (!animation_selected)
        {
            MMChunkAccess chunks = mm_resource_cache_chunks(cache);
            MMKidspaceRepresentationChoice choice;
            status = mm_kidspace_rep_select(&chunks, descriptor->type, descriptor->number, request->slot,
                                            request->type, (request->flags & MM_KIDSPACE_REP_FORCE_RESET) != 0,
                                            &host->selection, context, &choice);
            if (status == MM_KIDSPACE_SELECT_STOPPED)
                return -1;
            graphic_selected = status != MM_KIDSPACE_SELECT_UNAVAILABLE;
            if (status == MM_KIDSPACE_SELECT_LOADED)
            {
                status = host->install(context, choice.representation, dx, dy);
                host->release(context, choice.representation);
                if (status <= 0)
                    return status;
                placement->resource_type = choice.type;
                placement->resource_number = choice.number;
                dx = dy = 0;
            }
        }
    }

    if (dx || dy)
    {
        MMPixelRect bounds;
        status = host->bounds(context, &bounds);
        if (status <= 0)
            return status;
        bounds.left = mm_signed_word((MMU32)bounds.left + (MMU32)dx);
        bounds.right = mm_signed_word((MMU32)bounds.right + (MMU32)dx);
        bounds.top = mm_signed_word((MMU32)bounds.top + (MMU32)dy);
        bounds.bottom = mm_signed_word((MMU32)bounds.bottom + (MMU32)dy);
        status = host->position(context, &bounds);
        if (status <= 0)
            return status;
    }
    if (graphic_selected && (request->flags & MM_KIDSPACE_REP_KILL_ANIMATION))
        mm_kidspace_animation_end(animation, 1, scripts, context);
    if (request->flags & MM_KIDSPACE_REP_MOUSE_SOUND)
    {
        status = host->mouse_sound(context, request->slot);
        if (status <= 0)
            return status;
    }
    if (selected)
        *selected = animation_selected || graphic_selected;
    return 1;
}
