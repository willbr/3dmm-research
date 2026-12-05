#ifndef MM_ENGINE_GRAPHICS_TREE_H
#define MM_ENGINE_GRAPHICS_TREE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMGraphicsTreeNode
{
    struct MMGraphicsTreeNode *parent, *first_child, *next_sibling;
    void *owner;
} MMGraphicsTreeNode;

typedef struct MMGraphicsTree
{
    MMGraphicsTreeNode *first_root;
} MMGraphicsTree;

enum MMGraphicsTreeMove
{
    MM_GRAPHICS_TREE_WRONG_PARENT = -2,
    MM_GRAPHICS_TREE_MISSING_NODE = -1,
    MM_GRAPHICS_TREE_UNCHANGED = 0,
    MM_GRAPHICS_TREE_MOVED = 1
};

/* Link a fresh node. A null anchor starts an empty forest. Otherwise insert
 * after the anchor or as its first child. Links and owner are borrowed. */
void mm_graphics_tree_link(MMGraphicsTree *, MMGraphicsTreeNode *, void *owner, MMGraphicsTreeNode *anchor,
                            int sibling);
/* Unlink preserves the detached node's links for native destruction. */
int mm_graphics_tree_unlink(MMGraphicsTree *, MMGraphicsTreeNode *);
/* A null anchor moves to the front of the sibling list, including roots. */
int mm_graphics_tree_move(MMGraphicsTree *, MMGraphicsTreeNode *, MMGraphicsTreeNode *after);
/* Missing nodes leave the output unchanged. A first sibling yields null. */
int mm_graphics_tree_previous(const MMGraphicsTree *, const MMGraphicsTreeNode *, MMGraphicsTreeNode **);
MMGraphicsTreeNode *mm_graphics_tree_last_child(const MMGraphicsTreeNode *);

#ifdef __cplusplus
}
#endif
#endif
