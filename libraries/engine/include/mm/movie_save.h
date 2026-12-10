/* Movie save transactions converted from engine/movie.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_MOVIE_SAVE_H
#define MM_ENGINE_MOVIE_SAVE_H
#include "movie_owner.h"
#include "chunk_owner.h"
#include "movie_scene.h"
#include "collections.h"
#include "chunky_file.h"
#include "movie_session.h"
#include "movie_sound.h"
#include "scene_store.h"
#include "source_names.h"
#ifdef __cplusplus
extern "C"
{
#endif
    enum
    {
        MM_SAVE_SCENE = 0x5343454e,
        MM_SAVE_TABLE = 0x47535420,
        MM_SAVE_MATERIAL = 0x4d54524c,
        MM_SAVE_TEMPLATE = 0x544d504c,
        MM_SAVE_BUNDLE = 0x564d4d
    };
    typedef struct MMMovieContainerServices
    {
        void (*release)(void *document);
        int (*bundled)(void *document);
        int (*package)(void *document, void *working, void *destination);
        int (*commit)(void *document);
    } MMMovieContainerServices;
    /* The movie owns the document. Its service table must outlive the movie. */
    typedef struct MMMovieContainer
    {
        void *document;
        const MMMovieContainerServices *services;
    } MMMovieContainer;
    typedef struct MMMovieSaveState
    {
        MMArchiveBacking saved_file;
        /* The provider stays live until the saved file reference is released. */
        const MMBlockFileServices *file_provider;
        MMMovieContainer container;
        struct MMMovieSaveStage *staging;
        int autosaveDirty, documentDirty, nameValid, closing, readOnly, containerNamed;
    } MMMovieSaveState;
    typedef struct MMMovieDocumentState
    {
        MMMovieState movie;
        MMMovieScenes scenes;
        MMMovieSaveState save;
    } MMMovieDocumentState;
    void mm_movie_document_init(MMMovieDocumentState *, unsigned title_unit);
    /* Record edits since autosave. A completed autosave can still leave
     * changes in the working archive that have not reached a named save. */
    void mm_movie_save_mark_edit(MMMovieSaveState *, int dirty);
    int mm_movie_save_dirty(const MMMovieSaveState *);
    typedef struct MMMovieSavePath
    {
        void *name, *owner;
        void (*release)(void *owner);
    } MMMovieSavePath;
    typedef enum MMMovieViewSaveOperation
    {
        MM_MOVIE_VIEW_SAVE_EMPTY, MM_MOVIE_VIEW_SAVE_DOCUMENT,
        MM_MOVIE_VIEW_SAVE_QUERY_CLOSE,
        MM_MOVIE_VIEW_SAVE_BEGIN_LONG_OP, MM_MOVIE_VIEW_SAVE_CLOSE_VIEWS, MM_MOVIE_VIEW_SAVE_END_LONG_OP
    } MMMovieViewSaveOperation;
    typedef struct MMMovieViewSaveServices
    {
        void *context;
        /* Save commands and close query flags are passed through value.
         * Negative host errors stop normal dispatch. BEGIN_LONG_OP acquires
         * one operation before updating the cursor, so END_LONG_OP runs
         * even when that update fails. CLOSE_VIEWS may destroy the movie
         * and its view. END_LONG_OP uses a surviving application context. */
        int (*call)(void *, MMMovieViewSaveOperation, MMI32 value);
        /* Lend the live movie's sound graph while checking a clean movie. */
        MMMovieSoundScope with_sound;
    } MMMovieViewSaveServices;
    int mm_movie_view_save(const MMMovieDocumentState *, MMI32 command, const MMMovieViewSaveServices *);
    int mm_movie_view_close(MMMovieDocumentState *, MMI32 save_command, int assume_yes, int keep_views,
                            const MMMovieViewSaveServices *);

    typedef struct MMMovieSaveServices
    {
        void *context;
        MMMovieState *data;
        MMMovieScenes *scenes;
        MMMovieSaveState *state;
        MMStorageAllocator allocator;
        int retry_enabled;
        /* A null destination uses the temporary volume. A retry stages
         * beside the destination. Each name must stay valid during its
         * transaction, including nested staging. An optional owner is
         * transferred to C89. The provider opens the staged archive. */
        void *stage_context;
        int (*stage_path)(void *, const MMBlockFileServices *, void *destination, MMMovieSavePath *);
        void (*stage_path_issue)(void *);
        /* When present, create through the named cache instead of create_resources. */
        const struct MMNamedArchiveCacheServices *working_cache;
        void *(*create_resources)(void *, void *path);
        /* NULL storage, archive and tag_graph bindings use the live resource cache. */
        MMChunkOwnerStorage *(*archive_storage)(void *resources);
        MMArchiveWriter (*archive)(void *resources);
        void *archive_scratch;
        int archive_system;
        void (*archive_write_issue)(void *, int missing_main);
        void (*archive_options_issue)(void *);
        const MMBlockFileServices *files;
        int (*read_only)(void *, void *path);
        void *container_name;
        void (*copy_filename)(void *, void *output, const void *input);
        void (*long_op)(void *, int begin);
        int (*write_scene)(void *, void *scene, MMU32 *);
        void (*archive_issue)(void *, int issue);
        const MMTagServices *tags;
        void (*rollcall_changed)(void *);
        MMSourceNames *source_names;
        MMChunkTitleIO titles;
        void (*clear_errors)(void *), (*save_error)(void *), (*bad_file)(void *);
        void (*update_title)(void *, void *path), (*clear_undo)(void *);
        int (*is_vmm)(void *path), (*source_archive)(void *, MMI32 source);
        MMMovieSessionGraph (*tag_graph)(void *resources);
        void (*actor_tag_issue)(void *, int issue), (*scene_tag_issue)(void *, int start, int missing_background);
        MMResourceBlockReader material_reader, template_reader;
        int (*purge_sounds)(void *);
        void (*bad_child)(void *), (*bad_sound_index)(void *), (*missing_scene)(void *), (*missing_root)(void *);
        /* A live scene store takes precedence over write_scene. */
        MMSceneStoreScope with_scene_store;
        MMMovieArchiveText scene_text;
    } MMMovieSaveServices;
    typedef enum MMMovieSaveCommand
    {
        MM_MOVIE_SAVE_FLUSH,
        MM_MOVIE_SAVE_FORGET_NAME,
        MM_MOVIE_SAVE_ENSURE_AUTOSAVE,
        MM_MOVIE_SAVE_AUTOSAVE,
        MM_MOVIE_SAVE_GET_NAME,
        MM_MOVIE_SAVE_WRITE,
        MM_MOVIE_SAVE_NEEDS_CONTAINER
    } MMMovieSaveCommand;
    /* Use one scene scope for a public save operation. ENSURE_AUTOSAVE takes
     * an optional cache output. AUTOSAVE takes a destination and clean-roll-call
     * flag. GET_NAME takes a name output. WRITE takes a destination and remember
     * flag. Path and output values are borrowed until the operation returns. */
    int mm_movie_save_dispatch(void *movie, MMMovieSceneScope, MMMovieSaveCommand, void *value, int flag);
    /* State owns the saved-file reference; resources remain owned by MovieState.
     * States must be initialized and invoked callbacks present. Temporary-file,
     * tag and asset collection operations require existing working resources.
     * A zero allocator selects the C heap; otherwise both callbacks are required.
     * Service storage and borrowed paths/files survive each synchronous transaction.
     * Callbacks cannot re-enter editing. A named VMM save can stage its working
     * movie and then open a separate stage while retrying that write.
     * The resource factory transfers one working-cache reference.
     * New resources remain published if their initial autosave fails.
     * Registry lookup returns borrowed values. Named saving releases/reacquires a matching saved file even on
     * save failure; unsuccessful bind retains the old nameValid/readOnly flags.
     * Source names are borrowed throughout autosave. Each write owns the
     * destination block until its payload has been serialized.
     * Cleanup preserves completed destructive prefixes, including actor pruning.
     * Pruned rows release their tags after removal. Asset cleanup uses the readers
     * that identify cached resources in the active document.
     * After old children are removed, physical save failure keeps the new graph.
     * Native debug/physical I/O diagnostics remain host operations. */
    void mm_movie_save_init(MMMovieSaveState *);
    /* True when the host committed a change to the active source set. */
    int mm_movie_container_commit(const MMMovieContainer *);
    void mm_movie_save_release(int clear_name, const MMMovieSaveServices *);
    /* Release the retained path owners after the movie's file references. */
    void mm_movie_save_dispose_paths(MMMovieSaveState *);
    int mm_movie_save_bind(void *path, const MMMovieSaveServices *);
    void mm_movie_save_flush(const MMMovieSaveServices *);
    int mm_movie_save_name(void *output, const MMMovieSaveServices *);
    MMI32 mm_movie_save_command(MMI32 command, MMI32 save, MMI32 save_as,
                                           const MMMovieSaveState *);
    /* Write an already prepared working cache through its registered files. */
    int mm_movie_save_archive(void *resources, void *path, const MMMovieSaveServices *);
    int mm_movie_save_temporary(const MMMovieSaveServices *);
    int mm_movie_save_resources(const MMMovieSaveServices *);
    /* Publish the working cache before switching it to a temporary file. */
    int mm_movie_save_ensure(MMResourceCache **output, const MMMovieSaveServices *);
    int mm_movie_save_write_scene(void *scene, MMU32 *number, const MMMovieSaveServices *);
    int mm_movie_autosave(void *path, int clean_rollcall, const MMMovieSaveServices *);
    int mm_movie_save_to(void *path, int remember, const MMMovieSaveServices *);
    int mm_movie_needs_container(const MMMovieSaveServices *);
    /* Collect into an uninitialized list. Success transfers the list to the
     * caller. Failure disposes partial tags. Cache pointers remain borrowed. */
    int mm_movie_save_tags(MMTagList *, const MMMovieSaveServices *);
    int mm_movie_save_assets(void *resources, const MMMovieSaveServices *);
    void mm_movie_save_sounds(int purge_all, const MMMovieSaveServices *);
    int mm_movie_save_gc(void *resources, const MMMovieSaveServices *);
#ifdef __cplusplus
}
#endif
#endif
