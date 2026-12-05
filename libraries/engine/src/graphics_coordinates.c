/* Graphics coordinate mapping converted from Kauai gob.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/graphics_coordinates.h"
#include "mm/wide.h"
#include <math.h>
#include <stddef.h>

static MMPixelPoint difference(MMPixelPoint a, MMPixelPoint b)
{
    MMPixelPoint delta;
    delta.x = mm_signed_word((MMU32)a.x - (MMU32)b.x);
    delta.y = mm_signed_word((MMU32)a.y - (MMU32)b.y);
    return delta;
}

static void add_origin(MMPixelPoint *offset, const MMGraphicsTreeNode *node)
{
    offset->x = mm_signed_word((MMU32)offset->x + (MMU32)node->bounds.current.left);
    offset->y = mm_signed_word((MMU32)offset->y + (MMU32)node->bounds.current.top);
}

const MMGraphicsTreeNode *mm_graphics_coordinates_window_node(const MMGraphicsTreeNode *node,
    const MMGraphicsCoordinateServices *host, MMPixelPoint *offset)
{
    if (offset)
        offset->x = offset->y = 0;
    for (; node; node = node->parent)
    {
        if (host->has_window(node->owner))
            return node;
        if (offset)
            add_origin(offset, node);
    }
    return NULL;
}

void *mm_graphics_coordinates_window(const MMGraphicsTreeNode *node, const MMGraphicsCoordinateServices *host,
                                     MMPixelPoint *offset)
{
    const MMGraphicsTreeNode *window = mm_graphics_coordinates_window_node(node, host, offset);
    return window ? window->owner : NULL;
}

static void *coordinate_offset(const MMGraphicsTreeNode *node, long space, const MMGraphicsCoordinateServices *host,
                               MMPixelPoint *offset)
{
    void *window;
    const void *port;
    offset->x = offset->y = 0;
    switch (space)
    {
    case MM_GRAPHICS_PARENT:
        add_origin(offset, node);
        break;
    case MM_GRAPHICS_PORT:
        port = host->port(node->owner);
        for (; node->parent && host->port(node->parent->owner) == port; node = node->parent)
            add_origin(offset, node);
        break;
    case MM_GRAPHICS_WINDOW:
    case MM_GRAPHICS_DESKTOP:
        window = mm_graphics_coordinates_window(node, host, offset);
        if (window && space == MM_GRAPHICS_DESKTOP)
            host->window_to_desktop(window, offset);
        return window;
    }
    return NULL;
}

static void translate_rect(MMPixelRect *rect, MMPixelPoint delta)
{
    rect->left = mm_signed_word((MMU32)rect->left + (MMU32)delta.x);
    rect->top = mm_signed_word((MMU32)rect->top + (MMU32)delta.y);
    rect->right = mm_signed_word((MMU32)rect->right + (MMU32)delta.x);
    rect->bottom = mm_signed_word((MMU32)rect->bottom + (MMU32)delta.y);
}

void *mm_graphics_coordinates_bounds(const MMGraphicsTreeNode *node, int visible, long space,
                                    const MMGraphicsCoordinateServices *host, MMPixelRect *rect)
{
    MMPixelPoint offset, origin;
    void *window = coordinate_offset(node, space, host, &offset);
    origin.x = node->bounds.current.left;
    origin.y = node->bounds.current.top;
    *rect = visible ? node->bounds.visible : node->bounds.current;
    translate_rect(rect, difference(offset, origin));
    return window;
}

typedef struct CoordinateMap
{
    MMPixelPoint delta;
    void *canvas;
    int to_desktop;
} CoordinateMap;

static void coordinate_map(const MMGraphicsTreeNode *node, long source, long destination,
                           const MMGraphicsCoordinateServices *host, CoordinateMap *map)
{
    MMPixelPoint from, to, window_offset = {0, 0};
    map->canvas = NULL;
    map->to_desktop = destination == MM_GRAPHICS_DESKTOP;
    if (host->is_canvas && host->map_canvas && (source == MM_GRAPHICS_DESKTOP || map->to_desktop))
    {
        void *window = mm_graphics_coordinates_window(node, host, &window_offset);
        if (window && host->is_canvas(window))
            map->canvas = window;
    }
    if (map->canvas && map->to_desktop)
    {
        coordinate_offset(node, source, host, &from);
        to = window_offset;
    }
    else if (map->canvas)
    {
        from = window_offset;
        coordinate_offset(node, destination, host, &to);
    }
    else
    {
        coordinate_offset(node, source, host, &from);
        coordinate_offset(node, destination, host, &to);
    }
    map->delta = difference(to, from);
}

static int map_canvas(const CoordinateMap *map, const MMGraphicsCoordinateServices *host, MMPixelPoint *point)
{
    float x = (float)point->x, y = (float)point->y;
    double rounded_x, rounded_y;
    if (!map->to_desktop && !host->map_canvas(map->canvas, 0, &x, &y))
        return 0;
    x += (float)map->delta.x;
    y += (float)map->delta.y;
    if (map->to_desktop && !host->map_canvas(map->canvas, 1, &x, &y))
        return 0;

    /* Enter a desktop pixel with ceil. Map it back to the containing logical pixel with floor. */
    rounded_x = map->to_desktop ? ceil((double)x) : floor((double)x);
    rounded_y = map->to_desktop ? ceil((double)y) : floor((double)y);
    if (!(rounded_x >= -2147483648.0 && rounded_x <= 2147483647.0 &&
          rounded_y >= -2147483648.0 && rounded_y <= 2147483647.0))
        return 0;
    point->x = (MMI32)rounded_x;
    point->y = (MMI32)rounded_y;
    return 1;
}

int mm_graphics_coordinates_point(const MMGraphicsTreeNode *node, long source, long destination,
                                  const MMGraphicsCoordinateServices *host, MMPixelPoint *point)
{
    CoordinateMap map;
    if (source == destination)
        return 1;
    coordinate_map(node, source, destination, host, &map);
    if (map.canvas)
        return map_canvas(&map, host, point);
    point->x = mm_signed_word((MMU32)point->x + (MMU32)map.delta.x);
    point->y = mm_signed_word((MMU32)point->y + (MMU32)map.delta.y);
    return 1;
}

int mm_graphics_coordinates_rect(const MMGraphicsTreeNode *node, long source, long destination,
                                 const MMGraphicsCoordinateServices *host, MMPixelRect *rect)
{
    CoordinateMap map;
    if (source == destination)
        return 1;
    coordinate_map(node, source, destination, host, &map);
    if (map.canvas)
    {
        MMPixelPoint first, last;
        first.x = rect->left;
        first.y = rect->top;
        last.x = rect->right;
        last.y = rect->bottom;
        if (!map_canvas(&map, host, &first) || !map_canvas(&map, host, &last))
            return 0;
        rect->left = first.x;
        rect->top = first.y;
        rect->right = last.x;
        rect->bottom = last.y;
    }
    else
        translate_rect(rect, map.delta);
    return 1;
}

void *mm_graphics_hit_test(const MMGraphicsTreeNode *node, MMPixelPoint parent, const MMGraphicsHitServices *host,
                          MMPixelPoint *local)
{
    const MMGraphicsTreeNode *child;
    MMPixelPoint origin, point, child_point;
    void *hit;
    origin.x = node->bounds.current.left;
    origin.y = node->bounds.current.top;
    point = difference(parent, origin);
    if (host->in_bounds(node->owner, point))
    {
        for (child = node->first_child; child; child = child->next_sibling)
        {
            MMPixelPoint *output = local ? &child_point : NULL;
            hit = host->hit_child ? host->hit_child(child->owner, point, output)
                                  : mm_graphics_hit_test(child, point, host, output);
            if (hit)
            {
                if (local)
                    *local = child_point;
                return hit;
            }
        }
    }
    if (!host->contains(node->owner, point))
        return NULL;
    if (local)
        *local = point;
    return node->owner;
}
