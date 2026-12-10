/* Movie scene-container control converted from engine/movie.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_MOVIE_SCENE_H
#define MM_ENGINE_MOVIE_SCENE_H
#include "chunk_edit.h"
#include "movie_archive_edit.h"
#include "movie_owner.h"
#include "playback.h"
#include "scene_control.h"
#include "scene_edit.h"
#include "scene_load.h"
#include "scene_owner.h"
#include "scene_snapshot.h"
#include "tag.h"
#include <stddef.h>
#ifdef __cplusplus
extern "C"
{
#endif
    enum
    {
        MM_MOVIE_SCENE_UNDO_EMPTY,
        MM_MOVIE_INSERT_SCENE,
        MM_MOVIE_REMOVE_SCENE
    };
    typedef struct MMMovieSceneUndoRecord
    {
        int operation;
        MMI32 index;
        union
        {
            MMTag background;
            MMSceneSnapshot snapshot;
        } saved;
    } MMMovieSceneUndoRecord;
    enum
    {
        MM_MOVIE_ARCHIVE_MISSING_CHILD,
        MM_MOVIE_ARCHIVE_UNLINK_FAILED,
        MM_MOVIE_ARCHIVE_DELETE_FAILED,
        MM_MOVIE_ARCHIVE_MOVE_FAILED
    };
    typedef struct MMMovieScenes
    {
        void *open;
        MMI32 index;
    } MMMovieScenes;
    struct MMMovieSaveServices;
    struct MMMovieSaveState;
    struct MMSceneRuntimeServices;
    struct MMSceneContentServices;
    typedef struct MMMovieSceneServices
    {
        void *context;
        MMMovieScenes *state;
        MMMovieState *movie;
        struct MMMovieSaveState *save_state; /* The document's save state for scene mutations. */
        const struct MMMovieSaveServices *working_save;
        /* Alternate archive operations when a working save provider is absent. */
        int (*autosave)(void *), (*make_resources)(void *), (*use_temporary)(void *);
        void (*stop_loops)(void *), (*memory_cleanup)(void *);
        MMMovieSessionBinding session;
        void *(*read)(void *, void *resources, MMU32 number, const struct MMMovieSession *);
        void *(*create)(void *);
        int (*start)(void *scene), (*seek_first)(void *scene);
        /* Optional pair for restoring the playhead after failed insertion.
         * A movie position request requires seek_frame. */
        MMI32 (*current_frame)(void *scene);
        int (*seek_frame)(void *scene, MMI32 frame);
        void (*close)(void *scene), (*retain)(void *scene), (*release)(void *scene);
        void (*sound_frame)(void *scene); /* Used when no scene runtime is bound. */
        void (*scene_change)(void *), (*invalidate)(void *);
        MMChunkEdit (*edit)(void *resources);
        int (*write)(void *, void *scene, MMU32 *number);
        MMMovieArchiveText snapshot_text;
        int (*copy_snapshot)(void *resources, const MMSceneSnapshot *, MMU32 *number);
        void (*save)(void *resources);
        void (*archive_issue)(void *, int issue);
        void (*missing_link)(void *);
        void (*remove_actors)(void *scene), (*add_actors)(void *scene);
        void (*rollcall_changed)(void *), (*switch_error)(void *);
        int (*sounds_enabled)(void *);
        void (*play_sound)(void *), (*flush_sound)(void *);
        void *(*new_undo)(void *, MMMovieSceneUndoRecord **record);
        void (*notify_scene_undo)(void *movie, int removed), (*invalid_undo)(void *movie);
        const MMTagServices *undo_tags;
        MMSceneSnapshotServices snapshot;
        int (*add_undo)(void *, void *undo);
        void (*release_undo)(void *undo), (*clear_undo)(void *);
        /* Fill synchronous services for the scene's live owner and movie session.
         * When present, C89 uses this for startup, seeking and frame queries.
         * Otherwise it uses start, seek_first, current_frame and seek_frame. */
        void (*bind_runtime)(void *scene, struct MMSceneRuntimeServices *);
        /* When present, native roll-call traversal replaces add_actors/remove_actors. */
        void (*bind_content)(void *scene, struct MMSceneContentServices *);
        /* Bind editing on the live scene, including a provisional insertion. */
        void (*bind_edit)(void *scene, MMSceneEditServices *);
        void (*bind_properties)(void *scene, MMScenePropertyServices *);
        /* Owner creation and state services replace create and close when supplied. */
        MMSceneOwnerServices owners;
        /* When present, the native cache loader replaces read. */
        MMSceneLoadScope with_scene_load;
    } MMMovieSceneServices;
    /* Borrow the movie scene services and save scratch for one guarded operation. */
    typedef int (*MMMovieSceneOperation)(void *, const MMMovieSceneServices *);
    typedef int (*MMMovieSceneScope)(void *, MMMovieSceneOperation, void *request);
    typedef enum MMMovieSceneCommand
    {
        MM_MOVIE_SCENE_CMD_SWITCH,
        MM_MOVIE_SCENE_CMD_POSITION,
        MM_MOVIE_SCENE_CMD_REWIND,
        MM_MOVIE_SCENE_CMD_CLOSE,
        MM_MOVIE_SCENE_CMD_NEW,
        MM_MOVIE_SCENE_CMD_REMOVE,
        MM_MOVIE_SCENE_CMD_REMOVE_UNDOABLE
    } MMMovieSceneCommand;
    /* Index is zero-based. Switch accepts -1 to close, and new accepts the
     * scene count to append. Position also takes an absolute frame. */
    int mm_movie_scene_command(void *movie, MMMovieSceneScope, MMMovieSceneCommand, MMI32 index, MMI32 frame);
    /* Valid scene indices, an initialized owner, synchronous callbacks and stable
     * service storage are required. Nested scene helpers may use the same state;
     * client notifications must not re-enter editing. close releases one reference
     * and hides the scene; release only releases. read/create return one owner.
     * new_undo returns one reference and a fresh record inside it. The C record
     * owns a private scene snapshot or local background tag. A failed snapshot
     * leaves the scene in the movie. Successful add_undo retains the undo.
     * undo_tags is required for a local tag with an open cache.
     * The host list releases committed records; C orders commit/release/clear.
     * Reads receive a resolved scene number. The live session is borrowed for
     * scene switching and NULL for direct reads during composition.
     * The C89 editor works on exact chunk identities. Resources remain borrowed
     * throughout a transaction. Starting a scene can fail
     * after changing the world. Scene publication precedes notification and index
     * publication follows it, including retry of the old scene after failure.
     * Save and roll-call refresh failures after publication are intentionally ignored.
     * A failed insertion leaves the native scene links and count as they were.
     * If writing, adoption, opening or background commit fails, retry the
     * previously open scene and restore its frame when supported. Removing
     * the last scene returns before marking dirty.
     * Undo allocation failure during remove returns success without removing it. */
    void mm_movie_scenes_init(MMMovieScenes *);
    int mm_movie_scene_autosave(const MMMovieSceneServices *);
    int mm_movie_scene_temporary(const MMMovieSceneServices *);
    MMChunkEdit mm_movie_scene_editor(void *resources, const MMMovieSceneServices *);
    void *mm_movie_scene_read(void *resources, MMU32 number, const struct MMMovieSession *,
                              const MMMovieSceneServices *);
    /* Typed runtime or content binding required, respectively. */
    int mm_movie_scene_start_events(void *scene, int actors_only, const MMMovieSceneServices *);
    int mm_movie_scene_roll_add(void *scene, const MMMovieSceneServices *);
    void mm_movie_scene_roll_remove(void *scene, int delete_if_only, const MMMovieSceneServices *);
    /* Hide the scene and release one reference without changing the selection. */
    void mm_movie_scene_close_instance(void *scene, const MMMovieSceneServices *);
    void mm_movie_scene_close_open(const MMMovieSceneServices *);
    int mm_movie_scene_close(const MMMovieSceneServices *);
    int mm_movie_scene_switch(MMI32 index, const MMMovieSceneServices *);
    /* Switch to scene zero, then seek to its authored first frame even when
     * that scene was already open. View refresh for playback follows later. */
    int mm_movie_scene_rewind(const MMMovieSceneServices *);
    /* Seek a borrowed scene without changing the movie selection. */
    int mm_movie_scene_seek_frame(void *scene, MMI32 frame, const MMMovieSceneServices *);
    /* The scene index is zero-based and frame is an absolute timeline
     * coordinate. A failed seek leaves any completed scene switch in place.
     * Request the final view refresh only after the frame seek succeeds. */
    int mm_movie_scene_set_position(MMI32 index, MMI32 frame, const MMMovieSceneServices *);
    int mm_movie_scene_insert(MMI32 index, void *scene, const MMMovieSceneServices *);
    int mm_movie_scene_insert_snapshot(MMI32 index, const MMSceneSnapshot *, const MMMovieSceneServices *);
    int mm_movie_scene_new(MMI32 index, const MMMovieSceneServices *);
    /* Open a provisional scene, apply its background and commit its undo
     * record before publishing the edit. Failures restore the prior order. */
    int mm_movie_scene_new_background(MMI32 index, const MMTag *, const MMMovieSceneServices *);
    int mm_movie_scene_remove(MMI32 index, const MMMovieSceneServices *);
    int mm_movie_scene_remove_undoable(MMI32 index, const MMMovieSceneServices *);
    int mm_movie_scene_record_insertion(MMI32 index, const MMTag *, const MMMovieSceneServices *);
    void mm_movie_scene_undo_dispose(MMMovieSceneUndoRecord *, const MMTagServices *);

    enum
    {
        MM_MOVIE_SCENE_INITIAL = 1,
        MM_MOVIE_SCENE_KEEP_FRAMING = 2,
        MM_MOVIE_SCENE_KEEP_AUDIO = 4
    };
    typedef enum MMMovieSceneCursorEffect
    {
        MM_MOVIE_SCENE_CLEAR_VIEW,
        MM_MOVIE_SCENE_STOP_PLAYBACK,
        MM_MOVIE_SCENE_LOAD,
        MM_MOVIE_SCENE_SET_FRAME,
        MM_MOVIE_SCENE_RESET_FRAMING,
        MM_MOVIE_SCENE_SET_PLAYBACK,
        MM_MOVIE_SCENE_SYNC_OBJECTS,
        MM_MOVIE_SCENE_READ_SOUNDS,
        MM_MOVIE_SCENE_CANCEL_PREVIEWS,
        MM_MOVIE_SCENE_SEEK_PLAYBACK
    } MMMovieSceneCursorEffect;
    typedef struct MMMovieSceneCursorRequest
    {
        MMI32 scene, frame;
        int keep_framing, keep_audio;
    } MMMovieSceneCursorRequest;
    typedef struct MMMovieSceneCursorServices
    {
        void *context;
        MMI32 *selected;
        MMPolledMovie *playback;
        /* LOAD admits the scene at its opening frame with the authored view. */
        int (*effect)(void *, MMMovieSceneCursorEffect, MMMovieSceneCursorRequest *);
    } MMMovieSceneCursorServices;
    /* The preview session supplies typed view and playback effects. Effects
     * return 1/0 or a negative exception status without unwinding through C.
     * Admission supplies the scene's range, camera, background and actor edits.
     * A switch clears the old selection first and publishes the new index
     * only after playback, objects and sounds are ready. A failed switch
     * retains the effects already applied. Seek cancels temporary previews
     * before validation and resets playback after successful frame evaluation. */
    int mm_movie_scene_cursor_select(MMI32 scene, size_t count, unsigned flags, const MMMovieSceneCursorServices *);
    int mm_movie_scene_cursor_seek(long frame, const MMMovieSceneCursorServices *);

    typedef struct MMMovieRangeEdit
    {
        MMI32 first, last, frame;
    } MMMovieRangeEdit;
    typedef enum MMMovieRangeRestore
    {
        MM_MOVIE_RANGE_RESTORE_FAILED,
        MM_MOVIE_RANGE_RESTORE_SEEK,
        MM_MOVIE_RANGE_RESTORE_WITHOUT_SEEK
    } MMMovieRangeRestore;
    typedef struct MMMovieRangeRecoveryServices
    {
        const void *context;
        MMMovieRangeRestore (*restore)(const void *, const MMMovieRangeEdit *);
        int (*seek)(const void *, const MMMovieRangeEdit *);
        void (*abandon)(const void *);
    } MMMovieRangeRecoveryServices;
    /* Restore authored state before replaying the prior frame. Hosts whose
     * failed view cannot be evaluated can retain it after restoring the
     * authored state. A rejected restoration or replay abandons the view. */
    void mm_movie_scene_recover_range(const MMMovieRangeEdit *, const MMMovieRangeRecoveryServices *);

    typedef enum MMMovieRangeEffect
    {
        MM_MOVIE_RANGE_CANCEL_PREVIEWS,
        MM_MOVIE_RANGE_PREPARE,
        MM_MOVIE_RANGE_SET_BOUNDS,
        MM_MOVIE_RANGE_SET_FRAME,
        MM_MOVIE_RANGE_PREPARE_FRAME,
        MM_MOVIE_RANGE_ABANDON
    } MMMovieRangeEffect;
    typedef struct MMMovieRangeServices
    {
        void *context;
        MMI32 *selected;
        MMPolledMovie *playback;
        void (*position)(void *, MMMovieRangeEdit *);
        int (*effect)(void *, MMMovieRangeEffect, const MMMovieRangeEdit *, int restoring);
        void (*publish)(void *);
    } MMMovieRangeServices;
    enum { MM_MOVIE_RANGE_DIRECTION = -1, MM_MOVIE_RANGE_BOUNDARY = -2 };
    /* Reserve undo and prepare the replacement schedule before changing the
     * live view. Failed evaluation restores the prior range and frame. If
     * restoring fails, clear selection and abandon the view. Effects return
     * 1/0 and callbacks never unwind. Publish commits the staged edit. */
    int mm_movie_scene_extend(int direction, const MMMovieRangeServices *);

    struct MMMovieUndoContext;
    struct MMMovieUndoRuntimeServices;
    /* Clear may destroy the undo object and its record, so neither is accessed
     * after that callback.
     * Successful redo of insertion creates a fresh scene, then sets its background;
     * undo of removal copies and inserts the archived scene. Flush precedes clear on failure. */
    int mm_movie_scene_undo(const MMMovieSceneUndoRecord *, int redo, const struct MMMovieUndoContext *,
                            const struct MMMovieUndoRuntimeServices *);
#ifdef __cplusplus
}
#endif
#endif
