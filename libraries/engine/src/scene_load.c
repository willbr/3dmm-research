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

static int load_group(void *scene, MMSceneOwner *owner, MMU32 number, int start, const MMSceneLoadServices *s)
{
    const MMSceneOwnerServices *o = &s->owners;
    const MMSceneSoundPacketServices *v = &s->packets;
    const MMMovieSceneReader *read = &s->read;
    const unsigned short endian = 1;
    const int native_big = *(const unsigned char *)&endian == 0;
    MMMovieSceneGroup wire;
    MMMovieSceneEvent event;
    MMSceneTrackEvent record;
    MMSceneTrack *group = &owner->tracks[start ? MM_SCENE_STARTS : MM_SCENE_FRAMES];
    void *object;
    MMSceneSound *sound;
    MMSceneSoundTag sound_tag;
    MMTag tag;
    MMU32 i, child;
    MMI32 j;
    int ok;
    if (read->group(read->context, number, start, &wire) != MM_MOVIE_OK)
        return 0;
    for (i = 0; i < wire.count; ++i)
    {
        read->event(read->context, &wire, i, &event);
        record.frame = event.frame;
        record.kind = event.kind;
        if (!start && event.kind == MM_SCENE_PLAY_SOUND)
        {
            sound = mm_scene_sound_decode(event.data, event.bytes, event.big_endian != native_big, v);
            if (!sound)
                goto fail;
            for (j = 0; j < sound->ctagc; ++j)
            {
                mm_scene_sound_get_tag(sound, j, &sound_tag);
                ok = mm_tag_open(&sound_tag.tag, s->resources, s->source_archive, s->tags);
                mm_scene_sound_put_tag(sound, j, &sound_tag);
                if (!ok)
                    break;
            }
            ok = j == sound->ctagc && mm_scene_track_insert(group, i,
                         mm_scene_sound_size(sound->ctagc), sound, &record);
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
                o->sound.free(o->sound.context, sound);
            if (!ok)
                goto fail;
        }
        else if (start && (event.kind == MM_SCENE_ADD_ACTOR || event.kind == MM_SCENE_ADD_TEXT))
        {
            if (!read->child(read->context, number, mm_movie_scene_event_word(&event, 0),
                             event.kind == MM_SCENE_ADD_ACTOR ? MM_SCENE_ACTOR_CHUNK : MM_TEXT_BOX, &child))
                goto fail;
            object = load_object(s, child, event.kind, scene);
            if (!object)
                goto fail;
            if (!mm_scene_track_insert(group, i, sizeof(object), &object, &record))
            {
                o->release(o->context, object);
                goto fail;
            }
        }
        else if (start && event.kind == MM_SCENE_SET_BACKGROUND)
        {
            mm_movie_scene_event_tag(&event, &tag);
            if (!tag.sid)
            {
                if (!owner->owned[MM_SCENE_BACKGROUND_CACHE])
                {
                    s->tags->retain(s->resources);
                    owner->owned[MM_SCENE_BACKGROUND_CACHE] = s->resources;
                }
                tag.cache = owner->owned[MM_SCENE_BACKGROUND_CACHE];
            }
            if (!mm_scene_track_insert(group, i, sizeof(tag), &tag, &record))
                goto fail;
        }
        else if (event.kind == MM_SCENE_CHANGE_CAMERA || (!start && event.kind == MM_SCENE_PAUSE))
        {
            if (!mm_scene_track_insert(group, i, event.bytes, event.data, &record))
                goto fail;
        }
        else
        {
            o->diagnostic(o->context, start ? MM_SCENE_BAD_START : MM_SCENE_BAD_FRAME);
            goto fail; /* Validated wire groups cannot contain these kinds. */
        }
    }
    read->close(read->context, &wire);
    return 1;
fail:
    read->close(read->context, &wire);
    return 0;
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
