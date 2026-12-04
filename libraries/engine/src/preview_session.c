#include "mm/preview_session.h"
#include "mm/background_preview.h"
#include "mm/indexed_display.h"
#include "mm/native_archive_file.h"
#include "mm/native_text.h"
#include "mm/preview_admission.h"
#include "mm/scene_data.h"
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
    mm_polled_playback_reset(&p->playback.clock, mm_playback_fps(0, 0), 0);
    mm_polled_movie_reset(&p->playback.cursor, 0);
    mm_graphics_movie_frames_init(&p->playback.frames);
    return mm_source_init(&p->sources, NULL, a) == MM_STORAGE_OK &&
           mm_storage_init(&p->mounts, a) == MM_STORAGE_OK &&
           mm_movie_scene_order_init(&p->playback.directory, a) &&
           mm_preview_scene_sound_init(&p->playback.sound, a) && mm_preview_live_init(&p->live, a) &&
           mm_movie_scene_edits_init(&p->scene_edits, a) &&
           mm_caption_scene_init(&p->captions);
}
void mm_preview_session_clear(MMPreviewSession *p, int preserve, const MMPreviewLiveServices *s)
{
    mm_preview_live_clear(&p->live, s);
    mm_caption_scene_clear(&p->captions);
    mm_caption_raster_clear(&p->caption_rasters);
    p->playback.selected = -1;
    mm_preview_scene_sound_clear(&p->playback.sound);
    mm_polled_playback_reset(&p->playback.clock, p->playback.clock.pacer.fps, 0);
    mm_polled_movie_reset(&p->playback.cursor, 0);
    mm_graphics_movie_frames_dispose(&p->playback.frames);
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
    mm_caption_scene_dispose(&p->captions);
    mm_caption_raster_clear(&p->caption_rasters);
    mm_graphics_movie_frames_dispose(&p->playback.frames);
    mm_preview_scene_sound_clear(&p->playback.sound);
    mm_movie_sound_schedule_destroy(p->playback.schedule);
    p->playback.schedule = NULL;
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
        s->shared_material_release(s->context);
        s->shade_release(s->context);
        s->depth_end(s->context);
        s->runtime_end(s->context);
        p->running = runtime_owned = 0;
    }
    mm_native_archive_input_close(&p->resources);
    mm_native_archive_input_close(&p->assets);
}

static int ignore_playback_root(void *context, MMU32 root) { (void)context; (void)root; return 1; }
static int ignore_playback_source(void *context, const MMMovieSourceName *source) { (void)context; (void)source; return 1; }

static int append_playback_scene(void *context, MMU32 slot, const MMMovieSessionScene *scene)
{
    MMMovieSceneSlot row;
    row.slot = slot;
    row.scene = *scene;
    return mm_movie_scene_order_append(context, &row);
}

int mm_preview_session_load_playback_order(MMPreviewSession *p)
{
    MMMovieSceneOrder *order = &p->playback.directory;
    MMArchiveDirectorySink sink = {NULL, ignore_playback_root, append_playback_scene, ignore_playback_source};
    MMArchiveDirectoryError error;
    int status;
    if (!p->running || !p->assets.reader)
        return MM_PREVIEW_ADMIT_CACHE;
    if (order->ready)
        return MM_PREVIEW_ADMIT_OK;
    sink.context = order;
    order->count = 0;
    status = mm_archive_reader_directory(p->assets.reader, &sink, &error);
    if (status != MM_ARCHIVE_DIRECTORY_OK || !mm_archive_reader_movie(p->assets.reader))
    {
        order->count = 0;
        /* The append callback only cancels when storage cannot grow. */
        return status == MM_ARCHIVE_DIRECTORY_MEMORY || status == MM_ARCHIVE_DIRECTORY_CANCELLED ?
            MM_PREVIEW_ADMIT_MEMORY : MM_PREVIEW_ADMIT_SCENE_HEADER;
    }
    order->ready = 1;
    return MM_PREVIEW_ADMIT_OK;
}

const MMMovieSceneOrder *mm_preview_session_playback_order(const MMPreviewSession *p)
{
    return mm_movie_scene_order_view(&p->scene_edits.journal.order, &p->playback.directory);
}

int mm_preview_session_scene_at(MMPreviewSession *p, MMU32 index, MMMovieSessionScene *scene)
{
    const MMMovieSceneRange *range;
    const MMMovieSceneOrder *order;
    const int status = mm_preview_session_load_playback_order(p);
    if (status != MM_PREVIEW_ADMIT_OK)
        return status;
    order = mm_preview_session_playback_order(p);
    if (index >= order->count)
        return MM_PREVIEW_ADMIT_SCENE_HEADER;
    *scene = mm_movie_scene_order_data(order)[index].scene;
    range = mm_movie_range_journal_find(&p->scene_edits.journal.ranges, scene->number);
    if (range)
    {
        scene->first_frame = range->first;
        scene->last_frame = range->last;
    }
    return MM_PREVIEW_ADMIT_OK;
}

static void invalidate_seek_schedule(MMPreviewSession *p)
{
    if (p->playback.schedule)
        mm_movie_sound_schedule_clear(p->playback.schedule);
}

void mm_preview_session_stop_audio(MMPreviewSession *p)
{
    const MMPreviewPlaybackAudio *audio = &p->playback.audio;
    if (audio->stop)
        audio->stop(audio->context);
}

void mm_preview_session_reset_playback(MMPreviewSession *p)
{
    MMPreviewSessionPlayback *playback = &p->playback;
    mm_preview_session_stop_audio(p);
    mm_caption_presentation_rewind(&p->captions.presentation);
    mm_graphics_movie_frames_clear(&playback->frames);
    mm_graphics_movie_frames_invalidate(&playback->frames);
    mm_polled_playback_reset(&playback->clock, playback->clock.pacer.fps, 0);
    mm_polled_movie_reset(&playback->cursor, 0);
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

int mm_preview_session_caption_fonts(MMPreviewSession *p, const MMCaptionFonts *fonts)
{
    size_t i;
    if (fonts && (!fonts->face || !fonts->measure || !fonts->mask))
        return 0;
    for (i = 0; i < p->captions.count; ++i)
        mm_caption_runs_clear(&p->captions.rows[i].runs);
    mm_caption_raster_clear(&p->caption_rasters);
    mm_caption_presentation_rewind(&p->captions.presentation);
    mm_scroll_reset(&p->playback.clock.scroll);
    mm_graphics_movie_frames_invalidate(&p->playback.frames);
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
    if (scene_list)
        invalidate_seek_schedule(p);
    else if (actor)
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
        if ((before || after) && (!before || !after || before->first != after->first || before->last != after->last))
            invalidate_seek_schedule(p);
    }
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
    return type == MM_SCENE_CHUNK && mm_preview_live_scene(&p->live, number) != NULL;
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

int mm_preview_session_seek_frame(MMPreviewSession *p, MMI32 frame, const MMPreviewLiveServices *services)
{
    const int status = mm_preview_live_seek(&p->live, frame, services);
    if (status == MM_PREVIEW_LIVE_OK)
        mm_caption_presentation_observe(&p->captions.presentation, frame);
    return status;
}

int mm_preview_session_apply_scene_edits(MMPreviewSession *p, MMU32 scene, const MMMovieSceneJournal *journal,
                                         int opening, const MMPreviewLiveServices *services)
{
    MMPreviewLive *live = &p->live;
    const MMMovieSceneRange *range = mm_movie_range_journal_find(&journal->ranges, scene);
    const MMI32 first = range ? range->first : live->original_first;
    const MMI32 last = range ? range->last : live->original_last;
    const int moved_bounds = first != live->status.first || last != live->status.last;
    MMPreviewLiveCameraEdits cameras;
    int status;
    if (!live->status.ready || !live->status.scene || live->status.asset_number != scene)
        return 1;
    cameras = mm_movie_camera_journal_preview(&journal->cameras, scene);
    status = mm_preview_live_scene_edits(live, first, last, opening ? first : live->status.frame,
                                         &cameras, services, services);
    if (status != MM_PREVIEW_LIVE_OK)
        return status == MM_PREVIEW_LIVE_MEMORY || status == MM_PREVIEW_LIVE_SEEK_MEMORY ? -1 : 0;
    mm_caption_presentation_observe(&p->captions.presentation, live->publication.frame);
    mm_graphics_movie_frames_invalidate(&p->playback.frames);
    if (moved_bounds && !opening)
        mm_preview_session_reset_playback(p);
    return 1;
}

typedef struct SessionSceneLoad
{
    MMPreviewSession *session;
    const MMMovieSceneJournal *journal;
    const MMPreviewSceneHost *host;
    MMMovieSceneSource source;
} SessionSceneLoad;

static void clear_admitted_scene(void *context, int preserve)
{
    const SessionSceneLoad *load = context;
    mm_preview_session_clear_scene(load->session, preserve, load->host->live);
}

static int admit_scene_background(void *context, const MMPreviewAdmissionTag *background, int virtual_scene)
{
    const SessionSceneLoad *load = context;
    MMTag tag;
    int status;
    tag.sid = background->source;
    tag.cache = NULL;
    tag.type = virtual_scene ? MM_BACKGROUND : background->type;
    tag.number = background->number;
    status = mm_preview_session_background(load->session, &tag, 0, load->host->background);
    return status == MM_PREVIEW_LIVE_MEMORY ? -1 : status == MM_PREVIEW_LIVE_OK;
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
            if (status > 0 && !mm_preview_live_insert_document_actor(live, live->original_actors, actor))
                status = -1;
            if (status <= 0)
            {
                if (actor)
                    release_admitted_actor(context, actor);
                return status;
            }
        }
    return 1;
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
    MMPreviewOwnedCaption caption = {0};
    int status = mm_preview_caption_graph_owned(&load->source.graph, number, &codec, &caption);
    if (status > 0)
        status = mm_caption_scene_take(&load->session->captions, &caption);
    mm_preview_owned_caption_dispose(&caption);
    return status;
}

static int admit_first_frame(void *context, MMI32 frame)
{
    const SessionSceneLoad *load = context;
    const int status = mm_preview_session_seek_frame(load->session, frame, load->host->live);
    return status == MM_PREVIEW_LIVE_SEEK_MEMORY ? -1 : status == MM_PREVIEW_LIVE_OK;
}

static int store_scene_cue(void *context, const MMPreviewCue *cue)
{
    return mm_preview_scene_sound_cue(context, cue);
}

static int admit_scene_presentation(void *context, const MMMovieSceneEvent *event)
{
    const SessionSceneLoad *load = context;
    MMPreviewSceneSound *sound = &load->session->playback.sound;
    MMI32 kind, milliseconds;
    if (event->kind == MM_SCENE_PLAY_SOUND)
        return mm_preview_scene_sound_event(event, sound, store_scene_cue);
    if (event->kind == MM_SCENE_PAUSE)
        return mm_movie_scene_event_pause(event, &kind, &milliseconds) ?
            mm_preview_scene_sound_pause(sound, event->frame, kind, milliseconds) : 0;
    return 1;
}

int mm_preview_session_admit_scene(MMPreviewSession *p, MMU32 number, int preserve,
                                   const MMMovieSceneJournal *journal, const MMPreviewSceneHost *host)
{
    MMPreviewAdmission admission = {0};
    MMPreviewAdmissionServices services = {0};
    SessionSceneLoad load;
    MMU32 edits;
    int status;
    if (!p->running || !p->assets.reader || !p->cache)
        return MM_PREVIEW_ADMIT_CACHE;
    if (p->live.actors.count && p->live.actor_view != host->actor_view)
        return MM_PREVIEW_ADMIT_UNSUPPORTED;
    if (!mm_movie_scene_order_has(&journal->order, number))
        return MM_PREVIEW_ADMIT_SCENE_HEADER;
    admission.live = &p->live;
    admission.type = MM_SCENE_CHUNK;
    admission.number = number;
    admission.cache = 1;
    load.session = p;
    load.journal = journal;
    load.host = host;
    load.source = mm_preview_session_scene_source(p);
    services.context = &load;
    services.allocator = &p->live.actors.storage.allocator;
    services.clear = clear_admitted_scene;
    services.background = admit_scene_background;
    services.scene = mm_movie_scene_reader(&load.source);
    services.caption = admit_scene_caption;
    services.presentation = admit_scene_presentation;
    services.actor_load = admit_scene_actor;
    services.actor_release = release_admitted_actor;
    services.actor_in_scene = admit_scene_actor_present;
    services.definition = mm_movie_scene_added(journal, number);
    services.sync = admit_added_actors;
    services.seek = admit_first_frame;
    p->has_missing_resource = 0;
    p->live.actor_view = host->actor_view;
    p->live.model_faces = host->model_faces;
    status = mm_preview_admit(&admission, preserve, &services);
    if (status == MM_PREVIEW_ADMIT_OK &&
        (mm_movie_range_journal_find(&journal->ranges, number) ||
         mm_movie_camera_journal_find(&journal->cameras, number, &edits)))
    {
        const int applied = mm_preview_session_apply_scene_edits(p, number, journal, 1, host->live);
        if (applied != 1)
            status = applied < 0 ? MM_PREVIEW_ADMIT_MEMORY : MM_PREVIEW_ADMIT_FRAME_READ;
    }
    if (status == MM_PREVIEW_ADMIT_OK && mm_caption_scene_publish(&p->captions, p->live.status.frame))
        status = MM_PREVIEW_ADMIT_MEMORY;
    if (status != MM_PREVIEW_ADMIT_OK)
        mm_preview_session_clear_scene(p, 0, host->live);
    return status;
}

static int timing_added_actors(const MMMovieSceneJournal *journal, MMU32 scene,
                               const MMPreviewOwnedPresentationOutput *out)
{
    const MMMovieActorMembership *members = mm_movie_membership_journal_data(&journal->members);
    MMU32 i;
    int status = 1;
    for (i = 0; i < journal->members.count && status > 0; ++i)
        if (members[i].membership == MM_ACTOR_MEMBERSHIP_ADDED && members[i].actor.scene == scene)
        {
            const MMActorEventTable *events = timing_actor_events(journal, scene, members[i].actor.number);
            if (events)
                status = mm_preview_actor_track_cues(events, members[i].actor.actor_id, out->context, out->cue);
        }
    return status;
}

int mm_preview_session_presentation(const MMPreviewSession *p, MMU32 type, MMU32 number, int mode,
                                     const MMPreviewSessionPresentationHost *host,
                                     const MMPreviewOwnedPresentationOutput *out)
{
    const int timing = mode == MM_PREVIEW_PRESENTATION_TIMING || mode == MM_PREVIEW_PRESENTATION_AUDIO_TIMING;
    const int scene = type == MM_SCENE_CHUNK;
    const MMMovieSceneJournal *journal = &p->scene_edits.journal;
    const int virtual_scene = is_virtual_scene(p, type, number) || (timing && scene && mm_movie_scene_added(journal, number));
    const int use_journal = timing && !out->actor_events;
    MMMovieSessionGraph graph;
    MMPreviewCaptionText text = {0};
    MMPreviewCaptionCodec codec;
    MMPreviewActorEventEdits edits = {NULL, timing_actor_events, timing_actor_present};
    MMPreviewOwnedPresentationOutput output;
    int status;
    if (timing || virtual_scene || !scene || !p->live.status.ready)
        out->reset(out->context);
    if (virtual_scene)
        return use_journal ? timing_added_actors(journal, number, out) : 1;
    if (!scene || !p->live.status.ready)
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
    output = *out;
    if (use_journal)
    {
        edits.context = journal;
        output.actor_events = &edits;
    }
    status = mm_preview_presentation_owned(&graph, number, mode != MM_PREVIEW_PRESENTATION_SCENE,
                                           mode == MM_PREVIEW_PRESENTATION_TIMING, &codec, &output);
    return status > 0 && use_journal ? timing_added_actors(journal, number, out) : status;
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
    return mm_preview_sound(cue, p->live.status.ready, p->live.status.asset_number, movie, resolved, &services, audio);
}

static void owned_sound_source(void *context, MMI32 source)
{
    ((MMPreviewOwnedAudio *)context)->source = source;
}

int mm_preview_session_sound_owned(MMPreviewSession *p, const MMPreviewCue *cue, MMPreviewOwnedAudio *out)
{
    const MMPreviewAudioServices audio = mm_preview_owned_audio_services(out);
    MMU32 resolved;
    return mm_preview_session_sound(p, cue, &audio, owned_sound_source, &resolved);
}

int mm_preview_session_sound_timing(MMPreviewSession *p, const MMPreviewCue *cue, void *measure_context,
                                    MMPreviewWaveMeasure *measure, MMMovieAudioTiming *out)
{
    MMPreviewOwnedAudio audio = {0};
    const int status = mm_preview_session_sound_owned(p, cue, &audio);
    memset(out, 0, sizeof(*out));
    if (status > 0 && !audio.silent)
    {
        mm_preview_owned_audio_timing(&audio, 1, measure_context, measure, out);
        if (out->kind == MM_SOUND_CLIP_UNAVAILABLE)
            out->kind = MM_SOUND_CLIP_NONE;
    }
    mm_preview_owned_audio_dispose(&audio);
    return status != -1 && status != -2;
}

static int collect_frame_actor_cues(void *context, void *output, MMPreviewCueSink *cue)
{
    const MMPreviewSession *p = context;
    return mm_preview_live_visit_cues(&p->live, output, cue);
}

static int play_session_cue(void *context, const MMPreviewCue *cue, MMAudioCounter offset)
{
    MMPreviewSession *p = context;
    const MMPreviewPlaybackAudio *audio = &p->playback.audio;
    return audio->play(audio->context, p, cue, offset);
}

static int enter_playback_frame(void *context, int restore_music, double fps, MMPolledFrameWait *wait)
{
    MMPreviewSession *p = context;
    MMPreviewSceneSoundServices services = {0};
    services.context = p;
    if (p->playback.audio.play)
    {
        services.actors = collect_frame_actor_cues;
        services.play = play_session_cue;
    }
    return mm_preview_scene_sound_enter(&p->playback.sound, p->live.publication.frame, restore_music, fps, &services, wait);
}

static int read_seek_scene(void *context, size_t index, MMMovieTimingRange *range,
                           const MMPreviewOwnedPresentationOutput *sink)
{
    const MMPreviewSession *p = context;
    const MMMovieSceneSlot *rows = mm_movie_scene_order_data(mm_preview_session_playback_order(p));
    const MMMovieSessionScene *scene = &rows[index].scene;
    const MMMovieSceneRange *edited = mm_movie_range_journal_find(&p->scene_edits.journal.ranges, scene->number);
    const int mode = p->caption_fonts.face ? MM_PREVIEW_PRESENTATION_TIMING : MM_PREVIEW_PRESENTATION_AUDIO_TIMING;
    if (mm_preview_session_presentation(p, MM_SCENE_CHUNK, scene->number, mode, NULL, sink) <= 0)
        return 0;
    range->chunk = scene->number;
    range->first = edited ? edited->first : scene->first_frame;
    range->last = edited ? edited->last : scene->last_frame;
    return 1;
}

static int read_seek_cue(void *context, const MMPreviewCue *cue, MMMovieAudioTiming *out)
{
    MMPreviewSession *p = context;
    const MMPreviewPlaybackAudio *audio = &p->playback.audio;
    return mm_preview_session_sound_timing(p, cue, audio->context, audio->measure_wave, out);
}

int mm_preview_session_restore_audio(MMPreviewSession *p)
{
    MMPreviewSessionPlayback *playback = &p->playback;
    const MMI32 frame = p->live.publication.frame;
    const double fps = playback->clock.pacer.fps;
    size_t scene;
    if (!playback->audio.play || !playback->audio.measure_wave)
        return 1;
    if (playback->selected < 0 || (MMU32)playback->selected >= mm_preview_session_playback_order(p)->count)
        return 0;
    scene = (size_t)playback->selected;
    if (!scene && frame == p->live.status.first)
        return 1;
    if (!playback->schedule)
        playback->schedule = mm_movie_sound_schedule_create(fps > 0 ? 1.0 / fps : 1.0 / 6);
    if (!playback->schedule)
        return 0;
    if (mm_movie_sound_schedule_size(playback->schedule) <= scene)
    {
        const MMTag missing = p->missing_resource;
        const int had_missing = p->has_missing_resource;
        MMPreviewSoundAnalysis input = {NULL, NULL, read_seek_scene, read_seek_cue};
        int status;
        input.context = p;
        input.fonts = &p->caption_fonts;
        status = mm_preview_sound_schedule_extend(playback->schedule, scene + 1, &input, NULL);
        p->missing_resource = missing;
        p->has_missing_resource = had_missing;
        if (status != MM_SOUND_COLLECT_OK)
            return 0;
    }
    playback->clock.restore_music = 0;
    return mm_preview_sound_resume(playback->schedule, scene, frame, p, play_session_cue) == 1;
}

static int select_playback_scene(MMPreviewSession *p, MMI32 index, int continuing,
                                 void *context, MMPreviewPlaybackSelect *select)
{
    MMPreviewSessionPlayback *playback = &p->playback;
    const MMPreviewPlaybackAudio *audio = &playback->audio;
    const MMMovieSceneOrder *order = mm_preview_session_playback_order(p);
    int status;
    if (index < 0 || (MMU32)index >= order->count || !select)
        return MM_PREVIEW_ADMIT_SCENE_HEADER;
    if (continuing)
    {
        if (audio->cut)
            audio->cut(audio->context);
    }
    else
        mm_preview_session_stop_audio(p);
    status = select(context, mm_movie_scene_order_data(order)[index].scene.number, continuing);
    if (status == MM_PREVIEW_ADMIT_OK)
    {
        playback->selected = index;
        mm_polled_playback_reset(&playback->clock, playback->clock.pacer.fps, continuing);
        mm_polled_movie_reset(&playback->cursor, continuing);
    }
    return status;
}

int mm_preview_session_playback_select(MMPreviewSession *p, MMI32 index, void *context, MMPreviewPlaybackSelect *select)
{
    const int status = mm_preview_session_load_playback_order(p);
    return status == MM_PREVIEW_ADMIT_OK ? select_playback_scene(p, index, 0, context, select) : status;
}

static int playback_sound_pending(void *context, int *active)
{
    const MMPreviewSession *p = context;
    const MMPreviewPlaybackAudio *audio = &p->playback.audio;
    *active = audio->pending && audio->pending(audio->context);
    return 1;
}

static void playback_transition_ended(void *context)
{
    MMPreviewSession *p = context;
    mm_graphics_movie_frames_clear(&p->playback.frames);
}

static int playback_measure_captions(void *context, int *scroll)
{
    MMPreviewSession *p = context;
    *scroll = 0;
    return !p->caption_fonts.face || mm_caption_scene_measure_scroll(&p->captions,
        p->live.publication.frame, &p->caption_fonts, scroll) == 0;
}

typedef struct SessionPlaybackUpdate
{
    MMPreviewSession *session;
    const MMPreviewPlaybackHost *host;
    MMGraphicsMovieCapture outgoing;
} SessionPlaybackUpdate;

static int poll_playback(void *context, int playing, double elapsed, int click, int *advance)
{
    MMPreviewSession *p = ((SessionPlaybackUpdate *)context)->session;
    const MMPreviewPlaybackAudio *audio = &p->playback.audio;
    MMPolledPlaybackServices services = {NULL, enter_playback_frame, playback_measure_captions,
                                         playback_sound_pending, playback_transition_ended};
    MMPolledPlaybackUpdate update;
    int status;
    if (audio->update)
        audio->update(audio->context, playing);
    services.context = p;
    status = mm_polled_playback_update(&p->playback.clock, playing, elapsed, click, &services, &update);
    if (status && update.scroll_step)
    {
        mm_caption_presentation_scroll(&p->captions.presentation, p->live.publication.frame);
        mm_graphics_movie_frames_invalidate(&p->playback.frames);
    }
    *advance = update.advance;
    return status;
}

static void playback_position(void *context, MMPlaybackPosition *position, MMI32 *first)
{
    const MMPreviewSession *p = ((const SessionPlaybackUpdate *)context)->session;
    const MMMovieSceneOrder *order = mm_preview_session_playback_order(p);
    position->scene = p->playback.selected;
    position->sceneCount = (MMI32)order->count;
    position->frame = p->live.publication.frame;
    position->lastFrame = p->live.status.last;
    position->transition = mm_movie_scene_order_data(order)[position->scene].scene.transition;
    *first = p->live.status.first;
}

static int capture_outgoing(SessionPlaybackUpdate *update, MMI32 index)
{
    MMPreviewSession *p = update->session;
    MMPreviewSessionPlayback *playback = &p->playback;
    const MMPreviewPlaybackHost *host = update->host;
    const MMMovieSceneSlot *scenes = mm_movie_scene_order_data(mm_preview_session_playback_order(p));
    if (!mm_graphics_movie_transition(scenes[index].scene.transition).duration_ms)
        return 1;
    if ((playback->frames.presented_scene != index || playback->presented_frame != p->live.publication.frame) &&
        (!host->present_outgoing || !host->present_outgoing(host->context)))
        return 0;
    mm_graphics_movie_frames_capture(&playback->frames, index, &update->outgoing, &host->palette);
    return update->outgoing.surface.pixels != NULL;
}

static int playback_effect(void *context, MMPolledMovieEffect effect, MMI32 value)
{
    SessionPlaybackUpdate *update = context;
    MMPreviewSession *p = update->session;
    MMPreviewSessionPlayback *playback = &p->playback;
    const MMPreviewPlaybackHost *host = update->host;
    switch (effect)
    {
    case MM_POLLED_MOVIE_RESTORE_AUDIO:
        return mm_preview_session_restore_audio(p);
    case MM_POLLED_MOVIE_SET_FRAME:
        return host->seek_frame(host->context, value);
    case MM_POLLED_MOVIE_REWIND:
        if (!host->seek_frame(host->context, value))
            return 0;
        mm_preview_session_stop_audio(p);
        mm_caption_presentation_rewind(&p->captions.presentation);
        mm_graphics_movie_frames_invalidate(&playback->frames);
        mm_polled_playback_reset(&playback->clock, playback->clock.pacer.fps, 1);
        mm_polled_movie_reset(&playback->cursor, 0);
        break;
    case MM_POLLED_MOVIE_CAPTURE_OUTGOING:
        return capture_outgoing(update, value);
    case MM_POLLED_MOVIE_SELECT_SCENE:
        return select_playback_scene(p, value, 1, host->context, host->select_scene) == MM_PREVIEW_ADMIT_OK;
    case MM_POLLED_MOVIE_START_TRANSITION:
        if (update->outgoing.surface.pixels)
            return mm_graphics_movie_frames_begin(&playback->frames, &playback->clock, value,
                                                  &update->outgoing, &host->palette, NULL) == 1;
        break;
    case MM_POLLED_MOVIE_STOP:
        mm_preview_session_stop_audio(p);
        mm_graphics_movie_frames_clear(&playback->frames);
        mm_polled_playback_reset(&playback->clock, playback->clock.pacer.fps, 0);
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
    MMPolledMovieServices services = {NULL, poll_playback, playback_position, playback_effect};
    const MMMovieSceneOrder *order;
    const MMMovieSceneSlot *rows;
    MMU32 index;
    int status;
    if (!result)
        return MM_POLLED_MOVIE_INVALID;
    memset(result, 0, sizeof(*result));
    if (!host || !host->seek_frame || !p->live.status.ready || p->live.publication.phase != MM_MOVIE_FRAME_COMMITTED ||
        !(elapsed >= 0 && elapsed <= DBL_MAX))
        return MM_POLLED_MOVIE_INVALID;
    if (playback->selected < 0 && !mm_preview_session_playback_order(p)->ready &&
        mm_preview_session_load_playback_order(p) != MM_PREVIEW_ADMIT_OK)
        return 0;
    order = mm_preview_session_playback_order(p);
    if (playback->selected < 0)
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
    services.context = &update;
    status = mm_polled_movie_update(&playback->cursor, &playback->clock, playback->selected,
                                    playing && !playback->cursor.finished, loop_scene, elapsed, click, &services, result);
    mm_graphics_movie_capture_dispose(&update.outgoing);
    return status;
}

int mm_preview_session_sound_name(MMPreviewSession *p, const MMPreviewCue *cue, const struct MMStringValue *out)
{
    MMU32 number = cue->number;
    const MMResourceCache *cache = mm_preview_session_resolve_cache(p, cue->source, MM_SOUND_TYPE, number);
    if (cache && !cue->source)
    {
        const MMU32 scene = cue->scene_type ? cue->scene_number : p->live.status.asset_number;
        const MMChunkAccess chunks = mm_resource_cache_chunks(cache);
        mm_chunk_link_number(&chunks, MM_SCENE_CHUNK, scene, cue->child, MM_SOUND_TYPE, &number);
    }
    return mm_resource_cache_name_value(cache, MM_SOUND_TYPE, number, out);
}

int mm_preview_session_open(MMPreviewSession *p, const char *path, size_t path_bytes, int require_asset, int preserve,
                            const MMResourceServices *profile, const MMPreviewSessionServices *s)
{
    void *candidate = 0;
    MMPreviewSession *next;
    MMReadStream shade;
    MMChunkEntry exceeded;
    int r, result;
    if (require_asset && !s->take_assets)
        return report(MM_PREVIEW_SESSION_TRANSFER, NULL, s);
    s->begin(s->context);
    r = s->candidate_new(s->context, &candidate);
    if (r <= 0)
    {
        result = r == 0 ? MM_PREVIEW_SESSION_MEMORY : failure(r);
        goto done;
    }
    next = s->state(s->context, candidate);
    next->caption_fonts = p->caption_fonts;
    if (s->take_assets)
        s->take_assets(s->context, &next->assets);
    r = s->open_archive(s->context, path, path_bytes, &next->resources);
    if (r <= 0)
    {
        result = failure(r);
        goto done;
    }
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
    if (runtime_owned && !p->running)
    {
        result = MM_PREVIEW_SESSION_RUNTIME;
        goto done;
    }
    if (!p->running)
    {
        r = s->runtime_begin(s->context);
        if (r <= 0)
        {
            result = failure(r);
            goto done;
        }
        r = s->depth_begin(s->context);
        if (r <= 0)
        {
            result = failure(r);
            goto done;
        }
        next->running = runtime_owned = 1;
    }
    if (next->assets.reader)
        next->cache = mm_native_archive_input_cache(&next->assets, CONTENT_CACHE_BUDGET, profile);
    if ((next->assets.reader && !next->cache) || !s->healthy(s->context))
    {
        result = MM_PREVIEW_SESSION_CACHE;
        goto done;
    }
    r = resource(next->resources.reader, SHADE_TYPE, &shade) == 1 ? s->shade_load(s->context, &shade) : 0;
    if (r <= 0)
    {
        result = r < 0 ? failure(r) : MM_PREVIEW_SESSION_SHADE;
        goto done;
    }
    p->running = 0;
    next->running = 1;
    next->playback.audio = p->playback.audio;
    if (preserve)
        next->orbit = p->orbit;
    s->publish(s->context, &candidate);
    result = MM_PREVIEW_SESSION_OK;
done:
    if (result != MM_PREVIEW_SESSION_OK)
        result = report(result, &exceeded, s);
    if (candidate)
        s->candidate_release(s->context, candidate);
    return result;
}
int mm_preview_session_add(MMPreviewSession *p, MMI32 id, const char *path, size_t path_bytes,
                            const MMResourceServices *profile, const MMPreviewSessionServices *s)
{
    PreviewMount entry = {0};
    const PreviewMount *mounts = (const PreviewMount *)p->mounts.buffers[0].data;
    MMNativeArchiveInput input = {0};
    MMResourceCache *cache = NULL;
    MMChunkEntry exceeded;
    MMArray array;
    MMU32 i;
    int r, result;
    s->begin(s->context);
    if (!p->running || id <= 0)
        return report(MM_PREVIEW_SESSION_CONTENT_ARGUMENT, NULL, s);
    for (i = 0; i < p->mount_count; ++i)
        if (mounts[i].id == id && mounts[i].path_bytes == path_bytes && !memcmp(mounts[i].path, path, path_bytes))
            return MM_PREVIEW_SESSION_OK;
    r = s->open_archive(s->context, path, path_bytes, &input);
    if (r <= 0)
    {
        result = failure(r);
        goto done;
    }
    result = check_budget(&input, &exceeded);
    if (result != MM_PREVIEW_SESSION_OK)
        goto done;
    cache = mm_native_archive_input_cache(&input, CONTENT_CACHE_BUDGET, profile);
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

static void missing_resource(MMPreviewSession *p, MMI32 id, MMU32 type, MMU32 number)
{
    p->missing_resource.sid = id;
    p->missing_resource.type = type;
    p->missing_resource.number = number;
    p->has_missing_resource = 1;
}

MMResourceCache *mm_preview_session_resolve_cache(void *context, MMI32 id, MMU32 type, MMU32 number)
{
    MMPreviewSession *p = (MMPreviewSession *)context;
    MMResourceManager *manager;
    MMResourceCache *cache = NULL;
    if (id == 0)
    {
        if (p->cache && mm_resource_cache_contains(p->cache, type, number, 0))
            cache = p->cache;
    }
    else
    {
        manager = mm_source_registered_manager(&p->sources, id);
        if (manager)
            cache = mm_resource_manager_find_file(manager, type, number, 0);
    }
    if (cache)
        return cache;
    missing_resource(p, id, type, number);
    return NULL;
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
