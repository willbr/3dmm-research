/* Scene loading and sound resolution converted from engine/scene.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/scene_load.h"
#include "mm/chunk_copy.h"
#include "mm/movie_sound.h"

typedef struct SceneThumbnailRead
{
    const MMSceneLoadServices *services;
    void *bitmap;
} SceneThumbnailRead;

static int receive_thumbnail(void *context, const MMReadStream *stream)
{
    SceneThumbnailRead *read = context;
    read->bitmap = read->services->decode_thumbnail(read->services->context, stream);
    return read->bitmap != NULL;
}

static void *load_thumbnail(MMU32 number, const MMSceneLoadServices *s)
{
    const MMMovieSessionGraph *graph = s->object_graph;
    SceneThumbnailRead read;
    int decoded;
    if (!s->decode_thumbnail || !graph || !graph->access || !graph->payload)
        return s->thumbnail ? s->thumbnail(s->context, number) : NULL;
    read.services = s;
    read.bitmap = NULL;
    mm_movie_graph_chunk_payload(graph, MM_SCENE_THUMBNAIL_CHUNK, number, receive_thumbnail, &read, &decoded);
    return read.bitmap;
}

static void *load_object(const MMSceneLoadServices *s, MMU32 number, int kind, void *scene)
{
    void *object;
    if (s->object)
        return s->object(s->context, number, kind, scene);
    if (kind == MM_SCENE_ADD_ACTOR && s->object_graph && s->actor_load)
        return mm_actor_load(s->object_graph, number, s->resources, s->actor_load);
    if (kind == MM_SCENE_ADD_TEXT && s->text_archive && s->text_load &&
        mm_text_box_read_cache(scene, number, s->resources, s->text_archive, s->text_load, &object) > 0)
        return object;
    return NULL;
}

typedef struct SceneTrackLoad
{
    const MMSceneLoadServices *services;
    MMSceneOwner *owner;
    void *scene;
    MMU32 number;
    int start;
} SceneTrackLoad;

static int load_sound_event(const MMSceneLoadServices *s, MMSceneTrack *track, MMU32 row,
                            const MMMovieSceneEvent *event, const MMSceneTrackEvent *record)
{
    const MMSceneSoundPacketServices *v = &s->packets;
    const unsigned short endian = 1;
    const int native_big = *(const unsigned char *)&endian == 0;
    MMSceneSound *sound = mm_scene_sound_decode(event->data, event->bytes, event->big_endian != native_big, v);
    MMSceneSoundTag sound_tag;
    MMI32 j;
    int ok;
    if (!sound)
        return 0;
    for (j = 0; j < sound->ctagc; ++j)
    {
        mm_scene_sound_get_tag(sound, j, &sound_tag);
        ok = mm_tag_open(&sound_tag.tag, s->resources, s->source_archive, s->tags);
        mm_scene_sound_put_tag(sound, j, &sound_tag);
        if (!ok)
            break;
    }
    ok = j == sound->ctagc && mm_scene_track_insert(track, row, mm_scene_sound_size(sound->ctagc), sound, record);
    if (!ok)
        while (j > 0)
        {
            mm_scene_sound_get_tag(sound, --j, &sound_tag);
            mm_tag_close(&sound_tag.tag, s->tags);
            mm_scene_sound_put_tag(sound, j, &sound_tag);
        }
    if (v->memory)
        mm_scene_sound_buffer_free(sound, mm_scene_sound_size(sound->ctagc), v->memory);
    else
        s->owners.sound.free(s->owners.sound.context, sound);
    return ok;
}

static int load_track_event(void *context, MMU32 row, const MMMovieSceneEvent *event)
{
    const SceneTrackLoad *load = context;
    const MMSceneLoadServices *s = load->services;
    const MMSceneOwnerServices *o = &s->owners;
    MMSceneOwner *owner = load->owner;
    const int start = load->start;
    MMSceneTrack *track = &owner->tracks[start ? MM_SCENE_STARTS : MM_SCENE_FRAMES];
    MMSceneTrackEvent record;
    void *object;
    MMU32 child;
    MMTag tag;
    int ok;
    record.frame = event->frame;
    record.kind = event->kind;
    if (!start && event->kind == MM_SCENE_PLAY_SOUND)
        ok = load_sound_event(s, track, row, event, &record);
    else if (start && (event->kind == MM_SCENE_ADD_ACTOR || event->kind == MM_SCENE_ADD_TEXT))
    {
        if (!mm_movie_scene_event_child(&s->read, load->number, event, NULL, &child))
            return MM_MOVIE_BAD_FILE;
        object = load_object(s, child, event->kind, load->scene);
        if (!object)
            return MM_MOVIE_BAD_FILE;
        ok = mm_scene_track_insert(track, row, sizeof(object), &object, &record);
        if (!ok)
            o->release(o->context, object);
    }
    else if (start && event->kind == MM_SCENE_SET_BACKGROUND)
    {
        mm_movie_scene_event_tag(event, &tag);
        if (!tag.sid)
        {
            if (!owner->owned[MM_SCENE_BACKGROUND_CACHE])
            {
                s->tags->retain(s->resources);
                owner->owned[MM_SCENE_BACKGROUND_CACHE] = s->resources;
            }
            tag.cache = owner->owned[MM_SCENE_BACKGROUND_CACHE];
        }
        ok = mm_scene_track_insert(track, row, sizeof(tag), &tag, &record);
    }
    else if (event->kind == MM_SCENE_CHANGE_CAMERA || (!start && event->kind == MM_SCENE_PAUSE))
        ok = mm_scene_track_insert(track, row, event->bytes, event->data, &record);
    else
    {
        o->diagnostic(o->context, start ? MM_SCENE_BAD_START : MM_SCENE_BAD_FRAME);
        return MM_MOVIE_BAD_FILE;
    }
    return ok ? MM_MOVIE_OK : MM_MOVIE_BAD_FILE;
}

static int load_group(void *scene, MMSceneOwner *owner, MMU32 number, int start, const MMSceneLoadServices *s)
{
    SceneTrackLoad load;
    int result;
    load.services = s;
    load.owner = owner;
    load.scene = scene;
    load.number = number;
    load.start = start;
    return mm_movie_scene_visit_events(&s->read, number, start, &load, load_track_event, &result) == MM_MOVIE_OK &&
           result == MM_MOVIE_OK;
}
void *mm_scene_load(void *movie, MMU32 number, const MMSceneLoadServices *s)
{
    MMMovieSessionScene header;
    const MMSceneOwnerServices *o = &s->owners;
    MMSceneOwner *owner;
    MMU32 child;
    void *scene;
    if (s->read.header(s->read.context, number, &header) != MM_MOVIE_OK)
        return NULL;
    scene = o->create_scene(o->context, movie);
    if (!scene)
        return NULL;
    owner = o->state(o->context, scene);
    owner->data.firstFrame = header.first_frame;
    owner->data.lastFrame = header.last_frame;
    owner->data.transition = header.transition;
    owner->data.currentFrame = header.first_frame - 1;
    if (s->read.child(s->read.context, number, 0, MM_SCENE_THUMBNAIL_CHUNK, &child))
        owner->owned[MM_SCENE_THUMBNAIL] = load_thumbnail(child, s);
    if (!load_group(scene, owner, number, 0, s) || !load_group(scene, owner, number, 1, s))
        goto unwind;
    mm_chunk_title_read(&owner->data.name, s->title_file, MM_SCENE_CHUNK, number, &s->titles);
    return scene;
unwind:
    mm_scene_owner_unwind(owner, o);
    o->release(o->context, scene);
    return NULL;
}

typedef struct SceneCacheLoad
{
    MMMovieSceneSource source;
    void *movie;
    MMResourceCache *resources;
    MMU32 number;
} SceneCacheLoad;

static int read_cache_title(void *file, MMU32 type, MMU32 number, void *wire, MMU32 capacity, MMU32 *bytes)
{
    const MMResourceCache *cache = file;
    const MMResourceCopyServices *copy = cache->services.copy;
    return mm_resource_cache_read_name(cache, type, number, copy ? copy->legacy_name : NULL,
                                       copy ? copy->titles.context : NULL, wire, capacity, bytes);
}

static void *load_cache_scene(void *context, const MMSceneLoadServices *s)
{
    SceneCacheLoad *request = context;
    MMSceneLoadServices load = *s;
    load.read = mm_movie_scene_reader(&request->source);
    load.resources = request->resources;
    load.title_file = request->resources;
    load.titles.read = read_cache_title;
    load.object_graph = &request->source.graph;
    return mm_scene_load(request->movie, request->number, &load);
}

void *mm_scene_load_cache(void *movie, MMResourceCache *resources, MMU32 number,
                          const MMMovieSession *session, MMSceneLoadScope with_scene)
{
    SceneCacheLoad request;
    request.source.graph = mm_movie_cache_graph(resources);
    if (!request.source.graph.access)
        return NULL;
    request.source.movie = session;
    request.movie = movie;
    request.resources = resources;
    request.number = number;
    return with_scene(movie, load_cache_scene, &request);
}

int mm_scene_resolve_sounds(MMU32 scene, const MMSceneResolveServices *s)
{
    MMSceneTrack *track = &s->owner->tracks[MM_SCENE_FRAMES];
    MMSceneTrackEvent event;
    MMSceneSoundTag tag;
    MMI32 i, j, bytes = 0, count = mm_scene_member_count(s->owner, MM_SCENE_ACTORS);
    MMSceneSound *sound;
    int ok = 0;
    for (i = 0; i < count; ++i)
        if (!s->actor(s->context, mm_scene_member_at(s->owner, MM_SCENE_ACTORS, i), scene))
            return 0;
    if (mm_storage_lock(&track->storage, 0) != MM_STORAGE_OK)
        return 0;
    count = track->rows.count;
    for (i = 0; i < count; ++i)
    {
        if (!mm_scene_track_get(track, i, &event))
            goto done;
        if (event.kind == MM_SCENE_PLAY_SOUND)
        {
            sound = (MMSceneSound *)mm_scene_track_payload(track, i, &bytes);
            if (!mm_scene_sound_span(sound, bytes))
                goto done;
            for (j = 0; j < sound->ctagc; ++j)
            {
                mm_scene_sound_get_tag(sound, j, &tag);
                if (!tag.tag.sid)
                {
                    const MMMovieSoundServices movie = s->movie_sound(s->context);
                    const int resolved = mm_movie_sound_resolve(&tag.tag, tag.child, scene, NULL, &movie);
                    mm_scene_sound_put_tag(sound, j, &tag);
                    if (!resolved)
                        goto done;
                }
            }
        }
    }
    ok = 1;
done:
    return mm_storage_unlock(&track->storage, 0) == MM_STORAGE_OK && ok;
}
