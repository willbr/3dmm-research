#ifndef MM_ENGINE_KIDSPACE_ANIMATION_H
#define MM_ENGINE_KIDSPACE_ANIMATION_H
#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMCompiledScript;
struct MMResourceCache;

#define MM_KIDSPACE_ANIMATION_NO_SLOT 0xffffffffUL

/* Initialize the slot to MM_KIDSPACE_ANIMATION_NO_SLOT and other fields to
 * zero. A finished animation keeps its slot so it can be recognized without
 * a restart. */
typedef struct MMKidspaceAnimation
{
    void *interpreter;
    MMU32 slot;
    MMI32 delay;
    int no_slip;
} MMKidspaceAnimation;

enum MMKidspaceAnimationResult
{
    MM_KIDSPACE_ANIMATION_ERROR = -2,
    MM_KIDSPACE_ANIMATION_OBJECT_GONE = -1,
    MM_KIDSPACE_ANIMATION_UNAVAILABLE = 0,
    MM_KIDSPACE_ANIMATION_SELECTED = 1
};

typedef struct MMKidspaceAnimationServices
{
    /* Fetch and create return an owned reference on success. These and attach
     * return zero on unavailability or a negative result on a host error. */
    int (*fetch)(void *context, MMU32 type, MMU32 number, struct MMCompiledScript **script);
    int (*create)(void *context, void **interpreter);
    int (*attach)(void *context, void *interpreter, struct MMCompiledScript *script);
    void (*release)(void *context, void *interpreter);
    void (*clear_alarms)(void *context);
    void (*attach_failed)(void *context);
    /* May destroy the object and its animation state. Return zero if the
     * object disappeared or a negative result on a host error. */
    int (*advance)(void *context);
} MMKidspaceAnimationServices;

/* A missing or failed candidate allows graphical fallback. Preparation
 * failure keeps the old animation and its alarms. */
enum MMKidspaceAnimationResult mm_kidspace_animation_select(MMKidspaceAnimation *, struct MMResourceCache *,
                                                             MMU32 descriptor_type, MMU32 descriptor_number,
                                                             MMU32 slot, MMU32 type, MMU32 flags,
                                                             const MMKidspaceAnimationServices *, void *context);
void mm_kidspace_animation_release(MMKidspaceAnimation *, const MMKidspaceAnimationServices *, void *context);
void mm_kidspace_animation_end(MMKidspaceAnimation *, int forget_slot, const MMKidspaceAnimationServices *,
                              void *context);

typedef struct MMKidspaceAnimationFrameServices
{
    void (*retain)(void *context, void *interpreter);
    /* Deferral and scheduling report a negative result on a host error. */
    int (*defer)(void *context, int defer);
    /* Return positive for a paused script, zero if it finished, and negative
     * on a host error. Test the object's identity before reading its state. */
    int (*resume)(void *context, void *interpreter);
    int (*alive)(void *context);
    /* Restore the mouse state after completion. Zero means the object died. */
    int (*settle)(void *context);
    MMU32 (*lateness)(void *context);
    int (*schedule)(void *context, int no_slip, MMI32 delay);
} MMKidspaceAnimationFrameServices;

/* A zero script delay leaves the preceding delay in effect. */
void mm_kidspace_animation_delay(MMKidspaceAnimation *, MMU32 delay);
/* Advance one alarm's work. Return zero if the object disappeared, negative
 * on a host error, or positive after finishing this step. */
int mm_kidspace_animation_advance(MMKidspaceAnimation *, const MMKidspaceAnimationServices *,
                                 const MMKidspaceAnimationFrameServices *, void *context);

#ifdef __cplusplus
}
#endif
#endif
