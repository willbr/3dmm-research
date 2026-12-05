/* Kidspace fill layout converted from Kauai kidspace.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/kidspace_fill.h"
#include "mm/pixel_paint.h"
#include "mm/wide.h"

void mm_kidspace_fill_init(MMKidspaceFillLayout *layout, const MMKidspaceFill *fill)
{
    layout->natural = fill->rect;
    layout->paints = (MMU32)fill->foreground != MM_PIXEL_LOGICAL_CLEAR ||
                     (MMU32)fill->background != MM_PIXEL_LOGICAL_CLEAR;
    mm_kidspace_fill_resize(layout, 0, 0);
}

void mm_kidspace_fill_resize(MMKidspaceFillLayout *layout, MMI32 width, MMI32 height)
{
    layout->width = width ? width : mm_signed_word((MMU32)layout->natural.right - (MMU32)layout->natural.left);
    layout->height = height ? height : mm_signed_word((MMU32)layout->natural.bottom - (MMU32)layout->natural.top);
}

static MMI32 centered_origin(MMI32 first, MMI32 last, MMI32 extent)
{
    MMI32 offset = mm_signed_word((MMU32)first + (MMU32)last - (MMU32)extent);
    /* The original Windows division truncates negative halves toward zero. */
    if (offset < 0)
        return -(MMI32)(((MMU32)0 - (MMU32)offset) / 2U);
    return offset / 2;
}

void mm_kidspace_fill_bounds(const MMKidspaceFillLayout *layout, MMPixelRect *out)
{
    out->left = centered_origin(layout->natural.left, layout->natural.right, layout->width);
    out->top = centered_origin(layout->natural.top, layout->natural.bottom, layout->height);
    out->right = mm_signed_word((MMU32)out->left + (MMU32)layout->width);
    out->bottom = mm_signed_word((MMU32)out->top + (MMU32)layout->height);
}

void mm_kidspace_fill_content_bounds(const MMKidspaceFillLayout *layout, MMPixelRect *out)
{
    out->left = out->top = 0;
    out->right = layout->width;
    out->bottom = layout->height;
}

int mm_kidspace_fill_contains(const MMKidspaceFillLayout *layout, MMI32 x, MMI32 y)
{
    return x >= 0 && y >= 0 && x < layout->width && y < layout->height;
}

int mm_kidspace_fill_draw_rect(const MMKidspaceFillLayout *layout, const MMPixelRect *clip, MMPixelRect *out)
{
    MMPixelRect visible;
    if (!layout->paints)
        return 0;
    mm_kidspace_fill_content_bounds(layout, &visible);
    mm_pixel_rect_intersect(&visible, clip);
    if (visible.left >= visible.right || visible.top >= visible.bottom)
        return 0;
    *out = visible;
    return 1;
}
