/* Native shape drawing moved from Kauai gfxwin.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "graphics_gdi_shape.h"
#include "mm/wide.h"
#include <windows.h>

static MMI32 add_coordinate(MMI32 coordinate, MMU32 delta)
{
    return mm_signed_word((MMU32)coordinate + delta);
}

static int pen_leaves_interior(MMI32 low, MMI32 high, MMI32 pen)
{
    return mm_signed_word((MMU32)pen * 2U) < add_coordinate(high, 0U - (MMU32)low);
}

static HRGN shape_region(const MMPixelRect *rectangle, int oval, MMI32 dx, MMI32 dy)
{
    MMI32 left = add_coordinate(rectangle->left, (MMU32)dx);
    MMI32 top = add_coordinate(rectangle->top, (MMU32)dy);
    MMI32 right = add_coordinate(rectangle->right, 0U - (MMU32)dx);
    MMI32 bottom = add_coordinate(rectangle->bottom, 0U - (MMU32)dy);
    return oval ? CreateEllipticRgn(left, top, right, bottom) : CreateRectRgn(left, top, right, bottom);
}

static MMGdiShapeResult frame_shape(MMGdiShape *shape, const MMPixelRect *rectangle, int oval, MMI32 dx, MMI32 dy)
{
    HRGN outer = shape_region(rectangle, oval, 0, 0);
    HRGN inner;
    int result = ERROR;
    if (!outer)
        return MM_GDI_SHAPE_FAILED;
    inner = shape_region(rectangle, oval, dx, dy);
    if (inner)
    {
        result = CombineRgn(outer, inner, outer, RGN_XOR);
        DeleteObject(inner);
    }
    if (result == ERROR || result == NULLREGION)
    {
        DeleteObject(outer);
        return result == NULLREGION ? MM_GDI_SHAPE_EMPTY : MM_GDI_SHAPE_FAILED;
    }
    shape->kind = MM_GDI_SHAPE_REGION;
    shape->geometry.region = outer;
    return MM_GDI_SHAPE_READY;
}

MMGdiShapeResult mm_gdi_shape_rect_oval(MMGdiShape *shape, const MMPixelRect *rectangle, int oval, int framed,
                                       MMI32 horizontal_pen, MMI32 vertical_pen)
{
    if (framed && pen_leaves_interior(rectangle->left, rectangle->right, horizontal_pen) &&
        pen_leaves_interior(rectangle->top, rectangle->bottom, vertical_pen))
        return frame_shape(shape, rectangle, oval, horizontal_pen, vertical_pen);

    shape->kind = oval ? MM_GDI_SHAPE_OVAL : MM_GDI_SHAPE_RECTANGLE;
    shape->geometry.rectangle = *rectangle;
    /* Rectangle and Ellipse need the extra endpoints with a null pen.
     * Region and inversion operations already use the original bounds. */
    shape->geometry.rectangle.right = add_coordinate(rectangle->right, 1);
    shape->geometry.rectangle.bottom = add_coordinate(rectangle->bottom, 1);
    return MM_GDI_SHAPE_READY;
}

void mm_gdi_shape_polygon(MMGdiShape *shape, const void *points, MMI32 count)
{
    shape->kind = MM_GDI_SHAPE_POLYGON;
    shape->geometry.polygon.points = points;
    shape->geometry.polygon.count = count;
}

void mm_gdi_shape_clear(MMGdiShape *shape)
{
    static const MMGdiShape empty = {0};
    if (shape->kind == MM_GDI_SHAPE_REGION)
        DeleteObject(shape->geometry.region);
    *shape = empty;
}

void mm_gdi_shape_draw(const MMGdiShape *shape, void *native_dc, void *brush)
{
    HDC dc = (HDC)native_dc;
    const MMPixelRect *rect = &shape->geometry.rectangle;
    switch (shape->kind)
    {
    case MM_GDI_SHAPE_RECTANGLE:
        Rectangle(dc, rect->left, rect->top, rect->right, rect->bottom);
        break;
    case MM_GDI_SHAPE_OVAL:
        Ellipse(dc, rect->left, rect->top, rect->right, rect->bottom);
        break;
    case MM_GDI_SHAPE_REGION:
        FillRgn(dc, (HRGN)shape->geometry.region, (HBRUSH)brush);
        break;
    case MM_GDI_SHAPE_POLYGON:
        Polygon(dc, (const POINT *)shape->geometry.polygon.points, shape->geometry.polygon.count);
        break;
    case MM_GDI_SHAPE_NONE:
        break;
    }
}

void mm_gdi_invert_rect(void *dc, const MMPixelRect *rectangle)
{
    RECT rect;
    rect.left = rectangle->left;
    rect.top = rectangle->top;
    rect.right = rectangle->right;
    rect.bottom = rectangle->bottom;
    InvertRect((HDC)dc, &rect);
}
