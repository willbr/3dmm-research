/* Text selection policy converted from Kauai rtxt2.cpp and textdoc.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/text_selection.h"
#include "mm/byte_text.h"
#include "mm/graphics_damage.h"
#include "mm/wide.h"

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

int mm_text_redraw_apply(const MMTextRedraw *redraw, MMTextCaretColumn *column, const MMTextRedrawServices *services,
                         void *context)
{
    int status;
    if (redraw->scroll_mode != MM_GRAPHICS_DAMAGE_NONE)
    {
        status = services->scroll(context, &redraw->scroll, redraw->scroll_y, redraw->scroll_mode);
        if (status <= 0)
            return status;
    }
    if (redraw->invalidate_needed)
    {
        status = services->invalidate(context, &redraw->invalidate, redraw->invalidate_mode);
        if (status <= 0)
            return status;
    }
    if (redraw->reset_column)
        column->valid = 0;
    return 1;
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

int mm_text_selection_idle_command(MMTextSelection *selection, MMI32 *active, MMI32 source_view, MMI32 current_view,
                                   MMI32 inactive_mode, int defer_draw, const MMTextSelectionServices *host,
                                   void *context)
{
    int status = 0;
    if (source_view != current_view)
        status = mm_text_selection_idle(selection, *active != 0, inactive_mode, defer_draw, host, context);
    if (status >= 0)
        *active = 0;
    return status;
}

int mm_text_view_activate(int active, MMI32 hide_mode, const MMTextViewActivationServices *host, void *context)
{
    int status = host->activate_parent(context, active != 0);
    if (status >= 0 && !active)
        status = host->hide_selection(context, hide_mode);
    return status < 0 ? status : 1;
}

MMI32 mm_text_rebase_position(MMI32 position, MMI32 at, MMI32 inserted, MMI32 deleted)
{
    MMI32 offset;
    if (position <= at)
        return position;
    offset = position - at;
    if (offset < deleted)
        return offset <= inserted ? position : at + inserted;
    return position + (inserted - deleted);
}

int mm_text_selection_rebase(const MMTextSelection *selection, MMI32 at, MMI32 inserted, MMI32 deleted,
                             MMTextSelectionRange *range)
{
    range->anchor = mm_text_rebase_position(selection->anchor, at, inserted, deleted);
    range->focus = mm_text_rebase_position(selection->focus, at, inserted, deleted);
    return range->anchor != selection->anchor || range->focus != selection->focus;
}

int mm_text_selection_refresh_ruler(const MMTextSelection *selection, int update_width,
                                    const MMTextRulerServices *host, void *context)
{
    MMI32 first;
    int status = host->present(context);
    if (status <= 0)
        return status < 0 ? status : 1;
    first = selection->anchor < selection->focus ? selection->anchor : selection->focus;
    status = host->set_tab(context, first);
    if (status <= 0 || !update_width)
        return status;
    return host->set_width(context);
}

int mm_rich_text_selection_update(const MMTextSelection *selection, int *style_valid, MMI32 anchor, MMI32 focus,
                                  MMI32 last, MMI32 mode, const MMRichTextSelectionUpdateServices *host, void *context)
{
    int status;
    if (!mm_text_selection_will_change(selection, anchor, focus, last))
        return 0;
    *style_valid = 0;
    status = host->apply(context, anchor, focus, mode);
    if (status < 0)
        return status;
    return mm_text_selection_refresh_ruler(selection, 0, &host->ruler, context);
}

int mm_rich_text_view_after_edit(const MMTextSelection *selection, MMI32 at, MMI32 inserted, MMI32 deleted,
                                 const MMRichTextViewEditServices *host, void *context)
{
    MMTextSelectionRange range;
    int status;
    if (mm_text_selection_rebase(selection, at, inserted, deleted, &range))
    {
        status = host->select(context, range.anchor, range.focus);
        if (status <= 0)
            return status;
    }
    status = host->reflow(context, at, inserted, deleted);
    if (status <= 0)
        return status;
    return mm_text_selection_refresh_ruler(selection, 1, &host->ruler, context);
}

void mm_text_selection_move_range(const MMTextSelection *selection, MMI32 target, int extend, int move_past_range,
                                  MMTextSelectionRange *result)
{
    MMI32 anchor = selection->anchor, focus = selection->focus;
    if (extend)
        focus = target;
    else
    {
        if (anchor == focus || move_past_range)
            focus = target;
        else if ((target > focus) != (focus > anchor))
            focus = anchor;
        anchor = focus;
    }
    result->anchor = anchor;
    result->focus = focus;
}

static int pointer_scroll(MMI32 *point, MMI32 first, MMI32 limit)
{
    if (*point < first)
    {
        *point = first;
        return MM_DOC_SCROLL_LINE_UP;
    }
    if (*point >= limit)
    {
        *point = mm_signed_word((MMU32)limit - 1);
        return MM_DOC_SCROLL_LINE_DOWN;
    }
    return MM_DOC_SCROLL_NONE;
}

int mm_text_selection_pointer(const MMTextPointerEvent *event, const MMTextSelection *selection, int *word_mode,
                              MMTextCaretColumn *column, const MMTextPointerServices *host, void *context)
{
    MMPixelRect bounds;
    MMI32 x = event->x, y = event->y, hit;
    MMTextSelectionRange range;
    int status, horizontal, vertical, word, extend, forward;
    if (event->down)
    {
        if (word_mode)
            *word_mode = event->clicks > 1 && !event->shift;
        status = host->capture(context, 1);
        if (status <= 0)
            return status;
    }

    status = host->bounds(context, &bounds);
    if (status <= 0)
        return status;
    horizontal = pointer_scroll(&x, bounds.left, bounds.right);
    vertical = pointer_scroll(&y, bounds.top, bounds.bottom);
    if (horizontal != MM_DOC_SCROLL_NONE || vertical != MM_DOC_SCROLL_NONE)
    {
        status = host->scroll(context, horizontal, vertical);
        if (status <= 0)
            return status;
    }

    word = word_mode && *word_mode;
    status = host->hit(context, x, y, !word, &hit);
    if (status < 0)
        return status;
    if (status > 0)
    {
        extend = !event->down || event->shift;
        mm_text_selection_move_range(selection, hit, extend, 1, &range);
        if (word)
        {
            if (!extend)
            {
                status = host->step_word(context, mm_signed_word((MMU32)hit + 1), 0, &range.anchor);
                if (status <= 0)
                    return status;
                hit = range.anchor;
            }
            forward = hit >= range.anchor;
            status = host->step_word(context, forward ? hit : mm_signed_word((MMU32)hit + 1), forward, &range.focus);
            if (status <= 0)
                return status;
        }
        status = host->select(context, range.anchor, range.focus);
        if (status <= 0)
            return status;
        if (column)
            column->valid = 0;
    }

    status = host->show(context);
    if (status <= 0)
        return status;
    if (host->reveal)
    {
        status = host->reveal(context);
        if (status <= 0)
            return status;
    }
    return event->held ? 1 : host->capture(context, 0);
}

int mm_text_selection_navigate_to(const MMTextSelection *selection, MMI32 target, int extend, int move_past_range,
                                   const MMTextNavigationEffects *effects, void *context)
{
    MMTextSelectionRange range;
    int status;
    mm_text_selection_move_range(selection, target, extend, move_past_range, &range);
    status = effects->select(context, range.anchor, range.focus);
    return status > 0 ? effects->reveal(context) : status;
}

static int rich_vertical_target(MMI32 focus, MMTextCaretColumn *column, int down, int page, MMI32 horizontal,
                                 const MMRichTextNavigationServices *host, void *context, MMI32 *target)
{
    MMRichTextScrollLine line, next;
    MMI32 offset, length, height;
    int status = host->lines.find(context, MM_RICH_SCROLL_BY_CHARACTER, focus, &line);
    if (status <= 0)
        return status;
    if (!column->valid)
    {
        status = host->caret_offset(context, line.character, focus, &offset);
        if (status <= 0)
            return status;
        column->x = mm_signed_word((MMU32)line.left + (MMU32)offset);
        column->valid = 1;
    }

    if (down)
    {
        status = host->length(context, &length);
        if (status <= 0)
            return status;
        if (line.characters >= length - line.character)
        {
            *target = length;
            return 1;
        }
    }
    else if (line.index == 0)
    {
        *target = 0;
        return 1;
    }

    if (page)
    {
        status = host->lines.view_height(context, &height);
        if (status <= 0)
            return status;
        status = mm_document_rich_page_line(&line, down, height, host->lines.find, context, &next);
    }
    else
        status = host->lines.find(context, MM_RICH_SCROLL_BY_INDEX, line.index + (down ? 1 : -1), &next);
    if (status <= 0)
        return status;
    return host->hit(context, &next, mm_signed_word((MMU32)column->x - (MMU32)horizontal), target);
}

int mm_text_selection_rich_navigate(const MMTextSelection *selection, MMTextCaretColumn *column, int action,
                                     int command, int shift, MMI32 horizontal,
                                     const MMRichTextNavigationServices *host, const MMTextNavigationEffects *effects,
                                     void *context)
{
    MMRichTextScrollLine line;
    MMI32 focus = selection->focus, target = 0;
    int status = 1, vertical = 0;
    switch (action)
    {
    case MM_TEXT_KEY_HOME:
    case MM_TEXT_KEY_END:
        if (command)
        {
            if (action == MM_TEXT_KEY_END)
                status = host->length(context, &target);
        }
        else
        {
            status = host->lines.find(context, MM_RICH_SCROLL_BY_CHARACTER, focus, &line);
            if (status <= 0)
                return status;
            target = line.character;
            if (action == MM_TEXT_KEY_END)
                status = host->step(context, line.character + line.characters, 0, 0, &target);
        }
        break;
    case MM_TEXT_KEY_LEFT:
    case MM_TEXT_KEY_RIGHT:
        status = host->step(context, focus, action == MM_TEXT_KEY_RIGHT, command, &target);
        break;
    case MM_TEXT_KEY_UP:
    case MM_TEXT_KEY_DOWN:
    case MM_TEXT_KEY_PAGE_UP:
    case MM_TEXT_KEY_PAGE_DOWN:
        vertical = 1;
        status = rich_vertical_target(focus, column, action == MM_TEXT_KEY_DOWN || action == MM_TEXT_KEY_PAGE_DOWN,
                                      action == MM_TEXT_KEY_PAGE_UP || action == MM_TEXT_KEY_PAGE_DOWN,
                                      horizontal, host, context, &target);
        break;
    default:
        return 0;
    }
    if (status <= 0)
        return status;
    if (!vertical)
        column->valid = 0;
    return mm_text_selection_navigate_to(selection, target, shift, command, effects, context);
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

static int byte_selection_x(const MMByteTextView *text, const MMByteTextSelectionLayout *layout,
                             MMI32 line, MMI32 byte, MMI32 *x)
{
    const MMByteTextMetrics *metrics = layout->metrics;
    MMI32 first, count;
    int status;
    if (line < 0 || line >= layout->visible || (MMU32)line >= text->lines.count)
    {
        *x = 0;
        return 1;
    }

    first = mm_byte_text_line_at(text, line, layout->pieces->length);
    count = byte > first ? byte - first : 0;
    if (count > MM_BYTE_TEXT_CACHE_BYTES)
        count = MM_BYTE_TEXT_CACHE_BYTES;
    status = mm_byte_text_read_line(text, layout->pieces, line, layout->characters, count, metrics->unit, &first, &count);
    if (status != MM_DATA_OK && status != MM_DATA_IO)
        return 0;

    /* Keep the origin when a missing tab width prevents measurement. */
    *x = metrics->origin;
    status = mm_byte_text_measure(metrics, layout->characters, count, x);
    return status < 0 ? status : 1;
}

int mm_text_selection_byte_rects(const MMByteTextView *text, MMI32 first, MMI32 last, int draw_caret,
                                 const MMByteTextSelectionLayout *layout, void *context, MMTextSelectionRects *out)
{
    MMTextSelectionRects result = {0};
    MMTextSelectionEdge start, end;
    MMPixelRect clip;
    MMI32 visible = layout->visible, line_height = layout->line_height;
    MMI32 start_line, end_line;
    int status;
    if (line_height <= 0 || visible < 0)
        return 0;
    if (first == last)
    {
        start_line = draw_caret ? mm_byte_text_line_index(text, first, visible) : -1;
        if (start_line >= 0 && start_line < visible)
        {
            status = byte_selection_x(text, layout, start_line, first, &start.x);
            if (status <= 0)
                return status;
            byte_line_edges(start_line, line_height, &start);
            status = layout->bounds(context, &clip);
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
            status = layout->bounds(context, &clip);
            if (status <= 0)
                return status;
            status = byte_selection_x(text, layout, start_line, first, &start.x);
            if (status <= 0)
                return status;
            byte_line_edges(start_line, line_height, &start);
            status = byte_selection_x(text, layout, end_line, last, &end.x);
            if (status <= 0)
                return status;
            byte_line_edges(end_line, line_height, &end);
            range_rects(&result, &clip, &start, &end, start_line == end_line, layout->metrics->origin, clip.right);
        }
    }
    *out = result;
    return 1;
}

static int paint_rects(const MMTextSelectionRects *rects, int mode,
                       const MMTextSelectionPaintServices *paint, void *context)
{
    unsigned i;
    int status;
    int (*draw)(void *, const MMPixelRect *) = rects->caret ? paint->invert_caret : paint->highlight_range;
    for (i = 0; i < rects->count; ++i)
    {
        const MMPixelRect *rect = &rects->rect[i];
        status = mode == MM_GRAPHICS_DAMAGE_DRAW ? draw(context, rect) : paint->invalidate(context, rect, mode);
        if (status <= 0)
            return status;
    }
    return 1;
}

int mm_text_selection_rich_paint(MMI32 first, MMI32 last, int draw_caret, MMI32 left, int mode,
                                 const MMRichTextSelectionLayout *layout, const MMTextSelectionPaintServices *paint,
                                 void *context)
{
    MMTextSelectionRects rects;
    int status = mm_text_selection_rich_rects(first, last, draw_caret, left, layout, context, &rects);
    if (status <= 0)
        return status;
    return paint_rects(&rects, mode, paint, context);
}

int mm_text_selection_byte_paint(const MMByteTextView *text, MMI32 first, MMI32 last, int draw_caret, int draw,
                                 const MMByteTextSelectionLayout *layout, const MMTextSelectionPaintServices *paint,
                                 void *context)
{
    MMTextSelectionRects rects;
    int mode;
    int status = mm_text_selection_byte_rects(text, first, last, draw_caret, layout, context, &rects);
    if (status <= 0)
        return status;
    mode = rects.caret ? MM_GRAPHICS_DAMAGE_MARK : MM_GRAPHICS_DAMAGE_DEFAULT;
    return paint_rects(&rects, draw ? MM_GRAPHICS_DAMAGE_DRAW : mode, paint, context);
}
