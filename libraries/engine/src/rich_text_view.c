#include "mm/rich_text_view.h"
#include "mm/wide.h"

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
