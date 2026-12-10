#include "mm/preview_session.h"
#include "mm/actor_persistence.h"
#include "mm/background_preview.h"
#include "mm/movie_scene.h"
#include "mm/movie_sound_archive.h"
#include "mm/movie_title.h"
#include "mm/indexed_display.h"
#include "mm/native_archive_file.h"
#include "mm/native_text.h"
#include "mm/preview_actor.h"
#include "mm/preview_admission.h"
#include "mm/preview_objects.h"
#include "mm/scene_data.h"
#include "mm/scene_edit.h"
#include "mm/sound_resource.h"
#include <float.h>
#include <stdlib.h>
#include <string.h>
#define PALETTE_TYPE 0x474c4352UL
#define SHADE_TYPE 0x544d4150UL
#define CONTENT_CACHE_BUDGET (32L << 20)
enum { RESOURCE_MISSING = 2 };

typedef struct PreviewMount
{
    MMI32 id;
    char *path;
    size_t path_bytes;
} PreviewMount;

typedef struct SoundTiming
{
    MMU32 type, number, child, scene;
    MMI32 source;
    MMMovieAudioTiming audio;
} SoundTiming;

typedef struct MMPreviewSoundTimings
{
    MMPreviewWaveMeasure *measure;
    void *context;
    SoundTiming *entries;
    size_t count, capacity;
} SoundTimings;

static void clear_sound_timings(MMPreviewSession *p)
{
    SoundTimings *cache = p->playback.sound_timings;
    if (cache)
    {
        free(cache->entries);
        free(cache);
        p->playback.sound_timings = NULL;
    }
}

static int resource(MMArchiveReader *reader, MMU32 type, MMReadStream *out)
{
    const MMChunkAccess access = mm_archive_reader_access(reader);
    MMU32 position;
    const int status = mm_chunk_find(&access, type, 0, &position);
    if (status == MM_CHUNK_NOT_FOUND)
        return RESOURCE_MISSING;
    return status == MM_CHUNK_OK &&
           (!out || mm_archive_reader_payload(reader, position, out) == MM_ARCHIVE_READ_OK);
}

static int runtime_owned;
static int failure(int r)
{
    return r == -1 ? MM_PREVIEW_SESSION_MEMORY : r == -2 ? MM_PREVIEW_SESSION_EXCEPTION : MM_PREVIEW_SESSION_EXTERNAL;
}

int mm_preview_archive_open(const MMPreviewArchiveProvider *provider, const char *path, size_t bytes,
                            MMNativeArchiveInput *out)
{
    MMArchiveReaderOptions options = {0};
    int status;
    if (provider && provider->open)
    {
        status = provider->open(provider->context, path, bytes, out);
        return status > 0 ? MM_PREVIEW_SESSION_OK : failure(status);
    }
    options.max_packed_bytes = 0x7fffffffUL;
    options.max_string_bytes = 64UL << 20;
    if (provider && provider->encoding)
    {
        const MMPrivateArchiveProfile profile = mm_native_archive_profile(provider->encoding, 0, 0, 0);
        options.encoding = profile.encoding;
        options.convert = profile.convert;
        options.legacy_name = profile.legacy_name;
    }
    status = mm_native_archive_preview_open_path(out, path, bytes, 0, MM_CHUNK_NAME_WIRE_BYTES, &options);
    if (status == MM_ARCHIVE_PATH_ARGUMENT)
        return MM_PREVIEW_SESSION_ARCHIVE_PATH;
    if (status == MM_ARCHIVE_MEMORY)
        return MM_PREVIEW_SESSION_MEMORY;
    return status == MM_ARCHIVE_READ_OK ? MM_PREVIEW_SESSION_OK : MM_PREVIEW_SESSION_ARCHIVE_OPEN;
}

static int report(int result, const MMChunkEntry *failed, const MMPreviewSessionServices *s)
{
    int r;
    if (result == MM_PREVIEW_SESSION_MEMORY || result == MM_PREVIEW_SESSION_EXCEPTION)
        return result;
    r = s->report(s->context, result, result == MM_PREVIEW_SESSION_BUDGET_LIMIT ? failed : NULL);
    return r < 0 ? failure(r) : result;
}
int mm_preview_session_init(MMPreviewSession *p, const MMStorageAllocator *a)
{
    memset(p, 0, sizeof(*p));
    mm_preview_orbit_reset(&p->orbit);
    p->playback.selected = -1;
    mm_preview_playback_init(&p->playback.presentation, mm_playback_fps(0, 0));
    return mm_source_init(&p->sources, 0, a) == MM_STORAGE_OK &&
           mm_storage_init(&p->mounts, a) == MM_STORAGE_OK &&
           mm_movie_scene_order_init(&p->playback.directory, a) &&
           mm_preview_scene_sound_init(&p->playback.sound, a) && mm_preview_live_init(&p->live, a) &&
           mm_movie_scene_edits_init(&p->scene_edits, a) && mm_movie_scene_archive_journal_init(&p->scene_sounds, a, NULL) &&
           mm_movie_scene_archive_journal_init(&p->scene_captions, a, NULL) &&
           mm_caption_scene_init(&p->captions);
}

MMPreviewSession *mm_preview_session_create(void)
{
    const MMPreviewSessionServices services = {0};
    MMPreviewSession *session = malloc(sizeof(*session));
    if (session && !mm_preview_session_init(session, NULL))
    {
        mm_preview_session_destroy(session, &services);
        return NULL;
    }
    return session;
}

static void discard_working_resources(MMResourceCache *cache)
{
    if (cache && cache->file)
        mm_resource_cache_purge(cache, cache->resident, 0x7fffffffL);
}

void mm_preview_session_clear(MMPreviewSession *p, int preserve, const MMPreviewLiveServices *s)
{
    MMSourceRecord source;
    MMU32 i, j;
    mm_preview_live_clear(&p->live, s);
    /* A working owner may have changed since these renderer objects were loaded. */
    discard_working_resources(p->cache);
    for (i = 0; mm_source_at(&p->sources, i, &source) == MM_STORAGE_OK; ++i)
        for (j = 0; j < source.manager->count; ++j)
            discard_working_resources(mm_resource_manager_at(source.manager, j));
    mm_caption_scene_clear(&p->captions);
    mm_caption_raster_clear(&p->caption_rasters);
    p->playback.selected = -1;
    mm_preview_scene_sound_clear(&p->playback.sound);
    mm_polled_playback_reset(&p->playback.presentation.clock, p->playback.presentation.clock.pacer.fps, 0);
    mm_polled_movie_reset(&p->playback.presentation.cursor, 0);
    mm_preview_playback_dispose(&p->playback.presentation);
    p->has_missing_resource = 0;
    if (!preserve)
        mm_preview_orbit_reset(&p->orbit);
}

void mm_preview_session_clear_scene(MMPreviewSession *p, int preserve, const MMPreviewLiveServices *s)
{
    const int missing = p->has_missing_resource;
    mm_preview_session_clear(p, preserve, s);
    p->has_missing_resource = missing;
}

void mm_preview_session_dispose(MMPreviewSession *p, const MMPreviewSessionServices *s)
{
    MMU32 i;
    MMPreviewLiveServices live = {0};
    PreviewMount *mounts = (PreviewMount *)p->mounts.buffers[0].data;
    mm_preview_session_stop_audio(p);
    live.context = s->context;
    live.actor_release = s->actor_release;
    mm_preview_live_dispose(&p->live, &live);
    mm_movie_scene_edits_dispose(&p->scene_edits);
    mm_movie_scene_archive_journal_dispose(&p->scene_sounds);
    mm_movie_scene_archive_journal_dispose(&p->scene_captions);
    mm_caption_scene_dispose(&p->captions);
    mm_caption_raster_clear(&p->caption_rasters);
    mm_preview_playback_dispose(&p->playback.presentation);
    mm_preview_scene_sound_clear(&p->playback.sound);
    mm_movie_sound_schedule_destroy(p->playback.schedule);
    p->playback.schedule = NULL;
    clear_sound_timings(p);
    mm_movie_scene_order_dispose(&p->playback.directory);
    p->playback.selected = -1;
    mm_source_dispose(&p->sources);
    for (i = 0; i < p->mount_count; ++i)
        free(mounts[i].path);
    p->mount_count = 0;
    mm_storage_dispose(&p->mounts);
    if (p->cache)
        mm_resource_cache_release(p->cache);
    p->cache = 0;
    if (p->running)
    {
        s->runtime_end(s->context);
        p->running = runtime_owned = 0;
    }
    mm_native_archive_input_close(&p->resources);
    mm_native_archive_input_close(&p->assets);
}

void mm_preview_session_destroy(MMPreviewSession *p, const MMPreviewSessionServices *s)
{
    if (p)
    {
        mm_preview_session_dispose(p, s);
        free(p);
    }
}

int mm_preview_session_load_playback_order(MMPreviewSession *p)
{
    MMMovieSceneOrder *order = &p->playback.directory;
    MMArchiveDirectoryError error;
    int status;
    if (!p->running || !p->assets.reader)
        return MM_PREVIEW_ADMIT_CACHE;
    if (order->ready)
        return MM_PREVIEW_ADMIT_OK;
    status = mm_archive_reader_scene_order(p->assets.reader, NULL, order, NULL, &error);
    if (status == MM_ARCHIVE_DIRECTORY_OK)
        return MM_PREVIEW_ADMIT_OK;
    return status == MM_ARCHIVE_DIRECTORY_MEMORY ? MM_PREVIEW_ADMIT_MEMORY : MM_PREVIEW_ADMIT_SCENE_HEADER;
}

const MMMovieSceneOrder *mm_preview_session_playback_order(const MMPreviewSession *p)
{
    return mm_movie_scene_order_view(&p->scene_edits.journal.order, &p->playback.directory);
}

int mm_preview_session_scene_at(MMPreviewSession *p, MMU32 index, MMMovieSessionScene *scene)
{
    const int status = mm_preview_session_load_playback_order(p);
    if (status != MM_PREVIEW_ADMIT_OK)
        return status;
    return mm_movie_scene_order_at(mm_preview_session_playback_order(p), &p->scene_edits.journal.ranges, index, scene) ?
        MM_PREVIEW_ADMIT_OK : MM_PREVIEW_ADMIT_SCENE_HEADER;
}

static void invalidate_seek_schedule(MMPreviewSession *p)
{
    if (p->playback.schedule)
        mm_movie_sound_schedule_clear(p->playback.schedule);
    clear_sound_timings(p);
}

const MMMovieSoundSchedule *mm_preview_session_seek_schedule(const MMPreviewSession *p)
{
    return p->playback.schedule;
}

void mm_preview_session_seek_schedule_rate(MMPreviewSession *p, double fps)
{
    mm_polled_playback_set_rate(&p->playback.presentation.clock, fps);
    if (p->playback.schedule)
        mm_movie_sound_schedule_rate(p->playback.schedule, fps);
}

void mm_preview_session_install_seek_schedule(MMPreviewSession *p, MMMovieSoundSchedule *schedule)
{
    mm_movie_sound_schedule_destroy(p->playback.schedule);
    p->playback.schedule = schedule;
}

int mm_preview_session_stage_seek_schedule(const MMPreviewSession *p, const MMMovieSceneOrder *order,
                                           const MMMovieRangeJournal *ranges, MMMovieSoundSchedule **out)
{
    return mm_preview_sound_schedule_stage(p->playback.schedule, p->playback.presentation.clock.pacer.fps,
                                          order, ranges, out);
}

int mm_preview_session_stage_range_edit(const MMPreviewSession *p, const MMMovieSceneOrder *order,
                                        const MMMovieRangeJournal *ranges, const MMMovieSceneRange *edit,
                                        MMMovieRangeJournal *draft, MMMovieSoundSchedule **out)
{
    MMMovieRangeJournal staged;
    int status = MM_SOUND_REFRAME_MEMORY;
    if (edit->first > edit->last)
        return MM_SOUND_REFRAME_MISMATCH;
    if (!mm_movie_range_journal_init(&staged, &draft->storage.allocator))
        return status;
    if (mm_movie_range_journal_copy(&staged, ranges) && mm_movie_range_journal_set(&staged, edit))
    {
        status = mm_preview_session_stage_seek_schedule(p, order, &staged, out);
        if (status == MM_SOUND_REFRAME_OK)
        {
            MMMovieRangeJournal old = *draft;
            *draft = staged;
            staged = old;
        }
    }
    mm_movie_range_journal_dispose(&staged);
    return status;
}

int mm_preview_session_prepare_camera_edit(const MMPreviewSession *p, MMU32 scene, unsigned long camera,
                                            MMMovieCameraEdit *edit)
{
    const MMPreviewLiveStatus *live = &p->live.status;
    if (camera >= live->camera_count)
        return 0;
    edit->scene = scene;
    edit->frame = mm_scene_camera_key(live->first, live->frame);
    edit->camera = (MMU32)camera;
    return 1;
}

int mm_preview_session_update_seek_schedule(MMPreviewSession *p, const MMMovieSceneOrder *order,
                                            const MMMovieRangeJournal *ranges)
{
    return mm_preview_sound_schedule_update(&p->playback.schedule, order, ranges);
}

void mm_preview_session_stop_audio(MMPreviewSession *p)
{
    const MMPreviewPlaybackAudio *audio = &p->playback.audio;
    if (audio->stop)
        audio->stop(audio->context);
}

void mm_preview_session_reset_playback(MMPreviewSession *p)
{
    MMPreviewPlayback *playback = &p->playback.presentation;
    mm_preview_session_stop_playback(p);
    mm_graphics_movie_frames_invalidate(&playback->frames);
    mm_polled_movie_reset(&playback->cursor, 0);
}

void mm_preview_session_stop_playback(MMPreviewSession *p)
{
    mm_preview_session_stop_audio(p);
    mm_preview_playback_reset(&p->playback.presentation, &p->captions, 0);
}

void mm_preview_session_seek_playback(MMPreviewSession *p)
{
    MMPreviewSessionPlayback *playback = &p->playback;
    if (playback->audio.clear)
        playback->audio.clear(playback->audio.context);
    else
        mm_preview_session_stop_audio(p);
    mm_preview_playback_reset(&playback->presentation, &p->captions, playback->presentation.clock.was_playing);
    mm_caption_presentation_observe(&p->captions.presentation, p->live.publication.frame);
    mm_graphics_movie_frames_invalidate(&playback->presentation.frames);
}

static void reset_playback_after_seek(MMPreviewSession *p)
{
    mm_preview_session_seek_playback(p);
    mm_polled_movie_reset(&p->playback.presentation.cursor, 0);
}

static void select_audio(MMPreviewSession *p, int continuing)
{
    const MMPreviewPlaybackAudio *audio = &p->playback.audio;
    if (continuing)
    {
        if (audio->cut)
            audio->cut(audio->context);
    }
    else
        mm_preview_session_stop_audio(p);
}

void mm_preview_session_select_playback_view(MMPreviewSession *p, int keep_audio)
{
    select_audio(p, keep_audio);
    mm_preview_playback_reset(&p->playback.presentation, &p->captions, keep_audio);
    mm_graphics_movie_frames_invalidate(&p->playback.presentation.frames);
}

void mm_preview_session_playback_audio(MMPreviewSession *p, const MMPreviewPlaybackAudio *audio)
{
    mm_preview_session_stop_audio(p);
    invalidate_seek_schedule(p);
    if (audio)
        p->playback.audio = *audio;
    else
        memset(&p->playback.audio, 0, sizeof(p->playback.audio));
}

int mm_preview_session_audition_sound(MMPreviewSession *p, const MMPreviewCue *cue)
{
    const MMPreviewPlaybackAudio *audio = &p->playback.audio;
    mm_preview_session_stop_playback(p);
    return cue && audio->audition && audio->audition(audio->context, p, cue);
}

int mm_preview_session_caption_fonts(MMPreviewSession *p, const MMCaptionFonts *fonts)
{
    size_t i;
    if (fonts && (!fonts->face || !fonts->measure || !fonts->mask))
        return 0;
    for (i = 0; i < p->captions.count; ++i)
        mm_caption_runs_clear(&p->captions.rows[i].runs);
    mm_caption_raster_clear(&p->caption_rasters);
    mm_caption_presentation_rewind(&p->captions.presentation);
    mm_scroll_reset(&p->playback.presentation.clock.scroll);
    mm_graphics_movie_frames_invalidate(&p->playback.presentation.frames);
    invalidate_seek_schedule(p);
    if (fonts)
        p->caption_fonts = *fonts;
    else
        memset(&p->caption_fonts, 0, sizeof(p->caption_fonts));
    return 1;
}

void mm_preview_session_scene_edit_applied(MMPreviewSession *p, MMU32 scene, const MMU32 *actor,
                                           int scene_list, const MMMovieSceneJournal *next)
{
    const MMMovieSceneJournal *current = &p->scene_edits.journal;
    if (!p->playback.schedule)
        return;
    if (!scene_list && actor)
    {
        const MMMovieActorMembership *before = mm_movie_scene_member(current, scene, *actor);
        const MMMovieActorMembership *after = mm_movie_scene_member(next, scene, *actor);
        const MMActorMembershipChange change = mm_actor_membership_change(before ? &before->membership : NULL,
                                                                           after ? &after->membership : NULL);
        if (change != MM_ACTOR_MEMBERSHIP_KEEP ||
            mm_movie_scene_actor_track(current, scene, *actor, NULL) != mm_movie_scene_actor_track(next, scene, *actor, NULL))
            invalidate_seek_schedule(p);
    }
    else
    {
        const MMMovieSceneRange *before = mm_movie_range_journal_find(&current->ranges, scene);
        const MMMovieSceneRange *after = mm_movie_range_journal_find(&next->ranges, scene);
        const MMMovieSceneOrder *order = mm_movie_scene_order_view(&next->order, &p->playback.directory);
        const int moved = (before || after) && (!before || !after || before->first != after->first || before->last != after->last);
        if ((scene_list || moved) && mm_preview_session_update_seek_schedule(p, order, &next->ranges) != MM_SOUND_REFRAME_OK)
            invalidate_seek_schedule(p);
    }
}

static int read_mounted_track(void *context, const MMMovieActorTrackEdit *edit, MMActorTrack *out)
{
    MMPreviewSession *p = context;
    MMMovieSessionGraph graph;
    MMActorEventServices services = mm_actor_events_services(NULL);
    void *events;
    int status;
    if (!mm_preview_session_resolve_graph(p, edit->source, MM_ACTOR_EVENTS_CHUNK, 0, &graph))
        return 0;
    status = mm_movie_actor_event_chunk(&graph, 0, &services, &events);
    if (status != MM_MOVIE_OK)
        return status == MM_MOVIE_MEMORY ? -1 : 0;
    if (edit->with_route)
    {
        const MMActorPathFactory factory = {NULL, 0};
        const MMActorRouteReader reader = mm_actor_path_reader(&factory);
        void *route;
        status = mm_movie_actor_route_chunk(&graph, 0, &reader, &route);
        if (status != MM_MOVIE_OK)
        {
            mm_actor_events_release(events);
            return status == MM_MOVIE_MEMORY ? -1 : 0;
        }
        out->route = route;
    }
    out->events = events;
    return 1;
}

int mm_preview_session_timing_actors(MMPreviewSession *p, const MMMovieActorMembershipJournal *members,
                                    const MMMovieActorTrackJournal *tracks)
{
    const int result = mm_movie_scene_journal_timing_actors(&p->scene_edits.journal, members, tracks, p, read_mounted_track,
                                                          NULL);
    if (result == 2)
        invalidate_seek_schedule(p);
    return result;
}
static int check_budget(const MMNativeArchiveInput *input, MMChunkEntry *failed)
{
    const int result = mm_preview_archive_budget(input->reader, failed);
    if (result == MM_PREVIEW_BUDGET_LIMIT)
        return MM_PREVIEW_SESSION_BUDGET_LIMIT;
    return result == MM_PREVIEW_BUDGET_OK ? MM_PREVIEW_SESSION_OK : MM_PREVIEW_SESSION_BUDGET_HEADER;
}

static int load_palette(MMPreviewSession *p)
{
    MMReadStream stream;
    const int r = resource(p->resources.reader, PALETTE_TYPE, &stream);
    if (r == RESOURCE_MISSING)
        return MM_PREVIEW_SESSION_PALETTE_MISSING;
    if (!r || !mm_palette_read_256(&stream, p->palette))
        return MM_PREVIEW_SESSION_PALETTE;
    mm_display_palette_resolve_identity(p->palette);
    return resource(p->resources.reader, SHADE_TYPE, NULL) == 1 ? MM_PREVIEW_SESSION_OK : MM_PREVIEW_SESSION_PALETTE;
}

static int is_virtual_scene(const MMPreviewSession *p, MMU32 type, MMU32 number)
{
    return type == MM_SCENE_CHUNK && (mm_movie_scene_added(&p->scene_edits.journal, number) ||
                                     mm_preview_live_scene(&p->live, number));
}

MMMovieSceneSource mm_preview_session_scene_source(const MMPreviewSession *p)
{
    MMMovieSceneSource source = {0};
    if (p->cache)
    {
        source.movie = mm_archive_reader_movie(p->assets.reader);
        source.graph = mm_movie_cache_graph(p->cache);
    }
    return source;
}

static const MMActorEventTable *timing_actor_events(const void *context, MMU32 scene, MMU32 actor)
{
    const MMActorTrack *track = mm_movie_scene_actor_track(context, scene, actor, NULL);
    return track ? track->events : NULL;
}

static int timing_actor_present(const void *context, MMU32 scene, MMU32 actor)
{
    const MMMovieActorMembership *member = mm_movie_scene_member(context, scene, actor);
    return !member || !(member->membership & MM_ACTOR_MEMBERSHIP_REMOVED);
}

static MMPreviewPresentation playback_presentation(MMPreviewSession *p)
{
    MMPreviewPresentation presentation;
    presentation.sound = &p->playback.sound;
    presentation.captions = &p->captions;
    return presentation;
}

static MMResourceCache *find_session_cache(const MMPreviewSession *, MMI32 source, MMU32 type, MMU32 number);

static int draft_scene_graph(const MMPreviewSession *p, const MMMovieSceneArchiveEdit *edit, MMU32 type,
                             MMMovieSessionGraph *graph)
{
    *graph = mm_movie_cache_graph(find_session_cache(p, edit->source, type, edit->chunk));
    return graph->access != NULL;
}

static int active_frame_sounds(const MMPreviewSession *p, MMU32 scene, const MMMovieSceneArchiveEdit *edit,
                               void *context, MMPreviewCueSink *emit)
{
    MMMovieSessionGraph graph;
    if (edit)
        return draft_scene_graph(p, edit, MM_SCENE_FRAME_GROUP, &graph) ?
            mm_preview_frame_sounds(&graph, edit->chunk, 1, context, emit) : 0;
    if (is_virtual_scene(p, MM_SCENE_CHUNK, scene))
        return 1;
    graph = mm_movie_cache_graph(p->cache);
    return graph.access ? mm_preview_frame_sounds(&graph, scene, 0, context, emit) : 0;
}

static int take_frame_cue(void *context, const MMPreviewCue *cue)
{
    return mm_preview_scene_sound_cue(context, cue);
}

static int same_scene_archive(const MMMovieSceneArchiveEdit *a, const MMMovieSceneArchiveEdit *b)
{
    return a && b ? a->scene == b->scene && a->source == b->source && a->chunk == b->chunk : a == b;
}

static int same_scene_archives(const MMMovieSceneArchiveJournal *a, const MMMovieSceneArchiveJournal *b)
{
    const MMMovieSceneArchiveEdit *rows = mm_movie_scene_archive_journal_data(a);
    MMU32 i;
    if (a->count != b->count)
        return 0;
    for (i = 0; i < a->count; ++i)
        if (!same_scene_archive(rows + i, mm_movie_scene_archive_journal_find(b, rows[i].scene)))
            return 0;
    return 1;
}

int mm_preview_session_scene_sounds(MMPreviewSession *p, const MMMovieSceneArchiveJournal *edits)
{
    MMMovieSceneArchiveJournal *current = &p->scene_sounds;
    const MMU32 scene = p->live.status.asset_number;
    const MMMovieSceneArchiveEdit *after = mm_movie_scene_archive_journal_find(edits, scene);
    MMMovieSceneArchiveJournal staged;
    MMPreviewSceneSound sounds = {0};
    int status = 1;
    if (same_scene_archives(edits, current))
        return 1;
    if (!mm_movie_scene_archive_journal_init(&staged, &current->storage.allocator, NULL))
        return -1;
    if (!mm_movie_scene_archive_journal_copy(&staged, edits))
        status = -1;
    if (status > 0 && p->live.status.ready && p->live.status.asset_type == MM_SCENE_CHUNK &&
        !same_scene_archive(after, mm_movie_scene_archive_journal_find(current, scene)))
    {
        MMPreviewSceneSound *live = &p->playback.sound;
        if (!mm_preview_scene_sound_init(&sounds, &live->cues.allocator))
            status = -1;
        else
            status = active_frame_sounds(p, scene, after, &sounds, take_frame_cue);
        if (status > 0)
        {
            const MMCollectionStorage old = live->cues;
            live->cues = sounds.cues;
            live->cue_count = sounds.cue_count;
            sounds.cues = old;
        }
    }
    if (status > 0)
    {
        const MMMovieSceneArchiveJournal old = *current;
        *current = staged;
        staged = old;
        invalidate_seek_schedule(p);
        status = 2;
    }
    mm_preview_scene_sound_clear(&sounds);
    mm_movie_scene_archive_journal_dispose(&staged);
    return status;
}

static int effective_scene_captions(const MMPreviewSession *p, MMU32 scene, const MMMovieSceneArchiveEdit *edit,
                                    const MMPreviewSessionPresentationHost *host,
                                    const MMPreviewOwnedPresentationOutput *out)
{
    MMPreviewCaptionText text = {0};
    const MMPreviewCaptionCodec codec = mm_preview_stored_caption_codec(&text, mm_native_text_host());
    MMMovieSessionGraph graph;
    if (!out->caption)
        return 1;
    if (host)
        text.bad_string = host->bad_string;
    if (edit)
        return draft_scene_graph(p, edit, MM_SCENE_CHUNK, &graph) ?
            mm_preview_scene_captions(&graph, edit->chunk, &codec, out) : 0;
    if (is_virtual_scene(p, MM_SCENE_CHUNK, scene))
        return 1;
    graph = mm_movie_cache_graph(p->cache);
    return graph.access ? mm_preview_scene_captions(&graph, scene, &codec, out) : 0;
}

static int update_active_captions(MMPreviewSession *p, MMU32 scene, const MMMovieSceneArchiveEdit *edit)
{
    MMCaptionScene staged = {0};
    MMPreviewPresentation presentation = {0};
    MMPreviewOwnedPresentationOutput out;
    int status;
    if (!mm_caption_scene_init(&staged))
        return -1;
    presentation.captions = &staged;
    out = mm_preview_presentation_output(&presentation);
    status = effective_scene_captions(p, scene, edit, NULL, &out);
    if (status > 0 && mm_caption_scene_publish(&staged, p->live.status.first) != 0)
        status = -1;
    if (status > 0)
    {
        /* Captions visible at scene entry precede those shown at the playhead. */
        mm_caption_presentation_observe(&staged.presentation, p->live.status.frame);
        /* Release live layouts while they still refer to their own scene budget. */
        mm_caption_scene_dispose(&p->captions);
        p->captions = staged;
        mm_caption_raster_clear(&p->caption_rasters);
    }
    else
        mm_caption_scene_dispose(&staged);
    return status;
}

int mm_preview_session_scene_captions(MMPreviewSession *p, const MMMovieSceneArchiveJournal *edits)
{
    MMMovieSceneArchiveJournal *current = &p->scene_captions;
    const MMU32 scene = p->live.status.asset_number;
    const MMMovieSceneArchiveEdit *after = mm_movie_scene_archive_journal_find(edits, scene);
    MMMovieSceneArchiveJournal staged;
    int status = 1;
    if (same_scene_archives(edits, current))
        return 1;
    if (!mm_movie_scene_archive_journal_init(&staged, &current->storage.allocator, NULL))
        return -1;
    if (!mm_movie_scene_archive_journal_copy(&staged, edits))
        status = -1;
    if (status > 0 && p->live.status.ready && p->live.status.asset_type == MM_SCENE_CHUNK &&
        !same_scene_archive(after, mm_movie_scene_archive_journal_find(current, scene)))
        status = update_active_captions(p, scene, after);
    if (status > 0)
    {
        const MMMovieSceneArchiveJournal old = *current;
        *current = staged;
        staged = old;
        invalidate_seek_schedule(p);
        status = 2;
    }
    mm_movie_scene_archive_journal_dispose(&staged);
    return status;
}

static int publish_playback_presentation(MMPreviewSession *p)
{
    return mm_caption_scene_publish(&p->captions, p->live.status.frame) == 0 ? 1 : -1;
}

int mm_preview_session_seek_frame(MMPreviewSession *p, MMI32 frame, const MMPreviewLiveServices *services)
{
    MMPreviewLiveServices seek = *services;
    seek.captions = &p->captions.presentation;
    return mm_preview_live_seek(&p->live, frame, &seek);
}

typedef struct PreviewCursorSeek
{
    MMPreviewSession *session;
    const MMPreviewLiveServices *services;
    MMPreviewObjectRows *objects;
} PreviewCursorSeek;

static int seek_cursor_frame(const void *context, MMI32 frame)
{
    const PreviewCursorSeek *cursor = context;
    return cursor->services ? mm_preview_session_seek_frame(cursor->session, frame, cursor->services) :
                              MM_PREVIEW_LIVE_FRAME;
}

static int capture_cursor_frame(const void *context, MMI32 index)
{
    const PreviewCursorSeek *cursor = context;
    (void)index;
    reset_playback_after_seek(cursor->session);
    return mm_preview_object_rows_capture(cursor->objects, &cursor->session->live);
}

MMPreviewCursorSeekResult mm_preview_session_seek_cursor(MMPreviewSession *p, long frame,
    const MMPreviewLiveServices *services, const MMPreviewCursorSeek *cursor, int *detail)
{
    PreviewCursorSeek request;
    MMMoviePosition position;
    MMMoviePositionResult result;
    MMMoviePositionServices seek = {NULL, NULL, seek_cursor_frame, capture_cursor_frame};
    if (cursor->cancel_previews(cursor->context) <= 0 ||
        p->playback.selected < 0 || frame < (-2147483647L - 1) || frame > 2147483647L)
        return MM_PREVIEW_CURSOR_SEEK_REJECTED;
    position.index = p->playback.selected;
    position.frame = (MMI32)frame;
    request.session = p;
    request.services = services;
    request.objects = cursor->objects;
    seek.context = &request;
    result = mm_movie_seek_position(&position, 1, &seek);
    *detail = result.detail;
    if (result.stage == MM_MOVIE_POSITION_SEEK_FAILED)
        return MM_PREVIEW_CURSOR_SEEK_EVALUATION;
    return result.stage == MM_MOVIE_POSITION_READY ? MM_PREVIEW_CURSOR_SEEK_OK : MM_PREVIEW_CURSOR_SEEK_CAPTURE;
}

typedef struct RangeExtension
{
    MMPreviewSession *session;
    const MMPreviewLiveServices *seek;
    const MMPreviewRangeExtension *edit;
} RangeExtension;

static int seek_extension(const RangeExtension *extension, MMI32 frame)
{
    return extension->seek ? mm_preview_session_seek_frame(extension->session, frame, extension->seek)
                           : MM_PREVIEW_LIVE_FRAME;
}

static MMMovieRangeRestore restore_extension(const void *context, const MMMovieRangeEdit *before)
{
    const RangeExtension *extension = context;
    return mm_preview_live_range(&extension->session->live, before->first, before->last) == MM_PREVIEW_LIVE_OK
        ? MM_MOVIE_RANGE_RESTORE_SEEK : MM_MOVIE_RANGE_RESTORE_FAILED;
}

static int replay_extension(const void *context, const MMMovieRangeEdit *before)
{
    return seek_extension(context, before->frame) == MM_PREVIEW_LIVE_OK;
}

static void abandon_extension(const void *context)
{
    const RangeExtension *extension = context;
    MMPreviewSessionPlayback *playback = &extension->session->playback;
    playback->selected = -1;
    mm_polled_movie_reset(&playback->presentation.cursor, 0);
    extension->edit->abandon(extension->edit->context);
}

int mm_preview_session_extend_range(MMPreviewSession *p, int direction, const MMPreviewLiveServices *seek,
                                    const MMPreviewRangeExtension *edit)
{
    const MMPreviewLiveStatus *live = &p->live.status;
    RangeExtension extension;
    MMMovieRangeEdit before, after;
    int status, finished;
    if (p->playback.selected < 0 || (direction != -1 && direction != 1))
        return MM_PREVIEW_RANGE_DIRECTION;
    if (!edit->cancel_previews(edit->context))
        return 0;
    before.first = live->first;
    before.last = live->last;
    before.frame = live->frame;
    after = before;
    if (direction < 0)
    {
        if (before.frame != before.first || before.first <= -2147483647L)
            return MM_PREVIEW_RANGE_BOUNDARY;
        after.frame = --after.first;
    }
    else
    {
        if (before.frame != before.last || before.last >= 2147483647L)
            return MM_PREVIEW_RANGE_BOUNDARY;
        after.frame = ++after.last;
    }
    if (!edit->prepare(edit->context, &after))
        return 0;
    if (mm_preview_live_range(&p->live, after.first, after.last) != MM_PREVIEW_LIVE_OK)
        return MM_PREVIEW_RANGE_BOUNDS;
    extension.session = p;
    extension.seek = seek;
    extension.edit = edit;
    status = seek_extension(&extension, after.frame);
    finished = edit->finish_frame(edit->context, status);
    if (status != MM_PREVIEW_LIVE_OK || !finished)
    {
        MMMovieRangeRecoveryServices recovery = {NULL, restore_extension, replay_extension, abandon_extension};
        recovery.context = &extension;
        mm_movie_scene_recover_range(&before, &recovery);
        return 0;
    }
    reset_playback_after_seek(p);
    edit->publish(edit->context);
    return 1;
}

static int apply_scene_view(MMPreviewSession *p, MMI32 first, MMI32 last, MMI32 frame,
                            const MMPreviewLiveCameraEdits *edits, const MMPreviewLiveServices *services,
                            const MMPreviewLiveServices *recovery, void *context, void (*rollback)(void *))
{
    MMPreviewLiveServices seek = *services;
    int status;
    seek.captions = &p->captions.presentation;
    status = mm_preview_live_scene_edits_with_rollback(&p->live, first, last, frame, edits, &seek, recovery, context,
                                                       rollback);
    if (status == MM_PREVIEW_LIVE_OK)
        mm_graphics_movie_frames_invalidate(&p->playback.presentation.frames);
    return status;
}

int mm_preview_session_apply_camera_edits(MMPreviewSession *p, const MMPreviewLiveCameraEdits *edits,
                                          const MMPreviewLiveServices *services, const MMPreviewLiveServices *recovery)
{
    const MMPreviewLiveStatus *view = &p->live.status;
    return apply_scene_view(p, view->first, view->last, view->frame, edits, services, recovery, NULL, NULL);
}

static int apply_journal_view(MMPreviewSession *p, const MMMovieSceneRange *range, MMI32 frame,
                              const MMMovieCameraJournal *journal, const MMPreviewLiveServices *services,
                              void *context, void (*rollback)(void *))
{
    MMPreviewLiveCameraEdits cameras = {0};
    if (journal)
        cameras = mm_movie_camera_journal_preview(journal, range->scene);
    return apply_scene_view(p, range->first, range->last, frame, &cameras, services, services, context, rollback);
}

int mm_preview_session_restore_scene_view(MMPreviewSession *p, const MMMovieSceneRange *range,
                                          const MMMovieCameraJournal *cameras, const MMPreviewLiveServices *services)
{
    const MMPreviewLiveStatus *live = &p->live.status;
    if (live->asset_number != range->scene)
        return MM_PREVIEW_LIVE_SCENE;
    return apply_journal_view(p, range, live->frame, cameras, services, NULL, NULL);
}

static int apply_scene_edits(MMPreviewSession *p, MMU32 scene, const MMMovieSceneJournal *journal,
                             int opening, const MMPreviewLiveServices *services, void *context, void (*rollback)(void *))
{
    MMPreviewLive *live = &p->live;
    const MMMovieSceneRange *range = mm_movie_range_journal_find(&journal->ranges, scene);
    const MMI32 first = range ? range->first : live->original_first;
    const MMI32 last = range ? range->last : live->original_last;
    const int moved_bounds = first != live->status.first || last != live->status.last;
    MMMovieSceneRange view;
    int status;
    if (!live->status.ready || !live->status.scene || live->status.asset_number != scene)
        return 1;
    view.scene = scene;
    view.first = first;
    view.last = last;
    status = apply_journal_view(p, &view, opening ? first : live->status.frame, &journal->cameras,
                                services, context, rollback);
    if (status != MM_PREVIEW_LIVE_OK)
        return status == MM_PREVIEW_LIVE_MEMORY || status == MM_PREVIEW_LIVE_SEEK_MEMORY ? -1 : 0;
    if (moved_bounds && !opening)
        mm_preview_session_reset_playback(p);
    return 1;
}

int mm_preview_session_apply_scene_edits(MMPreviewSession *p, MMU32 scene, const MMMovieSceneJournal *journal,
                                         int opening, const MMPreviewLiveServices *services)
{
    return apply_scene_edits(p, scene, journal, opening, services, NULL, NULL);
}

typedef struct PreviewOrderRecovery
{
    MMPreviewSession *session;
    const MMMovieSceneJournal *next;
    const MMPreviewSceneOrderServices *services;
    MMMoviePosition prior;
    MMU32 prior_scene;
} PreviewOrderRecovery;

static int order_admission_status(int status)
{
    if (status == MM_PREVIEW_ADMIT_OK)
        return 1;
    return status == MM_PREVIEW_ADMIT_MEMORY ? -1 : 0;
}

static int select_prior_order_scene(const void *context, MMI32 index)
{
    const PreviewOrderRecovery *entry = context;
    const MMPreviewSceneOrderServices *s = entry->services;
    (void)index;
    return s->admit(s->context, entry->prior_scene, &entry->session->scene_edits.journal);
}

static int seek_prior_order_frame(const void *context, MMI32 frame)
{
    const PreviewOrderRecovery *entry = context;
    MMPreviewSession *p = entry->session;
    const MMPreviewSceneOrderServices *s = entry->services;
    if (p->live.actor_view != s->actor_view)
        return MM_PREVIEW_LIVE_FRAME;
    return mm_preview_session_seek_frame(p, frame, s->live);
}

static int publish_prior_order_scene(const void *context, MMI32 index)
{
    const PreviewOrderRecovery *entry = context;
    entry->session->playback.selected = index;
    return MM_MOVIE_OK;
}

static MMMovieOpeningFrameResult admit_order_scene(void *context, MMU32 scene, int restoring)
{
    const PreviewOrderRecovery *entry = context;
    const MMPreviewSceneOrderServices *s = entry->services;
    MMMovieOpeningFrameResult result = {0, 0};
    if (restoring)
    {
        MMMoviePositionServices restore = {NULL, select_prior_order_scene, seek_prior_order_frame,
                                           publish_prior_order_scene};
        MMMoviePositionResult restored;
        restore.context = entry;
        restored = mm_movie_seek_position(&entry->prior, 1, &restore);
        if (restored.stage == MM_MOVIE_POSITION_SELECT_FAILED)
            result.status = order_admission_status(restored.detail);
        else
            result.status = restored.stage == MM_MOVIE_POSITION_READY;
    }
    else
        result.status = order_admission_status(s->admit(s->context, scene, entry->next));
    return result;
}

int mm_preview_session_apply_scene_order(MMPreviewSession *p, const MMMovieSceneJournal *journal,
                                         const MMPreviewSceneOrderServices *services)
{
    const MMMovieSceneOrder *before = mm_preview_session_playback_order(p);
    const MMMovieSceneOrder *after = mm_movie_scene_order_view(&journal->order, &p->playback.directory);
    const MMMovieSceneSlot *old_rows = mm_movie_scene_order_data(before), *rows = mm_movie_scene_order_data(after);
    const MMPreviewLiveStatus *live = &p->live.status;
    MMU32 old = before->count, next = after->count;
    if (live->ready && live->scene && p->live.actor_view == services->actor_view)
    {
        const MMI32 index = p->playback.selected;
        if (index >= 0 && (MMU32)index < before->count && old_rows[index].scene.number == live->asset_number)
            old = (MMU32)index;
        else
            for (old = 0; old < before->count && old_rows[old].scene.number != live->asset_number; ++old)
                ;
    }
    if (old < before->count)
        next = mm_movie_scene_order_index(after, old_rows + old);
    if (next == after->count && (old < before->count || !before->count))
    {
        if (after->count)
        {
            PreviewOrderRecovery entry;
            MMMovieSceneAdmission recovery = {NULL, NULL, admit_order_scene, NULL, NULL};
            const MMU32 *previous = old < before->count ? &entry.prior_scene : NULL;
            int status;
            next = old < after->count ? old : after->count - 1;
            entry.session = p;
            entry.next = journal;
            entry.services = services;
            entry.prior.index = previous ? (MMI32)old : -1;
            entry.prior.frame = live->frame;
            entry.prior_scene = previous ? old_rows[old].scene.number : 0;
            recovery.context = &entry;
            status = mm_movie_scene_admit(rows[next].scene.number, previous, &recovery);
            if (status <= 0)
                return status;
        }
        else if (old < before->count)
            mm_preview_session_clear_scene(p, 0, services->live);
    }
    p->playback.selected = next < after->count ? (MMI32)next : -1;
    mm_preview_session_reset_playback(p);
    return 1;
}

static int stage_scene_actor(const MMPreviewSceneHost *host, MMU32 scene, MMU32 number,
                             const MMMovieSceneJournal *journal, MMI32 frame, void **out)
{
    const MMPreviewLiveServices *services = host->live;
    int result;
    if (services->begin_seek)
        services->begin_seek(services->context);
    result = host->load_actor(services->context, scene, number, journal, out);
    if (result > 0)
        result = services->actor_seek(services->context, *out, frame);
    if (result > 0 && services->healthy && !services->healthy(services->context))
        result = 0;
    return result;
}

typedef struct SceneActorReplacement
{
    MMPreviewLive *live;
    const MMU32 *indices;
    MMU32 count;
    void **actors;
    MMWide clock;
    int swapped;
} SceneActorReplacement;

static void swap_scene_actors(SceneActorReplacement *edit)
{
    MMU32 i;
    for (i = 0; i < edit->count; ++i)
        edit->actors[i] = mm_preview_live_exchange_actor(edit->live, edit->indices ? edit->indices[i] : i, edit->actors[i]);
    edit->swapped = !edit->swapped;
}

static void rollback_scene_actors(void *context)
{
    SceneActorReplacement *edit = context;
    swap_scene_actors(edit);
    edit->live->draw_clock = edit->clock;
}

static int replace_scene_actors(MMPreviewSession *p, const MMU32 *indices, MMU32 count, void **staged,
                                const MMMovieSceneJournal *journal, const MMPreviewSceneHost *host)
{
    MMPreviewLive *live = &p->live;
    const MMPreviewLiveServices *services = host->live;
    const MMU32 scene = live->status.asset_number;
    const MMMovieSceneRange *range = mm_movie_range_journal_find(&journal->ranges, scene);
    const MMI32 first = range ? range->first : live->original_first;
    const MMI32 last = range ? range->last : live->original_last;
    const int bounds_changed = first != live->status.first || last != live->status.last;
    SceneActorReplacement edit = {0};
    MMI32 frame = live->status.frame;
    MMU32 i, prepared = 0;
    int result = 1;

    edit.live = live;
    edit.indices = indices;
    edit.count = count;
    edit.actors = staged;
    edit.clock = live->draw_clock;
    if (frame < first)
        frame = first;
    if (frame > last)
        frame = last;
    for (i = 0; i < count; ++i)
    {
        const MMU32 index = indices ? indices[i] : i;
        const MMPreviewActor *old = mm_preview_live_actor_view(live, index);
        const MMWide clock = live->draw_clock;
        MMPreviewActor *next;
        if (!old)
        {
            result = 0;
            goto done;
        }
        staged[i] = NULL;
        ++prepared;
        result = stage_scene_actor(host, scene, old->number, journal, frame, staged + i);
        if (result <= 0)
            goto done;
        next = (MMPreviewActor *)host->actor_view(staged[i]);
        if (frame == live->status.frame && next && old->state.onStage && next->state.onStage)
        {
            next->draw_order = old->draw_order;
            live->draw_clock = clock;
        }
    }
    swap_scene_actors(&edit);
    if (bounds_changed)
        result = apply_scene_edits(p, scene, journal, 0, services, &edit, rollback_scene_actors);
    else
        mm_preview_session_reset_playback(p);
    if (result <= 0 && edit.swapped)
        rollback_scene_actors(&edit);
    mm_preview_live_refresh_geometry(live);
done:
    if (result <= 0)
        live->draw_clock = edit.clock;
    for (i = 0; i < prepared; ++i)
        if (staged[i])
            services->actor_release(services->context, staged[i]);
    return result;
}

static int can_edit_actors(const MMPreviewLive *live, MMU32 scene, const MMPreviewSceneHost *host)
{
    return live->status.ready && live->status.scene && live->status.asset_number == scene &&
           live->actor_view == host->actor_view;
}

int mm_preview_session_replace_scene_actors(MMPreviewSession *p, MMU32 scene,
                                            const MMMovieSceneJournal *journal, const MMPreviewSceneHost *host)
{
    const MMPreviewLive *live = &p->live;
    const MMU32 count = live->original_actors;
    MMCollectionStorage storage;
    int result = -1;
    if (!count || !can_edit_actors(live, scene, host))
        return 0;
    if (count >= MM_STORAGE_LIMIT / sizeof(void *) ||
        mm_storage_init(&storage, &live->actors.storage.allocator) != MM_STORAGE_OK)
        return -1;
    if (mm_storage_ensure(&storage, count * sizeof(void *), 0, 0) == MM_STORAGE_OK)
        result = replace_scene_actors(p, NULL, count, (void **)storage.buffers[0].data, journal, host);
    mm_storage_dispose(&storage);
    return result;
}

int mm_preview_session_edit_actor(MMPreviewSession *p, MMU32 scene, MMU32 actor,
                                  const MMMovieSceneJournal *journal, int replace, const MMPreviewSceneHost *host)
{
    MMPreviewLive *live = &p->live;
    const MMPreviewLiveServices *services = host->live;
    MMU32 i;
    if (!can_edit_actors(live, scene, host))
        return 0;
    for (i = 0; i < live->actors.count; ++i)
    {
        void *handle = mm_preview_live_actor(live, i);
        const MMPreviewActor *view = mm_preview_live_actor_view(live, i);
        if (view && view->number == actor)
        {
            int result;
            const MMMovieActorPoseEdit *pose;
            if (replace)
            {
                void *staged;
                return replace_scene_actors(p, &i, 1, &staged, journal, host);
            }
            pose = mm_movie_pose_journal_find(&journal->poses, scene, actor);
            result = host->pose_actor(services->context, handle, pose, &p->orbit, (MMI32)i);
            if (result > 0)
                mm_graphics_movie_frames_invalidate(&p->playback.presentation.frames);
            return result;
        }
    }
    return 0;
}

typedef struct SessionSceneLoad
{
    MMPreviewSession *session;
    const MMMovieSceneJournal *journal;
    const MMPreviewSceneHost *host;
    MMMovieSceneSource source;
    MMPreviewOwnedPresentationOutput presentation;
    const MMMovieSceneArchiveEdit *sound;
    const MMMovieSceneArchiveEdit *caption;
    int seek_status;
} SessionSceneLoad;

static void clear_admitted_scene(void *context, int preserve)
{
    const SessionSceneLoad *load = context;
    mm_preview_session_clear_scene(load->session, preserve, load->host->live);
}

static int admit_scene_background(void *context, const MMPreviewAdmissionTag *background, int virtual_scene)
{
    const SessionSceneLoad *load = context;
    const MMTag *requested = NULL;
    MMTag tag;
    int status;
    if (background)
    {
        tag.sid = background->source;
        tag.cache = NULL;
        tag.type = virtual_scene ? MM_BACKGROUND : background->type;
        tag.number = background->number;
        requested = &tag;
    }
    status = mm_preview_session_background(load->session, requested, 0, load->host->background);
    return status == MM_PREVIEW_LIVE_MEMORY ? -1 : status == MM_PREVIEW_LIVE_OK;
}

static int inspect_actor_header(void *context, MMU32 number, MMI32 *first, MMI32 *last)
{
    const SessionSceneLoad *load = context;
    MMActorHeader header;
    if (mm_movie_actor_header(&load->source.graph, number, &header) != MM_MOVIE_OK)
        return 0;
    *first = header.first_frame;
    *last = header.last_frame;
    return 1;
}

static void inspect_actor_range(void *context, void *actor, MMI32 *first, MMI32 *last)
{
    const SessionSceneLoad *load = context;
    const MMPreviewActor *view = load->host->actor_view(actor);
    *first = view->header.first_frame;
    *last = view->header.last_frame;
}

static int admit_scene_actor(void *context, MMU32 number, void **out)
{
    const SessionSceneLoad *load = context;
    return load->host->load_actor(load->host->live->context, load->session->live.status.asset_number,
                                 number, load->journal, out);
}

static void release_admitted_actor(void *context, void *actor)
{
    const SessionSceneLoad *load = context;
    load->host->live->actor_release(load->host->live->context, actor);
}

static int admit_added_actors(void *context)
{
    const SessionSceneLoad *load = context;
    const MMMovieActorMembershipJournal *members = &load->journal->members;
    const MMMovieActorMembership *rows = mm_movie_membership_journal_data(members);
    MMPreviewLive *live = &load->session->live;
    MMU32 i;
    for (i = 0; i < members->count; ++i)
        if (rows[i].membership == MM_ACTOR_MEMBERSHIP_ADDED && rows[i].actor.scene == live->status.asset_number)
        {
            void *actor = NULL;
            int status = admit_scene_actor(context, rows[i].actor.number, &actor);
            if (status > 0 && mm_preview_live_adopt(live, actor) != MM_PREVIEW_LIVE_OK)
                status = -1;
            if (status <= 0)
            {
                if (actor)
                    release_admitted_actor(context, actor);
                return status;
            }
        }
    live->status.reported_actors = live->original_actors = live->actors.count;
    return 1;
}

static int stored_scene_actor_numbers(MMPreviewSession *p, MMU32 scene, const MMMovieSceneJournal *journal,
                                      MMArray *numbers)
{
    MMMovieSceneSource source = mm_preview_session_scene_source(p);
    const MMMovieSceneReader reader = mm_movie_scene_reader(&source);
    MMMovieSceneGroup group = {0};
    MMU32 i;
    int status = reader.group(reader.context, scene, 1, &group);
    if (status != MM_MOVIE_OK)
        return status == MM_MOVIE_MEMORY ? -1 : 0;
    status = 1;
    for (i = 0; i < group.count; ++i)
    {
        MMMovieSceneEvent event;
        MMU32 number;
        reader.event(reader.context, &group, i, &event);
        if (event.kind != MM_SCENE_ADD_ACTOR)
            continue;
        if (!reader.child(reader.context, scene, mm_movie_scene_event_word(&event, 0), MM_SCENE_ACTOR_CHUNK, &number))
        {
            status = 0;
            break;
        }
        if (timing_actor_present(journal, scene, number) && mm_array_add(numbers, &number, 0) != MM_STORAGE_OK)
        {
            status = -1;
            break;
        }
    }
    reader.close(reader.context, &group);
    return status;
}

static int find_sound_actor(MMPreviewSession *p, MMU32 scene, MMI32 actor_id, MMU32 *number, MMI32 *local_source)
{
    const MMMovieSceneJournal *journal = &p->scene_edits.journal;
    const MMMovieActorMembership *members = mm_movie_membership_journal_data(&journal->members);
    const MMMovieSessionGraph graph = mm_movie_cache_graph(p->cache);
    MMCollectionStorage storage;
    MMArray numbers = {0};
    MMU32 i;
    int status, result = MM_SOUND_ARCHIVE_READ_ACTOR;
    *local_source = 0;
    for (i = 0; i < journal->members.count; ++i)
        if (members[i].membership == MM_ACTOR_MEMBERSHIP_ADDED && members[i].actor.scene == scene &&
            members[i].actor.actor_id == actor_id)
        {
            *number = members[i].actor.number;
            if (members[i].kind == MM_MOVIE_ACTOR_PASTED)
                *local_source = members[i].actor.source;
            return MM_SOUND_ARCHIVE_OK;
        }
    if (!graph.access || is_virtual_scene(p, MM_SCENE_CHUNK, scene))
        return result;
    if (mm_storage_init(&storage, &p->live.actors.storage.allocator) != MM_STORAGE_OK)
        return MM_SOUND_ARCHIVE_MEMORY;
    numbers.storage = &storage;
    numbers.width = sizeof(MMU32);
    numbers.free_count = -1;
    status = stored_scene_actor_numbers(p, scene, journal, &numbers);
    if (status < 0)
        result = MM_SOUND_ARCHIVE_MEMORY;
    else if (status)
    {
        const MMU32 *ids = (const MMU32 *)storage.buffers[0].data;
        for (i = 0; i < numbers.count; ++i)
        {
            MMActorHeader header;
            if (mm_movie_actor_header(&graph, ids[i], &header) == MM_MOVIE_OK && header.actor_id == actor_id)
            {
                *number = ids[i];
                result = MM_SOUND_ARCHIVE_OK;
                break;
            }
        }
    }
    mm_storage_dispose(&storage);
    return result;
}

int mm_preview_session_write_actor_sound_draft(MMPreviewSession *p, MMU32 scene, const MMMovieSoundArchiveEdit *edit,
    const MMMovieTimingCue *selected, size_t occurrence, const MMActorTrackArchive *archive, MMPreviewActorSoundDraft *out)
{
    const MMTagServices *tags = mm_tag_local_cache_services();
    MMPreviewActorSoundDraft draft = {0};
    MMActorTrack track = {0};
    const MMActorTrack *mounted;
    MMI32 local_source;
    int status;
    if (!edit->cue || !edit->cue->actor_sound || !selected || selected->actor != edit->cue->actor)
        return MM_SOUND_ARCHIVE_NO_CUE;
    status = find_sound_actor(p, scene, selected->actor, &draft.actor, &local_source);
    if (status != MM_SOUND_ARCHIVE_OK)
        return status;
    mounted = mm_movie_scene_actor_track(&p->scene_edits.journal, scene, draft.actor, &draft.last);
    if (mounted)
    {
        if (!mm_actor_track_clone(&track, mounted, tags))
            return MM_SOUND_ARCHIVE_MEMORY;
        draft.with_route = track.route != NULL;
    }
    else
    {
        MMMovieSessionGraph graph = mm_movie_cache_graph(p->cache);
        MMActorEventServices loader = mm_actor_events_services(NULL);
        void *events;
        int read;
        if (local_source && !mm_preview_session_resolve_graph(p, local_source, MM_ACTOR_CHUNK, draft.actor, &graph))
            return MM_SOUND_ARCHIVE_READ_TRACK;
        read = mm_movie_actor_events(&graph, draft.actor, &loader, &events);
        if (read != MM_MOVIE_OK)
            return read == MM_MOVIE_MEMORY ? MM_SOUND_ARCHIVE_MEMORY : MM_SOUND_ARCHIVE_READ_TRACK;
        track.events = events;
    }
    if (!mm_actor_events_edit_sound(track.events, edit, selected, occurrence, local_source, tags))
        status = MM_SOUND_ARCHIVE_NO_CUE;
    else if (!mm_actor_store_edit_tracks(&track, draft.with_route, archive))
        status = MM_SOUND_ARCHIVE_WRITE_TRACK;
    else
        *out = draft;
    mm_actor_track_dispose(&track, tags);
    return status;
}

static int load_membership_actor(void *context, MMU32 number, void **out)
{
    const SessionSceneLoad *load = (const SessionSceneLoad *)context;
    const MMPreviewLiveStatus *status = &load->session->live.status;
    return stage_scene_actor(load->host, status->asset_number, number, load->journal, status->frame, out);
}

int mm_preview_session_sync_actor_membership(MMPreviewSession *p, const MMMovieSceneJournal *journal, MMI32 *selection,
                                             const MMPreviewSceneHost *host)
{
    MMPreviewLive *live = &p->live;
    const MMU32 scene = live->status.asset_number;
    const MMMovieSceneOrder *order = mm_movie_scene_order_view(&journal->order, &p->playback.directory);
    const MMMovieActorMembership *members = mm_movie_membership_journal_data(&journal->members);
    SessionSceneLoad load;
    MMCollectionStorage storage;
    MMArray numbers = {0};
    MMU32 i;
    int status;
    if (!live->status.ready || !live->status.scene || live->actor_view != host->actor_view)
        return 1;
    if (!mm_movie_scene_order_has(order, scene))
    {
        mm_preview_session_clear_scene(p, 1, host->live);
        if (selection)
            *selection = -1;
        return 2;
    }
    if (mm_storage_init(&storage, &live->actors.storage.allocator) != MM_STORAGE_OK)
        return -1;
    numbers.storage = &storage;
    numbers.width = sizeof(MMU32);
    numbers.free_count = -1;
    status = live->virtual_scene ? 1 : stored_scene_actor_numbers(p, scene, journal, &numbers);
    for (i = 0; status > 0 && i < journal->members.count; ++i)
        if (members[i].membership == MM_ACTOR_MEMBERSHIP_ADDED && members[i].actor.scene == scene &&
            mm_array_add(&numbers, &members[i].actor.number, 0) != MM_STORAGE_OK)
            status = -1;
    if (status > 0)
    {
        load.session = p;
        load.journal = journal;
        load.host = host;
        status = mm_preview_live_reconcile_actors(live, (const MMU32 *)storage.buffers[0].data, numbers.count, &p->orbit,
                                                 selection, host->live, &load, load_membership_actor);
    }
    if (status == 2)
    {
        mm_preview_live_refresh_geometry(live);
        mm_preview_session_reset_playback(p);
    }
    mm_storage_dispose(&storage);
    return status;
}

typedef struct SceneMembershipEdit
{
    MMPreviewSession *session;
    const MMMovieSceneJournal *journal;
    MMI32 *selection;
    const MMPreviewSceneHost *host;
} SceneMembershipEdit;

static int read_membership_track(void *context, const MMMovieActorTrackEdit *edit, MMActorTrack *out)
{
    return read_mounted_track(((const SceneMembershipEdit *)context)->session, edit, out);
}

static int apply_membership_tracks(void *context, const MMMovieActorTrackJournal *tracks)
{
    const SceneMembershipEdit *edit = (const SceneMembershipEdit *)context;
    MMMovieSceneJournal view = *edit->journal;
    view.actor_tracks = *tracks;
    return mm_preview_session_sync_actor_membership(edit->session, &view, edit->selection, edit->host);
}

int mm_preview_session_apply_actor_membership(MMPreviewSession *p, const MMMovieSceneJournal *journal,
                                              const MMMovieActorTrackJournal *tracks, MMI32 *selection,
                                              const MMPreviewSceneHost *host)
{
    MMMovieSceneDefinitions *active = &p->scene_edits.journal.added_scenes;
    MMMovieSceneDefinitions staged;
    SceneMembershipEdit edit;
    int status = -1;
    if (!mm_movie_scene_definitions_init(&staged, &active->storage.allocator))
        return -1;
    if (mm_movie_scene_definitions_copy(&staged, &journal->added_scenes))
    {
        edit.session = p;
        edit.journal = journal;
        edit.selection = selection;
        edit.host = host;
        status = mm_movie_scene_journal_timing_actors(&p->scene_edits.journal, &journal->members, tracks, &edit,
                                                    read_membership_track, apply_membership_tracks);
    }
    if (status > 0)
    {
        const MMMovieSceneDefinitions previous = *active;
        *active = staged;
        staged = previous;
        if (status == 2)
            invalidate_seek_schedule(p);
    }
    mm_movie_scene_definitions_dispose(&staged);
    return status;
}

static int admit_scene_actor_present(void *context, MMU32 scene, MMU32 number)
{
    const SessionSceneLoad *load = context;
    return timing_actor_present(load->journal, scene, number);
}

static int admit_scene_caption(void *context, MMU32 number)
{
    const SessionSceneLoad *load = context;
    MMPreviewCaptionText text = {0};
    const MMPreviewCaptionCodec codec = mm_preview_stored_caption_codec(&text, mm_native_text_host());
    if (load->host->presentation)
        text.bad_string = load->host->presentation->bad_string;
    return mm_preview_presentation_caption(&load->source.graph, number, &codec, &load->presentation);
}

static int admit_first_frame(void *context, MMI32 frame)
{
    const SessionSceneLoad *load = context;
    const MMU32 scene = load->session->live.status.asset_number;
    MMU32 edits;
    int status;
    if (mm_movie_range_journal_find(&load->journal->ranges, scene) ||
        mm_movie_camera_journal_find(&load->journal->cameras, scene, &edits))
        return mm_preview_session_apply_scene_edits(load->session, scene, load->journal, 1, load->host->live);
    status = mm_preview_session_seek_frame(load->session, frame, load->host->live);
    return status == MM_PREVIEW_LIVE_SEEK_MEMORY ? -1 : status == MM_PREVIEW_LIVE_OK;
}

static int admission_healthy(void *context)
{
    const MMPreviewLiveServices *live = ((const SessionSceneLoad *)context)->host->live;
    return !live->healthy || live->healthy(live->context);
}

static void admit_scene_transition(void *context, MMI32 kind)
{
    const SessionSceneLoad *load = context;
    load->presentation.transition(load->presentation.context, kind);
}

static int admit_scene_presentation(void *context, const MMMovieSceneEvent *event)
{
    const SessionSceneLoad *load = context;
    const MMPreviewOwnedPresentationOutput *out = &load->presentation;
    return load->sound && event->kind == MM_SCENE_PLAY_SOUND ? 1 :
        mm_preview_presentation_sound_event(event, out->context, out->pause, out->cue);
}

static int inspect_scene_props(void *context)
{
    const SessionSceneLoad *load = context;
    const int status = mm_preview_live_sync(&load->session->live, load->host->live);
    return status == MM_PREVIEW_LIVE_MEMORY ? -1 : status == MM_PREVIEW_LIVE_OK;
}

static int inspect_first_frame(void *context, MMI32 frame)
{
    SessionSceneLoad *load = context;
    load->seek_status = mm_preview_session_seek_frame(load->session, frame, load->host->live);
    return load->seek_status == MM_PREVIEW_LIVE_OK;
}

static int admit_scene_asset(MMPreviewSession *p, MMU32 type, MMU32 number, int preserve,
                             const MMMovieSceneJournal *journal, const MMPreviewSceneHost *host)
{
    MMPreviewAdmission admission = {0};
    MMPreviewAdmissionServices services = {0};
    MMPreviewPresentation presentation = playback_presentation(p);
    const MMPreviewLiveScene *definition = journal ? mm_movie_scene_added(journal, number) : NULL;
    SessionSceneLoad load = {0};
    int status;
    if (!definition && type == MM_SCENE_CHUNK)
        definition = mm_preview_live_scene(&p->live, number);
    if (journal)
    {
        if (!p->running || ((!p->assets.reader || !p->cache) && !definition))
            return MM_PREVIEW_ADMIT_CACHE;
        if (!mm_movie_scene_order_has(&journal->order, number))
            return MM_PREVIEW_ADMIT_SCENE_HEADER;
    }
    admission.live = &p->live;
    admission.type = type;
    admission.number = number;
    admission.cache = p->cache != NULL;
    load.session = p;
    load.journal = journal;
    load.host = host;
    load.source = mm_preview_session_scene_source(p);
    load.presentation = mm_preview_presentation_output(&presentation);
    services.context = &load;
    services.allocator = &p->live.actors.storage.allocator;
    services.clear = clear_admitted_scene;
    services.background = admit_scene_background;
    services.background_override = host->background_override;
    services.healthy = admission_healthy;
    services.scene = mm_movie_scene_reader(&load.source);
    services.actor_load = admit_scene_actor;
    services.actor_release = release_admitted_actor;
    services.definition = definition;
    if (journal)
    {
        load.sound = mm_movie_scene_archive_journal_find(&p->scene_sounds, number);
        load.caption = mm_movie_scene_archive_journal_find(&p->scene_captions, number);
        services.transition = admit_scene_transition;
        services.caption = load.caption ? NULL : admit_scene_caption;
        services.presentation = admit_scene_presentation;
        services.actor_in_scene = admit_scene_actor_present;
        services.sync = admit_added_actors;
        services.seek = admit_first_frame;
    }
    else
    {
        services.actor_header = inspect_actor_header;
        services.actor_range = inspect_actor_range;
        services.sync = inspect_scene_props;
        services.seek = inspect_first_frame;
    }
    p->has_missing_resource = 0;
    p->live.actor_view = host->actor_view;
    p->live.model_faces = host->model_faces;
    if (host->presentation && host->presentation->begin)
        host->presentation->begin();
    status = mm_preview_admit(&admission, preserve, &services);
    if (!journal)
    {
        admission.seek_status = load.seek_status;
        if (host->diagnostic)
            *host->diagnostic = admission;
        return status;
    }
    if (status == MM_PREVIEW_ADMIT_OK && load.sound)
    {
        const int sound_status = active_frame_sounds(p, number, load.sound, load.presentation.context, load.presentation.cue);
        if (sound_status <= 0)
            status = sound_status < 0 ? MM_PREVIEW_ADMIT_MEMORY : MM_PREVIEW_ADMIT_FRAME_READ;
    }
    if (status == MM_PREVIEW_ADMIT_OK && load.caption)
    {
        const int caption_status = effective_scene_captions(p, number, load.caption, host->presentation, &load.presentation);
        if (caption_status <= 0)
            status = caption_status < 0 ? MM_PREVIEW_ADMIT_MEMORY : MM_PREVIEW_ADMIT_CAPTION;
    }
    if (status == MM_PREVIEW_ADMIT_OK && publish_playback_presentation(p) < 0)
        status = MM_PREVIEW_ADMIT_MEMORY;
    if (status != MM_PREVIEW_ADMIT_OK)
        mm_preview_session_clear_scene(p, 0, host->live);
    if (host->diagnostic)
        *host->diagnostic = admission;
    return status;
}

int mm_preview_session_admit_scene(MMPreviewSession *p, MMU32 scene, int preserve,
                                   const MMMovieSceneJournal *journal, const MMPreviewSceneHost *host)
{
    return admit_scene_asset(p, MM_SCENE_CHUNK, scene, preserve, journal, host);
}

int mm_preview_session_inspect_asset(MMPreviewSession *p, MMU32 type, MMU32 number, int preserve,
                                     const MMPreviewSceneHost *host)
{
    if (type != MM_SCENE_CHUNK && type != MM_ACTOR_CHUNK && type != MM_BACKGROUND)
        return MM_PREVIEW_ADMIT_UNSUPPORTED;
    return admit_scene_asset(p, type, number, preserve, NULL, host);
}

static int timing_added_actors(const MMPreviewSession *p, MMU32 scene,
                               const MMPreviewOwnedPresentationOutput *out)
{
    const MMMovieSceneJournal *journal = &p->scene_edits.journal;
    const MMMovieActorMembership *members = mm_movie_membership_journal_data(&journal->members);
    MMU32 i;
    int status = 1;
    for (i = 0; i < journal->members.count && status > 0; ++i)
        if (members[i].membership == MM_ACTOR_MEMBERSHIP_ADDED && members[i].actor.scene == scene)
        {
            const MMU32 number = members[i].actor.number;
            const MMI32 source = members[i].kind == MM_MOVIE_ACTOR_PASTED ? members[i].actor.source : 0;
            const MMActorEventTable *events = timing_actor_events(journal, scene, number);
            void *draft = NULL;
            if (source && !events)
            {
                MMResourceManager *manager = mm_source_registered_manager(&p->sources, source);
                MMResourceCache *cache = manager ? mm_resource_manager_find_file(manager, MM_ACTOR_CHUNK, number, 0) : NULL;
                const MMMovieSessionGraph graph = mm_movie_cache_graph(cache);
                MMActorEventServices loader = mm_actor_events_services(NULL);
                const int read = cache ? mm_movie_actor_events(&graph, number, &loader, &draft) : MM_MOVIE_IO;
                if (read != MM_MOVIE_OK)
                    return read == MM_MOVIE_MEMORY ? -1 : 0;
                events = (const MMActorEventTable *)draft;
            }
            if (events)
                status = mm_preview_actor_track_cues(events, members[i].actor.actor_id, source, out->context, out->cue);
            if (draft)
                mm_actor_events_release((MMActorEventTable *)draft);
        }
    return status;
}

static int present_virtual_scene(const MMPreviewSession *p, MMU32 scene, int include_actors, int include_captions,
                                  const MMPreviewSessionPresentationHost *host,
                                  const MMPreviewOwnedPresentationOutput *out)
{
    const MMMovieSceneArchiveEdit *sound = mm_movie_scene_archive_journal_find(&p->scene_sounds, scene);
    const MMMovieSceneArchiveEdit *caption = mm_movie_scene_archive_journal_find(&p->scene_captions, scene);
    int status = sound ? active_frame_sounds(p, scene, sound, out->context, out->cue) : 1;
    if (status > 0 && caption && include_captions)
        status = effective_scene_captions(p, scene, caption, host, out);
    return status > 0 && include_actors ? timing_added_actors(p, scene, out) : status;
}

static int session_presentation(const MMPreviewSession *p, MMU32 type, MMU32 number, int mode, int unselected,
                                const MMPreviewSessionPresentationHost *host,
                                const MMPreviewOwnedPresentationOutput *out)
{
    const int timing = mode == MM_PREVIEW_PRESENTATION_TIMING || mode == MM_PREVIEW_PRESENTATION_AUDIO_TIMING;
    const int scene = type == MM_SCENE_CHUNK;
    const MMMovieSceneJournal *journal = &p->scene_edits.journal;
    const int virtual_scene = is_virtual_scene(p, type, number);
    const int use_journal = timing && !out->actor_events;
    const int include_captions = mode == MM_PREVIEW_PRESENTATION_SCENE || mode == MM_PREVIEW_PRESENTATION_TIMING;
    const MMMovieSceneArchiveEdit *draft = scene ? mm_movie_scene_archive_journal_find(&p->scene_sounds, number) : NULL;
    const MMMovieSceneArchiveEdit *caption = scene ? mm_movie_scene_archive_journal_find(&p->scene_captions, number) : NULL;
    MMMovieSessionGraph graph, frames;
    MMPreviewCaptionText text = {0};
    MMPreviewCaptionCodec codec;
    MMPreviewActorEventEdits edits = {NULL, timing_actor_events, timing_actor_present};
    MMPreviewOwnedPresentationOutput output;
    int status;
    if (timing || virtual_scene || !scene || !p->live.status.ready)
        out->reset(out->context);
    if (virtual_scene)
        return present_virtual_scene(p, number, use_journal, include_captions, host, out);
    if (!scene || (!p->live.status.ready && !unselected))
        return 0;
    graph = mm_movie_cache_graph(p->cache);
    if (!p->assets.reader || !graph.access)
    {
        out->reset(out->context);
        return 0;
    }
    if (host)
    {
        if (host->begin)
            host->begin();
        text.bad_string = host->bad_string;
    }
    codec = mm_preview_stored_caption_codec(&text, mm_native_text_host());
    if (draft && !draft_scene_graph(p, draft, MM_SCENE_FRAME_GROUP, &frames))
        return 0;
    output = *out;
    if (caption)
        output.caption = NULL;
    if (use_journal)
    {
        edits.context = journal;
        output.actor_events = &edits;
    }
    status = mm_preview_presentation_owned(&graph, number, mode != MM_PREVIEW_PRESENTATION_SCENE,
        mode == MM_PREVIEW_PRESENTATION_TIMING, &codec, draft ? &frames : NULL, draft ? draft->chunk : 0, &output);
    if (status > 0 && caption && include_captions)
        status = effective_scene_captions(p, number, caption, host, out);
    return status > 0 && use_journal ? timing_added_actors(p, number, out) : status;
}

int mm_preview_session_presentation(const MMPreviewSession *p, MMU32 type, MMU32 number, int mode,
                                     const MMPreviewSessionPresentationHost *host,
                                     const MMPreviewOwnedPresentationOutput *out)
{
    return session_presentation(p, type, number, mode, 0, host, out);
}

int mm_preview_session_load_playback_presentation(MMPreviewSession *p, const MMPreviewSessionPresentationHost *host)
{
    MMPreviewPresentation presentation = playback_presentation(p);
    const MMPreviewOwnedPresentationOutput out = mm_preview_presentation_output(&presentation);
    const MMPreviewLiveStatus *view = &p->live.status;
    int status = mm_preview_session_presentation(p, view->asset_type, view->asset_number,
                                                 MM_PREVIEW_PRESENTATION_SCENE, host, &out);
    mm_caption_raster_clear(&p->caption_rasters);
    if (status > 0)
        status = publish_playback_presentation(p);
    if (status <= 0)
        mm_preview_presentation_clear(&presentation);
    return status;
}

int mm_preview_session_thumbnail(const MMPreviewSession *p, MMU32 type, MMU32 number, void (*begin)(void),
                                  void *context, MMSceneThumbnailImage *image)
{
    MMSceneThumbnailPreview preview;
    if (is_virtual_scene(p, type, number))
        return MM_SCENE_THUMBNAIL_OK;
    if (!p->assets.reader || type != MM_SCENE_CHUNK)
        return MM_SCENE_THUMBNAIL_ARGUMENT;
    if (begin)
        begin();
    preview.archive = p->assets.reader;
    preview.resources = p->resources.reader;
    preview.palette = p->palette;
    preview.context = context;
    preview.image = image;
    return mm_scene_thumbnail_preview(number, &preview);
}

typedef struct SessionSound
{
    MMPreviewSession *session;
    const MMPreviewAudioServices *audio;
    void (*source)(void *, MMI32);
} SessionSound;

static void sound_source(void *context, MMI32 source)
{
    const SessionSound *sound = context;
    sound->source(sound->audio->context, source);
}

static int resolve_sound(void *context, MMI32 source, MMU32 type, MMU32 number, MMMovieSessionGraph *out)
{
    const SessionSound *sound = context;
    return mm_preview_session_resolve_graph(sound->session, source, type, number, out);
}

int mm_preview_session_sound(MMPreviewSession *p, const MMPreviewCue *cue, const MMPreviewAudioServices *audio,
                             void (*source)(void *, MMI32), MMU32 *resolved)
{
    const int ready = p->live.status.ready || (p->running && cue->scene_type == MM_SCENE_CHUNK);
    SessionSound sound;
    MMPreviewSoundServices services = {NULL, sound_source, resolve_sound};
    MMChunkAccess chunks;
    const MMChunkAccess *movie = NULL;
    if (p->assets.reader)
    {
        const MMMovieSessionGraph graph = mm_movie_cache_graph(p->cache);
        graph.access(graph.context, &chunks);
        movie = &chunks;
    }
    sound.session = p;
    sound.audio = audio;
    sound.source = source;
    services.context = &sound;
    return mm_preview_sound(cue, ready, p->live.status.asset_number, movie, resolved, &services, audio);
}

static void owned_sound_source(void *context, MMI32 source)
{
    ((MMPreviewOwnedAudio *)context)->source = source;
}

int mm_preview_session_sound_owned(MMPreviewSession *p, const MMPreviewCue *cue, MMPreviewOwnedAudio *out,
                                    MMU32 *resolved)
{
    const MMPreviewAudioServices audio = mm_preview_owned_audio_services(out);
    MMU32 number;
    return mm_preview_session_sound(p, cue, &audio, owned_sound_source, resolved ? resolved : &number);
}

static size_t sound_timing_slot(const SoundTiming *entries, size_t capacity, const SoundTiming *key)
{
    MMU32 hash = ((MMU32)key->source ^ key->type) * 16777619U;
    size_t slot, mask = capacity - 1;
    hash = (hash ^ key->number) * 16777619U;
    hash = (hash ^ key->child) * 16777619U;
    hash = (hash ^ key->scene) * 16777619U;
    slot = (hash ^ (hash >> 16)) & mask;
    while (entries[slot].type)
    {
        const SoundTiming *entry = entries + slot;
        if (entry->source == key->source && entry->type == key->type && entry->number == key->number &&
            entry->child == key->child && entry->scene == key->scene)
            break;
        slot = (slot + 1) & mask;
    }
    return slot;
}

static int cache_sound_timing(SoundTimings *cache, const SoundTiming *value)
{
    size_t slot, i, capacity;
    SoundTiming *entries;
    if (cache->count == cache->capacity / 2)
    {
        if (cache->capacity > (size_t)-1 / (2 * sizeof(*entries)))
            return 0;
        capacity = cache->capacity ? cache->capacity * 2 : 32;
        entries = (SoundTiming *)calloc(capacity, sizeof(*entries));
        if (!entries)
            return 0;
        for (i = 0; i < cache->capacity; ++i)
            if (cache->entries[i].type)
                entries[sound_timing_slot(entries, capacity, cache->entries + i)] = cache->entries[i];
        free(cache->entries);
        cache->entries = entries;
        cache->capacity = capacity;
    }
    slot = sound_timing_slot(cache->entries, cache->capacity, value);
    cache->entries[slot] = *value;
    ++cache->count;
    return 1;
}

int mm_preview_session_sound_timing(MMPreviewSession *p, const MMPreviewCue *cue, void *measure_context,
                                    MMPreviewWaveMeasure *measure, MMMovieAudioTiming *out)
{
    SoundTimings *cache = p->playback.sound_timings;
    SoundTiming value = {0};
    MMPreviewOwnedAudio audio = {0};
    size_t slot;
    int read, status;
    if (cue->silent)
    {
        memset(out, 0, sizeof(*out));
        out->kind = MM_SOUND_CLIP_SILENT;
        return 1;
    }
    if (cache && (cache->measure != measure || cache->context != measure_context))
    {
        clear_sound_timings(p);
        cache = NULL;
    }
    value.source = cue->source;
    value.type = cue->type;
    value.number = cue->number;
    if (!cue->source && p->assets.reader)
    {
        value.child = cue->child;
        value.scene = cue->scene_type == MM_SCENE_CHUNK ? cue->scene_number : p->live.status.asset_number;
    }
    if (cache && cache->capacity && value.type &&
        (p->live.status.ready || (p->running && cue->scene_type == MM_SCENE_CHUNK)))
    {
        slot = sound_timing_slot(cache->entries, cache->capacity, &value);
        if (cache->entries[slot].type)
        {
            *out = cache->entries[slot].audio;
            return 1;
        }
    }
    read = mm_preview_session_sound_owned(p, cue, &audio, NULL);
    status = mm_preview_owned_audio_timing(&audio, read > 0, measure_context, measure, &value.audio);
    mm_preview_owned_audio_dispose(&audio);
    if (read == -1 || read == -2)
        return read;
    if (status < 0)
        return status;
    if (read > 0 && value.type)
    {
        if (!cache)
        {
            cache = (SoundTimings *)calloc(1, sizeof(*cache));
            if (!cache)
                return -1;
            cache->measure = measure;
            cache->context = measure_context;
            p->playback.sound_timings = cache;
        }
        if (!cache_sound_timing(cache, &value))
            return -1;
    }
    *out = value.audio;
    return 1;
}

typedef struct SessionFrameEntry
{
    const MMPreviewSession *session;
    void *context;
    MMPreviewSoundPlay *play;
    int actor_failure;
} SessionFrameEntry;

static int collect_frame_actor_cues(void *context, void *output, MMPreviewCueSink *cue)
{
    SessionFrameEntry *entry = context;
    entry->actor_failure = !mm_preview_live_visit_cues(&entry->session->live, output, cue);
    return !entry->actor_failure;
}

static int play_frame_cue(void *context, const MMPreviewCue *cue, MMAudioCounter offset)
{
    const SessionFrameEntry *entry = context;
    return entry->play(entry->context, cue, offset);
}

int mm_preview_session_enter_playback_frame(MMPreviewSession *p, MMI32 frame, int restore_music, double fps,
                                             void *context, MMPreviewSoundPlay *play, MMPolledFrameWait *wait)
{
    SessionFrameEntry entry = {0};
    MMPreviewSceneSoundServices services = {0};
    int status;
    entry.session = p;
    entry.context = context;
    entry.play = play;
    services.context = &entry;
    if (play)
    {
        services.actors = collect_frame_actor_cues;
        services.play = play_frame_cue;
    }
    status = mm_preview_scene_sound_enter(&p->playback.sound, frame, restore_music, fps, &services, wait);
    return entry.actor_failure ? -1 : status;
}

static int play_session_cue(void *context, const MMPreviewCue *cue, MMAudioCounter offset)
{
    MMPreviewSession *p = context;
    const MMPreviewPlaybackAudio *audio = &p->playback.audio;
    return audio->play(audio->context, p, cue, offset);
}

typedef struct SeekAnalysis
{
    MMPreviewSession *session;
    const MMPreviewSeekAnalysis *input;
    int presentation_status;
    int timing_status;
} SeekAnalysis;

static int read_seek_scene(void *context, size_t index, MMMovieTimingRange *range,
                           const MMPreviewOwnedPresentationOutput *sink)
{
    SeekAnalysis *read = context;
    const MMPreviewSeekAnalysis *input = read->input;
    MMMovieSessionScene scene;
    const int mode = input->fonts && input->fonts->face ? MM_PREVIEW_PRESENTATION_TIMING : MM_PREVIEW_PRESENTATION_AUDIO_TIMING;
    if (index >= input->order->count || !mm_movie_scene_order_at(input->order, input->ranges, (MMU32)index, &scene))
        return 0;
    if (input->added && mm_movie_scene_definitions_find(input->added, scene.number))
    {
        sink->reset(sink->context);
        read->presentation_status = present_virtual_scene(read->session, scene.number, 1,
                                                           mode == MM_PREVIEW_PRESENTATION_TIMING, NULL, sink);
    }
    else
        read->presentation_status = session_presentation(read->session, MM_SCENE_CHUNK, scene.number, mode, 1, NULL, sink);
    if (read->presentation_status <= 0)
        return 0;
    range->chunk = scene.number;
    range->first = scene.first_frame;
    range->last = scene.last_frame;
    return 1;
}

static int read_seek_cue(void *context, const MMPreviewCue *cue, MMMovieAudioTiming *out)
{
    SeekAnalysis *read = context;
    const MMPreviewSeekAnalysis *input = read->input;
    read->timing_status = mm_preview_session_sound_timing(read->session, cue, input->context, input->measure_wave, out);
    return read->timing_status;
}

int mm_preview_session_extend_seek_schedule(MMPreviewSession *p, MMMovieSoundSchedule *schedule, size_t count,
                                            const MMPreviewSeekAnalysis *input, int *layout_status)
{
    const MMTag missing = p->missing_resource;
    const int had_missing = p->has_missing_resource;
    SeekAnalysis read;
    MMPreviewSoundAnalysis source = {NULL, NULL, read_seek_scene, read_seek_cue};
    int status;
    if (layout_status)
        *layout_status = 0;
    if (!schedule)
    {
        const double fps = p->playback.presentation.clock.pacer.fps;
        if (!p->playback.schedule && mm_preview_sound_schedule_stage(NULL, fps, NULL, NULL, &p->playback.schedule) !=
            MM_SOUND_REFRAME_OK)
            return MM_SOUND_COLLECT_MEMORY;
        schedule = p->playback.schedule;
    }
    read.session = p;
    read.input = input;
    read.presentation_status = 0;
    read.timing_status = 0;
    source.context = &read;
    source.fonts = input->fonts;
    status = mm_preview_sound_schedule_extend(schedule, count, &source, layout_status);
    p->missing_resource = missing;
    p->has_missing_resource = had_missing;
    return read.presentation_status == -1 || read.timing_status == -1 ? MM_SOUND_COLLECT_MEMORY : status;
}

int mm_preview_session_restore_audio(MMPreviewSession *p)
{
    MMPreviewSessionPlayback *playback = &p->playback;
    const MMI32 frame = p->live.publication.frame;
    size_t scene;
    if (!playback->audio.play || !playback->audio.measure_wave)
        return 1;
    if (playback->selected < 0 || (MMU32)playback->selected >= mm_preview_session_playback_order(p)->count)
        return 0;
    scene = (size_t)playback->selected;
    if (!scene && frame == p->live.status.first)
        return 1;
    if (mm_movie_sound_schedule_size(playback->schedule) <= scene)
    {
        MMPreviewSeekAnalysis input = {NULL, NULL, NULL, NULL, NULL, NULL};
        input.order = mm_preview_session_playback_order(p);
        input.ranges = &p->scene_edits.journal.ranges;
        input.fonts = &p->caption_fonts;
        input.context = playback->audio.context;
        input.measure_wave = playback->audio.measure_wave;
        if (mm_preview_session_extend_seek_schedule(p, NULL, scene + 1, &input, NULL) != MM_SOUND_COLLECT_OK)
            return 0;
    }
    return mm_preview_playback_restore_audio(&playback->presentation, playback->schedule, scene, frame,
                                             p, play_session_cue) == 1;
}

static void publish_scene_selection(MMPreviewSession *p, MMI32 index, int keep_audio, int reset_playback)
{
    MMPreviewSessionPlayback *playback = &p->playback;
    playback->selected = index;
    if (reset_playback)
        mm_preview_playback_reset(&playback->presentation, &p->captions, keep_audio);
    mm_polled_movie_reset(&playback->presentation.cursor, keep_audio);
}

typedef struct PreviewDocumentEntry
{
    MMPreviewSession *session;
    const MMPreviewDocumentSelection *selection;
    MMI32 index;
    int initial, keep_framing, keep_audio, automatic;
} PreviewDocumentEntry;

static int leave_document_scene(void *context)
{
    const PreviewDocumentEntry *entry = context;
    MMPreviewSession *p = entry->session;
    const MMPreviewDocumentSelection *selection = entry->selection;
    if (entry->automatic)
        select_audio(p, entry->keep_audio);
    if (!entry->initial)
    {
        p->playback.selected = -1;
        selection->objects->count = 0;
        selection->clear_view(selection->context);
        if (!entry->keep_audio)
            mm_preview_session_stop_playback(p);
    }
    return 1;
}

static MMMovieOpeningFrameResult admit_document_scene(void *context, MMU32 scene, int restoring)
{
    const PreviewDocumentEntry *entry = context;
    MMPreviewSession *p = entry->session;
    const MMPreviewDocumentSelection *selection = entry->selection;
    MMMovieOpeningFrameResult result = {0, 0};
    int status;
    (void)restoring;
    result.status = selection->admit(selection->context, scene, entry->keep_framing);
    if (result.status <= 0)
        return result;
    if (!entry->initial && !entry->keep_framing)
        selection->reset_framing(selection->context);
    if (!entry->automatic)
        mm_preview_session_select_playback_view(p, entry->keep_audio);
    status = mm_preview_object_rows_capture(selection->objects, &p->live);
    if (status != MM_STORAGE_OK)
    {
        if (selection->capture_failed)
            selection->capture_failed(selection->context, status);
        result.status = -1;
        return result;
    }
    result.status = selection->read_sounds(selection->context, entry->index);
    return result;
}

static void commit_document_scene(void *context)
{
    const PreviewDocumentEntry *entry = context;
    publish_scene_selection(entry->session, entry->index, entry->keep_audio, entry->automatic);
}

static int select_document_scene(MMPreviewSession *p, const MMMovieSceneOrder *order, MMI32 index,
                                  unsigned flags, int automatic, const MMPreviewDocumentSelection *selection)
{
    PreviewDocumentEntry entry;
    MMMovieSceneAdmission admission = {NULL, leave_document_scene, admit_document_scene, NULL, commit_document_scene};
    int status;
    if (index < 0 || (MMU32)index >= order->count)
        return 0;
    entry.session = p;
    entry.selection = selection;
    entry.index = index;
    entry.initial = (flags & MM_MOVIE_SCENE_INITIAL) != 0;
    entry.keep_framing = (flags & MM_MOVIE_SCENE_KEEP_FRAMING) != 0;
    entry.keep_audio = !entry.initial && (flags & MM_MOVIE_SCENE_KEEP_AUDIO);
    entry.automatic = automatic;
    admission.context = &entry;
    status = mm_movie_scene_admit(mm_movie_scene_order_data(order)[index].scene.number, NULL, &admission);
    if (!entry.initial && !status)
        mm_preview_session_stop_playback(p);
    return status > 0 ? 1 : status;
}

int mm_preview_session_select_document_scene(MMPreviewSession *p, const MMMovieSceneOrder *order, MMI32 index,
                                             unsigned flags, const MMPreviewDocumentSelection *selection)
{
    return select_document_scene(p, order, index, flags, 0, selection);
}

typedef struct PreviewArchiveEntry
{
    MMPreviewSession *session;
    void *context;
    MMPreviewPlaybackSelect *select;
    MMI32 index;
    int continuing, status;
} PreviewArchiveEntry;

static int leave_archive_scene(void *context)
{
    const PreviewArchiveEntry *entry = context;
    select_audio(entry->session, entry->continuing);
    return 1;
}

static MMMovieOpeningFrameResult admit_archive_scene(void *context, MMU32 scene, int restoring)
{
    PreviewArchiveEntry *entry = context;
    MMMovieOpeningFrameResult result = {0, 0};
    (void)restoring;
    entry->status = entry->select(entry->context, entry->index, scene, entry->continuing);
    result.status = entry->status == MM_PREVIEW_ADMIT_OK;
    return result;
}

static void commit_archive_scene(void *context)
{
    const PreviewArchiveEntry *entry = context;
    publish_scene_selection(entry->session, entry->index, entry->continuing, 1);
}

static int select_playback_scene(MMPreviewSession *p, MMI32 index, int continuing,
                                 const MMMovieSceneOrder *order, void *context, MMPreviewPlaybackSelect *select)
{
    PreviewArchiveEntry entry;
    MMMovieSceneAdmission admission = {NULL, leave_archive_scene, admit_archive_scene, NULL, commit_archive_scene};
    if (index < 0 || (MMU32)index >= order->count || !select)
        return MM_PREVIEW_ADMIT_SCENE_HEADER;
    entry.session = p;
    entry.context = context;
    entry.select = select;
    entry.index = index;
    entry.continuing = continuing;
    entry.status = MM_PREVIEW_ADMIT_SCENE_HEADER;
    admission.context = &entry;
    mm_movie_scene_admit(mm_movie_scene_order_data(order)[index].scene.number, NULL, &admission);
    return entry.status;
}

int mm_preview_session_playback_select(MMPreviewSession *p, MMI32 index, void *context, MMPreviewPlaybackSelect *select)
{
    const int status = mm_preview_session_load_playback_order(p);
    return status == MM_PREVIEW_ADMIT_OK ?
        select_playback_scene(p, index, 0, mm_preview_session_playback_order(p), context, select) : status;
}

typedef struct SessionPlaybackUpdate
{
    MMPreviewSession *session;
    const MMPreviewPlaybackHost *host;
    const MMMovieSceneOrder *order;
    int memory;
} SessionPlaybackUpdate;

static int enter_playback_frame(void *context, MMI32 frame, int restore_music, double fps, MMPolledFrameWait *wait)
{
    SessionPlaybackUpdate *update = context;
    MMPreviewSession *p = update->session;
    const int status = mm_preview_session_enter_playback_frame(p, frame, restore_music, fps, p,
        p->playback.audio.play ? play_session_cue : 0, wait);
    update->memory = status < 0;
    return status > 0;
}

static int playback_sound_pending(void *context)
{
    const MMPreviewSession *p = ((const SessionPlaybackUpdate *)context)->session;
    const MMPreviewPlaybackAudio *audio = &p->playback.audio;
    return audio->pending && audio->pending(audio->context);
}

static void update_playback_audio(void *context, int playing)
{
    const MMPreviewSession *p = ((const SessionPlaybackUpdate *)context)->session;
    const MMPreviewPlaybackAudio *audio = &p->playback.audio;
    if (audio->update)
        audio->update(audio->context, playing);
}

static int playback_caption_status(void *context, int status)
{
    const MMPreviewPlaybackHost *host = ((const SessionPlaybackUpdate *)context)->host;
    if (status && host->caption_layout_status)
        *host->caption_layout_status = status;
    return status == 0;
}

static int poll_playback(void *context, int playing, double elapsed, int click, int *advance)
{
    const SessionPlaybackUpdate *session = context;
    MMPreviewSession *p = session->session;
    MMPreviewFramePollServices services = {
        0, 0, update_playback_audio, enter_playback_frame, playback_caption_status, playback_sound_pending};
    MMPolledPlaybackUpdate update;
    int status;
    services.context = context;
    services.fonts = session->host->fonts ? session->host->fonts : p->caption_fonts.face ? &p->caption_fonts : NULL;
    status = mm_preview_playback_poll_frame(&p->playback.presentation, &p->captions, p->live.publication.frame,
                                            playing, elapsed, click, &services, &update);
    if (status && update.scroll_step && session->host->present_outgoing)
        mm_graphics_movie_frames_invalidate(&p->playback.presentation.frames);
    *advance = update.advance;
    return status;
}

static void playback_position(void *context, MMPlaybackPosition *position, MMI32 *first)
{
    const SessionPlaybackUpdate *update = context;
    const MMPreviewSession *p = update->session;
    position->scene = p->playback.selected;
    position->sceneCount = (MMI32)update->order->count;
    position->frame = p->live.publication.frame;
    position->lastFrame = p->live.status.last;
    position->transition = p->playback.sound.transition;
    *first = p->live.status.first;
}

static int prepare_outgoing(void *context, MMI32 index)
{
    const SessionPlaybackUpdate *update = context;
    const MMPreviewSession *p = update->session;
    const MMPreviewSessionPlayback *playback = &p->playback;
    const MMPreviewPlaybackHost *host = update->host;
    return (playback->presentation.frames.presented_scene == index && playback->presented_frame == p->live.publication.frame) ||
           (host->present_outgoing && host->present_outgoing(host->context));
}

static int playback_effect(void *context, MMPolledMovieEffect effect, MMI32 value)
{
    SessionPlaybackUpdate *update = context;
    MMPreviewSession *p = update->session;
    MMPreviewSessionPlayback *playback = &p->playback;
    const MMPreviewPlaybackHost *host = update->host;
    switch (effect)
    {
    case MM_POLLED_MOVIE_CANCEL_PREVIEWS:
        return !host->cancel_previews || host->cancel_previews(host->context);
    case MM_POLLED_MOVIE_RESTORE_AUDIO:
        if (host->prepare_audio)
        {
            const MMI32 selected = playback->selected;
            int status;
            if (!host->prepare_audio(host->context, selected))
                return 0;
            if (!playback->audio.play)
                return 1;
            status = mm_preview_playback_restore_audio(&playback->presentation, playback->schedule, (size_t)selected,
                                                         p->live.publication.frame, p, play_session_cue);
            update->memory = status < 0;
            return status > 0;
        }
        return mm_preview_session_restore_audio(p);
    case MM_POLLED_MOVIE_SET_FRAME:
        return host->seek_frame(host->context, value);
    case MM_POLLED_MOVIE_REWIND:
        if (!host->seek_frame(host->context, value))
            return 0;
        reset_playback_after_seek(p);
        break;
    case MM_POLLED_MOVIE_SELECT_SCENE:
        if (host->document_selection)
            return select_document_scene(p, update->order, value, MM_MOVIE_SCENE_KEEP_FRAMING | MM_MOVIE_SCENE_KEEP_AUDIO,
                                          1, host->document_selection) > 0;
        return select_playback_scene(p, value, 1, update->order, host->context, host->select_scene) == MM_PREVIEW_ADMIT_OK;
    case MM_POLLED_MOVIE_STOP:
        mm_preview_session_stop_playback(p);
        break;
    default:
        break;
    }
    return 1;
}

int mm_preview_session_playback_update(MMPreviewSession *p, int playing, int loop_scene, double elapsed, int click,
                                       const MMPreviewPlaybackHost *host, MMPolledMovieResult *result)
{
    MMPreviewSessionPlayback *playback = &p->playback;
    SessionPlaybackUpdate update = {0};
    MMPreviewMoviePollServices services = {{NULL, poll_playback, playback_position, playback_effect}, {0}, prepare_outgoing, NULL};
    const MMMovieSceneOrder *order;
    const MMMovieSceneSlot *rows;
    MMU32 index;
    int status;
    if (!result)
        return MM_POLLED_MOVIE_INVALID;
    memset(result, 0, sizeof(*result));
    if (host && host->caption_layout_status)
        *host->caption_layout_status = 0;
    if (!host || !host->seek_frame || !p->live.status.ready || p->live.publication.phase != MM_MOVIE_FRAME_COMMITTED ||
        !(elapsed >= 0 && elapsed <= DBL_MAX))
        return MM_POLLED_MOVIE_INVALID;
    if (!host->order && playback->selected < 0 && !mm_preview_session_playback_order(p)->ready &&
        mm_preview_session_load_playback_order(p) != MM_PREVIEW_ADMIT_OK)
        return 0;
    order = host->order ? host->order : mm_preview_session_playback_order(p);
    if (playback->selected < 0 && !host->order)
    {
        rows = mm_movie_scene_order_data(order);
        for (index = 0; index < order->count; ++index)
            if (rows[index].scene.number == p->live.status.asset_number)
            {
                playback->selected = (MMI32)index;
                break;
            }
    }
    if (playback->selected < 0 || (MMU32)playback->selected >= order->count)
        return MM_POLLED_MOVIE_INVALID;
    update.session = p;
    update.host = host;
    update.order = order;
    services.movie.context = &update;
    services.palette = host->palette;
    services.prepare_outgoing = host->present_outgoing ? prepare_outgoing : NULL;
    services.ticks = host->ticks;
    status = mm_preview_playback_poll_movie(&playback->presentation, playback->selected,
        playing && (!playback->presentation.cursor.finished || loop_scene), loop_scene, elapsed, click, &services, result);
    return update.memory ? MM_PREVIEW_PLAYBACK_MEMORY : status;
}

static const MMResourceCache *sound_title_cache(MMPreviewSession *p, const MMPreviewCue *cue, MMU32 *number)
{
    const MMResourceCache *cache = mm_preview_session_resolve_cache(p, cue->source, MM_SOUND_TYPE, cue->number);
    *number = cue->number;
    if (cache && !cue->source)
    {
        const MMU32 scene = cue->scene_type ? cue->scene_number : p->live.status.asset_number;
        const MMChunkAccess chunks = mm_resource_cache_chunks(cache);
        mm_chunk_link_number(&chunks, MM_SCENE_CHUNK, scene, cue->child, MM_SOUND_TYPE, number);
    }
    return cache;
}

int mm_preview_session_sound_title(MMPreviewSession *p, const MMPreviewCue *cue, MMMovieTitle *out)
{
    MMU32 number;
    const MMResourceCache *cache = sound_title_cache(p, cue, &number);
    return mm_resource_cache_read_title(cache, MM_SOUND_TYPE, number, out);
}

int mm_preview_session_sound_name(MMPreviewSession *p, const MMPreviewCue *cue, const struct MMStringValue *out)
{
    MMU32 number;
    const MMResourceCache *cache = sound_title_cache(p, cue, &number);
    return mm_resource_cache_name_value(cache, MM_SOUND_TYPE, number, out);
}

int mm_preview_session_open(MMPreviewSession **slot, MMNativeArchiveInput *prepared, const char *path, size_t path_bytes,
                            int require_asset, int preserve, const MMPreviewSessionServices *s)
{
    MMPreviewSession *previous = *slot;
    MMPreviewSession *next, *discarded;
    void *previous_shade = NULL;
    MMReadStream shade;
    MMChunkEntry exceeded;
    int r, result, shade_staged = 0;
    const int replacing = previous && previous->running;
    if (require_asset && (!prepared || !prepared->reader))
        return report(MM_PREVIEW_SESSION_TRANSFER, NULL, s);
    s->begin(s->context);
    next = mm_preview_session_create();
    if (!next)
        return MM_PREVIEW_SESSION_MEMORY;
    discarded = next;
    if (previous)
        next->caption_fonts = previous->caption_fonts;
    if (s->prepare_candidate && (r = s->prepare_candidate(s->context, next)) <= 0)
    {
        result = r == 0 ? MM_PREVIEW_SESSION_MEMORY : failure(r);
        goto done;
    }
    if (prepared)
    {
        next->assets = *prepared;
        memset(prepared, 0, sizeof(*prepared));
        if (s->assets_taken)
            s->assets_taken(s->context);
    }
    result = mm_preview_archive_open(&s->archives, path, path_bytes, &next->resources);
    if (result != MM_PREVIEW_SESSION_OK)
        goto done;
    if (next->assets.reader)
    {
        result = check_budget(&next->assets, &exceeded);
        if (result != MM_PREVIEW_SESSION_OK)
            goto done;
    }
    result = check_budget(&next->resources, &exceeded);
    if (result != MM_PREVIEW_SESSION_OK)
        goto done;
    result = load_palette(next);
    if (result != MM_PREVIEW_SESSION_OK)
        goto done;
    if (runtime_owned && !replacing)
    {
        result = MM_PREVIEW_SESSION_RUNTIME;
        goto done;
    }
    if (!replacing)
    {
        r = s->runtime_begin(s->context);
        if (r <= 0)
        {
            result = r == 0 ? MM_PREVIEW_SESSION_RUNTIME : failure(r);
            goto done;
        }
        next->running = runtime_owned = 1;
    }
    if (next->assets.reader)
        next->cache = mm_native_archive_input_cache(&next->assets, CONTENT_CACHE_BUDGET, &s->archives.cache);
    if ((next->assets.reader && !next->cache) || !s->healthy(s->context))
    {
        result = MM_PREVIEW_SESSION_CACHE;
        goto done;
    }
    r = resource(next->resources.reader, SHADE_TYPE, &shade) == 1
            ? s->shade_stage(s->context, &shade, replacing ? &previous_shade : NULL)
            : 0;
    if (r <= 0)
    {
        result = r < 0 ? failure(r) : MM_PREVIEW_SESSION_SHADE;
        goto done;
    }
    shade_staged = replacing;
    if (preserve && previous)
        next->orbit = previous->orbit;
    if (s->admit)
    {
        next->running = 1;
        r = s->admit(s->context, next);
        if (r <= 0)
        {
            if (replacing)
                next->running = 0;
            result = failure(r);
            goto done;
        }
    }
    if (previous)
    {
        previous->running = 0;
        next->playback.audio = previous->playback.audio;
    }
    next->running = 1;
    *slot = next;
    discarded = previous;
    result = MM_PREVIEW_SESSION_OK;
done:
    if (result != MM_PREVIEW_SESSION_OK)
        result = report(result, &exceeded, s);
    mm_preview_session_destroy(discarded, s);
    if (shade_staged)
        s->shade_finish(s->context, previous_shade, result == MM_PREVIEW_SESSION_OK);
    return result;
}

int mm_preview_session_open_file(MMPreviewSession **slot, const char *movie, size_t movie_bytes, const char *resources,
                                 size_t resource_bytes, int preserve, const MMPreviewSessionServices *s)
{
    MMNativeArchiveInput input = {0};
    int result, r;
    if (!movie)
        return mm_preview_session_open(slot, NULL, resources, resource_bytes, 0, preserve, s);
    s->begin(s->context);
    result = mm_preview_archive_open(&s->archives, movie, movie_bytes, &input);
    if (result != MM_PREVIEW_SESSION_OK)
        result = report(result, NULL, s);
    else if (s->prepare_archive && (r = s->prepare_archive(s->context, input.reader)) <= 0)
        result = failure(r);
    else
        result = mm_preview_session_open(slot, &input, resources, resource_bytes, 1, preserve, s);
    mm_native_archive_input_close(&input);
    return result;
}

int mm_preview_session_add(MMPreviewSession *p, MMI32 id, const char *path, size_t path_bytes,
                            const MMPreviewSessionServices *s)
{
    PreviewMount entry = {0};
    const PreviewMount *mounts = (const PreviewMount *)p->mounts.buffers[0].data;
    MMNativeArchiveInput input = {0};
    MMResourceCache *cache = NULL;
    MMChunkEntry exceeded;
    MMArray array;
    MMU32 i;
    int result;
    s->begin(s->context);
    if (!p->running || id <= 0)
        return report(MM_PREVIEW_SESSION_CONTENT_ARGUMENT, NULL, s);
    for (i = 0; path && i < p->mount_count; ++i)
        if (mounts[i].id == id && mounts[i].path_bytes == path_bytes && !memcmp(mounts[i].path, path, path_bytes))
            return MM_PREVIEW_SESSION_OK;
    result = mm_preview_archive_open(&s->archives, path, path_bytes, &input);
    if (result != MM_PREVIEW_SESSION_OK)
        goto done;
    result = check_budget(&input, &exceeded);
    if (result != MM_PREVIEW_SESSION_OK)
        goto done;
    cache = mm_native_archive_input_cache(&input, CONTENT_CACHE_BUDGET, &s->archives.cache);
    if (!cache || !s->healthy(s->context))
    {
        result = MM_PREVIEW_SESSION_CONTENT_CACHE;
        goto done;
    }
    entry.path = (char *)malloc(path_bytes ? path_bytes : 1);
    if (!entry.path)
    {
        result = MM_PREVIEW_SESSION_MEMORY;
        goto done;
    }
    memcpy(entry.path, path, path_bytes);
    entry.path_bytes = path_bytes;
    entry.id = id;
    memset(&array, 0, sizeof(array));
    array.storage = &p->mounts;
    array.width = sizeof(entry);
    array.count = p->mount_count;
    array.free_count = -1;
    /* Publish the staged mount only after the catalogue retains its cache. */
    if (mm_array_add(&array, &entry, NULL) != MM_STORAGE_OK ||
        mm_source_mount_cache(&p->sources, id, cache) != MM_STORAGE_OK)
    {
        result = MM_PREVIEW_SESSION_MEMORY;
        goto done;
    }
    p->mount_count = array.count;
    mm_resource_cache_release(cache);
    mm_native_archive_input_close(&input);
    invalidate_seek_schedule(p);
    return MM_PREVIEW_SESSION_OK;
done:
    result = report(result, &exceeded, s);
    if (cache)
        mm_resource_cache_release(cache);
    mm_native_archive_input_close(&input);
    free(entry.path);
    return result;
}

int mm_preview_session_content_at(const MMPreviewSession *p, MMU32 index, MMI32 *id, const char **path, size_t *bytes)
{
    const PreviewMount *mounts = (const PreviewMount *)p->mounts.buffers[0].data;
    if (index >= p->mount_count)
        return 0;
    *id = mounts[index].id;
    *path = mounts[index].path;
    *bytes = mounts[index].path_bytes;
    return 1;
}

static void missing_resource(MMPreviewSession *p, MMI32 id, MMU32 type, MMU32 number)
{
    p->missing_resource.sid = id;
    p->missing_resource.type = type;
    p->missing_resource.number = number;
    p->has_missing_resource = 1;
}

static MMResourceManager *registered_tag_source(void *context, MMI32 id, int local_only, const MMTag *tag)
{
    const MMPreviewSession *p = context;
    (void)local_only;
    (void)tag;
    return mm_source_registered_manager(&p->sources, id);
}

static MMResourceCache *find_session_cache(const MMPreviewSession *p, MMI32 id, MMU32 type, MMU32 number)
{
    MMTag tag;
    MMTagServices tags = *mm_tag_local_cache_services();
    MMResourceAccess access;
    tag.sid = id;
    tag.cache = p->cache;
    tag.type = type;
    tag.number = number;
    tags.context = (void *)p;
    tags.source = registered_tag_source;
    access = mm_tag_resource_access(&tag, 0, &tags);
    return mm_resource_access_find_cache(&access, type, number, 0);
}

MMResourceCache *mm_preview_session_resolve_cache(void *context, MMI32 id, MMU32 type, MMU32 number)
{
    MMPreviewSession *p = context;
    MMResourceCache *cache = find_session_cache(p, id, type, number);
    if (!cache)
        missing_resource(p, id, type, number);
    return cache;
}

static MMResourceCache *mounted_tag_cache(void *context, const MMTag *tag)
{
    return mm_preview_session_resolve_cache(context, tag->sid, tag->type, tag->number);
}

MMTagServices mm_preview_session_tag_services(MMPreviewSession *session)
{
    MMTagServices tags = *mm_tag_local_cache_services();
    tags.context = session;
    tags.mounted_cache = mounted_tag_cache;
    return tags;
}

void *mm_preview_session_fetch_resource(MMPreviewSession *session, const MMTag *tag, MMResourceBlockReader reader,
                                        const MMResourceObjectServices *objects)
{
    const MMTagServices tags = mm_preview_session_tag_services(session);
    return mm_tag_fetch_owned(tag, reader, objects, 0, &tags);
}

int mm_preview_session_resolve_graph(MMPreviewSession *p, MMI32 id, MMU32 type, MMU32 number,
                                     MMMovieSessionGraph *out)
{
    MMResourceCache *cache = mm_preview_session_resolve_cache(p, id, type, number);
    MMMovieSessionGraph graph;
    if (!cache)
        return 0;
    graph = mm_movie_cache_graph(cache);
    if (!graph.access)
    {
        missing_resource(p, id, type, number);
        return 0;
    }
    *out = graph;
    return 1;
}

int mm_preview_session_background(MMPreviewSession *p, const MMTag *tag, int replace,
                                  const MMBackgroundPreviewServices *renderer)
{
    MMMovieSessionGraph graph;
    MMU32 number;
    if (replace && (!p->live.status.ready || !p->live.status.scene))
        return MM_PREVIEW_LIVE_SCENE;
    if (tag)
    {
        number = tag->number;
        if (!mm_preview_session_resolve_graph(p, tag->sid, tag->type, number, &graph))
            return MM_PREVIEW_LIVE_BACKGROUND_MISSING;
    }
    else
    {
        if (!p->cache)
            return MM_PREVIEW_LIVE_BACKGROUND_MISSING;
        number = p->live.status.asset_number;
        graph = mm_movie_cache_graph(p->cache);
    }
    return mm_preview_live_set_background(&p->live, &graph, number, p->palette, renderer, replace);
}
