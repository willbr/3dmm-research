/* Licensed under the MIT License. */
#ifndef KAUAI_GRAPHICS_GDI_SHAPE_H
#define KAUAI_GRAPHICS_GDI_SHAPE_H
#include "mm/pixel_raster.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMGdiShapeKind
{
    MM_GDI_SHAPE_NONE,
    MM_GDI_SHAPE_RECTANGLE,
    MM_GDI_SHAPE_OVAL,
    MM_GDI_SHAPE_REGION,
    MM_GDI_SHAPE_POLYGON
} MMGdiShapeKind;

typedef struct MMGdiShape
{
    MMGdiShapeKind kind;
    union
    {
        MMPixelRect rectangle;
        void *region;
        struct
        {
            const void *points;
            MMI32 count;
        } polygon;
    } geometry;
} MMGdiShape;

typedef enum MMGdiShapeResult
{
    MM_GDI_SHAPE_FAILED,
    MM_GDI_SHAPE_EMPTY,
    MM_GDI_SHAPE_READY
} MMGdiShapeResult;

/* Open a rectangle or oval, or the XOR of the outer and inner regions if
 * the frame leaves an interior. Start with an empty shape. The output is
 * published only for a drawable shape. */
MMGdiShapeResult mm_gdi_shape_rect_oval(MMGdiShape *, const MMPixelRect *, int oval, int framed,
                                       MMI32 horizontal_pen, MMI32 vertical_pen);
/* Borrow the native POINT array for the lifetime of the shape. */
void mm_gdi_shape_polygon(MMGdiShape *, const void *points, MMI32 count);
void mm_gdi_shape_clear(MMGdiShape *);

/* Draw a pass with the DC's active pen and brush. The region path takes
 * the active brush explicitly, as required by FillRgn. */
void mm_gdi_shape_draw(const MMGdiShape *, void *dc, void *brush);
void mm_gdi_invert_rect(void *dc, const MMPixelRect *);

#ifdef __cplusplus
}
#endif
#endif
