/* Composition ownership, partial application, import remapping and C storage. */
#include "mm/movie_compose.h"
#include "mm/actor_data.h"
#include "mm/actor_events.h"
#include "mm/actor_motion.h"
#include "mm/actor_owner.h"
#include "mm/background_resource.h"
#include "mm/graphics_transition.h"
#include "mm/movie_rollcall.h"
#include "mm/movie_root.h"
#include "mm/movie_save.h"
#include "mm/movie_session.h"
#include "mm/movie_sound.h"
#include "mm/scene_content.h"
#include "mm/scene_data.h"
#include "mm/scene_thumbnail.h"
#include "mm/studio_scene_sorter.h"
#include "engine_resource_block_fixture.h"
#include "movie_scene_archive_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x)                                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(x))                                                                                                      \
        {                                                                                                              \
            fprintf(stderr, "line %d: %s\n", __LINE__, #x);                                                            \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)
static void fixture_failure(int line)
{
    fprintf(stderr, "invalid composition fixture at line %d\n", line);
    exit(1);
}

enum
{
    TEMP = 1,
    SAVE,
    CHILD,
    READ_TRANS,
    READ_THUMB,
    THUMB,
    CLONE,
    DELETE_ROOT,
    READ_TABLE,
    APPEND_ACTOR,
    ADJUST,
    ADOPT,
    SOUNDS,
    READ_SCENE,
    START,
    ADD_ACTORS,
    ACTOR_TOOLS,
    TEXT_TOOLS,
    DELETE_CHILD,
    WRITE_TRANS,
    WRITE_TITLE,
    NUKED,
    INVALIDATE,
    ROLL_CHANGED,
    CLOSE_SCENE,
    CLOSE_TAG,
    REBIND_MATERIALS,
    REBIND_BACKGROUND,
    LINK_SOUNDS
};
enum { TEST_MATERIAL = 0x4d54524c, SOURCE_MATERIAL = 31, TARGET_MATERIAL = 0,
       SOURCE_BACKGROUND = 32, TARGET_BACKGROUND = 0 };
typedef struct Test Test;
typedef struct Object
{
    Test *test;
    int id, refs;
} Object;
struct Test
{
    MMMovieComposeServices s;
    MMMovieSceneServices scene_services;
    MMMovieState data;
    MMMovieScenes scenes;
    MMMovieSaveState save_state;
    MMCompositeMovie composite;
    ChunkIndexFixture archives[2];
    Object resources[3], thumbs[3], open, read;
    MMTagServices rollcall_tags;
    int fail, failAt, calls[40], events[256], n, badRef;
    int withActors, actorIds[2], adjusted[8], adjustCount;
    int deleted[8], deletedCount, adopted, removedActors, closed;
    int diagnostic[MM_COMPOSE_MISSING_COPY_ROOT + 1], withSounds, copiedName;
    int memoryCalls, allocFailAt, blocks, sceneScopes, sceneBound;
    int readingSource, fileRefs, actorBlocks, closedTags[2], tagCloses;
    int pack_import_groups, decoded_graph_records;
    ResourceTestBlock block;
    MMHandleServices handles;
    MMChunkPayloadServices payloads;
    MMResourceCache cache;
    MMSceneOwner scene_owner;
    MMActorOwner start_actors[2];
    MMActorEventTable start_empty_events;
    int removed_only_reference;
    unsigned char bytes[4096];
    MMU32 size, writingActor;
};
static void note(Test *t, int operation)
{
    t->events[t->n++] = operation;
}
static int fails(Test *t, int operation)
{
    note(t, operation);
    ++t->calls[operation];
    return t->fail == operation && t->calls[operation] == t->failAt;
}
static int position(Test *t, int operation)
{
    int i;
    for (i = 0; i < t->n; ++i)
        if (t->events[i] == operation)
            return i;
    return -1;
}
static void retain(void *p)
{
    Object *o = p;
    note(o->test, 100 + o->id);
    ++o->refs;
}
static void release(void *p)
{
    Object *o = p;
    note(o->test, 200 + o->id);
    if (--o->refs < 0)
        o->test->badRef = 1;
}
static int temporary(void *p)
{
    return !fails(p, TEMP);
}
static int save(void *p)
{
    return !fails(p, SAVE);
}
static void *archive_context(void *p)
{
    return p;
}
static ChunkIndexFixture *archive(void *p)
{
    Object *o = p;
    if (o->id != 1 && o->id != 2)
        fixture_failure(__LINE__);
    return &o->test->archives[o->id - 1];
}
static MMU32 edit_count(void *p)
{
    ChunkIndexFixture *index = p;
    Test *t = index->observer;
    if (t->fail == CHILD && !t->calls[CHILD] && fails(t, CHILD))
        return 0;
    return fixture_chunk_count(p);
}
static MMChunkEdit edit_archive(void *p)
{
    MMChunkEdit edit = fixture_chunk_edit(archive(p));
    edit.count = edit_count;
    return edit;
}
static int allocate_payload(void *p, MMU32 bytes, MMChunkLocation *location)
{
    Test *t = ((ChunkIndexFixture *)p)->observer;
    if (bytes > sizeof(t->bytes) - t->size)
        fixture_failure(__LINE__);
    location->file = t;
    location->offset = t->size;
    location->bytes = bytes;
    location->flags = 0;
    t->size += bytes;
    return 1;
}
static int read_payload(void *p, void *f, MMU32 offset, void *bytes, size_t size)
{
    Test *t = p;
    if (f != p || offset > t->size || size > t->size - offset)
        fixture_failure(__LINE__);
    memcpy(bytes, t->bytes + offset, size);
    return 1;
}
static int write_payload(void *p, void *f, MMU32 offset, const void *bytes, size_t size)
{
    Test *t = p;
    if (f != p || offset > t->size || size > t->size - offset)
        fixture_failure(__LINE__);
    if (size == MM_SCENE_HEADER_BYTES && !t->fileRefs && fails(t, WRITE_TRANS))
        return 0;
    if (t->writingActor)
    {
        MMActorHeader header;
        MMU32 actor = t->writingActor;
        t->writingActor = 0;
        if (size != sizeof(header) || (actor != 100 && actor != 101))
            fixture_failure(__LINE__);
        if (fails(t, ADJUST))
            return 0;
        memcpy(&header, bytes, sizeof(header));
        t->actorIds[actor - 100] = header.actor_id;
        t->adjusted[t->adjustCount++] = (int)actor;
    }
    memcpy(t->bytes + offset, bytes, size);
    return 1;
}
static void retain_payload(void *p, void *f)
{
    if (f != p)
        fixture_failure(__LINE__);
    ++((Test *)p)->fileRefs;
}
static void release_payload(void *p, void *f)
{
    Test *t = p;
    if (f != p || !t->fileRefs)
        fixture_failure(__LINE__);
    --t->fileRefs;
    t->readingSource = 0;
}
static MMArchiveWriter compose_archive(void *file)
{
    MMArchiveWriter writer = {0};
    writer.edit = fixture_chunk_edit(archive(file));
    writer.edit.allocate = allocate_payload;
    writer.payloads = &((Object *)file)->test->payloads;
    writer.system = MM_TEXT_WINDOWS;
    return writer;
}
static MMChunkAccess live_chunks(void *file)
{
    return fixture_chunk_access(archive(file));
}
static void graph_access(void *file, MMChunkAccess *out)
{
    *out = live_chunks(file);
}
static int graph_payload(void *file, const MMChunkEntry *entry, MMMovieReceiveBytes read, void *context)
{
    Test *t = ((Object *)file)->test;
    MMMemoryStream payload;
    if (entry->type == MM_SCENE_CHUNK || entry->type == MM_SCENE_THUMBNAIL_TYPE ||
        entry->type == MM_SCENE_START_GROUP || entry->type == MM_ACTOR_EVENTS_CHUNK)
    {
        MMChunkPayloadServices services = t->payloads;
        int result;
        services.handles = t->cache.services.handles;
        return mm_chunk_read_payload(&services, file, entry->type, entry->number, read, context, &result) == MM_CHUNK_OK
                   ? result : MM_MOVIE_BAD_FILE;
    }
    if (entry->type != MM_ACTOR_CHUNK || entry->offset > t->size || entry->bytes > t->size - entry->offset)
        return MM_MOVIE_BAD_FILE;
    mm_memory_stream_init(&payload, t->bytes + entry->offset, entry->bytes);
    t->writingActor = entry->number;
    return read(context, &payload.stream);
}
static void compose_graph(void *file, MMMovieSessionGraph *out)
{
    MMMovieSessionGraph graph = {NULL, graph_access, NULL, graph_payload, NULL, NULL};
    graph.context = file;
    *out = graph;
}
static MMResourceCache *compose_cache(void *resources)
{
    return &((Object *)resources)->test->cache;
}
static int locate_payload(void *file, MMU32 type, MMU32 number, MMBlockFile *out, int *packed)
{
    const Object *object = file;
    Test *t = object->test;
    const MMChunkAccess chunks = live_chunks(file);
    MMChunkEntry entry;
    MMU32 row;
    if ((type == MM_ROLLCALL_CHUNK && object->id == 1 && fails(t, READ_TABLE)) ||
        (type == MM_MOVIE_CHUNK && object->id == 2 && fails(t, CLONE)) ||
        (type == TEST_MATERIAL && object->id == 2 && fails(t, REBIND_MATERIALS)) ||
        (type == MM_BACKGROUND && object->id == 2 && fails(t, REBIND_BACKGROUND)) ||
        (type == MM_SCENE_CHUNK && fails(t, READ_TRANS)) ||
        mm_chunk_find(&chunks, type, number, &row) != MM_CHUNK_OK ||
        mm_chunk_at(&chunks, row, &entry) != MM_CHUNK_OK)
        return 0;
    out->file = t;
    out->offset = entry.offset;
    out->length = entry.bytes;
    *packed = (entry.flags & MM_CHUNK_PACKED) != 0;
    t->readingSource = type == MM_ROLLCALL_CHUNK && object->id == 1;
    return 1;
}
static int decode_payload(void *c, void **handle)
{
    (void)c;
    (void)handle;
    return 0;
}

static int decode_graph_record(void *context, void **handle)
{
    Test *t = context;
    MMU32 size = resource_handle_size(NULL, *handle);
    unsigned char *bytes = resource_handle_lock(NULL, *handle);
    if (size <= 8 || memcmp(bytes, "TEST", 4) || bytes[7] != size - 8)
        fixture_failure(__LINE__);
    memmove(bytes, bytes + 8, size - 8);
    resource_handle_unlock(NULL, *handle);
    ++t->decoded_graph_records;
    return resource_handle_resize(NULL, handle, size - 8);
}

static void seed_rollcall(void *file, MMU32 movie)
{
    const Test *t = ((Object *)file)->test;
    MMRollCallTable table;
    MMRollCallActor row;
    const MMArchiveWriter writer = compose_archive(file);
    char name[144];
    MMU32 written;
    int i;
    if (mm_rollcall_table_init(&table, sizeof(row), 1, MM_TEXT_WINDOWS, 0, NULL) != MM_STORAGE_OK)
        fixture_failure(__LINE__);
    for (i = 0; t->withActors && i < 2; ++i)
    {
        memset(name, 'A' + i, sizeof(name));
        memset(&row, 0, sizeof(row));
        row.data.actor_id = i * 2 + 5;
        row.data.reference_count = 3;
        row.data.template_number = (MMU32)i;
        if (!mm_rollcall_table_add(&table, name, sizeof(name), &row))
            fixture_failure(__LINE__);
    }
    if (!mm_movie_write_rollcall(&writer, movie, &table, &written))
        fixture_failure(__LINE__);
    mm_rollcall_table_dispose(&table);
}
static void seed_actor_chunks(void *file, MMU32 first_scene, int scenes)
{
    const Test *t = ((Object *)file)->test;
    MMActorHeader header = {0};
    const MMArchiveWriter writer = compose_archive(file);
    const MMChunkChild first = {MM_ACTOR_CHUNK, 100, 0}, nested = {MM_ACTOR_CHUNK, 101, 0};
    int i;
    header.order = 1;
    header.system = MM_TEXT_WINDOWS;
    header.actor_id = t->actorIds[0];
    if (!mm_actor_write_header(first.number, &header, &writer))
        fixture_failure(__LINE__);
    header.actor_id = t->actorIds[1];
    if (!mm_actor_write_header(nested.number, &header, &writer) ||
        mm_chunk_adopt(&writer.edit, first.type, first.number, &nested, 1) != MM_CHUNK_OK)
        fixture_failure(__LINE__);
    for (i = 0; i < scenes; ++i)
        if (mm_chunk_adopt(&writer.edit, MM_SCENE_CHUNK, first_scene + (MMU32)i, &first, 1) != MM_CHUNK_OK)
            fixture_failure(__LINE__);
}
static void seed_scene_header(void *file, MMU32 number, MMI32 transition)
{
    MMSceneState scene;
    MMChunkLocation location;
    ChunkIndexFixture *index = archive(file);
    const MMChunkAccess chunks = live_chunks(file);
    MMU32 row;
    if (mm_chunk_find(&chunks, MM_SCENE_CHUNK, number, &row) != MM_CHUNK_OK ||
        !allocate_payload(index, MM_SCENE_HEADER_BYTES, &location) || !mm_scene_init(&scene, 1))
        fixture_failure(__LINE__);
    scene.transition = transition;
    if (!mm_scene_encode_header(&scene, MM_TEXT_WINDOWS, 0, ((Object *)file)->test->bytes + location.offset))
        fixture_failure(__LINE__);
    index->rows[row].entry.bytes = location.bytes;
    index->rows[row].entry.offset = location.offset;
}
static const unsigned char scene_title[] = {3, 3, 5, 'S', 'c', 'e', 'n', 'e', 0};
static const unsigned char source_title[] = {2, 2, 6, 'I', 'm', 'p', 'o', 'r', 't', 0};
static const unsigned char copied_title[] = {3, 3, 6, 'I', 'm', 'p', 'o', 'r', 't', 0};
static MMI32 convert_title(void *p, const void *input, MMU32 bytes, int encoding, void *output, MMU32 capacity)
{
    (void)p;
    if (encoding != MM_TEXT_MAC || bytes > capacity)
        fixture_failure(__LINE__);
    memcpy(output, input, bytes);
    return (MMI32)bytes;
}
static int load_scene_title(void *file, MMU32 type, MMU32 number, void *wire, MMU32 capacity, MMU32 *written)
{
    const Object *object = file;
    const unsigned char *title;
    size_t bytes;
    if (type == MM_MOVIE_CHUNK && number == 20 && object->id == 2)
    {
        title = source_title;
        bytes = sizeof(source_title);
    }
    else if (type == MM_SCENE_CHUNK && object->id == 1)
    {
        title = scene_title;
        bytes = sizeof(scene_title);
    }
    else
        return 0;
    if (capacity < bytes)
        fixture_failure(__LINE__);
    memcpy(wire, title, bytes);
    *written = (MMU32)bytes;
    return 1;
}
static int save_scene_title(void *file, MMU32 type, MMU32 number, const void *wire, MMU32 bytes)
{
    const Object *object = file;
    if (type == MM_MOVIE_CHUNK && number == 20 && object->id == 1)
    {
        if (bytes != sizeof(copied_title) || memcmp(wire, copied_title, bytes))
            fixture_failure(__LINE__);
        ++object->test->copiedName;
        return 1;
    }
    if (type != MM_SCENE_CHUNK || bytes != sizeof(scene_title) || memcmp(wire, scene_title, bytes))
        fixture_failure(__LINE__);
    return !fails(object->test, WRITE_TITLE);
}
static MMI32 stored_transition(void *file, MMU32 scene)
{
    const MMChunkAccess chunks = live_chunks(file);
    MMChunkEntry entry;
    MMMemoryStream stream;
    MMSceneState decoded;
    MMU32 row;
    if (mm_chunk_find(&chunks, MM_SCENE_CHUNK, scene, &row) != MM_CHUNK_OK ||
        mm_chunk_at(&chunks, row, &entry) != MM_CHUNK_OK || !mm_scene_init(&decoded, 1) ||
        !mm_memory_stream_init(&stream, ((Object *)file)->test->bytes + entry.offset, entry.bytes) ||
        !mm_scene_decode_header(&stream.stream, &decoded))
        fixture_failure(__LINE__);
    return decoded.transition;
}
static MMSceneOwner *compose_scene_owner(void *p, void *scene)
{
    Test *t = p;
    if (!t->sceneBound || scene != t->scenes.open)
        fixture_failure(__LINE__);
    return &t->scene_owner;
}
static const unsigned char thumbnail_bytes[] = {1, 3, 7};
static void seed_thumbnail(void *file, MMU32 first, MMU32 count, int packed)
{
    const MMArchiveWriter archive = compose_archive(file);
    MMChunkChild thumbnail = {MM_SCENE_THUMBNAIL_TYPE, 0, 0};
    MMU32 i;
    if (mm_chunk_add_bytes(&archive.edit, archive.payloads->files, thumbnail.type,
                           thumbnail_bytes, sizeof(thumbnail_bytes), &thumbnail.number) != MM_CHUNK_OK)
        fixture_failure(__LINE__);
    if (packed && mm_chunk_set_flag(&archive.edit, thumbnail.type, thumbnail.number, MM_CHUNK_PACKED, 1) != MM_CHUNK_OK)
        fixture_failure(__LINE__);
    for (i = 0; i < count; ++i)
        if (mm_chunk_adopt(&archive.edit, MM_SCENE_CHUNK, first + i, &thumbnail, 1) != MM_CHUNK_OK)
            fixture_failure(__LINE__);
}
static void *decode_thumbnail(void *p, const MMReadStream *stream)
{
    Test *t = p;
    unsigned char bytes[sizeof(thumbnail_bytes)];
    if (stream->length != sizeof(bytes) || !mm_read_exact(stream, 0, bytes, sizeof(bytes)) ||
        memcmp(bytes, thumbnail_bytes, sizeof(bytes)))
        fixture_failure(__LINE__);
    if (fails(t, READ_THUMB))
        return 0;
    ++t->thumbs[0].refs;
    return &t->thumbs[0];
}
static void *thumbnail(void *p)
{
    Test *t = ((Object *)p)->test;
    return fails(t, THUMB) ? NULL : &t->thumbs[1];
}
static MMU32 seed_material_track(const MMMovieArchiveEditor *editor, MMU32 material)
{
    const MMActorEventServices events = mm_actor_events_services(NULL);
    MMActorEventTable *runtime = mm_actor_events_create(NULL, 0, 0), *wire;
    MMActorEvent event = {0};
    MMActorCostume costume = {0};
    MMStorageWriter writer;
    MMU32 track = 0;
    event.aet = MM_ACTOR_COSTUME;
    costume.tag.type = TEST_MATERIAL;
    costume.tag.number = material;
    if (!runtime || !mm_actor_events_insert(runtime, 0, sizeof(costume), &costume, &event))
        fixture_failure(__LINE__);
    wire = mm_actor_write_events(runtime, &events);
    if (!wire || !editor->add(editor->context, MM_ACTOR_EVENTS_CHUNK, mm_actor_events_wire_size(wire), &track,
                              &writer) || !mm_actor_events_write(wire, MM_TEXT_WINDOWS, 0, &writer))
        fixture_failure(__LINE__);
    mm_actor_events_release(wire);
    mm_actor_events_release(runtime);
    return track;
}
static int pack_fixture_record(const MMArchiveWriter *archive, const Test *t, MMU32 type, MMU32 number)
{
    const MMChunkAccess chunks = mm_chunk_edit_access(&archive->edit);
    unsigned char bytes[8 + 128] = {'T', 'E', 'S', 'T'};
    MMChunkEntry entry;
    MMU32 position;
    if (mm_chunk_find(&chunks, type, number, &position) != MM_CHUNK_OK ||
        mm_chunk_at(&chunks, position, &entry) != MM_CHUNK_OK || entry.bytes > sizeof(bytes) - 8)
        return 0;
    bytes[7] = (unsigned char)entry.bytes;
    memcpy(bytes + 8, t->bytes + entry.offset, entry.bytes);
    return mm_chunk_put_bytes(&archive->edit, archive->payloads->files, type, number, bytes, 8 + entry.bytes) ==
               MM_CHUNK_OK && mm_chunk_set_flag(&archive->edit, type, number, MM_CHUNK_PACKED, 1) == MM_CHUNK_OK;
}

static void seed_embedded_assets(Test *t, void *source, MMU32 scene)
{
    const MMArchiveWriter output = compose_archive(source);
    MMMovieArchiveFile binding;
    MMMovieArchiveEditor editor;
    MMChunkChild track = {MM_ACTOR_EVENTS_CHUNK, 0, 0};
    fixture_chunk_add(archive(source), TEST_MATERIAL, SOURCE_MATERIAL);
    fixture_chunk_add(archive(source), MM_BACKGROUND, SOURCE_BACKGROUND);
    /* Occupy the source numbers with unrelated destination resources. */
    fixture_chunk_add(&t->archives[0], TEST_MATERIAL, SOURCE_MATERIAL);
    fixture_chunk_add(&t->archives[0], MM_BACKGROUND, SOURCE_BACKGROUND);
    if (!mm_movie_archive_file_init(&binding, source, &output, &t->s.titles, NULL))
        fixture_failure(__LINE__);
    editor = mm_movie_archive_file_editor(&binding, 1, NULL);
    if (!mm_scene_archive_opening_background(&editor, scene, 1, 0, SOURCE_BACKGROUND))
        fixture_failure(__LINE__);
    if (t->pack_import_groups)
    {
        const MMChunkAccess chunks = mm_chunk_edit_access(&output.edit);
        MMU32 group;
        if (mm_chunk_link_number(&chunks, MM_SCENE_CHUNK, scene, 1, MM_SCENE_START_GROUP, &group) != MM_CHUNK_OK ||
            !pack_fixture_record(&output, t, MM_SCENE_START_GROUP, group))
            fixture_failure(__LINE__);
    }
    track.number = seed_material_track(&editor, SOURCE_MATERIAL);
    if (t->pack_import_groups && !pack_fixture_record(&output, t, track.type, track.number))
        fixture_failure(__LINE__);
    if (mm_chunk_adopt(&output.edit, MM_ACTOR_CHUNK, 100, &track, 1) != MM_CHUNK_OK)
        fixture_failure(__LINE__);
    if (t->fail == REBIND_MATERIALS)
    {
        fixture_chunk_add(archive(source), TEST_MATERIAL, SOURCE_MATERIAL + 1);
        track.number = seed_material_track(&editor, SOURCE_MATERIAL + 1);
        if (t->pack_import_groups && !pack_fixture_record(&output, t, track.type, track.number))
            fixture_failure(__LINE__);
    }
    if (mm_chunk_adopt(&output.edit, MM_ACTOR_CHUNK, 101, &track, 1) != MM_CHUNK_OK)
        fixture_failure(__LINE__);
    mm_movie_archive_file_clear(&binding);
}
static void seed_import(Test *t, const MMComposeMovie *movie)
{
    void *file = movie->resources;
    const MMArchiveWriter writer = compose_archive(file);
    const MMChunkAccess chunks = live_chunks(file);
    MMChunkEntry entry;
    unsigned char prefix[MM_MOVIE_PREFIX_BYTES];
    MMU32 position, first = movie->number * 10;
    if (mm_chunk_find(&chunks, MM_MOVIE_CHUNK, movie->number, &position) != MM_CHUNK_OK ||
        mm_chunk_at(&chunks, position, &entry) != MM_CHUNK_OK)
        fixture_failure(__LINE__);
    mm_movie_encode_root(MM_TEXT_WINDOWS, 0, prefix);
    if (mm_chunk_put_bytes(&writer.edit, writer.payloads->files, MM_MOVIE_CHUNK, movie->number,
                           prefix, sizeof(prefix)) != MM_CHUNK_OK)
        fixture_failure(__LINE__);
    seed_rollcall(file, movie->number);
    if (t->withActors)
    {
        seed_actor_chunks(file, first, (int)entry.child_count);
        seed_embedded_assets(t, file, first);
    }
    if (t->fail == LINK_SOUNDS)
    {
        const MMChunkChild sound = {MM_SOUND_CHUNK, 0, 0};
        fixture_chunk_add(archive(file), sound.type, sound.number);
        if (mm_chunk_adopt(&writer.edit, MM_MOVIE_CHUNK, movie->number, &sound, 1) != MM_CHUNK_OK)
            fixture_failure(__LINE__);
    }
    if (t->withSounds || t->fail == SOUNDS)
    {
        MMChunkChild sound = {MM_SOUND_CHUNK, 27, 5};
        fixture_chunk_add(archive(file), sound.type, sound.number);
        if (mm_chunk_adopt(&writer.edit, MM_SCENE_CHUNK, first, &sound, 1) != MM_CHUNK_OK)
            fixture_failure(__LINE__);
        sound.slot = 7;
        if (mm_chunk_adopt(&writer.edit, MM_SCENE_CHUNK, first, &sound, 1) != MM_CHUNK_OK)
            fixture_failure(__LINE__);
    }
}
static void erase_entry(void *p, const MMChunkEntry *entry)
{
    Test *t = p;
    if (entry->type == MM_MOVIE_CHUNK)
    {
        note(t, DELETE_ROOT);
        t->deleted[t->deletedCount++] = (int)entry->number;
    }
}
static void retain_rollcall(void *p)
{
    Object *resource = p;
    Test *t = resource->test;
    if (resource != &t->resources[0] || !t->readingSource)
        fixture_failure(__LINE__);
    ++resource->refs;
}
static void *resize_actors(void *p, void *data, MMU32 before, MMU32 size, int priority)
{
    Test *t = p;
    int fresh = !data;
    void *result;
    (void)before;
    (void)priority;
    if (!t->readingSource && t->fail == APPEND_ACTOR && t->data.actors.count == (MMU32)t->failAt)
        return NULL;
    result = realloc(data, size);
    if (result && fresh)
        ++t->actorBlocks;
    return result;
}
static void free_actors(void *p, void *data, MMU32 size)
{
    Test *t = p;
    (void)size;
    --t->actorBlocks;
    free(data);
}
static void release_rollcall(void *p)
{
    Object *resource = p;
    if (resource != &resource->test->resources[0] || resource->refs < 2)
        fixture_failure(__LINE__);
    --resource->refs;
}
static void publish_rollcall(void *p, const MMTag *tag)
{
    Test *t = p;
    if (!tag->cache)
    {
        if (t->tagCloses >= 2)
            fixture_failure(__LINE__);
        t->closedTags[t->tagCloses++] = (int)tag->number;
        note(t, CLOSE_TAG);
    }
}
static int insert_link(void *p, MMU32 root, const MMChunkChild *child)
{
    Test *t = p;
    if (root == 10 && child->type == MM_SOUND_CHUNK)
        return !fails(t, SOUNDS);
    if (root != 10 || child->type != MM_SCENE_CHUNK)
        return 1;
    if (fails(t, ADOPT))
        return 0;
    ++t->adopted;
    return 1;
}
static void unexpected_sound_issue(void *p, int issue)
{
    (void)p;
    fprintf(stderr, "unexpected movie sound issue %d\n", issue);
    fixture_failure(__LINE__);
}
static void *read_scene(void *p, void *resources, MMU32 number, const struct MMMovieSession *session)
{
    Test *t = p;
    (void)resources;
    (void)number;
    if (session)
        fixture_failure(__LINE__);
    if (fails(t, READ_SCENE))
        return 0;
    t->read.refs = 1;
    return &t->read;
}
static int start(void *p)
{
    return !fails(((Object *)p)->test, START);
}
static int add_actors(void *p)
{
    return !fails(((Object *)p)->test, ADD_ACTORS);
}
static void remove_actors(void *p)
{
    ++((Object *)p)->test->removedActors;
}
static void actor_tools(void *p)
{
    fails(p, ACTOR_TOOLS);
}
static void text_tools(void *p)
{
    fails(p, TEXT_TOOLS);
}
static void erase_link(void *p, MMU32 root, const MMChunkChild *child)
{
    if (root == 10 && child->type == MM_SCENE_CHUNK)
        fails(p, DELETE_CHILD);
}
static void bad_archive_edit(void *p, int issue)
{
    (void)p;
    fprintf(stderr, "unexpected archive issue %d\n", issue);
    fixture_failure(__LINE__);
}
static void nuked(void *p)
{
    if (!((Test *)p)->save_state.autosaveDirty)
        fixture_failure(__LINE__);
    fails(p, NUKED);
}
static void invalidate(void *p)
{
    if (!((Test *)p)->save_state.autosaveDirty)
        fixture_failure(__LINE__);
    fails(p, INVALIDATE);
}
static void changed(void *p)
{
    fails(p, ROLL_CHANGED);
}
static void diagnostic(void *p, int code)
{
    ++((Test *)p)->diagnostic[code];
}
static void close_scene(void *p, void *scene)
{
    Test *t = p;
    fails(t, CLOSE_SCENE);
    ++t->closed;
    release(scene);
}
static void *resize(void *p, void *old, MMU32 before, MMU32 bytes, int priority)
{
    Test *t = p;
    void *result;
    (void)before;
    (void)priority;
    ++t->memoryCalls;
    if (t->allocFailAt && t->memoryCalls >= t->allocFailAt)
        return 0;
    result = realloc(old, bytes);
    if (result && !old)
        ++t->blocks;
    return result;
}
static void free_buffer(void *p, void *memory, MMU32 bytes)
{
    Test *t = p;
    (void)bytes;
    --t->blocks;
    free(memory);
}
static void object(Object *o, Test *t, int id, int refs)
{
    o->test = t;
    o->id = id;
    o->refs = refs;
}
static int with_compose_scenes(void *p, MMMovieSceneOperation operation, void *request)
{
    Test *t = p;
    int result;
    if (t->sceneBound)
        fixture_failure(__LINE__);
    ++t->sceneScopes;
    t->sceneBound = 1;
    result = operation(request, &t->scene_services);
    t->sceneBound = 0;
    return result;
}

static void init(Test *t)
{
    MMMovieComposeServices *s = &t->s;
    MMMovieSceneServices *scenes = &t->scene_services;
    MMStorageAllocator actor_allocator = {NULL, resize_actors, free_actors};
    int i;
    memset(t, 0, sizeof(*t));
    mm_movie_state_init(&t->data, 1);
    t->failAt = 1;
    for (i = 0; i < 3; ++i)
    {
        object(&t->resources[i], t, 1 + i, 1);
        object(&t->thumbs[i], t, 4 + i, i == 1);
    }
    object(&t->open, t, 13, 1);
    object(&t->read, t, 14, 0);
    actor_allocator.context = t;
    if (mm_rollcall_table_init(&t->data.actors, sizeof(MMRollCallActor), 1, 0x0303, 0,
                               &actor_allocator) != MM_STORAGE_OK)
        fixture_failure(__LINE__);
    t->data.actors.storage.min_grow[0] = 0;
    t->actorIds[0] = 5;
    t->actorIds[1] = 7;
    t->data.resources = &t->resources[0];
    t->data.movieNumber = 10;
    t->data.actorIdLimit = 10;
    t->data.sceneCount = 2;
    fixture_scene_seed_movie(&t->archives[0], 10, 100, 2);
    fixture_scene_seed_movie(&t->archives[1], 20, 200, 1);
    fixture_scene_seed_movie(&t->archives[1], 30, 300, 0);
    t->archives[0].observer = t;
    t->archives[1].observer = t;
    seed_scene_header(&t->resources[0], 100, 3);
    seed_scene_header(&t->resources[0], 101, 4);
    seed_scene_header(&t->resources[1], 200, 2);
    t->archives[0].before_insert = insert_link;
    t->archives[0].before_unlink = erase_link;
    t->archives[0].before_delete = erase_entry;
    resource_block_init(&t->block, t, read_payload, write_payload);
    t->block.files.retain = retain_payload;
    t->block.files.release = release_payload;
    t->handles = *t->block.owner.handles;
    t->handles.decode = decode_payload;
    t->payloads.handles = &t->handles;
    t->payloads.files = &t->block.files;
    t->payloads.locate = locate_payload;
    t->cache.file = &t->resources[0];
    t->cache.services.live_chunks = live_chunks;
    t->cache.services.locate = locate_payload;
    t->cache.services.handles = t->payloads.handles;
    t->cache.services.block_files = t->payloads.files;
    seed_thumbnail(&t->resources[0], 100, 2, 0);
    seed_thumbnail(&t->resources[1], 200, 1, 1);
    t->scenes.index = 1;
    t->scenes.open = &t->open;
    t->scene_owner.data.transition = 4;
    s->context = t;
    s->with_scenes = with_compose_scenes;
    s->temporary_before_save = 1;
    s->validate_children = 1;
    s->retain_cache = retain;
    s->release_cache = release;
    s->retain_thumbnail = retain;
    s->release_thumbnail = release;
    s->decode_thumbnail = decode_thumbnail;
    s->thumbnail = thumbnail;
    s->archive = compose_archive;
    s->archive_context = archive_context;
    s->titles.encoding = MM_TEXT_WINDOWS;
    s->titles.convert = convert_title;
    s->titles.read = load_scene_title;
    s->titles.write = save_scene_title;
    s->rollcall.cache = compose_cache;
    s->rollcall.reader.context = t;
    t->rollcall_tags.context = t;
    t->rollcall_tags.retain = retain_rollcall;
    t->rollcall_tags.release = release_rollcall;
    t->rollcall_tags.publish = publish_rollcall;
    s->rollcall.reader.tags = &t->rollcall_tags;
    s->sound_issue = unexpected_sound_issue;
    s->start_scene = start;
    s->add_actors = add_actors;
    s->remove_actors = remove_actors;
    s->actor_tools = actor_tools;
    s->text_tools = text_tools;
    s->scene_nuked = nuked;
    s->diagnostic = diagnostic;
    scenes->context = t;
    scenes->state = &t->scenes;
    scenes->movie = &t->data;
    scenes->save_state = &t->save_state;
    scenes->use_temporary = temporary;
    scenes->autosave = save;
    scenes->retain = retain;
    scenes->release = release;
    scenes->edit = edit_archive;
    scenes->read = read_scene;
    scenes->session.graph = compose_graph;
    scenes->archive_issue = bad_archive_edit;
    scenes->owners.context = t;
    scenes->owners.state = compose_scene_owner;
    scenes->owners.release = close_scene;
    scenes->invalidate = invalidate;
    scenes->rollcall_changed = changed;
    s->allocator.context = t;
    s->allocator.resize = resize;
    s->allocator.release = free_buffer;
}
static int add_external(Test *t, MMU32 root, MMI32 scene_count)
{
    MMMovieState *data = &t->data;
    MMI32 index = (MMI32)t->composite.scene_count;
    int ok;
    data->resources = &t->resources[1];
    data->movieNumber = root;
    data->actorIdLimit = 5;
    data->sceneCount = scene_count;
    t->scenes.index = 0;
    ok = mm_movie_compose_add(&t->composite, &index, &t->s);
    data->resources = &t->resources[0];
    data->movieNumber = 10;
    data->actorIdLimit = 10;
    data->sceneCount = 2;
    t->scenes.index = 1;
    return ok;
}
static int apply_setup(Test *t, int external, MMI32 base_limit)
{
    MMI32 index = 0;
    MMU32 i;
    t->data.actorIdLimit = base_limit;
    if (!mm_movie_compose_add(&t->composite, &index, &t->s) || (external && !add_external(t, 20, 1)))
        return 0;
    if (t->sceneScopes != 1 + external || t->sceneBound)
        fixture_failure(__LINE__);
    for (i = 0; i < t->composite.scene_count; ++i)
        if (!mm_composite_set_transition(&t->composite, i, 1 + (MMI32)i))
            return 0;
    memset(t->calls, 0, sizeof(t->calls));
    t->n = 0;
    return 1;
}
static int cleanup_tags(Test *t)
{
    MMTag tag;
    MMRollCallActor row;
    MMU32 i;
    CHECK(t->actorBlocks == 2);
    for (i = 1; i < t->data.actors.count; ++i)
    {
        CHECK(mm_rollcall_table_extra(&t->data.actors, i, &row));
        tag = mm_movie_rollcall_tag(&row);
        CHECK(tag.cache == &t->resources[0]);
        mm_tag_close(&tag, &t->rollcall_tags);
    }
    CHECK(t->resources[0].refs == 1 && !t->badRef && !t->blocks);
    CHECK(mm_rollcall_table_dispose(&t->data.actors) == MM_STORAGE_OK && !t->actorBlocks);
    return 0;
}
static int seed_destination(Test *t)
{
    MMRollCallActor row;
    memset(&row, 0, sizeof(row));
    row.data.actor_id = 1;
    row.data.reference_count = 2;
    row.data.source_id = 3;
    return mm_rollcall_table_add(&t->data.actors, "Base", 4, &row);
}
static int adding(void)
{
    Test t;
    MMComposeScene scene;
    MMChunkEdit edit;
    MMChunkAccess chunks;
    MMChunkChild thumbnail = {MM_SCENE_THUMBNAIL_TYPE, 0, 0};
    MMI32 index;
    int i;
    const int faults[] = {0, TEMP, SAVE, CHILD, READ_TRANS, READ_THUMB, THUMB};
    for (i = 0; i < (int)(sizeof(faults) / sizeof(faults[0])); ++i)
    {
        init(&t);
        t.fail = faults[i];
        index = 0;
        CHECK(mm_movie_compose_add(&t.composite, &index, &t.s) == !i);
        CHECK(t.events[0] == TEMP && (i == 1 || t.events[1] == SAVE));
        if (!i)
        {
            CHECK(index == 2 && t.composite.scene_count == 2 && t.composite.movie_count == 1 &&
                  t.resources[0].refs == 2);
            CHECK(t.thumbs[0].refs == 1 && t.thumbs[1].refs == 2 &&
                  mm_composite_scene(&t.composite, 1, &scene) && scene.transition == 4);
            CHECK(mm_composite_scene(&t.composite, 0, &scene) && scene.transition == 3);
            mm_composite_empty(&t.composite, release, release);
        }
        else
            CHECK(!index && !t.composite.scene_count && !t.composite.movie_count);
        CHECK(t.resources[0].refs == 1 && !t.thumbs[0].refs && t.thumbs[1].refs == 1 && !t.badRef && !t.blocks);
    }
    for (i = 1; i <= 2; ++i)
    {
        init(&t);
        t.fail = CHILD;
        t.allocFailAt = i;
        index = 0;
        CHECK(!mm_movie_compose_add(&t.composite, &index, &t.s) && !index && !t.blocks);
        CHECK(!t.composite.scene_count && !t.composite.movie_count && !t.calls[CHILD] && t.resources[0].refs == 1);
    }
    init(&t);
    edit = edit_archive(&t.resources[0]);
    chunks = mm_chunk_edit_access(&edit);
    CHECK(mm_scene_thumbnail_link(&chunks, 100, &thumbnail.number) == MM_CHUNK_OK &&
          mm_chunk_change_slot(&edit, MM_SCENE_CHUNK, 100, &thumbnail, 1) == MM_CHUNK_OK);
    index = 0;
    CHECK(!mm_movie_compose_add(&t.composite, &index, &t.s) && !index && !t.calls[READ_THUMB] &&
          t.diagnostic[MM_COMPOSE_MISSING_THUMBNAIL] == 1 && !t.blocks);
    init(&t);
    CHECK(apply_setup(&t, 0, 10));
    t.fail = THUMB;
    index = 1;
    CHECK(!mm_movie_compose_add(&t.composite, &index, &t.s) && index == 1);
    CHECK(t.composite.scene_count == 2 && t.composite.movie_count == 1 && t.blocks == 2 &&
          t.thumbs[0].refs == 1 && t.thumbs[1].refs == 2);
    CHECK(mm_composite_scene(&t.composite, 0, &scene) && scene.transition == 1);
    CHECK(mm_composite_scene(&t.composite, 1, &scene) && scene.transition == 2);
    mm_composite_empty(&t.composite, release, release);
    CHECK(!t.blocks);
    init(&t);
    t.s.temporary_before_save = 0;
    t.data.sceneCount = 0;
    index = 0;
    CHECK(mm_movie_compose_add(&t.composite, &index, &t.s) && !index && !t.calls[TEMP] && t.calls[SAVE] == 1);
    CHECK(!t.composite.scene_count && t.composite.movie_count == 1);
    mm_composite_empty(&t.composite, release, release);
    mm_composite_empty(&t.composite, release, release);
    CHECK(!t.badRef && !t.blocks && t.resources[0].refs == 1);
    return 0;
}

static int packed_sorter(void)
{
    Test t;
    MMHandleServices handles;
    MMArchiveWriter writer;
    MMChunkAccess chunks;
    MMMovieSessionGraph graph;
    MMSceneIO io;
    MMU32 thumbnail;
    MMI32 insertion = 0, transition;
    MMComposeScene scene;
    init(&t);
    handles = *t.cache.services.handles;
    handles.context = &t;
    handles.decode = decode_graph_record;
    t.cache.services.handles = &handles;
    writer = compose_archive(&t.resources[0]);
    chunks = mm_chunk_edit_access(&writer.edit);
    CHECK(mm_scene_thumbnail_link(&chunks, 100, &thumbnail) == MM_CHUNK_OK &&
          pack_fixture_record(&writer, &t, MM_SCENE_CHUNK, 100) &&
          pack_fixture_record(&writer, &t, MM_SCENE_THUMBNAIL_TYPE, thumbnail));
    CHECK(mm_movie_compose_add(&t.composite, &insertion, &t.s) && insertion == 2);
    CHECK(t.decoded_graph_records == 2);
    CHECK(mm_composite_scene(&t.composite, 0, &scene) && scene.thumbnail == &t.thumbs[0] && scene.transition == 3);
    CHECK(mm_composite_set_transition(&t.composite, 0, 2) && mm_movie_compose_apply(&t.composite, &t.s));
    CHECK(t.decoded_graph_records == 3 && stored_transition(&t.resources[0], 100) == 2);
    compose_graph(&t.resources[0], &graph);
    io = mm_scene_graph_io(&t.resources[0], &writer, &t.s.titles, &graph);
    CHECK(mm_scene_transition_read(100, 1, &transition, &io) && transition == 2 && t.decoded_graph_records == 3);
    mm_composite_empty(&t.composite, release, release);
    CHECK(!t.fileRefs && !t.blocks && t.resources[0].refs == 1 && !t.thumbs[0].refs && t.thumbs[1].refs == 1);
    return 0;
}
static int merge_fixture(Test *t, MMI32 offset)
{
    const int before = t->sceneScopes;
    int result;
    seed_rollcall(&t->resources[0], t->data.movieNumber);
    if (t->withActors)
        seed_actor_chunks(&t->resources[0], 100, 2);
    result = mm_movie_compose_merge(t->data.movieNumber, offset, &t->s);
    if (t->sceneScopes != before + 1 || t->sceneBound)
        fixture_failure(__LINE__);
    return result;
}
static int merging(void)
{
    Test t;
    int i, offset;
    MMRollCallActor row;
    const void *name;
    MMU32 count;
    for (offset = -3; offset <= 10; offset += 13)
    {
        init(&t);
        CHECK(seed_destination(&t));
        t.withActors = 1;
        CHECK(merge_fixture(&t, offset));
        CHECK(t.data.actors.count == 3 && !t.blocks);
        CHECK(mm_rollcall_table_extra(&t.data.actors, 1, &row));
        CHECK(row.data.actor_id == 5 + offset && !row.data.reference_count);
        CHECK(mm_rollcall_table_name(&t.data.actors, 1, &name, &count) && count == 144 &&
              ((const char *)name)[143] == 'A');
        CHECK(t.adjustCount == (offset > 0 ? 2 : 0) && t.actorIds[0] == 5 + (offset > 0 ? offset : 0));
        if (offset > 0)
            CHECK(t.adjusted[0] == 100 && t.adjusted[1] == 101 && t.actorIds[1] == 17);
        CHECK(!cleanup_tags(&t));
    }
    for (i = 1; i <= 2; ++i)
    {
        init(&t);
        CHECK(seed_destination(&t));
        t.withActors = 1;
        t.fail = APPEND_ACTOR;
        t.failAt = i;
        CHECK(!merge_fixture(&t, 10) && t.data.actors.count == 1);
        CHECK(t.tagCloses == 2 && t.closedTags[0] == (i == 1 ? 1 : 0) &&
              t.closedTags[1] == (i == 1 ? 0 : 1) && !t.adjustCount);
        CHECK(!cleanup_tags(&t));
    }
    init(&t);
    CHECK(seed_destination(&t));
    t.withActors = 1;
    t.fail = ADJUST;
    t.failAt = 2;
    CHECK(!merge_fixture(&t, 10) && t.data.actors.count == 1 && t.actorIds[0] == 15 &&
          t.actorIds[1] == 7);
    CHECK(t.tagCloses == 2 && t.closedTags[0] == 1 && t.closedTags[1] == 0 && !cleanup_tags(&t));
    init(&t);
    CHECK(seed_destination(&t));
    t.withActors = 1;
    t.allocFailAt = 2;
    CHECK(!merge_fixture(&t, 10) && !t.adjustCount && t.data.actors.count == 1 && !t.blocks);
    CHECK(!cleanup_tags(&t));
    init(&t);
    CHECK(seed_destination(&t));
    t.withActors = 1;
    t.allocFailAt = 1;
    CHECK(merge_fixture(&t, 10) && !t.adjustCount && t.data.actors.count == 3 && !t.blocks);
    CHECK(!cleanup_tags(&t));
    init(&t);
    CHECK(seed_destination(&t));
    t.fail = READ_TABLE;
    CHECK(!merge_fixture(&t, 10) && t.data.actors.count == 1 && !t.tagCloses && !cleanup_tags(&t));
    return 0;
}
static int rebound_assets(Test *t)
{
    const MMChunkAccess chunks = live_chunks(&t->resources[0]);
    const MMActorEventServices services = mm_actor_events_services(NULL);
    MMChunkEntry entry;
    MMMemoryStream stream;
    MMActorCostume costume;
    void *events;
    unsigned char expected[MM_SCENE_BACKGROUND_GROUP_BYTES];
    MMU32 actor, number, row;
    CHECK(mm_chunk_link_number(&chunks, MM_SCENE_CHUNK, 200, 0, MM_BACKGROUND, &number) == MM_CHUNK_OK &&
          number == TARGET_BACKGROUND);
    CHECK(mm_chunk_link_number(&chunks, MM_SCENE_CHUNK, 200, 1, MM_SCENE_START_GROUP, &number) == MM_CHUNK_OK &&
          mm_chunk_find(&chunks, MM_SCENE_START_GROUP, number, &row) == MM_CHUNK_OK &&
          mm_chunk_at(&chunks, row, &entry) == MM_CHUNK_OK && entry.bytes == sizeof(expected));
    CHECK(mm_scene_encode_background_group(MM_TEXT_WINDOWS, 0, 1, 0, TARGET_BACKGROUND, expected) &&
          !memcmp(t->bytes + entry.offset, expected, sizeof(expected)));
    for (actor = 100; actor <= 101; ++actor)
    {
        CHECK(mm_chunk_link_number(&chunks, MM_ACTOR_CHUNK, actor, 0, TEST_MATERIAL, &number) == MM_CHUNK_OK &&
              number == TARGET_MATERIAL);
        CHECK(mm_chunk_link_number(&chunks, MM_ACTOR_CHUNK, actor, 0, MM_ACTOR_EVENTS_CHUNK, &number) == MM_CHUNK_OK &&
              mm_chunk_find(&chunks, MM_ACTOR_EVENTS_CHUNK, number, &row) == MM_CHUNK_OK &&
              mm_chunk_at(&chunks, row, &entry) == MM_CHUNK_OK);
        CHECK(mm_memory_stream_init(&stream, t->bytes + entry.offset, entry.bytes) &&
              mm_actor_read_events_stream(&stream.stream, &services, &events) == MM_MOVIE_OK);
        CHECK(mm_actor_events_count(events) == 1 && mm_actor_events_get_payload(events, 0, &costume) &&
              costume.tag.type == TEST_MATERIAL && costume.tag.number == TARGET_MATERIAL);
        mm_actor_events_release(events);
    }
    return 0;
}
static int apply_fixture(Test *t)
{
    const int before = t->sceneScopes;
    MMComposeMovie movie;
    MMU32 i;
    int result;
    for (i = 1; mm_composite_movie(&t->composite, i, &movie); ++i)
        seed_import(t, &movie);
    result = mm_movie_compose_apply(&t->composite, &t->s);
    if (t->sceneScopes != before + 1 || t->sceneBound)
        fixture_failure(__LINE__);
    return result;
}

static void borrowed_object(void *p, void *object)
{
    (void)p;
    (void)object;
}
static MMActorOwner *start_actor(Object *object)
{
    Test *t = object->test;
    if (object != &t->thumbs[0] && object != &t->thumbs[1])
        fixture_failure(__LINE__);
    return &t->start_actors[object - t->thumbs];
}
static void attach_start_actor(void *p, void *object)
{
    Test *t = p;
    start_actor(object)->runtime.scene = &t->scene_owner;
}
static int seek_start_actor(void *p)
{
    Object *object = p;
    Test *t = object->test;
    MMActorRuntime *actor = &start_actor(object)->runtime;
    if (actor->scene != &t->scene_owner || actor->state.frame != t->scene_owner.data.currentFrame)
        fixture_failure(__LINE__);
    return fails(t, START) ? -2 : 0;
}
static void bind_start_actor(void *p, MMActorPlaybackServices *out)
{
    MMActorPlaybackServices playback = {0};
    playback.owner = start_actor(p);
    playback.timeline = mm_actor_track_timeline_services();
    playback.effects.context = p;
    playback.effects.fault = seek_start_actor;
    *out = playback;
}
static void bind_runtime(void *p, MMSceneRuntimeServices *runtime)
{
    Test *t = ((Object *)p)->test;
    memset(runtime, 0, sizeof(*runtime));
    runtime->events.context = t;
    runtime->events.owner = &t->scene_owner;
    runtime->events.bind_actor_playback = bind_start_actor;
    runtime->events.bind_actor = attach_start_actor;
}
static int add_roll(void *p, void *actor, int template_name)
{
    Test *t = p;
    if (template_name || t->calls[ADD_ACTORS] >= 2 || actor != &t->thumbs[t->calls[ADD_ACTORS]])
        fixture_failure(__LINE__);
    return !fails(t, ADD_ACTORS);
}
static void remove_roll(void *p, void *actor, int only)
{
    Test *t = p;
    if (actor != &t->thumbs[0])
        fixture_failure(__LINE__);
    ++t->removedActors;
    t->removed_only_reference = only;
}
static void bind_content(void *p, MMSceneContentServices *content)
{
    Test *t = ((Object *)p)->test;
    memset(content, 0, sizeof(*content));
    content->context = t;
    content->events.owner = &t->scene_owner;
    content->add_roll = add_roll;
    content->remove_roll = remove_roll;
}
static int typed_scene_actors(void)
{
    Test t;
    MMSceneOwnerServices owners = {0};
    MMSceneTrack *starts;
    const MMSceneTrackEvent actor = {0, MM_SCENE_ADD_ACTOR}, caption = {0, MM_SCENE_ADD_TEXT};
    void *first, *second, *text;
    int i;
    owners.release = borrowed_object;
    for (i = 0; i < 3; ++i)
    {
        init(&t);
        CHECK(apply_setup(&t, i != 2, 10));
        CHECK(mm_scene_owner_init(&t.scene_owner, NULL, 1, NULL));
        starts = &t.scene_owner.tracks[MM_SCENE_STARTS];
        first = &t.thumbs[0];
        second = &t.thumbs[1];
        text = &t.thumbs[2];
        t.start_actors[0].track.events = t.start_actors[1].track.events = &t.start_empty_events;
        t.start_actors[0].runtime.body = first;
        t.start_actors[1].runtime.body = second;
        t.start_actors[0].runtime.state.frame = t.start_actors[1].runtime.state.frame =
            t.scene_owner.data.currentFrame - 1;
        CHECK(mm_scene_track_insert(starts, 0, sizeof(first), &first, &actor));
        CHECK(mm_scene_track_insert(starts, 1, sizeof(text), &text, &caption));
        CHECK(mm_scene_track_insert(starts, 2, sizeof(second), &second, &actor));
        t.scene_services.bind_runtime = bind_runtime;
        t.scene_services.bind_content = bind_content;
        t.s.start_scene = NULL;
        t.s.add_actors = NULL;
        t.s.remove_actors = NULL;
        t.fail = i == 1 ? ADD_ACTORS : i == 2 ? START : 0;
        t.failAt = 2;
        if (i == 2)
            CHECK(mm_composite_remove_scene(&t.composite, 0));
        CHECK(apply_fixture(&t) && t.calls[START] == 2 && !t.read.refs && !t.badRef);
        CHECK(!mm_scene_member_count(&t.scene_owner, MM_SCENE_TEXTS));
        CHECK(t.calls[ADD_ACTORS] == (i == 2 ? 0 : 2) && t.removedActors == (i != 0));
        CHECK(t.removed_only_reference == (i == 2));
        CHECK(t.diagnostic[MM_COMPOSE_IMPORT_ACTORS] == (i == 1) &&
              t.diagnostic[MM_COMPOSE_REMOVE_ACTORS] == (i == 2));
        mm_scene_owner_dispose(&t.scene_owner, &owners);
        mm_composite_empty(&t.composite, release, release);
        CHECK(!t.blocks);
    }
    return 0;
}

static int applying(void)
{
    Test t;
    MMHandleServices handles;
    const MMChunkChild background = {0x424b4744UL, 2, 0};
    const MMChunkChild extra_scene = {MM_SCENE_CHUNK, 999, 1};
    MMChunkEdit edit;
    MMChunkEntry asset;
    MMChunkAccess index;
    MMU32 row, thumbnail;
    int i;
    const int failures[] = {0, CLONE, READ_TABLE, CHILD, ADOPT, SOUNDS, WRITE_TRANS, WRITE_TITLE};
    for (i = 0; i < (int)(sizeof(failures) / sizeof(failures[0])); ++i)
    {
        init(&t);
        CHECK(apply_setup(&t, 1, 10));
        t.fail = failures[i];
        CHECK(apply_fixture(&t) == !i);
        CHECK(t.resources[0].refs == 2 && t.resources[1].refs == 2 && !t.read.refs && t.blocks == 2 && !t.badRef);
        CHECK(t.deletedCount == (i == 1 ? 0 : 1));
        CHECK(t.archives[0].count == 4U + 2U * t.adopted + (t.fail == SOUNDS));
        CHECK(t.copiedName == (i != 1) && !t.fileRefs);
        if (t.deletedCount)
            CHECK(t.deleted[0] == 20);
        if (!i)
        {
            CHECK(t.data.sceneCount == 3 && t.data.actorIdLimit == 15 && t.scenes.index == 1 &&
                  t.scene_owner.data.transition == 2);
            CHECK(stored_transition(&t.resources[0], 100) == 1 && stored_transition(&t.resources[0], 200) == 3);
            index = live_chunks(&t.resources[0]);
            CHECK(mm_scene_thumbnail_link(&index, 200, &thumbnail) == MM_CHUNK_OK && thumbnail != 0 &&
                  mm_chunk_find(&index, MM_SCENE_THUMBNAIL_TYPE, thumbnail, &row) == MM_CHUNK_OK &&
                  mm_chunk_at(&index, row, &asset) == MM_CHUNK_OK && (asset.flags & MM_CHUNK_PACKED) &&
                  asset.bytes == sizeof(thumbnail_bytes) && !memcmp(t.bytes + asset.offset, thumbnail_bytes, asset.bytes));
            CHECK(t.calls[ACTOR_TOOLS] == 1 && t.calls[TEXT_TOOLS] == 1 && t.save_state.autosaveDirty &&
                  t.calls[ROLL_CHANGED] == 1);
            CHECK(position(&t, INVALIDATE) < position(&t, ROLL_CHANGED));
        }
        else
            CHECK(t.data.sceneCount == 2 && t.data.actorIdLimit == 10 && !t.save_state.autosaveDirty);
        if (i >= 3 && i <= 5)
            CHECK(t.scene_owner.data.transition == 2);
        if (i == 5)
            CHECK(t.adopted == 1 && t.calls[SOUNDS] == 1 && !t.calls[READ_SCENE]);
        if (t.fail == WRITE_TRANS)
            CHECK(stored_transition(&t.resources[0], 100) == 3 && !t.calls[WRITE_TITLE]);
        if (t.fail == WRITE_TITLE)
            CHECK(stored_transition(&t.resources[0], 100) == 1 &&
                  position(&t, WRITE_TRANS) < position(&t, WRITE_TITLE));
        mm_composite_empty(&t.composite, release, release);
        CHECK(!t.blocks && t.resources[0].refs == 1 && t.resources[1].refs == 1);
    }
    init(&t);
    CHECK(apply_setup(&t, 1, 10));
    t.withSounds = 1;
    CHECK(apply_fixture(&t) && t.calls[SOUNDS] == 1);
    index = live_chunks(&t.resources[0]);
    CHECK(mm_chunk_link_number(&index, MM_MOVIE_CHUNK, 10, 0, MM_SOUND_CHUNK, &row) == MM_CHUNK_OK && row == 27);
    CHECK(mm_chunk_link_number(&index, MM_MOVIE_CHUNK, 10, 1, MM_SOUND_CHUNK, &row) == MM_CHUNK_NOT_FOUND);
    mm_composite_empty(&t.composite, release, release);
    init(&t);
    CHECK(apply_setup(&t, 1, 10));
    t.allocFailAt = t.memoryCalls + 1;
    CHECK(!apply_fixture(&t) && !t.calls[CLONE] && !t.deletedCount && t.blocks == 2);
    mm_composite_empty(&t.composite, release, release);
    CHECK(!t.blocks);
    for (i = 0; i < 3; ++i)
    {
        init(&t);
        CHECK(apply_setup(&t, 1, 0) && seed_destination(&t));
        t.withActors = 1;
        t.pack_import_groups = 1;
        handles = t.handles;
        handles.context = &t;
        handles.decode = decode_graph_record;
        t.cache.services.handles = &handles;
        t.fail = i == 1 ? REBIND_MATERIALS : i == 2 ? REBIND_BACKGROUND : 0;
        t.failAt = i == 1 ? 2 : 1;
        CHECK(apply_fixture(&t) == !i);
        CHECK(t.decoded_graph_records == (i == 2 ? 1 : 3));
        mm_composite_empty(&t.composite, release, release);
        CHECK(t.calls[REBIND_BACKGROUND] == 1 && t.calls[REBIND_MATERIALS] == (i == 2 ? 0 : i + 1) &&
              !t.adjustCount && t.deletedCount == 1 && t.deleted[0] == 20);
        if (!i)
            CHECK(!rebound_assets(&t));
        else
        {
            index = live_chunks(&t.resources[0]);
            CHECK(mm_chunk_find(&index, TEST_MATERIAL, TARGET_MATERIAL, &row) == MM_CHUNK_NOT_FOUND &&
                  mm_chunk_find(&index, MM_BACKGROUND, TARGET_BACKGROUND, &row) == MM_CHUNK_NOT_FOUND);
        }
        CHECK(t.data.actors.count == (i ? 1U : 3U) && t.adopted == !i && !cleanup_tags(&t));
    }
    init(&t);
    CHECK(apply_setup(&t, 1, 10));
    t.fail = LINK_SOUNDS;
    CHECK(!apply_fixture(&t));
    CHECK(position(&t, CLONE) >= 0 && position(&t, CLONE) < position(&t, DELETE_ROOT));
    CHECK(!t.calls[READ_TABLE] && !t.adopted && t.deletedCount == 1 && t.deleted[0] == 20);
    mm_composite_empty(&t.composite, release, release);
    init(&t);
    CHECK(apply_setup(&t, 1, 2147483647));
    CHECK(apply_fixture(&t) && t.data.actorIdLimit == -2147483644);
    mm_composite_empty(&t.composite, release, release);
    init(&t);
    CHECK(apply_setup(&t, 1, 10) && add_external(&t, 30, 0));
    t.fail = READ_TABLE;
    t.failAt = 2;
    CHECK(!apply_fixture(&t) && t.deletedCount == 2 && t.deleted[0] == 30 && t.deleted[1] == 20);
    CHECK(t.resources[0].refs == 2 && t.resources[1].refs == 3);
    mm_composite_empty(&t.composite, release, release);
    CHECK(!t.blocks && t.resources[0].refs == 1 && t.resources[1].refs == 1);
    for (i = READ_SCENE; i <= ADD_ACTORS; ++i)
    {
        init(&t);
        CHECK(apply_setup(&t, 1, 10));
        t.fail = i;
        CHECK(apply_fixture(&t) && t.diagnostic[MM_COMPOSE_IMPORT_ACTORS] == 1);
        CHECK(t.calls[ACTOR_TOOLS] == 1 && t.calls[TEXT_TOOLS] == 1 && !t.read.refs);
        CHECK(t.calls[ADD_ACTORS] == (i == ADD_ACTORS));
        mm_composite_empty(&t.composite, release, release);
    }
    init(&t);
    fixture_chunk_add(&t.archives[0], background.type, background.number);
    edit = edit_archive(&t.resources[0]);
    t.archives[0].before_insert = NULL;
    CHECK(mm_chunk_adopt(&edit, MM_SCENE_CHUNK, 100, &background, 1) == MM_CHUNK_OK);
    t.archives[0].before_insert = insert_link;
    CHECK(apply_setup(&t, 1, 10));
    CHECK(mm_composite_remove_scene(&t.composite, 0) && mm_composite_move_scene(&t.composite, 2, 0));
    CHECK(apply_fixture(&t) && t.scenes.index == 0 && t.data.sceneCount == 2 &&
          t.removedActors == 1);
    CHECK(t.calls[DELETE_CHILD] == 1 && t.open.refs == 1);
    CHECK(t.archives[0].count == 6 && fixture_scene_slot(&t.archives[0], 101) == 0 &&
          fixture_scene_slot(&t.archives[0], 200) == 1 && fixture_scene_slot(&t.archives[0], 100) == -1);
    index = mm_chunk_edit_access(&edit);
    CHECK(mm_chunk_find(&index, background.type, background.number, &row) == MM_CHUNK_OK &&
          mm_chunk_at(&index, row, &asset) == MM_CHUNK_OK && (asset.flags & MM_CHUNK_LONER) && !asset.parent_count);
    mm_composite_empty(&t.composite, release, release);
    init(&t);
    CHECK(apply_setup(&t, 0, 10));
    CHECK(mm_composite_remove_scene(&t.composite, 0) && mm_composite_remove_scene(&t.composite, 0));
    t.fail = START;
    t.allocFailAt = t.memoryCalls + 1; /* A local-only apply needs no clone table. */
    CHECK(mm_movie_compose_apply(&t.composite, &t.s) && !t.data.sceneCount && !t.scenes.open &&
          t.scenes.index == -1);
    CHECK(t.removedActors == 2 && t.diagnostic[MM_COMPOSE_REMOVE_ACTORS] == 1 && t.closed == 1 &&
          t.calls[NUKED] == 1);
    CHECK(!t.open.refs && !t.read.refs && !t.badRef);
    mm_composite_empty(&t.composite, release, release);
    CHECK(!t.blocks);
    init(&t);
    CHECK(apply_setup(&t, 0, 10));
    fixture_chunk_add(&t.archives[0], extra_scene.type, extra_scene.number);
    edit = edit_archive(&t.resources[0]);
    CHECK(mm_chunk_adopt(&edit, MM_MOVIE_CHUNK, 10, &extra_scene, 1) == MM_CHUNK_OK);
    CHECK(mm_movie_compose_apply(&t.composite, &t.s) && t.diagnostic[MM_COMPOSE_SCENE_ORDER] == 1);
    mm_composite_empty(&t.composite, release, release);
    init(&t);
    {
        MMChunkChild requested[] = {{MM_SCENE_CHUNK, 101, 1}, {MM_SCENE_CHUNK, 101, 1}};
        edit = edit_archive(&t.resources[0]);
        CHECK(mm_movie_archive_order_scenes(&edit, 10, requested, 2) == MM_CHUNK_BAD_FILE);
        CHECK(fixture_scene_slot(&t.archives[0], 100) == 0 && fixture_scene_slot(&t.archives[0], 101) == 1);
        requested[1].number = 100;
        requested[1].slot = 0;
        CHECK(mm_movie_archive_order_scenes(&edit, 10, requested, 2) == MM_CHUNK_OK);
        CHECK(fixture_scene_slot(&t.archives[0], 101) == 0 && fixture_scene_slot(&t.archives[0], 100) == 1);
    }
    return 0;
}
static int emptying(void)
{
    Test t;
    MMComposeScene scene;
    int start;
    init(&t);
    CHECK(apply_setup(&t, 1, 10));
    CHECK(mm_composite_move_scene(&t.composite, 0, 3));
    CHECK(mm_composite_scene(&t.composite, 2, &scene) && scene.number == 100);
    CHECK(mm_composite_remove_scene(&t.composite, 0) && !mm_composite_remove_scene(&t.composite, 2));
    CHECK(mm_composite_scene(&t.composite, 2, &scene) && scene.number == 101 && scene.deleted);
    CHECK(!mm_composite_move_scene(&t.composite, 3, 0) && !mm_composite_set_transition(&t.composite, 3, 0));
    start = t.n;
    mm_composite_empty(&t.composite, release, release);
    CHECK(t.events[start] == 205 && t.events[start + 1] == 204 && t.events[start + 2] == 205 &&
          t.events[start + 3] == 202 && t.events[start + 4] == 201);
    CHECK(!t.composite.scene_count && !t.composite.movie_count && t.thumbs[1].refs == 1 &&
          t.resources[0].refs == 1 && t.resources[1].refs == 1 && !t.badRef && !t.blocks);
    mm_composite_empty(&t.composite, release, release);
    return 0;
}
typedef struct SorterProbe
{
    MMStudioSceneSortEffect effects[40];
    MMStudioSceneSortRequest slots[3], arrows;
    MMCompositeMovie *movie;
    MMU32 size, drawn;
    long scene, slots_available, switched;
    int fail_effect, has_import, busy;
} SorterProbe;

static int sorter_effect(void *context, MMStudioSceneSortEffect effect, MMStudioSceneSortRequest *request)
{
    SorterProbe *probe = context;
    MMComposeScene *rows = (MMComposeScene *)probe->movie->rows.buffers[0].data;
    if (probe->size >= sizeof(probe->effects) / sizeof(probe->effects[0]))
        return -1;
    probe->effects[probe->size++] = effect;
    if (probe->fail_effect == (int)effect + 1)
        return 0;
    switch (effect)
    {
    case MM_STUDIO_SORT_BIND_MOVIE:
        request->current = probe->scene;
        request->count = probe->movie->scene_count;
        break;
    case MM_STUDIO_SORT_MAKE_SLOT: return request->frame < 100 + 7 * probe->slots_available;
    case MM_STUDIO_SORT_DRAW_SLOT:
        if (probe->drawn >= sizeof(probe->slots) / sizeof(probe->slots[0]))
            return -1;
        probe->slots[probe->drawn++] = *request;
        break;
    case MM_STUDIO_SORT_ARROWS: probe->arrows = *request; break;
    case MM_STUDIO_SORT_BUSY: probe->busy += request->enabled ? 1 : -1; break;
    case MM_STUDIO_SORT_APPLY:
        request->count = 3;
        request->current = 0;
        break;
    case MM_STUDIO_SORT_SWITCH_SCENE: probe->switched = request->current; break;
    case MM_STUDIO_SORT_PICK_IMPORT: return probe->has_import;
    case MM_STUDIO_SORT_ADD_IMPORT:
        memmove(rows + request->count + 1, rows + request->count,
                (probe->movie->scene_count - (MMU32)request->count) * sizeof(*rows));
        memset(rows + request->count, 0, sizeof(*rows));
        rows[request->count++].number = 200;
        ++probe->movie->scene_count;
        break;
    default: break;
    }
    return 1;
}

static int sorter_command(MMStudioSceneSorter *sorter, SorterProbe *probe, MMStudioSceneSortCommand command,
                          long first, long second, long third, const MMStudioSceneSortServices *services)
{
    probe->size = probe->drawn = 0;
    return mm_studio_scene_sorter_command(sorter, probe->movie, command, first, second, third, services);
}

static int studio_sorter(void)
{
    MMStudioSceneSorter sorter = {0}, broken = {0};
    MMCompositeMovie movie = {0};
    MMComposeScene rows[5] = {{0}};
    SorterProbe probe = {0};
    MMStudioSceneSortServices services = {NULL, sorter_effect};
    MMU32 i;
    const MMStudioSceneSortEffect accept[] = {
        MM_STUDIO_SORT_BUSY, MM_STUDIO_SORT_APPLY, MM_STUDIO_SORT_SWITCH_SCENE, MM_STUDIO_SORT_CLEAR_UNDO,
        MM_STUDIO_SORT_BUSY, MM_STUDIO_SORT_SCENE_TOOL, MM_STUDIO_SORT_EMPTY_COMPOSITION,
        MM_STUDIO_SORT_RELEASE_MOVIE, MM_STUDIO_SORT_RELEASE_GRAPHICS
    };
    for (i = 0; i < 4; ++i)
    {
        rows[i].number = 100 + i;
        rows[i].thumbnail = rows + i;
    }
    movie.scene_count = 4;
    movie.rows.buffers[0].data = (unsigned char *)rows;
    movie.rows.buffers[0].capacity = sizeof(rows);
    services.context = &probe;
    probe.movie = &movie;
    probe.scene = 3;
    probe.slots_available = 3;
    CHECK(mm_studio_scene_sorter_open(&sorter, &services));
    CHECK(sorter.current == 3 && sorter.count == 4 && probe.size == 4 &&
          probe.effects[0] == MM_STUDIO_SORT_PREPARE_GRAPHICS && probe.effects[3] == MM_STUDIO_SORT_BIND_MOVIE);
    CHECK(sorter_command(&sorter, &probe, MM_STUDIO_SORT_INIT, 100, 90, 7, &services));
    CHECK(sorter.initialized && sorter.page == 2 && sorter.top == 2 && probe.drawn == 3);
    CHECK(probe.slots[0].frame == 100 && probe.slots[0].thumbnail_id == 99 &&
          probe.slots[0].thumbnail == rows + 2 && probe.slots[1].frame_state == MM_STUDIO_SORT_SELECTED);
    CHECK(probe.slots[2].frame == 114 && probe.slots[2].thumbnail_id == 97 && probe.slots[2].preview &&
          probe.slots[2].thumbnail == rows + 3 && probe.arrows.back && !probe.arrows.forward);
    CHECK(!sorter_command(&sorter, &probe, MM_STUDIO_SORT_INIT, 100, 90, 7, &services) && !probe.size);
    CHECK(sorter_command(&sorter, &probe, MM_STUDIO_SORT_SCROLL, -2, 0, 0, &services));
    CHECK(sorter.top == 0 && probe.effects[0] == MM_STUDIO_SORT_SHOW_SELECTION &&
          !probe.arrows.back && probe.arrows.forward);
    CHECK(sorter_command(&sorter, &probe, MM_STUDIO_SORT_SELECT, 107, 0, 0, &services));
    CHECK(sorter.current == 1 && probe.slots[1].frame_state == MM_STUDIO_SORT_SELECTED);
    CHECK(sorter_command(&sorter, &probe, MM_STUDIO_SORT_SCROLL, 1, 1, 0, &services));
    CHECK(sorter.top == 1 && probe.slots[0].frame_state == MM_STUDIO_SORT_DRAGGING &&
          probe.effects[probe.size - 1] == MM_STUDIO_SORT_SHOW_SELECTION);
    CHECK(sorter_command(&sorter, &probe, MM_STUDIO_SORT_INSERT, 114, 0, 0, &services));
    CHECK(sorter.current == 2 && rows[1].number == 102 && rows[2].number == 101);
    CHECK(sorter_command(&sorter, &probe, MM_STUDIO_SORT_TRANSITION, 107, 4, 0, &services));
    CHECK(rows[2].transition == MM_GRAPHICS_MOVIE_FADE_WHITE && probe.size == 2 &&
          probe.effects[0] == MM_STUDIO_SORT_FIND_TRANSITION_FRAME && probe.effects[1] == MM_STUDIO_SORT_DRAW_TRANSITION);
    CHECK(sorter_command(&sorter, &probe, MM_STUDIO_SORT_REMOVE, 0, 0, 0, &services));
    CHECK(sorter.current == 2 && sorter.count == 3 && rows[2].number == 103 && rows[3].deleted);
    CHECK(sorter_command(&sorter, &probe, MM_STUDIO_SORT_REMOVE, 0, 0, 0, &services));
    CHECK(sorter.current == 1 && sorter.count == 2 && probe.slots[1].frame_state == MM_STUDIO_SORT_DISABLED);
    CHECK(sorter_command(&sorter, &probe, MM_STUDIO_SORT_IMPORT, 0, 0, 0, &services));
    CHECK(sorter.count == 2 && probe.size == 2 && probe.effects[1] == MM_STUDIO_SORT_RELEASE_IMPORT);
    probe.has_import = 1;
    CHECK(sorter_command(&sorter, &probe, MM_STUDIO_SORT_IMPORT, 0, 0, 0, &services));
    CHECK(sorter.count == 3 && rows[2].number == 200 && rows[3].deleted && rows[4].deleted);
    CHECK(probe.drawn == 3 && probe.effects[probe.size - 1] == MM_STUDIO_SORT_RELEASE_IMPORT);
    CHECK(sorter_command(&sorter, &probe, MM_STUDIO_SORT_OK, 0, 0, 0, &services));
    CHECK(!sorter.error && !probe.busy && probe.switched == 1 &&
          probe.size == sizeof(accept) / sizeof(accept[0]) && !memcmp(probe.effects, accept, sizeof(accept)));
    CHECK(sorter_command(&sorter, &probe, MM_STUDIO_SORT_CANCEL, 0, 0, 0, &services));
    CHECK(probe.size == 4 && probe.effects[0] == MM_STUDIO_SORT_SCENE_TOOL &&
          probe.effects[3] == MM_STUDIO_SORT_RELEASE_GRAPHICS);
    probe.fail_effect = MM_STUDIO_SORT_APPLY + 1;
    CHECK(sorter_command(&sorter, &probe, MM_STUDIO_SORT_OK, 0, 0, 0, &services));
    CHECK(sorter.error && !probe.busy && probe.size == 8 && probe.effects[2] == MM_STUDIO_SORT_CLEAR_UNDO &&
          probe.effects[7] == MM_STUDIO_SORT_RELEASE_GRAPHICS);
    probe.fail_effect = MM_STUDIO_SORT_ADD_ORIGINAL + 1;
    probe.size = 0;
    CHECK(!mm_studio_scene_sorter_open(&broken, &services));
    CHECK(!broken.count && probe.size == 4 && probe.effects[3] == MM_STUDIO_SORT_RELEASE_GRAPHICS);
    probe.fail_effect = 0;

    probe.slots_available = 1;
    CHECK(sorter_command(&broken, &probe, MM_STUDIO_SORT_INIT, 100, 90, 7, &services));
    CHECK(broken.error && !broken.page && probe.effects[probe.size - 1] == MM_STUDIO_SORT_QUEUE_CANCEL);
    CHECK(sorter_command(&broken, &probe, MM_STUDIO_SORT_REMOVE, 0, 0, 0, &services) && !probe.size);
    CHECK(mm_studio_scene_sorter_dispose(&broken, &services) && probe.size == 5 &&
          probe.effects[3] == MM_STUDIO_SORT_ACCELERATORS && probe.effects[4] == MM_STUDIO_SORT_REPORT_ERROR);
    return 0;
}

int main(void)
{
    if (adding() || packed_sorter() || merging() || applying() || typed_scene_actors() || emptying() || studio_sorter())
        return 1;
    puts("Movie composition, ownership, rollback and shared actor remapping passed");
    return 0;
}
