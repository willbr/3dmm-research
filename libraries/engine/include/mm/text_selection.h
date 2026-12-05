#ifndef MM_ENGINE_TEXT_SELECTION_H
#define MM_ENGINE_TEXT_SELECTION_H
#include "pixel_raster.h"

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

typedef int (*MMTextSelectionBounds)(void *, MMPixelRect *);
typedef struct MMRichTextSelectionLayout
{
    MMTextSelectionBounds bounds;
    int (*measure)(void *, MMI32 character, MMTextSelectionEdge *);
    int (*document_width)(void *, MMI32 *);
} MMRichTextSelectionLayout;

struct MMByteTextView;
typedef struct MMByteTextSelectionLayout
{
    MMTextSelectionBounds bounds;
    int (*measure)(void *, MMI32 line, MMI32 byte, MMI32 *x);
} MMByteTextSelectionLayout;

/* Produce clipped rectangles in paint order. A collapsed range yields a
 * caret only when draw_caret is set. Left is the scrolled text origin.
 * Empty results succeed. A failed layout callback leaves output intact. */
int mm_text_selection_rich_rects(MMI32 first, MMI32 last, int draw_caret, MMI32 left,
                                 const MMRichTextSelectionLayout *, void *, MMTextSelectionRects *);
int mm_text_selection_byte_rects(const struct MMByteTextView *, MMI32 first, MMI32 last, int draw_caret,
                                 MMI32 left, MMI32 visible, MMI32 line_height,
                                 const MMByteTextSelectionLayout *, void *, MMTextSelectionRects *);

#ifdef __cplusplus
}
#endif
#endif
