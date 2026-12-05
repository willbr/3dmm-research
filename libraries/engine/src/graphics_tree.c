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
