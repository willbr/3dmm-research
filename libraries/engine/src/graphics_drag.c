/* Rectangle drag tracking converted from Kauai gob.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/graphics_drag.h"
#include "mm/wide.h"

static MMPixelRect transpose(MMPixelRect rect)
{
    MMPixelRect transposed;
    transposed.left = rect.top;
    transposed.top = rect.left;
    transposed.right = rect.bottom;
    transposed.bottom = rect.right;
    return transposed;
}

static int solid_outline(MMI32 position, const MMGraphicsDrag *drag)
{
    return position >= drag->solid_minimum && position < drag->solid_limit;
}

static void invert(MMPixelRect rect, int vertical, int solid, const MMGraphicsDragServices *host, void *context)
{
    if (vertical)
        rect = transpose(rect);
    host->invert(context, &rect, solid);
}

static void order_edges(MMI32 *left, MMI32 *right)
{
    if (*left > *right)
    {
        MMI32 swap = *left;
        *left = *right;
        *right = swap;
    }
}

int mm_graphics_drag_rect(MMPixelRect *rect, const MMGraphicsDrag *drag, const MMGraphicsDragServices *host,
                           void *context, MMI32 *position)
{
    MMPixelRect bar = drag->vertical ? transpose(*rect) : *rect;
    MMI32 current = drag->initial;
    int solid = solid_outline(current, drag), status;
    MMPixelPoint sample;

    invert(bar, drag->vertical, solid, host, context);
    if (host->present)
        host->present(context);
    while ((status = host->sample(context, &sample)) > 0)
    {
        MMI32 next = drag->vertical ? sample.y : sample.x;
        MMI32 delta;
        MMPixelRect old = bar;
        int next_solid;
        if (next < drag->minimum)
            next = drag->minimum;
        else if (next >= drag->limit)
            next = mm_signed_word((MMU32)drag->limit - 1U);
        if (next == current)
            continue;

        delta = mm_signed_word((MMU32)next - (MMU32)current);
        bar.left = mm_signed_word((MMU32)bar.left + (MMU32)delta);
        bar.right = mm_signed_word((MMU32)bar.right + (MMU32)delta);
        next_solid = solid_outline(next, drag);
        if (solid == next_solid)
        {
            MMPixelRect moved = bar;
            /* Keep the shared area. Invert the new strip before the old one. */
            if (delta < 0)
                order_edges(&moved.right, &old.left);
            else
                order_edges(&old.right, &moved.left);
            invert(moved, drag->vertical, solid, host, context);
            invert(old, drag->vertical, solid, host, context);
        }
        else
        {
            invert(old, drag->vertical, solid, host, context);
            invert(bar, drag->vertical, next_solid, host, context);
        }
        if (host->present)
            host->present(context);
        current = next;
        solid = next_solid;
    }

    invert(bar, drag->vertical, solid, host, context);
    if (host->present)
        host->present(context);
    *rect = drag->vertical ? transpose(bar) : bar;
    *position = current;
    return status < 0 ? status : 1;
}
