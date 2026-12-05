#ifndef MM_ENGINE_GRAPHICS_TREE_H
#define MM_ENGINE_GRAPHICS_TREE_H
#include "pixel_raster.h"
#include "reference.h"
#include "tree_walk.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMGraphicsBounds
{
    MMPixelRect absolute, relative, current, visible;
} MMGraphicsBounds;

typedef struct MMGraphicsWindowBinding
{
    void *handle, *port;
    int inherits_port;
} MMGraphicsWindowBinding;

typedef struct MMGraphicsTreeNode
{
    struct MMGraphicsTreeNode *parent, *first_child, *next_sibling;
    void *owner;
    MMGraphicsBounds bounds;
    MMGraphicsWindowBinding binding;
    MMI32 grid;
    int freeing;
} MMGraphicsTreeNode;

typedef struct MMGraphicsTree
{
    MMGraphicsTreeNode *first_root;
    MMU32 last_grid;
} MMGraphicsTree;

enum MMGraphicsTreeMove
{
    MM_GRAPHICS_TREE_WRONG_PARENT = -2,
    MM_GRAPHICS_TREE_MISSING_NODE = -1,
    MM_GRAPHICS_TREE_UNCHANGED = 0,
    MM_GRAPHICS_TREE_MOVED = 1
};

/* Link a fresh node and assign its runtime grid ID. A null anchor starts an
 * empty forest. Otherwise insert after the anchor or as its first child.
 * Links and owner are borrowed. Initialize the forest to zero before use. */
void mm_graphics_tree_link(MMGraphicsTree *, MMGraphicsTreeNode *, void *owner, MMGraphicsTreeNode *anchor,
                            int sibling);
/* Unlink preserves the detached node's links for native destruction. */
int mm_graphics_tree_unlink(MMGraphicsTree *, MMGraphicsTreeNode *);
/* A null anchor moves to the front of the sibling list, including roots. */
int mm_graphics_tree_move(MMGraphicsTree *, MMGraphicsTreeNode *, MMGraphicsTreeNode *after);
/* Missing nodes leave the output unchanged. A first sibling yields null. */
int mm_graphics_tree_previous(const MMGraphicsTree *, const MMGraphicsTreeNode *, MMGraphicsTreeNode **);
MMGraphicsTreeNode *mm_graphics_tree_last_child(const MMGraphicsTreeNode *);
void *mm_graphics_tree_port(const MMGraphicsTreeNode *);
/* The walker only asks for siblings below its root. */
extern const MMTreeWalkLinks mm_graphics_tree_walk_links;

enum MMGraphicsSearchScope
{
    MM_GRAPHICS_SEARCH_SUBTREE,
    MM_GRAPHICS_SEARCH_CHILDREN,
    MM_GRAPHICS_SEARCH_PARENTS
};

typedef int (*MMGraphicsTreeMatch)(const MMGraphicsTreeNode *, void *key);
/* Subtree search includes the root and evaluates the predicate on both
 * visits to a branch. Child and parent searches exclude the root. Return
 * the first match in the live order, or null. */
const MMGraphicsTreeNode *mm_graphics_tree_find(MMGraphicsTreeNode *root, int scope, MMGraphicsTreeMatch, void *key);
const MMGraphicsTreeNode *mm_graphics_tree_find_grid(MMGraphicsTreeNode *root, long grid);

#define MM_GRAPHICS_RELATIVE_ONE 65536L

enum MMGraphicsWindowBounds
{
    MM_GRAPHICS_NO_WINDOW,
    MM_GRAPHICS_WINDOW_BOUNDS,
    MM_GRAPHICS_WINDOW_UNAVAILABLE
};

typedef struct MMGraphicsBoundsServices
{
    int (*invalidate)(void *context, void *owner);
    int (*window_bounds)(void *context, void *owner, MMPixelRect *);
    int (*changed)(void *context, void *owner);
} MMGraphicsBoundsServices;

/* Position inputs are in the parent's coordinates. Null inputs are zero. */
void mm_graphics_bounds_set(MMGraphicsBounds *, const MMPixelRect *absolute, const MMPixelRect *relative);
void mm_graphics_bounds_maximize(MMGraphicsBounds *);
/* Invalidate the root before layout and after publishing its new bounds.
 * Then notify it and its descendants in preorder. A window measurement
 * miss preserves that node's bounds. Negative host results stop the walk.
 * Callbacks keep the current node live. */
int mm_graphics_tree_update_bounds(MMGraphicsTreeNode *root, const MMGraphicsBoundsServices *, void *);

typedef struct MMGraphicsReleaseServices
{
    int (*invalidate)(void *context, void *owner);
    int (*release)(void *context, void *owner);
    int (*destroy)(void *context, void *owner);
    /* Clear the root's window association. Its port stays live through
     * child teardown because its children can borrow it. */
    void (*forget_window)(void *context, void *owner);
} MMGraphicsReleaseServices;

/* Callbacks are synchronous and return positive on success or negative on
 * error. A retained child may need several releases. Stop on a host error
 * with the remaining links intact and a finalizing node at zero references.
 * A terminal destroy may free the node. */
int mm_graphics_tree_release(MMGraphicsTreeNode *, MMReference *, const MMGraphicsReleaseServices *, void *);
int mm_graphics_tree_shutdown(MMGraphicsTree *, const MMGraphicsReleaseServices *, void *);

enum MMGraphicsCleanupIssue
{
    MM_GRAPHICS_CLEANUP_CHILDREN,
    MM_GRAPHICS_CLEANUP_MISSING_NODE
};

typedef struct MMGraphicsCleanupServices
{
    void (*issue)(void *owner, int issue);
    void (*release_port)(void *owner);
    void (*destroy_window)(void *owner);
    void (*dispose_variables)(void *owner);
    void (*release_cursor)(void *owner);
} MMGraphicsCleanupServices;

void mm_graphics_tree_finish(MMGraphicsTree *, MMGraphicsTreeNode *, const MMGraphicsCleanupServices *);

#ifdef __cplusplus
}
#endif
#endif
