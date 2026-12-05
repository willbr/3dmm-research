/* Scrollbar geometry, value and tracking policy converted from Kauai ctl.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/scrollbar.h"
#include "mm/document_scroll.h"
#include "mm/graphics_tree.h"
#include "mm/wide.h"

static const MMPixelRect bottom_right = {MM_GRAPHICS_RELATIVE_ONE, MM_GRAPHICS_RELATIVE_ONE,
    MM_GRAPHICS_RELATIVE_ONE, MM_GRAPHICS_RELATIVE_ONE};

void mm_scrollbar_standard_bounds(MMU32 flags, MMPixelPoint size, MMI32 start_inset,
                                  MMPixelRect *absolute, MMPixelRect *relative)
{
    MMI32 overlap_right = !(flags & MM_SCROLLBAR_SHOW_RIGHT);
    MMI32 overlap_bottom = !(flags & MM_SCROLLBAR_SHOW_BOTTOM);
    *relative = bottom_right;
    if (flags & MM_SCROLLBAR_VERTICAL)
    {
        relative->top = 0;
        absolute->left = -size.x + overlap_right;
        absolute->top = start_inset - !(flags & MM_SCROLLBAR_SHOW_TOP);
        absolute->right = overlap_right;
        absolute->bottom = 1 - size.y + overlap_bottom;
    }
    else
    {
        relative->left = 0;
        absolute->left = start_inset - !(flags & MM_SCROLLBAR_SHOW_LEFT);
        absolute->top = -size.y + overlap_bottom;
        absolute->right = 1 - size.x + overlap_right;
        absolute->bottom = overlap_bottom;
    }
}

void mm_scrollbar_client_bounds(MMU32 flags, MMPixelPoint size, MMPixelRect *absolute, MMPixelRect *relative)
{
    static const MMPixelRect full = {0, 0, MM_GRAPHICS_RELATIVE_ONE, MM_GRAPHICS_RELATIVE_ONE};
    static const MMPixelRect zero = {0, 0, 0, 0};
    *relative = full;
    *absolute = zero;
    if (flags & MM_SCROLLBAR_VERTICAL)
        absolute->right = -size.x + !(flags & MM_SCROLLBAR_SHOW_RIGHT);
    if (flags & MM_SCROLLBAR_HORIZONTAL)
        absolute->bottom = -size.y + !(flags & MM_SCROLLBAR_SHOW_BOTTOM);
}

void mm_scrollbar_size_box_bounds(MMPixelPoint size, MMPixelRect *absolute, MMPixelRect *relative)
{
    *relative = bottom_right;
    absolute->left = 1 - size.x;
    absolute->top = 1 - size.y;
    absolute->right = absolute->bottom = 1;
}

static MMI32 clamp(MMI32 value, MMI32 minimum, MMI32 maximum)
{
    if (value < minimum)
        return minimum;
    return value > maximum ? maximum : value;
}

int mm_scrollbar_set_range(MMScrollbar *bar, MMI32 value, MMI32 minimum, MMI32 maximum)
{
    if (maximum < minimum)
        maximum = minimum;
    value = clamp(value, minimum, maximum);
    if (value == bar->value && minimum == bar->minimum && maximum == bar->maximum)
        return 0;
    bar->value = value;
    bar->minimum = minimum;
    bar->maximum = maximum;
    return 1;
}

int mm_scrollbar_set_value(MMScrollbar *bar, MMI32 value)
{
    return mm_scrollbar_set_range(bar, value, bar->minimum, bar->maximum);
}

MMI32 mm_scrollbar_thumb(const MMScrollbar *bar)
{
    MMU32 span = (MMU32)bar->maximum - (MMU32)bar->minimum;
    MMU32 offset = (MMU32)bar->value - (MMU32)bar->minimum;
    return span ? (MMI32)mm_pixel_muldiv(offset, MM_SCROLLBAR_THUMB_MAX, span) : 0;
}

MMI32 mm_scrollbar_track_value(const MMScrollbar *bar, MMI32 thumb)
{
    MMU32 span = (MMU32)bar->maximum - (MMU32)bar->minimum;
    MMU32 offset = mm_pixel_muldiv((MMU32)clamp(thumb, 0, MM_SCROLLBAR_THUMB_MAX), span, MM_SCROLLBAR_THUMB_MAX);
    return mm_signed_word((MMU32)bar->minimum + offset);
}

int mm_scrollbar_track(MMScrollbar *bar, MMI32 input, MMI32 thumb, MMScrollbarCommand *command)
{
    static const MMI32 actions[] = {MM_DOC_SCROLL_LINE_UP, MM_DOC_SCROLL_LINE_DOWN,
        MM_DOC_SCROLL_PAGE_UP, MM_DOC_SCROLL_PAGE_DOWN};
    MMI32 id = MM_DOC_SCROLL_STEP, argument, track_value = 0;
    if (input >= MM_SCROLLBAR_LINE_UP && input <= MM_SCROLLBAR_PAGE_DOWN)
        argument = actions[input];
    else if (input == MM_SCROLLBAR_THUMB_TRACK)
    {
        argument = MM_DOC_SCROLL_TO_VALUE;
        track_value = mm_scrollbar_track_value(bar, thumb);
    }
    else
    {
        id = MM_DOC_SCROLL_END;
        switch (input)
        {
        case MM_SCROLLBAR_THUMB_POSITION: argument = mm_scrollbar_track_value(bar, thumb); break;
        case MM_SCROLLBAR_TOP: argument = bar->minimum; break;
        case MM_SCROLLBAR_BOTTOM: argument = bar->maximum; break;
        case MM_SCROLLBAR_END:
            if (bar->sent_end)
                return 0;
            argument = bar->value;
            break;
        default:
            return 0;
        }
    }
    bar->sent_end = 0;
    command->id = id;
    command->argument = argument;
    command->track_value = track_value;
    return 1;
}

void mm_scrollbar_end_sent(MMScrollbar *bar)
{
    bar->sent_end = 1;
}

static int send_scroll(const MMScrollbarPointerServices *host, void *context, MMI32 id, MMI32 argument)
{
    MMScrollbarCommand command;
    command.id = id;
    command.argument = argument;
    command.track_value = 0;
    return host->send(context, &command);
}

int mm_scrollbar_track_pointer(const MMScrollbar *bar, MMPixelPoint point,
                               const MMScrollbarPointerServices *host, void *context)
{
    MMI32 action = host->hit(context, point);
    int status;
    if (action == MM_DOC_SCROLL_NONE)
        return 1;
    if (action == MM_DOC_SCROLL_TO_VALUE)
    {
        MMI32 thumb = host->track_thumb(context, point);
        return send_scroll(host, context, MM_DOC_SCROLL_END, mm_scrollbar_track_value(bar, thumb));
    }

    do
    {
        int lit = host->hit(context, point) == action;
        host->highlight(context, lit ? action : MM_DOC_SCROLL_NONE);
        if (lit)
        {
            status = send_scroll(host, context, MM_DOC_SCROLL_STEP, action);
            if (status <= 0)
            {
                host->highlight(context, MM_DOC_SCROLL_NONE);
                return status;
            }
        }
        status = host->sample(context, &point);
    } while (status > 0);

    host->highlight(context, MM_DOC_SCROLL_NONE);
    return status < 0 ? status : send_scroll(host, context, MM_DOC_SCROLL_END, bar->value);
}
