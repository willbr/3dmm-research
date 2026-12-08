#ifndef MM_ENGINE_DOCUMENT_SCROLL_H
#define MM_ENGINE_DOCUMENT_SCROLL_H
#include "pixel_raster.h"

#ifdef __cplusplus
extern "C" {
#endif

enum MMDocumentScrollAction
{
    MM_DOC_SCROLL_NONE,
    MM_DOC_SCROLL_PAGE_UP,
    MM_DOC_SCROLL_PAGE_DOWN,
    MM_DOC_SCROLL_LINE_UP,
    MM_DOC_SCROLL_LINE_DOWN,
    MM_DOC_SCROLL_TO_VALUE
};

enum
{
    MM_DOC_SCROLL_HORIZONTAL = 0,
    MM_DOC_SCROLL_VERTICAL = 1,
    MM_DOC_SCROLL_VERTICAL_CONTROL = 7,
    MM_DOC_SCROLL_STEP = 100000,
    MM_DOC_SCROLL_END = 100001
};

typedef struct MMDocumentScroll
{
    MMI32 horizontal, vertical;
} MMDocumentScroll;

typedef int (*MMDocumentScrollMaximum)(void *, int axis, MMI32 *);
typedef int (*MMDocumentScrollApply)(void *, MMI32 horizontal, MMI32 vertical, MMI32 x, MMI32 y);

/* Scroll steps apply immediately except thumb tracking. Thumb release applies
 * an absolute value. Other commands and ignored tracking are handled. */
int mm_document_scroll_command(MMI32 command, MMI32 control, MMI32 argument, void *, MMDocumentScrollApply);

typedef struct MMDocumentScrollBars
{
    int (*find)(void *, int axis, void **bar);
    MMDocumentScrollMaximum maximum;
    int (*update)(void *, void *bar, MMI32 value, MMI32 minimum, MMI32 maximum);
} MMDocumentScrollBars;

/* Update vertical before horizontal. A missing bar skips the maximum query.
 * Callbacks return positive on success or negative on failure. Find may
 * return zero for an absent control. */
int mm_document_scroll_bars(const MMDocumentScroll *, void *, const MMDocumentScrollBars *);

/* Move the horizontal position by a line or page, or to an absolute value.
 * Position and width are nonnegative document coordinates. Returns zero for
 * an unrecognised action and leaves state and delta intact on failure. */
int mm_document_scroll_horizontal(MMDocumentScroll *, MMI32 action, MMI32 width, MMI32 value,
                                  void *, MMDocumentScrollMaximum, MMI32 *delta);

typedef struct MMDocumentScrollEffects
{
    int (*scrollbars)(void *);
    int (*redraw)(void *, MMI32 dx, MMI32 dy);
} MMDocumentScrollEffects;

/* Refresh controls before moving pixels. Skip redraw for zero displacement
 * or an unsuccessful scrollbar update. */
int mm_document_scroll_finish(MMI32 dx, MMI32 dy, const MMDocumentScrollEffects *, void *context);

typedef struct MMRichTextScrollLine
{
    MMI32 index, character, top, height, left, characters;
} MMRichTextScrollLine;

enum MMRichTextScrollLookup
{
    MM_RICH_SCROLL_BY_INDEX,
    MM_RICH_SCROLL_BY_CHARACTER,
    MM_RICH_SCROLL_BY_HEIGHT
};

/* Resolve through the live line cache and clamp a lookup past the end to
 * the last line. The horizontal origin can be signed. */
typedef int (*MMRichTextScrollFind)(void *, int lookup, MMI32 key, MMRichTextScrollLine *);

typedef struct MMRichTextScrollServices
{
    int (*view_height)(void *, MMI32 *);
    MMRichTextScrollFind find;
} MMRichTextScrollServices;

/* Resolve a page move from a cached line. Use the adjacent line when the
 * viewport is too short to move by a page. The caller checks document ends. */
int mm_document_rich_page_line(const MMRichTextScrollLine *, int down, MMI32 height,
                               MMRichTextScrollFind, void *, MMRichTextScrollLine *);

/* Select the first visible line after a line, page or absolute scroll.
 * The current line's height is read from the host as needed. Unhandled
 * actions, stops at the top and failed callbacks leave line and delta intact. */
int mm_document_scroll_rich_text(MMRichTextScrollLine *, MMI32 action, MMI32 value, MMI32 document_length,
                                 const MMRichTextScrollServices *, void *context, MMI32 *delta);

typedef struct MMRichTextSelectionScrollServices
{
    MMRichTextScrollFind find;
    int (*view_bounds)(void *, MMPixelRect *);
    int (*caret_offset)(void *, MMI32 line_start, MMI32 character, MMI32 *);
} MMRichTextSelectionScrollServices;

/* Compute absolute pixel and character scroll targets to reveal the selection.
 * A selection that cannot fit gives priority to the focus. Returns 1 when
 * scrolling is needed. An already visible selection or failed callback leaves
 * the targets intact. */
int mm_document_scroll_rich_selection(const MMRichTextScrollLine *first, MMI32 horizontal, MMI32 anchor, MMI32 focus,
                                      const MMRichTextSelectionScrollServices *, void *context, MMDocumentScroll *target);

struct MMByteTextView;
struct MMPieceTable;
typedef int (*MMByteTextCaretX)(void *, MMI32 byte, MMI32 *local_x);

/* Use the byte view's live line index and wholly visible line count. The
 * caret callback reports viewport-local pixels. Returns 1 when scrolling is
 * needed. An already visible selection or failed callback leaves the targets intact. */
int mm_document_scroll_byte_selection(struct MMByteTextView *, struct MMPieceTable *, MMI32 visible, MMI32 whole,
                                       const MMDocumentScroll *current, MMI32 anchor, MMI32 focus, const MMPixelRect *,
                                       MMByteTextCaretX, void *context, MMDocumentScroll *target);

#ifdef __cplusplus
}
#endif
#endif
