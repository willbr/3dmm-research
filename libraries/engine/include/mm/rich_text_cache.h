/* Rich-text view line cache. Licensed under the MIT License. */
#ifndef MM_ENGINE_RICH_TEXT_CACHE_H
#define MM_ENGINE_RICH_TEXT_CACHE_H
#include "collections.h"
#include "pixel_raster.h"
#include "rich_text_layout.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMRichTextLineCache
{
    MMCollectionStorage storage;
    MMArray rows;
    MMI32 valid; /* Character and height offsets are current before this index. */
} MMRichTextLineCache;

/* The owning record starts zeroed and cannot be copied after initialization.
 * Edits invalidate offsets from the affected row. A view that already knows
 * the new offsets may advance valid after filling those rows. */
int mm_rich_text_cache_init(MMRichTextLineCache *, const MMStorageAllocator *, int trash_unused);
int mm_rich_text_cache_dispose(MMRichTextLineCache *);
int mm_rich_text_cache_read(const MMRichTextLineCache *, MMI32 index, MMRichTextLine *);
int mm_rich_text_cache_insert(MMRichTextLineCache *, MMI32 index, const MMRichTextLine *);
int mm_rich_text_cache_put(MMRichTextLineCache *, MMI32 index, const MMRichTextLine *);
int mm_rich_text_cache_delete(MMRichTextLineCache *, MMI32 index);

enum MMRichTextCacheLookup
{
    MM_RICH_CACHE_BY_INDEX,
    MM_RICH_CACHE_BY_CHARACTER,
    MM_RICH_CACHE_BY_HEIGHT
};

typedef struct MMRichTextCacheServices
{
    void *context;
    int (*length)(void *, MMI32 *);
    int (*format)(void *, MMI32 character, MMI32 top, MMRichTextLine *);
    int (*invalid_offsets)(void *);
} MMRichTextCacheServices;

/* Lookup repairs reused rows as needed. When calculate is zero, return the
 * last cached row if the query passes the cache. If appending a formatted row
 * fails, continue calculating for this lookup and keep the stored prefix.
 * Optional outputs publish on success. A calculated lookup with no rows
 * returns index -1 and an empty line, while a cached-only lookup uses index 0.
 * The services and lookup return zero on success or a negative error. A failed
 * callback leaves any repaired or appended prefix in place. */
int mm_rich_text_cache_lookup(MMRichTextLineCache *, int lookup, MMI32 key, int calculate,
                              const MMRichTextCacheServices *, MMRichTextLine *, MMI32 *index);

typedef struct MMRichTextViewport
{
    MMI32 index, character, top;
} MMRichTextViewport;

typedef struct MMRichTextReflow
{
    MMI32 top, inserted_height, deleted_height;
} MMRichTextReflow;

typedef struct MMRichTextReflowServices
{
    MMRichTextCacheServices cache;
    int (*paragraph_start)(void *, MMI32 character, int *);
    int (*allocation_status)(void *); /* Optional native error after an unsuccessful insertion. */
} MMRichTextReflowServices;

/* Reflow after the document has already applied the edit. Kept rows retain
 * their metrics and republish offsets on demand. A refused allocation can
 * replace an old row in place. Callback errors leave a valid cache prefix
 * and do not publish the viewport or damage. */
int mm_rich_text_cache_reflow(MMRichTextLineCache *, MMI32 character, MMI32 inserted, MMI32 deleted,
                              const MMRichTextReflowServices *, MMRichTextViewport *, MMRichTextReflow *);

typedef struct MMRichTextRedraw
{
    MMPixelRect scroll, invalidate;
    MMI32 scroll_y;
    int scroll_mode, invalidate_mode, invalidate_needed;
} MMRichTextRedraw;

/* Plan a vertical scroll and redraw in view coordinates. Apply the scroll,
 * if any, before invalidating the requested rectangle. */
void mm_rich_text_reflow_redraw(const MMRichTextReflow *, const MMPixelRect *view, int active, int clear, int mark,
                                MMRichTextRedraw *);

#ifdef __cplusplus
}
#endif
#endif
