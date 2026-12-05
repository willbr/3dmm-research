#ifndef MM_ENGINE_GRAPHICS_DRAW_H
#define MM_ENGINE_GRAPHICS_DRAW_H
#include "graphics_tree.h"
#include "region.h"

#ifdef __cplusplus
extern "C" {
#endif

enum MMGraphicsDrawFlags
{
    MM_GRAPHICS_DRAW_AUTO_VISIBLE = 4,
    MM_GRAPHICS_DRAW_USE_VISIBLE = 8
};

enum MMGraphicsDrawResult
{
    MM_GRAPHICS_DRAW_HOST_ERROR = -1,
    MM_GRAPHICS_DRAW_REGION_FAILED = 0,
    MM_GRAPHICS_DRAW_DONE = 1
};

typedef struct MMGraphicsDrawFrame
{
    MMPixelRect source, destination, clip, visible;
    int use_visible;
} MMGraphicsDrawFrame;

typedef struct MMGraphicsDrawServices
{
    const void *(*port)(void *owner);
    /* Return positive if the entire subtree was drawn, zero for a single
     * object, or negative to stop after a host error. */
    int (*draw)(void *context, void *owner, const MMGraphicsDrawFrame *, MMU32 flags);
} MMGraphicsDrawServices;

/* The destination and clip are optional. Clip coordinates are local to root.
 * Supply either a rectangle or a region. The host installs the original
 * region while drawing, which keeps holes out of the native port output.
 * On a region failure the host may retry with the input region's bounds. */
int mm_graphics_draw_tree(MMGraphicsTreeNode *root, const MMPixelRect *destination,
                          const MMPixelRect *clip, const MMRegion *, const MMStorageAllocator *,
                          MMU32 flags, const MMGraphicsDrawServices *, void *context);

#ifdef __cplusplus
}
#endif
#endif
