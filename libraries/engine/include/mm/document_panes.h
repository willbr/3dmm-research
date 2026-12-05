#ifndef MM_ENGINE_DOCUMENT_PANES_H
#define MM_ENGINE_DOCUMENT_PANES_H
#include "collections.h"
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

typedef struct MMDocumentPaneTree
{
    MMCollectionStorage storage;
    MMU32 slots;
    MMI32 holes, root;
    int trash;
} MMDocumentPaneTree;

/* The tree owns slots and borrows views. Live pane IDs stay fixed until removal.
 * The caller tracks each view's ID and registers it once. A failed add leaves
 * IDs, links, bounds and output parameters intact, even if capacity grew. */
int mm_document_panes_init(MMDocumentPaneTree *, const MMStorageAllocator *, int trash);
int mm_document_panes_dispose(MMDocumentPaneTree *);
int mm_document_pane_add(MMDocumentPaneTree *, void *view, MMI32 split, int after, int vertical,
                         MMI32 divider, MMI32 *index, MMI32 *start);
/* Remove a leaf and promote its sibling. Return the survivor's ID in start,
 * or NONE if the tree is now empty. The caller updates and releases the view. */
int mm_document_pane_remove(MMDocumentPaneTree *, MMI32 index, const void *view, MMI32 *start);
MMDocumentPane *mm_document_pane_at(MMDocumentPaneTree *, MMI32 index);
MMU32 mm_document_panes_count(const MMDocumentPaneTree *);
int mm_document_panes_valid(MMDocumentPaneTree *);
/* Find the divider reached by the first left link on the way up from a leaf. */
MMI32 mm_document_pane_edge(MMDocumentPaneTree *, MMI32 index);

typedef struct MMDocumentPaneLayoutServices
{
    MMPixelPoint (*size)(void *);
    int (*minimum)(void *, void *view, MMPixelPoint *);
    int (*release)(void *, void *view);
    int (*place)(void *, void *view, const MMPixelRect *relative);
} MMDocumentPaneLayoutServices;

/* Lay out fractions, remove panes that fall below their minima and restart
 * at the survivor. Publish pane rectangles after the minimum-size pass.
 * A lone root remains live even if it is smaller than its minimum. */
int mm_document_panes_layout(MMDocumentPaneTree *, MMI32 start, const MMDocumentPaneLayoutServices *, void *context);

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
