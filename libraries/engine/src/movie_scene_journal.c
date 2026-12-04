#include "mm/movie_scene_journal.h"
#include "mm/actor_archive.h"
#include "mm/actor_animation.h"
#include "mm/movie_placement_batch.h"
#include "mm/material_resource.h"
#include "mm/movie_archive_edit.h"
#include "mm/private_archive.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

static MMArray array(MMCollectionStorage *storage, MMU32 width, MMU32 count)
{
    MMArray records = {0};
    records.storage = storage;
    records.width = width;
    records.count = count;
    records.free_count = -1;
    return records;
}

static int insert(MMArray *records, MMU32 index, const void *value)
{
    MMU32 growth = records->storage->buffers[0].capacity / 2;
    records->storage->min_grow[0] = growth < records->width * 8 ? records->width * 8 : growth;
    return mm_array_insert(records, index, value, 1) == MM_STORAGE_OK;
}

int mm_movie_scene_definitions_init(MMMovieSceneDefinitions *definitions, const MMStorageAllocator *allocator)
{
    definitions->count = 0;
    return mm_storage_init(&definitions->storage, allocator) == MM_STORAGE_OK;
}

void mm_movie_scene_definitions_dispose(MMMovieSceneDefinitions *definitions)
{
    mm_storage_dispose(&definitions->storage);
    definitions->count = 0;
}

int mm_movie_scene_definitions_copy(MMMovieSceneDefinitions *destination, const MMMovieSceneDefinitions *source)
{
    if (destination != source &&
        mm_storage_copy(&destination->storage, &source->storage, source->count * sizeof(MMPreviewLiveScene), 0) != MM_STORAGE_OK)
        return 0;
    destination->count = source->count;
    return 1;
}

const MMPreviewLiveScene *mm_movie_scene_definitions_data(const MMMovieSceneDefinitions *definitions)
{
    return (const MMPreviewLiveScene *)definitions->storage.buffers[0].data;
}

const MMPreviewLiveScene *mm_movie_scene_definitions_find(const MMMovieSceneDefinitions *definitions, MMU32 scene)
{
    const MMPreviewLiveScene *rows = mm_movie_scene_definitions_data(definitions);
    MMU32 i;
    for (i = 0; i < definitions->count; ++i)
        if (rows[i].number == scene)
            return rows + i;
    return NULL;
}

int mm_movie_scene_definitions_uses_source(const MMMovieSceneDefinitions *definitions, MMI32 source)
{
    const MMPreviewLiveScene *items = mm_movie_scene_definitions_data(definitions);
    MMU32 i;
    for (i = 0; i < definitions->count; ++i)
        if (items[i].source == source)
            return 1;
    return 0;
}

int mm_movie_scene_definitions_append(MMMovieSceneDefinitions *definitions, const MMPreviewLiveScene *input)
{
    MMArray records = array(&definitions->storage, sizeof(*input), definitions->count);
    MMPreviewLiveScene value = *input;
    if (!insert(&records, records.count, &value))
        return 0;
    definitions->count = records.count;
    return 1;
}

void mm_movie_scene_definitions_retarget(MMMovieSceneDefinitions *definitions, const MMPreviewLiveScene *input)
{
    MMPreviewLiveScene *items = (MMPreviewLiveScene *)definitions->storage.buffers[0].data;
    MMPreviewLiveScene value = *input;
    MMU32 i;
    for (i = 0; i < definitions->count; ++i)
        if (items[i].number == value.number)
            items[i] = value;
}

int mm_movie_range_journal_init(MMMovieRangeJournal *journal, const MMStorageAllocator *allocator)
{
    journal->count = 0;
    return mm_storage_init(&journal->storage, allocator) == MM_STORAGE_OK;
}

void mm_movie_range_journal_dispose(MMMovieRangeJournal *journal)
{
    mm_storage_dispose(&journal->storage);
    journal->count = 0;
}

int mm_movie_range_journal_copy(MMMovieRangeJournal *destination, const MMMovieRangeJournal *source)
{
    if (destination != source &&
        mm_storage_copy(&destination->storage, &source->storage, source->count * sizeof(MMMovieSceneRange), 0) != MM_STORAGE_OK)
        return 0;
    destination->count = source->count;
    return 1;
}

const MMMovieSceneRange *mm_movie_range_journal_data(const MMMovieRangeJournal *journal)
{
    return (const MMMovieSceneRange *)journal->storage.buffers[0].data;
}

static MMU32 range_lower(const MMMovieRangeJournal *journal, MMU32 scene)
{
    const MMMovieSceneRange *items = mm_movie_range_journal_data(journal);
    MMU32 first = 0, last = journal->count, middle;
    while (first < last)
    {
        middle = first + (last - first) / 2;
        if (items[middle].scene < scene)
            first = middle + 1;
        else
            last = middle;
    }
    return first;
}

const MMMovieSceneRange *mm_movie_range_journal_find(const MMMovieRangeJournal *journal, MMU32 scene)
{
    const MMMovieSceneRange *items = mm_movie_range_journal_data(journal);
    MMU32 position = range_lower(journal, scene);
    return position < journal->count && items[position].scene == scene ? items + position : NULL;
}

int mm_movie_range_journal_set(MMMovieRangeJournal *journal, const MMMovieSceneRange *input)
{
    MMMovieSceneRange *items = (MMMovieSceneRange *)journal->storage.buffers[0].data;
    MMMovieSceneRange value = *input;
    MMU32 position = range_lower(journal, value.scene);
    MMArray records;
    if (value.first > value.last)
        return 0;
    if (position < journal->count && items[position].scene == value.scene)
    {
        items[position] = value;
        return 1;
    }
    records = array(&journal->storage, sizeof(value), journal->count);
    if (!insert(&records, position, &value))
        return 0;
    journal->count = records.count;
    return 1;
}

static int store_ranges(const MMMovieRangeJournal *journal, const MMMovieArchiveEditor *editor,
                        const MMMovieSceneOrder *order)
{
    const MMMovieSceneRange *rows = mm_movie_range_journal_data(journal);
    MMU32 i;
    int result = MM_SCENE_ARCHIVE_EDIT_OK;
    for (i = 0; i < journal->count && result == MM_SCENE_ARCHIVE_EDIT_OK; ++i)
        if (mm_movie_scene_order_has(order, rows[i].scene))
            result = mm_scene_archive_set_range(editor, rows[i].scene, rows[i].first, rows[i].last);
    return result;
}

int mm_movie_range_journal_store(const MMMovieRangeJournal *journal, const MMMovieArchiveEditor *editor)
{
    return store_ranges(journal, editor, NULL);
}

int mm_movie_scene_ranges_store(const MMMovieSceneJournal *journal, const MMMovieArchiveEditor *editor)
{
    return store_ranges(&journal->ranges, editor, &journal->order);
}

int mm_movie_camera_journal_init(MMMovieCameraJournal *journal, const MMStorageAllocator *allocator)
{
    journal->count = 0;
    return mm_storage_init(&journal->storage, allocator) == MM_STORAGE_OK;
}

void mm_movie_camera_journal_dispose(MMMovieCameraJournal *journal)
{
    mm_storage_dispose(&journal->storage);
    journal->count = 0;
}

int mm_movie_camera_journal_copy(MMMovieCameraJournal *destination, const MMMovieCameraJournal *source)
{
    if (destination != source &&
        mm_storage_copy(&destination->storage, &source->storage, source->count * sizeof(MMMovieCameraEdit), 0) != MM_STORAGE_OK)
        return 0;
    destination->count = source->count;
    return 1;
}

const MMMovieCameraEdit *mm_movie_camera_journal_data(const MMMovieCameraJournal *journal)
{
    return (const MMMovieCameraEdit *)journal->storage.buffers[0].data;
}

static MMU32 lower(const MMMovieCameraJournal *journal, MMU32 scene, MMI32 frame)
{
    const MMMovieCameraEdit *items = mm_movie_camera_journal_data(journal);
    MMU32 first = 0, last = journal->count, middle;
    while (first < last)
    {
        middle = first + (last - first) / 2;
        if (items[middle].scene < scene || (items[middle].scene == scene && items[middle].frame < frame))
            first = middle + 1;
        else
            last = middle;
    }
    return first;
}

int mm_movie_camera_journal_set(MMMovieCameraJournal *journal, const MMMovieCameraEdit *input)
{
    MMMovieCameraEdit *items = (MMMovieCameraEdit *)journal->storage.buffers[0].data;
    MMMovieCameraEdit value = *input;
    MMArray records;
    MMU32 position = lower(journal, value.scene, value.frame);
    if (position < journal->count && items[position].scene == value.scene && items[position].frame == value.frame)
    {
        items[position].camera = value.camera;
        return 1;
    }
    records = array(&journal->storage, sizeof(value), journal->count);
    if (!insert(&records, position, &value))
        return 0;
    journal->count = records.count;
    return 1;
}

const MMMovieCameraEdit *mm_movie_camera_journal_find(const MMMovieCameraJournal *journal, MMU32 scene, MMU32 *count)
{
    const MMI32 first_frame = (-2147483647 - 1);
    MMU32 first = lower(journal, scene, first_frame);
    MMU32 end = scene == (MMU32)-1 ? journal->count : lower(journal, scene + 1, first_frame);
    *count = end - first;
    return *count ? mm_movie_camera_journal_data(journal) + first : NULL;
}

static void preview_camera(void *context, MMU32 index, MMPreviewLiveCamera *out)
{
    const MMMovieCameraEdit *items = (const MMMovieCameraEdit *)context;
    out->frame = items[index].frame;
    out->camera = items[index].camera;
}

MMPreviewLiveCameraEdits mm_movie_camera_journal_preview(const MMMovieCameraJournal *journal, MMU32 scene)
{
    MMPreviewLiveCameraEdits result;
    result.context = (void *)mm_movie_camera_journal_find(journal, scene, &result.count);
    result.get = preview_camera;
    return result;
}

static int store_cameras(const MMMovieCameraJournal *journal, const MMMovieArchiveEditor *editor,
                         const MMMovieSceneOrder *order)
{
    const MMMovieCameraEdit *rows = mm_movie_camera_journal_data(journal);
    MMU32 i;
    int result = MM_SCENE_ARCHIVE_EDIT_OK;
    for (i = 0; i < journal->count && result == MM_SCENE_ARCHIVE_EDIT_OK; ++i)
        if (mm_movie_scene_order_has(order, rows[i].scene))
            result = mm_scene_archive_set_camera(editor, rows[i].scene, rows[i].frame, rows[i].camera);
    return result;
}

int mm_movie_camera_journal_store(const MMMovieCameraJournal *journal, const MMMovieArchiveEditor *editor)
{
    return store_cameras(journal, editor, NULL);
}

int mm_movie_scene_cameras_store(const MMMovieSceneJournal *journal, const MMMovieArchiveEditor *editor)
{
    return store_cameras(&journal->cameras, editor, &journal->order);
}

typedef struct SceneUndo
{
    MMMovieSceneJournal alternate;
    MMU32 scene;
    MMU32 actor;
    int actor_edit, scene_list;
} SceneUndo;

typedef struct SceneTransaction
{
    MMMovieSceneEdits *edits;
    void *context;
    MMMovieSceneApply *apply;
} SceneTransaction;

typedef struct SceneActorTrack
{
    MMActorTrackRevision revision;
    MMU32 references;
    int with_route;
} SceneActorTrack;

static void retain_actor_track(void *value) { ++((SceneActorTrack *)value)->references; }

static void release_actor_track(void *value)
{
    SceneActorTrack *edit = value;
    if (!--edit->references)
    {
        mm_actor_track_revision_dispose(&edit->revision);
        free(edit);
    }
}

static const MMMovieEditFileServices actor_track_references = {retain_actor_track, release_actor_track};

static void retain_text_archive(void *value) { mm_private_archive_retain(value); }
static void release_text_archive(void *value) { mm_private_archive_close(value); }
static const MMMovieEditFileServices text_archive_references = {retain_text_archive, release_text_archive};

static const SceneActorTrack *find_actor_track(const MMMovieSceneJournal *journal, MMU32 scene, MMU32 actor)
{
    const MMMovieActorTrackEdit *row = mm_movie_track_journal_find(&journal->actor_tracks, scene, actor);
    return row ? row->file : NULL;
}

static SceneActorTrack *make_actor_track(MMActorTrack *track, const MMTagServices *tags,
                                        MMI32 first, MMI32 last, int with_route)
{
    SceneActorTrack *edit = malloc(sizeof(*edit));
    if (edit)
    {
        mm_actor_track_revision_take(&edit->revision, track, tags, first, last, 0);
        edit->references = 1;
        edit->with_route = with_route;
    }
    return edit;
}

static int init_scene_journal(MMMovieSceneJournal *journal, const MMStorageAllocator *allocator)
{
    return mm_movie_camera_journal_init(&journal->cameras, allocator) &&
           mm_movie_range_journal_init(&journal->ranges, allocator) &&
           mm_movie_pose_journal_init(&journal->poses, allocator) &&
           mm_movie_track_journal_init(&journal->actor_tracks, allocator, &actor_track_references) &&
           mm_movie_text_journal_init(&journal->texts, allocator, &text_archive_references) &&
           mm_movie_scene_definitions_init(&journal->added_scenes, allocator) &&
           mm_movie_scene_order_init(&journal->order, allocator) &&
           mm_movie_membership_journal_init(&journal->members, allocator, NULL);
}

static void dispose_scene_journal(MMMovieSceneJournal *journal)
{
    mm_movie_camera_journal_dispose(&journal->cameras);
    mm_movie_range_journal_dispose(&journal->ranges);
    mm_movie_pose_journal_dispose(&journal->poses);
    mm_movie_track_journal_dispose(&journal->actor_tracks);
    mm_movie_text_journal_dispose(&journal->texts);
    mm_movie_scene_definitions_dispose(&journal->added_scenes);
    mm_movie_scene_order_dispose(&journal->order);
    mm_movie_membership_journal_dispose(&journal->members);
}

static int replay_scene(void *context, void *value, int redo)
{
    SceneTransaction *transaction = context;
    SceneUndo *record = value;
    MMMovieSceneJournal *journal = &transaction->edits->journal;
    const int result = transaction->apply(transaction->context, record->scene,
                                          record->actor_edit ? &record->actor : NULL, record->scene_list,
                                          &record->alternate);
    (void)redo;
    if (result > 0)
    {
        const MMMovieSceneJournal previous = *journal;
        *journal = record->alternate;
        record->alternate = previous;
    }
    return result;
}

static int retain_scene(void *context, void *value)
{
    /* After insertion the stack owns the caller's record. */
    (void)context;
    (void)value;
    return 1;
}

static int release_scene(void *context, void *value)
{
    SceneUndo *record = value;
    (void)context;
    dispose_scene_journal(&record->alternate);
    free(record);
    return 1;
}

static int clear_scene_redo(void *context)
{
    SceneTransaction *transaction = context;
    MMDocumentUndoServices services = {0};
    services.release = release_scene;
    return mm_document_undo_clear_redo(&transaction->edits->history, &services);
}

static MMDocumentUndoServices scene_history(SceneTransaction *transaction)
{
    MMDocumentUndoServices services = {NULL, replay_scene, retain_scene, release_scene, clear_scene_redo,
                                       NULL, NULL, NULL};
    services.context = transaction;
    return services;
}

int mm_movie_scene_edits_init(MMMovieSceneEdits *edits, const MMStorageAllocator *allocator)
{
    return init_scene_journal(&edits->journal, allocator) && mm_document_undo_init(&edits->history, allocator, 0);
}

void mm_movie_scene_edits_dispose(MMMovieSceneEdits *edits)
{
    const MMDocumentUndoServices services = scene_history(NULL);
    mm_document_undo_dispose(&edits->history, &services);
    dispose_scene_journal(&edits->journal);
}

int mm_movie_scene_order_copy(MMMovieSceneOrder *destination, const MMMovieSceneOrder *source)
{
    if (destination == source)
        return 1;
    if (mm_storage_copy(&destination->storage, &source->storage, source->count * sizeof(MMMovieSceneSlot), 0) !=
        MM_STORAGE_OK)
        return 0;
    destination->count = source->count;
    destination->ready = source->ready;
    return 1;
}

static SceneUndo *stage_scene_edit(const MMMovieSceneJournal *journal, MMU32 scene)
{
    SceneUndo *record = calloc(1, sizeof(*record));
    if (!record)
        return NULL;
    record->scene = scene;
    if (init_scene_journal(&record->alternate, &journal->cameras.storage.allocator) &&
        mm_movie_camera_journal_copy(&record->alternate.cameras, &journal->cameras) &&
        mm_movie_range_journal_copy(&record->alternate.ranges, &journal->ranges) &&
        mm_movie_pose_journal_copy(&record->alternate.poses, &journal->poses) &&
        mm_movie_track_journal_copy(&record->alternate.actor_tracks, &journal->actor_tracks) &&
        mm_movie_text_journal_copy(&record->alternate.texts, &journal->texts) &&
        mm_movie_scene_definitions_copy(&record->alternate.added_scenes, &journal->added_scenes) &&
        mm_movie_scene_order_copy(&record->alternate.order, &journal->order) &&
        mm_movie_membership_journal_copy(&record->alternate.members, &journal->members))
        return record;
    release_scene(NULL, record);
    return NULL;
}

static int commit_scene_edit(MMMovieSceneEdits *edits, SceneUndo *record, void *context, MMMovieSceneApply *apply)
{
    SceneTransaction transaction = {0};
    MMDocumentUndoServices services;
    int result = -1;
    transaction.edits = edits;
    transaction.context = context;
    transaction.apply = apply;
    services = scene_history(&transaction);
    if (mm_document_undo_reserve_add(&edits->history, &services) == 1)
    {
        result = replay_scene(&transaction, record, 0);
        if (result > 0 && edits->history.maximum)
        {
            if (mm_document_undo_add(&edits->history, record, &services) == 1)
                return 1;
            replay_scene(&transaction, record, 1);
            result = -1;
        }
    }
    release_scene(NULL, record);
    return result;
}

int mm_movie_scene_edits_camera(MMMovieSceneEdits *edits, const MMMovieCameraEdit *edit, void *context,
                                MMMovieSceneApply *apply)
{
    const MMMovieCameraJournal *cameras = &edits->journal.cameras;
    const MMU32 row = lower(cameras, edit->scene, edit->frame);
    const MMMovieCameraEdit *items = mm_movie_camera_journal_data(cameras);
    SceneUndo *record;
    if (row < cameras->count && items[row].scene == edit->scene && items[row].frame == edit->frame &&
        items[row].camera == edit->camera)
        return 1;
    record = stage_scene_edit(&edits->journal, edit->scene);
    if (!record)
        return -1;
    if (!mm_movie_camera_journal_set(&record->alternate.cameras, edit))
    {
        release_scene(NULL, record);
        return -1;
    }
    return commit_scene_edit(edits, record, context, apply);
}

int mm_movie_scene_edits_range(MMMovieSceneEdits *edits, const MMMovieSceneRange *range, void *context,
                               MMMovieSceneApply *apply)
{
    const MMMovieSceneRange *previous = mm_movie_range_journal_find(&edits->journal.ranges, range->scene);
    SceneUndo *record;
    if (range->first > range->last)
        return 0;
    if (previous && previous->first == range->first && previous->last == range->last)
        return 1;
    record = stage_scene_edit(&edits->journal, range->scene);
    if (!record)
        return -1;
    if (!mm_movie_range_journal_set(&record->alternate.ranges, range))
    {
        release_scene(NULL, record);
        return -1;
    }
    return commit_scene_edit(edits, record, context, apply);
}

static int commit_actor_track(MMMovieSceneEdits *edits, MMU32 scene, MMU32 actor,
                               const MMMovieSceneRange *range, MMActorTrack *track, const MMTagServices *tags,
                               MMI32 first, MMI32 last, int with_route, void *context, MMMovieSceneApply *apply)
{
    SceneActorTrack *edit = make_actor_track(track, tags, first, last, with_route);
    SceneUndo *record;
    MMMovieActorTrackEdit row = {0};
    if (!edit)
    {
        mm_actor_track_dispose(track, tags);
        return -1;
    }
    record = stage_scene_edit(&edits->journal, scene);
    if (record)
    {
        record->actor_edit = 1;
        record->actor = actor;
        row.scene = scene;
        row.actor = actor;
        row.file = edit;
        row.with_route = with_route;
        row.last = last;
        if (mm_movie_track_journal_set(&record->alternate.actor_tracks, &row) &&
            (!range || mm_movie_range_journal_set(&record->alternate.ranges, range)))
        {
            release_actor_track(edit);
            return commit_scene_edit(edits, record, context, apply);
        }
        release_scene(NULL, record);
    }
    release_actor_track(edit);
    return -1;
}

int mm_movie_scene_edits_animate(MMMovieSceneEdits *edits, const MMMovieSceneRange *bounds, MMU32 actor,
                                 MMActorTrack *track, const MMTagServices *tags, MMI32 actor_first, MMI32 previous_actor_last,
                                 const MMActorAnimationRange *computed, void *context, MMMovieSceneApply *apply)
{
    MMMovieSceneRange range = *bounds;
    range.last = mm_actor_archive_animation_last(bounds->last, previous_actor_last,
                                                 computed->actor_last, computed->edited_last);
    return commit_actor_track(edits, bounds->scene, actor, range.last == bounds->last ? NULL : &range,
                              track, tags, actor_first, computed->actor_last, 1, context, apply);
}

int mm_movie_scene_edits_costumes(MMMovieSceneEdits *edits, MMU32 scene, MMU32 actor, MMActorTrack *track,
                                  const MMTagServices *tags, MMI32 actor_first, MMI32 actor_last,
                                  void *context, MMMovieSceneApply *apply)
{
    const SceneActorTrack *previous = find_actor_track(&edits->journal, scene, actor);
    return commit_actor_track(edits, scene, actor, NULL, track, tags, actor_first, actor_last,
                              previous && previous->with_route, context, apply);
}

const MMActorTrack *mm_movie_scene_actor_track(const MMMovieSceneJournal *journal, MMU32 scene, MMU32 actor, MMI32 *last)
{
    const SceneActorTrack *edit = find_actor_track(journal, scene, actor);
    if (!edit)
        return NULL;
    if (last)
        *last = edit->revision.last;
    return &edit->revision.track;
}

static int same_member(const MMMovieActorMembership *before, const MMMovieActorMembership *after)
{
    return before->membership == after->membership && before->actor.scene == after->actor.scene &&
           before->actor.number == after->actor.number && before->actor.actor_id == after->actor.actor_id &&
           (before->kind == MM_MOVIE_ACTOR_PASTED) == (after->kind == MM_MOVIE_ACTOR_PASTED) &&
           (before->kind != MM_MOVIE_ACTOR_PASTED || before->actor.source == after->actor.source);
}

static int same_timing_tracks(const MMMovieActorTrackJournal *before, const MMMovieActorTrackJournal *sources)
{
    const MMMovieActorTrackEdit *old_tracks = mm_movie_track_journal_data(before);
    const MMMovieActorTrackEdit *new_tracks = mm_movie_track_journal_data(sources);
    MMU32 i;
    if (before->count != sources->count)
        return 0;
    for (i = 0; i < sources->count; ++i)
        if (old_tracks[i].source != new_tracks[i].source || old_tracks[i].scene != new_tracks[i].scene ||
            old_tracks[i].actor != new_tracks[i].actor)
            return 0;
    return 1;
}

static int same_members(const MMMovieActorMembershipJournal *before, const MMMovieActorMembershipJournal *after)
{
    const MMMovieActorMembership *old_members = mm_movie_membership_journal_data(before);
    const MMMovieActorMembership *new_members = mm_movie_membership_journal_data(after);
    MMU32 i;
    if (before->count != after->count)
        return 0;
    for (i = 0; i < before->count; ++i)
        if (!same_member(old_members + i, new_members + i))
            return 0;
    return 1;
}

static const MMMovieActorMembership *next_timing_member(const MMMovieActorMembershipJournal *members,
                                                       const MMMovieActorTrackJournal *tracks, MMU32 *index)
{
    const MMMovieActorMembership *rows = mm_movie_membership_journal_data(members);
    /* Default tracks for newly placed actors have no authored sound. */
    while (*index < members->count)
    {
        const MMMovieActorMembership *row = rows + (*index)++;
        if (row->membership != MM_ACTOR_MEMBERSHIP_ADDED || row->kind == MM_MOVIE_ACTOR_PASTED ||
            mm_movie_track_journal_find(tracks, row->actor.scene, row->actor.number))
            return row;
    }
    return NULL;
}

static int same_timing_members(const MMMovieActorMembershipJournal *before, const MMMovieActorMembershipJournal *after,
                               const MMMovieActorTrackJournal *tracks)
{
    const MMMovieActorMembership *old_member, *new_member;
    MMU32 old_index = 0, new_index = 0;
    do
    {
        old_member = next_timing_member(before, tracks, &old_index);
        new_member = next_timing_member(after, tracks, &new_index);
        if (!old_member || !new_member)
            return old_member == new_member;
    } while (same_member(old_member, new_member));
    return 0;
}

static int stage_timing_tracks(const MMMovieActorTrackJournal *current, const MMMovieActorTrackJournal *sources,
                                MMMovieActorTrackJournal *staged, void *context, MMMovieReadMountedTrack *read)
{
    const MMMovieActorTrackEdit *rows = mm_movie_track_journal_data(sources);
    MMU32 i;
    for (i = 0; i < sources->count; ++i)
    {
        MMMovieActorTrackEdit row = rows[i];
        const MMMovieActorTrackEdit *old = mm_movie_track_journal_find(current, row.scene, row.actor);
        SceneActorTrack *edit;
        int stored;
        if (old && old->source == row.source)
        {
            if (!mm_movie_track_journal_set(staged, old))
                return -1;
            continue;
        }
        {
            MMActorTrack track = {0};
            const int result = read(context, &row, &track);
            if (result <= 0)
                return result;
            edit = make_actor_track(&track, NULL, 0, row.last, row.with_route);
            if (!edit)
            {
                mm_actor_track_dispose(&track, NULL);
                return -1;
            }
        }
        row.file = edit;
        stored = mm_movie_track_journal_set(staged, &row);
        release_actor_track(edit);
        if (!stored)
            return -1;
    }
    return 1;
}

int mm_movie_scene_journal_timing_actors(MMMovieSceneJournal *journal, const MMMovieActorMembershipJournal *members,
                                        const MMMovieActorTrackJournal *sources, void *context,
                                        MMMovieReadMountedTrack *read, MMMovieApplyTimingActors *apply)
{
    MMMovieActorMembershipJournal staged_members = {0};
    MMMovieActorTrackJournal staged_tracks = {0};
    const int same_tracks = same_timing_tracks(&journal->actor_tracks, sources);
    int preserve_timing;
    int status = -1;
    if (same_tracks && same_members(&journal->members, members))
    {
        status = apply ? apply(context, &journal->actor_tracks) : 1;
        return status > 0 ? 1 : status;
    }
    preserve_timing = same_tracks && same_timing_members(&journal->members, members, sources);
    if (mm_movie_membership_journal_init(&staged_members, &journal->members.storage.allocator, members->files) &&
        mm_movie_membership_journal_copy(&staged_members, members) &&
        mm_movie_track_journal_init(&staged_tracks, &journal->actor_tracks.storage.allocator, &actor_track_references))
        status = stage_timing_tracks(&journal->actor_tracks, sources, &staged_tracks, context, read);
    if (status > 0 && apply)
        status = apply(context, &staged_tracks);
    if (status > 0)
    {
        mm_movie_membership_journal_dispose(&journal->members);
        mm_movie_track_journal_dispose(&journal->actor_tracks);
        journal->members = staged_members;
        journal->actor_tracks = staged_tracks;
        return preserve_timing ? 1 : 2;
    }
    mm_movie_membership_journal_dispose(&staged_members);
    mm_movie_track_journal_dispose(&staged_tracks);
    return status;
}

MMActorMembershipChange mm_actor_membership_change(const MMActorMembership *before, const MMActorMembership *after)
{
    const int was_present = before ? !(*before & MM_ACTOR_MEMBERSHIP_REMOVED) :
                                     !(after && (*after & MM_ACTOR_MEMBERSHIP_ADDED));
    const int is_present = after ? !(*after & MM_ACTOR_MEMBERSHIP_REMOVED) :
                                  !(before && (*before & MM_ACTOR_MEMBERSHIP_ADDED));
    if (was_present == is_present)
        return MM_ACTOR_MEMBERSHIP_KEEP;
    return is_present ? MM_ACTOR_MEMBERSHIP_INSERT : MM_ACTOR_MEMBERSHIP_ERASE;
}

const MMMovieActorMembership *mm_movie_membership_journal_data(const MMMovieActorMembershipJournal *journal)
{
    return (const MMMovieActorMembership *)journal->storage.buffers[0].data;
}

const MMMovieActorMembership *mm_movie_membership_journal_find(const MMMovieActorMembershipJournal *journal, MMU32 scene, MMU32 actor)
{
    const MMMovieActorMembership *items = mm_movie_membership_journal_data(journal);
    MMU32 i;
    for (i = 0; i < journal->count; ++i)
        if (items[i].actor.scene == scene && items[i].actor.number == actor)
            return items + i;
    return NULL;
}

const MMMovieActorMembership *mm_movie_scene_member(const MMMovieSceneJournal *journal, MMU32 scene, MMU32 actor)
{
    return mm_movie_membership_journal_find(&journal->members, scene, actor);
}

static void *member_file(const MMMovieActorMembership *member)
{
    return member->kind == MM_MOVIE_ACTOR_CAPTURED ? NULL : member->draft.source.file;
}

int mm_movie_membership_journal_set(MMMovieActorMembershipJournal *journal, const MMMovieActorMembership *member)
{
    const MMMovieActorMembership *previous = mm_movie_membership_journal_find(journal, member->actor.scene, member->actor.number);
    MMArray entries = array(&journal->storage, sizeof(*member), journal->count);
    void *file = member_file(member), *old_file = NULL;
    if (file && !journal->files)
        return 0;
    if (previous)
    {
        const MMU32 index = (MMU32)(previous - mm_movie_membership_journal_data(journal));
        old_file = member_file(previous);
        if (previous->membership == MM_ACTOR_MEMBERSHIP_ADDED)
            --journal->additions;
        ((MMMovieActorMembership *)entries.storage->buffers[0].data)[index] = *member;
    }
    else if (!insert(&entries, entries.count, member))
        return 0;
    if (file)
        journal->files->retain(file);
    if (old_file)
        journal->files->release(old_file);
    journal->count = entries.count;
    if (member->membership == MM_ACTOR_MEMBERSHIP_ADDED)
        ++journal->additions;
    return 1;
}

int mm_movie_scene_edits_membership(MMMovieSceneEdits *edits, const MMMovieActorMembership *member,
                                    void *context, MMMovieSceneApply *apply)
{
    const MMMovieActorMembership *before = mm_movie_scene_member(&edits->journal, member->actor.scene,
                                                                 member->actor.number);
    SceneUndo *record;
    if (mm_actor_membership_change(before ? &before->membership : NULL, &member->membership) == MM_ACTOR_MEMBERSHIP_KEEP)
        return 0;
    record = stage_scene_edit(&edits->journal, member->actor.scene);
    if (!record)
        return -1;
    record->actor_edit = 1;
    record->actor = member->actor.number;
    if (!mm_movie_membership_journal_set(&record->alternate.members, member))
    {
        release_scene(NULL, record);
        return -1;
    }
    return commit_scene_edit(edits, record, context, apply);
}

int mm_movie_scene_edits_text(MMMovieSceneEdits *edits, const MMMovieActorTextEdit *text,
                              const MMMovieActorMembership *member, void *context, MMMovieSceneApply *apply)
{
    SceneUndo *record = stage_scene_edit(&edits->journal, text->scene);
    if (!record)
        return -1;
    record->actor_edit = 1;
    record->actor = text->actor;
    if (!mm_movie_text_journal_set(&record->alternate.texts, text) ||
        (member && !mm_movie_membership_journal_set(&record->alternate.members, member)))
    {
        release_scene(NULL, record);
        return -1;
    }
    return commit_scene_edit(edits, record, context, apply);
}

int mm_movie_scene_order_init(MMMovieSceneOrder *order, const MMStorageAllocator *allocator)
{
    order->count = 0;
    order->ready = 0;
    return mm_storage_init(&order->storage, allocator) == MM_STORAGE_OK;
}

void mm_movie_scene_order_dispose(MMMovieSceneOrder *order)
{
    mm_storage_dispose(&order->storage);
    order->count = 0;
    order->ready = 0;
}

int mm_movie_scene_order_append(MMMovieSceneOrder *order, const MMMovieSceneSlot *slot)
{
    MMArray entries = array(&order->storage, sizeof(*slot), order->count);
    if (mm_array_add(&entries, slot, NULL) != MM_STORAGE_OK)
        return 0;
    order->count = entries.count;
    return 1;
}

const MMMovieSceneSlot *mm_movie_scene_order_data(const MMMovieSceneOrder *order)
{
    return (const MMMovieSceneSlot *)order->storage.buffers[0].data;
}

int mm_movie_scene_order_at(const MMMovieSceneOrder *order, const MMMovieRangeJournal *ranges,
                            MMU32 index, MMMovieSessionScene *scene)
{
    const MMMovieSceneRange *range;
    if (index >= order->count)
        return 0;
    *scene = mm_movie_scene_order_data(order)[index].scene;
    range = mm_movie_range_journal_find(ranges, scene->number);
    if (range)
    {
        scene->first_frame = range->first;
        scene->last_frame = range->last;
    }
    return 1;
}

const MMMovieSceneOrder *mm_movie_scene_order_view(const MMMovieSceneOrder *edited, const MMMovieSceneOrder *original)
{
    return edited->ready ? edited : original;
}

MMU32 mm_movie_scene_order_index(const MMMovieSceneOrder *order, const MMMovieSceneSlot *slot)
{
    const MMMovieSceneSlot *rows = mm_movie_scene_order_data(order);
    MMU32 i;
    for (i = 0; i < order->count; ++i)
        if (rows[i].scene.number == slot->scene.number && rows[i].slot == slot->slot)
            break;
    return i;
}

int mm_movie_scene_order_has(const MMMovieSceneOrder *order, MMU32 scene)
{
    const MMMovieSceneSlot *rows;
    MMU32 i;
    if (!order || !order->ready)
        return 1;
    rows = mm_movie_scene_order_data(order);
    for (i = 0; i < order->count; ++i)
        if (rows[i].scene.number == scene)
            return 1;
    return 0;
}

const MMPreviewLiveScene *mm_movie_scene_added(const MMMovieSceneJournal *journal, MMU32 scene)
{
    return mm_movie_scene_definitions_find(&journal->added_scenes, scene);
}

int mm_movie_scene_order_insert(MMMovieSceneOrder *order, MMMovieSceneDefinitions *definitions, MMU32 before,
                                const MMPreviewLiveScene *definition)
{
    MMMovieSceneSlot slot = {0};
    MMArray entries;
    if (!order->ready || !definition || before > order->count ||
        mm_movie_scene_order_has(order, definition->number) || mm_movie_scene_definitions_find(definitions, definition->number))
        return 0;
    entries = array(&order->storage, sizeof(slot), order->count);
    if (mm_array_reserve(&entries, 1, 0) != MM_STORAGE_OK || !mm_movie_scene_definitions_append(definitions, definition))
        return -1;
    slot.scene.number = definition->number;
    slot.scene.first_frame = slot.scene.last_frame = 1;
    slot.slot = 0xffffffffUL;
    if (mm_array_insert(&entries, before, &slot, 1) != MM_STORAGE_OK)
    {
        --definitions->count;
        return -1;
    }
    order->count = entries.count;
    return 1;
}

int mm_movie_scene_edits_order(MMMovieSceneEdits *edits, const MMMovieSceneOrder *original,
                               const MMMovieSceneOrderEdit *request, void *context, MMMovieSceneApply *apply)
{
    const MMMovieSceneOrder *before = mm_movie_scene_order_view(&edits->journal.order, original);
    SceneUndo *record;
    MMMovieSceneOrder *order;
    MMArray entries;
    int status;
    if (!before->ready || request->action < MM_MOVIE_SCENE_INSERT || request->action > MM_MOVIE_SCENE_MOVE)
        return 0;
    if (request->action == MM_MOVIE_SCENE_INSERT)
    {
        if (!request->definition || request->before > before->count ||
            mm_movie_scene_order_has(before, request->definition->number) ||
            mm_movie_scene_added(&edits->journal, request->definition->number))
            return 0;
    }
    else if (request->index >= before->count ||
             (request->action == MM_MOVIE_SCENE_MOVE && request->before > before->count))
        return 0;
    if (request->action == MM_MOVIE_SCENE_MOVE &&
        (request->before == request->index || request->before == request->index + 1))
        return 1;
    record = stage_scene_edit(&edits->journal, 0);
    if (!record)
        return -1;
    record->scene_list = 1;
    order = &record->alternate.order;
    if (!order->ready && !mm_movie_scene_order_copy(order, before))
        goto failure;
    if (request->action == MM_MOVIE_SCENE_INSERT)
    {
        status = mm_movie_scene_order_insert(order, &record->alternate.added_scenes, request->before, request->definition);
        if (status <= 0)
            goto failure;
    }
    else
    {
        entries = array(&order->storage, sizeof(MMMovieSceneSlot), order->count);
        status = request->action == MM_MOVIE_SCENE_REMOVE ? mm_array_delete(&entries, request->index, 1) :
                                                          mm_array_move(&entries, request->index, request->before);
        if (status != MM_STORAGE_OK)
            goto failure;
        order->count = entries.count;
    }
    return commit_scene_edit(edits, record, context, apply);
failure:
    release_scene(NULL, record);
    return -1;
}

int mm_movie_scene_edits_replay(MMMovieSceneEdits *edits, int redo, void *context, MMMovieSceneApply *apply)
{
    SceneTransaction transaction = {0};
    MMDocumentUndoServices services;
    transaction.edits = edits;
    transaction.context = context;
    transaction.apply = apply;
    services = scene_history(&transaction);
    return mm_document_undo_replay(&edits->history, redo, &services);
}

int mm_movie_membership_journal_init(MMMovieActorMembershipJournal *journal, const MMStorageAllocator *allocator,
                                    const MMMovieEditFileServices *files)
{
    journal->count = journal->additions = 0;
    journal->files = files;
    return mm_storage_init(&journal->storage, allocator) == MM_STORAGE_OK;
}

void mm_movie_membership_journal_dispose(MMMovieActorMembershipJournal *journal)
{
    const MMMovieActorMembership *items = mm_movie_membership_journal_data(journal);
    MMU32 i;
    for (i = 0; i < journal->count; ++i)
    {
        void *file = member_file(items + i);
        if (file)
            journal->files->release(file);
    }
    mm_storage_dispose(&journal->storage);
    journal->count = journal->additions = 0;
}

int mm_movie_membership_journal_copy(MMMovieActorMembershipJournal *destination,
                                     const MMMovieActorMembershipJournal *source)
{
    MMMovieActorMembershipJournal copy, old;
    const MMMovieActorMembership *items;
    MMU32 i;
    if (destination == source)
        return 1;
    if (destination->files != source->files ||
        !mm_movie_membership_journal_init(&copy, &destination->storage.allocator, destination->files))
        return 0;
    if (mm_storage_copy(&copy.storage, &source->storage, source->count * sizeof(*items), 0) != MM_STORAGE_OK)
    {
        mm_movie_membership_journal_dispose(&copy);
        return 0;
    }
    items = mm_movie_membership_journal_data(&copy);
    for (i = 0; i < source->count; ++i)
    {
        void *file = member_file(items + i);
        if (file)
            copy.files->retain(file);
    }
    copy.count = source->count;
    copy.additions = source->additions;
    old = *destination;
    *destination = copy;
    mm_movie_membership_journal_dispose(&old);
    return 1;
}

static int add_source_actor(MMMovieActorMembershipJournal *journal, const MMPreviewLiveProp *definition,
                            const char *name, void *file, int kind, MMU32 flags)
{
    MMMovieActorMembership value = {0};
    const size_t length = strlen(name);
    if (length >= sizeof(value.draft.source.name) || mm_movie_membership_journal_find(journal, definition->scene, definition->number))
        return 0;
    value.actor = *definition;
    value.membership = MM_ACTOR_MEMBERSHIP_ADDED;
    value.kind = kind;
    value.draft.source.file = file;
    value.draft.source.browser_flags = flags;
    memcpy(value.draft.source.name, name, length + 1);
    return mm_movie_membership_journal_set(journal, &value);
}

int mm_movie_membership_journal_add_source(MMMovieActorMembershipJournal *journal, const MMPreviewLiveProp *definition,
                                           const char *name, void *file)
{
    return add_source_actor(journal, definition, name, file, MM_MOVIE_ACTOR_SOURCE, 0);
}

int mm_movie_membership_journal_add_paste(MMMovieActorMembershipJournal *journal, const MMPreviewLiveProp *definition,
                                          const char *name, MMU32 browser_flags, void *file)
{
    return file && add_source_actor(journal, definition, name, file, MM_MOVIE_ACTOR_PASTED, browser_flags);
}

int mm_movie_membership_journal_started(const MMMovieActorMembershipJournal *journal, MMU32 scene, MMI32 frame)
{
    const MMMovieActorMembership *items = mm_movie_membership_journal_data(journal);
    MMU32 i;
    for (i = 0; i < journal->count; ++i)
        if (items[i].membership == MM_ACTOR_MEMBERSHIP_ADDED &&
            items[i].actor.scene == scene && items[i].actor.first <= frame)
            return 1;
    return 0;
}

int mm_movie_prop_placement_valid(const float point[3])
{
    int i;
    for (i = 0; i < 3; ++i)
        if (!(point[i] >= -32700.0f && point[i] <= 32700.0f))
            return 0;
    return 1;
}

static void preview_scene(void *context, MMU32 index, MMPreviewLiveScene *out)
{
    const MMMovieLiveDefinitions *definitions = (const MMMovieLiveDefinitions *)context;
    *out = mm_movie_scene_definitions_data(definitions->scenes)[index];
}

static void preview_prop(void *context, MMU32 index, MMPreviewLiveProp *out)
{
    const MMMovieLiveDefinitions *definitions = (const MMMovieLiveDefinitions *)context;
    const MMMovieActorMembershipJournal *journal = definitions->members;
    const MMMovieActorMembership *items = mm_movie_membership_journal_data(journal);
    MMU32 i;
    if (journal->additions == journal->count)
    {
        *out = items[index].actor;
        return;
    }
    for (i = 0; i < journal->count; ++i)
        if (items[i].membership == MM_ACTOR_MEMBERSHIP_ADDED && index-- == 0)
        {
            *out = items[i].actor;
            return;
        }
}

MMPreviewLiveDefinitions mm_movie_definitions_preview(MMMovieLiveDefinitions *definitions)
{
    MMPreviewLiveDefinitions view;
    view.context = definitions;
    view.scene_count = definitions->scenes->count;
    view.prop_count = definitions->members->additions;
    view.scene = preview_scene;
    view.prop = preview_prop;
    return view;
}

int mm_movie_scene_archive_journal_init(MMMovieSceneArchiveJournal *journal, const MMStorageAllocator *allocator,
                                     const MMMovieEditFileServices *files)
{
    journal->count = 0;
    journal->files = files;
    return mm_storage_init(&journal->storage, allocator) == MM_STORAGE_OK;
}

const MMMovieSceneArchiveEdit *mm_movie_scene_archive_journal_data(const MMMovieSceneArchiveJournal *journal)
{
    return (const MMMovieSceneArchiveEdit *)journal->storage.buffers[0].data;
}

const MMMovieSceneArchiveEdit *mm_movie_scene_archive_journal_find(const MMMovieSceneArchiveJournal *journal, MMU32 scene)
{
    const MMMovieSceneArchiveEdit *items = mm_movie_scene_archive_journal_data(journal);
    MMU32 i;
    for (i = 0; i < journal->count; ++i)
        if (items[i].scene == scene)
            return items + i;
    return NULL;
}

void mm_movie_scene_archive_journal_dispose(MMMovieSceneArchiveJournal *journal)
{
    const MMMovieSceneArchiveEdit *items = mm_movie_scene_archive_journal_data(journal);
    MMU32 i;
    for (i = 0; i < journal->count; ++i)
        if (items[i].file)
            journal->files->release(items[i].file);
    mm_storage_dispose(&journal->storage);
    journal->count = 0;
}

int mm_movie_scene_archive_journal_copy(MMMovieSceneArchiveJournal *destination, const MMMovieSceneArchiveJournal *source)
{
    MMMovieSceneArchiveJournal copy, old;
    MMMovieSceneArchiveEdit *items;
    MMU32 i;
    if (destination == source)
        return 1;
    if (!mm_movie_scene_archive_journal_init(&copy, &destination->storage.allocator, destination->files))
        return 0;
    if (mm_storage_copy(&copy.storage, &source->storage, source->count * sizeof(*items), 0) != MM_STORAGE_OK)
    {
        mm_movie_scene_archive_journal_dispose(&copy);
        return 0;
    }
    items = (MMMovieSceneArchiveEdit *)copy.storage.buffers[0].data;
    for (i = 0; i < source->count; ++i)
        if (!copy.files)
            items[i].file = NULL;
        else if (items[i].file)
            copy.files->retain(items[i].file);
    copy.count = source->count;
    old = *destination;
    *destination = copy;
    mm_movie_scene_archive_journal_dispose(&old);
    return 1;
}

int mm_movie_scene_archive_journal_set(MMMovieSceneArchiveJournal *journal, const MMMovieSceneArchiveEdit *input)
{
    MMMovieSceneArchiveEdit value = *input;
    MMMovieSceneArchiveEdit *existing = (MMMovieSceneArchiveEdit *)mm_movie_scene_archive_journal_find(journal, value.scene);
    MMArray records = array(&journal->storage, sizeof(value), journal->count);
    if (value.file && !journal->files)
        return 0;
    if (value.file)
        journal->files->retain(value.file);
    if (existing)
    {
        void *old = existing->file;
        *existing = value;
        if (old)
            journal->files->release(old);
        return 1;
    }
    if (!insert(&records, journal->count, &value))
    {
        if (value.file)
            journal->files->release(value.file);
        return 0;
    }
    journal->count = records.count;
    return 1;
}

int mm_movie_track_journal_init(MMMovieActorTrackJournal *journal, const MMStorageAllocator *allocator,
                               const MMMovieEditFileServices *files)
{
    journal->count = 0;
    journal->files = files;
    return mm_storage_init(&journal->storage, allocator) == MM_STORAGE_OK;
}

const MMMovieActorTrackEdit *mm_movie_track_journal_data(const MMMovieActorTrackJournal *journal)
{
    return (const MMMovieActorTrackEdit *)journal->storage.buffers[0].data;
}

void mm_movie_track_journal_dispose(MMMovieActorTrackJournal *journal)
{
    const MMMovieActorTrackEdit *items = mm_movie_track_journal_data(journal);
    MMU32 i;
    for (i = 0; i < journal->count; ++i)
        if (items[i].file)
            journal->files->release(items[i].file);
    mm_storage_dispose(&journal->storage);
    journal->count = 0;
}

int mm_movie_track_journal_copy(MMMovieActorTrackJournal *destination, const MMMovieActorTrackJournal *source)
{
    MMMovieActorTrackJournal copy, old;
    const MMMovieActorTrackEdit *items;
    MMU32 i;
    if (destination == source)
        return 1;
    if (destination->files != source->files ||
        !mm_movie_track_journal_init(&copy, &destination->storage.allocator, destination->files))
        return 0;
    if (mm_storage_copy(&copy.storage, &source->storage, source->count * sizeof(*items), 0) != MM_STORAGE_OK)
    {
        mm_movie_track_journal_dispose(&copy);
        return 0;
    }
    items = mm_movie_track_journal_data(&copy);
    for (i = 0; i < source->count; ++i)
        if (items[i].file)
            copy.files->retain(items[i].file);
    copy.count = source->count;
    old = *destination;
    *destination = copy;
    mm_movie_track_journal_dispose(&old);
    return 1;
}

static MMU32 track_lower(const MMMovieActorTrackJournal *journal, MMU32 scene, MMU32 actor)
{
    const MMMovieActorTrackEdit *items = mm_movie_track_journal_data(journal);
    MMU32 first = 0, last = journal->count, middle;
    while (first < last)
    {
        middle = first + (last - first) / 2;
        if (items[middle].scene < scene || (items[middle].scene == scene && items[middle].actor < actor))
            first = middle + 1;
        else
            last = middle;
    }
    return first;
}

int mm_movie_track_journal_set(MMMovieActorTrackJournal *journal, const MMMovieActorTrackEdit *input)
{
    MMMovieActorTrackEdit *items = (MMMovieActorTrackEdit *)journal->storage.buffers[0].data;
    MMMovieActorTrackEdit value = *input;
    MMU32 position = track_lower(journal, value.scene, value.actor);
    MMArray records;
    if (value.file && !journal->files)
        return 0;
    if (position < journal->count && items[position].scene == value.scene && items[position].actor == value.actor)
    {
        void *old = items[position].file;
        if (value.file)
            journal->files->retain(value.file);
        items[position] = value;
        if (old)
            journal->files->release(old);
        return 1;
    }
    records = array(&journal->storage, sizeof(value), journal->count);
    if (!insert(&records, position, &value))
        return 0;
    if (value.file)
        journal->files->retain(value.file);
    journal->count = records.count;
    return 1;
}

const MMMovieActorTrackEdit *mm_movie_track_journal_find(const MMMovieActorTrackJournal *journal, MMU32 scene, MMU32 actor)
{
    const MMMovieActorTrackEdit *items = mm_movie_track_journal_data(journal);
    MMU32 position = track_lower(journal, scene, actor);
    return position < journal->count && items[position].scene == scene && items[position].actor == actor
        ? items + position : NULL;
}

int mm_movie_track_journal_has_scene(const MMMovieActorTrackJournal *journal, MMU32 scene)
{
    const MMMovieActorTrackEdit *items = mm_movie_track_journal_data(journal);
    MMU32 position = track_lower(journal, scene, 0);
    return position < journal->count && items[position].scene == scene;
}

int mm_movie_text_journal_init(MMMovieTextJournal *journal, const MMStorageAllocator *allocator,
                               const MMMovieEditFileServices *files)
{
    journal->count = 0;
    journal->files = files;
    return mm_storage_init(&journal->storage, allocator) == MM_STORAGE_OK;
}

const MMMovieActorTextEdit *mm_movie_text_journal_data(const MMMovieTextJournal *journal)
{
    return (const MMMovieActorTextEdit *)journal->storage.buffers[0].data;
}

void mm_movie_text_journal_dispose(MMMovieTextJournal *journal)
{
    const MMMovieActorTextEdit *items = mm_movie_text_journal_data(journal);
    MMU32 i;
    for (i = 0; i < journal->count; ++i)
        if (items[i].file)
            journal->files->release(items[i].file);
    mm_storage_dispose(&journal->storage);
    journal->count = 0;
}

int mm_movie_text_journal_copy(MMMovieTextJournal *destination, const MMMovieTextJournal *source)
{
    MMMovieTextJournal copy, old;
    const MMMovieActorTextEdit *items;
    MMU32 i;
    if (destination == source)
        return 1;
    if (destination->files != source->files ||
        !mm_movie_text_journal_init(&copy, &destination->storage.allocator, destination->files))
        return 0;
    if (mm_storage_copy(&copy.storage, &source->storage, source->count * sizeof(*items), 0) != MM_STORAGE_OK)
    {
        mm_movie_text_journal_dispose(&copy);
        return 0;
    }
    items = mm_movie_text_journal_data(&copy);
    for (i = 0; i < source->count; ++i)
        if (items[i].file)
            copy.files->retain(items[i].file);
    copy.count = source->count;
    old = *destination;
    *destination = copy;
    mm_movie_text_journal_dispose(&old);
    return 1;
}

static MMU32 text_lower(const MMMovieTextJournal *journal, MMU32 scene, MMU32 actor)
{
    const MMMovieActorTextEdit *items = mm_movie_text_journal_data(journal);
    MMU32 first = 0, last = journal->count, middle;
    while (first < last)
    {
        middle = first + (last - first) / 2;
        if (items[middle].scene < scene || (items[middle].scene == scene && items[middle].actor < actor))
            first = middle + 1;
        else
            last = middle;
    }
    return first;
}

const MMMovieActorTextEdit *mm_movie_text_journal_find(const MMMovieTextJournal *journal, MMU32 scene, MMU32 actor)
{
    const MMMovieActorTextEdit *items = mm_movie_text_journal_data(journal);
    MMU32 position = text_lower(journal, scene, actor);
    return position < journal->count && items[position].scene == scene && items[position].actor == actor
        ? items + position : NULL;
}

int mm_movie_text_journal_set(MMMovieTextJournal *journal, const MMMovieActorTextEdit *input)
{
    MMMovieActorTextEdit *items = (MMMovieActorTextEdit *)journal->storage.buffers[0].data;
    MMMovieActorTextEdit value = *input;
    MMU32 position = text_lower(journal, value.scene, value.actor);
    MMArray records;
    if ((value.file != NULL) != (journal->files != NULL))
        return 0;
    if (position < journal->count && items[position].scene == value.scene && items[position].actor == value.actor)
    {
        void *old = items[position].file;
        if (value.file)
            journal->files->retain(value.file);
        items[position] = value;
        if (old)
            journal->files->release(old);
        return 1;
    }
    records = array(&journal->storage, sizeof(value), journal->count);
    if (!insert(&records, position, &value))
        return 0;
    if (value.file)
        journal->files->retain(value.file);
    journal->count = records.count;
    return 1;
}

static int same_font(const MMMovieTextDescription *before, const MMMovieTextDescription *after)
{
    return before->font_source == after->font_source && before->font == after->font;
}

int mm_movie_text_font_change(const MMMovieTextDescription *before, const MMMovieTextDescription *after,
                              MMI32 retail_source)
{
    if (same_font(before, after))
        return MM_MOVIE_TEXT_KEEP_FONT;
    return after->font_source == retail_source ? MM_MOVIE_TEXT_RETAIL_FONT : MM_MOVIE_TEXT_UNAVAILABLE_FONT;
}

int mm_movie_text_change(const MMMovieTextDescription *before, const MMMovieTextDescription *after,
                         const MMMaterialAppearance *current, const MMMaterialAppearance *requested,
                         int preset, const MMMovieActorTextEdit *previous)
{
    int material = requested && (preset || !mm_material_appearance_equal(requested, current));
    if (!material && same_font(before, after) && before->shape == after->shape && before->bytes == after->bytes &&
        !memcmp(before->utf8, after->utf8, before->bytes))
        return 0;
    return MM_MOVIE_TEXT_CHANGED | ((material || (previous && previous->custom_material)) ? MM_MOVIE_TEXT_WRITE_MATERIAL : 0);
}

int mm_movie_pose_journal_init(MMMoviePoseJournal *journal, const MMStorageAllocator *allocator)
{
    journal->count = 0;
    return mm_storage_init(&journal->storage, allocator) == MM_STORAGE_OK;
}

void mm_movie_pose_journal_dispose(MMMoviePoseJournal *journal)
{
    mm_storage_dispose(&journal->storage);
    journal->count = 0;
}

int mm_movie_pose_journal_copy(MMMoviePoseJournal *destination, const MMMoviePoseJournal *source)
{
    if (destination != source &&
        mm_storage_copy(&destination->storage, &source->storage, source->count * sizeof(MMMovieActorPoseEdit), 0) !=
            MM_STORAGE_OK)
        return 0;
    destination->count = source->count;
    return 1;
}

const MMMovieActorPoseEdit *mm_movie_pose_journal_data(const MMMoviePoseJournal *journal)
{
    return (const MMMovieActorPoseEdit *)journal->storage.buffers[0].data;
}

static MMU32 pose_lower(const MMMoviePoseJournal *journal, MMU32 scene, MMU32 actor)
{
    const MMMovieActorPoseEdit *items = mm_movie_pose_journal_data(journal);
    MMU32 first = 0, last = journal->count, middle;
    while (first < last)
    {
        middle = first + (last - first) / 2;
        if (items[middle].scene < scene || (items[middle].scene == scene && items[middle].actor < actor))
            first = middle + 1;
        else
            last = middle;
    }
    return first;
}

static const MMMovieActorPoseEdit *pose_at(const MMMoviePoseJournal *journal, MMU32 index, MMU32 scene, MMU32 actor)
{
    const MMMovieActorPoseEdit *items = mm_movie_pose_journal_data(journal);
    return index < journal->count && items[index].scene == scene && items[index].actor == actor ? items + index : NULL;
}

const MMMovieActorPoseEdit *mm_movie_pose_journal_find(const MMMoviePoseJournal *journal, MMU32 scene, MMU32 actor)
{
    return pose_at(journal, pose_lower(journal, scene, actor), scene, actor);
}

int mm_movie_pose_journal_has_scene(const MMMoviePoseJournal *journal, MMU32 scene)
{
    const MMMovieActorPoseEdit *items = mm_movie_pose_journal_data(journal);
    MMU32 position = pose_lower(journal, scene, 0);
    return position < journal->count && items[position].scene == scene;
}

static MMMovieActorPoseEdit identity_pose(MMU32 scene, MMU32 actor)
{
    MMMovieActorPoseEdit pose = {0};
    pose.scene = scene;
    pose.actor = actor;
    pose.shape.rotation[0] = pose.shape.rotation[4] = pose.shape.rotation[8] = 1;
    pose.shape.scale[0] = pose.shape.scale[1] = pose.shape.scale[2] = 1;
    return pose;
}

static int put_pose(MMMoviePoseJournal *journal, MMU32 index, int present, const MMMovieActorPoseEdit *pose)
{
    MMArray records = array(&journal->storage, sizeof(*pose), journal->count);
    if (present)
        ((MMMovieActorPoseEdit *)journal->storage.buffers[0].data)[index] = *pose;
    else if (!insert(&records, index, pose))
        return 0;
    journal->count = records.count;
    return 1;
}

static int erase_pose(MMMoviePoseJournal *journal, MMU32 index)
{
    MMArray records = array(&journal->storage, sizeof(MMMovieActorPoseEdit), journal->count);
    if (mm_array_delete(&records, index, 1) != MM_STORAGE_OK)
        return 0;
    journal->count = records.count;
    return 1;
}

int mm_movie_pose_journal_move(MMMoviePoseJournal *journal, MMU32 scene, MMU32 actor,
                               const float delta[3], float offset[3])
{
    MMU32 index = pose_lower(journal, scene, actor);
    const MMMovieActorPoseEdit *existing = pose_at(journal, index, scene, actor);
    MMMovieActorPoseEdit pose = existing ? *existing : identity_pose(scene, actor);
    unsigned axis;
    for (axis = 0; axis < 3; ++axis)
        pose.offset[axis] += delta[axis];
    if (!pose.has_shape && pose.offset[0] == 0 && pose.offset[1] == 0 && pose.offset[2] == 0)
    {
        if (existing && !erase_pose(journal, index))
            return 0;
    }
    else if (!put_pose(journal, index, existing != NULL, &pose))
        return 0;
    memcpy(offset, pose.offset, sizeof(pose.offset));
    return 1;
}

int mm_movie_pose_journal_shape(MMMoviePoseJournal *journal, MMU32 scene, MMU32 actor, const MMPreviewActorShape *shape)
{
    MMU32 index = pose_lower(journal, scene, actor);
    const MMMovieActorPoseEdit *existing = pose_at(journal, index, scene, actor);
    MMMovieActorPoseEdit pose = existing ? *existing : identity_pose(scene, actor);
    pose.shape = *shape;
    pose.has_shape = 1;
    return put_pose(journal, index, existing != NULL, &pose);
}

int mm_movie_pose_journal_clear_shape(MMMoviePoseJournal *journal, MMU32 scene, MMU32 actor)
{
    const MMU32 index = pose_lower(journal, scene, actor);
    const MMMovieActorPoseEdit *existing = pose_at(journal, index, scene, actor);
    MMMovieActorPoseEdit pose;
    if (!existing || !existing->has_shape)
        return 1;
    if (existing->offset[0] == 0 && existing->offset[1] == 0 && existing->offset[2] == 0)
        return erase_pose(journal, index);
    pose = identity_pose(scene, actor);
    memcpy(pose.offset, existing->offset, sizeof(pose.offset));
    return put_pose(journal, index, 1, &pose);
}

int mm_movie_pose_journal_include(MMMoviePoseJournal *journal, MMU32 scene, MMU32 actor)
{
    MMU32 index = pose_lower(journal, scene, actor);
    MMMovieActorPoseEdit pose;
    if (pose_at(journal, index, scene, actor))
        return 1;
    pose = identity_pose(scene, actor);
    return put_pose(journal, index, 0, &pose);
}

int mm_movie_pose_journal_export(MMMoviePoseJournal *destination, const MMMoviePoseJournal *poses,
                                 const MMMovieTextJournal *texts, const MMMovieActorTrackJournal *tracks)
{
    const MMMovieActorTextEdit *text = texts ? mm_movie_text_journal_data(texts) : NULL;
    const MMMovieActorTrackEdit *track = mm_movie_track_journal_data(tracks);
    MMMoviePoseJournal result;
    MMU32 i;
    if (!mm_movie_pose_journal_init(&result, &destination->storage.allocator))
        return 0;
    if (!mm_movie_pose_journal_copy(&result, poses))
        goto failure;
    for (i = 0; texts && i < texts->count; ++i)
        if (!mm_movie_pose_journal_include(&result, text[i].scene, text[i].actor))
            goto failure;
    for (i = 0; i < tracks->count; ++i)
        if (!mm_movie_pose_journal_include(&result, track[i].scene, track[i].actor))
            goto failure;
    mm_movie_pose_journal_dispose(destination);
    *destination = result;
    return 1;

failure:
    mm_movie_pose_journal_dispose(&result);
    return 0;
}

static const MMPreviewActorShape identity_shape = {{1, 0, 0, 0, 1, 0, 0, 0, 1}, {1, 1, 1}};
static int same_shape(const MMPreviewActorShape *, const MMPreviewActorShape *);

int mm_movie_scene_edits_place(MMMovieSceneEdits *edits, MMU32 scene, MMU32 actor, const float delta[3],
                               const MMPreviewActorShape *shape, void *context, MMMovieSceneApply *apply)
{
    const MMMovieActorPoseEdit *before = mm_movie_pose_journal_find(&edits->journal.poses, scene, actor);
    const int moved = delta[0] != 0 || delta[1] != 0 || delta[2] != 0;
    const int shaped = shape && !same_shape(shape, before ? &before->shape : &identity_shape);
    SceneUndo *record;
    float offset[3];
    if (!moved && !shaped)
        return 1;
    record = stage_scene_edit(&edits->journal, scene);
    if (!record)
        return -1;
    record->actor_edit = 1;
    record->actor = actor;
    if ((moved && !mm_movie_pose_journal_move(&record->alternate.poses, scene, actor, delta, offset)) ||
        (shaped && !mm_movie_pose_journal_shape(&record->alternate.poses, scene, actor, shape)))
    {
        release_scene(NULL, record);
        return -1;
    }
    return commit_scene_edit(edits, record, context, apply);
}

int mm_movie_actor_pose_store(const MMMovieActorPoseEdit *row, const MMMovieArchiveEditor *editor,
                              void *context, int (*appearance)(void *, MMU32))
{
    MMActorArchivePose pose;
    pose.scene = row->scene;
    pose.actor = row->actor;
    pose.translation = row->offset;
    pose.rotation = row->shape.rotation;
    pose.scale = row->shape.scale;
    pose.context = context;
    pose.appearance = appearance;
    return mm_actor_archive_place(editor, &pose);
}

typedef struct SceneActorWrite
{
    const MMMovieArchiveEditor *editor;
    const SceneActorTrack *track;
    const MMMovieActorTextEdit *text;
    void *context;
    MMMovieSceneWriteText *write_text;
    int inserted;
} SceneActorWrite;

static int write_actor_edits(void *context, MMU32 actor)
{
    const SceneActorWrite *write = context;
    const SceneActorTrack *edit = write->track;
    if (edit && !(edit->with_route ? mm_actor_archive_install_track(write->editor, actor, &edit->revision.track,
                                                                  edit->revision.last)
                                  : mm_actor_archive_install_events(write->editor, actor, edit->revision.track.events)))
        return 0;
    return !write->text || (write->write_text && write->write_text(write->context, write->text, actor, write->inserted));
}

int mm_movie_scene_actor_edits_store(const MMMovieSceneJournal *journal, const MMMovieArchiveEditor *editor,
                                     void *context, MMMovieSceneWriteText *write_text)
{
    MMMoviePoseJournal merged;
    const MMMovieActorPoseEdit *rows;
    MMU32 i;
    int result;
    if (!mm_movie_pose_journal_init(&merged, &journal->poses.storage.allocator))
        return 0;
    result = mm_movie_pose_journal_export(&merged, &journal->poses, &journal->texts, &journal->actor_tracks);
    rows = mm_movie_pose_journal_data(&merged);
    for (i = 0; result && i < merged.count; ++i)
    {
        const MMMovieActorMembership *member = mm_movie_scene_member(journal, rows[i].scene, rows[i].actor);
        SceneActorWrite write = {0};
        if (!mm_movie_scene_order_has(&journal->order, rows[i].scene) ||
            (member && (member->membership & MM_ACTOR_MEMBERSHIP_REMOVED)))
            continue;
        write.editor = editor;
        write.track = find_actor_track(journal, rows[i].scene, rows[i].actor);
        write.text = mm_movie_text_journal_find(&journal->texts, rows[i].scene, rows[i].actor);
        write.context = context;
        write.write_text = write_text;
        write.inserted = member && member->membership == MM_ACTOR_MEMBERSHIP_ADDED;
        if (write.inserted && write.text && !write.text->custom_material && !write.track &&
            !mm_movie_pose_journal_find(&journal->poses, rows[i].scene, rows[i].actor))
            continue; /* The insertion already wrote the final template and name. */
        result = mm_movie_actor_pose_store(rows + i, editor, &write,
                                           write.track || write.text ? write_actor_edits : NULL) ==
                 MM_ACTOR_EDIT_ARCHIVE_OK;
    }
    mm_movie_pose_journal_dispose(&merged);
    return result;
}

static int replay_transform(MMU32 index, const float *offset, const MMPreviewActorShape *shape,
                            const MMMovieActorReplayServices *s)
{
    static const float zero[3] = {0, 0, 0};
    return s->offset(s->context, (MMI32)index, offset ? offset : zero) &&
           s->shape(s->context, (MMI32)index, shape ? shape : &identity_shape);
}

static MMU32 replay_actor_count(const MMPreviewLive *live)
{
    return live->status.ready ? live->actors.count : 0;
}

int mm_movie_actor_replay(const MMPreviewLive *live, const MMMovieActorEdits *edits, const MMMovieActorReplayServices *s)
{
    MMU32 index, count = replay_actor_count(live);
    for (index = 0; index < count; ++index)
    {
        const MMPreviewActor *actor = mm_preview_live_actor_view(live, index);
        const MMMovieActorTrackEdit *track;
        const MMMovieActorTextEdit *text;
        const MMMovieActorPoseEdit *pose;
        MMI32 ordinal = (MMI32)index, id;
        int has_lifetime;
        if (!actor)
            return MM_MOVIE_REPLAY_FAILED;
        id = actor->header.actor_id;
        has_lifetime = !actor->inactive;
        track = mm_movie_track_journal_find(edits->tracks, edits->scene, actor->number);
        text = mm_movie_text_journal_find(edits->texts, edits->scene, actor->number);
        pose = mm_movie_pose_journal_find(edits->poses, edits->scene, actor->number);
        if (track && !s->track(s->context, ordinal, track->source))
            return MM_MOVIE_REPLAY_FAILED;
        if (text && (!s->text(s->context, ordinal, text->source) || !s->name(s->context, id, text->name.utf8) ||
                     (text->custom_material && !s->material(s->context, ordinal, text->source))))
            return MM_MOVIE_REPLAY_FAILED;
        if (has_lifetime && !replay_transform(index, pose ? pose->offset : NULL, pose ? &pose->shape : NULL, s))
            return MM_MOVIE_REPLAY_FAILED;
    }
    return MM_MOVIE_REPLAY_OK;
}

int mm_movie_actor_replay_names(const MMPreviewLive *live, const MMMovieTextJournal *texts, void *context,
                                MMMovieActorNamePublish *publish)
{
    MMU32 index, count = replay_actor_count(live);
    for (index = 0; index < count; ++index)
    {
        const MMPreviewActor *actor = mm_preview_live_actor_view(live, index);
        const MMMovieActorTextEdit *text;
        if (!actor)
            return MM_MOVIE_REPLAY_FAILED;
        text = mm_movie_text_journal_find(texts, live->status.asset_number, actor->number);
        if (text && !publish(context, actor->header.actor_id, text->name.utf8))
            return MM_MOVIE_REPLAY_FAILED;
    }
    return MM_MOVIE_REPLAY_OK;
}

int mm_movie_actor_replay_placements(const MMPreviewLive *live, const MMMovieActorPlacement *placements,
                                     size_t size, const MMMovieActorReplayServices *s)
{
    MMU32 index, count = replay_actor_count(live);
    size_t next;
    MMI32 previous = -1;
    if (size > count || (size && !placements))
        return MM_MOVIE_REPLAY_BAD_PLACEMENTS;
    for (next = 0; next < size; ++next)
    {
        MMI32 object = placements[next].object;
        const MMPreviewActor *actor;
        if (object <= previous || (MMU32)object >= count)
            return MM_MOVIE_REPLAY_BAD_PLACEMENTS;
        actor = mm_preview_live_actor_view(live, (MMU32)object);
        if (!actor || actor->inactive)
            return MM_MOVIE_REPLAY_BAD_PLACEMENTS;
        previous = object;
    }
    next = 0;
    for (index = 0; index < count; ++index)
    {
        const MMPreviewActor *actor = mm_preview_live_actor_view(live, index);
        const MMMovieActorPlacement *entry = NULL;
        if (!actor)
            return MM_MOVIE_REPLAY_FAILED;
        if (actor->inactive)
            continue;
        if (next < size && placements[next].object == (MMI32)index)
            entry = placements + next++;
        if (!replay_transform(index, entry ? entry->offset : NULL, entry ? &entry->shape : NULL, s))
            return MM_MOVIE_REPLAY_FAILED;
    }
    return MM_MOVIE_REPLAY_OK;
}

enum { PLACEMENT_POSITION = 1, PLACEMENT_SHAPE = 2 };
typedef struct PlacementDraft
{
    MMI32 object;
    int flags;
    float position[3];
    MMPreviewActorShape shape;
} PlacementDraft;

int mm_movie_placement_init(MMMoviePlacementDrafts *drafts, const MMStorageAllocator *allocator)
{
    drafts->count = 0;
    return mm_storage_init(&drafts->storage, allocator) == MM_STORAGE_OK;
}

void mm_movie_placement_clear(MMMoviePlacementDrafts *drafts)
{
    drafts->count = 0;
}

void mm_movie_placement_dispose(MMMoviePlacementDrafts *drafts)
{
    mm_storage_dispose(&drafts->storage);
    mm_movie_placement_clear(drafts);
}

static MMU32 placement_lower(const MMMoviePlacementDrafts *drafts, MMI32 object)
{
    const PlacementDraft *entries = (const PlacementDraft *)drafts->storage.buffers[0].data;
    MMU32 first = 0, last = drafts->count, middle;
    while (first < last)
    {
        middle = first + (last - first) / 2;
        if (entries[middle].object < object)
            first = middle + 1;
        else
            last = middle;
    }
    return first;
}

static PlacementDraft *placement_at(const MMMoviePlacementDrafts *drafts, MMU32 row)
{
    return (PlacementDraft *)drafts->storage.buffers[0].data + row;
}

static PlacementDraft *placement_find(const MMMoviePlacementDrafts *drafts, MMU32 row, MMI32 object)
{
    return row < drafts->count && placement_at(drafts, row)->object == object ? placement_at(drafts, row) : NULL;
}

static PlacementDraft *placement_reserve(MMMoviePlacementDrafts *drafts, MMU32 row, MMI32 object)
{
    PlacementDraft *entry = placement_find(drafts, row, object);
    PlacementDraft blank = {0};
    MMArray records;
    if (entry)
        return entry;
    blank.object = object;
    records = array(&drafts->storage, sizeof(blank), drafts->count);
    if (!insert(&records, row, &blank))
        return NULL;
    drafts->count = records.count;
    return placement_at(drafts, row);
}

static void placement_remove(MMMoviePlacementDrafts *drafts, MMU32 row, int flag)
{
    MMArray records;
    PlacementDraft *entry = placement_at(drafts, row);
    entry->flags &= ~flag;
    if (entry->flags)
        return;
    records = array(&drafts->storage, sizeof(*entry), drafts->count);
    mm_array_delete(&records, row, 1);
    drafts->count = records.count;
}

static void difference(const float position[3], const float origin[3], float delta[3])
{
    unsigned axis;
    for (axis = 0; axis < 3; ++axis)
        delta[axis] = position[axis] - origin[axis];
}

static int near_zero(const float delta[3], float tolerance)
{
    return fabs(delta[0]) < tolerance && fabs(delta[1]) < tolerance && fabs(delta[2]) < tolerance;
}

static int same_shape(const MMPreviewActorShape *left, const MMPreviewActorShape *right)
{
    unsigned i;
    for (i = 0; i < 9; ++i)
        if (left->rotation[i] != right->rotation[i])
            return 0;
    return left->scale[0] == right->scale[0] && left->scale[1] == right->scale[1] && left->scale[2] == right->scale[2];
}

int mm_movie_placement_valid_position(const float position[3])
{
    unsigned i;
    for (i = 0; i < 3; ++i)
        if (!(position[i] >= -32700 && position[i] <= 32700))
            return 0;
    return 1;
}

int mm_movie_placement_preview_position(MMMoviePlacementDrafts *drafts, MMI32 object, const float current[3],
                                        const float requested[3], const MMMoviePlacementServices *s)
{
    MMU32 row;
    PlacementDraft *entry;
    float delta[3], after[3];
    difference(requested, current, delta);
    if (!delta[0] && !delta[1] && !delta[2])
        return MM_MOVIE_PLACEMENT_OK;
    row = placement_lower(drafts, object);
    entry = placement_reserve(drafts, row, object);
    if (!entry)
        return MM_MOVIE_PLACEMENT_MEMORY;
    if (!(entry->flags & PLACEMENT_POSITION))
        memcpy(entry->position, current, sizeof(entry->position));
    if (!s->apply_position(s->context, object, delta, 0, after))
    {
        placement_remove(drafts, row, 0);
        return MM_MOVIE_PLACEMENT_FAILED;
    }
    entry->flags |= PLACEMENT_POSITION;
    difference(after, entry->position, delta);
    if (near_zero(delta, .0001f))
        placement_remove(drafts, row, PLACEMENT_POSITION);
    s->invalidate_frame(s->context);
    return MM_MOVIE_PLACEMENT_OK;
}

int mm_movie_placement_preview_shape(MMMoviePlacementDrafts *drafts, MMI32 object, const MMPreviewActorShape *current,
                                     const MMPreviewActorShape *requested, const MMMoviePlacementServices *s)
{
    MMU32 row = placement_lower(drafts, object);
    PlacementDraft *entry = placement_reserve(drafts, row, object);
    if (!entry)
        return MM_MOVIE_PLACEMENT_MEMORY;
    if (!s->apply_shape(s->context, object, requested))
    {
        placement_remove(drafts, row, 0);
        return MM_MOVIE_PLACEMENT_FAILED;
    }
    if (!(entry->flags & PLACEMENT_SHAPE))
        entry->shape = *current;
    entry->flags |= PLACEMENT_SHAPE;
    if (same_shape(requested, &entry->shape))
        placement_remove(drafts, row, PLACEMENT_SHAPE);
    s->invalidate_frame(s->context);
    return MM_MOVIE_PLACEMENT_OK;
}

int mm_movie_placement_commit_position(MMMoviePlacementDrafts *drafts, MMI32 object, MMU32 scene, MMU32 actor,
                                       const float current[3], const float requested[3],
                                       const MMMoviePlacementServices *s)
{
    MMU32 row = placement_lower(drafts, object);
    PlacementDraft *entry = placement_find(drafts, row, object);
    int previewed = entry && (entry->flags & PLACEMENT_POSITION);
    const float *original = previewed ? entry->position : current;
    MMMoviePoseJournal *poses;
    float delta[3], offset[3];
    difference(requested, original, delta);
    if (near_zero(delta, 1e-6f))
    {
        if (previewed)
        {
            difference(original, current, delta);
            if (!s->apply_position(s->context, object, delta, 0, NULL))
                return MM_MOVIE_PLACEMENT_FAILED;
            placement_remove(drafts, row, PLACEMENT_POSITION);
            s->invalidate_frame(s->context);
        }
        return MM_MOVIE_PLACEMENT_OK;
    }
    poses = s->prepare_commit(s->context);
    if (!poses || !mm_movie_pose_journal_move(poses, scene, actor, delta, offset))
        return MM_MOVIE_PLACEMENT_MEMORY;
    if (!s->apply_position(s->context, object, offset, 1, NULL))
        return MM_MOVIE_PLACEMENT_FAILED;
    if (previewed)
        placement_remove(drafts, row, PLACEMENT_POSITION);
    s->invalidate_frame(s->context);
    s->publish_commit(s->context, 1);
    return MM_MOVIE_PLACEMENT_OK;
}

int mm_movie_placement_commit_shape(MMMoviePlacementDrafts *drafts, MMI32 object, MMU32 scene, MMU32 actor,
                                    const MMPreviewActorShape *current, const MMPreviewActorShape *requested,
                                    const MMMoviePlacementServices *s)
{
    MMU32 row = placement_lower(drafts, object);
    PlacementDraft *entry = placement_find(drafts, row, object);
    int previewed = entry && (entry->flags & PLACEMENT_SHAPE);
    const MMPreviewActorShape *original = previewed ? &entry->shape : current;
    int changed = !same_shape(requested, original);
    MMMoviePoseJournal *poses;
    if (changed)
    {
        poses = s->prepare_commit(s->context);
        if (!poses || !mm_movie_pose_journal_shape(poses, scene, actor, requested))
            return MM_MOVIE_PLACEMENT_MEMORY;
    }
    if (!s->apply_shape(s->context, object, changed ? requested : original))
        return MM_MOVIE_PLACEMENT_FAILED;
    if (previewed)
        placement_remove(drafts, row, PLACEMENT_SHAPE);
    s->invalidate_frame(s->context);
    if (changed)
        s->publish_commit(s->context, 0);
    return MM_MOVIE_PLACEMENT_OK;
}

static int placement_restore(MMMoviePlacementDrafts *drafts, int flag, const MMMoviePlacementServices *s)
{
    MMU32 row = 0;
    while (row < drafts->count)
    {
        const PlacementDraft *entry = placement_at(drafts, row);
        if (entry->flags & flag)
        {
            MMU32 count = drafts->count;
            if (flag == PLACEMENT_SHAPE)
            {
                if (!s->apply_shape(s->context, entry->object, &entry->shape))
                    return 0;
            }
            else
            {
                float position[3], delta[3];
                if (!s->read_position(s->context, entry->object, position))
                    return 0;
                difference(entry->position, position, delta);
                if (!s->apply_position(s->context, entry->object, delta, 0, NULL))
                    return 0;
            }
            placement_remove(drafts, row, flag);
            s->invalidate_frame(s->context);
            if (count != drafts->count)
                continue;
        }
        ++row;
    }
    return 1;
}

int mm_movie_placement_cancel(MMMoviePlacementDrafts *drafts, const MMMoviePlacementServices *s)
{
    return placement_restore(drafts, PLACEMENT_SHAPE, s) && placement_restore(drafts, PLACEMENT_POSITION, s);
}

int mm_movie_placement_worker(const MMMoviePlacementDrafts *drafts, MMI32 object, const float current[3],
                              const MMMovieActorPoseEdit *pose, float offset[3], int *shape)
{
    const PlacementDraft *entry = placement_find(drafts, placement_lower(drafts, object), object);
    float delta[3];
    unsigned axis;
    for (axis = 0; axis < 3; ++axis)
        offset[axis] = pose ? pose->offset[axis] : 0;
    if (entry && (entry->flags & PLACEMENT_POSITION))
    {
        difference(current, entry->position, delta);
        for (axis = 0; axis < 3; ++axis)
            offset[axis] += delta[axis];
    }
    *shape = (pose && pose->has_shape) || (entry && (entry->flags & PLACEMENT_SHAPE));
    return *shape || offset[0] || offset[1] || offset[2];
}

int mm_movie_worker_placements_init(MMMovieWorkerPlacements *batch, const MMStorageAllocator *allocator)
{
    batch->count = 0;
    return mm_storage_init(&batch->storage, allocator) == MM_STORAGE_OK;
}

void mm_movie_worker_placements_dispose(MMMovieWorkerPlacements *batch)
{
    mm_storage_dispose(&batch->storage);
    batch->count = 0;
}

const MMMovieActorPlacement *mm_movie_worker_placements_data(const MMMovieWorkerPlacements *batch)
{
    return (const MMMovieActorPlacement *)batch->storage.buffers[0].data;
}

int mm_movie_worker_placements_collect(MMMovieWorkerPlacements *batch, const MMPreviewObjectRows *objects,
                                      const MMPreviewLive *live, const MMMoviePlacementDrafts *drafts,
                                      const MMMoviePoseJournal *poses, MMU32 scene)
{
    const MMPreviewActorInfo *rows = mm_preview_object_rows_data(objects);
    MMU32 i, count = 0;
    for (i = 0; i < objects->count; ++i)
    {
        const MMMovieActorPoseEdit *pose = mm_movie_pose_journal_find(poses, scene, rows[i].number);
        MMMovieActorPlacement placement;
        float position[3];
        int shaped;
        placement.object = (MMI32)i;
        mm_preview_object_position(rows + i, position);
        if (!mm_movie_placement_worker(drafts, placement.object, position, pose, placement.offset, &shaped))
            continue;
        placement.shape = identity_shape;
        if (shaped)
        {
            const MMPreviewActor *actor = mm_preview_live_actor_view(live, i);
            if (!live->status.ready || !actor || !actor->body)
                return MM_MOVIE_PLACEMENT_FAILED;
            placement.shape = actor->shape;
        }
        batch->storage.min_grow[1] = batch->storage.buffers[1].capacity / 2;
        if (count >= (MM_STORAGE_LIMIT - 1) / sizeof(placement) ||
            mm_storage_ensure(&batch->storage, 0, (MMU32)((count + 1) * sizeof(placement)), 0) != MM_STORAGE_OK)
            return MM_MOVIE_PLACEMENT_MEMORY;
        ((MMMovieActorPlacement *)batch->storage.buffers[1].data)[count++] = placement;
    }
    if (count)
    {
        MMStorageBuffer previous = batch->storage.buffers[0];
        batch->storage.buffers[0] = batch->storage.buffers[1];
        batch->storage.buffers[1] = previous;
    }
    batch->count = count;
    return MM_MOVIE_PLACEMENT_OK;
}
