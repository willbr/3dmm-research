/* Scene sorter policy converted from Studio scnsort.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/studio_scene_sorter.h"
#include "mm/graphics_transition.h"
#include <limits.h>

static const MMI32 transitions[MM_STUDIO_SORT_TRANSITION_COUNT] = {
    MM_GRAPHICS_MOVIE_CUT, MM_GRAPHICS_MOVIE_DISSOLVE, MM_GRAPHICS_MOVIE_FADE_BLACK, MM_GRAPHICS_MOVIE_FADE_WHITE
};

#define SORT_CALL(operation) s->effect(s->context, MM_STUDIO_SORT_##operation, request)

static int cleanup(const MMStudioSceneSortServices *s, MMStudioSceneSortRequest *request,
                   MMStudioSceneSortEffect effect, int result)
{
    int status = s->effect(s->context, effect, request);
    return result < 0 ? result : status < 0 ? status : result;
}

int mm_studio_scene_sorter_open(MMStudioSceneSorter *sorter, const MMStudioSceneSortServices *s)
{
    MMStudioSceneSortRequest storage = {0};
    MMStudioSceneSortRequest *request = &storage;
    int status = SORT_CALL(PREPARE_GRAPHICS);
    if (status > 0)
        status = SORT_CALL(ENTER_GRAPHICS);
    if (status > 0)
        status = SORT_CALL(ADD_ORIGINAL);
    if (status > 0)
        status = SORT_CALL(BIND_MOVIE);
    if (status <= 0)
        return cleanup(s, request, MM_STUDIO_SORT_RELEASE_GRAPHICS, status);
    sorter->count = request->count;
    sorter->current = request->current < 0 ? 0 : request->current;
    return 1;
}

static int clear_movie(const MMStudioSceneSortServices *s, MMStudioSceneSortRequest *request, int status)
{
    status = cleanup(s, request, MM_STUDIO_SORT_EMPTY_COMPOSITION, status);
    return cleanup(s, request, MM_STUDIO_SORT_RELEASE_MOVIE, status);
}

int mm_studio_scene_sorter_dispose(const MMStudioSceneSorter *sorter, const MMStudioSceneSortServices *s)
{
    MMStudioSceneSortRequest request = {0};
    int status = clear_movie(s, &request, 1);
    status = cleanup(s, &request, MM_STUDIO_SORT_RELEASE_GLASS, status);
    if (sorter->initialized)
    {
        request.enabled = 1;
        status = cleanup(s, &request, MM_STUDIO_SORT_ACCELERATORS, status);
    }
    if (sorter->error)
        status = cleanup(s, &request, MM_STUDIO_SORT_REPORT_ERROR, status);
    return status;
}

static int report_failure(MMStudioSceneSorter *sorter, const MMStudioSceneSortServices *s,
                          MMStudioSceneSortRequest *request, int status)
{
    if (status <= 0 && !sorter->error)
    {
        sorter->error = 1;
        status = cleanup(s, request, MM_STUDIO_SORT_QUEUE_CANCEL, status);
    }
    return status < 0 ? status : 1;
}

static int transition_button(MMI32 transition)
{
    int button;
    for (button = 0; button < MM_STUDIO_SORT_TRANSITION_COUNT; ++button)
        if (transitions[button] == transition)
            return button;
    return -1;
}

static void slot_ids(const MMStudioSceneSorter *sorter, long slot, MMStudioSceneSortRequest *request)
{
    request->frame = sorter->frame_base + slot * sorter->frame_stride;
    request->thumbnail_id = sorter->frame_base - 1 - slot;
}

static int draw_slot(const MMCompositeMovie *movie, long scene_index, const MMStudioSceneSortServices *s,
                     MMStudioSceneSortRequest *request)
{
    MMComposeScene scene;
    request->thumbnail = NULL;
    if (scene_index >= 0)
    {
        if (!mm_composite_scene(movie, (MMU32)scene_index, &scene) || scene.deleted)
            return 0;
        request->thumbnail = scene.thumbnail;
        request->button = transition_button(scene.transition);
    }
    return SORT_CALL(DRAW_SLOT);
}

static int draw_page(const MMStudioSceneSorter *sorter, const MMCompositeMovie *movie, int dragging,
                     const MMStudioSceneSortServices *s, MMStudioSceneSortRequest *request)
{
    long slot, index;
    int status;
    request->preview = 0;
    for (slot = 0; slot < sorter->page; ++slot)
    {
        slot_ids(sorter, slot, request);
        index = slot < sorter->count - sorter->top ? sorter->top + slot : -1;
        request->frame_state = index < 0 ? MM_STUDIO_SORT_DISABLED :
            index != sorter->current ? MM_STUDIO_SORT_ENABLED :
            dragging ? MM_STUDIO_SORT_DRAGGING : MM_STUDIO_SORT_SELECTED;
        status = draw_slot(movie, index, s, request);
        if (status <= 0)
            return status;
    }
    if (sorter->count > 0)
    {
        slot_ids(sorter, sorter->page, request);
        request->preview = 1;
        status = draw_slot(movie, sorter->current, s, request);
        if (status <= 0)
            return status;
    }
    request->frame = sorter->scroll_base;
    request->back = sorter->top > 0;
    request->forward = sorter->page < sorter->count - sorter->top;
    return SORT_CALL(ARROWS);
}

static int initialize(MMStudioSceneSorter *sorter, const MMCompositeMovie *movie, long frame_base,
                      long scroll_base, long stride, const MMStudioSceneSortServices *s,
                      MMStudioSceneSortRequest *request)
{
    long frames = 0;
    int status;
    if (sorter->initialized)
        return 0;
    sorter->initialized = 1;
    request->enabled = 0;
    status = SORT_CALL(ACCELERATORS);
    if (status <= 0)
        return report_failure(sorter, s, request, status);
    if (frame_base <= 0 || scroll_base == LONG_MAX || stride <= 0)
        return report_failure(sorter, s, request, 0);
    sorter->frame_base = frame_base;
    sorter->scroll_base = scroll_base;
    sorter->frame_stride = stride;
    for (;; ++frames)
    {
        if (frames > (LONG_MAX - frame_base) / stride)
            return report_failure(sorter, s, request, 0);
        slot_ids(sorter, frames, request);
        status = SORT_CALL(MAKE_SLOT);
        if (status == 0)
            break;
        if (status < 0 || status == MM_STUDIO_SORT_SLOT_FAILED)
            return report_failure(sorter, s, request, status < 0 ? status : 0);
    }
    if (frames < 2)
        return report_failure(sorter, s, request, 0);
    /* The last frame carries the drag preview. */
    sorter->page = frames - 1;
    sorter->top = sorter->current - sorter->current % sorter->page;
    return report_failure(sorter, s, request, draw_page(sorter, movie, 0, s, request));
}

static long scene_from_frame(const MMStudioSceneSorter *sorter, long frame, int insert)
{
    long offset, end = sorter->page * sorter->frame_stride;
    if (frame < sorter->frame_base)
        return -1;
    offset = frame - sorter->frame_base;
    if (offset > end || (!insert && offset == end))
        return -1;
    offset /= sorter->frame_stride;
    return offset < sorter->count - sorter->top ? sorter->top + offset : sorter->count;
}

static int selection(const MMStudioSceneSorter *sorter, int show, int dragging,
                     const MMStudioSceneSortServices *s, MMStudioSceneSortRequest *request)
{
    long slot = sorter->current - sorter->top;
    if (sorter->current >= sorter->count || slot < 0 || slot >= sorter->page)
        return 1;
    slot_ids(sorter, slot, request);
    request->frame_state = !show ? MM_STUDIO_SORT_ENABLED :
        dragging ? MM_STUDIO_SORT_DRAGGING : MM_STUDIO_SORT_SELECTED;
    return SORT_CALL(SHOW_SELECTION);
}

static int import_movie(MMStudioSceneSorter *sorter, const MMCompositeMovie *movie,
                        const MMStudioSceneSortServices *s, MMStudioSceneSortRequest *request)
{
    int status = SORT_CALL(PICK_IMPORT);
    if (status > 0)
        status = SORT_CALL(OPEN_IMPORT);
    if (status > 0)
    {
        request->count = sorter->count;
        status = SORT_CALL(ADD_IMPORT);
        if (status > 0)
        {
            sorter->count = request->count;
            status = report_failure(sorter, s, request, draw_page(sorter, movie, 0, s, request));
        }
    }
    return cleanup(s, request, MM_STUDIO_SORT_RELEASE_IMPORT, status < 0 ? status : 1);
}

static int dismiss(MMStudioSceneSorter *sorter, int accept, const MMStudioSceneSortServices *s,
                   MMStudioSceneSortRequest *request)
{
    int status = 1;
    if (accept)
    {
        request->enabled = 1;
        status = SORT_CALL(BUSY);
        if (status > 0)
        {
            status = SORT_CALL(APPLY);
            if (status <= 0)
                sorter->error = 1;
            else if (request->count > 0 && request->current != sorter->current)
            {
                request->current = sorter->current;
                status = cleanup(s, request, MM_STUDIO_SORT_SWITCH_SCENE, status);
            }
            status = cleanup(s, request, MM_STUDIO_SORT_CLEAR_UNDO, status);
            request->enabled = 0;
            status = cleanup(s, request, MM_STUDIO_SORT_BUSY, status);
        }
    }
    status = cleanup(s, request, MM_STUDIO_SORT_SCENE_TOOL, status);
    status = clear_movie(s, request, status);
    return cleanup(s, request, MM_STUDIO_SORT_RELEASE_GRAPHICS, status < 0 ? status : 1);
}

int mm_studio_scene_sorter_command(MMStudioSceneSorter *sorter, MMCompositeMovie *movie, MMStudioSceneSortCommand command,
                                   long first, long second, long third, const MMStudioSceneSortServices *s)
{
    MMStudioSceneSortRequest storage = {0};
    MMStudioSceneSortRequest *request = &storage;
    long index;
    int status, highlight;
    if (command == MM_STUDIO_SORT_INIT)
        return initialize(sorter, movie, first, second, third, s, request);
    if (command == MM_STUDIO_SORT_OK || command == MM_STUDIO_SORT_CANCEL)
        return dismiss(sorter, command == MM_STUDIO_SORT_OK, s, request);
    if (!sorter->page || sorter->error)
        return 1;
    switch (command)
    {
    case MM_STUDIO_SORT_SELECT:
        index = scene_from_frame(sorter, first, 0);
        if (index < 0 || index >= sorter->count)
            return 1;
        sorter->current = index;
        status = draw_page(sorter, movie, 0, s, request);
        if (status > 0)
            status = selection(sorter, 1, 0, s, request);
        return report_failure(sorter, s, request, status);
    case MM_STUDIO_SORT_INSERT:
        index = scene_from_frame(sorter, first, 1);
        if (index < 0 || sorter->count == 0)
            return 1;
        if (index != sorter->current)
        {
            if (!mm_composite_move_scene(movie, (MMU32)sorter->current, (MMU32)index))
                return report_failure(sorter, s, request, 0);
            sorter->current = index - (index > sorter->current);
        }
        break;
    case MM_STUDIO_SORT_SCROLL:
        if (first && first >= -sorter->top && first < sorter->count - sorter->top)
        {
            status = selection(sorter, 0, second != 0, s, request);
            if (status <= 0)
                return report_failure(sorter, s, request, status);
            sorter->top += first;
        }
        status = draw_page(sorter, movie, second != 0, s, request);
        status = report_failure(sorter, s, request, status);
        highlight = selection(sorter, 1, second != 0, s, request);
        return status < 0 ? status : report_failure(sorter, s, request, highlight);
    case MM_STUDIO_SORT_REMOVE:
        if (!sorter->count)
            return 1;
        if (!mm_composite_remove_scene(movie, (MMU32)sorter->current))
            return report_failure(sorter, s, request, 0);
        --sorter->count;
        if (sorter->count > 0 && sorter->current == sorter->count)
            --sorter->current;
        break;
    case MM_STUDIO_SORT_IMPORT:
        return import_movie(sorter, movie, s, request);
    case MM_STUDIO_SORT_TRANSITION:
        index = scene_from_frame(sorter, first, 0);
        if (index < 0 || index >= sorter->count || second < 1 || second > MM_STUDIO_SORT_TRANSITION_COUNT)
            return 1;
        request->frame = first;
        status = SORT_CALL(FIND_TRANSITION_FRAME);
        if (status <= 0)
            return status < 0 ? status : 1;
        request->button = (int)second - 1;
        if (!mm_composite_set_transition(movie, (MMU32)index, transitions[request->button]))
            return report_failure(sorter, s, request, 0);
        status = SORT_CALL(DRAW_TRANSITION);
        return status < 0 ? status : 1;
    default:
        return 0;
    }
    return report_failure(sorter, s, request, draw_page(sorter, movie, 0, s, request));
}

#undef SORT_CALL
