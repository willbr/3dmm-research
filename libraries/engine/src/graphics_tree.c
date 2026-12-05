/* Graphics tree linking converted from Kauai gob.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/graphics_tree.h"
#include "mm/wide.h"
#include <stddef.h>
#include <string.h>

static MMGraphicsTreeNode **siblings(MMGraphicsTree *tree, const MMGraphicsTreeNode *node)
{
    return node->parent ? &node->parent->first_child : &tree->first_root;
}

static MMGraphicsTreeNode **find_link(MMGraphicsTreeNode **link, const MMGraphicsTreeNode *node)
{
    while (*link && *link != node)
        link = &(*link)->next_sibling;
    return *link ? link : NULL;
}

void mm_graphics_tree_link(MMGraphicsTree *tree, MMGraphicsTreeNode *node, void *owner, MMGraphicsTreeNode *anchor,
                            int sibling)
{
    MMGraphicsTreeNode **link;
    node->owner = owner;
    node->first_child = NULL;
    node->parent = anchor ? (sibling ? anchor->parent : anchor) : NULL;
    node->binding.handle = NULL;
    node->binding.port = NULL;
    node->binding.inherits_port = node->parent != NULL;
    memset(&node->bounds, 0, sizeof(node->bounds));
    node->grid = mm_signed_word(++tree->last_grid);
    node->freeing = 0;
    if (!anchor)
    {
        node->next_sibling = NULL;
        tree->first_root = node;
        return;
    }
    link = sibling ? &anchor->next_sibling : &anchor->first_child;
    node->next_sibling = *link;
    *link = node;
}

int mm_graphics_tree_unlink(MMGraphicsTree *tree, MMGraphicsTreeNode *node)
{
    MMGraphicsTreeNode **link = find_link(siblings(tree, node), node);
    if (!link)
        return 0;
    *link = node->next_sibling;
    return 1;
}

int mm_graphics_tree_move(MMGraphicsTree *tree, MMGraphicsTreeNode *node, MMGraphicsTreeNode *after)
{
    MMGraphicsTreeNode **head, **source, **destination;
    if (after && after->parent != node->parent)
        return MM_GRAPHICS_TREE_WRONG_PARENT;
    head = siblings(tree, node);
    source = find_link(head, node);
    if (!source || (after && !find_link(head, after)))
        return MM_GRAPHICS_TREE_MISSING_NODE;
    destination = after ? &after->next_sibling : head;
    if (node == after || source == destination)
        return MM_GRAPHICS_TREE_UNCHANGED;
    *source = node->next_sibling;
    node->next_sibling = *destination;
    *destination = node;
    return MM_GRAPHICS_TREE_MOVED;
}

int mm_graphics_tree_previous(const MMGraphicsTree *tree, const MMGraphicsTreeNode *node,
                              MMGraphicsTreeNode **out)
{
    MMGraphicsTreeNode *sibling = node->parent ? node->parent->first_child : tree->first_root;
    MMGraphicsTreeNode *previous = NULL;
    while (sibling && sibling != node)
    {
        previous = sibling;
        sibling = sibling->next_sibling;
    }
    if (!sibling)
        return 0;
    *out = previous;
    return 1;
}

MMGraphicsTreeNode *mm_graphics_tree_last_child(const MMGraphicsTreeNode *node)
{
    MMGraphicsTreeNode *child = node->first_child;
    if (child)
        while (child->next_sibling)
            child = child->next_sibling;
    return child;
}

void *mm_graphics_tree_port(const MMGraphicsTreeNode *node)
{
    while (node && node->binding.inherits_port)
        node = node->parent;
    return node ? node->binding.port : NULL;
}

void mm_graphics_bounds_set(MMGraphicsBounds *bounds, const MMPixelRect *absolute, const MMPixelRect *relative)
{
    static const MMPixelRect zero = {0, 0, 0, 0};
    bounds->absolute = absolute ? *absolute : zero;
    bounds->relative = relative ? *relative : zero;
}

void mm_graphics_bounds_maximize(MMGraphicsBounds *bounds)
{
    static const MMPixelRect full = {0, 0, MM_GRAPHICS_RELATIVE_ONE, MM_GRAPHICS_RELATIVE_ONE};
    mm_graphics_bounds_set(bounds, NULL, &full);
}

static MMI32 relative_edge(MMI32 offset, MMI32 extent, MMI32 ratio)
{
    MMU32 magnitude = mm_pixel_muldiv(extent < 0 ? 0U - (MMU32)extent : (MMU32)extent,
                                      ratio < 0 ? 0U - (MMU32)ratio : (MMU32)ratio, MM_GRAPHICS_RELATIVE_ONE);
    if ((extent < 0) != (ratio < 0))
        magnitude = 0U - magnitude;
    return mm_signed_word((MMU32)offset + magnitude);
}

static MMI32 subtract_edge(MMI32 edge, MMI32 origin)
{
    return mm_signed_word((MMU32)edge - (MMU32)origin);
}

static void update_bounds(MMGraphicsTreeNode *node, const MMPixelRect *window)
{
    /* Match RC::Max and preserve its representable width and height. */
    MMPixelRect clip = {-1073741823L, -1073741823L, 1073741823L, 1073741823L};
    MMGraphicsBounds *bounds = &node->bounds;
    MMPixelRect current = bounds->absolute;
    if (window)
        current = *window;
    else if (node->parent)
    {
        const MMGraphicsBounds *parent = &node->parent->bounds;
        MMI32 width = subtract_edge(parent->current.right, parent->current.left);
        MMI32 height = subtract_edge(parent->current.bottom, parent->current.top);
        current.left = relative_edge(current.left, width, bounds->relative.left);
        current.top = relative_edge(current.top, height, bounds->relative.top);
        current.right = relative_edge(current.right, width, bounds->relative.right);
        current.bottom = relative_edge(current.bottom, height, bounds->relative.bottom);
        clip.left = subtract_edge(parent->visible.left, parent->current.left);
        clip.top = subtract_edge(parent->visible.top, parent->current.top);
        clip.right = subtract_edge(parent->visible.right, parent->current.left);
        clip.bottom = subtract_edge(parent->visible.bottom, parent->current.top);
    }
    mm_pixel_rect_intersect(&clip, &current);
    if (clip.right <= clip.left || clip.bottom <= clip.top)
        clip.left = clip.top = clip.right = clip.bottom = 0;
    bounds->current = current;
    bounds->visible = clip;
}

static void *walk_child(void *node, int backwards)
{
    return backwards ? mm_graphics_tree_last_child(node) : ((MMGraphicsTreeNode *)node)->first_child;
}

static void *walk_sibling(void *pointer, int backwards)
{
    MMGraphicsTreeNode *node = pointer;
    MMGraphicsTreeNode *previous;
    if (!backwards)
        return node->next_sibling;
    if (node->parent && mm_graphics_tree_previous(NULL, node, &previous))
        return previous;
    return NULL;
}

static void *walk_parent(void *node)
{
    return ((MMGraphicsTreeNode *)node)->parent;
}

const MMTreeWalkLinks mm_graphics_tree_walk_links = {walk_child, walk_sibling, walk_parent};

const MMGraphicsTreeNode *mm_graphics_tree_find(MMGraphicsTreeNode *root, int scope, MMGraphicsTreeMatch match, void *key)
{
    if (scope == MM_GRAPHICS_SEARCH_SUBTREE)
    {
        MMTreeWalk walk;
        MMU32 flags;
        void *node;
        mm_tree_walk_init(&walk, root, 0);
        while (mm_tree_walk_next(&walk, &mm_graphics_tree_walk_links, &node, &flags, 0))
            if (match(node, key))
                return node;
    }
    else if (root && scope == MM_GRAPHICS_SEARCH_CHILDREN)
    {
        MMGraphicsTreeNode *child;
        for (child = root->first_child; child; child = child->next_sibling)
            if (match(child, key))
                return child;
    }
    else if (root && scope == MM_GRAPHICS_SEARCH_PARENTS)
    {
        MMGraphicsTreeNode *parent;
        for (parent = root->parent; parent; parent = parent->parent)
            if (match(parent, key))
                return parent;
    }
    return NULL;
}

static int match_grid(const MMGraphicsTreeNode *node, void *key)
{
    return node->grid == *(const long *)key;
}

const MMGraphicsTreeNode *mm_graphics_tree_find_grid(MMGraphicsTreeNode *root, long grid)
{
    return mm_graphics_tree_find(root, MM_GRAPHICS_SEARCH_SUBTREE, match_grid, &grid);
}

int mm_graphics_tree_update_bounds(MMGraphicsTreeNode *root, const MMGraphicsBoundsServices *host, void *context)
{
    MMTreeWalk walk;
    MMU32 flags;
    void *current;
    int status = host->invalidate(context, root->owner);
    if (status < 0)
        return status;
    mm_tree_walk_init(&walk, root, 0);
    while (mm_tree_walk_next(&walk, &mm_graphics_tree_walk_links, &current, &flags, 0))
    {
        MMGraphicsTreeNode *node = current;
        MMPixelRect window;
        if (!(flags & MM_TREE_WALK_PRE))
            continue;
        status = host->window_bounds(context, node->owner, &window);
        if (status < 0)
            return status;
        if (status == MM_GRAPHICS_WINDOW_UNAVAILABLE)
            continue;
        update_bounds(node, status == MM_GRAPHICS_WINDOW_BOUNDS ? &window : NULL);
        if (flags & MM_TREE_WALK_ROOT)
        {
            status = host->invalidate(context, node->owner);
            if (status < 0)
                return status;
        }
        status = host->changed(context, node->owner);
        if (status < 0)
            return status;
    }
    return 1;
}

int mm_graphics_tree_release(MMGraphicsTreeNode *node, MMReference *references,
                             const MMGraphicsReleaseServices *host, void *context)
{
    MMGraphicsTreeNode *child;
    int status;
    if (references->count > 0 && mm_reference_drop(references) > 0)
        return 1;

    node->freeing = 1;
    if (!node->parent || !node->parent->freeing)
    {
        status = host->invalidate(context, node->owner);
        if (status < 0)
            return status;
    }
    while ((child = node->first_child) != NULL)
    {
        status = host->release(context, child->owner);
        if (status < 0)
            return status;
    }
    return host->destroy(context, node->owner);
}

int mm_graphics_tree_shutdown(MMGraphicsTree *tree, const MMGraphicsReleaseServices *host, void *context)
{
    while (tree->first_root)
    {
        void *owner = tree->first_root->owner;
        int status;
        host->forget_window(context, owner);
        status = host->release(context, owner);
        if (status < 0)
            return status;
    }
    return 1;
}

void mm_graphics_tree_finish(MMGraphicsTree *tree, MMGraphicsTreeNode *node, const MMGraphicsCleanupServices *host)
{
    void *owner = node->owner;
    int has_window = node->binding.handle != NULL;
    int own_port = !node->binding.inherits_port && node->binding.port != NULL;
    if (node->first_child)
        host->issue(owner, MM_GRAPHICS_CLEANUP_CHILDREN);
    if (!mm_graphics_tree_unlink(tree, node))
        host->issue(owner, MM_GRAPHICS_CLEANUP_MISSING_NODE);
    if (own_port)
        host->release_port(owner);
    if (has_window)
        host->destroy_window(owner);
    host->dispose_variables(owner);
    host->release_cursor(owner);
}
