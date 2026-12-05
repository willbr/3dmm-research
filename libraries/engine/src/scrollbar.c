/* Scrollbar value and tracking policy converted from Kauai ctl.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/scrollbar.h"
#include "mm/document_scroll.h"
#include "mm/pixel_raster.h"
#include "mm/wide.h"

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
