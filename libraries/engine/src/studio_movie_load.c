/* Studio movie replacement converted from studio.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/studio_movie_load.h"
#include <stddef.h>

#define LOAD_CALL(action, value) s->effect(s->context, MM_STUDIO_MOVIE_##action, value)

static int finish(const MMStudioMovieLoadServices *s, MMStudioMovieLoadEffect effect, int value, int status)
{
    int cleanup = s->effect(s->context, effect, value);
    return status >= 0 && cleanup < 0 ? cleanup : status;
}

static int install(const MMStudioMovieLoadServices *s)
{
    static const MMStudioMovieLoadEffect controls[] = {
        MM_STUDIO_MOVIE_BIND_SCROLLBARS, MM_STUDIO_MOVIE_RESET_TOOL, MM_STUDIO_MOVIE_UPDATE_ROLL_CALL,
        MM_STUDIO_MOVIE_OPEN_SETTINGS, MM_STUDIO_MOVIE_REFRESH_TOOLS
    };
    size_t index;
    int status = LOAD_CALL(BIND, 0);
    if (status <= 0)
        return status;
    status = LOAD_CALL(NEW_VIEW, 0);
    if (status <= 0)
        return status;
    status = LOAD_CALL(SET_TITLE, 0);
    if (status >= 0)
        status = LOAD_CALL(SET_THUMB_PALETTE, 0);
    if (status >= 0)
        status = LOAD_CALL(HAS_SCENES, 0);
    if (status < 0)
        return status;
    if (status > 0)
    {
        status = LOAD_CALL(SELECT_SCENE, 0);
        if (status <= 0)
            return status;
        status = LOAD_CALL(ENABLE_CONTENT_TOOLS, 0);
        if (status < 0)
            return status;
    }
    for (index = 0; index < sizeof(controls) / sizeof(controls[0]); ++index)
    {
        status = s->effect(s->context, controls[index], 0);
        if (status < 0)
            return status;
    }
    return MM_STUDIO_MOVIE_LOADED;
}

static int commit_loaded_movie(const MMStudioMovieLoadServices *s)
{
    int status = LOAD_CALL(COMMIT_CONTAINER, 0);
    if (status > 0)
        status = LOAD_CALL(DROP_BROWSERS, 0);
    if (status >= 0)
        status = LOAD_CALL(HAS_SCENES, 0);
    if (status > 0)
        status = LOAD_CALL(SHOW_SCENE_TOOLS, 0);
    return status < 0 ? status : MM_STUDIO_MOVIE_LOADED;
}

static int replace(int adopted, int selected_file, const MMStudioMovieLoadServices *s)
{
    int status, installed = 0;
    int has_current = LOAD_CALL(HAS_CURRENT, 0);
    if (has_current < 0)
        return finish(s, MM_STUDIO_MOVIE_DROP_CANDIDATE, 0, has_current);
    if (!adopted && has_current)
    {
        status = LOAD_CALL(QUERY_CLOSE, 0);
        if (status <= 0)
            return status < 0 ? status : MM_STUDIO_MOVIE_LOAD_CANCELED;
        status = LOAD_CALL(FLUSH, 0);
        if (status < 0)
            return status;
    }
    status = LOAD_CALL(KEEP_LIGHTS, 1);
    if (status > 0 && !adopted)
        status = LOAD_CALL(CREATE, selected_file);
    if (status > 0)
    {
        status = LOAD_CALL(BUSY, 1);
        if (status > 0)
        {
            status = install(s);
            installed = status > 0;
            if (!installed)
                status = finish(s, MM_STUDIO_MOVIE_ROLL_BACK, 0, status);
            status = finish(s, MM_STUDIO_MOVIE_BUSY, 0, status);
        }
    }
    if (status > 0 && !adopted)
        status = commit_loaded_movie(s);
    status = finish(s, MM_STUDIO_MOVIE_DROP_CANDIDATE, 0, status);
    status = finish(s, MM_STUDIO_MOVIE_KEEP_LIGHTS, 0, status);
    if (installed)
        status = finish(s, MM_STUDIO_MOVIE_RETIRE_PREVIOUS, 0, status);
    return status;
}

static int purge_files(const MMStudioMovieLoadServices *s)
{
    int status = LOAD_CALL(BUSY, 1);
    if (status <= 0)
        return status;
    status = LOAD_CALL(PURGE_FILES, 0);
    return finish(s, MM_STUDIO_MOVIE_BUSY, 0, status);
}

int mm_studio_movie_load(int selected_file, const MMStudioMovieLoadServices *s)
{
    int status;
    if (!s->clear_files_before_open)
        return replace(0, selected_file, s);
    status = replace(0, 0, s);
    if (status != MM_STUDIO_MOVIE_LOADED)
        return status;
    status = purge_files(s);
    if (status <= 0)
        return status;
    return selected_file ? replace(0, 1, s) : MM_STUDIO_MOVIE_LOADED;
}

int mm_studio_movie_adopt(const MMStudioMovieLoadServices *s)
{
    return replace(1, 0, s);
}

int mm_studio_movie_new_command(int show_cast, const MMStudioMovieLoadServices *s)
{
    int status;
    if (!show_cast)
        return mm_studio_movie_load(0, s);
    status = LOAD_CALL(DISARM_CAST, 0);
    if (status >= 0)
        status = LOAD_CALL(FIND_CAST, 0);
    if (status > 0)
        status = mm_studio_movie_load(1, s);
    if (status == MM_STUDIO_MOVIE_LOADED)
        status = finish(s, MM_STUDIO_MOVIE_PLAY_CAST, 0, status);
    return status;
}

int mm_studio_movie_open_command(const MMStudioMovieLoadServices *s)
{
    int status = LOAD_CALL(DISARM_CAST, 0);
    if (status >= 0)
        status = LOAD_CALL(PICK_FILE, 0);
    return status > 0 ? mm_studio_movie_load(1, s) : status;
}

int mm_studio_movie_project_command(const MMStudioMovieLoadServices *s)
{
    int status = LOAD_CALL(FIND_PROJECT, 0);
    if (status > 0)
    {
        status = mm_studio_movie_load(1, s);
        if (status == MM_STUDIO_MOVIE_LOAD_FAILED)
            status = finish(s, MM_STUDIO_MOVIE_PROJECT_ERROR, 0, status);
        if (status == MM_STUDIO_MOVIE_LOADED)
        {
            status = LOAD_CALL(PROJECT_AUTOSAVE, 0);
            if (status > 0)
                status = LOAD_CALL(PROJECT_SAVE_AS, 0);
        }
    }
    return finish(s, MM_STUDIO_MOVIE_PROJECT_RESULT, status == MM_STUDIO_MOVIE_LOADED, status);
}

#undef LOAD_CALL

#define STARTUP_CALL(action, value) s->effect(s->context, MM_STUDIO_STARTUP_##action, value)

static int finish_startup(const MMStudioStartupServices *s, MMStudioStartupEffect effect, int value, int status)
{
    int cleanup = s->effect(s->context, effect, value);
    return status >= 0 && cleanup < 0 ? cleanup : status;
}

static int find_startup_palette(const MMStudioStartupServices *s)
{
    int index, found;
    int count = STARTUP_CALL(PALETTE_COUNT, 0);
    if (count < 0)
        return count;
    for (index = 0; index < count; ++index)
    {
        found = STARTUP_CALL(TRY_PALETTE, index);
        if (found != 0)
            return found;
    }
    return 1;
}

static int open_workspace(int no_fade, const MMStudioStartupServices *s)
{
    int status = STARTUP_CALL(BUSY, 1);
    if (status <= 0)
        return status;
    status = STARTUP_CALL(READ_STRINGS, 0);
    if (status > 0)
        status = STARTUP_CALL(NEW_INTERPRETER, 0);
    if (status > 0)
        status = find_startup_palette(s);
    if (status > 0)
        status = STARTUP_CALL(FETCH_SCRIPT, 0);
    if (status > 0)
        status = STARTUP_CALL(RUN_SCRIPT, no_fade);
    if (status > 0)
        status = STARTUP_CALL(NEW_SCROLLBARS, 0);
    if (status > 0)
        status = STARTUP_CALL(REGISTER_HANDLER, 0);
    status = finish_startup(s, MM_STUDIO_STARTUP_RELEASE_SETUP, status > 0, status);
    return finish_startup(s, MM_STUDIO_STARTUP_BUSY, 0, status);
}

int mm_studio_movie_startup(int has_requested_file, int strict_open, const MMStudioStartupServices *s)
{
    int handoff, status = STARTUP_CALL(CREATE_CLIENT, 0);
    if (status <= 0)
        return status;
    handoff = STARTUP_CALL(TAKE_HANDOFF, 0);
    status = handoff;
    if (status >= 0)
        status = open_workspace(has_requested_file || handoff, s);
    if (status > 0 && handoff)
    {
        status = STARTUP_CALL(ADOPT_HANDOFF, 0);
        if (status > 0)
            status = STARTUP_CALL(RESET_TITLE, 0);
    }
    else if (status > 0)
    {
        status = STARTUP_CALL(LOAD_MOVIE, has_requested_file != 0);
        if (status == 0 && !strict_open)
            status = STARTUP_CALL(LOAD_MOVIE, 0);
    }
    return finish_startup(s, MM_STUDIO_STARTUP_RELEASE_HANDOFF, 0, status);
}

#undef STARTUP_CALL

int mm_studio_title_display(int has_control, const MMStudioTitleServices *s)
{
    MMStudioTitleRequest request = {{0}, 0};
    int status;
    if (!has_control)
    {
        status = s->effect(s->context, MM_STUDIO_TITLE_CREATE_CONTROL, &request);
        if (status <= 0)
            return status;
        status = s->effect(s->context, MM_STUDIO_TITLE_READ_SIZE, &request);
        if (status < 0)
            return status;
        if (status > 0 && mm_string_value_number(&request.size_string, 0, &request.size) && request.size > 0)
            status = s->effect(s->context, MM_STUDIO_TITLE_APPLY_SIZE, &request);
        else
            status = s->effect(s->context, MM_STUDIO_TITLE_REPORT_BAD_SIZE, &request);
        if (status < 0)
            return status;
    }
    return s->effect(s->context, MM_STUDIO_TITLE_PUBLISH, &request);
}
