/* Live movie lifecycle converted from engine/movie.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_MOVIE_RUNTIME_H
#define MM_ENGINE_MOVIE_RUNTIME_H
#include "movie_save.h"
#include "frame_sound.h"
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
        void (*merge_sources)(void *resources, MMU32 root);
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
    void mm_movie_runtime_set_ref(void **slot, void *value, void (*retain)(void *), void (*release)(void *));
#ifdef __cplusplus
}
#endif
#endif
