#ifndef MM_ENGINE_KIDSPACE_ROUTING_H
#define MM_ENGINE_KIDSPACE_ROUTING_H
#include "kidspace_mouse.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMKidspaceDescriptor;
struct MMHelpTopic;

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

#define MM_KIDSPACE_TOOLTIP_HID 17
#define MM_KIDSPACE_TOOLTIP_SUPPRESS 0xfffffffeUL

typedef struct MMKidspaceTooltipServices
{
    void (*clear)(void *context);
    void (*identities)(void *context, void *origin, MMI32 *target, MMI32 *source);
    void *(*find)(void *context, void *origin, MMI32 id);
    void (*cursor_state)(void *context, void *source, MMU32 *modifiers, MMU32 *state);
    int (*open)(void *context, void *origin, MMU32 number, const struct MMHelpTopic *overrides);
} MMKidspaceTooltipServices;

/* Clear the previous tip, then resolve the source and its cursor row. Return
 * positive when tooltip mode stays active, zero for a missing topic or
 * source, or negative when the balloon callback reports a host error.
 * Suppression and an unavailable balloon both keep tooltip mode active. */
int mm_kidspace_route_tooltip(void *origin, const MMKidspaceHierarchy *, const MMKidspaceTooltipServices *,
                               void *context);

#ifdef __cplusplus
}
#endif
#endif
