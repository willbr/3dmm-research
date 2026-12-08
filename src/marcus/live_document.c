#include "live_document.h"
#include "animation_timeline.h"
#include "movie_open.h"
#include "sound_sheet.h"
#include "mm/background_resource.h"
#include "mm/movie_scene.h"
#include "mm/movie_source_ids.h"
#include "mm/movie_undo.h"
#include "mm/native_archive_file.h"
#include "mm/preview_frame.h"
#include "mm/preview_objects.h"
#include "mm/preview_session.h"
#include "mm/scene_edit.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

MarcusSceneArchiveSource marcus_scene_archive_source(const MMMovieSceneArchiveJournal *journal,
    const MMMovieSceneDefinitions *added, MMU32 scene)
{
    MarcusSceneArchiveSource source;
    source.mounted = mm_movie_scene_archive_journal_find(journal, scene);
    source.authored = !source.mounted && !mm_movie_scene_definitions_find(added, scene);
    return source;
}

const char *marcus_scene_archive_path(const MarcusSceneArchiveSource *source, const MarcusSceneArchiveFiles *files)
{
    if (source->mounted)
        return files->path(files->context, source->mounted->file);
    return source->authored ? files->path(files->context, NULL) : "";
}

MMPrivateArchive *marcus_scene_archive_stage(const MarcusSceneArchiveSource *source, const MarcusSceneArchiveFiles *files,
    void **candidate)
{
    void *staged = NULL;
    const char *path;
    MMPrivateArchive *archive;

    path = files->stage(files->context, source->mounted ? source->mounted->file : NULL, &staged);
    if (!path || !staged)
        return NULL;
    archive = mm_native_private_archive_open_utf8(path,
        source->mounted ? MM_PRIVATE_ARCHIVE_EDIT : MM_PRIVATE_ARCHIVE_CREATE, files->profile);
    if (archive)
        *candidate = staged;
    return archive;
}

int marcus_scene_rows_init(MarcusSceneRows *rows, const MMStorageAllocator *allocator)
{
    rows->count = 0;
    return mm_storage_init(&rows->storage, allocator) == MM_STORAGE_OK;
}

void marcus_scene_rows_dispose(MarcusSceneRows *rows)
{
    mm_storage_dispose(&rows->storage);
    rows->count = 0;
}

int marcus_scene_rows_resize(MarcusSceneRows *rows, size_t count)
{
    if (count > (MM_STORAGE_LIMIT - 1) / sizeof(MarcusScene) ||
        mm_storage_ensure(&rows->storage, (MMU32)(count * sizeof(MarcusScene)), 0, 0) !=
            MM_STORAGE_OK)
        return 0;
    rows->count = count;
    return 1;
}

int marcus_scene_rows_copy(MarcusSceneRows *rows, const MarcusSceneRows *source)
{
    if (rows == source)
        return 1;
    if (!marcus_scene_rows_resize(rows, source->count))
        return 0;
    if (source->count)
        memcpy(rows->storage.buffers[0].data, source->storage.buffers[0].data, source->count * sizeof(MarcusScene));
    return 1;
}

int marcus_scene_rows_saved_thumbnail(const MarcusSceneRows *rows, const MarcusSceneRows *base, size_t index,
                                       const MMMoviePoseJournal *poses, const MMMovieActorTrackJournal *tracks,
                                       const MMMovieActorMembershipJournal *members, const MMMovieCameraJournal *cameras)
{
    const MarcusScene *scenes = (const MarcusScene *)rows->storage.buffers[0].data;
    const MarcusScene *original = (const MarcusScene *)base->storage.buffers[0].data;
    const MMMovieCameraEdit *edits;
    MMU32 scene, i, count;
    MMI32 first;
    if (index >= rows->count || index >= base->count || scenes[index].first_frame != original[index].first_frame)
        return 0;
    scene = (MMU32)scenes[index].chunk;
    first = (MMI32)scenes[index].first_frame;
    if (mm_movie_pose_journal_has_scene(poses, scene) || mm_movie_track_journal_has_scene(tracks, scene) ||
        mm_movie_membership_journal_started(members, scene, first))
        return 0;
    edits = mm_movie_camera_journal_find(cameras, scene, &count);
    for (i = 0; i < count; ++i)
        if (mm_scene_camera_frame(first, edits[i].frame) == first)
            return 0;
    return 1;
}

int marcus_scene_order_append(MMMovieSceneOrder *order, MMMovieSceneDefinitions *definitions,
                               const MMMovieSceneOrder *base, const MMPreviewLiveScene *definition)
{
    MMMovieSceneOrder initial;
    int result = -1;
    if (order->ready)
        return mm_movie_scene_order_insert(order, definitions, order->count, definition);
    if (!mm_movie_scene_order_init(&initial, &order->storage.allocator))
        return -1;
    if (!mm_movie_scene_order_copy(&initial, base))
        goto done;
    initial.ready = 1;
    result = mm_movie_scene_order_insert(&initial, definitions, initial.count, definition);
    if (result > 0)
    {
        const MMMovieSceneOrder previous = *order;
        *order = initial;
        initial = previous;
    }
done:
    mm_movie_scene_order_dispose(&initial);
    return result;
}

static int append_edit(const MarcusSceneEditRequest *request, const MarcusSceneEditDraft *draft,
                       const MMPreviewLiveScene *definition)
{
    const int result = marcus_scene_order_append(draft->order, draft->definitions, request->original, definition);
    if (result < 0)
        return MARCUS_SCENE_EDIT_MEMORY;
    return result ? MARCUS_SCENE_EDIT_OK : MARCUS_SCENE_EDIT_ORDER;
}

int marcus_scene_add_background(const MarcusSceneEditRequest *request, unsigned long background,
                                 const char *resources, const char *content, const MarcusSceneEditHost *host)
{
    const MarcusProp *preset;
    MMPreviewLiveScene definition;
    MarcusSceneEditDraft draft;
    int status;

    if (!resources || !content)
        return MARCUS_SCENE_EDIT_FAILED;
    status = marcus_asset_catalog_resolve(request->backgrounds, content, MARCUS_ASSET_BACKGROUND, background,
                                          host->catalogue, &preset);
    if (status < 0)
        return MARCUS_SCENE_EDIT_FAILED;
    if (!status)
        return MARCUS_SCENE_EDIT_BACKGROUND;
    definition.background = (MMU32)preset->chunk;
    if (!host->prepare(host->context, resources, content, 1))
        return MARCUS_SCENE_EDIT_FAILED;
    if (!mm_archive_movie_ids_peek_scene(request->ids, &definition.number))
        return MARCUS_SCENE_EDIT_ID;
    if (!host->begin(host->context, 0, &draft))
        return MARCUS_SCENE_EDIT_FAILED;
    mm_archive_movie_ids_note_scene(request->ids, definition.number);
    definition.source = *request->retail_source;
    status = append_edit(request, &draft, &definition);
    if (status != MARCUS_SCENE_EDIT_OK)
        return status;
    return host->publish(host->context, (MMI32)request->count, 1, 0, 0)
        ? MARCUS_SCENE_EDIT_OK : MARCUS_SCENE_EDIT_FAILED;
}

int marcus_scene_apply_board(const MarcusSceneEditRequest *request, const MarcusBoardWire *wire, int new_scene,
                              unsigned long camera, const char *resources, const char *content,
                              const MarcusSceneEditHost *host)
{
    MMPreviewLiveScene definition;
    MMMovieCameraEdit cut;
    MarcusSceneEditDraft draft;
    void *file;
    MMI32 selected, frame, first;
    int status;

    if (!resources || !content || !wire || !marcus_board_wire_size(wire) || camera >= (unsigned)wire->values.angle_count)
        return MARCUS_SCENE_EDIT_BOARD;
    if (new_scene)
    {
        if (!mm_archive_movie_ids_peek_scene(request->ids, &definition.number))
            return MARCUS_SCENE_EDIT_ID;
        selected = (MMI32)request->count;
        frame = first = 1;
    }
    else
    {
        selected = request->selected;
        if (selected < 0 || (size_t)selected >= request->count)
            return MARCUS_SCENE_EDIT_BOARD;
        definition.number = (MMU32)request->scenes[selected].chunk;
        if (!marcus_board_store_find(request->storyboards, definition.number))
            return MARCUS_SCENE_EDIT_BOARD;
        frame = request->frame;
        first = request->first_frame;
    }
    if (!host->prepare(host->context, resources, content, 0))
        return MARCUS_SCENE_EDIT_FAILED;
    if (!mm_movie_source_ids_take(request->sources, *request->retail_source, &definition.source))
        return MARCUS_SCENE_EDIT_SOURCE;
    if (!host->generate_board(host->context, wire, &definition.background, &file))
        return MARCUS_SCENE_EDIT_FAILED;
    if (new_scene)
        mm_archive_movie_ids_note_scene(request->ids, definition.number);
    if (!host->begin(host->context, 1, &draft))
        return MARCUS_SCENE_EDIT_FAILED;
    if (!marcus_board_store_set(draft.storyboards, definition.number, definition.source, definition.background, file, wire))
        return MARCUS_SCENE_EDIT_MEMORY;
    if (new_scene)
    {
        status = append_edit(request, &draft, &definition);
        if (status != MARCUS_SCENE_EDIT_OK)
            return status;
    }
    else
        mm_movie_scene_definitions_retarget(draft.definitions, &definition);
    cut.scene = definition.number;
    cut.frame = mm_scene_camera_key(first, frame);
    cut.camera = (MMU32)camera;
    if (!mm_movie_camera_journal_set(draft.cameras, &cut))
        return MARCUS_SCENE_EDIT_MEMORY;
    return host->publish(host->context, selected, frame, 1, 1) ? MARCUS_SCENE_EDIT_OK : MARCUS_SCENE_EDIT_FAILED;
}

int marcus_publish_scene_archive(const MMMovieSceneArchiveEdit *edit, const MarcusSceneArchiveHost *host)
{
    MMMovieSceneArchiveJournal *draft = host->begin(host->context);
    if (!draft)
        return MARCUS_SCENE_EDIT_FAILED;
    if (!mm_movie_scene_archive_journal_set(draft, edit))
        return MARCUS_SCENE_EDIT_MEMORY;
    if (!host->publish(host->context) || !host->refresh_playback(host->context))
        return MARCUS_SCENE_EDIT_FAILED;
    return MARCUS_SCENE_EDIT_OK;
}

int marcus_scene_rows_rebuild(MarcusSceneRows *rows, const MarcusSceneRows *base,
                              const MMMovieSceneOrder *original, const MMMovieSceneOrder *edited,
                              const MMMovieRangeJournal *ranges)
{
    const MMMovieSceneOrder *order = mm_movie_scene_order_view(edited, original);
    const MMMovieSceneSlot *ordered = mm_movie_scene_order_data(order);
    const MarcusScene *labels = (const MarcusScene *)base->storage.buffers[0].data;
    MarcusScene *scenes;
    MMU32 i;
    if (!marcus_scene_rows_resize(rows, order->count))
        return 0;
    scenes = (MarcusScene *)rows->storage.buffers[0].data;
    for (i = 0; i < rows->count; ++i)
    {
        MarcusScene *scene = scenes + i;
        const MMU32 label = order == original ? i : mm_movie_scene_order_index(original, ordered + i);
        MMMovieSessionScene value;
        mm_movie_scene_order_at(order, ranges, i, &value);
        memset(scene, 0, sizeof(*scene));
        if (label < base->count)
            memcpy(scene->name, labels[label].name, sizeof(scene->name));
        else
            sprintf(scene->name, "Scene %lu", (unsigned long)(i + 1));
        scene->chunk = value.number;
        scene->first_frame = value.first_frame;
        scene->last_frame = value.last_frame;
        scene->transition = value.transition;
    }
    return 1;
}

int marcus_scene_range_stage(const MMPreviewSession *session, const MMMovieSceneOrder *order,
                              const MMMovieRangeJournal *ranges, const MarcusSceneRows *scenes,
                              const MMMovieRangeEdit *edit, MarcusSceneRangeDraft *draft)
{
    const MMI32 selected = session->playback.selected;
    const MarcusScene *live = (const MarcusScene *)scenes->storage.buffers[0].data;
    MMMovieSceneRange range;
    MarcusScene *staged;
    if (selected < 0 || (size_t)selected >= scenes->count || edit->first > edit->last)
        return MM_SOUND_REFRAME_MISMATCH;

    range.scene = (MMU32)live[selected].chunk;
    range.first = edit->first;
    range.last = edit->last;
    if (!mm_movie_range_journal_copy(draft->ranges, ranges) || !mm_movie_range_journal_set(draft->ranges, &range) ||
        !marcus_scene_rows_copy(draft->scenes, scenes))
        return MM_SOUND_REFRAME_MEMORY;

    staged = (MarcusScene *)draft->scenes->storage.buffers[0].data;
    staged[selected].first_frame = range.first;
    staged[selected].last_frame = range.last;
    return mm_preview_session_stage_seek_schedule(session, order, draft->ranges, &draft->schedule);
}

void marcus_scene_range_publish(const MarcusSceneRangeView *live, const MarcusSceneRangeView *staged,
                                 MMMovieSoundSchedule *schedule, const MarcusSceneRangePublication *publication)
{
    const MarcusSceneRows scenes = *live->scenes;
    const MarcusSoundSheet sound_sheet = *live->sound_sheet;
    const MMPreviewObjectRows objects = *live->objects;
    publication->publish_ranges(publication->context);
    *live->scenes = *staged->scenes;
    *staged->scenes = scenes;
    mm_preview_session_install_seek_schedule(publication->session, schedule);
    *live->sound_sheet = *staged->sound_sheet;
    *staged->sound_sheet = sound_sheet;
    *live->objects = *staged->objects;
    *staged->objects = objects;
    marcus_animation_cache_clear(publication->animations);
    mm_graphics_movie_frames_invalidate(&publication->session->playback.presentation.frames);
    ++publication->movie->document;
    marcus_snapshot_commit(publication->undo, publication->movie, publication->undo_record);
}

int marcus_scene_range_prepare_frame(MMPreviewSession *session, MMPreviewObjectRows *objects)
{
    const int status = mm_preview_object_rows_capture(objects, &session->live);
    if (status == MM_STORAGE_OK)
        mm_preview_session_seek_playback(session);
    return status;
}

void marcus_live_document_dismiss_scene(MMPreviewSession *session, MMPreviewObjectRows *objects,
                                        MarcusSoundSheet *sound_sheet, MarcusAnimationCache *animations)
{
    session->playback.selected = -1;
    mm_graphics_movie_frames_invalidate(&session->playback.presentation.frames);
    objects->count = 0;
    if (animations)
        marcus_animation_cache_clear(animations);
    marcus_sound_sheet_clear(sound_sheet);
    mm_preview_frame_clear_asset(session, 0);
    mm_preview_session_stop_playback(session);
}

int marcus_snapshot_restore_timing(MMPreviewSession *session, const MMMovieSceneOrder *order,
                                    const MMMovieRangeJournal *ranges, MarcusAnimationCache *animations)
{
    const int status = mm_preview_session_update_seek_schedule(session, order, ranges);
    if (status == MM_SOUND_REFRAME_OK)
        marcus_animation_cache_clear(animations);
    return status;
}

MarcusSnapshotPosition marcus_snapshot_position(const MarcusMovieState *movie, const MMPreviewSession *session)
{
    MarcusSnapshotPosition position;
    position.scene = session->playback.selected;
    position.frame = position.scene < 0 ? 0 : mm_preview_frame_asset_status(session)->frame;
    position.modified = movie->modified != 0;
    return position;
}

int marcus_snapshot_matches_scene(const MMPreviewSession *session, const MarcusSceneRows *scenes, MMI32 scene)
{
    const MarcusScene *rows = (const MarcusScene *)scenes->storage.buffers[0].data;
    const MMPreviewLiveStatus *live = mm_preview_frame_asset_status(session);
    return scene == session->playback.selected && scene >= 0 && (size_t)scene < scenes->count &&
           live->scene && live->asset_number == (MMU32)rows[scene].chunk;
}

void marcus_snapshot_publish(MarcusMovieState *movie, MMPreviewSession *session, const MarcusSnapshotPosition *position)
{
    ++movie->document;
    mm_graphics_movie_frames_invalidate(&session->playback.presentation.frames);
    movie->modified = !position || position->modified;
}

typedef struct MarcusOwnedSnapshot
{
    MarcusSnapshotRecord record;
    void (*release_owners)(const void *);
} MarcusOwnedSnapshot;

static void snapshot_retain_journals(const MarcusSnapshotSource *source)
{
    marcus_storyboard_owner_retain(source->boards);
    marcus_range_owner_retain(source->ranges);
    marcus_pose_owner_retain(source->poses);
    marcus_camera_owner_retain(source->cameras);
    marcus_scene_owner_retain(source->scenes);
    marcus_membership_owner_retain(source->members);
    marcus_track_owner_retain(source->tracks);
    marcus_text_owner_retain(source->texts);
    marcus_scene_archive_owner_retain(source->sounds);
    marcus_scene_archive_owner_retain(source->captions);
}

static void snapshot_release_journals(const MarcusSnapshotSource *source)
{
    marcus_storyboard_owner_release(source->boards);
    marcus_range_owner_release(source->ranges);
    marcus_pose_owner_release(source->poses);
    marcus_camera_owner_release(source->cameras);
    marcus_scene_owner_release(source->scenes);
    marcus_membership_owner_release(source->members);
    marcus_track_owner_release(source->tracks);
    marcus_text_owner_release(source->texts);
    marcus_scene_archive_owner_release(source->sounds);
    marcus_scene_archive_owner_release(source->captions);
}

static MarcusSnapshotRecord current_snapshot(const MarcusMovieState *movie, const MMPreviewSession *session,
                                               const MarcusSnapshotActorEdit *edit, const MarcusSnapshotSource *source)
{
    MarcusSnapshotRecord record = {0};
    record.source = *source;
    record.position = marcus_snapshot_position(movie, session);
    record.has_actor_edit = edit != NULL;
    if (edit)
        record.actor_edit = *edit;
    return record;
}

MarcusSnapshotRecord *marcus_snapshot_capture(const MarcusMovieState *movie, const MMPreviewSession *session,
    const MarcusSnapshotActorEdit *edit, const MarcusSnapshotSource *source, void (*release_owners)(const void *))
{
    MarcusOwnedSnapshot *owned = malloc(sizeof(*owned));
    if (!owned)
    {
        if (release_owners)
            release_owners(source->owners);
        return NULL;
    }
    owned->record = current_snapshot(movie, session, edit, source);
    owned->release_owners = release_owners;
    snapshot_retain_journals(&owned->record.source);
    return &owned->record;
}

void marcus_snapshot_release(void *record)
{
    MarcusOwnedSnapshot *owned = record;
    if (!owned)
        return;
    if (owned->release_owners)
        owned->release_owners(owned->record.source.owners);
    snapshot_release_journals(&owned->record.source);
    free(owned);
}

void marcus_snapshot_clear(MMMovieSnapshotStack *history)
{
    mm_movie_snapshot_clear(history, marcus_snapshot_release);
}

void marcus_snapshot_commit(MMMovieSnapshotStack *history, MarcusMovieState *movie, MarcusSnapshotRecord *record)
{
    mm_movie_snapshot_put(history, record, marcus_snapshot_release);
    movie->modified = 1;
}

void marcus_camera_edit_publish(MMMovieSnapshotStack *history, MarcusMovieState *movie, MMPreviewSession *session,
                                MarcusSnapshotRecord *record)
{
    mm_graphics_movie_frames_invalidate(&session->playback.presentation.frames);
    ++movie->document;
    marcus_snapshot_commit(history, movie, record);
}

static void snapshot_describe(void *p, const void *record, MMMovieSnapshotView *out)
{
    const MarcusSnapshotServices *services = p;
    const MarcusSnapshotRecord *snapshot = record;
    const MarcusSnapshotSource *source;
    MarcusSnapshotLive live;
    if (snapshot)
    {
        source = &snapshot->source;
        out->scene = snapshot->position.scene;
        out->actor_edit = snapshot->has_actor_edit;
    }
    else
    {
        services->read_live(services->context, &live);
        source = &live.source;
        out->scene = live.session->playback.selected;
        out->actor_edit = 0;
    }
    out->file = source->file;
    out->scenes = source->scenes ? &marcus_scene_owner_read(source->scenes)->definitions : NULL;
    out->members = marcus_membership_owner_read(source->members);
    out->boards = marcus_storyboard_owner_read(source->boards);
    out->texts = marcus_text_owner_read(source->texts);
    out->costumes = marcus_track_owner_read(source->tracks);
    out->ranges = marcus_range_owner_read(source->ranges);
    out->sounds = marcus_scene_archive_owner_read(source->sounds);
    out->captions = marcus_scene_archive_owner_read(source->captions);
}

static int snapshot_matches_scene(void *p, MMI32 scene)
{
    const MarcusSnapshotServices *services = p;
    MarcusSnapshotLive live;
    services->read_live(services->context, &live);
    return marcus_snapshot_matches_scene(live.session, live.scenes, scene);
}

static int snapshot_effect(void *p, MMMovieSnapshotEffect effect, const void *record, int recovering)
{
    const MarcusSnapshotServices *services = p;
    return services->effect(services->context, effect, record, recovering);
}

static void snapshot_publish(void *p, const void *record)
{
    const MarcusSnapshotServices *services = p;
    const MarcusSnapshotRecord *snapshot = record;
    MarcusSnapshotLive live;
    services->read_live(services->context, &live);
    marcus_snapshot_publish(live.movie, live.session, snapshot ? &snapshot->position : NULL);
}

static MMMovieSnapshotServices snapshot_services(const MarcusSnapshotServices *services)
{
    MMMovieSnapshotServices shared;
    shared.context = (void *)services;
    shared.describe = snapshot_describe;
    shared.same_file = services->same_file;
    shared.matches_scene = snapshot_matches_scene;
    shared.effect = snapshot_effect;
    shared.publish = snapshot_publish;
    shared.commit_replace = NULL;
    return shared;
}

int marcus_snapshot_edit(MMMovieSnapshotStack *history, MarcusSnapshotRecord *prior, const MarcusSnapshotSource *source,
                         const MarcusSnapshotSceneEdit *scene, const MarcusSnapshotServices *services)
{
    const MMMovieSnapshotServices shared = snapshot_services(services);
    MarcusSnapshotRecord replacement = *prior;
    int result;
    replacement.source = *source;
    replacement.position.modified = 1;
    snapshot_retain_journals(&replacement.source);
    if (scene)
    {
        replacement.position.scene = scene->scene;
        replacement.position.frame = scene->frame;
        result = mm_movie_snapshot_edit_scene(history, prior, &replacement, scene->keep_framing, scene->seek_frame,
                                               marcus_snapshot_release, &shared);
    }
    else
        result = mm_movie_snapshot_edit_live(history, prior, &replacement, marcus_snapshot_release, &shared);
    snapshot_release_journals(&replacement.source);
    return result;
}

int marcus_snapshot_undo(MMMovieSnapshotStack *history, const void *owners, const MarcusSnapshotServices *services)
{
    const MMMovieSnapshotServices shared = snapshot_services(services);
    MarcusSnapshotLive live;
    MarcusSnapshotRecord prior;
    int result;
    services->read_live(services->context, &live);
    live.source.owners = owners;
    prior = current_snapshot(live.movie, live.session, NULL, &live.source);
    snapshot_retain_journals(&prior.source);
    result = mm_movie_snapshot_undo(history, &prior, marcus_snapshot_release, &shared);
    snapshot_release_journals(&prior.source);
    return result;
}

int marcus_snapshot_replay_actor(const MarcusSceneRows *scenes, MMI32 selected, const MarcusSnapshotActorEdit *edit,
                                  const MarcusSnapshotViewServices *services)
{
    const MarcusScene *rows = (const MarcusScene *)scenes->storage.buffers[0].data;
    MMU32 scene;
    if (!edit || edit->kind == MARCUS_SNAPSHOT_ACTOR_MEMBERSHIP)
        return 1;
    if (selected >= 0 && (size_t)selected >= scenes->count)
        return 0;
    scene = selected < 0 ? 0 : (MMU32)rows[selected].chunk;
    if (edit->scene_scoped && edit->scene != scene)
        return 1;
    return services->replay_actor(services->context, scene,
        edit->kind == MARCUS_SNAPSHOT_ACTOR_SCENE_TRACKS ? NULL : &edit->number,
        edit->kind == MARCUS_SNAPSHOT_ACTOR_APPEARANCE);
}

int marcus_snapshot_apply_view(const MarcusSceneRows *scenes, MMI32 selected, MMI32 scene,
                                const MarcusSnapshotActorEdit *edit, const MarcusSnapshotViewServices *services)
{
    const MarcusScene *rows = (const MarcusScene *)scenes->storage.buffers[0].data;
    if (edit)
        return marcus_snapshot_replay_actor(scenes, selected, edit, services);
    if (scene < 0 || (size_t)scene >= scenes->count)
        return 0;
    return services->range(services->context, (MMI32)rows[scene].first_frame, (MMI32)rows[scene].last_frame) &&
           services->cameras(services->context, scene);
}

int marcus_snapshot_verify(const MMPreviewSession *session, const MarcusSceneRows *scenes,
                            const MarcusSnapshotActorEdit *edit, const MarcusSnapshotViewServices *services,
                            MMPreviewObjectRows *objects, MarcusSnapshotObjectMatch *match)
{
    if (!marcus_snapshot_replay_actor(scenes, session->playback.selected, edit, services))
        return MARCUS_SNAPSHOT_VERIFY_REPLAY_FAILED;
    if (!match)
        return MARCUS_SNAPSHOT_VERIFY_OK;
    match->capture_status = mm_preview_object_rows_capture(objects, &session->live);
    if (match->capture_status != MM_STORAGE_OK)
        return MARCUS_SNAPSHOT_VERIFY_CAPTURE_FAILED;
    match->row = mm_preview_object_rows_find(objects, match->actor, 1);
    return match->row >= 0 ? MARCUS_SNAPSHOT_VERIFY_OK : MARCUS_SNAPSHOT_VERIFY_MISSING_OBJECT;
}

MarcusSnapshotEffectResult marcus_snapshot_effect(MMMovieSnapshotEffect effect, const MarcusSnapshotEffectState *live,
    const MarcusSnapshotRecord *record, const MarcusSnapshotEffectServices *services)
{
    void *context = services->context;
    int status;
    switch (effect)
    {
    case MM_MOVIE_SNAPSHOT_CANCEL:
        return services->cancel(context) ? MARCUS_SNAPSHOT_EFFECT_OK : MARCUS_SNAPSHOT_EFFECT_FAILED;
    case MM_MOVIE_SNAPSHOT_OPEN:
        return services->open(context, record->source.owners) ? MARCUS_SNAPSHOT_EFFECT_OK : MARCUS_SNAPSHOT_EFFECT_FAILED;
    case MM_MOVIE_SNAPSHOT_INSTALL:
        services->install(context, &record->source);
        return MARCUS_SNAPSHOT_EFFECT_OK;
    case MM_MOVIE_SNAPSHOT_DEFINITIONS:
        return services->definitions(context) ? MARCUS_SNAPSHOT_EFFECT_OK : MARCUS_SNAPSHOT_EFFECT_FAILED;
    case MM_MOVIE_SNAPSHOT_RANGES:
        return marcus_scene_rows_rebuild(live->scenes, live->base_scenes, live->base_order, live->edited_order, live->ranges) ?
            MARCUS_SNAPSHOT_EFFECT_OK : MARCUS_SNAPSHOT_EFFECT_MEMORY;
    case MM_MOVIE_SNAPSHOT_TIMING:
        status = marcus_snapshot_restore_timing(live->session, mm_movie_scene_order_view(live->edited_order, live->base_order),
                                                live->ranges, live->animations);
        if (status == MM_SOUND_REFRAME_MEMORY)
            return MARCUS_SNAPSHOT_EFFECT_MEMORY;
        return status == MM_SOUND_REFRAME_OK ? MARCUS_SNAPSHOT_EFFECT_OK : MARCUS_SNAPSHOT_EFFECT_FAILED;
    case MM_MOVIE_SNAPSHOT_ABANDON:
    case MM_MOVIE_SNAPSHOT_CLEAR_SCENE:
        marcus_live_document_dismiss_scene(live->session, live->objects, live->sound_sheet, NULL);
        return MARCUS_SNAPSHOT_EFFECT_OK;
    case MM_MOVIE_SNAPSHOT_SELECT:
    case MM_MOVIE_SNAPSHOT_SELECT_RESET_FRAMING:
        return services->select(context, record->position.scene, effect == MM_MOVIE_SNAPSHOT_SELECT) ?
            MARCUS_SNAPSHOT_EFFECT_OK : MARCUS_SNAPSHOT_EFFECT_FAILED;
    case MM_MOVIE_SNAPSHOT_APPLY_VIEW:
        return marcus_snapshot_apply_view(live->scenes, live->session->playback.selected, record->position.scene,
                                          record->has_actor_edit ? &record->actor_edit : NULL, &services->view) ?
            MARCUS_SNAPSHOT_EFFECT_OK : MARCUS_SNAPSHOT_EFFECT_FAILED;
    case MM_MOVIE_SNAPSHOT_SOUNDS:
        return services->sounds(context, record->position.scene) ? MARCUS_SNAPSHOT_EFFECT_OK : MARCUS_SNAPSHOT_EFFECT_FAILED;
    case MM_MOVIE_SNAPSHOT_SEEK:
        return services->seek(context, record->position.frame) ? MARCUS_SNAPSHOT_EFFECT_OK : MARCUS_SNAPSHOT_EFFECT_FAILED;
    case MM_MOVIE_SNAPSHOT_VERIFY:
        status = marcus_snapshot_verify(live->session, live->scenes, record->has_actor_edit ? &record->actor_edit : NULL,
                                       &services->view, live->objects, live->match);
        switch (status)
        {
        case MARCUS_SNAPSHOT_VERIFY_OK: return MARCUS_SNAPSHOT_EFFECT_OK;
        case MARCUS_SNAPSHOT_VERIFY_CAPTURE_FAILED: return MARCUS_SNAPSHOT_EFFECT_CAPTURE_FAILED;
        case MARCUS_SNAPSHOT_VERIFY_MISSING_OBJECT: return MARCUS_SNAPSHOT_EFFECT_MISSING_OBJECT;
        }
        break;
    }
    return MARCUS_SNAPSHOT_EFFECT_FAILED;
}

int marcus_live_document_mount_boards(const MarcusBoardStore *store, const MarcusLiveDocumentServices *s)
{
    const MarcusStoredBoard *boards = marcus_board_store_data(store);
    MMU32 i;
    for (i = 0; i < store->count; ++i)
        if (boards[i].source && !s->mount(s->context, boards[i].source, marcus_stored_board_file(boards + i)))
            return 0;
    return 1;
}

static int mount_scene_archives(const MMMovieSceneArchiveJournal *journal, const MarcusLiveDocumentServices *s)
{
    const MMMovieSceneArchiveEdit *edits;
    MMU32 i;
    if (!journal)
        return 1;
    edits = mm_movie_scene_archive_journal_data(journal);
    for (i = 0; i < journal->count; ++i)
        if (!s->mount(s->context, edits[i].source, edits[i].file))
            return 0;
    return 1;
}

static int mount_edit_sources(const MarcusLiveDocument *doc, const MarcusLiveDocumentServices *s)
{
    const MMMovieActorMembership *actors = mm_movie_membership_journal_data(doc->definitions.members);
    const MMMovieActorTextEdit *texts = mm_movie_text_journal_data(doc->texts);
    const MMMovieActorTrackEdit *tracks = mm_movie_track_journal_data(doc->tracks);
    MMU32 i;
    if (!s->resources(s->context))
        return 0;
    if ((doc->definitions.members->additions ||
         mm_movie_scene_definitions_uses_source(doc->definitions.scenes, doc->retail_source)) &&
        !s->retail(s->context))
        return 0;
    if (!marcus_live_document_mount_boards(doc->boards, s))
        return 0;
    for (i = 0; i < doc->definitions.members->count; ++i)
        if (actors[i].membership == MM_ACTOR_MEMBERSHIP_ADDED && actors[i].kind != MM_MOVIE_ACTOR_CAPTURED &&
            actors[i].draft.source.file && !s->mount(s->context, actors[i].actor.source, actors[i].draft.source.file))
            return 0;
    for (i = 0; i < doc->texts->count; ++i)
        if (!s->mount(s->context, texts[i].source, texts[i].file))
            return 0;
    for (i = 0; i < doc->tracks->count; ++i)
        if (!s->mount(s->context, tracks[i].source, tracks[i].file))
            return 0;
    return mount_scene_archives(doc->sounds, s) && mount_scene_archives(doc->captions, s);
}

typedef struct MarcusTextNameReplay
{
    MarcusActorNames *names;
    int memory;
} MarcusTextNameReplay;

static int publish_text_actor_name(void *context, MMI32 actor, const char *name)
{
    MarcusTextNameReplay *replay = context;
    replay->memory = !marcus_actor_names_set(replay->names, actor, name, strlen(name));
    return !replay->memory;
}

static int publish_live_text_names(const MMPreviewLive *live, const MMMovieTextJournal *texts, MarcusActorNames *names)
{
    MarcusTextNameReplay replay;
    int result;
    replay.names = names;
    replay.memory = 0;
    result = mm_movie_actor_replay_names(live, texts, &replay, publish_text_actor_name);
    if (replay.memory)
        return MARCUS_LIVE_DOCUMENT_MEMORY;
    return result == MM_MOVIE_REPLAY_OK ? MARCUS_LIVE_DOCUMENT_OK : MARCUS_LIVE_DOCUMENT_FAILED;
}

void marcus_live_document_install_preview(MMPreviewSession *session, const MarcusLiveDocument *doc,
                                          const MMMovieSceneJournal *journal, int *selection,
                                          const MMPreviewFrameActorDiagnostics *diagnostics,
                                          MarcusLiveDocumentInstallStatus *status)
{
    MMI32 updated = *selection;
    status->sounds = status->captions = 0;
    status->actors = mm_preview_frame_apply_actor_membership(session, journal, doc->tracks, &updated, diagnostics);
    if (status->actors <= 0)
        return;
    *selection = updated;
    status->sounds = mm_preview_session_scene_sounds(session, doc->sounds);
    if (status->sounds > 0)
        status->captions = mm_preview_session_scene_captions(session, doc->captions);
}

int marcus_live_document_select_scene(const MarcusLiveSceneSelection *selection, MMI32 index, int keep_framing,
                                       MMPreviewAdmission *diagnostic, int *name_status)
{
    const MMMovieSceneJournal *journal = selection->journal;
    const MarcusStoredBoard *board;
    MMTag background = {0};
    MMU32 scene;
    int status;
    *name_status = MARCUS_LIVE_DOCUMENT_FAILED;
    if (index < 0 || (MMU32)index >= journal->order.count)
    {
        if (diagnostic)
            memset(diagnostic, 0, sizeof(*diagnostic));
        return MM_PREVIEW_ADMIT_SCENE_HEADER;
    }
    scene = mm_movie_scene_order_data(&journal->order)[index].scene.number;
    board = marcus_board_store_find(selection->boards, scene);
    if (board)
    {
        background.sid = board->source;
        background.type = MM_BACKGROUND;
        background.number = board->background;
    }
    status = mm_preview_frame_admit_document_scene(selection->session, scene, keep_framing, journal,
                                                   board ? &background : NULL, selection->presentation, diagnostic);
    if (status == MM_PREVIEW_ADMIT_OK)
        *name_status = publish_live_text_names(&selection->session->live, &journal->texts, selection->names);
    return status;
}

int marcus_live_document_apply(const MarcusLiveDocument *doc, const MarcusLiveDocumentServices *s, MMPreviewSession *session,
                               MarcusSceneRows *scenes, const MarcusSceneRows *base, const MMMovieSceneOrder *original,
                               MarcusActorNames *names, const MarcusActorNames *base_names)
{
    const MMMovieActorMembershipJournal *members = doc->definitions.members;
    const MMMovieActorMembership *actors = mm_movie_membership_journal_data(members);
    const size_t cached = mm_movie_sound_schedule_size(mm_preview_session_seek_schedule(session));
    MarcusLiveDocumentInstallStatus installed = {0};
    MMU32 i;
    MMI32 selected;
    MarcusActorNames staged;
    const MarcusScene *rows;
    int presentation_changed;
    int status = MARCUS_LIVE_DOCUMENT_MEMORY;
    if (!mount_edit_sources(doc, s) || !s->install(s->context, doc, &installed))
        return MARCUS_LIVE_DOCUMENT_FAILED;
    if (!marcus_actor_names_init(&staged, &names->storage.allocator))
        return MARCUS_LIVE_DOCUMENT_MEMORY;
    if (!marcus_actor_names_copy(&staged, base_names))
        goto done;
    for (i = 0; i < members->count; ++i)
        if (actors[i].membership == MM_ACTOR_MEMBERSHIP_ADDED && actors[i].kind != MM_MOVIE_ACTOR_CAPTURED &&
            !marcus_actor_names_set(&staged, actors[i].actor.actor_id, actors[i].draft.source.name,
                                    strlen(actors[i].draft.source.name)))
            goto done;
    status = publish_live_text_names(&session->live, doc->texts, &staged);
    if (status != MARCUS_LIVE_DOCUMENT_OK)
        goto done;
    if (!marcus_scene_rows_rebuild(scenes, base, original, doc->order, doc->ranges))
    {
        status = MARCUS_LIVE_DOCUMENT_MEMORY;
        goto done;
    }
    marcus_actor_names_swap(names, &staged);
done:
    marcus_actor_names_dispose(&staged);
    if (status != MARCUS_LIVE_DOCUMENT_OK)
        return status;

    status = mm_preview_session_update_seek_schedule(session, mm_movie_scene_order_view(doc->order, original), doc->ranges);
    if (status == MM_SOUND_REFRAME_MEMORY)
        return MARCUS_LIVE_DOCUMENT_MEMORY;
    if (status != MM_SOUND_REFRAME_OK)
        return MARCUS_LIVE_DOCUMENT_FAILED;

    presentation_changed = installed.sounds == 2 || installed.captions == 2;
    if (installed.actors == 2 || presentation_changed)
        s->reset_timing(s->context);

    selected = session->playback.selected;
    rows = (const MarcusScene *)scenes->storage.buffers[0].data;
    if (selected >= 0 && (size_t)selected < scenes->count &&
        (presentation_changed || (size_t)selected < cached) &&
        session->live.status.asset_number == (MMU32)rows[selected].chunk &&
        mm_movie_sound_schedule_size(mm_preview_session_seek_schedule(session)) <= (size_t)selected &&
        !s->reload_sound_sheet(s->context, selected))
        return MARCUS_LIVE_DOCUMENT_FAILED;
    return MARCUS_LIVE_DOCUMENT_OK;
}
