/* Document pane layout converted from Kauai docb.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/document_panes.h"
#include "mm/wide.h"

static MMArray pane_array(MMDocumentPaneTree *tree)
{
    MMArray array;
    array.storage = &tree->storage;
    array.width = sizeof(MMDocumentPane);
    array.count = tree->slots;
    array.free_count = tree->holes;
    array.allocated = 1;
    array.trash_unused = tree->trash;
    return array;
}

int mm_document_panes_init(MMDocumentPaneTree *tree, const MMStorageAllocator *allocator, int trash)
{
    if (mm_storage_init(&tree->storage, allocator) != MM_STORAGE_OK)
        return 0;
    tree->storage.min_grow[0] = 128;
    tree->storage.min_grow[1] = 16;
    tree->slots = tree->holes = 0;
    tree->root = MM_DOCUMENT_PANE_NONE;
    tree->trash = trash;
    return 1;
}

int mm_document_panes_dispose(MMDocumentPaneTree *tree)
{
    if (mm_storage_dispose(&tree->storage) != MM_STORAGE_OK)
        return 0;
    tree->slots = tree->holes = 0;
    tree->root = MM_DOCUMENT_PANE_NONE;
    return 1;
}

MMDocumentPane *mm_document_pane_at(MMDocumentPaneTree *tree, MMI32 index)
{
    MMArray array = pane_array(tree);
    return mm_array_at(&array, (MMU32)index);
}

MMU32 mm_document_panes_count(const MMDocumentPaneTree *tree)
{
    return (tree->slots - (MMU32)tree->holes + 1) / 2;
}

int mm_document_pane_register(MMDocumentPaneTree *tree, void *view, const void *split_view, MMI32 split,
                              int after, int vertical, MMI32 relative, MMI32 *index, MMI32 *start)
{
    MMDocumentPane *target;
    if (*index != MM_DOCUMENT_PANE_NONE)
        return 0;
    if (split_view)
    {
        target = mm_document_pane_at(tree, split);
        if (!target || target->view != split_view)
            return -1;
    }
    else
        split = MM_DOCUMENT_PANE_NONE;
    return mm_document_pane_add(tree, view, split, after, vertical, relative, index, start);
}

int mm_document_pane_unregister(MMDocumentPaneTree *tree, const void *view, int window_freeing,
                                MMI32 *index, MMI32 *start)
{
    if (window_freeing || *index == MM_DOCUMENT_PANE_NONE)
        return 0;
    if (!mm_document_pane_remove(tree, *index, view, start))
        return -1;
    *index = MM_DOCUMENT_PANE_NONE;
    return 1;
}

#define PANE_CALL(op) services->call(services->context, op, &request)
#define PANE_REQUIRE(op) do { int status_ = PANE_CALL(op); if (status_ <= 0) return status_; } while (0)

int mm_document_pane_create(void *owner, void *split, MMU32 flags, MMI32 relative,
                            const MMDocumentPaneServices *services)
{
    MMDocumentPaneRequest request = {0};
    int status;
    if (!owner)
        return 0;
    request.owner = owner;
    request.split = split;
    request.flags = flags;
    request.relative = relative;
    status = PANE_CALL(MM_PANE_INIT_OWNER);
    if (status != 0)
        return status;
    status = PANE_CALL(MM_PANE_RELEASE_OWNER);
    return status < 0 ? status : 0;
}

int mm_document_pane_window_init(void *window, const MMDocumentPaneServices *services)
{
    MMDocumentPaneRequest request = {0};
    request.owner = window;
    request.creating = 1;
    request.relative = MM_GRAPHICS_RELATIVE_ONE;
    PANE_REQUIRE(MM_PANE_SET_CREATING);
    PANE_REQUIRE(MM_PANE_NEW_INITIAL);
    PANE_REQUIRE(MM_PANE_VERIFY_INITIAL);
    request.creating = 0;
    return PANE_CALL(MM_PANE_SET_CREATING);
}

int mm_document_pane_scroll_init(void *pane, void *split, MMU32 flags, MMI32 relative,
                                 const MMDocumentPaneServices *services)
{
    MMDocumentPaneRequest request = {0};
    request.owner = pane;
    request.split = split;
    request.flags = flags;
    request.relative = relative;
    request.creating = 1;
    PANE_REQUIRE(MM_PANE_SET_CREATING);
    PANE_REQUIRE(MM_PANE_NEW_MOVER);
    request.vertical = 1;
    PANE_REQUIRE(MM_PANE_NEW_SCROLLBAR);
    PANE_REQUIRE(MM_PANE_NEW_SPLITTER);
    request.vertical = 0;
    PANE_REQUIRE(MM_PANE_NEW_SCROLLBAR);
    PANE_REQUIRE(MM_PANE_NEW_SPLITTER);
    PANE_REQUIRE(MM_PANE_NEW_DISPLAY);
    PANE_REQUIRE(MM_PANE_REGISTER);
    request.creating = 0;
    return PANE_CALL(MM_PANE_SET_CREATING);
}

int mm_document_pane_window_release(MMGraphicsTreeNode *window, const MMReference *references,
                                    const MMDocumentPaneServices *services)
{
    MMDocumentPaneRequest request = {0};
    request.owner = window->owner;
    if (references->count <= 1)
    {
        if (window->freeing)
            PANE_REQUIRE(MM_PANE_RECURSIVE_RELEASE);
        window->freeing = 1;
        PANE_REQUIRE(MM_PANE_DISPOSE_TREE);
    }
    return PANE_CALL(MM_PANE_RELEASE_GRAPHICS);
}

#undef PANE_REQUIRE
#undef PANE_CALL

static MMI32 *child_link(MMDocumentPaneTree *tree, MMI32 parent, MMI32 child)
{
    MMDocumentPane *pane;
    if (parent == MM_DOCUMENT_PANE_NONE)
        return tree->root == child ? &tree->root : NULL;
    pane = mm_document_pane_at(tree, parent);
    if (!pane)
        return NULL;
    if (pane->left == child)
        return &pane->left;
    return pane->right == child ? &pane->right : NULL;
}

int mm_document_pane_add(MMDocumentPaneTree *tree, void *view, MMI32 split, int after, int vertical,
                         MMI32 divider, MMI32 *index, MMI32 *start)
{
    static const MMDocumentPane leaf = {{0, 0, 0, 0}, MM_DOCUMENT_PANE_NONE, MM_DOCUMENT_PANE_NONE,
        MM_DOCUMENT_PANE_NONE, 0, NULL, 0};
    MMDocumentPane new_pane = leaf, branch = leaf, *old;
    MMArray array = pane_array(tree);
    MMI32 *link, parent = MM_DOCUMENT_PANE_NONE;
    MMU32 branch_id, pane_id;
    if (!view || divider < 0 || divider > MM_GRAPHICS_RELATIVE_ONE)
        return 0;
    new_pane.view = view;
    if (tree->root == MM_DOCUMENT_PANE_NONE)
    {
        if (split != MM_DOCUMENT_PANE_NONE || mm_array_add(&array, &new_pane, &pane_id) != MM_STORAGE_OK)
            return 0;
        tree->root = (MMI32)pane_id;
        branch_id = pane_id;
    }
    else
    {
        old = mm_document_pane_at(tree, split);
        if (!old || !old->view || !child_link(tree, old->parent, split))
            return 0;
        parent = old->parent;

        /* Reserve both entries before touching links. Reservation may move storage
         * even if its second allocation fails, so reacquire nodes afterward. */
        if (mm_array_reserve(&array, 2, 0) != MM_STORAGE_OK ||
            mm_array_add(&array, &branch, &branch_id) != MM_STORAGE_OK)
            return 0;
        new_pane.parent = (MMI32)branch_id;
        if (mm_array_add(&array, &new_pane, &pane_id) != MM_STORAGE_OK)
        {
            mm_array_delete(&array, branch_id, 1);
            return 0;
        }
        branch.left = after ? split : (MMI32)pane_id;
        branch.right = after ? (MMI32)pane_id : split;
        branch.parent = parent;
        branch.divider = divider;
        branch.vertical = vertical != 0;
        *(MMDocumentPane *)mm_array_at(&array, branch_id) = branch;
        old = mm_array_at(&array, (MMU32)split);
        old->parent = (MMI32)branch_id;
        /* Existing nodes were live before the reservation and their IDs still
         * refer to the same records. */
        link = child_link(tree, parent, split);
        *link = (MMI32)branch_id;
    }
    tree->slots = array.count;
    tree->holes = array.free_count;
    *index = (MMI32)pane_id;
    *start = (MMI32)branch_id;
    return 1;
}

int mm_document_pane_remove(MMDocumentPaneTree *tree, MMI32 index, const void *view, MMI32 *start)
{
    MMDocumentPane *leaf = mm_document_pane_at(tree, index), *branch, *sibling;
    MMArray array = pane_array(tree);
    MMI32 parent, survivor = MM_DOCUMENT_PANE_NONE;
    MMI32 *link;
    if (!leaf || !view || leaf->view != view)
        return 0;
    parent = leaf->parent;
    if (parent == MM_DOCUMENT_PANE_NONE)
    {
        if (tree->root != index)
            return 0;
        tree->root = MM_DOCUMENT_PANE_NONE;
    }
    else
    {
        branch = mm_document_pane_at(tree, parent);
        if (!branch || branch->view || (branch->left != index && branch->right != index))
            return 0;
        survivor = branch->left == index ? branch->right : branch->left;
        sibling = mm_document_pane_at(tree, survivor);
        link = child_link(tree, branch->parent, parent);
        if (!sibling || survivor == index || sibling->parent != parent || !link)
            return 0;
        sibling->parent = branch->parent;
        *link = survivor;
        mm_array_delete(&array, (MMU32)parent, 1);
    }
    mm_array_delete(&array, (MMU32)index, 1);
    tree->slots = array.count;
    tree->holes = array.free_count;
    *start = survivor;
    return 1;
}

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

static MMI32 pane_edge(MMDocumentPaneTree *tree, MMI32 index, MMI32 root)
{
    MMDocumentPane *pane = mm_document_pane_at(tree, index);
    MMU32 remaining = tree->slots;
    while (remaining-- && pane && pane->parent != MM_DOCUMENT_PANE_NONE)
    {
        MMI32 parent = pane->parent;
        pane = mm_document_pane_at(tree, parent);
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

MMI32 mm_document_pane_edge(MMDocumentPaneTree *tree, MMI32 index)
{
    return pane_edge(tree, index, MM_DOCUMENT_PANE_NONE);
}

static MMI32 next_pane(MMDocumentPaneTree *tree, MMI32 index, MMI32 root)
{
    MMDocumentPane *pane = mm_document_pane_at(tree, index);
    MMI32 edge;
    if (!pane)
        return MM_DOCUMENT_PANE_NONE;
    if (pane->left != MM_DOCUMENT_PANE_NONE)
        return pane->left;
    edge = pane_edge(tree, index, root);
    pane = mm_document_pane_at(tree, edge);
    return pane ? pane->right : MM_DOCUMENT_PANE_NONE;
}

int mm_document_panes_valid(MMDocumentPaneTree *tree)
{
    MMI32 index;
    MMU32 used = 0, leaves = 0;
    if (tree->holes < 0 || (MMU32)tree->holes > tree->slots)
        return 0;
    for (index = tree->root; index != MM_DOCUMENT_PANE_NONE; index = next_pane(tree, index, MM_DOCUMENT_PANE_NONE))
    {
        const MMDocumentPane *pane = mm_document_pane_at(tree, index), *left, *right;
        if (!pane || ++used > tree->slots || (index == tree->root) != (pane->parent == MM_DOCUMENT_PANE_NONE))
            return 0;
        if (pane->view)
        {
            if (pane->left != MM_DOCUMENT_PANE_NONE || pane->right != MM_DOCUMENT_PANE_NONE)
                return 0;
            ++leaves;
        }
        else
        {
            left = mm_document_pane_at(tree, pane->left);
            right = mm_document_pane_at(tree, pane->right);
            if (!left || !right || left == right || left->parent != index || right->parent != index ||
                pane->divider < 0 || pane->divider > MM_GRAPHICS_RELATIVE_ONE)
                return 0;
        }
    }
    return used == tree->slots - (MMU32)tree->holes && leaves == mm_document_panes_count(tree);
}

int mm_document_panes_layout(MMDocumentPaneTree *tree, MMI32 start, const void *pending,
                             const MMDocumentPaneLayoutServices *host, void *context)
{
    static const MMPixelRect full = {0, 0, MM_GRAPHICS_RELATIVE_ONE, MM_GRAPHICS_RELATIVE_ONE};
    while (start != MM_DOCUMENT_PANE_NONE)
    {
        MMI32 index, restart = MM_DOCUMENT_PANE_NONE;
        MMPixelPoint size = host->size(context);
        MMDocumentPane *pane = mm_document_pane_at(tree, start);
        MMPixelRect first, second;
        if (!pane)
            return 0;
        if (start == tree->root)
            pane->bounds = full;
        else
        {
            MMDocumentPane *parent = mm_document_pane_at(tree, pane->parent);
            if (!parent)
                return 0;
            child_bounds(parent, &first, &second);
            pane->bounds = start == parent->right ? second : first;
        }

        for (index = start; index != MM_DOCUMENT_PANE_NONE; index = next_pane(tree, index, start))
        {
            pane = mm_document_pane_at(tree, index);
            if (!pane)
                return 0;
            if (pane->left != MM_DOCUMENT_PANE_NONE)
            {
                MMDocumentPane *left = mm_document_pane_at(tree, pane->left);
                MMDocumentPane *right = mm_document_pane_at(tree, pane->right);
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
                if (index != tree->root && (subtract(bounds.right, bounds.left) < minimum.x ||
                                             subtract(bounds.bottom, bounds.top) < minimum.y))
                {
                    if (!mm_document_pane_remove(tree, index, view, &restart))
                        return 0;
                    status = host->remove(context, view, view != pending);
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

        for (index = start; index != MM_DOCUMENT_PANE_NONE; index = next_pane(tree, index, start))
        {
            pane = mm_document_pane_at(tree, index);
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
