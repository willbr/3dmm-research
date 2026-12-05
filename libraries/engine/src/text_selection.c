/* Text selection policy converted from Kauai rtxt2.cpp and textdoc.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/text_selection.h"
#include "mm/byte_text.h"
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

static MMI32 layout_sum(MMI32 a, MMI32 b)
{
    if (b > 0 && a > 0x7fffffffL - b)
        return 0x7fffffffL;
    if (b < 0 && a < (-0x7fffffffL - 1) - b)
        return -0x7fffffffL - 1;
    return a + b;
}

static void append_rect(MMTextSelectionRects *out, const MMPixelRect *clip,
                        MMI32 left, MMI32 top, MMI32 right, MMI32 bottom)
{
    MMPixelRect rect;
    rect.left = left;
    rect.top = top;
    rect.right = right;
    rect.bottom = bottom;
    mm_pixel_rect_intersect(&rect, clip);
    if (rect.left < rect.right && rect.top < rect.bottom)
        out->rect[out->count++] = rect;
}

static void caret_rect(MMTextSelectionRects *out, const MMPixelRect *clip, const MMTextSelectionEdge *edge)
{
    out->caret = 1;
    append_rect(out, clip, layout_sum(edge->x, -1), edge->top, layout_sum(edge->x, 1), edge->bottom);
}

static void range_rects(MMTextSelectionRects *out, const MMPixelRect *clip,
                        const MMTextSelectionEdge *first, const MMTextSelectionEdge *last,
                        int same_line, MMI32 left, MMI32 first_right)
{
    if (same_line)
    {
        append_rect(out, clip, first->x, first->top, last->x, first->bottom);
        return;
    }
    append_rect(out, clip, first->x, first->top, first_right, first->bottom);
    append_rect(out, clip, left, first->bottom, first_right, last->top);
    append_rect(out, clip, left, last->top, last->x, last->bottom);
}

static void sort_positions(MMI32 *first, MMI32 *last)
{
    MMI32 swap;
    if (*first > *last)
    {
        swap = *first;
        *first = *last;
        *last = swap;
    }
}

int mm_text_selection_rich_rects(MMI32 first, MMI32 last, int draw_caret, MMI32 left,
                                 const MMRichTextSelectionLayout *host, void *context, MMTextSelectionRects *out)
{
    MMTextSelectionRects result = {0};
    MMTextSelectionEdge start, end;
    MMPixelRect clip;
    MMI32 width;
    int status, same_line;
    if (first == last)
    {
        if (draw_caret)
        {
            status = host->bounds(context, &clip);
            if (status <= 0)
                return status;
            status = host->measure(context, first, &start);
            if (status <= 0)
                return status;
            caret_rect(&result, &clip, &start);
        }
    }
    else
    {
        sort_positions(&first, &last);
        status = host->measure(context, first, &start);
        if (status <= 0)
            return status;
        status = host->measure(context, last, &end);
        if (status <= 0)
            return status;
        status = host->bounds(context, &clip);
        if (status <= 0)
            return status;
        if (start.top < clip.bottom && end.bottom > clip.top)
        {
            same_line = start.top == end.top && start.bottom == end.bottom;
            width = 0;
            if (!same_line)
            {
                status = host->document_width(context, &width);
                if (status <= 0)
                    return status;
            }
            range_rects(&result, &clip, &start, &end, same_line, left, layout_sum(left, width));
        }
    }
    *out = result;
    return 1;
}

static void byte_line_edges(MMI32 line, MMI32 height, MMTextSelectionEdge *edge)
{
    edge->top = line > 0x7fffffffL / height ? 0x7fffffffL : line * height;
    edge->bottom = layout_sum(edge->top, height);
}

int mm_text_selection_byte_rects(const MMByteTextView *text, MMI32 first, MMI32 last, int draw_caret,
                                 MMI32 left, MMI32 visible, MMI32 line_height,
                                 const MMByteTextSelectionLayout *host, void *context, MMTextSelectionRects *out)
{
    MMTextSelectionRects result = {0};
    MMTextSelectionEdge start, end;
    MMPixelRect clip;
    MMI32 start_line, end_line;
    int status;
    if (line_height <= 0 || visible < 0)
        return 0;
    if (first == last)
    {
        start_line = draw_caret ? mm_byte_text_line_index(text, first, visible) : -1;
        if (start_line >= 0 && start_line < visible)
        {
            status = host->measure(context, start_line, first, &start.x);
            if (status <= 0)
                return status;
            byte_line_edges(start_line, line_height, &start);
            status = host->bounds(context, &clip);
            if (status <= 0)
                return status;
            caret_rect(&result, &clip, &start);
        }
    }
    else
    {
        sort_positions(&first, &last);
        start_line = mm_byte_text_line_index(text, first, visible);
        end_line = mm_byte_text_line_index(text, last, visible);
        if (start_line < visible && end_line >= 0)
        {
            status = host->bounds(context, &clip);
            if (status <= 0)
                return status;
            status = host->measure(context, start_line, first, &start.x);
            if (status <= 0)
                return status;
            byte_line_edges(start_line, line_height, &start);
            status = host->measure(context, end_line, last, &end.x);
            if (status <= 0)
                return status;
            byte_line_edges(end_line, line_height, &end);
            range_rects(&result, &clip, &start, &end, start_line == end_line, left, clip.right);
        }
    }
    *out = result;
    return 1;
}
