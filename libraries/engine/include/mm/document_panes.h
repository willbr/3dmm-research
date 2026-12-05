#ifndef MM_ENGINE_DOCUMENT_PANES_H
#define MM_ENGINE_DOCUMENT_PANES_H
#include "graphics_drag.h"

#ifdef __cplusplus
extern "C" {
#endif

enum MMDocumentPaneSplit
{
    MM_DOCUMENT_SPLIT_HORIZONTAL,
    MM_DOCUMENT_SPLIT_VERTICAL,
    MM_DOCUMENT_SPLIT_MOVER
};

#define MM_DOCUMENT_PANE_NONE (-1)

typedef struct MMDocumentPane
{
    MMPixelRect bounds;
    MMI32 left, right, parent, divider;
    void *view;
    int vertical;
} MMDocumentPane;

typedef MMDocumentPane *(*MMDocumentPaneAt)(void *, MMI32 index);

/* Find the divider reached by the first left link on the way up from a pane.
 * A right link into the given root ends the search. */
MMI32 mm_document_pane_edge(void *context, MMDocumentPaneAt, MMI32 pane, MMI32 root);

typedef struct MMDocumentPaneLayoutServices
{
    MMDocumentPaneAt pane;
    MMI32 (*root)(void *);
    MMPixelPoint (*size)(void *);
    int (*minimum)(void *, void *view, MMPixelPoint *);
    /* Unlink and release the pane, returning the sibling where layout resumes. */
    int (*remove)(void *, void *view, MMI32 *restart);
    int (*place)(void *, void *view, const MMPixelRect *relative);
} MMDocumentPaneLayoutServices;

/* Lay out fractions, remove panes that fall below their minima and restart
 * at the survivor. Publish pane rectangles after the minimum-size pass.
 * A lone root remains live even if it is smaller than its minimum. */
int mm_document_panes_layout(MMI32 start, const MMDocumentPaneLayoutServices *, void *context);

void mm_document_pane_divider(const MMDocumentPane *, MMPixelPoint window, MMPixelPoint scrollbar,
                              MMPixelRect *bounds, MMPixelRect *divider);
void mm_document_pane_control(int kind, MMPixelPoint scrollbar, MMPixelPoint splitter,
                              MMPixelRect *absolute, MMPixelRect *relative);
void mm_document_pane_limits(MMPixelRect *min_max, MMPixelPoint scrollbar, MMPixelPoint splitter);

typedef struct MMDocumentSplitDrag
{
    MMPixelRect outline;
    MMGraphicsDrag limits;
    MMI32 origin, extent;
} MMDocumentSplitDrag;

int mm_document_split_begin(const MMPixelRect *pane, MMPixelPoint minimum, MMPixelPoint pointer,
                             MMPixelPoint splitter, int vertical, MMDocumentSplitDrag *);
int mm_document_split_move_begin(const MMPixelRect *bounds, const MMPixelRect *divider, MMPixelPoint minimum,
                                  MMPixelPoint pointer, int vertical, MMDocumentSplitDrag *);
/* Return positive when the new fraction should be applied. An existing
 * split may collapse to either endpoint. A new split needs two valid panes. */
int mm_document_split_result(const MMDocumentSplitDrag *, MMI32 position, int moving, MMI32 *relative);

#ifdef __cplusplus
}
#endif
#endif
