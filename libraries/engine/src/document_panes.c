/* Document pane layout converted from Kauai docb.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/document_panes.h"
#include "mm/graphics_tree.h"
#include "mm/wide.h"

static MMI32 add(MMI32 a, MMI32 b)
{
    return mm_signed_word((MMU32)a + (MMU32)b);
}

static MMI32 subtract(MMI32 a, MMI32 b)
{
    return mm_signed_word((MMU32)a - (MMU32)b);
}

static MMI32 mul_div(MMI32 a, MMI32 b, MMU32 divisor)
{
    MMU32 magnitude = mm_pixel_muldiv(a < 0 ? 0U - (MMU32)a : (MMU32)a,
                                      b < 0 ? 0U - (MMU32)b : (MMU32)b, divisor);
    return mm_signed_word((a < 0) != (b < 0) ? 0U - magnitude : magnitude);
}

static MMI32 fraction(MMI32 a, MMI32 b)
{
    return mul_div(a, b, MM_GRAPHICS_RELATIVE_ONE);
}

static MMI32 max(MMI32 a, MMI32 b)
{
    return a > b ? a : b;
}

static MMPixelRect to_pixels(MMPixelRect bounds, MMPixelPoint size)
{
    bounds.left = fraction(size.x, bounds.left);
    bounds.right = fraction(size.x, bounds.right);
    bounds.top = fraction(size.y, bounds.top);
    bounds.bottom = fraction(size.y, bounds.bottom);
    return bounds;
}

static void child_bounds(const MMDocumentPane *pane, MMPixelRect *first, MMPixelRect *second)
{
    *first = *second = pane->bounds;
    if (pane->vertical)
        second->top = first->bottom = add(first->top, fraction(subtract(first->bottom, first->top), pane->divider));
    else
        second->left = first->right = add(first->left, fraction(subtract(first->right, first->left), pane->divider));
}

MMI32 mm_document_pane_edge(void *context, MMDocumentPaneAt at, MMI32 index, MMI32 root)
{
    MMDocumentPane *pane = at(context, index);
    while (pane && pane->parent != MM_DOCUMENT_PANE_NONE)
    {
        MMI32 parent = pane->parent;
        pane = at(context, parent);
        if (!pane)
            break;
        if (pane->left == index)
            return parent;
        if (parent == root || pane->right != index)
            break;
        index = parent;
    }
    return MM_DOCUMENT_PANE_NONE;
}

static MMI32 next_pane(void *context, MMDocumentPaneAt at, MMI32 index, MMI32 root)
{
    MMDocumentPane *pane = at(context, index);
    MMI32 edge;
    if (!pane)
        return MM_DOCUMENT_PANE_NONE;
    if (pane->left != MM_DOCUMENT_PANE_NONE)
        return pane->left;
    edge = mm_document_pane_edge(context, at, index, root);
    pane = edge == MM_DOCUMENT_PANE_NONE ? NULL : at(context, edge);
    return pane ? pane->right : MM_DOCUMENT_PANE_NONE;
}

int mm_document_panes_layout(MMI32 start, const MMDocumentPaneLayoutServices *host, void *context)
{
    static const MMPixelRect full = {0, 0, MM_GRAPHICS_RELATIVE_ONE, MM_GRAPHICS_RELATIVE_ONE};
    while (start != MM_DOCUMENT_PANE_NONE)
    {
        MMI32 root = host->root(context), index, restart = MM_DOCUMENT_PANE_NONE;
        MMPixelPoint size = host->size(context);
        MMDocumentPane *pane = host->pane(context, start);
        MMPixelRect first, second;
        if (!pane)
            return 0;
        if (start == root)
            pane->bounds = full;
        else
        {
            MMDocumentPane *parent = host->pane(context, pane->parent);
            if (!parent)
                return 0;
            child_bounds(parent, &first, &second);
            pane->bounds = start == parent->right ? second : first;
        }

        for (index = start; index != MM_DOCUMENT_PANE_NONE; index = next_pane(context, host->pane, index, start))
        {
            pane = host->pane(context, index);
            if (!pane)
                return 0;
            if (pane->left != MM_DOCUMENT_PANE_NONE)
            {
                MMDocumentPane *left = host->pane(context, pane->left);
                MMDocumentPane *right = host->pane(context, pane->right);
                if (!left || !right)
                    return 0;
                child_bounds(pane, &left->bounds, &right->bounds);
            }
            else
            {
                MMPixelPoint minimum;
                MMPixelRect bounds = to_pixels(pane->bounds, size);
                void *view = pane->view;
                int status = host->minimum(context, view, &minimum);
                if (status <= 0)
                    return status;
                if (index != host->root(context) && (subtract(bounds.right, bounds.left) < minimum.x ||
                                                     subtract(bounds.bottom, bounds.top) < minimum.y))
                {
                    status = host->remove(context, view, &restart);
                    if (status <= 0)
                        return status;
                    break;
                }
            }
        }
        if (index != MM_DOCUMENT_PANE_NONE)
        {
            start = restart;
            continue;
        }

        for (index = start; index != MM_DOCUMENT_PANE_NONE; index = next_pane(context, host->pane, index, start))
        {
            pane = host->pane(context, index);
            if (!pane)
                return 0;
            if (pane->left == MM_DOCUMENT_PANE_NONE)
            {
                MMPixelRect bounds = pane->bounds;
                int status = host->place(context, pane->view, &bounds);
                if (status <= 0)
                    return status;
            }
        }
        break;
    }
    return 1;
}

void mm_document_pane_divider(const MMDocumentPane *pane, MMPixelPoint window, MMPixelPoint scrollbar,
                              MMPixelRect *bounds, MMPixelRect *divider)
{
    MMPixelRect first, second;
    child_bounds(pane, &first, &second);
    *bounds = to_pixels(pane->bounds, window);
    *divider = *bounds;
    if (pane->vertical)
    {
        divider->bottom = fraction(window.y, first.bottom);
        divider->top = subtract(divider->bottom, scrollbar.y);
    }
    else
    {
        divider->right = fraction(window.x, first.right);
        divider->left = subtract(divider->right, scrollbar.x);
    }
}

void mm_document_pane_control(int kind, MMPixelPoint scrollbar, MMPixelPoint splitter,
                              MMPixelRect *absolute, MMPixelRect *relative)
{
    static const MMPixelRect zero = {0, 0, 0, 0};
    *absolute = *relative = zero;
    if (kind == MM_DOCUMENT_SPLIT_VERTICAL || kind == MM_DOCUMENT_SPLIT_MOVER)
    {
        absolute->left = subtract(0, scrollbar.x);
        relative->left = relative->right = MM_GRAPHICS_RELATIVE_ONE;
    }
    if (kind == MM_DOCUMENT_SPLIT_HORIZONTAL || kind == MM_DOCUMENT_SPLIT_MOVER)
    {
        absolute->top = subtract(0, scrollbar.y);
        relative->top = relative->bottom = MM_GRAPHICS_RELATIVE_ONE;
    }
    if (kind == MM_DOCUMENT_SPLIT_VERTICAL)
        absolute->bottom = splitter.y;
    else if (kind == MM_DOCUMENT_SPLIT_HORIZONTAL)
        absolute->right = splitter.x;
}

void mm_document_pane_limits(MMPixelRect *limits, MMPixelPoint scrollbar, MMPixelPoint splitter)
{
    limits->left = add(scrollbar.x, max(limits->left, add(splitter.x, scrollbar.x)));
    limits->top = add(scrollbar.y, max(limits->top, add(splitter.y, scrollbar.y)));
    limits->right = max(limits->left, add(scrollbar.x, limits->right));
    limits->bottom = max(limits->top, add(scrollbar.y, limits->bottom));
}

static MMI32 first_edge(const MMPixelRect *rect, int vertical) { return vertical ? rect->top : rect->left; }
static MMI32 last_edge(const MMPixelRect *rect, int vertical) { return vertical ? rect->bottom : rect->right; }

static void start_drag(MMDocumentSplitDrag *drag, MMI32 origin, MMI32 extent, MMI32 initial,
                       MMI32 width, MMI32 minimum, int vertical)
{
    MMI32 last = add(origin, extent);
    drag->origin = origin;
    drag->extent = extent;
    drag->limits.initial = initial;
    drag->limits.minimum = add(origin, width);
    drag->limits.limit = add(last, 1);
    drag->limits.solid_minimum = add(origin, minimum);
    drag->limits.solid_limit = add(subtract(last, minimum), 1);
    drag->limits.vertical = vertical;
}

int mm_document_split_begin(const MMPixelRect *pane, MMPixelPoint minimum, MMPixelPoint pointer,
                             MMPixelPoint splitter, int vertical, MMDocumentSplitDrag *drag)
{
    MMI32 first = first_edge(pane, vertical), extent = subtract(last_edge(pane, vertical), first);
    MMI32 min = vertical ? minimum.y : minimum.x;
    MMI32 width = vertical ? splitter.y : splitter.x;
    MMI32 initial = vertical ? pointer.y : pointer.x;
    if (extent <= 0 || (min >= 0 && subtract(extent, min) <= min))
        return 0;
    drag->outline = *pane;
    if (vertical)
        drag->outline.bottom = add(first, width);
    else
        drag->outline.right = add(first, width);
    start_drag(drag, subtract(initial, width), extent, initial, width, min, vertical);
    return 1;
}

int mm_document_split_move_begin(const MMPixelRect *bounds, const MMPixelRect *divider, MMPixelPoint minimum,
                                  MMPixelPoint pointer, int vertical, MMDocumentSplitDrag *drag)
{
    MMI32 first = first_edge(bounds, vertical), extent = subtract(last_edge(bounds, vertical), first);
    MMI32 last = last_edge(divider, vertical), width = subtract(last, first_edge(divider, vertical));
    MMI32 initial = vertical ? pointer.y : pointer.x;
    if (extent <= 0)
        return 0;
    drag->outline = *divider;
    start_drag(drag, add(initial, subtract(first, last)), extent, initial, width,
               vertical ? minimum.y : minimum.x, vertical);
    return 1;
}

int mm_document_split_result(const MMDocumentSplitDrag *drag, MMI32 position, int moving, MMI32 *relative)
{
    if (drag->extent <= 0 || (moving && position == drag->limits.initial))
        return 0;
    if (position < drag->limits.solid_minimum || position >= drag->limits.solid_limit)
    {
        if (!moving)
            return 0;
        *relative = position < drag->limits.solid_minimum ? 0 : MM_GRAPHICS_RELATIVE_ONE;
    }
    else
    {
        MMI32 offset = subtract(position, drag->origin);
        *relative = offset >= drag->extent ? MM_GRAPHICS_RELATIVE_ONE :
            add(1, mul_div(offset, MM_GRAPHICS_RELATIVE_ONE, (MMU32)drag->extent));
    }
    return 1;
}
