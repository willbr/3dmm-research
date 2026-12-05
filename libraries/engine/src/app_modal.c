/* Application modal contexts converted from Kauai appb.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/app_modal.h"
#include <string.h>

int mm_app_modal_init(MMAppModal *modal, const MMStorageAllocator *allocator, int trash_unused)
{
    memset(modal, 0, sizeof(*modal));
    if (mm_storage_init(&modal->storage, allocator) != MM_STORAGE_OK)
        return 0;
    modal->storage.min_grow[0] = 128;
    modal->storage.min_grow[1] = 16;
    modal->frames.storage = &modal->storage;
    modal->frames.width = sizeof(MMAppModalFrame);
    modal->frames.free_count = -1;
    modal->frames.trash_unused = trash_unused;
    return 1;
}

static int cleanup_result(int status, int cleanup)
{
    return status >= 0 && cleanup < 0 ? cleanup : status;
}

static int release_frame(const MMAppModalFrame *frame, int status, const MMAppModalServices *host, void *context)
{
    if (frame->commands)
        status = cleanup_result(status, host->release_commands(context, frame->commands));
    if (frame->clock)
        status = cleanup_result(status, host->release_clock(context, frame->clock));
    return status;
}

static int take_context(MMAppModal *modal, MMAppModalFrame *saved, MMAppModalFrame *current,
                        const MMAppModalServices *host, void *context)
{
    if (!modal->frames.count || mm_array_pop(&modal->frames, saved) != MM_STORAGE_OK)
        return 0;
    host->snapshot(context, current);
    host->set_commands(context, saved->commands);
    host->set_clock(context, saved->clock);
    return 1;
}

void mm_app_modal_dispose(MMAppModal *modal, const MMAppModalServices *host, void *context)
{
    MMAppModalFrame saved, current;
    while (take_context(modal, &saved, &current, host, context))
    {
        if (!modal->frames.count)
            host->scale(context, saved.clock, saved.scale);
        modal->long_operations = saved.long_operations;
        release_frame(&current, 1, host, context);
    }
    mm_storage_dispose(&modal->storage);
}

static int activate(MMAppModal *modal, const MMAppModalFrame *old, const MMAppModalFrame *next,
                     const MMAppModalServices *host, void *context)
{
    int status = host->suspend(context, old->commands, 1);
    if (status > 0)
    {
        host->set_commands(context, next->commands);
        status = host->suspend(context, next->commands, 0);
        if (status > 0)
        {
            modal->long_operations = 0;
            status = host->scale(context, old->clock, 0);
            if (status > 0)
            {
                host->set_clock(context, next->clock);
                return 1;
            }
            modal->long_operations = old->long_operations;
        }
        status = cleanup_result(status, host->suspend(context, next->commands, 1));
        host->set_commands(context, old->commands);
    }
    return cleanup_result(status, host->suspend(context, old->commands, 0));
}

int mm_app_modal_push(MMAppModal *modal, void *requested, const MMAppModalServices *host, void *context)
{
    MMAppModalFrame old, next = {0};
    int status, registered;
    host->snapshot(context, &old);
    old.long_operations = modal->long_operations;
    if (mm_array_add(&modal->frames, &old, NULL) != MM_STORAGE_OK)
        return 0;

    status = host->acquire_commands(context, requested, &next.commands);
    if (status > 0)
        status = host->register_app(context, next.commands);
    registered = status > 0;
    if (registered)
        status = host->create_clock(context, &next.clock);
    if (status > 0)
        status = activate(modal, &old, &next, host, context);
    if (status > 0)
        return status;

    if (registered)
        status = cleanup_result(status, host->unregister_app(context, next.commands));
    status = release_frame(&next, status, host, context);
    mm_array_pop(&modal->frames, NULL);
    return status;
}

int mm_app_modal_pop(MMAppModal *modal, const MMAppModalServices *host, void *context)
{
    MMAppModalFrame saved, current;
    int status;
    if (!take_context(modal, &saved, &current, host, context))
        return 0;
    status = cleanup_result(1, host->suspend(context, current.commands, 1));
    status = cleanup_result(status, host->suspend(context, saved.commands, 0));
    status = cleanup_result(status, host->scale(context, saved.clock, saved.scale));
    modal->long_operations = saved.long_operations;
    return release_frame(&current, status, host, context);
}

static void frame_at(const MMAppModal *modal, MMU32 index, MMAppModalFrame *out)
{
    memcpy(out, modal->storage.buffers[0].data + index * sizeof(*out), sizeof(*out));
}

int mm_app_modal_top(const MMAppModal *modal, MMAppModalFrame *out)
{
    if (!modal->frames.count)
        return 0;
    frame_at(modal, modal->frames.count - 1, out);
    return 1;
}

int mm_app_modal_visit(const MMAppModal *modal, int (*visit)(void *, const MMAppModalFrame *), void *context)
{
    MMU32 index = modal->frames.count;
    while (index--)
    {
        MMAppModalFrame frame;
        int status;
        if (index >= modal->frames.count)
            continue;
        frame_at(modal, index, &frame);
        status = visit(context, &frame);
        if (status < 0)
            return status;
    }
    return 1;
}

int mm_app_modal_loop(MMAppModal *modal, int (*loop)(void *), void *context, long *result)
{
    int status, ended;
    modal->ending = 0;
    ++modal->loop_depth;
    status = loop(context);
    --modal->loop_depth;
    ended = modal->ending;
    modal->ending = 0;
    if (status < 0)
        return status;
    *result = modal->result;
    return ended;
}

void mm_app_modal_end(MMAppModal *modal, long result)
{
    modal->result = result;
    modal->ending = 1;
}

int mm_app_modal_begin_long_operation(MMAppModal *modal)
{
    return modal->long_operations++ == 0;
}

int mm_app_modal_end_long_operation(MMAppModal *modal, int all)
{
    if (modal->long_operations == 0)
        return 0;
    if (all)
        modal->long_operations = 0;
    else
        --modal->long_operations;
    return modal->long_operations == 0;
}

MMAppCursorSelection mm_app_modal_cursor(const MMAppModal *modal, void *normal, void *wait)
{
    MMAppCursorSelection cursor;
    cursor.wait = modal->long_operations > 0;
    cursor.custom = cursor.wait ? wait : normal;
    return cursor;
}
