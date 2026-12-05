/* Kidspace world creation converted from Kauai kidworld.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/kidspace_world.h"
#include <stddef.h>

int mm_kidspace_world_parent(void *world, void *requested, MMKidspaceWorldContains contains, void *context,
                             void **parent)
{
    int status;
    if (requested)
    {
        status = contains(context, requested);
        if (status <= 0)
            return status < 0 ? status : MM_KIDSPACE_WORLD_BAD_PARENT;
    }
    *parent = requested ? requested : world;
    return MM_KIDSPACE_WORLD_READY;
}

int mm_kidspace_world_create(void *world, void *parent, long id, MMU32 number,
                             const MMKidspaceWorldServices *host, void *context, void **object)
{
    MMKidspaceOwner *descriptor = NULL;
    void *created = NULL;
    int status, released;
    status = mm_kidspace_world_parent(world, parent, host->contains, context, &parent);
    if (status <= 0)
        return status;

    if (id == 0)
    {
        status = host->unique_handler(context, &id);
        if (status <= 0)
            return status;
    }
    else
    {
        status = host->handler_exists(context, id);
        if (status != 0)
            return status < 0 ? status : MM_KIDSPACE_WORLD_DUPLICATE_ID;
    }

    status = host->fetch_descriptor(context, number, &descriptor);
    if (status > 0)
        status = host->create_object(context, parent, id, descriptor, &created);
    if (descriptor)
    {
        released = host->release_descriptor(context, descriptor);
        if (status >= 0 && released < 0)
            status = released;
    }
    if (status > 0)
        *object = created;
    return status;
}
