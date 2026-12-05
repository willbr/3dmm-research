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

static MMI32 rich_scroll_height(MMWide coordinate)
{
    if (coordinate.high < 0)
        return 0;
    if (coordinate.high || coordinate.low > 0x7fffffffUL)
        return 0x7fffffffL;
    return (MMI32)coordinate.low;
}

int mm_document_scroll_rich_text(MMRichTextScrollLine *first, MMI32 action, MMI32 value, MMI32 document_length,
                                 const MMRichTextScrollServices *host, void *context, MMI32 *delta)
{
    MMRichTextScrollLine next, current;
    MMWide edge;
    MMI32 height, following = first->index < 0x7fffffffL ? first->index + 1 : first->index;
    int status;
    if ((action == MM_DOC_SCROLL_LINE_UP || action == MM_DOC_SCROLL_PAGE_UP) && first->index <= 0)
        return 0;

    switch (action)
    {
    case MM_DOC_SCROLL_TO_VALUE:
        if (document_length <= 0)
            return 0;
        if (value < 0)
            value = 0;
        else if (value >= document_length)
            value = document_length - 1;
        status = host->find(context, MM_RICH_SCROLL_BY_CHARACTER, value, &next);
        break;
    case MM_DOC_SCROLL_LINE_UP:
        status = host->find(context, MM_RICH_SCROLL_BY_INDEX, first->index - 1, &next);
        break;
    case MM_DOC_SCROLL_LINE_DOWN:
        status = host->find(context, MM_RICH_SCROLL_BY_INDEX, following, &next);
        break;
    case MM_DOC_SCROLL_PAGE_DOWN:
        status = host->view_height(context, &height);
        if (status <= 0)
            return status;
        edge = mm_wide_add(mm_wide_i32(first->top), mm_wide_i32(height));
        status = host->find(context, MM_RICH_SCROLL_BY_HEIGHT, rich_scroll_height(edge), &next);
        if (status <= 0)
            return status;
        if (next.character <= first->character)
            status = host->find(context, MM_RICH_SCROLL_BY_INDEX, following, &next);
        else if (next.index > following &&
                 mm_wide_compare(mm_wide_add(mm_wide_i32(next.top), mm_wide_i32(next.height)), edge) > 0)
            status = host->find(context, MM_RICH_SCROLL_BY_INDEX, next.index - 1, &next);
        break;
    case MM_DOC_SCROLL_PAGE_UP:
        status = host->view_height(context, &height);
        if (status <= 0)
            return status;
        status = host->find(context, MM_RICH_SCROLL_BY_INDEX, first->index, &current);
        if (status <= 0)
            return status;
        edge = mm_wide_add(mm_wide_i32(current.top), mm_wide_i32(current.height));
        status = host->find(context, MM_RICH_SCROLL_BY_HEIGHT,
                            rich_scroll_height(mm_wide_subtract(edge, mm_wide_i32(height))), &next);
        if (status <= 0)
            return status;
        if (next.character >= current.character)
            status = host->find(context, MM_RICH_SCROLL_BY_INDEX, first->index - 1, &next);
        else if (next.index < first->index - 1 &&
                 mm_wide_compare(edge, mm_wide_add(mm_wide_i32(next.top), mm_wide_i32(height))) > 0)
            status = host->find(context, MM_RICH_SCROLL_BY_INDEX, next.index + 1, &next);
        break;
    default:
        return 0;
    }
    if (status <= 0)
        return status;
    *delta = next.top - first->top;
    *first = next;
    return 1;
}

static MMWide line_bottom(const MMRichTextScrollLine *line)
{
    return mm_wide_add(mm_wide_i32(line->top), mm_wide_i32(line->height));
}

static MMI32 selection_horizontal(const MMPixelRect *view, MMI32 horizontal, MMWide focus, MMWide anchor)
{
    MMWide width = mm_wide_subtract(mm_wide_i32(view->right), mm_wide_i32(view->left));
    MMWide left, right, edge, next;
    if (mm_wide_compare(focus, anchor) > 0)
    {
        left = anchor;
        right = focus;
        if (mm_wide_compare(mm_wide_subtract(right, left), width) > 0)
            left = mm_wide_subtract(right, width);
    }
    else
    {
        left = focus;
        right = anchor;
        if (mm_wide_compare(mm_wide_subtract(right, left), width) > 0)
            right = mm_wide_add(left, width);
    }

    edge = mm_wide_add(mm_wide_i32(view->left), mm_wide_i32(horizontal));
    if (mm_wide_compare(left, edge) < 0)
        next = mm_wide_subtract(left, mm_wide_i32(view->left));
    else
    {
        edge = mm_wide_add(mm_wide_i32(view->right), mm_wide_i32(horizontal));
        if (mm_wide_compare(right, edge) <= 0)
            return horizontal;
        next = mm_wide_subtract(right, mm_wide_i32(view->right));
    }
    if (mm_wide_compare(next, mm_wide_i32(0x7fffffffL)) > 0)
        return 0x7fffffffL;
    if (mm_wide_compare(next, mm_wide_i32(-0x7fffffffL - 1)) < 0)
        return -0x7fffffffL - 1;
    return mm_signed_word(next.low);
}

int mm_document_scroll_rich_selection(const MMRichTextScrollLine *first, MMI32 horizontal, MMI32 anchor, MMI32 focus,
                                      const MMRichTextSelectionScrollServices *host, void *context,
                                      MMDocumentScroll *target)
{
    MMRichTextScrollLine focus_line, anchor_line, preceding;
    const MMRichTextScrollLine *leading, *trailing;
    MMPixelRect view;
    MMWide height, bottom, span, remaining, focus_x, anchor_x;
    MMI32 vertical = first->character, index, offset, next_horizontal;
    int status = host->find(context, MM_RICH_SCROLL_BY_CHARACTER, focus, &focus_line);
    if (status <= 0)
        return status;
    status = host->find(context, MM_RICH_SCROLL_BY_CHARACTER, anchor, &anchor_line);
    if (status <= 0)
        return status;
    status = host->view_bounds(context, &view);
    if (status <= 0)
        return status;

    leading = focus < anchor ? &focus_line : &anchor_line;
    trailing = focus < anchor ? &anchor_line : &focus_line;
    height = mm_wide_subtract(mm_wide_i32(view.bottom), mm_wide_i32(view.top));
    bottom = mm_wide_add(mm_wide_i32(first->top), height);
    if (leading->top < first->top || mm_wide_compare(line_bottom(trailing), bottom) >= 0)
    {
        span = mm_wide_subtract(line_bottom(trailing), mm_wide_i32(leading->top));
        if (mm_wide_compare(span, height) > 0)
        {
            anchor_line = focus_line;
            anchor = focus;
            leading = trailing = &focus_line;
            span = mm_wide_i32(focus_line.height);
        }
        if (leading->top < first->top)
            vertical = leading->character;
        else if (mm_wide_compare(line_bottom(trailing), bottom) >= 0)
        {
            vertical = leading->character;
            remaining = mm_wide_subtract(height, span);
            for (index = leading->index; index > 0; --index)
            {
                status = host->find(context, MM_RICH_SCROLL_BY_INDEX, index - 1, &preceding);
                if (status <= 0)
                    return status;
                if (mm_wide_compare(mm_wide_i32(preceding.height), remaining) > 0)
                    break;
                vertical -= preceding.characters;
                remaining = mm_wide_subtract(remaining, mm_wide_i32(preceding.height));
            }
        }
    }

    status = host->caret_offset(context, focus_line.character, focus, &offset);
    if (status <= 0)
        return status;
    focus_x = mm_wide_add(mm_wide_i32(focus_line.left), mm_wide_i32(offset));
    status = host->caret_offset(context, anchor_line.character, anchor, &offset);
    if (status <= 0)
        return status;
    anchor_x = mm_wide_add(mm_wide_i32(anchor_line.left), mm_wide_i32(offset));
    next_horizontal = selection_horizontal(&view, horizontal, focus_x, anchor_x);
    if (next_horizontal == horizontal && vertical == first->character)
        return 0;
    target->horizontal = next_horizontal;
    target->vertical = vertical;
    return 1;
}
