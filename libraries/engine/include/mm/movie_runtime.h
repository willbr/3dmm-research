/* Live movie lifecycle converted from engine/movie.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_MOVIE_RUNTIME_H
#define MM_ENGINE_MOVIE_RUNTIME_H
#include "movie_save.h"
#include "frame_sound.h"
#include "scene_runtime.h"
#ifdef __cplusplus
extern "C"
{
#endif
    typedef struct MMMovieRuntime
    {
        void *client, *world, *thumbnail_palette;
        MMAlarmPlayback transport;
        MMFrameSoundQueue sounds;
    } MMMovieRuntime;
    /* Bundled starts with the filename type and receives the detected type. */
    typedef int (*MMMovieContainerPrepare)(void *context, void *original, void *working, int *bundled,
                                           MMMovieContainer *);
    typedef struct MMMovieRuntimeServices
    {
        void *context;
        const MMMovieOwnerServices *owner;
        const MMMovieSaveServices *save;
        const MMMovieSceneServices *scenes;
        MMMovieContainerPrepare prepare_container;
        void *container_working_path;
        int (*init_undo)(void *);
        void *(*create_world)(void *, void *client, int half);
        const MMStorageAllocator *sound_allocator;
        MMFrameSoundOutput sound_output;
        int sound_trash;
        void (*retain)(void *), (*release)(void *);
        void (*discard_document)(void *);
        void (*missing_saved_file)(void *);
        void (*merge_sources)(void *context, const struct MMMovieSession *);
        int (*cache_tags)(void *, MMTagList *);
        void (*resume_audio)(void *), (*stop_playback)(void *client);
        int (*audio_fades_disabled)(void *);
        void (*set_volume)(void *, MMI32);
        void (*update_roll_call)(void *client);
    } MMMovieRuntimeServices;
    /* Runtime starts zeroed. Factories transfer a single reference. The optional
     * container provider transfers a document on success and writes the working
     * path for bundled movies. Open retains the client. On failure it discards
     * the partial document before ending
     * the long operation. Service storage and the long-op provider must
     * survive document destruction. */
    int mm_movie_runtime_open(MMMovieRuntime *, void *client, void *path, MMU32 root, int half,
                              const MMMovieRuntimeServices *);
    /* Drop the archive/cache and save reference before stopping playback.
     * Scene and roll-call teardown still have access to the host references.
     * Release the container after these working resources and host references.
     * Callbacks may observe state but must not replace its owned references. */
    void mm_movie_runtime_dispose(MMMovieRuntime *, MMPlaybackState *, const MMMovieRuntimeServices *);
    /* A rejected initial alarm clears playing immediately. A scene preparation
     * failure leaves the running clock to perform the ordinary stop. Notify the
     * client before changing state and dispatch pending sounds before restoring
     * the saved sound setting. */
    void mm_movie_runtime_playback_start_failed(MMPlaybackState *, MMFrameSoundQueue *, int deferred,
                                               const MMAlarmPlaybackServices *);
    struct MMSceneSelectionServices;
    struct MMMovieRenderServices;
    typedef struct MMMoviePlayServices
    {
        void *context;
        const MMMovieSceneServices *scenes;
        const struct MMMovieRenderServices *render;
        const MMSceneState *(*scene_state)(void *scene);
        double (*fps)(void *);
        void (*scene_selection)(void *scene, struct MMSceneSelectionServices *);
        void (*disable_accelerators)(void *), (*update_marked)(void *);
    } MMMoviePlayServices;
    /* Callbacks run synchronously and the runtime and services outlive the
     * dispatch. Scene runtime, playback and selection services bind the open
     * scene at the point each command uses them. A negative host
     * status aborts the command. Zero denotes an evaluator protocol error. */
    int mm_movie_runtime_play(MMMovieRuntime *, MMPlaybackState *, const MMMoviePlayServices *);
    struct MMDocumentViews;
    struct MMMovieViewRefreshServices;
    typedef enum MMMovieFrameDisplayEffect
    {
        MM_MOVIE_FRAME_OBSERVE,
        MM_MOVIE_FRAME_UPDATE_SCROLLBARS,
        MM_MOVIE_FRAME_PRESENT,
        MM_MOVIE_FRAME_RECORD
    } MMMovieFrameDisplayEffect;
    typedef struct MMMovieFrameDisplayServices
    {
        void *context;
        int (*effect)(void *, MMMovieFrameDisplayEffect);
        const struct MMDocumentViews *views;
        const struct MMMovieViewRefreshServices *refresh;
    } MMMovieFrameDisplayServices;
    /* Refresh the views before observing the rendered frame and updating the
     * scrollbars. Read the live sound setting after the scrollbar update,
     * then present and record the frame. Negative status stops dispatch
     * without undoing completed effects. */
    int mm_movie_runtime_display_frame(MMMovieRuntime *, const MMPlaybackState *, const MMMovieFrameDisplayServices *);
    typedef struct MMMovieWorldServices
    {
        void *context;
        const MMMovieState *movie;
        const MMMovieScenes *scenes;
        MMSceneOwner *(*scene_owner)(void *scene);
        MMWorldScope with_world;
    } MMMovieWorldServices;
    /* Render the open scene's published frame, or a world without a scene
     * publication. Report a negative host status while keeping the renderer's
     * ordinary retry behavior when a render cannot complete. */
    int mm_movie_render_world(const MMMovieWorldServices *);
    typedef enum MMMovieRenderEffect
    {
        MM_MOVIE_RENDER_VOLUME,
        MM_MOVIE_RENDER_BATCH_SCROLL,
        MM_MOVIE_RENDER_CLICK_PAUSE,
        MM_MOVIE_RENDER_BATCH_SCENE,
        MM_MOVIE_RENDER_BATCH_FRAME,
        MM_MOVIE_RENDER_BATCH_FAILURE
    } MMMovieRenderEffect;
    typedef struct MMMovieRenderServices
    {
        void *context;
        const MMMovieWorldServices *world;
        const MMAlarmPlaybackServices *alarm;
        int (*read_volume)(void *, MMI32 *volume);
        int (*scroll)(void *, int *scrolling);
        MMMovieSceneScope with_movie_scenes;
        MMSceneRuntimeScope with_scene;
        int (*effect)(void *, MMMovieRenderEffect, MMI32 value);
        /* Optional caption runtime for queries and steps on the open scene. */
        const struct MMSceneCaptionScrollServices *caption_scroll;
        const MMMovieFrameDisplayServices *display;
        int (*bind_view)(void *, void *view);
    } MMMovieRenderServices;
    /* Drive one render alarm or defer it while user-paused. Read the clock
     * and bind the first document view before running the controller.
     * Scene and playback state are live across synchronous callbacks.
     * Ordinary command failures go to the evaluator. A negative callback
     * status aborts immediately. Zero denotes an evaluator protocol error. */
    int mm_movie_runtime_render(MMMovieRuntime *, MMPlaybackState *, const MMMovieRenderServices *);
    /* An authored click wait resumes through the ordinary clock. If the
     * alarm cannot be armed, request a stop and dispatch the alarm now. */
    int mm_movie_runtime_resume_click(MMMovieRuntime *, MMPlaybackState *, const MMAlarmPlaybackServices *);
    void mm_movie_runtime_set_ref(void **slot, void *value, void (*retain)(void *), void (*release)(void *));
#ifdef __cplusplus
}
#endif
#endif
