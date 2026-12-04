#include "mm/preview_session.h"
#include "mm/background_preview.h"
#include "mm/indexed_display.h"
#include "mm/native_archive_file.h"
#include "mm/preview_admission.h"
#include "mm/resource_lookup.h"
#include <stdlib.h>
#include <string.h>
#define PALETTE_TYPE 0x474c4352UL
#define SHADE_TYPE 0x544d4150UL
#define CONTENT_CACHE_BUDGET (32L << 20)
enum { RESOURCE_MISSING = 2 };

typedef struct PreviewSource
{
    MMI32 id;
    char *path;
    size_t path_bytes;
    MMNativeArchiveInput input;
    MMResourceCache *cache;
} PreviewSource;

static void close_source(PreviewSource *source)
{
    if (source->cache)
        mm_resource_cache_release(source->cache);
    mm_native_archive_input_close(&source->input);
    free(source->path);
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
    return mm_storage_init(&p->sources, a) == MM_STORAGE_OK &&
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
void mm_preview_session_dispose(MMPreviewSession *p, const MMPreviewSessionServices *s)
{
    MMU32 i;
    MMPreviewLiveServices live = {0};
    PreviewSource *sources = (PreviewSource *)p->sources.buffers[0].data;
    if (p->playback.audio.stop)
        p->playback.audio.stop(p->playback.audio.context);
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
    for (i = 0; i < p->source_count; ++i)
        close_source(&sources[i]);
    p->source_count = 0;
    mm_storage_dispose(&p->sources);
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
        const MMMovieSessionGraph graph = mm_native_archive_input_graph(&p->assets);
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
    PreviewSource entry = {0};
    const PreviewSource *sources = (const PreviewSource *)p->sources.buffers[0].data;
    MMChunkEntry exceeded;
    MMArray array;
    MMU32 i;
    int r, result;
    s->begin(s->context);
    if (!p->running || id <= 0)
        return report(MM_PREVIEW_SESSION_CONTENT_ARGUMENT, NULL, s);
    for (i = 0; i < p->source_count; ++i)
        if (sources[i].id == id && sources[i].path_bytes == path_bytes && !memcmp(sources[i].path, path, path_bytes))
            return MM_PREVIEW_SESSION_OK;
    r = s->open_archive(s->context, path, path_bytes, &entry.input);
    if (r <= 0)
    {
        result = failure(r);
        goto done;
    }
    result = check_budget(&entry.input, &exceeded);
    if (result != MM_PREVIEW_SESSION_OK)
        goto done;
    entry.cache = mm_native_archive_input_cache(&entry.input, CONTENT_CACHE_BUDGET, profile);
    if (!entry.cache || !s->healthy(s->context))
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
    array.storage = &p->sources;
    array.width = sizeof(entry);
    array.count = p->source_count;
    array.free_count = -1;
    if (mm_array_add(&array, &entry, 0) != MM_STORAGE_OK)
    {
        result = MM_PREVIEW_SESSION_MEMORY;
        goto done;
    }
    p->source_count = array.count;
    if (p->playback.schedule)
        mm_movie_sound_schedule_clear(p->playback.schedule);
    return MM_PREVIEW_SESSION_OK;
done:
    result = report(result, &exceeded, s);
    close_source(&entry);
    return result;
}
typedef struct PreviewLookup
{
    const MMPreviewSession *session;
    MMMovieSessionGraph *graph;
    MMI32 id;
    MMU32 type, number;
} PreviewLookup;

static int next_source(void *context, size_t *cursor, void **out)
{
    const PreviewLookup *search = (const PreviewLookup *)context;
    const MMPreviewSession *p = search->session;
    PreviewSource *sources = (PreviewSource *)p->sources.buffers[0].data;
    PreviewSource *source;
    if (search->id == 0)
    {
        if (*cursor != 0 || !p->cache)
            return MM_RESOURCE_LOOKUP_MISSING;
        ++*cursor;
        *out = NULL;
        return MM_RESOURCE_LOOKUP_OK;
    }
    while (*cursor < p->source_count)
    {
        source = &sources[*cursor];
        ++*cursor;
        if (source->id == search->id)
        {
            *out = source;
            return MM_RESOURCE_LOOKUP_OK;
        }
    }
    return MM_RESOURCE_LOOKUP_MISSING;
}

static int probe_source(void *context, void *source, void **out)
{
    const PreviewLookup *search = (const PreviewLookup *)context;
    PreviewSource *mounted = (PreviewSource *)source;
    MMResourceCache *cache = mounted ? mounted->cache : search->session->cache;
    if (!mm_resource_cache_contains(cache, search->type, search->number, 0))
        return MM_RESOURCE_LOOKUP_MISSING;
    *out = cache;
    return MM_RESOURCE_LOOKUP_OK;
}

static int probe_graph(void *context, void *source, void **out)
{
    const PreviewLookup *search = (const PreviewLookup *)context;
    PreviewSource *mounted = (PreviewSource *)source;
    const MMNativeArchiveInput *input = mounted ? &mounted->input : &search->session->assets;
    const MMMovieSessionGraph graph = mm_native_archive_input_graph(input);
    MMChunkAccess access;
    MMU32 position;
    graph.access(graph.context, &access);
    if (mm_chunk_find(&access, search->type, search->number, &position) != MM_CHUNK_OK)
        return MM_RESOURCE_LOOKUP_MISSING;
    *search->graph = graph;
    *out = source;
    return MM_RESOURCE_LOOKUP_OK;
}

static int resolve(PreviewLookup *search, const MMPreviewSession *p, MMI32 id, MMU32 type, MMU32 number,
                   int (*probe)(void *, void *, void **), void **out)
{
    MMResourceLookup lookup;
    search->session = p;
    search->id = id;
    search->type = type;
    search->number = number;
    lookup.context = search;
    lookup.next = next_source;
    lookup.probe = probe;
    return mm_resource_lookup(&lookup, out) == MM_RESOURCE_LOOKUP_OK;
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
    PreviewLookup search;
    void *cache;
    if (resolve(&search, p, id, type, number, probe_source, &cache))
        return (MMResourceCache *)cache;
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
    PreviewLookup search;
    void *source;
    search.graph = out;
    if (resolve(&search, p, id, type, number, probe_graph, &source))
        return 1;
    missing_resource(p, id, type, number);
    return 0;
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
        graph = mm_native_archive_input_graph(&p->assets);
    }
    return mm_preview_live_set_background(&p->live, &graph, number, p->palette, renderer, replace);
}
