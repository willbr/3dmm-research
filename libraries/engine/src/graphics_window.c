/* Window binding and activation converted from Kauai gob.cpp and gob_window.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/graphics_window.h"
#include "mm/graphics_damage.h"

static int match_window(const MMGraphicsTreeNode *node, void *window)
{
    return node->binding.handle == window;
}

const MMGraphicsTreeNode *mm_graphics_window_find(MMGraphicsTreeNode *root, void *window)
{
    return mm_graphics_tree_find(root, MM_GRAPHICS_SEARCH_SUBTREE, match_window, window);
}

void mm_graphics_window_forget(MMGraphicsTreeNode *node, const MMGraphicsWindowServices *host)
{
    if (node->binding.handle && host->unbind)
        host->unbind(node->binding.handle);
    node->binding.handle = NULL;
}

void mm_graphics_window_drop_port(MMGraphicsTreeNode *node, const MMGraphicsWindowServices *host)
{
    if (node->binding.port)
        host->release_port(node->binding.port);
    node->binding.port = NULL;
    node->binding.inherits_port = 0;
}

int mm_graphics_window_attach(MMGraphicsTreeNode *node, void *window, const MMGraphicsWindowServices *host, void *context)
{
    void *port = NULL;
    int result;
    if (node->binding.handle)
    {
        mm_graphics_window_drop_port(node, host);
        mm_graphics_window_forget(node, host);
    }
    if (!window)
        return 1;
    result = host->create_port(context, window, &port);
    if (result < 0)
        return result;
    node->binding.inherits_port = 0;
    node->binding.port = port;
    if (!result || !port)
        return 0;
    node->binding.handle = window;
    if (host->bind)
        host->bind(node->owner, window);
    return host->refresh(context, node->owner);
}

int mm_graphics_window_open_screen(void *window, int require_window, long mode, long *default_mode,
    const MMGraphicsWindowServices *binding, const MMGraphicsScreenServices *host, void *context)
{
    MMGraphicsTreeNode *node = NULL;
    int result;
    if (require_window && !window)
        return 0;
    if (mode == MM_GRAPHICS_DAMAGE_DRAW || mode == MM_GRAPHICS_DAMAGE_MARK || mode == MM_GRAPHICS_DAMAGE_SYSTEM)
        *default_mode = mode;
    result = host->create(context, &node);
    if (result <= 0)
        return result;
    if (!node)
        return 0;
    result = mm_graphics_window_attach(node, window, binding, context);
    if (result <= 0 && !node->binding.handle)
        host->release(context, node->owner);
    return result;
}

int mm_graphics_window_open_mdi(MMGraphicsTreeNode *node, void *title, const MMGraphicsWindowServices *binding,
    const MMGraphicsMdiServices *host, void *context)
{
    void *window = NULL;
    int result = host->create(context, title, &window);
    if (result <= 0)
        return result;
    if (!window)
        return 0;
    result = mm_graphics_window_attach(node, window, binding, context);
    if (result <= 0 && node->binding.handle != window)
        host->destroy(window);
    return result;
}

int mm_graphics_window_activate(MMGraphicsTree *tree, MMGraphicsTreeNode *node, int active,
    const MMGraphicsActivationServices *host, void *context)
{
    MMTreeWalk walk;
    void *current;
    MMU32 flags;
    if (!node)
        return 1;
    if (active && mm_graphics_tree_move(tree, node, NULL) < 0)
        host->missing_node(node->owner);
    mm_tree_walk_init(&walk, node, 1);
    while (mm_tree_walk_next(&walk, &mm_graphics_tree_walk_links, &current, &flags, 0))
    {
        int result;
        if (!(flags & MM_TREE_WALK_PRE))
            continue;
        result = host->changed(context, ((MMGraphicsTreeNode *)current)->owner, active);
        if (result < 0)
            return result;
    }
    return 1;
}
