#ifndef MM_ENGINE_RICH_TEXT_VIEW_H
#define MM_ENGINE_RICH_TEXT_VIEW_H

#include "font_metrics.h"
#include "rich_text_cache.h"
#include "text_format.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { MM_LINE_TEXT_PAGE_WIDTH = 0x7fff, MM_LINE_TEXT_DEFAULT_TABS = 4 };

typedef struct MMLineTextFormat
{
    MMI32 font_id, font_size;
    MMU32 style;
    MMI32 space_width, tab_count;
} MMLineTextFormat;

/* Measure an unstyled space even when the stored font has style flags. */
int mm_line_text_format_init(MMLineTextFormat *, MMI32 id, MMU32 style, MMI32 size, MMI32 tabs,
                              MMMeasureFontSpace, void *);

/* Return the tab in the legacy signed 16-bit paragraph representation. */
MMI32 mm_line_text_tab_width(const MMLineTextFormat *);

/* Plain text uses one set of character and paragraph properties through
 * the terminal character. Length includes that character. */
void mm_line_text_fetch_character(const MMLineTextFormat *, MMI32 length, MMTextCharacterCache *);
void mm_line_text_fetch_paragraph(const MMLineTextFormat *, MMI32 length, MMTextParagraphCache *);

typedef struct MMLineTextTabServices
{
    int (*length)(void *, MMI32 *);
    int (*reflow)(void *, MMI32 at, MMI32 inserted, MMI32 deleted);
} MMLineTextTabServices;

/* Convert a ruler width to a whole character count. Retain the original
 * exclusive upper bound. An unchanged or unmeasurable tab has no effects.
 * Publish a changed count before the full reflow. */
int mm_line_text_set_tab_width(MMLineTextFormat *, MMI32 width, const MMLineTextTabServices *, void *);

typedef enum MMRichTextViewOperation
{
    MM_RICH_VIEW_REGISTER, MM_RICH_VIEW_NEW_PORT, MM_RICH_VIEW_RETAIN_PORT,
    MM_RICH_VIEW_NEW_FORMATTER, MM_RICH_VIEW_RELEASE_PORT, MM_RICH_VIEW_HAS_FORMATTER,
    MM_RICH_VIEW_WIDTH, MM_RICH_VIEW_LENGTH, MM_RICH_VIEW_REFLOW,
    MM_RICH_VIEW_CACHE_DIAGNOSTIC, MM_RICH_VIEW_RELEASE_FORMATTER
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
     * the full initial text length.
     * Negative results preserve the completed native prefix. */
    int (*call)(void *, MMRichTextViewOperation, MMRichTextViewRequest *);
} MMRichTextViewServices;

int mm_rich_text_view_init(MMRichTextLineCache *, const MMStorageAllocator *, int trash, int marked,
                            const MMRichTextViewServices *);
int mm_rich_text_view_dispose(MMRichTextLineCache *, const MMRichTextViewServices *);

/* Publish the current background mode and clear the preferred column
 * before formatting. The update remains in place if reflow fails. */
int mm_rich_text_view_reflow(MMRichTextLineCache *, MMRichTextViewport *, MMI32 at, MMI32 inserted, MMI32 deleted,
                             int background_clear, int *clear, MMTextCaretColumn *,
                             const MMRichTextReflowServices *, MMRichTextReflow *);

typedef struct MMRichTextEditLayout
{
    MMPixelRect bounds;
    int active, clear, mark;
} MMRichTextEditLayout;

typedef struct MMRichTextEditDamageServices
{
    int (*reflow)(void *, MMI32 at, MMI32 inserted, MMI32 deleted, MMRichTextReflow *);
    int (*layout)(void *, MMRichTextEditLayout *);
    const MMTextRedrawServices *redraw;
} MMRichTextEditDamageServices;

/* Take the live bounds and draw modes only after the cache reflows. Apply
 * the resulting scroll and invalidation in order. Effects return positive
 * on success and a failed effect skips the remaining steps. */
int mm_rich_text_view_reflow_and_redraw(MMI32 at, MMI32 inserted, MMI32 deleted, MMTextCaretColumn *,
                                        const MMRichTextEditDamageServices *, void *);

/* Natural width includes both insets. Natural height formats through the
 * final line, even when the cache can only retain a prefix. An error leaves
 * the height out parameter intact. */
MMI32 mm_rich_text_view_natural_width(MMI32 document_width, MMI32 inset);
int mm_rich_text_view_natural_height(MMRichTextLineCache *, const MMRichTextCacheServices *, MMI32 *height);

typedef struct MMRichTextCaretPosition
{
    MMI32 top, bottom, x, baseline;
    int line_found;
} MMRichTextCaretPosition;

typedef struct MMRichTextCaretServices
{
    int (*line_at)(void *, MMI32 character, MMRichTextLine *);
    int (*measure)(void *, MMI32 first, MMI32 character, MMI32 *offset);
} MMRichTextCaretServices;

/* Omit live scroll records for document coordinates. A vertical-only query
 * skips measurement and leaves x untouched. On measurement failure the
 * line's top and bottom are available, and x and baseline stay untouched.
 * Return zero on success or a negative service error. */
int mm_rich_text_view_caret(MMI32 character, const MMRichTextViewport *, const MMDocumentScroll *, int measure_x,
                            const MMRichTextCaretServices *, void *, MMRichTextCaretPosition *);

typedef struct MMRichTextViewLimitServices
{
    int (*document_width)(void *, MMI32 *);
    int (*bounds)(void *, MMPixelRect *);
    int (*length)(void *, MMI32 *);
} MMRichTextViewLimitServices;

/* A horizontal limit reads the document width before the viewport bounds.
 * The vertical limit is the last character position, including the final
 * paragraph terminator. Return 1, or leave the output intact on failure. */
int mm_rich_text_view_scroll_limit(int axis, MMI32 inset, const MMRichTextViewLimitServices *, void *, MMI32 *limit);

typedef struct MMRichTextViewScrollServices
{
    int (*bounds)(void *, MMPixelRect *);
    MMDocumentScrollMaximum maximum;
    int (*ruler_origin)(void *, MMI32 x);
    int (*length)(void *, MMI32 *);
    MMRichTextScrollServices vertical;
    MMDocumentScrollEffects effects;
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
