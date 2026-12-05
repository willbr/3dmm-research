/* Kidspace mouse state policy converted from Kauai kidspace.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/kidspace_mouse.h"
#include "mm/script_kidspace.h"

/* Columns follow MMKidspaceMousePhase, with nontracking phases first. A zero
 * destination marks an event that does not belong to the current phase. */
static const unsigned char destinations[MM_KIDSPACE_MOUSE_EVENTS][MM_KIDSPACE_MOUSE_PHASES] = {
    { /* Animation finished. */
        MM_KIDSPACE_MOUSE_ENTER, MM_KIDSPACE_MOUSE_IDLE, MM_KIDSPACE_MOUSE_IDLE, MM_KIDSPACE_MOUSE_ON,
        MM_KIDSPACE_MOUSE_IDLE, MM_KIDSPACE_MOUSE_ON, MM_KIDSPACE_MOUSE_IDLE,
        MM_KIDSPACE_MOUSE_DOWN_ON, MM_KIDSPACE_MOUSE_WAIT, MM_KIDSPACE_MOUSE_DOWN_ON,
        MM_KIDSPACE_MOUSE_DOWN_OFF, MM_KIDSPACE_MOUSE_DOWN_ON, MM_KIDSPACE_MOUSE_DOWN_OFF, MM_KIDSPACE_MOUSE_WAIT
    },
    { /* Mouse moved over the object without capture. */
        0, MM_KIDSPACE_MOUSE_IDLE, MM_KIDSPACE_MOUSE_ROLL_ON, MM_KIDSPACE_MOUSE_ROLL_ON,
        MM_KIDSPACE_MOUSE_IDLE, MM_KIDSPACE_MOUSE_ON, MM_KIDSPACE_MOUSE_IDLE,
        0, 0, 0, 0, 0, 0, 0
    },
    { /* Mouse rolled off. The click handler may have opened a modal window. */
        0, MM_KIDSPACE_MOUSE_ENTER, MM_KIDSPACE_MOUSE_IDLE, MM_KIDSPACE_MOUSE_ON,
        MM_KIDSPACE_MOUSE_ROLL_OFF, MM_KIDSPACE_MOUSE_ROLL_OFF, MM_KIDSPACE_MOUSE_RELEASE_OFF,
        0, 0, 0, 0, 0, 0, MM_KIDSPACE_MOUSE_ON
    },
    { /* Mouse down before capture. */
        0, MM_KIDSPACE_MOUSE_IDLE, MM_KIDSPACE_MOUSE_ROLL_ON, MM_KIDSPACE_MOUSE_ON,
        MM_KIDSPACE_MOUSE_IDLE, MM_KIDSPACE_MOUSE_PRESS_ON, MM_KIDSPACE_MOUSE_IDLE,
        0, 0, 0, 0, 0, 0, 0
    },
    { /* Tracking, button held inside. */
        0, 0, 0, 0, 0, 0, 0,
        MM_KIDSPACE_MOUSE_PRESS_ON, MM_KIDSPACE_MOUSE_RELEASE_ON, MM_KIDSPACE_MOUSE_DOWN_ON,
        MM_KIDSPACE_MOUSE_DOWN_OFF, MM_KIDSPACE_MOUSE_DRAG_ON, MM_KIDSPACE_MOUSE_DRAG_ON, MM_KIDSPACE_MOUSE_ON
    },
    { /* Tracking, button held outside. */
        0, 0, 0, 0, 0, 0, 0,
        MM_KIDSPACE_MOUSE_DOWN_ON, MM_KIDSPACE_MOUSE_RELEASE_ON, MM_KIDSPACE_MOUSE_DRAG_OFF,
        MM_KIDSPACE_MOUSE_DRAG_OFF, MM_KIDSPACE_MOUSE_DOWN_ON, MM_KIDSPACE_MOUSE_DOWN_OFF, MM_KIDSPACE_MOUSE_ON
    },
    { /* Tracking, button released inside. */
        0, 0, 0, 0, 0, 0, 0,
        MM_KIDSPACE_MOUSE_DOWN_ON, MM_KIDSPACE_MOUSE_RELEASE_ON, MM_KIDSPACE_MOUSE_RELEASE_ON,
        MM_KIDSPACE_MOUSE_DOWN_OFF, MM_KIDSPACE_MOUSE_DOWN_ON, MM_KIDSPACE_MOUSE_RELEASE_OFF, MM_KIDSPACE_MOUSE_ON
    },
    { /* Tracking, button released outside. */
        0, 0, 0, 0, 0, 0, 0,
        MM_KIDSPACE_MOUSE_DOWN_ON, MM_KIDSPACE_MOUSE_RELEASE_ON, MM_KIDSPACE_MOUSE_DRAG_OFF,
        MM_KIDSPACE_MOUSE_DOWN_OFF, MM_KIDSPACE_MOUSE_DOWN_ON, MM_KIDSPACE_MOUSE_RELEASE_OFF, MM_KIDSPACE_MOUSE_ON
    }
};

/* Replay Release Off from Idle so entering a state does not require taking
 * capture from another object through Down Off. */
static const unsigned char parent_phase[MM_KIDSPACE_MOUSE_PHASES] = {
    MM_KIDSPACE_MOUSE_NONE, MM_KIDSPACE_MOUSE_NONE, MM_KIDSPACE_MOUSE_ENTER, MM_KIDSPACE_MOUSE_IDLE,
    MM_KIDSPACE_MOUSE_ON, MM_KIDSPACE_MOUSE_ROLL_ON, MM_KIDSPACE_MOUSE_IDLE,
    MM_KIDSPACE_MOUSE_ON, MM_KIDSPACE_MOUSE_DOWN_ON, MM_KIDSPACE_MOUSE_PRESS_ON,
    MM_KIDSPACE_MOUSE_DOWN_ON, MM_KIDSPACE_MOUSE_DOWN_OFF, MM_KIDSPACE_MOUSE_DRAG_OFF, MM_KIDSPACE_MOUSE_RELEASE_ON
};

/* Relative representation child IDs from the retail script format. */
static const short child_slots[MM_KIDSPACE_MOUSE_PHASES] = {
    -1, 0x0010, 0x0000, 0x0011, 0x0014, 0x0001, 0x0018,
    0x0017, 0x001d, 0x0003, 0x001e, 0x001b, 0x0002, -1
};

int mm_kidspace_mouse_tracks(MMKidspaceMousePhase phase)
{
    return phase >= MM_KIDSPACE_MOUSE_PRESS_ON && phase < MM_KIDSPACE_MOUSE_PHASES;
}

static int set_phase(MMKidspaceMouse *mouse, MMKidspaceMousePhase phase, int click, int *stable,
                     const MMKidspaceMouseServices *host, void *context)
{
    int result, selected = 0;
    int track = mm_kidspace_mouse_tracks(phase);
    short slot;
    MMU32 type = destinations[MM_KIDSPACE_MOUSE_FINISH][phase] == phase ? 0 : MM_KIDSPACE_TAG_ANIMATION;
    enum MMKidspaceMouseCapture owner;
    mouse->phase = phase;
    owner = host->capture_owner(context);
    if ((track && owner == MM_KIDSPACE_MOUSE_CAPTURE_FREE) || (!track && owner == MM_KIDSPACE_MOUSE_CAPTURE_SELF))
    {
        result = host->capture(context, track);
        if (result <= 0)
            return result;
    }
    if (click)
    {
        result = host->click(context);
        if (result <= 0)
            return result;
    }
    slot = child_slots[mouse->phase];
    if (slot >= 0)
    {
        MMU32 child = ((MMU32)(unsigned short)mouse->number << 16) | (unsigned short)slot;
        result = host->representation(context, child, type, &selected);
        if (result <= 0)
            return result;
    }
    *stable = !type || selected;
    return 1;
}

int mm_kidspace_mouse_dispatch(MMKidspaceMouse *mouse, MMKidspaceMouseEvent event,
                               const MMKidspaceMouseServices *host, void *context)
{
    int stable = 1, first = 1;
    int result = host->defer(context, 1);
    if (result <= 0)
        return result;
    for (;;)
    {
        MMKidspaceMousePhase phase = mouse->phase;
        MMKidspaceMousePhase next = (MMKidspaceMousePhase)destinations[event][phase];
        if (next == MM_KIDSPACE_MOUSE_NONE || next == phase)
        {
            if (first && next == MM_KIDSPACE_MOUSE_NONE && host->invalid)
                host->invalid(context, event, phase);
            if (stable)
                break;
            event = MM_KIDSPACE_MOUSE_FINISH;
        }
        else
        {
            int click = event == MM_KIDSPACE_MOUSE_FINISH && phase == MM_KIDSPACE_MOUSE_RELEASE_ON;
            result = set_phase(mouse, next, click, &stable, host, context);
            if (result <= 0)
                return result;
            if (stable && event == MM_KIDSPACE_MOUSE_FINISH)
                break;
        }
        first = 0;
    }
    return host->defer(context, 0);
}

int mm_kidspace_mouse_set(MMKidspaceMouse *mouse, MMKidspaceMousePhase phase,
                          const MMKidspaceMouseServices *host, void *context)
{
    int click = 0, stable;
    int result = host->defer(context, 1);
    if (result <= 0)
        return result;
    for (;;)
    {
        result = set_phase(mouse, phase, click, &stable, host, context);
        if (result <= 0)
            return result;
        if (stable)
            return host->defer(context, 0);
        click = phase == MM_KIDSPACE_MOUSE_RELEASE_ON;
        phase = (MMKidspaceMousePhase)destinations[MM_KIDSPACE_MOUSE_FINISH][phase];
    }
}

int mm_kidspace_mouse_enter(MMKidspaceMouse *mouse, short number, const MMKidspaceMouseServices *host, void *context)
{
    unsigned char path[MM_KIDSPACE_MOUSE_PHASES];
    unsigned depth = 0;
    MMKidspaceMousePhase phase = mouse->phase, previous = MM_KIDSPACE_MOUSE_NONE;
    int result, stable;
    while (phase != MM_KIDSPACE_MOUSE_NONE)
    {
        path[depth++] = (unsigned char)phase;
        phase = (MMKidspaceMousePhase)parent_phase[phase];
    }
    result = host->defer(context, 1);
    if (result <= 0)
        return result;
    mouse->number = number;
    result = set_phase(mouse, MM_KIDSPACE_MOUSE_NONE, 0, &stable, host, context);
    if (result <= 0)
        return result;
    while (depth)
    {
        phase = (MMKidspaceMousePhase)path[--depth];
        if (previous == mouse->phase)
        {
            result = set_phase(mouse, phase, 0, &stable, host, context);
            if (result <= 0)
                return result;
        }
        previous = phase;
    }
    if (!stable)
    {
        result = mm_kidspace_mouse_dispatch(mouse, MM_KIDSPACE_MOUSE_FINISH, host, context);
        if (result <= 0)
            return result;
    }
    return host->defer(context, 0);
}
