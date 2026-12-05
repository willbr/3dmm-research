/* Document scroll policy converted from Kauai docb.cpp, rtxt2.cpp and textdoc.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/document_scroll.h"
#include "mm/wide.h"

int mm_document_scroll_command(MMI32 command, MMI32 control, MMI32 argument, void *context,
                               MMDocumentScrollApply apply)
{
    MMI32 action = argument, value = 0;
    if (command == MM_DOC_SCROLL_END)
    {
        action = MM_DOC_SCROLL_TO_VALUE;
        value = argument;
    }
    else if (command != MM_DOC_SCROLL_STEP || action == MM_DOC_SCROLL_TO_VALUE)
        return 1;

    if (control == MM_DOC_SCROLL_VERTICAL_CONTROL)
        return apply(context, MM_DOC_SCROLL_NONE, action, 0, value);
    return apply(context, action, MM_DOC_SCROLL_NONE, value, 0);
}

int mm_document_scroll_bars(const MMDocumentScroll *scroll, void *context, const MMDocumentScrollBars *host)
{
    int axis;
    for (axis = MM_DOC_SCROLL_VERTICAL; axis >= MM_DOC_SCROLL_HORIZONTAL; --axis)
    {
        void *bar;
        MMI32 maximum, value;
        int status = host->find(context, axis, &bar);
        if (status < 0)
            return status;
        if (!status)
            continue;
        status = host->maximum(context, axis, &maximum);
        if (status <= 0)
            return status;
        value = axis == MM_DOC_SCROLL_VERTICAL ? scroll->vertical : scroll->horizontal;
        status = host->update(context, bar, value, 0, maximum);
        if (status <= 0)
            return status;
    }
    return 1;
}

int mm_document_scroll_horizontal(MMDocumentScroll *scroll, MMI32 action, MMI32 width, MMI32 value,
                                  void *context, MMDocumentScrollMaximum maximum, MMI32 *delta)
{
    MMWide next, limit;
    MMI32 step, bound;
    int status;
    if (action < MM_DOC_SCROLL_PAGE_UP || action > MM_DOC_SCROLL_TO_VALUE)
        return 0;
    if (action == MM_DOC_SCROLL_TO_VALUE)
        next = mm_wide_i32(value);
    else
    {
        /* 9/10 of the view for a page, 1/10 for a line. Divide first to
         * keep the page calculation in range while retaining truncation. */
        step = width / 10;
        if (action == MM_DOC_SCROLL_PAGE_UP || action == MM_DOC_SCROLL_PAGE_DOWN)
            step = step * 9 + (width % 10) * 9 / 10;
        if (action == MM_DOC_SCROLL_LINE_UP || action == MM_DOC_SCROLL_PAGE_UP)
            step = -step;
        next = mm_wide_add(mm_wide_i32(scroll->horizontal), mm_wide_i32(step));
    }
    status = maximum(context, MM_DOC_SCROLL_HORIZONTAL, &bound);
    if (status <= 0)
        return status;
    limit = mm_wide_i32(bound > 0 ? bound : 0);
    if (next.high < 0)
        next = mm_wide_i32(0);
    else if (mm_wide_compare(next, limit) > 0)
        next = limit;
    *delta = (MMI32)next.low - scroll->horizontal;
    scroll->horizontal = (MMI32)next.low;
    return 1;
}
