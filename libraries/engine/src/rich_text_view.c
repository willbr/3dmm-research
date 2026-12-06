#include "mm/rich_text_view.h"
#include "mm/graphics_damage.h"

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

int mm_rich_text_view_activate(int active, const MMRichTextViewServices *services)
{
    MMRichTextViewRequest request = {0};
    request.value = active != 0;
    TRY(MM_RICH_VIEW_ACTIVATE_PARENT);
    if (!active)
    {
        request.value = MM_GRAPHICS_DAMAGE_SYSTEM;
        TRY(MM_RICH_VIEW_HIDE_SELECTION);
    }
    return 1;
}
