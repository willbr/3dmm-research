/* Actor edit transactions converted from engine actredit.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_ACTOR_TRANSACTION_H
#define MM_ENGINE_ACTOR_TRANSACTION_H
#include "actor_undo.h"
#include "actor_costume_edit.h"
#include "actor_route_paste.h"
#include "actor_stage_edit.h"
#include "actor_transform_edit.h"
#ifdef __cplusplus
extern "C" {
#endif
enum { MM_TRANSACTION_BAD_LIFETIME,MM_TRANSACTION_SEEK_FAILED };
typedef struct MMActorTransactionServices
{
    MMActorOwnerServices actors;
    MMActorUndoCreateServices undo;
} MMActorTransactionServices;
typedef struct MMActorTrackEdit
{
    MMActorTrackRevision before;
    MMI32 frame, last;
} MMActorTrackEdit;
typedef struct MMActorDeleteResult
{
    int alive,trashed;
    void *context;
    void (*publish)(void *,int alive,int trashed);
} MMActorDeleteResult;
typedef struct MMActorDeleteServices
{
    void *context;
    MMActorSubrouteEditServices subroute;
    void (*sound_frame)(void *);
    void (*diagnostic)(void *,int fault);
    int (*remove_actor)(void *);
} MMActorDeleteServices;
/* The caller owns a successful staged edit until it transfers the revision to
 * history, restores it, or disposes it. Services are bound to the live actor. */
int mm_actor_stage_track_begin(MMActorOwner *, int entrance, const MMActorStageEditServices *,
    const MMActorOwnerServices *, MMActorTrackEdit *);
int mm_actor_track_edit_commit(MMActorTrackEdit *, const MMActorOwner *, const MMActorSubrouteEditServices *,
    const MMActorUndoCreateServices *);
int mm_actor_track_edit_restore(MMActorTrackEdit *, MMActorOwner *, const MMActorSubrouteEditServices *,
    const MMActorOwnerServices *);
int mm_actor_transaction_stage(void *actor,int entrance,
    const MMActorStageEditServices *,const MMActorTransactionServices *);
/* These edits clone the actor first. Failure restores the actor and releases
 * the local snapshot. Sound requests playback on undo. */
int mm_actor_transaction_normalize(void *actor,MMU32 flags,
    const MMActorTransformEditServices *,const MMActorTransactionServices *);
enum
{
    MM_ACTOR_TRANSFORM_MOVE = 1,
    MM_ACTOR_TRANSFORM_ROTATE = 2,
    MM_ACTOR_TRANSFORM_SCALE = 4,
    MM_ACTOR_TRANSFORM_STRETCH = 8
};
enum { MM_ACTOR_TRANSFORM_FAILED, MM_ACTOR_TRANSFORM_APPLIED, MM_ACTOR_TRANSFORM_NO_SNAPSHOT };
typedef struct MMActorTransformRequest
{
    unsigned changes;
    int relative;
    MMActorPoint delta;
    unsigned short angles[3]; /* World X, Y, Z. */
    MMI32 scale;
    MMActorStretch stretch;
    void *appearance_context;
    int (*apply_appearance)(void *, void *actor);
} MMActorTransformRequest;
/* Apply the requested world pose and optional appearance as one history entry.
 * Absolute size preserves any omitted scale/stretch component. A failed edit
 * restores the track and reevaluates the original body pose. The appearance
 * service owns any external resources it needs to restore on failure. */
int mm_actor_transaction_transform(void *actor, const MMActorTransformRequest *,
    const MMActorTransformEditServices *, const MMActorTransactionServices *);
typedef struct MMActorCostumeChange
{
    MMTag tag;
    MMI32 body_set, costume, custom;
} MMActorCostumeChange;
typedef struct MMActorCostumeBatch
{
    void *context;
    MMI32 count;
    /* Return zero for an unchanged body set. Tags are borrowed until return. */
    int (*read)(void *, MMI32 index, MMActorCostumeChange *);
} MMActorCostumeBatch;
typedef struct MMActorCostumeRename
{
    void *context;
    const void *before, *after;
    MMU32 before_count, after_count;
    int (*apply)(void *, const void *, MMU32);
} MMActorCostumeRename;
/* Event-only history. Commit the changed body sets and optional roll-call name
 * together, or restore the original event table and evaluated appearance. */
int mm_actor_transaction_costume(void *actor, const MMActorCostumeChange *, const MMActorCostumeEditServices *,
    const MMActorSubrouteEditServices *, const MMActorTransactionServices *);
int mm_actor_transaction_costume_batch(void *actor, const MMActorCostumeBatch *, const MMActorCostumeRename *,
    const MMActorCostumeEditServices *, const MMActorSubrouteEditServices *, const MMActorTransactionServices *);
/* Event-only history. Sound edits also protect the live motion list and the
 * existing pending preview requests until the undo record is registered. */
int mm_actor_transaction_sound(void *actor,const MMTag *,MMI32 loop,MMI32 queue,int motion,
    MMI32 volume,MMI32 style,MMU32 external_child,const MMActorSoundEditServices *,
    const MMActorTransactionServices *);
/* Apply a Listener batch on candidate events and motion bindings. The caller
 * owns movie history policy and publishes it only on success. */
int mm_actor_transaction_sound_levels(MMActorOwner *, const MMSoundLevelEdit *, MMU32 count,
    const MMActorSoundEditServices *, const MMTagServices *);
/* On success, an optional snapshot output receives a local reference to the
 * registered and reset undo actor. Failure leaves the output untouched. */
int mm_actor_transaction_action(void *actor,MMI32 action,MMI32 cel,int frozen,MMU32 external_child,
    void **snapshot,const MMActorMotionServices *,const MMActorActionEditServices *,
    const MMActorTransactionServices *);
/* Commit an Action Browser edit as an event-track revision on the live actor.
 * Route recording prepares its full revision before the first splice. */
int mm_actor_transaction_action_track(void *actor, MMI32 action, MMI32 cel, int frozen, MMU32 external_child,
    const MMActorSubrouteEditServices *, const MMActorTransactionServices *);
/* Enabled retail BUG1870 deletion policy. Failed deletion/seeks keep partial
 * state, report seek failure and release without restoring. Failed undo creation
 * restores but does not undo prior alive-output writes. Lifetime failure reports
 * a diagnostic and continues. Only duplication failure trashes the alive output;
 * the native observer supplies its platform's debug trash representation.
 * The same C route editor and seek controls serve deletion and stage edits.
 * Subroute services must be bound to the supplied actor. */
int mm_actor_transaction_delete(void *actor,int all,MMActorDeleteResult *,const MMActorTransactionServices *,
    const MMActorDeleteServices *);
/* Live route edits preserve the actor's identity. A delete that clears the
 * last subroute restores the original actor before invoking membership undo. */
int mm_actor_transaction_delete_track(void *actor, int all, const MMActorTransactionServices *,
    const MMActorDeleteServices *, const MMActorStageEditServices *);
int mm_actor_transaction_paste_track(void *actor, const MMActorPath *clipboard,
    const MMActorRoutePasteServices *, const MMActorTransactionServices *);
#ifdef __cplusplus
}
#endif
#endif
