#ifndef MM_ENGINE_TEXT_SELECTION_H
#define MM_ENGINE_TEXT_SELECTION_H
#include "document_scroll.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMTextSelection
{
    MMI32 anchor, focus;
    MMU32 timestamp;
    int visible;
} MMTextSelection;

typedef struct MMTextSelectionServices
{
    int (*prepare)(void *);
    int (*invert)(void *, MMI32 mode);
    int (*invert_range)(void *, MMI32 from, MMI32 to, MMI32 mode);
    int (*now)(void *, MMU32 *);
    int (*blink_interval)(void *, MMU32 *);
} MMTextSelectionServices;

/* Positions include the supplied last position. Drawing callbacks read the
 * live selection. Full redraws publish the new endpoints between inversions.
 * A failed callback leaves completed effects in place. Calls return 1 on
 * change, 0 for no change, or the callback's error status. */
int mm_text_selection_will_change(const MMTextSelection *, MMI32 anchor, MMI32 focus, MMI32 last);
int mm_text_selection_update(MMTextSelection *, MMI32 anchor, MMI32 focus, MMI32 last,
                             MMI32 mode, int defer_draw, const MMTextSelectionServices *, void *);
int mm_text_selection_visibility(MMTextSelection *, int visible, MMI32 mode, int defer_draw, int reset_timestamp,
                                 const MMTextSelectionServices *, void *);
int mm_text_selection_idle(MMTextSelection *, int active, MMI32 inactive_mode, int defer_draw,
                           const MMTextSelectionServices *, void *);

/* An idle command from the same view leaves the selection alone. Clear its
 * active flag after a handled or skipped command. Leave the flag available
 * to the caller when a callback fails. */
int mm_text_selection_idle_command(MMTextSelection *, MMI32 *active, MMI32 source_view, MMI32 current_view,
                                   MMI32 inactive_mode, int defer_draw, const MMTextSelectionServices *, void *);

typedef struct MMTextViewActivationServices
{
    int (*activate_parent)(void *, int active);
    int (*hide_selection)(void *, MMI32 damage_mode);
} MMTextViewActivationServices;

/* Update the parent first, then hide the selection on deactivation.
 * Negative callback results stop the remaining effects. */
int mm_text_view_activate(int active, MMI32 hide_mode, const MMTextViewActivationServices *, void *);

typedef struct MMTextSelectionRange
{
    MMI32 anchor, focus;
} MMTextSelectionRange;

/* Translate character or byte offsets through an applied edit. Publish the
 * range in its original direction and report whether either endpoint moved. */
MMI32 mm_text_rebase_position(MMI32 position, MMI32 at, MMI32 inserted, MMI32 deleted);
int mm_text_selection_rebase(const MMTextSelection *, MMI32 at, MMI32 inserted, MMI32 deleted, MMTextSelectionRange *);

typedef struct MMTextRulerServices
{
    int (*present)(void *);
    int (*set_tab)(void *, MMI32 character);
    int (*set_width)(void *);
} MMTextRulerServices;

typedef struct MMRichTextSelectionUpdateServices
{
    int (*apply)(void *, MMI32 anchor, MMI32 focus, MMI32 mode);
    MMTextRulerServices ruler;
} MMRichTextSelectionUpdateServices;

/* A request that clamps to the current range has no effects. Otherwise
 * invalidate the typing style before applying the selection. Refresh the
 * ruler's tab from the live range after any nonnegative apply result. */
int mm_rich_text_selection_update(const MMTextSelection *, int *style_valid, MMI32 anchor, MMI32 focus, MMI32 last,
                                  MMI32 mode, const MMRichTextSelectionUpdateServices *, void *);

typedef struct MMRichTextViewEditServices
{
    int (*select)(void *, MMI32 anchor, MMI32 focus);
    int (*reflow)(void *, MMI32 at, MMI32 inserted, MMI32 deleted);
    MMTextRulerServices ruler;
} MMRichTextViewEditServices;

/* Refresh from the lower endpoint of the live selection, then optionally
 * refresh the document width. A missing ruler succeeds without changes.
 * Native effects run in order and completed effects survive a failure. */
int mm_text_selection_refresh_ruler(const MMTextSelection *, int update_width, const MMTextRulerServices *, void *);
int mm_rich_text_view_after_edit(const MMTextSelection *, MMI32 at, MMI32 inserted, MMI32 deleted,
                                 const MMRichTextViewEditServices *, void *);

/* Resolve selection extension or collapse before the view clamps and paints. */
void mm_text_selection_move_range(const MMTextSelection *, MMI32 target, int extend, int move_past_range,
                                  MMTextSelectionRange *);

enum MMTextKeyAction
{
    MM_TEXT_KEY_NONE, MM_TEXT_KEY_HOME, MM_TEXT_KEY_END, MM_TEXT_KEY_LEFT, MM_TEXT_KEY_RIGHT,
    MM_TEXT_KEY_UP, MM_TEXT_KEY_DOWN, MM_TEXT_KEY_PAGE_UP, MM_TEXT_KEY_PAGE_DOWN,
    MM_TEXT_KEY_BACKSPACE, MM_TEXT_KEY_DELETE
};

typedef struct MMTextCaretColumn
{
    MMI32 x;
    int valid;
} MMTextCaretColumn;

/* Apply the optional scroll and invalidation in view coordinates, then reset
 * the preferred caret column when requested. Modes use MMGraphicsDamageMode. */
typedef struct MMTextRedraw
{
    MMPixelRect scroll, invalidate;
    MMI32 scroll_y;
    int scroll_mode, invalidate_mode, invalidate_needed, reset_column;
} MMTextRedraw;

typedef struct MMTextRedrawServices
{
    int (*scroll)(void *, const MMPixelRect *, MMI32 delta, int mode);
    int (*invalidate)(void *, const MMPixelRect *, int mode);
} MMTextRedrawServices;

/* Apply scroll before invalidation and clear the cached caret column last.
 * A failed callback stops subsequent effects and leaves the cache intact. */
int mm_text_redraw_apply(const MMTextRedraw *, MMTextCaretColumn *, const MMTextRedrawServices *, void *);

typedef int (*MMTextSelectionBounds)(void *, MMPixelRect *);

typedef struct MMTextPointerEvent
{
    MMI32 x, y, clicks;
    int down, shift, held;
} MMTextPointerEvent;

typedef struct MMTextPointerServices
{
    int (*capture)(void *, int begin);
    MMTextSelectionBounds bounds;
    int (*scroll)(void *, int horizontal, int vertical);
    int (*hit)(void *, MMI32 x, MMI32 y, int closest, MMI32 *);
    int (*step_word)(void *, MMI32 character, int forward, MMI32 *);
    int (*select)(void *, MMI32 anchor, MMI32 focus);
    int (*show)(void *);
    int (*reveal)(void *);
} MMTextPointerServices;

/* Begin capture on mouse-down and end it after the last event. Scroll before
 * hit testing. A zero hit skips selection but still shows the existing range.
 * Pass persistent word mode and a word step callback for rich text. The caret
 * column and reveal callback are optional. Other callbacks return positive on
 * success. A failure returns immediately with completed effects in place. */
int mm_text_selection_pointer(const MMTextPointerEvent *, const MMTextSelection *, int *word_mode,
                              MMTextCaretColumn *, const MMTextPointerServices *, void *);

typedef struct MMRichTextNavigationServices
{
    MMRichTextScrollServices lines;
    int (*length)(void *, MMI32 *);
    int (*step)(void *, MMI32 character, int forward, int word, MMI32 *);
    int (*caret_offset)(void *, MMI32 line_start, MMI32 character, MMI32 *);
    int (*hit)(void *, const MMRichTextScrollLine *, MMI32 local_x, MMI32 *);
} MMRichTextNavigationServices;

typedef struct MMTextNavigationEffects
{
    int (*select)(void *, MMI32 anchor, MMI32 focus);
    int (*reveal)(void *);
} MMTextNavigationEffects;

/* Resolve and apply a range, then reveal the selection even if it did not
 * move. A failed selection effect skips reveal. */
int mm_text_selection_navigate_to(const MMTextSelection *, MMI32 target, int extend, int move_past_range,
                                   const MMTextNavigationEffects *, void *context);

/* Resolve and apply a handled key, returning the effect result. Unsupported
 * actions or failed navigation lookups skip both effects. A measured column
 * stays cached even if a later lookup or hit fails. */
int mm_text_selection_rich_navigate(const MMTextSelection *, MMTextCaretColumn *, int action,
                                     int command, int shift, MMI32 horizontal,
                                     const MMRichTextNavigationServices *, const MMTextNavigationEffects *, void *);

typedef struct MMTextSelectionEdge
{
    MMI32 x, top, bottom;
} MMTextSelectionEdge;

typedef struct MMTextSelectionRects
{
    MMPixelRect rect[3];
    unsigned count;
    int caret;
} MMTextSelectionRects;

typedef struct MMRichTextSelectionLayout
{
    MMTextSelectionBounds bounds;
    int (*measure)(void *, MMI32 character, MMTextSelectionEdge *);
    int (*document_width)(void *, MMI32 *);
} MMRichTextSelectionLayout;

struct MMByteTextView;
struct MMByteTextMetrics;
struct MMPieceTable;
typedef struct MMByteTextSelectionLayout
{
    struct MMPieceTable *pieces;
    void *characters;
    const struct MMByteTextMetrics *metrics;
    MMTextSelectionBounds bounds;
    MMI32 visible, line_height;
} MMByteTextSelectionLayout;

/* Produce clipped rectangles in paint order. A collapsed range yields a
 * caret only when draw_caret is set. Left is the scrolled text origin.
 * Empty results succeed. A failed layout callback leaves output intact. */
int mm_text_selection_rich_rects(MMI32 first, MMI32 last, int draw_caret, MMI32 left,
                                 const MMRichTextSelectionLayout *, void *, MMTextSelectionRects *);
/* Byte endpoints use at most MM_BYTE_TEXT_CACHE_BYTES native character units
 * in the supplied buffer. Endpoints outside the visible index use x = 0. */
int mm_text_selection_byte_rects(const struct MMByteTextView *, MMI32 first, MMI32 last, int draw_caret,
                                 const MMByteTextSelectionLayout *, void *, MMTextSelectionRects *);

typedef struct MMTextSelectionPaintServices
{
    int (*invert_caret)(void *, const MMPixelRect *);
    int (*highlight_range)(void *, const MMPixelRect *);
    int (*invalidate)(void *, const MMPixelRect *, int mode);
} MMTextSelectionPaintServices;

/* Compute the visible selection before applying any rectangles in layout order.
 * On failure return the first non-positive callback result and keep any
 * rectangles already applied. An empty selection succeeds without painting. */
int mm_text_selection_rich_paint(MMI32 first, MMI32 last, int draw_caret, MMI32 left, int mode,
                                 const MMRichTextSelectionLayout *, const MMTextSelectionPaintServices *, void *);
/* Byte views use mark damage for a deferred caret and default damage for a range. */
int mm_text_selection_byte_paint(const struct MMByteTextView *, MMI32 first, MMI32 last, int draw_caret, int draw,
                                 const MMByteTextSelectionLayout *, const MMTextSelectionPaintServices *, void *);

#ifdef __cplusplus
}
#endif
#endif
