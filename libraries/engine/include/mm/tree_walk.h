#ifndef MM_ENGINE_TREE_WALK_H
#define MM_ENGINE_TREE_WALK_H
#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

enum MMTreeWalkFlags
{
    MM_TREE_WALK_SKIP = 1,
    MM_TREE_WALK_PRE = 2,
    MM_TREE_WALK_POST = 4,
    MM_TREE_WALK_ROOT = 8
};

typedef struct MMTreeWalk
{
    void *root, *current;
    int state, backwards;
} MMTreeWalk;

typedef struct MMTreeWalkLinks
{
    void *(*child)(void *node, int backwards);
    void *(*sibling)(void *node, int backwards);
    void *(*parent)(void *node);
} MMTreeWalkLinks;

/* Walk borrowed live nodes within root. Child and sibling select the last
 * child and previous sibling when backwards is true. A leaf combines pre
 * and post. Skipping a subtree suppresses its post visit. Exhaustion clears
 * flags and preserves the output pointer. */
void mm_tree_walk_init(MMTreeWalk *, void *root, int backwards);
int mm_tree_walk_next(MMTreeWalk *, const MMTreeWalkLinks *, void **node, MMU32 *flags, MMU32 input);

#ifdef __cplusplus
}
#endif
#endif
