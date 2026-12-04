#include "timing_request.h"
#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

/* MTR4 followed by little-endian counts and rows. Only the inputs to timing
 * cross the process boundary. Paths refer to mounted archives. Drafts supply
 * actor events, scene sound and captions. Scene rows carry the live frame bounds. */
#define TIMING_REQUEST_LIMIT (64UL * 1024 * 1024)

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

static int write_rows(SDL_IOStream *file, const MarcusTimingRequest *request)
{
    const MMMovieActorMembership *members = mm_movie_membership_journal_data(request->members);
    const MMMovieActorTrackEdit *tracks = mm_movie_track_journal_data(request->tracks);
    MMU32 i;
    Sint64 end;
    if (SDL_WriteIO(file, "MTR4", 4) != 4 || !SDL_WriteU32LE(file, request->order->count) ||
        !SDL_WriteU32LE(file, request->members->count) || !SDL_WriteU32LE(file, request->tracks->count) ||
        !SDL_WriteU32LE(file, request->sounds->count) || !SDL_WriteU32LE(file, request->captions->count) ||
        !SDL_WriteU32LE(file, request->mount_count))
        return 0;
    for (i = 0; i < request->order->count; ++i)
    {
        MMMovieSessionScene scene;
        if (!mm_movie_scene_order_at(request->order, request->ranges, i, &scene) ||
            !SDL_WriteU32LE(file, scene.number) || !SDL_WriteS32LE(file, scene.first_frame) ||
            !SDL_WriteS32LE(file, scene.last_frame) ||
            !SDL_WriteU32LE(file, mm_movie_scene_definitions_find(request->added, scene.number) != NULL))
            return 0;
    }
    for (i = 0; i < request->members->count; ++i)
        if (!SDL_WriteU32LE(file, members[i].actor.scene) || !SDL_WriteU32LE(file, members[i].actor.number) ||
            !SDL_WriteS32LE(file, members[i].actor.actor_id) || !SDL_WriteU32LE(file, members[i].membership) ||
            !SDL_WriteS32LE(file, members[i].kind == MM_MOVIE_ACTOR_PASTED ? members[i].actor.source : 0))
            return 0;
    for (i = 0; i < request->tracks->count; ++i)
        if (!SDL_WriteU32LE(file, tracks[i].scene) || !SDL_WriteU32LE(file, tracks[i].actor) ||
            !SDL_WriteS32LE(file, tracks[i].source))
            return 0;
    if (!write_archives(file, request->sounds) || !write_archives(file, request->captions))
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

static int read_scene(SDL_IOStream *file, MarcusTimingSceneSnapshot *snapshot)
{
    MMMovieSceneSlot slot = {0};
    MMPreviewLiveScene definition = {0};
    Uint32 number, added;
    Sint32 first, last;
    if (!SDL_ReadU32LE(file, &number) || !SDL_ReadS32LE(file, &first) || !SDL_ReadS32LE(file, &last) ||
        !SDL_ReadU32LE(file, &added) || first > last || added > 1)
        return 0;
    slot.scene.number = definition.number = number;
    slot.scene.first_frame = first;
    slot.scene.last_frame = last;
    return mm_movie_scene_order_append(&snapshot->order, &slot) &&
           (!added || mm_movie_scene_definitions_append(&snapshot->added, &definition));
}

static int read_member(SDL_IOStream *file, MMMovieActorMembershipJournal *journal)
{
    MMMovieActorMembership member = {0};
    Uint32 scene, actor, membership;
    Sint32 actor_id, paste_source;
    if (!SDL_ReadU32LE(file, &scene) || !SDL_ReadU32LE(file, &actor) || !SDL_ReadS32LE(file, &actor_id) ||
        !SDL_ReadU32LE(file, &membership) || membership > MM_ACTOR_MEMBERSHIP_DISCARDED ||
        !SDL_ReadS32LE(file, &paste_source) || paste_source < 0)
        return 0;
    member.actor.scene = scene;
    member.actor.number = actor;
    member.actor.actor_id = actor_id;
    member.membership = (MMActorMembership)membership;
    member.kind = paste_source ? MM_MOVIE_ACTOR_PASTED : MM_MOVIE_ACTOR_CAPTURED;
    member.actor.source = paste_source;
    return mm_movie_membership_journal_set(journal, &member);
}

static int read_track(SDL_IOStream *file, MMMovieActorTrackJournal *journal)
{
    MMMovieActorTrackEdit track = {0};
    Uint32 scene, actor;
    Sint32 source;
    if (!SDL_ReadU32LE(file, &scene) || !SDL_ReadU32LE(file, &actor) || !SDL_ReadS32LE(file, &source))
        return 0;
    track.scene = scene;
    track.actor = actor;
    track.source = source;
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

static int read_rows(SDL_IOStream *file, MarcusTimingSceneSnapshot *snapshot, void *context,
                     int (*mount)(void *, MMI32, const char *))
{
    const Sint64 end = SDL_GetIOSize(file);
    unsigned char signature[4];
    Uint32 scenes, members, tracks, sounds, captions, mounts, i;
    if (end < 28 || end > TIMING_REQUEST_LIMIT || SDL_ReadIO(file, signature, 4) != 4 ||
        memcmp(signature, "MTR4", 4) || !SDL_ReadU32LE(file, &scenes) || !scenes ||
        !SDL_ReadU32LE(file, &members) || !SDL_ReadU32LE(file, &tracks) || !SDL_ReadU32LE(file, &sounds) ||
        !SDL_ReadU32LE(file, &captions) || !SDL_ReadU32LE(file, &mounts) ||
        28 + (Sint64)scenes * 16 + (Sint64)members * 20 + ((Sint64)tracks + sounds + captions) * 12 + (Sint64)mounts * 9 > end)
        return 0;
    for (i = 0; i < scenes; ++i)
        if (!read_scene(file, snapshot))
            return 0;
    for (i = 0; i < members; ++i)
        if (!read_member(file, &snapshot->members))
            return 0;
    for (i = 0; i < tracks; ++i)
        if (!read_track(file, &snapshot->tracks))
            return 0;
    if (!read_archives(file, sounds, &snapshot->sounds) || !read_archives(file, captions, &snapshot->captions))
        return 0;
    for (i = 0; i < mounts; ++i)
        if (!read_mount(file, end, context, mount))
            return 0;
    return SDL_TellIO(file) == end && snapshot->members.count == members && snapshot->tracks.count == tracks;
}

int marcus_timing_request_read(const char *path, MarcusTimingSceneSnapshot *out, void *context,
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
             mm_movie_scene_archive_journal_init(&snapshot.captions, NULL, NULL) && read_rows(file, &snapshot, context, mount);
    SDL_CloseIO(file);
    if (status)
        *out = snapshot;
    else
        marcus_timing_request_dispose(&snapshot);
    return status;
}

void marcus_timing_request_dispose(MarcusTimingSceneSnapshot *snapshot)
{
    mm_movie_scene_archive_journal_dispose(&snapshot->sounds);
    mm_movie_scene_archive_journal_dispose(&snapshot->captions);
    mm_movie_track_journal_dispose(&snapshot->tracks);
    mm_movie_membership_journal_dispose(&snapshot->members);
    mm_movie_scene_definitions_dispose(&snapshot->added);
    mm_movie_scene_order_dispose(&snapshot->order);
}
