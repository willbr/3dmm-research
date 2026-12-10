/* Movie scene-container control converted from engine/movie.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/movie_scene.h"
#include "mm/frame_sound.h"
#include "mm/movie_frame.h"
#include "mm/movie_save.h"
#include "mm/movie_undo.h"
#include "mm/scene_content.h"
#include "mm/scene_runtime.h"

void mm_movie_scene_recover_range(const MMMovieRangeEdit *before, const MMMovieRangeRecoveryServices *s)
{
    const MMMovieRangeRestore result = s->restore(s->context, before);
    if (result == MM_MOVIE_RANGE_RESTORE_FAILED ||
        (result == MM_MOVIE_RANGE_RESTORE_SEEK && !s->seek(s->context, before)))
        s->abandon(s->context);
}

void mm_movie_scenes_init(MMMovieScenes *state)
{
    state->open = 0;
    state->index = -1;
}

int mm_movie_scene_autosave(const MMMovieSceneServices *s)
{
    return s->working_save ? mm_movie_autosave(NULL, 0, s->working_save) : s->autosave(s->context);
}

int mm_movie_scene_temporary(const MMMovieSceneServices *s)
{
    return s->working_save ? mm_movie_save_temporary(s->working_save) : s->use_temporary(s->context);
}

MMChunkEdit mm_movie_scene_editor(void *resources, const MMMovieSceneServices *s)
{
    return s->edit ? s->edit(resources) : mm_resource_cache_writer(resources).edit;
}

static int prepare_working_archive(const MMMovieSceneServices *s)
{
    const int ready = s->working_save ? mm_movie_save_resources(s->working_save) : s->make_resources(s->context);
    return ready && mm_movie_scene_temporary(s);
}

static void publish_working_archive(const MMMovieSceneServices *s)
{
    if (s->working_save)
        mm_movie_save_archive(s->movie->resources, NULL, s->working_save);
    else
        s->save(s->movie->resources);
}

static int copy_scene_snapshot(const MMSceneSnapshot *snapshot, MMU32 *number, const MMMovieSceneServices *s)
{
    void *resources = s->movie->resources;
    return s->copy_snapshot ? s->copy_snapshot(resources, snapshot, number)
                            : mm_scene_snapshot_copy_cache(snapshot, resources, &s->snapshot_text, number);
}

void mm_movie_scene_close_instance(void *scene, const MMMovieSceneServices *s)
{
    if (s->owners.state)
        mm_scene_owner_close(&scene, &s->owners);
    else
        s->close(scene);
}

void mm_movie_scene_close_open(const MMMovieSceneServices *s)
{
    mm_movie_scene_close_instance(s->state->open, s);
    s->state->open = 0;
    s->state->index = -1;
}
int mm_movie_scene_close(const MMMovieSceneServices *s)
{
    if (s->state->open)
    {
        if (!mm_movie_scene_autosave(s))
            return 0;
        mm_movie_scene_close_open(s);
    }
    return 1;
}
static int scene_number(MMI32 index, MMU32 *number, const MMMovieSceneServices *s)
{
    return mm_movie_state_scene_number(s->movie, (MMU32)index, number, &s->session);
}
void *mm_movie_scene_read(void *resources, MMU32 number, const MMMovieSession *session, const MMMovieSceneServices *s)
{
    if (s->with_scene_load)
        return mm_scene_load_cache(s->context, resources, number, session, s->with_scene_load);
    return s->read(s->context, resources, number, session);
}
static void *read_scene(MMI32 index, const MMMovieSceneServices *s)
{
    void *resources = s->movie->resources;
    MMU32 number;
    if (!scene_number(index, &number, s))
        return NULL;
    return mm_movie_scene_read(resources, number, s->movie->session, s);
}

int mm_movie_scene_start_events(void *scene, int actors_only, const MMMovieSceneServices *s)
{
    MMSceneRuntimeServices runtime;
    s->bind_runtime(scene, &runtime);
    return mm_scene_start_events(actors_only, &runtime.events);
}

int mm_movie_scene_roll_add(void *scene, const MMMovieSceneServices *s)
{
    MMSceneContentServices content;
    s->bind_content(scene, &content);
    return mm_scene_roll_add(&content);
}

void mm_movie_scene_roll_remove(void *scene, int delete_if_only, const MMMovieSceneServices *s)
{
    MMSceneContentServices content;
    s->bind_content(scene, &content);
    mm_scene_roll_remove(delete_if_only, &content);
}

static int seek_scene(void *scene, MMI32 frame, int first, const MMMovieSceneServices *s)
{
    MMSceneRuntimeServices runtime;
    if (!s->bind_runtime)
        return first ? s->seek_first(scene) : s->seek_frame(scene, frame);
    s->bind_runtime(scene, &runtime);
    return mm_scene_goto(first ? runtime.events.owner->data.firstFrame : frame, &runtime);
}

int mm_movie_scene_seek_frame(void *scene, MMI32 frame, const MMMovieSceneServices *s)
{
    return seek_scene(scene, frame, 0, s);
}

static MMI32 scene_frame(void *scene, const MMMovieSceneServices *s)
{
    MMSceneRuntimeServices runtime;
    if (!s->bind_runtime)
        return s->current_frame ? s->current_frame(scene) : 0;
    s->bind_runtime(scene, &runtime);
    return runtime.events.owner->data.currentFrame;
}

static void update_scene_sound_indicator(void *scene, const MMMovieSceneServices *s)
{
    MMSceneRuntimeServices runtime;
    if (s->bind_runtime)
    {
        s->bind_runtime(scene, &runtime);
        mm_scene_refresh_sound_indicator(&runtime);
    }
    else
        s->sound_frame(scene);
}

typedef struct MovieSceneEntry
{
    const MMMovieSceneServices *services;
    MMSceneRuntimeServices runtime;
    void *scene;
    MMI32 index;
} MovieSceneEntry;

static int prepare_scene_entry(void *context)
{
    const MovieSceneEntry *entry = context;
    const MMMovieSceneServices *s = entry->services;
    return entry->scene && (s->bind_runtime ? mm_movie_scene_start_events(entry->scene, 0, s) :
                                              s->start(entry->scene));
}

static MMI32 publish_scene_entry(void *context)
{
    MovieSceneEntry *entry = context;
    const MMMovieSceneServices *s = entry->services;
    s->state->open = entry->scene;
    s->scene_change(s->context);
    s->state->index = entry->index;
    if (!s->bind_runtime)
        return 0;
    s->bind_runtime(entry->scene, &entry->runtime);
    return entry->runtime.events.owner->data.firstFrame;
}

static int seek_scene_entry(void *context, MMI32 frame)
{
    const MovieSceneEntry *entry = context;
    const MMMovieSceneServices *s = entry->services;
    return s->bind_runtime ? mm_scene_goto(frame, &entry->runtime) : s->seek_first(entry->scene) != 0;
}

static int attempt_scene_entry(MMU32 scene, int restoring, int retrying, const MMMovieSceneAdmission *s)
{
    const MMMovieOpeningFrameResult result = s->admit(s->context, scene, restoring);
    if (result.status > 0)
    {
        if (s->commit)
            s->commit(s->context);
    }
    else if (s->discard)
        s->discard(s->context, result.seek_attempted, retrying);
    return result.status;
}

int mm_movie_scene_admit(MMU32 scene, const MMU32 *previous, const MMMovieSceneAdmission *s)
{
    const int retry = previous != NULL;
    const MMU32 prior = retry ? *previous : 0;
    int status = s->prepare ? s->prepare(s->context) : 1;
    if (status <= 0)
        return status;
    status = attempt_scene_entry(scene, 0, retry, s);
    if (status <= 0 && retry)
        attempt_scene_entry(prior, 1, 0, s);
    return status;
}

static int leave_scene_entry(void *context)
{
    const MovieSceneEntry *entry = context;
    const MMMovieSceneServices *s = entry->services;
    if (!mm_movie_scene_close(s))
        return 0;
    s->stop_loops(s->context);
    s->memory_cleanup(s->context);
    return 1;
}

static MMMovieOpeningFrameResult admit_scene_entry(void *context, MMU32 index, int restoring)
{
    MovieSceneEntry *entry = context;
    const MMMovieSceneServices *s = entry->services;
    MMMovieOpeningFrameServices opening = {NULL, prepare_scene_entry, publish_scene_entry, seek_scene_entry};
    (void)restoring;
    entry->index = (MMI32)index;
    entry->scene = read_scene(entry->index, s);
    opening.context = entry;
    return mm_movie_opening_frame(0, &opening);
}

static void commit_scene_entry(void *context)
{
    const MovieSceneEntry *entry = context;
    const MMMovieSceneServices *s = entry->services;
    update_scene_sound_indicator(entry->scene, s);
    s->invalidate(s->context);
}

static void discard_scene_entry(void *context, int seek_attempted, int retrying)
{
    const MovieSceneEntry *entry = context;
    const MMMovieSceneServices *s = entry->services;
    s->state->open = 0;
    s->state->index = -1;
    if (entry->scene)
        mm_movie_scene_close_instance(entry->scene, s);
    if (!retrying && !seek_attempted)
        s->scene_change(s->context);
}

int mm_movie_scene_switch(MMI32 index, const MMMovieSceneServices *s)
{
    const MMI32 old = s->state->index;
    const MMU32 previous = (MMU32)old;
    MovieSceneEntry entry;
    MMMovieSceneAdmission admission = {NULL, leave_scene_entry, admit_scene_entry, discard_scene_entry, commit_scene_entry};
    if (index == old)
        return 1;
    entry.services = s;
    if (index == -1)
        return leave_scene_entry(&entry);
    admission.context = &entry;
    return mm_movie_scene_admit((MMU32)index, old == -1 ? NULL : &previous, &admission) > 0;
}
int mm_movie_scene_rewind(const MMMovieSceneServices *s)
{
    return s->movie->sceneCount > 0 && mm_movie_scene_switch(0, s) &&
           s->state->open && seek_scene(s->state->open, 0, 1, s);
}

static int select_movie_scene(const void *context, MMI32 index)
{
    const MMMovieSceneServices *s = context;
    return mm_movie_scene_switch(index, s) && s->state->open ? MM_MOVIE_OK : MM_MOVIE_SCENE_NOT_FOUND;
}

static int seek_movie_scene(const void *context, MMI32 frame)
{
    const MMMovieSceneServices *s = context;
    return mm_movie_scene_seek_frame(s->state->open, frame, s) ? MM_MOVIE_OK : MM_MOVIE_BAD_FILE;
}

MMMoviePositionStage mm_movie_scene_navigate(MMI32 index, MMI32 frame, int seek, const MMMovieSceneServices *s)
{
    MMMoviePosition position;
    MMMoviePositionServices navigate = {NULL, select_movie_scene, seek_movie_scene, NULL};
    position.index = index;
    position.frame = frame;
    navigate.context = s;
    return mm_movie_seek_position(&position, seek, &navigate).stage;
}

int mm_movie_scene_set_position(MMI32 index, MMI32 frame, const MMMovieSceneServices *s)
{
    if (index < 0 || index >= s->movie->sceneCount)
        return 0;
    if (mm_movie_scene_navigate(index, frame, 1, s) != MM_MOVIE_POSITION_READY)
        return 0;
    s->invalidate(s->context);
    return 1;
}

static void discard_written_scene(const MMChunkEdit *edit, MMU32 number, const MMMovieSceneServices *s)
{
    if (mm_chunk_delete(edit, MM_SCENE_CHUNK, number) != MM_CHUNK_OK && s->archive_issue)
        s->archive_issue(s->context, MM_MOVIE_ARCHIVE_DELETE_FAILED);
}
typedef struct NewSceneBackground
{
    const MMTag *tag;
    int undoable;
} NewSceneBackground;

static MMMoviePosition current_selection(const MMMovieSceneServices *s)
{
    MMMoviePosition selection;
    selection.index = s->state->index;
    selection.frame = s->state->open ? scene_frame(s->state->open, s) : 0;
    return selection;
}

static int seek_restore_scene(const void *context, MMI32 frame)
{
    const MMMovieSceneServices *s = context;
    void *scene = s->state->open;
    if (!s->bind_runtime && (!s->current_frame || !s->seek_frame))
        return MM_MOVIE_BAD_FILE;
    if (scene_frame(scene, s) == frame)
        return MM_MOVIE_OK;
    if (seek_movie_scene(s, frame) != MM_MOVIE_OK)
        return MM_MOVIE_BAD_FILE;
    update_scene_sound_indicator(scene, s);
    s->invalidate(s->context);
    return MM_MOVIE_OK;
}

static void restore_selection(MMMoviePosition selection, const MMMovieSceneServices *s)
{
    MMMoviePositionServices restore = {NULL, select_movie_scene, seek_restore_scene, NULL};
    restore.context = s;
    mm_movie_seek_position(&selection, selection.index >= 0, &restore);
}

static int publish_scene(MMI32 index, MMU32 number, MMMoviePosition old, const NewSceneBackground *background,
                         const MMMovieSceneServices *s)
{
    MMMovieState *movie = s->movie;
    const MMChunkEdit edit = mm_movie_scene_editor(movie->resources, s);
    MMMovieArchiveSceneSplice splice;
    MMSceneEditServices background_edit;
    int status;
    status = mm_movie_archive_scene_splice_prepare(&splice, &edit, movie->movieNumber, (MMU32)movie->sceneCount,
                                                   (MMU32)index, &number);
    if (status == MM_CHUNK_OK)
        status = mm_movie_archive_scene_splice_apply(&splice, &edit);
    if (status != MM_CHUNK_OK)
    {
        mm_storage_dispose(&splice.storage);
        if (status == MM_CHUNK_NOT_FOUND && s->missing_link)
            s->missing_link(s->context);
        discard_written_scene(&edit, number, s);
        restore_selection(old, s);
        return 0;
    }
    ++movie->sceneCount;
    if (!background)
        publish_working_archive(s);
    if (!mm_movie_scene_switch(index, s))
        goto rollback;
    if (background)
    {
        s->bind_edit(s->state->open, &background_edit);
        if (!mm_scene_background_stage(background->tag, &background_edit) ||
            (background->undoable && !mm_movie_scene_record_insertion(index, background->tag, s)))
        {
            if (background->undoable)
                s->flush_sound(s->context);
            mm_movie_scene_close_open(s);
            goto rollback;
        }
        publish_working_archive(s);
    }
    mm_storage_dispose(&splice.storage);
    if (s->bind_content)
        mm_movie_scene_roll_add(s->state->open, s);
    else
        s->add_actors(s->state->open);
    mm_movie_save_mark_edit(s->save_state, 1);
    s->rollcall_changed(s->context);
    if (background)
        mm_scene_background_commit(&background_edit);
    if (!background || background->undoable)
    {
        if (s->sounds_enabled(s->context))
            s->play_sound(s->context);
        else
            s->flush_sound(s->context);
    }
    return 1;

rollback:
    status = mm_movie_archive_scene_splice_rollback(&splice, &edit);
    mm_storage_dispose(&splice.storage);
    if (status == MM_CHUNK_OK)
    {
        --movie->sceneCount;
        if (!background)
            publish_working_archive(s);
        restore_selection(old, s);
    }
    else if (s->archive_issue)
        s->archive_issue(s->context, MM_MOVIE_ARCHIVE_UNLINK_FAILED);
    return 0;
}
static int write_inserted_scene(void *scene, MMU32 *number, const MMMovieSceneServices *s)
{
    const MMMovieSaveServices *save = s->working_save;
    if (save && save->with_scene_store)
        return mm_movie_save_write_scene(scene, number, save);
    return s->write(s->context, scene, number);
}

static int insert_scene(MMI32 index, void *scene, const NewSceneBackground *background, const MMMovieSceneServices *s)
{
    MMU32 number;
    const MMMoviePosition old = current_selection(s);
    if (!prepare_working_archive(s) || !mm_movie_scene_close(s))
        return 0;
    if (!write_inserted_scene(scene, &number, s))
    {
        restore_selection(old, s);
        return 0;
    }
    s->retain(scene);
    mm_movie_scene_close_instance(scene, s);
    return publish_scene(index, number, old, background, s);
}
int mm_movie_scene_insert(MMI32 index, void *scene, const MMMovieSceneServices *s)
{
    return insert_scene(index, scene, NULL, s);
}
int mm_movie_scene_insert_snapshot(MMI32 index, const MMSceneSnapshot *snapshot, const MMMovieSceneServices *s)
{
    MMChunkEdit edit;
    MMU32 number;
    const MMMoviePosition old = current_selection(s);
    if (!snapshot->archive || !prepare_working_archive(s) ||
        !copy_scene_snapshot(snapshot, &number, s))
        return 0;
    if (mm_movie_scene_close(s))
        return publish_scene(index, number, old, NULL, s);
    edit = mm_movie_scene_editor(s->movie->resources, s);
    discard_written_scene(&edit, number, s);
    return 0;
}
static int new_scene(MMI32 index, const NewSceneBackground *background, const MMMovieSceneServices *s)
{
    int result;
    void *scene = s->owners.create_scene ? mm_scene_owner_new(s->context, &s->owners) : s->create(s->context);
    if (!scene)
        return 0;
    result = insert_scene(index, scene, background, s);
    mm_movie_scene_close_instance(scene, s);
    return result;
}
int mm_movie_scene_new(MMI32 index, const MMMovieSceneServices *s)
{
    return new_scene(index, NULL, s);
}
int mm_movie_scene_new_background(MMI32 index, const MMTag *tag, const MMMovieSceneServices *s)
{
    NewSceneBackground background;
    background.tag = tag;
    background.undoable = 1;
    return new_scene(index, &background, s);
}
int mm_movie_scene_remove(MMI32 index, const MMMovieSceneServices *s)
{
    MMChunkEdit edit;
    MMMovieArchiveSceneSplice splice;
    int status;
    const MMMoviePosition old = current_selection(s);
    MMMovieState *movie = s->movie;
    void *scene;
    if (!mm_movie_scene_temporary(s))
        return 0;
    if (old.index != index && !mm_movie_scene_switch(index, s))
    {
        restore_selection(old, s);
        return 0;
    }
    edit = mm_movie_scene_editor(movie->resources, s);
    status = mm_movie_archive_scene_splice_prepare(&splice, &edit, movie->movieNumber, (MMU32)movie->sceneCount,
                                                   (MMU32)index, NULL);
    if (status != MM_CHUNK_OK)
    {
        if (status == MM_CHUNK_NOT_FOUND && s->missing_link)
            s->missing_link(s->context);
        goto restore_scene;
    }
    if (!mm_movie_archive_preserve_scene_assets(&edit, splice.scene.number))
        goto restore_scene;
    if (mm_movie_archive_scene_splice_apply(&splice, &edit) != MM_CHUNK_OK)
    {
        if (s->archive_issue)
            s->archive_issue(s->context, MM_MOVIE_ARCHIVE_UNLINK_FAILED);
        goto restore_scene;
    }
    mm_storage_dispose(&splice.storage);
    scene = s->state->open;
    s->retain(scene);
    mm_movie_scene_close_open(s);
    if (s->bind_content)
        mm_movie_scene_roll_remove(scene, 0, s);
    else
        s->remove_actors(scene);
    s->release(scene);
    --movie->sceneCount;
    publish_working_archive(s);
    if (movie->sceneCount == 0)
        return 1;
    mm_movie_scene_switch(index < movie->sceneCount ? index : index - 1, s);
    mm_movie_save_mark_edit(s->save_state, 1);
    if (!s->state->open)
        s->switch_error(s->context);
    return 1;
restore_scene:
    mm_storage_dispose(&splice.storage);
    if (old.index != index)
        restore_selection(old, s);
    return 0;
}
/* Removal distinguishes allocation failure from a failed history commit. */
static int record_undo(MMI32 index, void *scene, const MMTag *background, const MMMovieSceneServices *s)
{
    MMMovieSceneUndoRecord *record;
    void *undo = s->new_undo(s->context, &record);
    int added;
    if (!undo)
        return -1;
    record->index = index;
    if (background)
    {
        record->operation = MM_MOVIE_INSERT_SCENE;
        record->saved.background = *background;
        if (!background->sid && background->cache)
            mm_tag_dup(background, s->undo_tags);
    }
    else
    {
        const MMSceneSnapshot empty = {0};
        record->operation = MM_MOVIE_REMOVE_SCENE;
        record->saved.snapshot = empty;
        if (!mm_scene_snapshot_save(&record->saved.snapshot, scene, &s->snapshot))
        {
            s->release_undo(undo);
            return 0;
        }
    }
    added = s->add_undo(s->context, undo);
    s->release_undo(undo);
    return added != 0;
}
int mm_movie_scene_record_insertion(MMI32 index, const MMTag *tag, const MMMovieSceneServices *s)
{
    return record_undo(index, NULL, tag, s) > 0;
}
void mm_movie_scene_undo_dispose(MMMovieSceneUndoRecord *p, const MMTagServices *tags)
{
    MMMovieSceneUndoRecord record = *p;
    p->operation = MM_MOVIE_SCENE_UNDO_EMPTY;
    if (record.operation == MM_MOVIE_REMOVE_SCENE)
        mm_scene_snapshot_dispose(&record.saved.snapshot);
    else if (record.operation == MM_MOVIE_INSERT_SCENE)
    {
        MMTag tag = record.saved.background;
        if (!tag.sid && tag.cache)
            mm_tag_close(&tag, tags);
    }
}
int mm_movie_scene_remove_undoable(MMI32 index, const MMMovieSceneServices *s)
{
    void *scene;
    int added;
    if (s->state->index == index)
    {
        scene = s->state->open;
        s->retain(scene);
    }
    else
        scene = read_scene(index, s);
    if (!scene)
        return 0;
    added = record_undo(index, scene, NULL, s);
    s->release(scene);
    if (added <= 0)
        return added < 0;
    if (!mm_movie_scene_remove(index, s))
    {
        s->clear_undo(s->context);
        return 0;
    }
    return 1;
}

typedef struct SceneCommand
{
    MMMovieSceneCommand command;
    MMI32 index, frame;
} SceneCommand;

static int scene_command_in_scope(void *context, const MMMovieSceneServices *scenes)
{
    const SceneCommand *request = context;
    const MMI32 index = request->index;
    const MMI32 count = scenes->movie->sceneCount;
    const int in_range = index >= 0 && index < count;
    switch (request->command)
    {
    case MM_MOVIE_SCENE_CMD_SWITCH:
        return (in_range || index == -1) && mm_movie_scene_switch(index, scenes);
    case MM_MOVIE_SCENE_CMD_POSITION:
        return mm_movie_scene_set_position(index, request->frame, scenes);
    case MM_MOVIE_SCENE_CMD_REWIND:
        return mm_movie_scene_rewind(scenes);
    case MM_MOVIE_SCENE_CMD_CLOSE:
        return mm_movie_scene_close(scenes);
    case MM_MOVIE_SCENE_CMD_NEW:
        return index >= 0 && index <= count && mm_movie_scene_new(index, scenes);
    case MM_MOVIE_SCENE_CMD_REMOVE:
        return in_range && mm_movie_scene_remove(index, scenes);
    case MM_MOVIE_SCENE_CMD_REMOVE_UNDOABLE:
        return in_range && mm_movie_scene_remove_undoable(index, scenes);
    }
    return 0;
}

int mm_movie_scene_command(void *movie, MMMovieSceneScope with_scenes, MMMovieSceneCommand command,
                            MMI32 index, MMI32 frame)
{
    SceneCommand request;
    request.command = command;
    request.index = index;
    request.frame = frame;
    return with_scenes(movie, scene_command_in_scope, &request);
}

typedef struct MovieSceneUndoReplay
{
    const MMMovieSceneUndoRecord *record;
    int redo;
} MovieSceneUndoReplay;

static int replay_scene_edit(void *p, const MMMovieSceneServices *scenes)
{
    const MovieSceneUndoReplay *replay = p;
    const MMMovieSceneUndoRecord *record = replay->record;
    const int kind = record->operation;
    const MMI32 index = record->index;
    const int redo = replay->redo;
    int removed;
    if (kind != MM_MOVIE_INSERT_SCENE && kind != MM_MOVIE_REMOVE_SCENE)
    {
        scenes->invalid_undo(scenes->context);
        return 0;
    }
    removed = (kind == MM_MOVIE_REMOVE_SCENE) == !!redo;
    if (removed)
    {
        if (!mm_movie_scene_remove(index, scenes))
            return 0;
    }
    else if (redo)
    {
        NewSceneBackground background;
        background.tag = &record->saved.background;
        background.undoable = 0;
        if (!new_scene(index, &background, scenes))
            return 0;
    }
    else if (!mm_movie_scene_insert_snapshot(index, &record->saved.snapshot, scenes))
        return 0;
    scenes->notify_scene_undo(scenes->context, removed);
    return 1;
}

int mm_movie_scene_undo(const MMMovieSceneUndoRecord *record, int redo, const MMMovieUndoContext *base,
                        const MMMovieUndoRuntimeServices *runtime)
{
    MovieSceneUndoReplay replay;
    void *movie = base->movie;
    int result;
    replay.record = record;
    replay.redo = redo;
    result = runtime->with_scenes(movie, replay_scene_edit, &replay);
    mm_frame_sound_queue_clear(runtime->sound_queue(movie));
    if (!result)
        mm_movie_undo_clear_history(movie, runtime);
    return result;
}
