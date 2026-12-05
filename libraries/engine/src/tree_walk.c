/* Shared tree enumeration based on Kauai gob.cpp and docb.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/tree_walk.h"
#include <stddef.h>

enum
{
    START,
    DESCEND,
    ADVANCE,
    DONE
};

void mm_tree_walk_init(MMTreeWalk *tree, void *root, int backwards)
{
    tree->root = root;
    tree->current = NULL;
    tree->state = root ? START : DONE;
    tree->backwards = backwards;
}

int mm_tree_walk_next(MMTreeWalk *tree, const MMTreeWalkLinks *links, void **node, MMU32 *flags, MMU32 input)
{
    void *next;
    *flags = 0;
    switch (tree->state)
    {
    case START:
        next = tree->root;
        *flags = MM_TREE_WALK_ROOT;
        break;
    case DESCEND:
        if (!(input & MM_TREE_WALK_SKIP))
        {
            next = links->child(tree->current, tree->backwards);
            if (next)
                break;
        }
        /* fall through */
    case ADVANCE:
        if (tree->current == tree->root)
        {
            tree->state = DONE;
            return 0;
        }
        next = links->sibling(tree->current, tree->backwards);
        if (!next)
        {
            tree->current = links->parent(tree->current);
            *flags = MM_TREE_WALK_POST;
            tree->state = ADVANCE;
            if (tree->current == tree->root)
            {
                *flags |= MM_TREE_WALK_ROOT;
                tree->state = DONE;
            }
            *node = tree->current;
            return 1;
        }
        break;
    default:
        return 0;
    }

    tree->current = next;
    *flags |= MM_TREE_WALK_PRE;
    if (links->child(next, 0))
        tree->state = DESCEND;
    else
    {
        *flags |= MM_TREE_WALK_POST;
        tree->state = ADVANCE;
    }
    *node = next;
    return 1;
}
