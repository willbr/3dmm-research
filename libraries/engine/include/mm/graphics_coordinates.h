#ifndef MM_ENGINE_GRAPHICS_COORDINATES_H
#define MM_ENGINE_GRAPHICS_COORDINATES_H
#include "graphics_tree.h"
#include "pixel_paint.h"

#ifdef __cplusplus
extern "C" {
#endif

enum MMGraphicsCoordinates
{
    MM_GRAPHICS_LOCAL,
    MM_GRAPHICS_PARENT,
    MM_GRAPHICS_PORT,
    MM_GRAPHICS_WINDOW,
    MM_GRAPHICS_DESKTOP
};

typedef struct MMGraphicsCoordinateServices
{
    const void *(*port)(void *owner);
    int (*has_window)(void *owner);
    void (*window_to_desktop)(void *owner, MMPixelPoint *);
    /* These are optional for hosts without a scaled desktop transform. */
    int (*is_canvas)(void *owner);
    int (*map_canvas)(void *owner, int to_desktop, float *x, float *y);
} MMGraphicsCoordinateServices;

/* The offset is optional. Return the nearest window owner, if any. */
void *mm_graphics_coordinates_window(const MMGraphicsTreeNode *, const MMGraphicsCoordinateServices *, MMPixelPoint *);
const MMGraphicsTreeNode *mm_graphics_coordinates_window_node(const MMGraphicsTreeNode *,
    const MMGraphicsCoordinateServices *, MMPixelPoint *);
/* Bounds in desktop coordinates use the native window translation. */
void *mm_graphics_coordinates_bounds(const MMGraphicsTreeNode *, int visible, long space,
                                    const MMGraphicsCoordinateServices *, MMPixelRect *);
/* Explicit point and rectangle maps use the scaled canvas when available.
 * Failure leaves the input unchanged, including if only one corner maps. */
int mm_graphics_coordinates_point(const MMGraphicsTreeNode *, long source, long destination,
                                  const MMGraphicsCoordinateServices *, MMPixelPoint *);
int mm_graphics_coordinates_rect(const MMGraphicsTreeNode *, long source, long destination,
                                 const MMGraphicsCoordinateServices *, MMPixelRect *);

typedef struct MMGraphicsHitServices
{
    int (*in_bounds)(void *owner, MMPixelPoint local);
    int (*contains)(void *owner, MMPixelPoint local);
    /* Optional host dispatch for a child with its own hit-test method.
     * A hit supplies local coordinates if requested. */
    void *(*hit_child)(void *owner, MMPixelPoint parent, MMPixelPoint *local);
} MMGraphicsHitServices;

/* Search frontmost children first, then check the node's own hit shape
 * even if its bounds excluded its children. Return the hit owner and its
 * local coordinates. On a miss, leave the optional output untouched. */
void *mm_graphics_hit_test(const MMGraphicsTreeNode *, MMPixelPoint parent, const MMGraphicsHitServices *,
                          MMPixelPoint *local);

#ifdef __cplusplus
}
#endif
#endif
