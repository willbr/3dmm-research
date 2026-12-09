/* Scene frame/replay and prerender policy converted from engine scene.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_SCENE_RUNTIME_H
#define MM_ENGINE_SCENE_RUNTIME_H
#include "scene_events.h"
#include "movie_session.h"
#include "world_render.h"
#ifdef __cplusplus
extern "C"
{
#endif
    enum MMSceneEffects
    {
        MM_SCENE_EFFECT_SOUNDS = 1,
        MM_SCENE_EFFECT_PAUSES = 2,
        MM_SCENE_EFFECT_TEXTS = 4,
        MM_SCENE_EFFECT_ACTORS = 8,
        MM_SCENE_EFFECT_CAMERAS = 64
    };
    enum MMSceneNotice
    {
        MM_SCENE_RESET_PAUSE,
        MM_SCENE_RECORD_SOUND,
        MM_SCENE_DIRTY,
        MM_SCENE_INVALIDATE,
        MM_SCENE_SOUND_INDICATOR,
        MM_SCENE_GOTO_FAILURE,
        MM_SCENE_PRERENDER_ASSERT
    };
    /* Synchronous, borrowed services. Event groups must not be mutated/reentered
     * during play/unplay; changing their length invalidates the event cursor too.
     * Object counts are queried each iteration, as in the original engine.
     * A seek's optional sound pointer is in/out, including on failure.
     * Frame metadata and runtime state are live throughout callbacks; failures
     * preserve completed prefixes rather than rolling back a seek.
     * The event services' actor binding supplies seek, replay and lifetime
     * queries when present.
     * For the alternate seek callback, text=0 selects actors and text=1 captions. */
    typedef struct MMSceneRuntimeServices
    {
        void *context;
        struct MMMovieSession *movie;
        MMSceneEventServices events;
        int (*seek)(void *, int text, void *object, MMI32 frame, int *sound);
        int (*lifetime)(void *, int text, void *object, MMI32 *first, MMI32 *last);
        int (*replay_actor)(void *, void *actor, MMU32 enabled);
        int (*playing)(void *);
        int (*recording)(void *);
        /* Opaque actor services for callers without an actor owner binding. */
        int (*must_render)(void *, void *actor, MMI32 until);
        int (*prerendered)(void *, void *actor);
        void (*show)(void *, void *actor, int visible);
        void (*set_prerendered)(void *, void *actor, int value);
        void (*snapshot)(void *, int begin); /* Alternate host without world services. */
        void (*notice)(void *, int notice, int value);
        void (*with_world_snapshot)(void *, int begin, MMWorldSnapshotApply, const void *);
    } MMSceneRuntimeServices;
    /* Lend the active scene runtime for one guarded, synchronous operation. */
    typedef int (*MMSceneRuntimeApply)(void *, const MMSceneRuntimeServices *);
    typedef int (*MMSceneRuntimeScope)(void *, void *scene, MMSceneRuntimeApply, void *request);
    int mm_scene_goto(MMI32 target, const MMSceneRuntimeServices *);
    /* A publication belongs to the current frame when it has any published phase. */
    const MMMovieLiveFrame *mm_scene_playback_position(const MMSceneOwner *);
    /* Refresh the current frame's captions with actor evaluation disabled.
     * Enable actor evaluation again even if the refresh fails. */
    int mm_scene_prepare_playback_frame(const MMSceneRuntimeServices *);
    typedef struct MMSceneCaptionScrollServices
    {
        void *context;
        int (*needs_scroll)(void *, void *caption);
        int (*scroll)(void *, void *caption);
        /* Optional guarded scope for the live C89 caption and its services. */
        int (*with_caption)(void *, void *caption, MMTextBoxRuntimeApply, void *);
    } MMSceneCaptionScrollServices;
    /* Query stops on the first eligible caption. A stepping pass visits all
     * captions in scene order and sets *scrolling after the first step.
     * Passing NULL for scrolling selects a query. Returns 1 for any eligible
     * caption, 0 for none, or the first negative callback status. */
    int mm_scene_playback_scroll(const MMSceneOwner *, int *scrolling, const MMSceneCaptionScrollServices *);
    int mm_scene_replay(MMU32 enabled, const MMSceneRuntimeServices *);
    /* Prepare the newly opened scene for its first playback frame and start
     * background sound only after its frame events and actors replay. */
    int mm_scene_replay_playback(const MMSceneRuntimeServices *);
    int mm_scene_force(MMI32 frame, int text, int *sound, const MMSceneRuntimeServices *);
    void mm_scene_move_first(MMSceneOwner *, MMI32 target);
    typedef void (*MMSceneMoveCamera)(void *context, void *group, MMI32 index, MMI32 frame);
    /* Move camera rows in the opening-frame prefix to the front in traversal order.
     * The reader observes each move and row count stays fixed. */
    void mm_scene_move_opening_cameras(MMI32 first, MMI32 target, const MMMovieEventView *, MMSceneMoveCamera);
    /* A partial actor lifetime can extend the opening frame. Only a complete
     * lifetime can extend the closing frame. Unplaced actors supply no bounds. */
    void mm_scene_extend_range(const MMSceneRuntimeServices *);
    /* The minimum 32-bit frame is reserved. Extensions retain every authored frame. */
    int mm_scene_range_contains(MMI32 authored_first, MMI32 authored_last, long first, long last);
    typedef struct MMSceneRangeStoreServices
    {
        void *context;
        int (*open_events)(void *, MMMovieEventView *);
        MMSceneMoveCamera move_camera;
        int (*replace_events)(void *);
        int (*drop_thumbnail)(void *);
        int (*write_scene)(void *);
    } MMSceneRangeStoreServices;
    enum { MM_SCENE_RANGE_INVALID = -1 };
    /* Operates on a private working copy. Returns the invalid-range status or
     * 1/0 from the write effects. Callbacks never unwind. */
    int mm_scene_range_store(MMSceneState *, long first, long last, const MMSceneRangeStoreServices *);
    /* Bound actors supply their live bodies and renderer services. Actors
     * with dirty lifetime caches remain in the live render. */
    void mm_scene_prerender(int start_now, const MMSceneRuntimeServices *);
    void mm_scene_end_prerender(const MMSceneRuntimeServices *);
#ifdef __cplusplus
}
#endif
#endif
