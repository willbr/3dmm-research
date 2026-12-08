/* Byte-stream line formatting converted from Kauai textdoc.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/byte_text.h"
#include "mm/document_scroll.h"
#include "mm/graphics_damage.h"
#include "mm/wide.h"
#include <string.h>

static MMI32 minimum(MMI32 a, MMI32 b)
{
    return a < b ? a : b;
}
static MMI32 maximum(MMI32 a, MMI32 b)
{
    return a > b ? a : b;
}
static int in(MMI32 at, MMI32 first, MMI32 end)
{
    return at >= first && at < end;
}
static void store_unit(void *output, MMI32 index, unsigned unit, unsigned char ch)
{
    unsigned char *p = (unsigned char *)output + index * unit;
    unsigned short wide = ch;
    if (unit == 1)
        *p = ch;
    else
        memcpy(p, &wide, 2);
}
static MMI32 *rows(const MMByteTextView *v)
{
    return (MMI32 *)v->storage.buffers[0].data;
}
int mm_byte_text_init(MMByteTextView *v, const MMStorageAllocator *allocator, int trash)
{
    MMI32 first = 0;
    memset(v, 0, sizeof(*v));
    if (mm_storage_init(&v->storage, allocator) != MM_STORAGE_OK)
        return 0;
    v->lines.storage = &v->storage;
    v->lines.width = sizeof(first);
    v->lines.free_count = -1;
    v->lines.trash_unused = trash;
    v->storage.min_grow[0] = 20 * sizeof(first);
    return mm_array_add(&v->lines, &first, NULL) == MM_STORAGE_OK;
}
int mm_byte_text_dispose(MMByteTextView *v)
{
    if (!v->lines.storage)
        return 1;
    if (mm_storage_dispose(&v->storage) != MM_STORAGE_OK)
        return 0;
    v->lines.storage = NULL;
    v->lines.count = 0;
    return 1;
}
int mm_byte_text_fetch(MMByteTextView *v, MMPieceTable *pieces, MMI32 at, unsigned char *out)
{
    MMI32 first, end, size = MM_BYTE_TEXT_CACHE_BYTES, length = pieces->length;
    if (!in(at, v->cache_first, v->cache_end))
    {
        if (!in(at, 0, length))
            return 0;
        first = maximum(0, minimum(at - size / 2, length - size));
        end = minimum(length, first + size);
        if (v->cache_first < v->cache_end && in(v->cache_first, at, end))
        {
            if (end > v->cache_end)
            {
                end = v->cache_end;
                first = maximum(0, end - size);
            }
            memmove(v->cache + (v->cache_first - first), v->cache, end - v->cache_first);
            mm_piece_table_read(pieces, first, v->cache, v->cache_first - first);
        }
        else if (v->cache_first < v->cache_end && in(v->cache_end, first, at + 1))
        {
            if (first < v->cache_first)
            {
                first = v->cache_first;
                end = minimum(length, first + size);
            }
            memmove(v->cache, v->cache + (first - v->cache_first), v->cache_end - first);
            mm_piece_table_read(pieces, v->cache_end, v->cache + (v->cache_end - first), end - v->cache_end);
        }
        else
            mm_piece_table_read(pieces, first, v->cache, end - first);
        v->cache_first = first;
        v->cache_end = end;
    }
    *out = v->cache[at - v->cache_first];
    return 1;
}
void mm_byte_text_invalidate(MMByteTextView *v, MMI32 at, MMI32 inserted, MMI32 deleted)
{
    MMI32 end = at + deleted;
    if (v->cache_end <= v->cache_first)
        return;
    if ((v->cache_end <= at) != (v->cache_first <= at) || (v->cache_end >= end) != (v->cache_first >= end) ||
        in(v->cache_first, at + 1, end))
        v->cache_first = v->cache_end = 0;
    else if (v->cache_first > at)
    {
        v->cache_first += inserted - deleted;
        v->cache_end += inserted - deleted;
    }
}
int mm_byte_text_line_start(MMByteTextView *v, MMPieceTable *pieces, MMI32 at, MMI32 *out)
{
    unsigned char ch;
    MMI32 original = at, lf = 0, first;
    if (at < 0 || (MMU32)at > pieces->length)
        return 0;
    if (at > 0 && mm_byte_text_fetch(v, pieces, at, &ch) && ch == 10)
        ++lf;
    while (at > 0)
    {
        mm_byte_text_fetch(v, pieces, --at, &ch);
        if (ch == 10)
            ++lf;
        else
        {
            first = at + 1 + lf;
            if (ch == 13 && first <= original)
            {
                *out = first;
                return 1;
            }
            lf = 0;
        }
    }
    *out = 0;
    return 1;
}
int mm_byte_text_next_line(MMByteTextView *v, MMPieceTable *pieces, MMI32 at, MMI32 *out, void *text, MMI32 capacity,
                           unsigned unit)
{
    unsigned char ch;
    MMI32 copied = 0;
    int cr = 0;
    if (!text)
        capacity = 0;
    while (mm_byte_text_fetch(v, pieces, at, &ch))
    {
        if (ch != 10)
        {
            if (cr)
                break;
            cr = ch == 13;
        }
        if (copied < capacity)
            store_unit(text, copied++, unit, ch);
        ++at;
    }
    if (cr)
        *out = at;
    return cr;
}
int mm_byte_text_read(MMPieceTable *pieces, MMI32 first, MMI32 count, void *output, unsigned unit)
{
    unsigned char *data = (unsigned char *)output;
    int result = mm_piece_table_read(pieces, first, output, count);
    if (unit == 2 && (result == MM_DATA_OK || result == MM_DATA_IO))
        while (count > 0)
        {
            --count;
            store_unit(output, count, unit, data[count]);
        }
    return result;
}
MMI32 mm_byte_text_line_at(const MMByteTextView *v, MMI32 line, MMI32 end)
{
    if (line < 0)
        return 0;
    return (MMU32)line < v->lines.count ? rows(v)[line] : end;
}
int mm_byte_text_read_line(const MMByteTextView *v, MMPieceTable *pieces, MMI32 row, void *text, MMI32 capacity,
                           unsigned unit, MMI32 *first, MMI32 *count)
{
    MMI32 end = pieces->length, start, next, length;
    int status;
    if (row < 0 || capacity < 0 || (unit != 1 && unit != 2))
        return MM_DATA_ARGUMENT;
    start = mm_byte_text_line_at(v, row, end);
    next = (MMU32)row < v->lines.count ? mm_byte_text_line_at(v, row + 1, end) : end;
    length = minimum(capacity, next - start);
    status = mm_byte_text_read(pieces, start, length, text, unit);
    if (status == MM_DATA_OK || status == MM_DATA_IO)
    {
        *first = start;
        *count = length;
    }
    return status;
}
MMI32 mm_byte_text_line_index(const MMByteTextView *v, MMI32 at, MMI32 visible)
{
    MMI32 first = 0, end = v->lines.count, mid, offset;
    if (visible < end)
        end = visible + 1;
    while (first < end)
    {
        mid = (first + end) / 2;
        offset = rows(v)[mid];
        if (offset < at)
            first = mid + 1;
        else if (offset > at)
            end = mid;
        else
            return mid;
    }
    return first - 1;
}
int mm_byte_text_cached_line_start(MMByteTextView *v, MMPieceTable *pieces, MMI32 visible, MMI32 at, MMI32 *first)
{
    MMI32 line = mm_byte_text_line_index(v, at, visible);
    if (in(line, 0, visible))
    {
        *first = rows(v)[line];
        return 1;
    }
    return mm_byte_text_line_start(v, pieces, at, first);
}
int mm_byte_text_cached_next_line(MMByteTextView *v, MMPieceTable *pieces, MMI32 visible, MMI32 at, MMI32 *next,
                                  void *text, MMI32 capacity, unsigned unit)
{
    if (!text || capacity == 0)
    {
        MMI32 line = mm_byte_text_line_index(v, at, visible);
        if (in(line, 0, (MMI32)v->lines.count - 1))
        {
            *next = rows(v)[line + 1];
            return 1;
        }
    }
    return mm_byte_text_next_line(v, pieces, at, next, text, capacity, unit);
}
void mm_byte_text_set_first_line(MMByteTextView *v, MMI32 at)
{
    rows(v)[0] = at;
}
static int reformat(MMByteTextView *v, MMPieceTable *pieces, MMI32 first, MMI32 visible, MMI32 *out_added)
{
    MMI32 at, old, line, added = 0;
    int ok = 1;
    first = minimum(first, (MMI32)v->lines.count - 1);
    at = rows(v)[first];
    for (line = first + 1; line <= visible; ++line)
    {
        if (!mm_byte_text_next_line(v, pieces, at, &at, NULL, 0, 1))
        {
            mm_array_set_count(&v->lines, line);
            goto publish;
        }
        while ((MMU32)line < v->lines.count)
        {
            old = rows(v)[line];
            if (old == at)
                goto done;
            if (old > at)
                break;
            mm_array_delete(&v->lines, line, 1);
        }
        if (mm_array_insert(&v->lines, line, &at, 1) != MM_STORAGE_OK)
        {
            if ((MMU32)line >= v->lines.count)
            {
                ok = 0;
                goto publish;
            }
            rows(v)[line] = at;
        }
        ++added;
    }
done:
    if (v->lines.count > (MMU32)visible + 1)
        mm_array_set_count(&v->lines, visible + 1);
publish:
    if (out_added)
        *out_added = added;
    return ok;
}
int mm_byte_text_reformat(MMByteTextView *v, MMPieceTable *pieces, MMI32 first, MMI32 visible)
{
    return reformat(v, pieces, first, visible, NULL);
}

int mm_byte_text_font_init(MMByteTextFont *font, MMI32 id, MMU32 style, MMI32 size, MMByteTextMeasureSpace measure,
                           void *context)
{
    MMI32 width, height;
    int status = measure(context, id, style, size, &width, &height);
    if (status <= 0)
        return status;
    font->id = id;
    font->style = style;
    font->size = size;
    font->line_height = height;
    font->tab_width = mm_signed_word((MMU32)width * 4);
    return 1;
}

MMI32 mm_byte_text_horizontal_max(const MMByteTextFont *font)
{
    return mm_signed_word((MMU32)font->tab_width * 100);
}

static int format_byte_view(MMByteTextView *view, MMPieceTable *pieces, MMI32 first, MMI32 visible,
                             const MMByteTextViewServices *host, void *context)
{
    int status;
    if (mm_byte_text_reformat(view, pieces, first, visible))
        return 1;
    status = host->warn_reformat(context);
    return status < 0 ? status : 1;
}

int mm_byte_text_view_init(MMByteTextView *view, MMPieceTable *pieces, const MMByteTextViewport *viewport,
                            const MMStorageAllocator *allocator, int trash, const MMByteTextViewServices *host,
                            void *context)
{
    int status = host->register_view(context);
    if (status <= 0)
        return status;
    if (!mm_byte_text_init(view, allocator, trash))
        return 0;
    return format_byte_view(view, pieces, 0, viewport->visible, host, context);
}

int mm_byte_text_view_resize(MMByteTextView *view, MMPieceTable *pieces, MMByteTextViewport *viewport,
                              MMI32 height, MMI32 line_height, const MMByteTextViewServices *host, void *context)
{
    MMI32 whole = 0, partial = 0;
    int status;
    if (height > 0 && line_height > 0)
    {
        whole = height / line_height;
        partial = height % line_height != 0;
    }
    viewport->visible = maximum(1, whole + partial);
    viewport->whole = maximum(1, whole);
    if (view->lines.count)
    {
        status = format_byte_view(view, pieces, viewport->visible, viewport->visible, host, context);
        if (status < 0)
            return status;
    }
    return host->resize_parent(context);
}

int mm_byte_text_reformat_edit(MMByteTextView *v, MMPieceTable *pieces, MMI32 visible, MMI32 first, MMI32 inserted,
                              MMI32 deleted, MMI32 *changed_line, MMI32 *added, MMI32 *removed)
{
    MMI32 at, end = first + deleted, line, i;
    int ok;
    if (in(rows(v)[0] - 1, first, end) && mm_byte_text_line_start(v, pieces, first, &at))
        rows(v)[0] = at;
    for (line = 0; (MMU32)line < v->lines.count && rows(v)[line] <= first; ++line)
    {
    }
    *removed = 0;
    while (deleted > 0 && (MMU32)line < v->lines.count && rows(v)[line] <= end)
    {
        mm_array_delete(&v->lines, line, 1);
        ++*removed;
    }
    if (inserted != deleted)
        for (i = line; (MMU32)i < v->lines.count; ++i)
            rows(v)[i] += inserted - deleted;
    ok = reformat(v, pieces, maximum(0, line - 1), visible, added);
    *changed_line = line;
    return reformat(v, pieces, visible, visible, NULL) && ok;
}

int mm_byte_text_refresh_edit(MMByteTextView *v, MMPieceTable *pieces, MMI32 visible, MMI32 first, MMI32 inserted,
                              MMI32 deleted, MMTextSelection *selection, const MMTextSelectionServices *services,
                              void *context, MMByteTextRowChanges *change)
{
    MMTextSelectionRange range;
    if (mm_text_selection_rebase(selection, first, inserted, deleted, &range))
    {
        int status = mm_text_selection_update(selection, range.anchor, range.focus, pieces->length,
                                              MM_GRAPHICS_DAMAGE_MARK, 0, services, context);
        if (status < 0)
            return status;
    }
    mm_byte_text_invalidate(v, first, inserted, deleted);
    return mm_byte_text_reformat_edit(v, pieces, visible, first, inserted, deleted,
                                     &change->first, &change->inserted, &change->deleted);
}

void mm_byte_text_edit_redraw(const MMByteTextRowChanges *change, const MMPixelRect *view, MMI32 visible,
                              MMI32 line_height, int active, MMTextRedraw *redraw)
{
    MMU32 first = change->first, inserted = change->inserted, deleted = change->deleted;
    MMU32 height = line_height;
    MMI32 inserted_height, deleted_height;
    MMPixelRect dirty = *view;
    memset(redraw, 0, sizeof(*redraw));

    if (first > 0)
    {
        --first;
        ++inserted;
        ++deleted;
    }
    dirty.top = mm_signed_word(first * height);
    redraw->reset_column = active != 0;
    if (!active)
    {
        if (inserted == deleted)
            dirty.bottom = mm_signed_word((first + inserted) * height);
        redraw->invalidate_mode = MM_GRAPHICS_DAMAGE_DEFAULT;
        redraw->invalidate_needed = 1;
    }
    else
    {
        inserted_height = mm_signed_word(inserted * height);
        deleted_height = mm_signed_word(deleted * height);
        dirty.bottom = mm_signed_word((MMU32)dirty.top + (MMU32)minimum(inserted_height, deleted_height));
        if (inserted != deleted && visible > mm_signed_word(first + inserted - deleted))
        {
            redraw->scroll = *view;
            redraw->scroll.top = dirty.bottom;
            redraw->scroll_y = mm_signed_word((MMU32)inserted_height - (MMU32)deleted_height);
            redraw->scroll_mode = MM_GRAPHICS_DAMAGE_DRAW;
        }
        redraw->invalidate_mode = MM_GRAPHICS_DAMAGE_DRAW;
        redraw->invalidate_needed = dirty.left < dirty.right && dirty.top < dirty.bottom;
    }
    redraw->invalidate = dirty;
}

int mm_byte_text_view_after_edit(MMByteTextView *view, MMPieceTable *pieces, MMI32 visible, MMI32 first,
                                  MMI32 inserted, MMI32 deleted, MMTextSelection *selection, MMTextCaretColumn *column,
                                  const MMByteTextViewEditServices *services, void *context)
{
    MMByteTextRowChanges changes;
    MMByteTextEditLayout layout;
    MMTextRedraw redraw;
    int status = mm_byte_text_refresh_edit(view, pieces, visible, first, inserted, deleted, selection,
                                           services->selection, context, &changes);
    if (status < 0)
        return status;
    if (status == 0)
    {
        status = services->warn_reformat(context);
        if (status <= 0)
            return status;
    }
    status = services->layout(context, &layout);
    if (status <= 0)
        return status;
    mm_byte_text_edit_redraw(&changes, &layout.bounds, layout.visible, layout.line_height, layout.active, &redraw);
    return mm_text_redraw_apply(&redraw, column, services->redraw, context);
}

MMI32 mm_byte_text_scroll_max(MMByteTextView *v, MMPieceTable *pieces, MMI32 visible)
{
    MMI32 first = 0;
    mm_byte_text_cached_line_start(v, pieces, visible, (MMI32)pieces->length - 1, &first);
    return first;
}

static MMI32 page_lines(MMI32 whole)
{
    return whole > 1 ? whole - 1 : 1;
}
int mm_byte_text_scroll(MMByteTextView *v, MMPieceTable *pieces, MMI32 action, MMI32 value, MMI32 visible,
                         MMI32 whole, MMI32 line_height, MMI32 *first, MMI32 *delta)
{
    MMI32 old, target, at, lines = 0, pixels;
    int ok = 1;
    if (!v->lines.count || visible < 0 || whole < 0 || line_height <= 0)
        return 0;
    old = target = rows(v)[0];
    switch (action)
    {
    case MM_DOC_SCROLL_TO_VALUE:
        value = maximum(0, minimum(value, mm_byte_text_scroll_max(v, pieces, visible)));
        mm_byte_text_cached_line_start(v, pieces, visible, value, &target);
        at = minimum(old, target);
        while (lines < visible && mm_byte_text_cached_next_line(v, pieces, visible, at, &at, NULL, 0, 1) &&
               at <= maximum(old, target))
            ++lines;
        break;
    case MM_DOC_SCROLL_PAGE_DOWN:
    case MM_DOC_SCROLL_LINE_DOWN:
        lines = action == MM_DOC_SCROLL_PAGE_DOWN ? page_lines(whole) : 1;
        lines = minimum(lines, (MMI32)v->lines.count - 1);
        target = rows(v)[lines];
        break;
    case MM_DOC_SCROLL_PAGE_UP:
    case MM_DOC_SCROLL_LINE_UP:
        at = action == MM_DOC_SCROLL_PAGE_UP ? page_lines(whole) : 1;
        while (lines < at && mm_byte_text_line_start(v, pieces, target - 1, &target))
            ++lines;
        break;
    default:
        return 0;
    }

    pixels = lines <= 0x7fffffffL / line_height ? lines * line_height : 0x7fffffffL;
    *delta = target < old ? -pixels : pixels;
    *first = target;
    if (target != old)
    {
        mm_byte_text_set_first_line(v, target);
        ok = mm_byte_text_reformat(v, pieces, 0, visible);
        if (!mm_byte_text_reformat(v, pieces, visible, visible))
            ok = 0;
    }
    return ok ? 1 : -1;
}

int mm_byte_text_view_scroll(MMByteTextView *view, MMDocumentScroll *scroll, MMI32 width, MMI32 horizontal,
                             MMI32 vertical, MMI32 x, MMI32 y, const MMByteTextScrollServices *host, void *context)
{
    MMByteTextScrollLayout layout;
    MMI32 dx = 0, dy = 0, first;
    int status = mm_document_scroll_horizontal(scroll, horizontal, width, x, context, host->maximum, &dx);
    if (status < 0)
        return status;
    if (!status && horizontal != MM_DOC_SCROLL_NONE)
    {
        status = host->diagnostic(context, MM_BYTE_SCROLL_BAD_HORIZONTAL);
        if (status < 0)
            return status;
    }

    if (vertical != MM_DOC_SCROLL_NONE)
    {
        status = host->layout(context, &layout);
        if (status <= 0)
            return status;
        status = mm_byte_text_scroll(view, layout.pieces, vertical, y, layout.visible, layout.whole,
                                     layout.line_height, &first, &dy);
        if (status != 0)
            scroll->vertical = first;
        if (status <= 0)
        {
            status = host->diagnostic(context, status < 0 ? MM_BYTE_SCROLL_PARTIAL_REFORMAT : MM_BYTE_SCROLL_BAD_VERTICAL);
            if (status < 0)
                return status;
        }
    }
    return mm_document_scroll_finish(dx, dy, &host->effects, context);
}

static unsigned text_unit(const unsigned char *text, MMI32 index, unsigned unit)
{
    unsigned short wide;
    if (unit == 1)
        return text[index];
    memcpy(&wide, text + index * unit, 2);
    return wide;
}

static int is_line_ending(unsigned ch)
{
    return ch == 13 || ch == 10;
}

static int fill_background(const MMByteTextPaint *paint, void *context, MMI32 left, MMI32 top, MMI32 right, MMI32 bottom)
{
    MMPixelRect rect;
    rect.left = left;
    rect.top = top;
    rect.right = right;
    rect.bottom = bottom;
    return paint->fill_background(context, &rect);
}

static int walk_line(const MMByteTextMetrics *host, void *characters, MMI32 count, MMI32 *end_x,
                      const MMByteTextPaint *paint, const MMPixelRect *clip, MMI32 y, MMI32 bottom)
{
    unsigned char *text = characters;
    MMI32 at = 0, first, width, x, previous = 0;
    MMU32 advance = 0, tab = (MMU32)host->tab_width;
    unsigned ch;
    int status;
    while (at < count)
    {
        while (at < count)
        {
            ch = text_unit(text, at, host->unit);
            if (ch == 9)
            {
                if (host->tab_width <= 0)
                    return 0;
                advance += tab - advance % tab;
            }
            else if (!is_line_ending(ch))
                break;
            ++at;
        }
        x = mm_signed_word((MMU32)host->origin + advance);
        if (paint && x > previous && x > clip->left && previous < clip->right)
        {
            status = fill_background(paint, host->context, previous, y, x, bottom);
            if (status <= 0)
                return status;
        }

        first = at;
        while (at < count)
        {
            ch = text_unit(text, at, host->unit);
            if (ch == 9 || is_line_ending(ch))
                break;
            ++at;
        }
        if (at > first)
        {
            status = host->measure_run(host->context, text + first * host->unit, at - first, &width);
            if (status <= 0)
                return status;
            advance += (MMU32)width;
            if (paint && mm_signed_word((MMU32)host->origin + advance) > clip->left && x < clip->right)
            {
                status = paint->draw_run(host->context, text + first * host->unit, at - first, x, y);
                if (status <= 0)
                    return status;
            }
        }
        previous = mm_signed_word((MMU32)host->origin + advance);
    }
    if (paint && previous < clip->right)
        return fill_background(paint, host->context, previous, y, clip->right, bottom);
    if (end_x)
        *end_x = mm_signed_word((MMU32)host->origin + advance);
    return 1;
}

int mm_byte_text_measure(const MMByteTextMetrics *host, void *characters, MMI32 count, MMI32 *x)
{
    int status;
    if ((host->unit != 1 && host->unit != 2) || count < 0)
        return 0;
    status = host->set_font(host->context);
    if (status <= 0)
        return status;
    return walk_line(host, characters, count, x, NULL, NULL, 0, 0);
}

int mm_byte_text_measure_caret(MMByteTextView *v, MMPieceTable *pieces, MMI32 visible, MMI32 byte,
                                void *text, const MMByteTextMetrics *host, MMI32 *x)
{
    MMI32 first, count;
    int status;
    if ((host->unit != 1 && host->unit != 2) ||
        !mm_byte_text_cached_line_start(v, pieces, visible, byte, &first))
        return 0;
    count = minimum(byte - first, MM_BYTE_TEXT_CACHE_BYTES);
    status = mm_byte_text_read(pieces, first, count, text, host->unit);
    if (status != MM_DATA_OK && status != MM_DATA_IO)
        return 0;
    return mm_byte_text_measure(host, text, count, x);
}

int mm_byte_text_draw(const MMByteTextView *v, MMPieceTable *pieces, const MMPixelRect *view, const MMPixelRect *clip,
                      MMI32 line_height, void *text, const MMByteTextMetrics *host, const MMByteTextPaint *paint,
                      int selection_visible)
{
    MMPixelRect trailing = *view;
    MMI32 row, limit, y, bottom, first, count;
    int status;
    if ((host->unit != 1 && host->unit != 2) || line_height <= 0 || view->top < 0)
        return 0;
    mm_pixel_rect_intersect(&trailing, clip);
    if (trailing.left >= trailing.right || trailing.top >= trailing.bottom)
        return 1;

    status = host->set_font(host->context);
    if (status <= 0)
        return status;
    row = trailing.top / line_height;
    y = row * line_height;
    limit = trailing.bottom / line_height + (trailing.bottom % line_height != 0);
    limit = minimum(v->lines.count, limit);
    for (; row < limit; ++row)
    {
        status = mm_byte_text_read_line(v, pieces, row, text, MM_BYTE_TEXT_CACHE_BYTES, host->unit, &first, &count);
        if (status != MM_DATA_OK && status != MM_DATA_IO)
            return 0;
        bottom = mm_signed_word((MMU32)y + (MMU32)line_height);
        status = walk_line(host, text, count, NULL, paint, clip, y, bottom);
        if (status <= 0)
            return status;
        y = bottom;
    }
    trailing.top = y;
    status = paint->fill_background(host->context, &trailing);
    if (status <= 0)
        return status;
    if (selection_visible)
        return paint->draw_selection(host->context);
    return 1;
}

static MMU32 pixel_distance(MMI32 a, MMI32 b)
{
    return a < b ? (MMU32)b - (MMU32)a : (MMU32)a - (MMU32)b;
}

static int hit_line(void *text, MMI32 first, MMI32 count, MMI32 x, const MMByteTextMetrics *host, MMI32 *byte)
{
    MMI32 low = 0, mid, before, after;
    int status;
    while (count > 0 && is_line_ending(text_unit(text, count - 1, host->unit)))
        --count;
    while (low < count)
    {
        mid = low + (count - low) / 2;
        status = mm_byte_text_measure(host, text, mid, &after);
        if (status <= 0)
            return status;
        if (after < x)
            low = mid + 1;
        else
            count = mid;
    }
    if (low > 0)
    {
        status = mm_byte_text_measure(host, text, low - 1, &before);
        if (status <= 0)
            return status;
        status = mm_byte_text_measure(host, text, low, &after);
        if (status <= 0)
            return status;
        if (pixel_distance(x, before) < pixel_distance(x, after))
            --low;
    }
    *byte = first + low;
    return 1;
}

int mm_byte_text_hit_point(const MMByteTextView *v, MMPieceTable *pieces, MMI32 x, MMI32 y, MMI32 line_height,
                            void *text, const MMByteTextMetrics *host, MMI32 *byte)
{
    MMI32 row, first, count;
    int status;
    if (line_height <= 0 || mm_word_divide(y, line_height, 0, &row) != MM_WORD_DIVIDED)
        return 0;
    if (row < 0)
    {
        *byte = 0;
        return 1;
    }
    status = mm_byte_text_read_line(v, pieces, row, text, MM_BYTE_TEXT_CACHE_BYTES, host->unit, &first, &count);
    if (status != MM_DATA_OK && status != MM_DATA_IO)
        return 0;
    return hit_line(text, first, count, x, host, byte);
}

int mm_byte_text_hit_line(MMByteTextView *v, MMPieceTable *pieces, MMI32 visible, MMI32 at, MMI32 x,
                           void *text, const MMByteTextMetrics *host, MMI32 *byte)
{
    MMI32 first, end;
    if ((host->unit != 1 && host->unit != 2) || !mm_byte_text_cached_line_start(v, pieces, visible, at, &first))
        return 0;
    if (!mm_byte_text_next_line(v, pieces, first, &end, text, MM_BYTE_TEXT_CACHE_BYTES, host->unit))
        end = pieces->length;
    return hit_line(text, first, minimum(MM_BYTE_TEXT_CACHE_BYTES, end - first), x, host, byte);
}

static int byte_vertical_target(MMByteTextView *v, MMPieceTable *pieces, const MMByteTextNavigationLayout *layout,
                                 MMTextCaretColumn *column, MMI32 focus, int down, MMI32 steps, MMI32 *target)
{
    MMI32 at = focus, next, x;
    int status;
    if (!column->valid)
    {
        status = mm_byte_text_measure_caret(v, pieces, layout->visible, focus, layout->characters, layout->metrics, &x);
        if (status <= 0)
            return status;
        column->x = mm_signed_word((MMU32)x + (MMU32)layout->horizontal);
        column->valid = 1;
    }
    if (!down && !mm_byte_text_cached_line_start(v, pieces, layout->visible, at, &at))
        return 0;
    for (; steps > 0; --steps)
    {
        status = down ? mm_byte_text_cached_next_line(v, pieces, layout->visible, at, &next, NULL, 0, 1) :
                        mm_byte_text_cached_line_start(v, pieces, layout->visible, at - 1, &next);
        if (!status)
        {
            *target = down ? (MMI32)pieces->length : 0;
            column->valid = 0;
            return 1;
        }
        at = next;
    }
    x = mm_signed_word((MMU32)column->x - (MMU32)layout->horizontal);
    return mm_byte_text_hit_line(v, pieces, layout->visible, at, x, layout->characters, layout->metrics, target);
}

int mm_byte_text_navigate(MMByteTextView *v, MMPieceTable *pieces, const MMByteTextNavigationLayout *layout,
                          const MMTextSelection *selection, MMTextCaretColumn *column, int action, int command,
                          int shift, const MMTextNavigationEffects *effects, void *context)
{
    MMI32 focus = selection->focus, target = focus, step, length = (MMI32)pieces->length;
    int status, vertical = 0, move_past_range = 0;
    unsigned char ch;
    switch (action)
    {
    case MM_TEXT_KEY_HOME:
        if (command)
            target = 0;
        else
            mm_byte_text_cached_line_start(v, pieces, layout->visible, focus, &target);
        break;
    case MM_TEXT_KEY_END:
        if (command)
        {
            target = length;
            /* Command-End collapses toward the end even if focus is there. */
            move_past_range = focus == length;
        }
        else
        {
            if (!mm_byte_text_cached_next_line(v, pieces, layout->visible, focus, &target, NULL, 0, 1))
                target = length;
            while (target > focus && mm_byte_text_fetch(v, pieces, target - 1, &ch) && is_line_ending(ch))
                --target;
        }
        break;
    case MM_TEXT_KEY_LEFT:
    case MM_TEXT_KEY_RIGHT:
        step = action == MM_TEXT_KEY_RIGHT ? 1 : -1;
        for (target = focus + step; mm_byte_text_fetch(v, pieces, target, &ch) && ch == 10; target += step)
            ;
        break;
    case MM_TEXT_KEY_UP:
    case MM_TEXT_KEY_DOWN:
    case MM_TEXT_KEY_PAGE_UP:
    case MM_TEXT_KEY_PAGE_DOWN:
        vertical = 1;
        step = action == MM_TEXT_KEY_PAGE_UP || action == MM_TEXT_KEY_PAGE_DOWN ? page_lines(layout->whole) : 1;
        status = byte_vertical_target(v, pieces, layout, column, focus,
                                      action == MM_TEXT_KEY_DOWN || action == MM_TEXT_KEY_PAGE_DOWN, step, &target);
        if (status <= 0)
            return status;
        break;
    default:
        return 0;
    }
    if (!vertical)
        column->valid = 0;
    return mm_text_selection_navigate_to(selection, target, shift, move_past_range, effects, context);
}

int mm_byte_text_finish_edit(MMI32 at, MMI32 inserted, MMI32 deleted, const MMByteTextEditServices *s)
{
    int r = s->invalidate(s->context, at, inserted, deleted);
    if (r < 0)
        return r;
    r = s->caret(s->context, at + inserted);
    return r < 0 ? r : s->show(s->context);
}
int mm_byte_text_edit(const void *data, MMI32 bytes, MMI32 anchor, MMI32 focus, const MMByteTextEditServices *s)
{
    MMI32 first, end;
    int r = s->hide(s->context);
    if (r < 0)
        return r;
    first = minimum(anchor, focus);
    end = maximum(anchor, focus);
    if (first < 0 || bytes < 0 ||
        mm_piece_table_replace(s->pieces(s->context, NULL), first, end - first, data, bytes) != MM_DATA_OK)
        return 0;
    return mm_byte_text_finish_edit(first, bytes, end - first, s);
}
MMI32 mm_byte_text_rebase(MMI32 position, MMI32 at, MMI32 inserted, MMI32 deleted)
{
    return mm_text_rebase_position(position, at, inserted, deleted);
}
