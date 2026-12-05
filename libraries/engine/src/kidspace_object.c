/* Kidspace graphic-object startup converted from Kauai kidspace.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/kidspace_object.h"
#include <stddef.h>

int mm_kidspace_object_bind(MMKidspaceOwner *owner, long parent_id, MMKidspaceObjectBinding *binding)
{
    MMResourceCache *cache = mm_kidspace_owner_binding(owner)->cache;
    const MMKidspaceDescriptor *descriptor;
    MMI32 parent = 0;
    if (!cache)
        return 0;

    descriptor = mm_kidspace_owner_descriptor(owner);
    if (parent_id >= -2147483647L - 1 && parent_id <= 2147483647L)
        parent = (MMI32)parent_id;
    mm_kidspace_location(descriptor, parent, &binding->location);
    binding->rectangular = (descriptor->kind & MM_KIDSPACE_OBJECT_RECTANGLE) != 0;
    binding->no_hit = (descriptor->kind & MM_KIDSPACE_OBJECT_NO_HIT) != 0;
    binding->no_child_hit = (descriptor->kind & MM_KIDSPACE_OBJECT_NO_CHILD_HIT) != 0;
    binding->no_slip = (descriptor->kind & MM_KIDSPACE_OBJECT_NO_SLIP) != 0;
    mm_kidspace_owner_retain(owner);
    mm_resource_cache_retain(cache);
    binding->owner = owner;
    binding->cache = cache;
    return 1;
}

int mm_kidspace_object_create(void *parent, long id, MMKidspaceOwner *descriptor,
                              const MMKidspaceObjectStartupServices *host, void *context, void **object)
{
    void *created = NULL;
    int status, discarded;
    if (!id)
        return MM_KIDSPACE_OBJECT_BAD_ID;
    status = host->allocate(context, parent, id, &created);
    if (status > 0)
        status = host->initialize(context, created, descriptor);
    if (status > 0)
    {
        status = host->enter(context, created, MM_KIDSPACE_OBJECT_INITIAL_STATE);
        if (!status)
            return MM_KIDSPACE_OBJECT_REMOVED;
    }
    if (status > 0)
        *object = created;
    else if (created)
    {
        discarded = host->discard(context, created);
        if (status == 0 && discarded < 0)
            status = discarded;
    }
    return status;
}

int mm_kidspace_object_set_z_plane(long *plane, long requested, void *object, const MMKidspaceZPlaneServices *host,
                                  void *context)
{
    void *sibling, *after = NULL;
    int status;
    if (*plane == requested)
        return 1;
    status = host->first(context, object, &sibling);
    if (status < 0)
        return status;
    for (; sibling; sibling = host->next(context, sibling))
    {
        long other_plane;
        status = host->read(context, sibling, &other_plane);
        if (status < 0)
            return status;
        if (status == 0)
            continue;
        if (other_plane <= requested)
            break;
        after = sibling;
    }
    if (after != object)
    {
        void *previous;
        status = host->previous(context, object, &previous);
        if (status < 0)
            return status;
        if (after != previous)
        {
            status = host->move(context, object, after);
            if (status < 0)
                return status;
            status = host->redraw(context, object);
            if (status < 0)
                return status;
        }
    }
    *plane = requested;
    return 1;
}
