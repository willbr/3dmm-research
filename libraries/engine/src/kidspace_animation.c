/* Kidspace animation selection converted from Kauai kidspace.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/kidspace_animation.h"
#include "mm/script_kidspace.h"
#include "mm/script_resource.h"
#include "mm/wide.h"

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

void mm_kidspace_animation_delay(MMKidspaceAnimation *animation, MMU32 delay)
{
    if (delay)
        animation->delay = mm_signed_word(delay);
}

int mm_kidspace_animation_advance(MMKidspaceAnimation *animation, const MMKidspaceAnimationServices *host,
                                 const MMKidspaceAnimationFrameServices *frame, void *context)
{
    void *interpreter = animation->interpreter;
    MMU32 elapsed = 0;
    int status, finished = 0;
    if (!interpreter)
        return 1;
    frame->retain(context, interpreter);
    if (frame->defer(context, 1) < 0)
    {
        host->release(context, interpreter);
        return -1;
    }

    for (;;)
    {
        status = frame->resume(context, interpreter);
        if (!frame->alive(context))
        {
            host->release(context, interpreter);
            return status < 0 ? -1 : 0;
        }
        if (status < 0)
            break;
        if (!status || !animation->interpreter)
        {
            finished = animation->interpreter == interpreter;
            if (finished)
                mm_kidspace_animation_end(animation, 0, host, context);
            break;
        }
        /* A paused step can install a replacement. Catch-up still resumes
         * the interpreter pinned at entry while using the current settings. */
        if (!animation->no_slip)
        {
            status = frame->schedule(context, 0, animation->delay);
            break;
        }
        elapsed += (MMU32)(animation->delay > 1 ? animation->delay : 1);
        if (elapsed > frame->lateness(context))
        {
            status = frame->schedule(context, 1, mm_signed_word(elapsed));
            break;
        }
    }
    host->release(context, interpreter);
    if (finished)
    {
        status = frame->settle(context);
        if (!status || (status < 0 && !frame->alive(context)))
            return status;
    }
    return frame->defer(context, 0) < 0 || status < 0 ? -1 : 1;
}

enum MMKidspaceAlarmResult mm_kidspace_animation_alarm(const MMKidspaceAnimation *animation, MMI32 animation_clock,
                                                       MMI32 no_slip_clock, short state,
                                                       const MMI32 arguments[MM_KIDSPACE_ALARM_ARGUMENTS],
                                                       const MMKidspaceAlarmServices *host, void *context)
{
    MMU32 child;
    int status;
    if (arguments[0] == animation_clock || arguments[0] == no_slip_clock)
    {
        if (!animation->interpreter)
            return MM_KIDSPACE_ALARM_NO_ANIMATION;
        status = host->advance(context);
    }
    else
    {
        child = (MMU32)arguments[2];
        if (!child || child == MM_KIDSPACE_ANIMATION_NO_SLOT)
            child = ((MMU32)(unsigned short)state << 16) | MM_KIDSPACE_ALARM_SCRIPT_SLOT;
        status = host->run(context, child, arguments);
    }
    return status < 0 ? MM_KIDSPACE_ALARM_ERROR : MM_KIDSPACE_ALARM_HANDLED;
}
