/* Graphics tree linking converted from Kauai gob.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/graphics_tree.h"
#include <stddef.h>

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
    node->freeing = 0;
    if (!anchor)
    {
        node->parent = node->next_sibling = NULL;
        tree->first_root = node;
        return;
    }
    node->parent = sibling ? anchor->parent : anchor;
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

void mm_graphics_tree_finish(MMGraphicsTree *tree, MMGraphicsTreeNode *node, const void *port, const void *parent_port,
                             int has_window, const MMGraphicsCleanupServices *host)
{
    void *owner = node->owner;
    if (node->first_child)
        host->issue(owner, MM_GRAPHICS_CLEANUP_CHILDREN);
    if (!mm_graphics_tree_unlink(tree, node))
        host->issue(owner, MM_GRAPHICS_CLEANUP_MISSING_NODE);
    if (port && port != parent_port)
        host->release_port(owner);
    if (has_window)
        host->destroy_window(owner);
    host->dispose_variables(owner);
    host->release_cursor(owner);
}
