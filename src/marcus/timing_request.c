#include "timing_request.h"
#include "preview_mounts.h"
#include "storyboard_store.h"
#include <SDL3/SDL.h>
#include <float.h>
#include <stdlib.h>
#include <string.h>

/* MTR4 carries timing inputs, while MSP1 includes the corresponding drawing
 * inputs. Both formats use little-endian fields and borrow immutable archives
 * via their mounted source IDs. No pointer values cross the process boundary. */
#define TIMING_REQUEST_LIMIT (64UL * 1024 * 1024)

void marcus_timing_request_init(MarcusTimingRequest *request, const MarcusWorkerScene *scene,
                                 const MarcusPreviewMountSnapshot *mounts)
{
    request->order = mm_movie_scene_order_view(scene->edited_order, scene->base_order);
    request->ranges = scene->ranges;
    request->added = scene->added;
    request->members = scene->members;
    request->tracks = scene->tracks;
    request->sounds = scene->sounds;
    request->captions = scene->captions;
    request->mounts = mounts->mounts;
    request->mount_count = mounts->count;
    request->preview = NULL;
}

static int write_mount(SDL_IOStream *file, const MarcusTimingMount *mount)
{
    const size_t bytes = strlen(mount->path);
    return bytes && bytes < TIMING_REQUEST_LIMIT && SDL_WriteS32LE(file, mount->source) &&
           SDL_WriteU32LE(file, (Uint32)bytes) && SDL_WriteIO(file, mount->path, bytes) == bytes;
}

static int write_archives(SDL_IOStream *file, const MMMovieSceneArchiveJournal *journal)
{
    const MMMovieSceneArchiveEdit *rows = mm_movie_scene_archive_journal_data(journal);
    MMU32 i;
    for (i = 0; i < journal->count; ++i)
        if (!SDL_WriteU32LE(file, rows[i].scene) || !SDL_WriteU32LE(file, rows[i].chunk) ||
            !SDL_WriteS32LE(file, rows[i].source))
            return 0;
    return 1;
}

static int write_floats(SDL_IOStream *file, const float *values, size_t count)
{
    Uint32 bits;
    size_t i;
    for (i = 0; i < count; ++i)
    {
        memcpy(&bits, values + i, sizeof(bits));
        if (!SDL_WriteU32LE(file, bits))
            return 0;
    }
    return 1;
}

static int write_scene(SDL_IOStream *file, const MarcusTimingRequest *request, MMU32 index)
{
    const MMMovieSceneSlot *slot = mm_movie_scene_order_data(request->order) + index;
    const MMPreviewLiveScene *added = mm_movie_scene_definitions_find(request->added, slot->scene.number);
    MMMovieSessionScene scene;
    if (!mm_movie_scene_order_at(request->order, request->ranges, index, &scene) ||
        !SDL_WriteU32LE(file, scene.number) || !SDL_WriteS32LE(file, scene.first_frame) ||
        !SDL_WriteS32LE(file, scene.last_frame) || !SDL_WriteU32LE(file, added != NULL))
        return 0;
    return !request->preview ||
        (SDL_WriteU32LE(file, slot->slot) && SDL_WriteS32LE(file, scene.transition) &&
         SDL_WriteU32LE(file, added ? added->background : 0) && SDL_WriteS32LE(file, added ? added->source : 0) &&
         SDL_WriteU32LE(file, mm_movie_range_journal_find(request->ranges, scene.number) != NULL));
}

static int write_member(SDL_IOStream *file, const MMMovieActorMembership *member, int preview)
{
    const MMPreviewLiveProp *actor = &member->actor;
    const MMI32 source = preview || member->kind == MM_MOVIE_ACTOR_PASTED ? actor->source : 0;
    if (!SDL_WriteU32LE(file, actor->scene) || !SDL_WriteU32LE(file, actor->number) ||
        !SDL_WriteS32LE(file, actor->actor_id) || !SDL_WriteU32LE(file, member->membership) || !SDL_WriteS32LE(file, source))
        return 0;
    return !preview || (SDL_WriteU32LE(file, member->index) && SDL_WriteU32LE(file, member->kind) &&
        SDL_WriteU32LE(file, actor->template_number) && SDL_WriteS32LE(file, actor->first) &&
        SDL_WriteS32LE(file, actor->last) && write_floats(file, actor->point, 3));
}

static int write_preview_edits(SDL_IOStream *file, const MarcusPreviewSceneEdits *edits)
{
    const MMMovieCameraEdit *cameras = mm_movie_camera_journal_data(edits->cameras);
    const MMMovieActorPoseEdit *poses = mm_movie_pose_journal_data(edits->poses);
    const MMMovieActorTextEdit *texts = mm_movie_text_journal_data(edits->texts);
    const MarcusStoredBoard *boards = marcus_board_store_data(edits->boards);
    MMU32 i;
    if (!SDL_WriteU32LE(file, edits->cameras->count) || !SDL_WriteU32LE(file, edits->poses->count) ||
        !SDL_WriteU32LE(file, edits->texts->count) || !SDL_WriteU32LE(file, edits->boards->count))
        return 0;
    for (i = 0; i < edits->cameras->count; ++i)
        if (!SDL_WriteU32LE(file, cameras[i].scene) || !SDL_WriteS32LE(file, cameras[i].frame) ||
            !SDL_WriteU32LE(file, cameras[i].camera))
            return 0;
    for (i = 0; i < edits->poses->count; ++i)
        if (!SDL_WriteU32LE(file, poses[i].scene) || !SDL_WriteU32LE(file, poses[i].actor) ||
            !write_floats(file, poses[i].offset, 3) || !SDL_WriteU32LE(file, poses[i].has_shape != 0) ||
            !write_floats(file, poses[i].shape.rotation, 9) || !write_floats(file, poses[i].shape.scale, 3))
            return 0;
    for (i = 0; i < edits->texts->count; ++i)
        if (!SDL_WriteU32LE(file, texts[i].scene) || !SDL_WriteU32LE(file, texts[i].actor) ||
            !SDL_WriteS32LE(file, texts[i].source) || !SDL_WriteU32LE(file, texts[i].custom_material != 0))
            return 0;
    for (i = 0; i < edits->boards->count; ++i)
        if (!SDL_WriteU32LE(file, boards[i].scene) || !SDL_WriteU32LE(file, boards[i].background) ||
            !SDL_WriteS32LE(file, boards[i].source))
            return 0;
    return 1;
}

static int write_rows(SDL_IOStream *file, const MarcusTimingRequest *request)
{
    const MMMovieActorMembership *members = mm_movie_membership_journal_data(request->members);
    const MMMovieActorTrackEdit *tracks = mm_movie_track_journal_data(request->tracks);
    MMU32 i;
    Sint64 end;
    if (SDL_WriteIO(file, request->preview ? "MSP1" : "MTR4", 4) != 4 || !SDL_WriteU32LE(file, request->order->count) ||
        !SDL_WriteU32LE(file, request->members->count) || !SDL_WriteU32LE(file, request->tracks->count) ||
        !SDL_WriteU32LE(file, request->sounds->count) || !SDL_WriteU32LE(file, request->captions->count) ||
        !SDL_WriteU32LE(file, request->mount_count))
        return 0;
    for (i = 0; i < request->order->count; ++i)
        if (!write_scene(file, request, i))
            return 0;
    for (i = 0; i < request->members->count; ++i)
        if (!write_member(file, members + i, request->preview != NULL))
            return 0;
    for (i = 0; i < request->tracks->count; ++i)
        if (!SDL_WriteU32LE(file, tracks[i].scene) || !SDL_WriteU32LE(file, tracks[i].actor) ||
            !SDL_WriteS32LE(file, tracks[i].source) ||
            (request->preview && (!SDL_WriteU32LE(file, tracks[i].with_route != 0) || !SDL_WriteS32LE(file, tracks[i].last))))
            return 0;
    if (!write_archives(file, request->sounds) || !write_archives(file, request->captions))
        return 0;
    if (request->preview && !write_preview_edits(file, request->preview))
        return 0;
    for (i = 0; i < request->mount_count; ++i)
        if (!write_mount(file, request->mounts + i))
            return 0;
    end = SDL_TellIO(file);
    return end >= 0 && end <= TIMING_REQUEST_LIMIT;
}

int marcus_timing_request_write(const char *path, const MarcusTimingRequest *request)
{
    SDL_IOStream *file = SDL_IOFromFile(path, "wb");
    int status;
    if (!file)
        return 0;
    status = write_rows(file, request);
    return SDL_CloseIO(file) && status;
}

int marcus_preview_scene_request_write(const char *path, const MarcusWorkerScene *scene,
                                        const MarcusPreviewMountSnapshot *mounts, int geometry_only)
{
    static const MMMoviePoseJournal no_poses = {0};
    static const MMMovieSceneArchiveJournal no_presentation = {0};
    MarcusPreviewSceneEdits visual = scene->visual;
    MarcusTimingRequest request;
    marcus_timing_request_init(&request, scene, mounts);
    if (geometry_only)
    {
        visual.poses = &no_poses;
        request.sounds = request.captions = &no_presentation;
    }
    request.preview = &visual;
    return marcus_timing_request_write(path, &request);
}

static int read_floats(SDL_IOStream *file, float *values, size_t count)
{
    Uint32 bits;
    size_t i;
    for (i = 0; i < count; ++i)
    {
        if (!SDL_ReadU32LE(file, &bits))
            return 0;
        memcpy(values + i, &bits, sizeof(bits));
        if (!(values[i] >= -FLT_MAX && values[i] <= FLT_MAX))
            return 0;
    }
    return 1;
}

static int read_scene(SDL_IOStream *file, MarcusTimingSceneSnapshot *snapshot, int preview)
{
    MMMovieSceneSlot slot = {0};
    MMPreviewLiveScene definition = {0};
    MMMovieSceneRange range;
    Uint32 number, added;
    Sint32 first, last;
    if (!SDL_ReadU32LE(file, &number) || !SDL_ReadS32LE(file, &first) || !SDL_ReadS32LE(file, &last) ||
        !SDL_ReadU32LE(file, &added) || first > last || added > 1)
        return 0;
    slot.scene.number = definition.number = number;
    slot.scene.first_frame = first;
    slot.scene.last_frame = last;
    if (preview)
    {
        Uint32 has_range;
        if (!SDL_ReadU32LE(file, &slot.slot) || !SDL_ReadS32LE(file, &slot.scene.transition) ||
            !SDL_ReadU32LE(file, &definition.background) || !SDL_ReadS32LE(file, &definition.source) ||
            !SDL_ReadU32LE(file, &has_range) || has_range > 1 ||
            mm_movie_scene_order_has(&snapshot->order, number))
            return 0;
        range.scene = number;
        range.first = first;
        range.last = last;
        if (has_range && !mm_movie_range_journal_set(&snapshot->ranges, &range))
            return 0;
    }
    return mm_movie_scene_order_append(&snapshot->order, &slot) &&
           (!added || mm_movie_scene_definitions_append(&snapshot->added, &definition));
}

static int read_member(SDL_IOStream *file, MMMovieActorMembershipJournal *journal, int preview)
{
    MMMovieActorMembership member = {0};
    Uint32 scene, actor, membership;
    Sint32 actor_id, source;
    if (!SDL_ReadU32LE(file, &scene) || !SDL_ReadU32LE(file, &actor) || !SDL_ReadS32LE(file, &actor_id) ||
        !SDL_ReadU32LE(file, &membership) || membership > MM_ACTOR_MEMBERSHIP_DISCARDED ||
        !SDL_ReadS32LE(file, &source) || (!preview && source < 0))
        return 0;
    member.actor.scene = scene;
    member.actor.number = actor;
    member.actor.actor_id = actor_id;
    member.membership = (MMActorMembership)membership;
    member.kind = source ? MM_MOVIE_ACTOR_PASTED : MM_MOVIE_ACTOR_CAPTURED;
    member.actor.source = source;
    if (preview)
    {
        Uint32 kind;
        if (!SDL_ReadU32LE(file, &member.index) || !SDL_ReadU32LE(file, &kind) || kind > MM_MOVIE_ACTOR_PASTED ||
            !SDL_ReadU32LE(file, &member.actor.template_number) || !SDL_ReadS32LE(file, &member.actor.first) ||
            !SDL_ReadS32LE(file, &member.actor.last) || !read_floats(file, member.actor.point, 3))
            return 0;
        member.kind = (int)kind;
    }
    return mm_movie_membership_journal_set(journal, &member);
}

static int read_track(SDL_IOStream *file, MMMovieActorTrackJournal *journal, int preview)
{
    MMMovieActorTrackEdit track = {0};
    Uint32 scene, actor;
    Sint32 source;
    if (!SDL_ReadU32LE(file, &scene) || !SDL_ReadU32LE(file, &actor) || !SDL_ReadS32LE(file, &source))
        return 0;
    track.scene = scene;
    track.actor = actor;
    track.source = source;
    if (preview)
    {
        Uint32 with_route;
        if (!SDL_ReadU32LE(file, &with_route) || with_route > 1 || !SDL_ReadS32LE(file, &track.last))
            return 0;
        track.with_route = (int)with_route;
    }
    return mm_movie_track_journal_set(journal, &track);
}

static int read_mount(SDL_IOStream *file, Sint64 end, void *context, int (*mount)(void *, MMI32, const char *))
{
    Sint32 source;
    Uint32 bytes;
    char *path;
    Sint64 position;
    int status;
    if (!SDL_ReadS32LE(file, &source) || !SDL_ReadU32LE(file, &bytes) || !bytes)
        return 0;
    position = SDL_TellIO(file);
    if (position < 0 || bytes > end - position)
        return 0;
    path = malloc((size_t)bytes + 1);
    if (!path)
        return 0;
    path[bytes] = 0;
    status = SDL_ReadIO(file, path, bytes) == bytes && !memchr(path, 0, bytes) && mount(context, source, path);
    free(path);
    return status;
}

static int read_archives(SDL_IOStream *file, Uint32 count, MMMovieSceneArchiveJournal *journal)
{
    MMMovieSceneArchiveEdit row = {0};
    Uint32 i, scene, chunk;
    Sint32 source;
    for (i = 0; i < count; ++i)
    {
        if (!SDL_ReadU32LE(file, &scene) || !SDL_ReadU32LE(file, &chunk) || !SDL_ReadS32LE(file, &source) || source <= 0)
            return 0;
        row.scene = scene;
        row.chunk = chunk;
        row.source = source;
        if (!mm_movie_scene_archive_journal_set(journal, &row))
            return 0;
    }
    return journal->count == count;
}

static int read_preview_edits(SDL_IOStream *file, MarcusTimingSceneSnapshot *snapshot, Sint64 limit)
{
    Uint32 cameras, poses, texts, boards, i;
    const Sint64 start = SDL_TellIO(file);
    if (start < 0 || !SDL_ReadU32LE(file, &cameras) || !SDL_ReadU32LE(file, &poses) ||
        !SDL_ReadU32LE(file, &texts) || !SDL_ReadU32LE(file, &boards) ||
        start + 16 + ((Sint64)cameras + boards) * 12 + (Sint64)poses * 72 + (Sint64)texts * 16 > limit)
        return 0;
    for (i = 0; i < cameras; ++i)
    {
        MMMovieCameraEdit edit;
        if (!SDL_ReadU32LE(file, &edit.scene) || !SDL_ReadS32LE(file, &edit.frame) || !SDL_ReadU32LE(file, &edit.camera) ||
            !mm_movie_camera_journal_set(&snapshot->cameras, &edit))
            return 0;
    }
    for (i = 0; i < poses; ++i)
    {
        MMMovieActorPoseEdit edit;
        Uint32 shaped;
        float offset[3];
        if (!SDL_ReadU32LE(file, &edit.scene) || !SDL_ReadU32LE(file, &edit.actor) || !read_floats(file, edit.offset, 3) ||
            !SDL_ReadU32LE(file, &shaped) || shaped > 1 || !read_floats(file, edit.shape.rotation, 9) ||
            !read_floats(file, edit.shape.scale, 3) || mm_movie_pose_journal_find(&snapshot->poses, edit.scene, edit.actor) ||
            !mm_movie_pose_journal_move(&snapshot->poses, edit.scene, edit.actor, edit.offset, offset) ||
            (shaped && !mm_movie_pose_journal_shape(&snapshot->poses, edit.scene, edit.actor, &edit.shape)) ||
            !mm_movie_pose_journal_include(&snapshot->poses, edit.scene, edit.actor))
            return 0;
    }
    for (i = 0; i < texts; ++i)
    {
        MMMovieActorTextEdit edit = {0};
        Uint32 material;
        if (!SDL_ReadU32LE(file, &edit.scene) || !SDL_ReadU32LE(file, &edit.actor) || !SDL_ReadS32LE(file, &edit.source) ||
            !SDL_ReadU32LE(file, &material) || material > 1 || edit.source <= 0)
            return 0;
        edit.custom_material = (int)material;
        if (!mm_movie_text_journal_set(&snapshot->texts, &edit))
            return 0;
    }
    for (i = 0; i < boards; ++i)
    {
        MMPreviewLiveScene background;
        if (!SDL_ReadU32LE(file, &background.number) || !SDL_ReadU32LE(file, &background.background) ||
            !SDL_ReadS32LE(file, &background.source) || background.source <= 0 ||
            mm_movie_scene_definitions_find(&snapshot->backgrounds, background.number) ||
            !mm_movie_scene_definitions_append(&snapshot->backgrounds, &background))
            return 0;
    }
    return snapshot->cameras.count == cameras && snapshot->texts.count == texts;
}

static int read_rows(SDL_IOStream *file, MarcusTimingSceneSnapshot *snapshot, int preview, void *context,
                     int (*mount)(void *, MMI32, const char *))
{
    const Sint64 end = SDL_GetIOSize(file);
    unsigned char signature[4];
    Uint32 scenes, members, tracks, sounds, captions, mounts, i;
    if (end < 28 || end > TIMING_REQUEST_LIMIT || SDL_ReadIO(file, signature, 4) != 4 ||
        memcmp(signature, preview ? "MSP1" : "MTR4", 4) || !SDL_ReadU32LE(file, &scenes) || !scenes ||
        !SDL_ReadU32LE(file, &members) || !SDL_ReadU32LE(file, &tracks) || !SDL_ReadU32LE(file, &sounds) ||
        !SDL_ReadU32LE(file, &captions) || !SDL_ReadU32LE(file, &mounts) ||
        28 + (Sint64)scenes * (preview ? 36 : 16) + (Sint64)members * (preview ? 52 : 20) +
        (Sint64)tracks * (preview ? 20 : 12) + ((Sint64)sounds + captions) * 12 + (Sint64)mounts * 9 > end)
        return 0;
    snapshot->order.ready = preview;
    for (i = 0; i < scenes; ++i)
        if (!read_scene(file, snapshot, preview))
            return 0;
    for (i = 0; i < members; ++i)
        if (!read_member(file, &snapshot->members, preview))
            return 0;
    for (i = 0; i < tracks; ++i)
        if (!read_track(file, &snapshot->tracks, preview))
            return 0;
    if (!read_archives(file, sounds, &snapshot->sounds) || !read_archives(file, captions, &snapshot->captions))
        return 0;
    if (preview && !read_preview_edits(file, snapshot, end - (Sint64)mounts * 9))
        return 0;
    for (i = 0; i < mounts; ++i)
        if (!read_mount(file, end, context, mount))
            return 0;
    return SDL_TellIO(file) == end && snapshot->members.count == members && snapshot->tracks.count == tracks;
}

static int read_request(const char *path, MarcusTimingSceneSnapshot *out, int preview, void *context,
                        int (*mount)(void *, MMI32, const char *))
{
    MarcusTimingSceneSnapshot snapshot = {0};
    SDL_IOStream *file = SDL_IOFromFile(path, "rb");
    int status;
    if (!file)
        return 0;
    status = mm_movie_scene_order_init(&snapshot.order, NULL) &&
             mm_movie_scene_definitions_init(&snapshot.added, NULL) &&
             mm_movie_membership_journal_init(&snapshot.members, NULL, NULL) &&
             mm_movie_track_journal_init(&snapshot.tracks, NULL, NULL) &&
             mm_movie_scene_archive_journal_init(&snapshot.sounds, NULL, NULL) &&
             mm_movie_scene_archive_journal_init(&snapshot.captions, NULL, NULL) &&
             (!preview || (mm_movie_range_journal_init(&snapshot.ranges, NULL) &&
                 mm_movie_camera_journal_init(&snapshot.cameras, NULL) && mm_movie_pose_journal_init(&snapshot.poses, NULL) &&
                 mm_movie_text_journal_init(&snapshot.texts, NULL, NULL) &&
                 mm_movie_scene_definitions_init(&snapshot.backgrounds, NULL))) && read_rows(file, &snapshot, preview, context, mount);
    SDL_CloseIO(file);
    if (status)
        *out = snapshot;
    else
        marcus_timing_request_dispose(&snapshot);
    return status;
}

int marcus_timing_request_read(const char *path, MarcusTimingSceneSnapshot *out, void *context,
                               int (*mount)(void *, MMI32, const char *))
{
    return read_request(path, out, 0, context, mount);
}

int marcus_preview_scene_request_read(const char *path, MarcusTimingSceneSnapshot *out, void *context,
                                      int (*mount)(void *, MMI32, const char *))
{
    return read_request(path, out, 1, context, mount);
}

void marcus_timing_request_dispose(MarcusTimingSceneSnapshot *snapshot)
{
    mm_movie_scene_definitions_dispose(&snapshot->backgrounds);
    mm_movie_text_journal_dispose(&snapshot->texts);
    mm_movie_pose_journal_dispose(&snapshot->poses);
    mm_movie_camera_journal_dispose(&snapshot->cameras);
    mm_movie_range_journal_dispose(&snapshot->ranges);
    mm_movie_scene_archive_journal_dispose(&snapshot->sounds);
    mm_movie_scene_archive_journal_dispose(&snapshot->captions);
    mm_movie_track_journal_dispose(&snapshot->tracks);
    mm_movie_membership_journal_dispose(&snapshot->members);
    mm_movie_scene_definitions_dispose(&snapshot->added);
    mm_movie_scene_order_dispose(&snapshot->order);
}
