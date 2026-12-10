/* Scene event dispatch converted from engine/scene.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_SCENE_EVENTS_H
#define MM_ENGINE_SCENE_EVENTS_H
#include "scene_owner.h"
#include "tag.h"
#include "text_box_runtime.h"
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
    enum MMSceneEventIssue
    {
        MM_SCENE_EVENT_NO_BACKGROUND,
        MM_SCENE_EVENT_UNKNOWN,
        MM_SCENE_EVENT_RESTORE_FAILED,
        MM_SCENE_EVENT_FIRST_CAMERA_FAILED,
        MM_SCENE_EVENT_OWNER_OCCUPIED,
        MM_SCENE_EVENT_SOUND_OFFSET_OVERFLOW
    };
    enum
    {
        MM_SCENE_EVENT_MIDI = 4,
        MM_SCENE_EVENT_NIL_TRANSITION = -1,
        MM_SCENE_EVENT_CUT_TRANSITION = 0
    };
    struct MMPlaybackState;
    struct MMActorPlaybackServices;
    struct MMActorOwner;
    struct MMActorSceneServices;
    typedef struct MMSceneEventServices
    {
        void *context;
        MMSceneOwner *owner;
        MMSceneOwnerServices owners;
        MMSceneSoundPlayback sound_playback;
        void *(*duplicate_sound)(void *, void *payload);
        void (*play_sound)(void *, MMSceneSound *, MMU32 start); /* When no queue is bound. */
        MMTagServices background_tags;
        MMResourceBlockReader background_reader;
        /* Adapter for callers that supply already instantiated backgrounds. */
        MMBackgroundOwner *(*fetch_background)(void *, MMTag *);
        int (*set_camera)(void *, MMBackgroundOwner *, MMI32 camera);
        /* Bind the live actor to the scene in context. The alternate adapter
         * supplies attachment for callers with externally prepared actors. */
        const struct MMActorSceneServices *actor_attachment;
        void (*bind_actor)(void *, void *actor);
        void (*pause_type)(void *, int reason);
        struct MMPlaybackState *playback;
        void (*diagnostic)(void *, int issue);
        /* Synchronously borrow caption state and its runtime services for
         * authored startup, frame seeks and edits. */
        MMTextBoxRuntimeScope with_caption;
        /* Bind a live actor after its scene is attached. The same binding is
         * used for authored startup, frame seeks and cue replay. */
        void (*bind_actor_playback)(void *actor, struct MMActorPlaybackServices *);
        /* Borrow an actor's state and tracks when checking the sound marker. */
        const struct MMActorOwner *(*actor_owner)(void *, void *actor);
    } MMSceneEventServices;
    /* Valid native-order event payloads and initialized state/services required.
     * Synchronous callbacks must not reenter dispatch. Sound playback by row
     * tolerates storage relocation while the row order and payload sizes stay
     * fixed. Other payload arguments must stay valid across callbacks.
     * Groups/payloads and roll-call objects are borrowed; start events own objects.
     * Native payloads hold an MMSceneSound packet, MMTag, object pointer,
     * camera number, or a pause reason and delay. Camera and pause values
     * are host-order MMI32. Background fetch and duplicate_sound return
     * newly owned references.
     * Set-background requires a vacant owner slot. After selecting camera zero,
     * it defaults an unset transition in the optional playback state to cut.
     * Sound/pause/camera suppression
     * does not suppress MIDI caching, pause notifications or the background-required diagnostic.
     * An enabled pause writes to the optional live playback state after notification.
     * Failed actor seek removes the list entry but retains its scene binding.
     * A failed start leaves its completed prefix applied. Unplay deliberately ignores
     * previous-sound failures and diagnoses/ignores previous-camera failures; only
     * a failed camera-zero fallback returns failure. Background frame remains stale
     * when unplay clears the background sound, matching the native implementation. */
    int mm_scene_play_event(MMI32 frame, int kind, void *payload, MMU32 disabled,
                                  const MMSceneEventServices *);
    int mm_scene_play_frame_event(MMI32 index, MMU32 disabled, const MMSceneEventServices *);
    /* Apply the track prefix through currentFrame and advance next_event after
     * each success. A sound marker describes the target frame's authored cue. */
    int mm_scene_advance_frame_events(int *sound, const MMSceneEventServices *);
    MMU32 mm_scene_sound_background_offset(MMI32 frame, MMI32 first, int *overflow);
    /* Queue the retained MIDI packet at the current authored frame's offset. */
    void mm_scene_sound_background_play(const MMSceneEventServices *);
    int mm_scene_unplay_event(int kind, const MMSceneEventServices *);
    int mm_scene_start_events(int actors_only, const MMSceneEventServices *);
    void mm_scene_actor_attach(void *actor, const MMSceneEventServices *);
    /* Seek an attached actor with a body to the scene's current frame. */
    int mm_scene_actor_seek(void *actor, const MMSceneEventServices *);
    int mm_scene_caption_seek(void *caption, MMI32 frame, const MMSceneEventServices *);
    /* Requires a caption runtime scope. Publish both frames only on success. */
    int mm_scene_caption_lifetime(void *caption, MMI32 *first, MMI32 *last, const MMSceneEventServices *);
    /* First background start event wins. The result borrows its cache; no retain,
     * fetch, playback or selection effects. Absence or a truncated tag leaves
     * output unchanged. Traversal cannot be reentered/mutated. */
    int mm_scene_background_tag(MMTag *, const MMSceneEventServices *);
    typedef struct MMScenePickServices
    {
        void *context;
        /* The backend owns hit-part output, including no-hit/failure prefixes. */
        void *(*pick)(void *, MMI32 x, MMI32 y);
        MMI32 (*count)(void *);
        void *(*actor)(void *, MMI32 index);
        int (*owns_body)(void *, void *actor, void *body);
        void (*orphan_body)(void *);
    } MMScenePickServices;
    /* Borrowed actors/body. A miss skips actor traversal and diagnostics. A hit
     * searches in list order, returning the first owner; an orphan diagnoses and
     * returns NULL. No selection, retain/release or hit-part restoration. Callbacks
     * are synchronous and must not mutate/reenter the actor traversal. */
    void *mm_scene_pick_actor(MMI32 x, MMI32 y, const MMScenePickServices *);
#ifdef __cplusplus
}
#endif
#endif
