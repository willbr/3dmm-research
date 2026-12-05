#ifndef MM_ENGINE_KIDSPACE_ROUTING_H
#define MM_ENGINE_KIDSPACE_ROUTING_H
#include "kidspace_mouse.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMKidspaceDescriptor;

#define MM_KIDSPACE_MODIFIER_CHILD 0x100UL

typedef struct MMKidspaceHierarchy
{
    void *(*parent)(void *context, void *object);
    int (*is_kidspace)(void *context, void *object);
    const struct MMKidspaceDescriptor *(*descriptor)(void *context, void *object);
} MMKidspaceHierarchy;

/* Return the owner of the first usable cursor. Ancestor lookups use the
 * Child modifier and the requesting object's state number. A miss leaves
 * the cursor output intact. */
void *mm_kidspace_route_cursor(const MMKidspaceMouse *, void *origin, MMU32 modifiers,
                               const MMKidspaceHierarchy *, void *context, MMU32 *cursor);

typedef struct MMKidspaceClickServices
{
    int (*defer_sound)(void *context, int defer);
    int (*leave_wait)(void *context);
    /* Report whether the script ran successfully and its returned value.
     * Zero means the action owner disappeared and a negative result is a
     * host error. */
    int (*run)(void *context, void *owner, MMU32 script, const MMI32 arguments[3], int *succeeded, MMI32 *value);
    int (*post)(void *context, void *owner, MMI32 command, MMI32 source);
    int (*origin_alive)(void *context, void *owner);
} MMKidspaceClickServices;

/* Try the origin and its contiguous Kidspace ancestors. Stop when a script
 * destroys its owner. Defer sound until routing and action dispatch finish
 * when the origin survives. */
int mm_kidspace_route_click(const MMKidspaceMouse *, void *origin, MMU32 modifiers, MMI32 id, MMI32 count,
                             const MMKidspaceHierarchy *, const MMKidspaceClickServices *, void *context);

#ifdef __cplusplus
}
#endif
#endif
