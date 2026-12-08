#ifndef MM_ENGINE_RICH_TEXT_VIEW_H
#define MM_ENGINE_RICH_TEXT_VIEW_H

#include "rich_text_cache.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMRichTextViewOperation
{
    MM_RICH_VIEW_REGISTER, MM_RICH_VIEW_NEW_PORT, MM_RICH_VIEW_RETAIN_PORT,
    MM_RICH_VIEW_NEW_FORMATTER, MM_RICH_VIEW_RELEASE_PORT, MM_RICH_VIEW_HAS_FORMATTER,
    MM_RICH_VIEW_WIDTH, MM_RICH_VIEW_LENGTH, MM_RICH_VIEW_REFLOW,
    MM_RICH_VIEW_CACHE_DIAGNOSTIC, MM_RICH_VIEW_RELEASE_FORMATTER,
    MM_RICH_VIEW_ACTIVATE_PARENT, MM_RICH_VIEW_HIDE_SELECTION
} MMRichTextViewOperation;

typedef struct MMRichTextViewRequest
{
    void *port;
    MMPixelRect bounds;
    MMI32 value;
} MMRichTextViewRequest;

typedef struct MMRichTextViewServices
{
    void *context;
    /* REGISTER and HAS_FORMATTER return 1/0. NEW_PORT and RETAIN_PORT
     * return one owned reference through port, or null. NEW_PORT receives
     * bounds and pixel depth. NEW_FORMATTER publishes the view's formatter,
     * which may be null on ordinary failure. RELEASE_PORT releases the
     * temporary reference. WIDTH and LENGTH return value. REFLOW receives
     * the full initial text length. HIDE_SELECTION receives the damage mode.
     * Negative results preserve the completed native prefix. */
    int (*call)(void *, MMRichTextViewOperation, MMRichTextViewRequest *);
} MMRichTextViewServices;

int mm_rich_text_view_init(MMRichTextLineCache *, const MMStorageAllocator *, int trash, int marked,
                            const MMRichTextViewServices *);
int mm_rich_text_view_dispose(MMRichTextLineCache *, const MMRichTextViewServices *);
int mm_rich_text_view_activate(int active, const MMRichTextViewServices *);

typedef struct MMRichTextViewScrollServices
{
    int (*bounds)(void *, MMPixelRect *);
    MMDocumentScrollMaximum maximum;
    int (*ruler_origin)(void *, MMI32 x);
    int (*length)(void *, MMI32 *);
    MMRichTextScrollServices vertical;
    int (*scrollbars)(void *);
    int (*redraw)(void *, MMI32 dx, MMI32 dy);
} MMRichTextViewScrollServices;

/* Apply horizontal movement and its ruler origin first. A vertical request
 * reads the current viewport and publishes the first visible character to
 * the scroll state even at a stop. Refresh both scrollbars before redrawing
 * moved pixels. Failures preserve the completed prefix. */
int mm_rich_text_view_scroll(MMRichTextViewport *, MMDocumentScroll *, MMI32 horizontal, MMI32 vertical,
                             MMI32 x, MMI32 y, MMI32 ruler_indent, const MMRichTextViewScrollServices *, void *);

#ifdef __cplusplus
}
#endif
#endif
