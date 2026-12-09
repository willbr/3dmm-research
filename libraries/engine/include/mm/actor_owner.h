/* Actor ownership/undo restoration converted from actor.cpp and actredit.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_ACTOR_OWNER_H
#define MM_ENGINE_ACTOR_OWNER_H
#include "actor_record.h"
#include "actor_track.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct MMActorRuntime
{
    MMActorState state;
    MMActorRecording recording;
    void *template_object,*body,*scene;
    MMTag template_tag,sound_tag;
    MMActorPoint origin;
    MMI32 first,last,actor;
    int life_dirty,prerendered,time_frozen;
} MMActorRuntime;
/* Copy runtime values separately from the uniquely owned tables. Motion
 * sounds borrow the track's opened tag references. */
typedef struct MMActorOwner
{
    MMActorRuntime runtime;
    MMActorTrack track;
    MMActorSounds sounds;
} MMActorOwner;
/* Authored actor data with its own track and template references. A route-only
 * copy owns just the path. */
typedef struct MMActorRevision
{
    MMActorTrack track;
    void *template_object;
    MMTag template_tag;
    MMActorPoint origin;
    MMI32 first, last;
} MMActorRevision;
typedef struct MMActorOwnerResult
{
    void *actor,*context;
    void (*publish)(void *,void *actor);
} MMActorOwnerResult;
typedef struct MMActorOwnerServices
{
    void *context;
    const MMTagServices *tags;
    MMActorOwner *(*owner)(void *,void *actor);
    void *(*create)(void *);
    void (*retain)(void *,void *object);
    void (*release)(void *,void *object);
    void (*retain_body)(void *,void *body);
    void (*release_body)(void *,void *body);
    void (*retain_template)(void *,void *object);
    void (*release_template)(void *,void *object);
    void (*route_services)(void *,void *actor,MMActorRouteEditServices *);
    void (*invalidate_views)(void *,void *scene);
} MMActorOwnerServices;
/* Runtime is the actor's live record. template_tag owns its opened reference;
 * sound_tag retains the native borrowed/inactive semantics (no duplicate/close).
 * Copy/restore do not retain resources: compatible body/template owners and the
 * corresponding source references must remain live. BASE identity is untouched.
 * Callbacks provide native actor identity and primitive resources. They
 * cannot reenter the transaction. Route services publish state and
 * update dirty/recording flags. */
void mm_actor_runtime_init(MMActorRuntime *);
void mm_actor_owner_init(MMActorOwner *);
MMActorLifetime mm_actor_owner_lifetime(MMActorOwner *);
enum { MM_ACTOR_FRAME_UNPLACED = 2147483647L };
enum MMActorRangeResult
{
    MM_ACTOR_RANGE_UNPLACED,
    MM_ACTOR_RANGE_READY,
    MM_ACTOR_RANGE_PARTIAL
};
/* Requesting the last frame refreshes dirty lifetime caches. A failed refresh
 * retains the partial caches and publishes only the first frame. An unplaced
 * actor leaves both optional outputs alone. */
int mm_actor_owner_frame_range(MMActorOwner *, MMI32 *first, MMI32 *last, const MMActorTimelineServices *);
/* Evaluate a live or staged copy of the actor state using its current template. */
void mm_actor_owner_evaluate_pose(const MMActorOwner *, MMActorState *, const MMActorPoint *, MMActorBodyPose *,
                                  const MMActorMotionServices *, const MMActorEffectRenderer *);
/* Seek the live Studio actor. Frame and entrance policy reads from the owner.
 * Typed renderer services handle live body effects. The host supplies sound and diagnostics. */
int mm_actor_owner_seek(MMActorOwner *, MMI32 target, int *sound, const MMActorTimelineServices *,
                        const MMActorPlaybackEffects *);
/* Apply an authored row to the live owner. The shared effect driver can update
 * its cached frame before publishing an effect or returning failure. */
int mm_actor_owner_apply_event(MMActorOwner *, MMI32 index, const MMActorEffectRenderer *,
                               const MMActorEffectHooks *);
/* Replay uses the live owner's event span and may refresh cached event frames. */
int mm_actor_owner_replay_sounds(MMActorOwner *, const MMActorPlaybackEffects *);
/* Borrowed owner and services for synchronous playback operations. */
typedef struct MMActorPlaybackServices
{
    MMActorOwner *owner;
    MMActorTimelineServices timeline;
    MMActorPlaybackEffects effects;
} MMActorPlaybackServices;
int mm_actor_owner_set_action(MMActorOwner *, MMI32 action, MMI32 cel, int frozen, MMU32 external_child,
                              const MMActorMotionServices *, const MMActorActionEditServices *);
int mm_actor_owner_delete_forward(MMActorOwner *,int all,int *alive,MMI32 current,
                                  const MMActorRouteEditServices *);
void mm_actor_owner_delete_back(MMActorOwner *, int *alive, const MMActorSubrouteEditServices *);
int mm_actor_owner_duplicate(void *source,int reset,MMActorOwnerResult *,const MMActorOwnerServices *);
/* Capture into an empty revision. A failed capture leaves it empty. Rebuild
 * returns an owned, unbound actor ready for scene insertion and evaluation. */
int mm_actor_revision_capture(MMActorRevision *, const MMActorOwner *, const MMActorOwnerServices *);
void *mm_actor_revision_rebuild(const MMActorRevision *, const MMActorOwnerServices *);
void mm_actor_revision_dispose(MMActorRevision *, const MMActorOwnerServices *);
/* Transfer the track, template and tag from an unbound C owner into an empty revision. */
void mm_actor_revision_take(MMActorRevision *, MMActorOwner *);
void mm_actor_owner_rewind(void *actor,const MMActorOwnerServices *);
void mm_actor_owner_reset(void *actor,const MMActorOwnerServices *);
void mm_actor_owner_restore(void *actor,void *snapshot,const MMActorOwnerServices *);
/* Snapshot body must be NULL. Borrow live body/scene, hide, restore/swap, restore
 * snapshot bindings, seek the saved live frame and invalidate again. Failed seek
 * is deliberately ignored, retaining partial state as in the native engine. */
void mm_actor_owner_restore_undo(void *actor,void *snapshot,const MMActorOwnerServices *,
                                const MMActorTimelineServices *,const MMActorPlaybackEffects *);
/* History playback stages and evaluates at the undo entry's scene frame. An
 * offstage actor's current cursor can differ from that frame. */
int mm_actor_owner_exchange_track(MMActorOwner *, MMActorTrackRevision *, MMI32 frame,
                                  const MMActorSubrouteEditServices *);
/* Roll back a rejected edit. Keep the original tables even if evaluation fails. */
int mm_actor_owner_restore_track(MMActorOwner *, MMActorTrackRevision *, MMI32 frame,
                                 const MMActorSubrouteEditServices *);
/* Close template/event tags, release body, dispose track, release template and
 * dispose motion storage. No wrapper-field destructor is required for ownership. */
void mm_actor_owner_dispose(void *actor,const MMActorOwnerServices *);
void mm_actor_owner_release_resources(MMActorOwner *, const MMActorOwnerServices *);

struct MMTemplateOwner;
struct MMBodyOwner;
typedef struct MMActorTemplateServices
{
    void *context;
    const MMTagServices *tags;
    void *(*fetch)(void *, const MMTag *);
    int (*adjust_body)(struct MMTemplateOwner *, struct MMBodyOwner *);
    int (*pose)(struct MMTemplateOwner *, struct MMBodyOwner *, MMI32 action, MMI32 cel, void *distance);
    void (*position)(void *);
} MMActorTemplateServices;

/* Replace the Studio template and discard costume rows whose body sets no
 * longer exist. Reposition with the old template before publishing the new
 * one. Failed adjustment or cel selection releases the candidate template.
 * The caller stages the body if it needs to discard a failed adjustment. */
int mm_actor_replace_template(MMActorRuntime *, MMActorEventTable *, const MMTag *,
                              const MMActorTemplateServices *, const MMActorEditServices *);
#ifdef __cplusplus
}
#endif
#endif
