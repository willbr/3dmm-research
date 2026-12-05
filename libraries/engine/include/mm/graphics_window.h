#ifndef MM_ENGINE_GRAPHICS_WINDOW_H
#define MM_ENGINE_GRAPHICS_WINDOW_H
#include "graphics_tree.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMGraphicsWindowServices
{
    int (*create_port)(void *context, void *window, void **port);
    void (*release_port)(void *port);
    /* Optional native association, such as the classic Mac window reference. */
    void (*bind)(void *owner, void *window);
    void (*unbind)(void *window);
    int (*refresh)(void *context, void *owner);
} MMGraphicsWindowServices;

/* Acquire a new owned port after releasing any existing window binding.
 * A null window leaves a borrowed port on an unattached node. A failed port
 * acquisition leaves the old window detached. A failed refresh leaves the
 * newly attached window owned by the node. Host errors are negative. */
int mm_graphics_window_attach(MMGraphicsTreeNode *, void *window, const MMGraphicsWindowServices *, void *context);
/* Clear the window association while keeping its port for child teardown. */
void mm_graphics_window_forget(MMGraphicsTreeNode *, const MMGraphicsWindowServices *);
void mm_graphics_window_drop_port(MMGraphicsTreeNode *, const MMGraphicsWindowServices *);
const MMGraphicsTreeNode *mm_graphics_window_find(MMGraphicsTreeNode *root, void *window);

typedef struct MMGraphicsScreenServices
{
    int (*create)(void *context, MMGraphicsTreeNode **);
    void (*release)(void *context, void *owner);
} MMGraphicsScreenServices;

int mm_graphics_window_open_screen(void *window, int require_window, long mode, long *default_mode,
    const MMGraphicsWindowServices *, const MMGraphicsScreenServices *, void *context);

typedef struct MMGraphicsMdiServices
{
    int (*create)(void *context, void *title, void **window);
    void (*destroy)(void *window);
} MMGraphicsMdiServices;

int mm_graphics_window_open_mdi(MMGraphicsTreeNode *, void *title, const MMGraphicsWindowServices *,
    const MMGraphicsMdiServices *, void *context);

typedef struct MMGraphicsActivationServices
{
    void (*missing_node)(void *owner);
    int (*changed)(void *context, void *owner, int active);
} MMGraphicsActivationServices;

/* Activation moves the window's node to the front before visiting its live
 * subtree back to front. Notify each node on entry. Negative results stop
 * notification, and callbacks keep the node being visited live. */
int mm_graphics_window_activate(MMGraphicsTree *, MMGraphicsTreeNode *, int active,
    const MMGraphicsActivationServices *, void *context);

#ifdef __cplusplus
}
#endif
#endif
