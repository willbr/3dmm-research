/* Theater policy converted from Studio tatr.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/studio_theater.h"

#define THEATER_CALL(action) s->effect(s->context, MM_STUDIO_THEATER_##action, request)

static int cleanup(const MMStudioTheaterServices *s, MMStudioTheaterRequest *request,
                   MMStudioTheaterEffect effect, int result)
{
    int status = s->effect(s->context, effect, request);
    return result >= 0 && status < 0 ? status : result;
}

int mm_studio_theater_open(MMI32 parent, int already_open, const MMStudioTheaterServices *s)
{
    MMStudioTheaterRequest storage = {0};
    MMStudioTheaterRequest *request = &storage;
    int status;
    if (already_open)
        return cleanup(s, request, MM_STUDIO_THEATER_DUPLICATE, 0);
    request->value = parent;
    status = THEATER_CALL(CREATE);
    request->value = status > 0;
    return cleanup(s, request, MM_STUDIO_THEATER_OPEN_COMPLETED, status);
}

static int end_busy(const MMStudioTheaterServices *s, MMStudioTheaterRequest *request, int status)
{
    request->value = 0;
    return cleanup(s, request, MM_STUDIO_THEATER_BUSY, status);
}

static int purge_files(const MMStudioTheaterServices *s, MMStudioTheaterRequest *request)
{
    int status;
    request->value = 1;
    status = THEATER_CALL(BUSY);
    if (status <= 0)
        return status;
    return end_busy(s, request, THEATER_CALL(PURGE_FILES));
}

static int close_current(const MMStudioTheaterServices *s, MMStudioTheaterRequest *request)
{
    int status = THEATER_CALL(HAS_MOVIE);
    if (status <= 0)
        return status < 0 ? status : 1;
    status = THEATER_CALL(CLOSE_VIEW);
    if (status <= 0)
        return status;
    return THEATER_CALL(RELEASE_MOVIE);
}

static int load_movie(const MMStudioTheaterServices *s, MMStudioTheaterRequest *request)
{
    int status;
    if (s->purge_cached_files)
    {
        status = close_current(s, request);
        if (status > 0)
            status = purge_files(s, request);
        if (status <= 0)
            return status;
    }
    status = THEATER_CALL(OPEN_MOVIE);
    if (status <= 0)
        return status;
    status = THEATER_CALL(RELEASE_CLIENT);
    if (status <= 0)
        return status;
    status = THEATER_CALL(NEW_VIEW);
    if (status <= 0)
        return status;
    request->pending_movie = 1;
    status = THEATER_CALL(HAS_SCENES);
    if (status > 0)
    {
        request->value = 0;
        status = THEATER_CALL(SWITCH_SCENE);
        if (status == 0)
            return status;
    }
    if (status < 0)
        return status;
    request->pending_movie = 0;
    if (!s->purge_cached_files)
    {
        status = close_current(s, request);
        if (status <= 0)
            return status;
    }
    return THEATER_CALL(PUBLISH_MOVIE);
}

int mm_studio_theater_load(const MMStudioTheaterServices *s)
{
    MMStudioTheaterRequest storage = {0};
    MMStudioTheaterRequest *request = &storage;
    int status = THEATER_CALL(NEW_CLIENT);
    int busy = 0;
    if (status > 0)
        status = THEATER_CALL(READ_PORTFOLIO);
    if (status > 0)
    {
        request->value = 1;
        status = THEATER_CALL(BUSY);
        if (status > 0)
        {
            busy = 1;
            status = load_movie(s, request);
        }
    }
    if (status <= 0)
    {
        status = cleanup(s, request, MM_STUDIO_THEATER_RELEASE_CLIENT, status);
        status = cleanup(s, request, MM_STUDIO_THEATER_DISCARD_MOVIE, status);
    }
    if (busy)
        status = end_busy(s, request, status);
    request->value = status > 0;
    return cleanup(s, request, MM_STUDIO_THEATER_LOAD_COMPLETED, status);
}

static int rewind_scene(void *request, const MMSceneRuntimeServices *runtime)
{
    (void)request;
    return mm_scene_goto(runtime->events.owner->data.firstFrame, runtime);
}

int mm_studio_theater_control(MMStudioTheaterCommand command, const MMStudioTheaterServices *s)
{
    MMStudioTheaterRequest storage = {0};
    MMStudioTheaterRequest *request = &storage;
    int status = THEATER_CALL(HAS_MOVIE);
    if (status <= 0)
        return status;
    if (command == MM_STUDIO_THEATER_REWIND)
    {
        status = THEATER_CALL(HAS_SCENES);
        if (status > 0)
            status = THEATER_CALL(STOP_SOUNDS);
        if (status > 0)
            status = THEATER_CALL(SWITCH_SCENE);
        if (status > 0)
            status = s->with_scene_runtime(s->context, rewind_scene, NULL);
        return status;
    }
    if (command == MM_STUDIO_THEATER_PLAY)
    {
        status = THEATER_CALL(SHOW_VIEW);
        if (status <= 0)
            return status;
    }
    status = THEATER_CALL(IS_PLAYING);
    if (status < 0)
        return status;
    if ((status > 0) == (command == MM_STUDIO_THEATER_PLAY))
        return 1;
    return THEATER_CALL(TOGGLE_PLAY);
}

int mm_studio_theater_dispose(const MMStudioTheaterServices *s)
{
    MMStudioTheaterRequest storage = {0};
    MMStudioTheaterRequest *request = &storage;
    int status = THEATER_CALL(RELEASE_MOVIE);
    if (s->purge_cached_files)
    {
        int purged = purge_files(s, request);
        if (status >= 0)
            status = purged;
    }
    return status;
}

#undef THEATER_CALL
