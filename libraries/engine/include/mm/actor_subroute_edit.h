/* Actor backward deletion and event propagation converted from actor.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_ACTOR_SUBROUTE_EDIT_H
#define MM_ENGINE_ACTOR_SUBROUTE_EDIT_H
#include "actor_route_edit.h"
#include "actor_action_edit.h"
#include "actor_pose.h"
#include "actor_timeline.h"
#ifdef __cplusplus
extern "C" {
#endif
enum { MM_SUBROUTE_BAD_LIFETIME, MM_SUBROUTE_BAD_HOLD, MM_SUBROUTE_OFFSTAGE_EVENT };
struct MMActorOwner;
struct MMActorRecording;
struct MMSceneRuntimeServices;
typedef struct MMActorSubrouteEditServices
{
    MMActorRouteEditServices route;
    MMActorActionEditServices action;
    MMActorTimelineServices timeline;
    MMActorLifetime lifetime;
    void (*pose_inputs)(void *,MMActorPoseInputs *);
    void (*locate_body)(void *,const MMActorBodyPose *);
    struct MMActorOwner *live;
    MMActorPlaybackEffects playback;
    /* Draft actors and borrowed evaluator tables may supply their own seek. */
    int (*seek)(void *,MMActorState *,MMI32 frame);
    void (*diagnostic)(void *,int);
    const MMI32 *scene_last;
    /* Live scene access. The context is the actor; the bound runtime owns
     * borrowed scene services for the duration of the seek. */
    void (*bind_scene_runtime)(void *, struct MMSceneRuntimeServices *);
    void (*refresh_scene)(void *scene_context);
    /* Rollback for callers that supply their own scene evaluator. */
    void (*restore_scene)(void *, MMI32 frame, MMI32 last);
} MMActorSubrouteEditServices;
unsigned short mm_actor_edit_average_angle(unsigned short,unsigned short,MMI32 weight);
/* NULL distance writes all angles. Otherwise distance is a caller-supplied
 * BRender length; C owns axis selection and weight clamping to [6553,65536).
 * Add padding and translation are preserved. */
void mm_actor_edit_add_orientation(MMActorState *,void *events,unsigned short x,unsigned short y,
    unsigned short z,MMU32 axes,const MMI32 *distance,const MMActorMotionServices *,
    const MMActorEditServices *);
void mm_actor_subroute_save_orientation(MMActorState *,void *route,void *events,
    const MMActorMotionServices *,const MMActorSubrouteEditServices *);
void mm_actor_subroute_position_body(MMActorState *,void *route,void *events,const MMActorPoint *,
    const MMActorMotionServices *,const MMActorSubrouteEditServices *);
/* Publishes the working state to a live owner before seeking. Copies back
 * the resulting state on success and failure. */
int mm_actor_subroute_seek(MMActorState *,MMI32 frame,const MMActorSubrouteEditServices *);
/* Read the live actor back after the scene publishes, including on failure. */
int mm_actor_edit_seek_scene(MMActorState *, struct MMActorRecording *, MMI32 frame,
                            const MMActorSubrouteEditServices *);
/* Attempt the seek, then restore the range and refresh the scene even when
 * the seek leaves a partial frame. */
void mm_actor_edit_restore_scene(MMI32 frame, MMI32 last, const MMActorSubrouteEditServices *);
/* Retain BUG1870/BUG1866 ordering, including the second offset subtraction after
 * a matching held-frame location. Lifetime failure reports diagnostics but editing
 * continues. Optional alive is published before reset/lifetime/invalidation. */
void mm_actor_subroute_delete_back(MMActorState *,MMActorSounds *,void *route,void *events,
    MMI32 actor,int *alive,const MMActorMotionServices *,const MMActorSubrouteEditServices *);
/* Borrow valid subroutes/cursors. Copying a tagged payload retains its own tag
 * reference before merge/application, including on failure. This fixes the old
 * borrowed-copy ownership bug without changing logical event payloads. Previous
 * propagation keeps its costume-mask early return and prune/seek failure order. */
int mm_actor_subroute_from_previous(MMActorState *,MMActorSounds *,void *route,void *events,
    MMI32 actor,MMI32 limit,MMU32 mask,const MMActorMotionServices *,
    const MMActorSubrouteEditServices *);
int mm_actor_subroute_from_later(MMActorState *,MMActorSounds *,void *route,void *events,
    MMI32 actor,MMU32 external_child,const MMActorMotionServices *,const MMActorSubrouteEditServices *);
#ifdef __cplusplus
}
#endif
#endif
