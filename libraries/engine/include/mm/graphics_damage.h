#ifndef MM_ENGINE_GRAPHICS_DAMAGE_H
#define MM_ENGINE_GRAPHICS_DAMAGE_H
#include "graphics_coordinates.h"

#ifdef __cplusplus
extern "C" {
#endif

enum MMGraphicsDamageMode
{
    MM_GRAPHICS_DAMAGE_NONE,
    MM_GRAPHICS_DAMAGE_DRAW,
    MM_GRAPHICS_DAMAGE_MARK,
    MM_GRAPHICS_DAMAGE_SYSTEM,
    MM_GRAPHICS_DAMAGE_DEFAULT
};

enum MMGraphicsDamageAction
{
    MM_GRAPHICS_REDRAW,
    MM_GRAPHICS_MARK,
    MM_GRAPHICS_UNMARK,
    MM_GRAPHICS_INVALIDATE,
    MM_GRAPHICS_VALIDATE,
    MM_GRAPHICS_FLUSH_MARKS,
    MM_GRAPHICS_PRESENT_SDL,
    MM_GRAPHICS_PRESENT_WIN
};

enum MMGraphicsScrollBackend
{
    MM_GRAPHICS_SCROLL_NONE,
    MM_GRAPHICS_SCROLL_SDL,
    MM_GRAPHICS_SCROLL_WIN,
    MM_GRAPHICS_SCROLL_MAC
};

typedef struct MMGraphicsDamageServices
{
    const MMGraphicsCoordinateServices *coordinates;
    long (*default_mode)(void *owner);
    /* Bounds and changes use window coordinates. Flush and present pass a null rectangle. */
    void (*read)(void *window, int layer, MMPixelRect *);
    void (*change)(void *window, int action, const MMPixelRect *);
    int (*scroll_backend)(void *window);
    /* Mac supplies a rectangular intersection with OS visibility or declines the scroll. */
    int (*clip_scroll)(void *window, MMPixelRect *);
    /* Move pixels and native damage. Return zero if the view could not map the area. */
    int (*scroll)(void *window, int backend, const MMPixelRect *, MMPixelPoint delta);
} MMGraphicsDamageServices;

/* Clips and results are in object-local coordinates. A null clip covers the
 * visible object. Invalidation and scrolling return zero for an invalid mode
 * when they reach the repaint step. Scroll results may be omitted. */
int mm_graphics_damage_invalidate(const MMGraphicsTreeNode *, const MMPixelRect *clip, long mode, long default_mode,
                                   const MMGraphicsDamageServices *);
void mm_graphics_damage_validate(const MMGraphicsTreeNode *, const MMPixelRect *clip, long mode, long default_mode,
                                  const MMGraphicsDamageServices *);
int mm_graphics_damage_bounds(const MMGraphicsTreeNode *, MMPixelRect *, long mode, long default_mode,
                               const MMGraphicsDamageServices *);
int mm_graphics_damage_scroll(const MMGraphicsTreeNode *, const MMPixelRect *clip, MMPixelPoint delta,
                               long mode, long default_mode, MMPixelRect *first, MMPixelRect *second,
                               const MMGraphicsDamageServices *);

#ifdef __cplusplus
}
#endif
#endif
