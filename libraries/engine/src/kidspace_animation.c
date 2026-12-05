/* Kidspace animation selection converted from Kauai kidspace.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/kidspace_animation.h"
#include "mm/script_kidspace.h"
#include "mm/script_resource.h"

void mm_kidspace_animation_release(MMKidspaceAnimation *animation, const MMKidspaceAnimationServices *host,
                                  void *context)
{
    if (animation->interpreter)
    {
        host->release(context, animation->interpreter);
        animation->interpreter = NULL;
    }
}

void mm_kidspace_animation_end(MMKidspaceAnimation *animation, int forget_slot,
                              const MMKidspaceAnimationServices *host, void *context)
{
    mm_kidspace_animation_release(animation, host, context);
    host->clear_alarms(context);
    if (forget_slot)
        animation->slot = MM_KIDSPACE_ANIMATION_NO_SLOT;
}

enum MMKidspaceAnimationResult mm_kidspace_animation_select(MMKidspaceAnimation *animation, MMResourceCache *cache,
                                                             MMU32 descriptor_type, MMU32 descriptor_number,
                                                             MMU32 slot, MMU32 type, MMU32 flags,
                                                             const MMKidspaceAnimationServices *host, void *context)
{
    MMChunkAccess chunks;
    MMU32 number;
    MMCompiledScript *script = NULL;
    void *interpreter = NULL;
    int status;
    if (slot == MM_KIDSPACE_ANIMATION_NO_SLOT || (flags & MM_KIDSPACE_REP_SKIP_ANIMATION) ||
        (type && type != MM_KIDSPACE_TAG_ANIMATION))
        return MM_KIDSPACE_ANIMATION_UNAVAILABLE;
    if (animation->slot == slot && !(flags & MM_KIDSPACE_REP_FORCE_RESET))
        return MM_KIDSPACE_ANIMATION_SELECTED;
    chunks = mm_resource_cache_chunks(cache);
    if (mm_chunk_link_number(&chunks, descriptor_type, descriptor_number, slot, MM_KIDSPACE_TAG_ANIMATION,
                             &number) != MM_CHUNK_OK)
        return MM_KIDSPACE_ANIMATION_UNAVAILABLE;

    status = host->fetch(context, MM_KIDSPACE_TAG_ANIMATION, number, &script);
    if (status > 0)
        status = host->create(context, &interpreter);
    if (status > 0)
        status = host->attach(context, interpreter, script);
    if (status <= 0)
    {
        if (!status)
            host->attach_failed(context);
        if (interpreter)
            host->release(context, interpreter);
        mm_script_release(script);
        return status < 0 ? MM_KIDSPACE_ANIMATION_ERROR : MM_KIDSPACE_ANIMATION_UNAVAILABLE;
    }

    mm_script_release(script);
    if (animation->interpreter)
        mm_kidspace_animation_end(animation, 0, host, context);
    animation->interpreter = interpreter;
    animation->slot = slot;
    status = host->advance(context);
    if (status < 0)
        return MM_KIDSPACE_ANIMATION_ERROR;
    return status ? MM_KIDSPACE_ANIMATION_SELECTED : MM_KIDSPACE_ANIMATION_OBJECT_GONE;
}
