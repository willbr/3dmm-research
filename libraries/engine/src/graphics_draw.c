/* Graphics tree drawing converted from Kauai gob.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/graphics_draw.h"
#include "mm/graphics_view.h"
#include "mm/wide.h"

static int rect_empty(const MMPixelRect *rect)
{
    return rect->left >= rect->right || rect->top >= rect->bottom;
}

static int rect_equal(const MMPixelRect *a, const MMPixelRect *b)
{
    return a->left == b->left && a->top == b->top && a->right == b->right && a->bottom == b->bottom;
}

static MMPixelRect offset_rect(MMPixelRect rect, MMU32 x, MMU32 y)
{
    rect.left = mm_signed_word((MMU32)rect.left + x);
    rect.top = mm_signed_word((MMU32)rect.top + y);
    rect.right = mm_signed_word((MMU32)rect.right + x);
    rect.bottom = mm_signed_word((MMU32)rect.bottom + y);
    return rect;
}

int mm_graphics_draw_tree(MMGraphicsTreeNode *root, const MMPixelRect *destination, const MMPixelRect *clip,
                          const MMRegion *region, const MMStorageAllocator *allocator, MMU32 flags,
                          const MMGraphicsDrawServices *host, void *context)
{
    MMRegion root_region = {0}, node_region = {0};
    MMGraphicsView mapping = {0};
    MMTreeWalk walk;
    MMPixelRect root_clip;
    MMU32 visits, input = 0;
    MMU32 dx = (MMU32)root->bounds.current.left, dy = (MMU32)root->bounds.current.top;
    int with_visibility = (flags & (MM_GRAPHICS_DRAW_AUTO_VISIBLE | MM_GRAPHICS_DRAW_USE_VISIBLE)) != 0;
    int result = MM_GRAPHICS_DRAW_DONE;
    void *current;

    if ((destination && rect_empty(destination)) || rect_empty(&root->bounds.current))
        return result;
    mapping.source = offset_rect(root->bounds.current, 0U - dx, 0U - dy);
    root_clip = mapping.source;
    if (destination)
        mapping.destination = *destination;
    if (region)
    {
        mm_region_set_rect(&root_region, &root_clip);
        if (mm_region_apply(&root_region, MM_REGION_INTERSECTION, region, NULL, allocator) == MM_REGION_FAILED)
        {
            result = MM_GRAPHICS_DRAW_REGION_FAILED;
            goto done;
        }
        root_clip = root_region.bounds;
    }
    else if (clip)
        mm_pixel_rect_intersect(&root_clip, clip);
    if (rect_empty(&root_clip))
        goto done;

    mm_tree_walk_init(&walk, root, 1);
    while (mm_tree_walk_next(&walk, &mm_graphics_tree_walk_links, &current, &visits, input))
    {
        const MMGraphicsTreeNode *node = current;
        const MMPixelRect *bounds = &node->bounds.current;
        input = MM_TREE_WALK_SKIP;
        if (host->port(node->owner) != host->port(root->owner) || rect_empty(bounds))
            continue;
        input = 0;
        if (visits & MM_TREE_WALK_PRE)
        {
            MMGraphicsDrawFrame frame = {0};
            MMPixelRect box;
            int drawn;
            if (with_visibility && rect_empty(&node->bounds.visible))
            {
                input = MM_TREE_WALK_SKIP;
                continue;
            }
            dx -= (MMU32)bounds->left;
            dy -= (MMU32)bounds->top;
            frame.source = offset_rect(*bounds, 0U - (MMU32)bounds->left, 0U - (MMU32)bounds->top);
            box = offset_rect(frame.source, 0U - dx, 0U - dy);
            frame.clip = box;
            if (region)
            {
                mm_region_set_rect(&node_region, &box);
                if (mm_region_apply(&node_region, MM_REGION_INTERSECTION, &root_region, NULL, allocator) ==
                    MM_REGION_FAILED)
                {
                    result = MM_GRAPHICS_DRAW_REGION_FAILED;
                    break;
                }
                frame.clip = node_region.bounds;
            }
            else
                mm_pixel_rect_intersect(&frame.clip, &root_clip);
            if (rect_empty(&frame.clip))
                goto skip_subtree;
            frame.clip = offset_rect(frame.clip, dx, dy);
            if (with_visibility)
            {
                frame.visible = offset_rect(node->bounds.visible, 0U - (MMU32)bounds->left, 0U - (MMU32)bounds->top);
                mm_pixel_rect_intersect(&frame.visible, &frame.clip);
                if (rect_empty(&frame.visible))
                    goto skip_subtree;
                frame.use_visible = (flags & MM_GRAPHICS_DRAW_USE_VISIBLE) || !rect_equal(&frame.source, &frame.visible);
                if (!region)
                    frame.clip = frame.visible;
            }
            frame.destination = destination ? mm_graphics_view_map_rect(&mapping, box, 0) : box;
            drawn = host->draw(context, node->owner, &frame, flags);
            if (drawn < 0)
            {
                result = MM_GRAPHICS_DRAW_HOST_ERROR;
                break;
            }
            if (drawn > 0)
                goto skip_subtree;
        }
        if (!(visits & MM_TREE_WALK_POST))
            continue;
        goto restore_offset;

    skip_subtree:
        input = MM_TREE_WALK_SKIP;
    restore_offset:
        dx += (MMU32)bounds->left;
        dy += (MMU32)bounds->top;
    }

done:
    mm_region_set_rect(&node_region, NULL);
    mm_region_set_rect(&root_region, NULL);
    return result;
}
