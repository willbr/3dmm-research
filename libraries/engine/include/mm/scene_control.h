/* Scene property editing and playback lifecycle converted from engine/scene.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_SCENE_CONTROL_H
#define MM_ENGINE_SCENE_CONTROL_H
#include "scene_owner.h"
#ifdef __cplusplus
extern "C"
{
#endif
    enum
    {
        MM_SCENE_CONTROL_TRANSITION,
        MM_SCENE_CONTROL_NAME
    };
    typedef struct MMSceneTransitionUndo
    {
        MMI32 transition;
    } MMSceneTransitionUndo;
    typedef struct MMSceneTitleUndo
    {
        MMMovieTitle name;
    } MMSceneTitleUndo;
    typedef struct MMScenePropertyServices
    {
        void *context;
        MMSceneState *data;
        void *(*new_undo)(void *, int kind);
        MMSceneTitleUndo *(*title)(void *, void *);
        MMSceneTransitionUndo *(*transition)(void *, void *);
        int (*commit)(void *, void *);
        void (*release)(void *, void *);
    } MMScenePropertyServices;
    /* Valid matching native text units are required. Saved values are copied before
     * undo commit; every local undo reference releases on commit failure or success.
     * Failure leaves Scene metadata unchanged. Metadata changes after commit/release;
     * setters intentionally add no dirty/menu/client effects beyond common undo. */
    int mm_scene_name_edit(const MMMovieTitle *, const MMScenePropertyServices *);
    int mm_scene_transition_edit(MMI32, const MMScenePropertyServices *);
    struct MMMovieUndoContext;
    struct MMMovieUndoRuntimeServices;
    /* Name undo switches without seeking. Transition undo seeks to the saved
     * frame. Both swap on the active scene after navigation and flush before
     * clearing history on failure. No record access follows clear. */
    int mm_scene_title_swap(MMSceneTitleUndo *, const struct MMMovieUndoContext *,
                            const struct MMMovieUndoRuntimeServices *);
    int mm_scene_transition_swap(MMSceneTransitionUndo *, const struct MMMovieUndoContext *,
                                 const struct MMMovieUndoRuntimeServices *);
    struct MMSceneRuntimeServices;
    struct MMActorPlaybackServices;
    typedef struct MMScenePlaybackServices
    {
        void *context;
        MMSceneOwner *owner;
        MMTextBoxRuntimeScope with_caption;
        void (*bind_actor_playback)(void *actor, struct MMActorPlaybackServices *);
        void (*bind_runtime)(void *context, struct MMSceneRuntimeServices *);
    } MMScenePlaybackServices;
    struct MMFrameSoundQueue;
    struct MMSceneSelectionServices;
    /* All three services refer to the same scene. Frame replay follows
     * selection clearing and must succeed before prerender startup. */
    int mm_scene_prepare_playback(struct MMFrameSoundQueue *, const struct MMSceneSelectionServices *,
                                  const struct MMSceneRuntimeServices *, const MMScenePlaybackServices *);
    /* Refresh actor lifetimes first, stopping at the first unplaced actor.
     * A placed owner with a partial lifetime can still play. Reset scroll for
     * visible story text and nonstory text starting at the current frame.
     * Missing views diagnose and skip. Then
     * bind the scene runtime and force prerender startup. Stop binds the
     * runtime and ends prerender before restoring caption view bounds.
     * The caption runtime scope is required for scenes with captions. Its
     * negative result stops the current operation.
     * Lists are borrowed, dynamically counted each iteration and cannot be
     * reentered/mutated by callbacks. */
    int mm_scene_start_playing(const MMScenePlaybackServices *);
    void mm_scene_stop_playing(const MMScenePlaybackServices *);
#ifdef __cplusplus
}
#endif
#endif
