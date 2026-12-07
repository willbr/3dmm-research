/* Studio application navigation converted from utest.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/studio_navigation.h"

#define NAV_CALL(action, value) s->effect(s->context, MM_STUDIO_NAV_##action, value)

static int finish_navigation(const MMStudioNavigationServices *s, MMStudioNavigationEffect effect, MMU32 value,
                             int status)
{
    int cleanup = s->effect(s->context, effect, value);
    return status >= 0 && cleanup < 0 ? cleanup : status;
}

int mm_studio_enter(MMU32 room, MMU32 project, const MMStudioNavigationServices *s)
{
    int status = NAV_CALL(LOAD_STUDIO, 0);
    if (status == 0)
    {
        status = NAV_CALL(LOAD_FAILED, 0);
        return status < 0 ? status : 0;
    }
    if (status < 0)
        return status;
    status = NAV_CALL(RELEASE_ROOM, room);
    if (status >= 0 && project != MM_STUDIO_NO_PROJECT)
        status = NAV_CALL(RUN_PROJECT, project);
    return status < 0 ? status : 1;
}

static int open_building(const MMStudioNavigationServices *s)
{
    int status = NAV_CALL(LOAD_BUILDING, 0);
    if (status <= 0)
        return finish_navigation(s, MM_STUDIO_NAV_RESTORE_ROOM, 1, status);
    status = NAV_CALL(FINISH_SHUTDOWN, 1);
    return finish_navigation(s, MM_STUDIO_NAV_RELEASE_STUDIO, 0, status);
}

int mm_studio_return_to_building(const MMStudioNavigationServices *s)
{
    int status = NAV_CALL(PREPARE_SHUTDOWN, 0);
    if (status > 0)
        return open_building(s);
    if (status == 0)
        return finish_navigation(s, MM_STUDIO_NAV_RESTORE_ROOM, 0, status);
    return status;
}

static int quit_studio(const MMStudioNavigationServices *s)
{
    int status = NAV_CALL(FINISH_SHUTDOWN, 0);
    return finish_navigation(s, MM_STUDIO_NAV_MARK_QUIT, 0, status);
}

int mm_studio_exit(const MMStudioNavigationServices *s)
{
    int choice = NAV_CALL(QUERY_EXIT, 0);
    int status;
    if (choice <= 0)
        return choice;
    if (choice != MM_STUDIO_EXIT_BUILDING && choice != MM_STUDIO_EXIT_QUIT)
        return 0;
    status = NAV_CALL(PREPARE_SHUTDOWN, 0);
    if (status <= 0)
        return status;
    if (choice == MM_STUDIO_EXIT_BUILDING)
        return open_building(s);
    return quit_studio(s);
}

int mm_studio_quit(const MMStudioQuitState *state, int force, const MMStudioNavigationServices *s)
{
    int status;
    if (state->quitting)
        return 0;
    if (state->modal_depth > state->suspended_commands || state->in_portfolio)
    {
        status = NAV_CALL(ENSURE_INTERACTIVE, 0);
        return status < 0 ? status : 0;
    }
    if (force)
    {
        status = NAV_CALL(FORCE_CLOSE, 0);
        if (status < 0)
            return status;
        return NAV_CALL(MARK_QUIT, 0);
    }
    status = NAV_CALL(PREPARE_SHUTDOWN, 0);
    return status > 0 ? quit_studio(s) : status;
}

#undef NAV_CALL

#define SHUTDOWN_CALL(action, value) s->effect(s->context, MM_STUDIO_SHUTDOWN_##action, value)

int mm_studio_prepare_shutdown(const MMStudioShutdownServices *s)
{
    int status = SHUTDOWN_CALL(HAS_MOVIE, 0);
    if (status > 0)
        return SHUTDOWN_CALL(QUERY_CLOSE, 0);
    return status < 0 ? status : 1;
}

int mm_studio_finish_shutdown(int purge_cache, const MMStudioShutdownServices *s)
{
    int status, closed, cleanup;
    status = SHUTDOWN_CALL(HAS_MOVIE, 0);
    if (status < 0)
        return status;
    if (status > 0)
    {
        status = SHUTDOWN_CALL(UNBIND_SCROLLBARS, 0);
        closed = SHUTDOWN_CALL(CLOSE_VIEWS, 0);
        if (closed > 0)
            closed = SHUTDOWN_CALL(DROP_MOVIE, 0);
        if (status < 0)
            return status;
        if (closed <= 0)
            return closed;
        if (status == 0)
            return status;
    }
    if (!purge_cache)
        return 1;
    status = SHUTDOWN_CALL(BUSY, 1);
    if (status <= 0)
        return status;
    status = SHUTDOWN_CALL(PURGE, 0);
    cleanup = SHUTDOWN_CALL(BUSY, 0);
    return status >= 0 && cleanup < 0 ? cleanup : status;
}

#undef SHUTDOWN_CALL

#define PLACE_CALL(action) s->effect(s->context, MM_STUDIO_PLACE_##action)

static int change_budgets(MMStudioPlace place, int restore, const MMStudioPlaceServices *s)
{
    MMI32 index, count;
    int status;
    count = s->cache_count(s->context, place);
    if (count < 0)
        return count;
    for (index = 0; index < count; ++index)
    {
        status = s->cache_budget(s->context, place, index, restore);
        if (status < 0)
            return status;
    }
    return 1;
}

int mm_studio_start_place(MMStudioPlace place, const MMStudioPlaceServices *s)
{
    int status, cleanup;
    if (place == MM_STUDIO_PLACE_EDITOR)
    {
        status = PLACE_CALL(CREATE_EDITOR);
        if (status == 0)
        {
            cleanup = PLACE_CALL(REPORT_EDITOR_FAILURE);
            return cleanup < 0 ? cleanup : status;
        }
        if (status < 0)
            return status;
        status = change_budgets(MM_STUDIO_PLACE_EDITOR, 1, s);
        if (status > 0)
            status = change_budgets(MM_STUDIO_PLACE_BUILDING, 0, s);
        return status;
    }

    status = PLACE_CALL(BEGIN_BUSY);
    if (status <= 0)
        return status;
    status = PLACE_CALL(PREPARE_BUILDING);
    if (status > 0)
        status = PLACE_CALL(RUN_BUILDING);
    if (status <= 0)
    {
        cleanup = PLACE_CALL(END_BUSY);
        if (status == 0 && cleanup < 0)
            status = cleanup;
    }
    else
    {
        status = change_budgets(MM_STUDIO_PLACE_BUILDING, 1, s);
        if (status > 0)
            status = change_budgets(MM_STUDIO_PLACE_EDITOR, 0, s);
    }
    cleanup = PLACE_CALL(RELEASE_BUILDING);
    return status < 0 || cleanup >= 0 ? status : cleanup;
}

#undef PLACE_CALL
