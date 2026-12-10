/* Actor undo converted from engine actredit.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_ACTOR_UNDO_H
#define MM_ENGINE_ACTOR_UNDO_H
#include "actor_owner.h"
#include "movie_scene.h"
#include "movie_undo.h"
#include "movie_title.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct MMActorTextRevision
{
    MMActorTrackRevision events; /* Event-only revision. The scene actor keeps its route. */
    void *template_object;
    MMTag template_tag;
    MMI32 actor;
} MMActorTextRevision;
typedef struct MMActorUndoState
{
    MMMovieUndoContext *base;
    void *actor;
    MMI32 last_frame,actor_id;
    int sooner_later,sound;
    MMMovieTitle name;
    MMActorTrackRevision track;
    MMActorTextRevision text;
    MMI32 scene_last;
    int has_scene_last, select_in_actor_view;
} MMActorUndoState;
struct MMSceneRuntimeServices;
struct MMSceneContentServices;
struct MMMovieRollCallServices;
struct MMMovieContentServices;
struct MMFrameSoundQueue;
typedef struct MMActorUndoServices
{
    void *context;
    int (*invoke_undo)(void *);
    /* Bind scene services for a synchronous operation on the saved movie. */
    MMMovieSceneScope with_scenes;
    void (*bind_runtime)(void *, void *scene, struct MMSceneRuntimeServices *);
    void (*bind_content)(void *, void *scene, struct MMSceneContentServices *);
    void (*bind_history)(void *movie, MMMovieUndoServices *);
    struct MMFrameSoundQueue *(*sound_queue)(void *movie);
    MMActorOwnerServices actors;
    void (*bind_rollcall)(void *, void *movie, struct MMMovieRollCallServices *);
    void (*bind_track_edit)(void *, void *actor, MMActorSubrouteEditServices *);
    void (*bind_movie_content)(void *, void *movie, struct MMMovieContentServices *);
} MMActorUndoServices;
/* Initialize a unique owning actor record over its stable borrowed base context.
 * Native counted names retain one/two-byte units, including embedded zeroes.
 * Dispose releases the actor; scalar/name values remain. Do not copy owners. */
int mm_actor_undo_init(MMActorUndoState *, MMMovieUndoContext *, unsigned unit);
int mm_actor_undo_set_name(MMActorUndoState *, const void *, MMU32 count);
/* Switch, seek and flush, then return the live movie scene state. A failed
 * seek clears undo. Pass a copy of the saved movie/scene/frame context. */
MMMovieScenes *mm_actor_undo_prepare_scene(const MMMovieUndoContext *, const MMActorUndoServices *);
/* Publish a committed track edit before extending the scene range. */
void mm_actor_undo_tracks_changed(void *scene, const MMActorUndoServices *);
/* Extend the live range before restoring an optional saved closing frame. */
void mm_actor_undo_update_range(void *scene, const MMI32 *closing, const MMActorUndoServices *);
/* Actor-view-only undo leaves the current selection alone in text mode or without a view. */
void mm_actor_undo_select_actor(void *actor, int actor_view_only, const struct MMSceneContentServices *);
/* Valid initialized movie/scene/actor handles are required. Callbacks cannot
 * reenter this controller except invoke_undo (virtual dispatch for redo).
 * Roll-call names are borrowed until the next mutation. The controller copies
 * them before renaming. Track history checks the rename before
 * exchanging the events. Legacy actor history keeps its original name handling.
 * Clearing history after a failed seek may destroy the owner. Toggle returns immediately
 * without accessing that owner again. Redo requires a retained owner through
 * invoke_undo. */
int mm_actor_undo_toggle(MMActorUndoState *,const MMActorUndoServices *);
int mm_actor_undo_redo(MMActorUndoState *,const MMActorUndoServices *);
/* Set is for an empty/new owner and retains the non-NULL actor after storing it.
 * Dispose releases before clearing the pointer. */
void mm_actor_undo_set_actor(MMActorUndoState *,void *,const MMActorUndoServices *);
void mm_actor_undo_dispose(MMActorUndoState *,const MMActorUndoServices *);
typedef struct MMActorUndoCreateServices
{
    void *context;
    MMActorUndoState *(*create)(void *,void **undo);
    int (*add)(void *,void *undo);
    void (*clear)(void *);
    void (*release)(void *,void *undo);
    int (*reserve)(void *);
} MMActorUndoCreateServices;
/* create returns the initialized state and the owning handle used for register
 * and release. The snapshot must be a live actor. Successful registration
 * retains and resets it through the actor owner. The optional name is counted
 * in the state's native units. */
int mm_actor_undo_create(void *snapshot,MMI32 id,int sound,const void *name,
    MMU32 count,const MMActorOwnerServices *,const MMActorUndoCreateServices *);
/* Transfer the track only if registration succeeds. Both directions replay
 * at the original authoring frame. An optional scene end travels with it. */
int mm_actor_undo_create_track(MMActorTrackRevision *, MMI32 actor, MMI32 frame,
                               const MMI32 *scene_last, const MMActorUndoCreateServices *);
/* Transfer the alternate template, tag and event table only on registration.
 * The stored name is used if a save has pruned the alternate Roll Call row. */
int mm_actor_undo_create_text(MMActorTextRevision *, MMI32 actor, const MMMovieTitle *,
                              const MMActorUndoCreateServices *);
#ifdef __cplusplus
}
#endif
#endif
