/* Kidspace object sound policy converted from Kauai kidspace.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/kidspace_sound.h"
#include "mm/sound_resource.h"

int mm_kidspace_sound_request(MMKidspaceObjectSound *sound, int mouse, MMU32 number,
                              const MMKidspaceObjectSoundServices *host, void *context)
{
    MMI32 *instance = mouse ? &sound->mouse : &sound->attached;
    if (mouse)
        sound->pending = 0;
    if (!host->available(context))
        return 1;
    if (*instance && host->stop(context, *instance) < 0)
        return -1;
    if (number == MM_KIDSPACE_SOUND_NO_CHUNK)
        *instance = 0;
    return 1;
}

int mm_kidspace_sound_defer(MMKidspaceObjectSound *sound, int enter, const MMKidspaceObjectSoundServices *host,
                           void *context)
{
    if (enter)
        ++sound->defer_depth;
    else
    {
        if (!sound->defer_depth)
            return 0;
        if (!--sound->defer_depth && sound->pending)
            return host->dispatch_mouse(context, sound->pending_type, sound->pending_number);
    }
    return 1;
}

int mm_kidspace_sound_slot(MMKidspaceObjectSound *sound, MMResourceCache *cache, const MMResourceObject *descriptor,
                          MMU32 slot, const MMKidspaceObjectSoundServices *host, void *context)
{
    MMChunkAccess chunks;
    MMU32 type = MM_SOUND_WAVE, number;
    if (!host->available(context))
        return 1;
    chunks = mm_resource_cache_chunks(cache);
    if (mm_chunk_link_number(&chunks, descriptor->type, descriptor->number, slot, type, &number) != MM_CHUNK_OK)
    {
        type = MM_SOUND_MIDI;
        if (mm_chunk_link_number(&chunks, descriptor->type, descriptor->number, slot, type, &number) != MM_CHUNK_OK)
            return 1;
    }
    if (!sound->defer_depth)
        return host->dispatch_mouse(context, type, number);
    sound->pending_type = type;
    sound->pending_number = number;
    sound->pending = 1;
    return 1;
}

void mm_kidspace_sound_dispose(const MMKidspaceObjectSound *sound, const MMKidspaceObjectSoundServices *host,
                               void *context)
{
    if (!host->available(context))
        return;
    if (sound->attached && host->stop(context, sound->attached) < 0)
        return;
    if (sound->mouse)
        host->stop(context, sound->mouse);
}
