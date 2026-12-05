#ifndef MM_ENGINE_GRAPHICS_DRAG_H
#define MM_ENGINE_GRAPHICS_DRAG_H
#include "pixel_paint.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMGraphicsDrag
{
    MMI32 initial, minimum, limit, solid_minimum, solid_limit;
    int vertical;
} MMGraphicsDrag;

typedef struct MMGraphicsDragServices
{
    /* Return positive while held, zero on release, or negative on error. */
    int (*sample)(void *context, MMPixelPoint *);
    void (*invert)(void *context, const MMPixelRect *, int solid);
    /* Publish a complete outline update. Optional for immediate drawing. */
    void (*present)(void *context);
} MMGraphicsDragServices;

/* Track along one axis. The limits are exclusive at the upper edge. The
 * final position and rectangle describe the last held sample, and the
 * outline is erased on release or a sampling error. */
int mm_graphics_drag_rect(MMPixelRect *, const MMGraphicsDrag *, const MMGraphicsDragServices *, void *context,
                           MMI32 *position);

#ifdef __cplusplus
}
#endif
#endif
