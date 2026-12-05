/* Graphics invalidation and scrolling converted from Kauai gob.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/graphics_damage.h"
#include "mm/graphics_view.h"
#include "mm/wide.h"

static const MMPixelRect empty = {0, 0, 0, 0};

static int rect_empty(const MMPixelRect *rect)
{
    return rect->left >= rect->right || rect->top >= rect->bottom;
}

static int clip_rect(MMPixelRect *rect, const MMPixelRect *clip)
{
    mm_pixel_rect_intersect(rect, clip);
    return !rect_empty(rect);
}

static void offset_rect(MMPixelRect *rect, MMPixelPoint offset, int reverse)
{
    MMU32 dx = (MMU32)offset.x, dy = (MMU32)offset.y;
    if (reverse)
    {
        dx = 0U - dx;
        dy = 0U - dy;
    }
    rect->left = mm_signed_word((MMU32)rect->left + dx);
    rect->top = mm_signed_word((MMU32)rect->top + dy);
    rect->right = mm_signed_word((MMU32)rect->right + dx);
    rect->bottom = mm_signed_word((MMU32)rect->bottom + dy);
}

static long resolve_mode(const MMGraphicsTreeNode *node, long mode, long fallback,
                          const MMGraphicsDamageServices *host)
{
    if (mode == MM_GRAPHICS_DAMAGE_DEFAULT)
    {
        mode = host->default_mode(node->owner);
        if (mode == MM_GRAPHICS_DAMAGE_DEFAULT)
            mode = fallback;
    }
    return mode;
}

static const MMGraphicsTreeNode *window_area(const MMGraphicsTreeNode *node, const MMPixelRect *clip,
    const MMGraphicsDamageServices *host, MMPixelRect *area, MMPixelPoint *offset)
{
    const MMGraphicsTreeNode *window;
    mm_graphics_coordinates_bounds(node, 1, MM_GRAPHICS_LOCAL, host->coordinates, area);
    if (clip && !clip_rect(area, clip))
        return NULL;
    window = mm_graphics_coordinates_window_node(node, host->coordinates, offset);
    if (window)
        offset_rect(area, *offset, 0);
    return window;
}

int mm_graphics_damage_invalidate(const MMGraphicsTreeNode *node, const MMPixelRect *clip, long mode, long fallback,
                                   const MMGraphicsDamageServices *host)
{
    const MMGraphicsTreeNode *window;
    MMPixelRect area;
    MMPixelPoint offset;
    int action;
    mode = resolve_mode(node, mode, fallback, host);
    if (mode == MM_GRAPHICS_DAMAGE_NONE)
        return 1;
    window = window_area(node, clip, host, &area, &offset);
    if (!window || rect_empty(&area))
        return 1;
    switch (mode)
    {
    case MM_GRAPHICS_DAMAGE_DRAW: action = MM_GRAPHICS_REDRAW; break;
    case MM_GRAPHICS_DAMAGE_MARK: action = MM_GRAPHICS_MARK; break;
    case MM_GRAPHICS_DAMAGE_SYSTEM: action = MM_GRAPHICS_INVALIDATE; break;
    default: return 0;
    }
    host->change(window->owner, action, &area);
    return 1;
}

void mm_graphics_damage_validate(const MMGraphicsTreeNode *node, const MMPixelRect *clip, long mode, long fallback,
                                  const MMGraphicsDamageServices *host)
{
    const MMGraphicsTreeNode *window;
    MMPixelRect area;
    MMPixelPoint offset;
    mode = resolve_mode(node, mode, fallback, host);
    if (mode == MM_GRAPHICS_DAMAGE_NONE)
        return;
    window = window_area(node, clip, host, &area, &offset);
    if (!window || rect_empty(&area))
        return;
    if (mode != MM_GRAPHICS_DAMAGE_SYSTEM)
        host->change(window->owner, MM_GRAPHICS_UNMARK, &area);
    if (mode != MM_GRAPHICS_DAMAGE_MARK)
        host->change(window->owner, MM_GRAPHICS_VALIDATE, &area);
}

static void union_rect(MMPixelRect *rect, const MMPixelRect *other)
{
    if (rect_empty(rect))
        *rect = *other;
    else
    {
        if (rect->left > other->left) rect->left = other->left;
        if (rect->top > other->top) rect->top = other->top;
        if (rect->right < other->right) rect->right = other->right;
        if (rect->bottom < other->bottom) rect->bottom = other->bottom;
    }
}

int mm_graphics_damage_bounds(const MMGraphicsTreeNode *node, MMPixelRect *result, long mode, long fallback,
                               const MMGraphicsDamageServices *host)
{
    const MMGraphicsTreeNode *window;
    MMPixelRect area, dirty = empty;
    MMPixelPoint offset;
    *result = empty;
    mode = resolve_mode(node, mode, fallback, host);
    if (mode == MM_GRAPHICS_DAMAGE_NONE)
        return 0;
    window = window_area(node, NULL, host, &area, &offset);
    if (!window || rect_empty(&area))
        return 0;
    if (mode != MM_GRAPHICS_DAMAGE_SYSTEM)
        host->read(window->owner, MM_GRAPHICS_DAMAGE_MARK, result);
    if (mode != MM_GRAPHICS_DAMAGE_MARK)
    {
        host->read(window->owner, MM_GRAPHICS_DAMAGE_SYSTEM, &dirty);
        if (clip_rect(&dirty, &area))
            union_rect(result, &dirty);
    }
    /* Framework marks cover the whole window. System damage is clipped above. */
    offset_rect(result, offset, 1);
    return !rect_empty(result);
}

static int scroll_occluded(const MMGraphicsTreeNode *node, const MMGraphicsTreeNode *window,
                           const MMPixelRect *area, const MMGraphicsDamageServices *host)
{
    MMTreeWalk walk;
    void *current;
    MMU32 visits, input = 0;
    int found = 0;
    mm_tree_walk_init(&walk, (void *)window, 1);
    while (mm_tree_walk_next(&walk, &mm_graphics_tree_walk_links, &current, &visits, input))
    {
        MMPixelRect bounds;
        if (!(visits & MM_TREE_WALK_PRE))
            continue;
        if (!found)
        {
            found = current == node;
            continue;
        }
        mm_graphics_coordinates_bounds(current, 0, MM_GRAPHICS_WINDOW, host->coordinates, &bounds);
        if (clip_rect(&bounds, area))
            return 1;
        input = MM_TREE_WALK_SKIP;
    }
    return 0;
}

static void move_damage(const MMGraphicsTreeNode *node, const MMGraphicsTreeNode *window,
                        const MMPixelRect *area, MMPixelPoint offset, MMPixelPoint delta, long mode, long fallback,
                        const MMGraphicsDamageServices *host)
{
    MMPixelRect dirty;
    if (!mm_graphics_damage_bounds(node, &dirty, mode, fallback, host))
        return;
    offset_rect(&dirty, offset, 0);
    if (!clip_rect(&dirty, area))
        return;
    mm_graphics_damage_validate(window, &dirty, mode, fallback, host);
    offset_rect(&dirty, delta, 0);
    if (clip_rect(&dirty, area))
        mm_graphics_damage_invalidate(window, &dirty, mode, fallback, host);
}

static int redraw_scroll(const MMGraphicsTreeNode *window, MMPixelRect area, MMPixelPoint offset,
                          long mode, long fallback, MMPixelRect *first, const MMGraphicsDamageServices *host)
{
    int result;
    mm_graphics_damage_validate(window, &area, MM_GRAPHICS_DAMAGE_DRAW, fallback, host);
    result = mm_graphics_damage_invalidate(window, &area, mode, fallback, host);
    if (first)
    {
        offset_rect(&area, offset, 1);
        *first = area;
    }
    return result;
}

static int publish_scroll(const MMGraphicsTreeNode *window, long mode, long fallback, int backend,
                           const MMPixelRect *first, const MMPixelRect *second, const MMGraphicsDamageServices *host)
{
    void *owner = window->owner;
    switch (mode)
    {
    case MM_GRAPHICS_DAMAGE_DRAW:
        if (backend != MM_GRAPHICS_SCROLL_WIN)
        {
            host->change(owner, MM_GRAPHICS_MARK, first);
            host->change(owner, MM_GRAPHICS_MARK, second);
            host->change(owner, MM_GRAPHICS_FLUSH_MARKS, NULL);
        }
        if (backend == MM_GRAPHICS_SCROLL_SDL)
            host->change(owner, MM_GRAPHICS_PRESENT_SDL, NULL);
        else if (backend == MM_GRAPHICS_SCROLL_WIN)
            host->change(owner, MM_GRAPHICS_PRESENT_WIN, NULL);
        return 1;
    case MM_GRAPHICS_DAMAGE_SYSTEM:
        if (backend != MM_GRAPHICS_SCROLL_WIN)
        {
            long repaint = backend == MM_GRAPHICS_SCROLL_MAC ? MM_GRAPHICS_DAMAGE_DEFAULT : mode;
            int first_ok = mm_graphics_damage_invalidate(window, first, repaint, fallback, host);
            int second_ok = mm_graphics_damage_invalidate(window, second, repaint, fallback, host);
            return first_ok && second_ok;
        }
        return 1;
    case MM_GRAPHICS_DAMAGE_MARK:
        host->change(owner, MM_GRAPHICS_MARK, first);
        host->change(owner, MM_GRAPHICS_MARK, second);
        /* fall through */
    case MM_GRAPHICS_DAMAGE_NONE:
        if (backend == MM_GRAPHICS_SCROLL_WIN)
        {
            if (!rect_empty(first))
                host->change(owner, MM_GRAPHICS_VALIDATE, first);
            if (!rect_empty(second))
                host->change(owner, MM_GRAPHICS_VALIDATE, second);
        }
        return 1;
    default:
        return 0;
    }
}

int mm_graphics_damage_scroll(const MMGraphicsTreeNode *node, const MMPixelRect *clip, MMPixelPoint delta,
                               long mode, long fallback, MMPixelRect *first, MMPixelRect *second,
                               const MMGraphicsDamageServices *host)
{
    const MMGraphicsTreeNode *window;
    MMPixelPoint offset;
    MMPixelRect area, first_strip = empty, second_strip = empty;
    int backend;
    mode = resolve_mode(node, mode, fallback, host);
    if (first)
        *first = empty;
    if (second)
        *second = empty;
    if (!delta.x && !delta.y)
        return 1;
    window = window_area(node, clip, host, &area, &offset);
    if (!window)
        return 1;
    if (scroll_occluded(node, window, &area, host))
        return redraw_scroll(window, area, offset, mode, fallback, first, host);
    move_damage(node, window, &area, offset, delta, MM_GRAPHICS_DAMAGE_MARK, fallback, host);

    backend = host->scroll_backend(window->owner);
    if (backend == MM_GRAPHICS_SCROLL_NONE)
        return 1;
    if (backend == MM_GRAPHICS_SCROLL_MAC && !host->clip_scroll(window->owner, &area))
        return redraw_scroll(window, area, offset, mode, fallback, first, host);
    if (host->scroll(window->owner, backend, &area, delta))
        mm_graphics_scroll_exposed(&area, delta.x, delta.y, &first_strip, &second_strip);
    if (backend == MM_GRAPHICS_SCROLL_MAC)
        move_damage(node, window, &area, offset, delta, MM_GRAPHICS_DAMAGE_SYSTEM, fallback, host);
    if (first)
    {
        *first = first_strip;
        offset_rect(first, offset, 1);
    }
    if (second)
    {
        *second = second_strip;
        offset_rect(second, offset, 1);
    }
    return publish_scroll(window, mode, fallback, backend, &first_strip, &second_strip, host);
}
