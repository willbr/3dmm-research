#include "mm/rich_text_view.h"
#include "mm/wide.h"

static MMI32 bound_tab_count(MMI32 count, MMI32 limit)
{
    return count < 1 ? 1 : count >= limit ? limit - 1 : count;
}

int mm_line_text_format_init(MMLineTextFormat *format, MMI32 id, MMU32 style, MMI32 size, MMI32 tabs,
                              MMMeasureFontSpace measure, void *context)
{
    MMI32 width;
    int status = measure(context, id, 0, size, &width, NULL);
    if (status <= 0)
        return status;
    format->font_id = id;
    format->font_size = size;
    format->style = style;
    format->space_width = width;
    format->tab_count = bound_tab_count(tabs, MM_STORAGE_LIMIT);
    return 1;
}

MMI32 mm_line_text_tab_width(const MMLineTextFormat *format)
{
    MMU32 width = ((MMU32)format->tab_count * (MMU32)format->space_width) & 0xffffU;
    return width < 0x8000U ? (MMI32)width : (MMI32)width - 0x10000L;
}

void mm_line_text_fetch_character(const MMLineTextFormat *format, MMI32 length, MMTextCharacterCache *result)
{
    result->value.style = format->style;
    result->value.font = format->font_id;
    result->value.height = format->font_size;
    result->value.offset = 0;
    result->value.foreground = 0x01000000UL;
    result->value.background = 0x01ffffffUL;
    result->first = 0;
    result->end = length;
}

void mm_line_text_fetch_paragraph(const MMLineTextFormat *format, MMI32 length, MMTextParagraphCache *result)
{
    result->value.justification = 0;
    result->value.indent = 0;
    result->value.tab = mm_line_text_tab_width(format);
    result->value.line = 256;
    result->value.extra_line = 0;
    result->value.after = 256;
    result->value.extra_after = 0;
    result->first = 0;
    result->end = length;
}

int mm_line_text_set_tab_width(MMLineTextFormat *format, MMI32 width, const MMLineTextTabServices *services,
                               void *context)
{
    MMI32 count, limit, length;
    int status;
    if (mm_word_divide(width, format->space_width, 0, &count) != MM_WORD_DIVIDED ||
        mm_word_divide(MM_LINE_TEXT_PAGE_WIDTH, format->space_width, 0, &limit) != MM_WORD_DIVIDED)
        return 0;
    count = bound_tab_count(count, limit);
    if (count == format->tab_count)
        return 0;
    format->tab_count = count;
    status = services->length(context, &length);
    if (status <= 0)
        return status;
    return services->reflow(context, 0, length, length);
}

#define CALL(op) services->call(services->context, op, &request)
#define TRY(op) do { int status_ = CALL(op); if (status_ < 0) return status_; } while (0)

int mm_rich_text_view_init(MMRichTextLineCache *cache, const MMStorageAllocator *allocator, int trash, int marked,
                            const MMRichTextViewServices *services)
{
    MMRichTextViewRequest request = {0};
    int status = CALL(MM_RICH_VIEW_REGISTER);
    if (status <= 0)
        return status;
    if (mm_rich_text_cache_init(cache, allocator, trash) != MM_STORAGE_OK)
        return 0;

    if (marked)
    {
        request.bounds.right = request.bounds.bottom = 1;
        request.value = 8;
        TRY(MM_RICH_VIEW_NEW_PORT);
    }
    else
        TRY(MM_RICH_VIEW_RETAIN_PORT);
    if (!request.port)
        return 0;
    TRY(MM_RICH_VIEW_NEW_FORMATTER);
    TRY(MM_RICH_VIEW_RELEASE_PORT);
    request.port = NULL;
    status = CALL(MM_RICH_VIEW_HAS_FORMATTER);
    if (status <= 0)
        return status;

    TRY(MM_RICH_VIEW_WIDTH);
    if (request.value > 0)
    {
        TRY(MM_RICH_VIEW_LENGTH);
        TRY(MM_RICH_VIEW_REFLOW);
    }
    return 1;
}

int mm_rich_text_view_dispose(MMRichTextLineCache *cache, const MMRichTextViewServices *services)
{
    MMRichTextViewRequest request = {0};
    if (mm_rich_text_cache_dispose(cache) != MM_STORAGE_OK)
        TRY(MM_RICH_VIEW_CACHE_DIAGNOSTIC);
    TRY(MM_RICH_VIEW_RELEASE_FORMATTER);
    return 1;
}

int mm_rich_text_view_reflow(MMRichTextLineCache *cache, MMRichTextViewport *viewport,
                             MMI32 at, MMI32 inserted, MMI32 deleted, int background_clear, int *clear,
                             MMTextCaretColumn *column, const MMRichTextReflowServices *services,
                             MMRichTextReflow *damage)
{
    *clear = background_clear != 0;
    column->valid = 0;
    return mm_rich_text_cache_reflow(cache, at, inserted, deleted, services, viewport, damage);
}

int mm_rich_text_view_reflow_and_redraw(MMI32 at, MMI32 inserted, MMI32 deleted, MMTextCaretColumn *column,
                                        const MMRichTextEditDamageServices *services, void *context)
{
    MMRichTextReflow damage;
    MMRichTextEditLayout layout;
    MMTextRedraw redraw;
    int status = services->reflow(context, at, inserted, deleted, &damage);
    if (status <= 0)
        return status;
    status = services->layout(context, &layout);
    if (status <= 0)
        return status;
    mm_rich_text_reflow_redraw(&damage, &layout.bounds, layout.active, layout.clear, layout.mark, &redraw);
    return mm_text_redraw_apply(&redraw, column, services->redraw, context);
}

MMI32 mm_rich_text_view_natural_width(MMI32 document_width, MMI32 inset)
{
    return mm_signed_word((MMU32)document_width + 2 * (MMU32)inset);
}

int mm_rich_text_view_natural_height(MMRichTextLineCache *cache, const MMRichTextCacheServices *services,
                                     MMI32 *height)
{
    MMRichTextLine last;
    int status = mm_rich_text_cache_lookup(cache, MM_RICH_CACHE_BY_INDEX, MM_STORAGE_LIMIT - 1, 1,
                                           services, &last, NULL);
    if (status < 0)
        return status;
    *height = mm_signed_word((MMU32)last.dypTot + (MMU32)last.dyp);
    return 0;
}

int mm_rich_text_view_caret(MMI32 character, const MMRichTextViewport *viewport, const MMDocumentScroll *scroll,
                            int measure_x, const MMRichTextCaretServices *services, void *context,
                            MMRichTextCaretPosition *position)
{
    MMRichTextLine line;
    MMI32 top, left, offset;
    int status;
    position->line_found = 0;
    status = services->line_at(context, character, &line);
    if (status < 0)
        return status;

    top = viewport ? mm_signed_word((MMU32)line.dypTot - (MMU32)viewport->top) : line.dypTot;
    left = scroll ? mm_signed_word((MMU32)line.xpLeft - (MMU32)scroll->horizontal) : line.xpLeft;
    position->top = top;
    position->bottom = mm_signed_word((MMU32)top + (MMU32)line.dyp);
    position->line_found = 1;
    if (measure_x)
    {
        status = services->measure(context, line.cpMin, character, &offset);
        if (status < 0)
            return status;
        position->x = mm_signed_word((MMU32)left + (MMU32)offset);
    }
    position->baseline = mm_signed_word((MMU32)top + (MMU32)line.dypAscent);
    return 0;
}

int mm_rich_text_view_scroll_limit(int axis, MMI32 inset, const MMRichTextViewLimitServices *services,
                                   void *context, MMI32 *limit)
{
    MMPixelRect bounds;
    MMI32 amount;
    int status;
    if (axis == MM_DOC_SCROLL_VERTICAL)
    {
        status = services->length(context, &amount);
        if (status <= 0)
            return status;
        *limit = mm_signed_word((MMU32)amount - 1);
        return 1;
    }
    if (axis != MM_DOC_SCROLL_HORIZONTAL)
        return 0;
    status = services->document_width(context, &amount);
    if (status <= 0)
        return status;
    amount = mm_rich_text_view_natural_width(amount, inset);
    status = services->bounds(context, &bounds);
    if (status <= 0)
        return status;
    amount = mm_signed_word((MMU32)amount - ((MMU32)bounds.right - (MMU32)bounds.left));
    *limit = amount > 0 ? amount : 0;
    return 1;
}

int mm_rich_text_view_scroll(MMRichTextViewport *viewport, MMDocumentScroll *scroll, MMI32 horizontal,
                             MMI32 vertical, MMI32 x, MMI32 y, MMI32 ruler_indent,
                             const MMRichTextViewScrollServices *host, void *context)
{
    MMPixelRect bounds;
    MMRichTextScrollLine first = {0};
    MMI32 dx = 0, dy = 0, length;
    int status = host->bounds(context, &bounds);
    if (status <= 0)
        return status;
    status = mm_document_scroll_horizontal(scroll, horizontal, bounds.right - bounds.left, x, context,
                                           host->maximum, &dx);
    if (status < 0)
        return status;
    if (status > 0)
    {
        status = host->ruler_origin(context, ruler_indent - scroll->horizontal);
        if (status <= 0)
            return status;
    }

    if (vertical != MM_DOC_SCROLL_NONE)
    {
        first.index = viewport->index;
        first.character = viewport->character;
        first.top = viewport->top;
        status = host->length(context, &length);
        if (status <= 0)
            return status;
        status = mm_document_scroll_rich_text(&first, vertical, y, length, &host->vertical, context, &dy);
        if (status < 0)
            return status;
        if (status > 0)
        {
            viewport->index = first.index;
            viewport->character = first.character;
            viewport->top = first.top;
        }
        scroll->vertical = viewport->character;
    }

    return mm_document_scroll_finish(dx, dy, &host->effects, context);
}
