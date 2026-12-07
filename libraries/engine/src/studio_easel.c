/* Easel policy converted from Studio esl.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/studio_easel.h"
#include "mm/browser_thumbnail.h"
#include "mm/studio_text_easel.h"
#include "mm/text_generation.h"
#include "mm/text_resource.h"

#define EASEL_CALL(operation) services->effect(services->context, MM_STUDIO_EASEL_##operation)

int mm_studio_easel_open(const MMStudioEaselServices *services)
{
    int status = EASEL_CALL(PREPARE_GRAPHICS);
    if (status > 0)
        status = EASEL_CALL(ALLOCATE);
    if (status <= 0)
        return status;

    status = EASEL_CALL(INITIALIZE);
    if (status > 0)
        status = EASEL_CALL(VISIBLE);
    if (status <= 0)
    {
        int released = EASEL_CALL(RELEASE);
        if (status == 0 && released < 0)
            return released;
    }
    return status;
}

int mm_studio_easel_initialize(MMStudioEaselActivation *activation, const MMStudioEaselServices *services)
{
    int status = EASEL_CALL(BIND_GRAPHICS);
    if (status > 0)
        status = EASEL_CALL(ENTER_INITIAL_STATE);
    if (status > 0)
        status = EASEL_CALL(DISABLE_ACCELERATORS);
    if (status <= 0)
        return status;

    activation->accelerators_disabled = 1;
    /* The action script can change the button before reporting a host error. */
    activation->action_paused = 1;
    return EASEL_CALL(PAUSE_ACTION);
}

int mm_studio_easel_dispose(MMStudioEaselActivation *activation, const MMStudioEaselServices *services)
{
    MMStudioEaselActivation active = *activation;
    int status = 1;
    activation->accelerators_disabled = 0;
    activation->action_paused = 0;
    if (active.accelerators_disabled)
        status = EASEL_CALL(ENABLE_ACCELERATORS);
    if (active.action_paused)
    {
        int resumed = EASEL_CALL(RESUME_ACTION);
        if (status > 0 || (status == 0 && resumed < 0))
            status = resumed;
    }
    return status;
}

int mm_studio_easel_dismiss(int accept, const MMStudioEaselServices *services)
{
    if (accept)
    {
        int status = EASEL_CALL(ACCEPT);
        if (status <= 0)
            return status < 0 ? status : 1;
    }
    return EASEL_CALL(RELEASE);
}

#undef EASEL_CALL

#define LAUNCH(operation) services->effect(services->context, MM_STUDIO_EASEL_##operation, request)

static int launch_result(int status, int cleanup)
{
    return status >= 0 && cleanup < 0 ? cleanup : status;
}

static int launch_text(MMStudioEaselLaunchRequest *request, const MMStudioEaselLaunchServices *services)
{
    const MMBrowserThumbnailRow *first;
    int closed, status;

    request->font_thumbnail_type = MM_STUDIO_TEXT_FONT_THUMBNAIL;
    status = LAUNCH(OPEN_FONTS);
    if (status > 0)
    {
        first = request->fonts.width == sizeof(*first) ? mm_array_at(&request->fonts, 0) : NULL;
        status = first != NULL;
        if (first)
            request->font = first->tag;
    }
    closed = LAUNCH(CLOSE_FONTS);
    status = launch_result(status, closed);
    if (status > 0)
        status = LAUNCH(CACHE_FONT);
    request->shape = MM_TEXT_NORMAL;
    return status > 0 ? LAUNCH(OPEN_NEW_TEXT) : status;
}

int mm_studio_easel_launch(MMStudioEaselLaunch kind, long argument, const MMStudioEaselLaunchServices *services)
{
    MMStudioEaselLaunchRequest storage = {0};
    MMStudioEaselLaunchRequest *request = &storage;
    MMStudioEaselLaunchEffect open;
    int ended, status;

    switch (kind)
    {
    case MM_STUDIO_EASEL_LAUNCH_NEW_TEXT:
        open = MM_STUDIO_EASEL_OPEN_NEW_TEXT;
        break;
    case MM_STUDIO_EASEL_LAUNCH_RECORDER:
        request->speech = argument != 0;
        open = MM_STUDIO_EASEL_OPEN_RECORDER;
        break;
    case MM_STUDIO_EASEL_LAUNCH_ACTOR:
    case MM_STUDIO_EASEL_LAUNCH_LISTENER:
        status = LAUNCH(READ_SELECTION);
        if (status <= 0)
            return status;
        if (kind == MM_STUDIO_EASEL_LAUNCH_LISTENER)
            return LAUNCH(OPEN_LISTENER);
        if (!request->actor || !request->actor_template)
            return 0;
        open = mm_template_owner_has_flag(request->actor_template, MM_TEMPLATE_TEXT)
                   ? MM_STUDIO_EASEL_OPEN_TEXT_ACTOR : MM_STUDIO_EASEL_OPEN_COSTUME;
        break;
    default:
        return 0;
    }

    status = LAUNCH(BEGIN_BUSY);
    if (status <= 0)
        return status;
    status = kind == MM_STUDIO_EASEL_LAUNCH_NEW_TEXT ? launch_text(request, services)
                                                    : services->effect(services->context, open, request);
    ended = LAUNCH(END_BUSY);
    return launch_result(status, ended);
}
