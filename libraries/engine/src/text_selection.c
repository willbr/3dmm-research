/* Text selection policy converted from Kauai rtxt2.cpp and textdoc.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/text_selection.h"
#include "mm/graphics_damage.h"

static MMI32 selection_position(MMI32 position, MMI32 last)
{
    if (position < 0)
        return 0;
    return position > last ? last : position;
}

static MMI32 selection_mode(MMI32 mode, int defer_draw)
{
    return defer_draw && mode == MM_GRAPHICS_DAMAGE_DRAW ? MM_GRAPHICS_DAMAGE_MARK : mode;
}

int mm_text_selection_will_change(const MMTextSelection *selection, MMI32 anchor, MMI32 focus, MMI32 last)
{
    return selection->anchor != selection_position(anchor, last) || selection->focus != selection_position(focus, last);
}

int mm_text_selection_update(MMTextSelection *selection, MMI32 anchor, MMI32 focus, MMI32 last,
                             MMI32 mode, int defer_draw, const MMTextSelectionServices *host, void *context)
{
    int status;
    MMU32 now;
    anchor = selection_position(anchor, last);
    focus = selection_position(focus, last);
    if (selection->anchor == anchor && selection->focus == focus)
        return 0;
    if (!selection->visible)
    {
        selection->anchor = anchor;
        selection->focus = focus;
        selection->timestamp = 0;
        return 1;
    }

    mode = selection_mode(mode, defer_draw);
    status = host->prepare(context);
    if (status <= 0)
        return status;
    if (selection->anchor == anchor && selection->anchor != selection->focus && anchor != focus)
    {
        status = host->invert_range(context, selection->focus, focus, mode);
        if (status <= 0)
            return status;
        selection->focus = focus;
        return 1;
    }

    status = host->invert(context, mode);
    if (status <= 0)
        return status;
    selection->anchor = anchor;
    selection->focus = focus;
    status = host->invert(context, mode);
    if (status <= 0)
        return status;
    status = host->now(context, &now);
    if (status <= 0)
        return status;
    selection->timestamp = now;
    return 1;
}

int mm_text_selection_visibility(MMTextSelection *selection, int visible, MMI32 mode, int defer_draw,
                                 int reset_timestamp, const MMTextSelectionServices *host, void *context)
{
    int status;
    MMU32 now;
    visible = !!visible;
    if (visible == selection->visible)
        return 0;
    status = host->prepare(context);
    if (status <= 0)
        return status;
    status = host->invert(context, selection_mode(mode, defer_draw));
    if (status <= 0)
        return status;
    selection->visible = visible;
    status = host->now(context, &now);
    if (status <= 0)
        return status;
    selection->timestamp = reset_timestamp ? 0 : now;
    return 1;
}

int mm_text_selection_idle(MMTextSelection *selection, int active, MMI32 inactive_mode, int defer_draw,
                           const MMTextSelectionServices *host, void *context)
{
    MMU32 interval, now;
    int status;
    if (!active)
        return mm_text_selection_visibility(selection, 0, inactive_mode, defer_draw, 0, host, context);
    if (selection->anchor != selection->focus || selection->timestamp == 0)
        return mm_text_selection_visibility(selection, 1, MM_GRAPHICS_DAMAGE_DRAW, defer_draw, 0, host, context);
    status = host->blink_interval(context, &interval);
    if (status <= 0)
        return status;
    status = host->now(context, &now);
    if (status <= 0)
        return status;
    if ((MMU32)(now - selection->timestamp) <= interval)
        return 0;
    return mm_text_selection_visibility(selection, !selection->visible, MM_GRAPHICS_DAMAGE_DRAW, defer_draw, 0,
                                        host, context);
}
