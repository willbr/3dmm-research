/* Scene tag collection and saving converted from engine/scene.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_SCENE_STORE_H
#define MM_ENGINE_SCENE_STORE_H
#include "movie_session.h"
#include "movie_archive_edit.h"
#include "scene_sound_edit.h"
#include "actor_persistence.h"
#include "text_live.h"
#ifdef __cplusplus
extern "C"
{
#endif
    typedef struct MMSceneCollectServices
    {
        void *context;
        MMMovieSceneReader read;
        MMMovieSessionGraph graph;
        void (*actor_diagnostic)(void *, int issue);
        void (*diagnostic)(void *, int start, int missing_background);
    } MMSceneCollectServices;
    /* Collects starts before frames. The last successful background is used for
     * camera children. Caption starts and pauses are ignored. Failure retains the
     * previously inserted prefix. Actor dependencies and sound packets are validated
     * before their tags are published. Sound tags never open cache pointers.
     * Inputs are private wire groups with eight-byte fixed entries and valid offsets.
     * Unexpected kinds diagnose/skip; wrong fixed-size payloads fail before copying.
     * Synchronous callbacks cannot reenter or change the index or event groups. */
    int mm_scene_collect_tags(MMU32 scene, MMTagList *, const MMSceneCollectServices *);
    typedef struct MMSceneStoreActor
    {
        MMActorOwner *owner;
        MMActorTimelineServices timeline;
        void (*missing_first_frame)(void *);
    } MMSceneStoreActor;
    typedef struct MMSceneStoreServices
    {
        void *context;
        MMSceneOwner *owner;
        const MMMovieArchiveEditor *editor;
        const MMArchiveWriter *archive;
        MMSceneSoundValueServices values;
        MMMovieEmbeddedArchive assets;
        void (*free_sound_bytes)(void *, void *);
        /* Optional adapter around child storage, for example to catch a host exception. */
        int (*write_object)(const struct MMSceneStoreServices *, void *object, int kind, MMU32 number, MMU32 scene);
        void (*bind_actor)(void *object, MMSceneStoreActor *);
        void (*bind_text)(void *object, MMTextBoxLiveStore *);
        int (*update_thumbnail)(void *);
        MMI32 (*thumbnail_size)(void *, void *thumbnail);
        int (*write_thumbnail)(void *, void *thumbnail, const MMStorageWriter *);
        void (*diagnostic)(void *, int start);
    } MMSceneStoreServices;
    typedef int (*MMSceneStoreOperation)(void *, const MMSceneStoreServices *);
    /* Supply borrowed scene services to one synchronous operation. The host
     * may keep temporary state such as exception storage in its call frame. */
    typedef int (*MMSceneStoreScope)(void *scene, MMSceneStoreOperation, void *);
    /* Native scene-child writer. The destination is already bound and the
     * child is linked. Object callbacks expose borrowed state for this call. */
    int mm_scene_store_live_object(const MMSceneStoreServices *, void *object, int kind, MMU32 number, MMU32 scene);
    /* Borrows the owner's native-endian event tracks and scene metadata. Callbacks
     * cannot reenter, resize or modify the live tracks. The editor must support discard.
     * Publishes nil before adding a scene and retains the assigned number on failure. Sounds
     * are independently duplicated/retained and encoded with the destination sound
     * number for each scene slot. The original packet tags retain their identities
     * until released. Actor/text child counters
     * are independent. Document backgrounds are adopted by the new scene. Only
     * the wire tag uses the copied number. Events precede thumbnail update/write,
     * then header/name publication.
     * The transaction owns both temporary tracks, using their live counterparts'
     * allocators. Failure discards an unlinked child and the partial scene. The
     * editor's adoption operation clears the loner flag. */
    int mm_scene_store(MMU32 *number, const MMSceneStoreServices *);
    struct MMPrivateArchive;
    /* Bind the destination, title codec and asset copy services for one synchronous save. */
    int mm_scene_store_cache(MMU32 *number, MMResourceCache *, const MMMovieArchiveText *,
                              const MMTagServices *, const MMSceneStoreServices *);
    int mm_scene_store_scoped_cache(MMU32 *number, MMResourceCache *, const MMMovieArchiveText *,
                                     const MMTagServices *, void *scene, MMSceneStoreScope);
    int mm_scene_store_private(MMU32 *number, struct MMPrivateArchive *, const MMTagServices *,
                                const MMSceneStoreServices *);
#ifdef __cplusplus
}
#endif
#endif
