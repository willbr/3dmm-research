/* Easel policy converted from Studio esl.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/studio_easel.h"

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
