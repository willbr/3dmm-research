#include "scene_sound_fixture.h"
#include "chunk_seed_fixture.h"
#include "engine_resource_block_fixture.h"
#include "mm/frame_sound.h"
#include "mm/scene_sound_edit.h"
#include "mm/sound_resource.h"
static void factories(void)
{
    Fixture f;
    MMSceneSound *p, *copy, *added;
    int before;
    init(&f);
    CHECK(mm_scene_sound_size(0) == 16 && !mm_scene_sound_size(-1));
    CHECK(mm_scene_sound_size(1) == 16 + sizeof(MMSceneSoundTag));
    CHECK(mm_scene_sound_size(2147483631UL / sizeof(MMSceneSoundTag)) &&
          !mm_scene_sound_size(2147483631UL / sizeof(MMSceneSoundTag) + 1));
    CHECK(mm_scene_sound_wire_size(107374181) == 2147483636L && !mm_scene_sound_wire_size(107374182));
    p = mm_scene_sound_allocate(2, &f.s);
    CHECK(p && ((unsigned char *)p)[0] == 0xa5);
    raw_free(&f, p);
    f.fail = 1;
    CHECK(!mm_scene_sound_make(1, 2, 0, 3, f.input, &f.s) && !f.retains);
    f.fail = 0;
    p = make(&f, 3);
    CHECK(f.retains == 3 && f.refs[1] == 1 && f.refs[3] == 1 && at(p, 1)->tag.cache == &f);
    before = f.retains;
    f.fail = 1;
    CHECK(!mm_scene_sound_duplicate(p, &f.s) && f.retains == before);
    CHECK(!mm_scene_sound_append(p, f.input + 3, &f.s) && f.retains == before);
    f.fail = 0;
    p->fLoop = 0x01020304;
    copy = mm_scene_sound_duplicate(p, &f.s);
    CHECK(copy && f.retains == before + 3 && f.refs[1] == 2 && copy->fLoop == p->fLoop);
    CHECK(!memcmp(p, copy, (size_t)mm_scene_sound_size(3)));
    drop(&f, copy);
    f.input[3].tag.sid = 0;
    before = f.retains;
    added = mm_scene_sound_append(p, f.input + 3, &f.s);
    CHECK(added && added->ctagc == 4 && f.retains == before + 1);
    CHECK(f.refs[1] == 1 && f.refs[3] == 1 && f.refs[4] == 1 && added->fLoop == p->fLoop);
    raw_free(&f, p);
    drop(&f, added);
    clean(&f);
    init(&f);
    p = make(&f, 0);
    CHECK(p->ctagc == 0 && !f.retains);
    copy = mm_scene_sound_duplicate(p, &f.s);
    CHECK(copy);
    drop(&f, copy);
    drop(&f, p);
    clean(&f);
}
static void *typed_allocate(void *p, void *old, MMU32 old_bytes, MMU32 bytes, int priority)
{
    CHECK(!old && !old_bytes && priority == MM_STORAGE_NORMAL);
    return allocate(p, (MMI32)bytes);
}
static void typed_free(void *p, void *data, MMU32 bytes)
{
    CHECK(bytes >= MM_SCENE_SOUND_HEADER_BYTES || !bytes);
    raw_free(p, data);
}
static void typed_retain(void *cache) { ++*(int *)cache; }
static void typed_release(void *cache)
{
    CHECK(*(int *)cache > 0);
    --*(int *)cache;
}
static void typed_packet_memory(void)
{
    Fixture f;
    MMStorageAllocator allocator = {NULL, typed_allocate, typed_free};
    MMTagServices tags = {0};
    MMSceneSoundMemory memory = {0};
    MMSceneSoundPacketServices packets = {0};
    MMSceneSound *sound, *copy, *added;
    MMSceneSoundTag tag;
    MMI32 wire_bytes;
    unsigned char *wire;
    int local = 0, mounted = 0;
    init(&f);
    allocator.context = &f;
    tags.retain = typed_retain;
    tags.release = typed_release;
    memory.allocator = &allocator;
    memory.tags = &tags;
    packets.memory = &memory;
    f.input[0].tag.cache = &local;
    f.input[1].tag.cache = &mounted;
    sound = mm_scene_sound_make(80, 4, 1, 2, f.input, &packets);
    CHECK(sound && local == 1 && !mounted && f.live == 1);
    f.fail = 1;
    CHECK(!mm_scene_sound_duplicate(sound, &packets) && local == 1 && f.live == 1);
    f.fail = 0;
    copy = mm_scene_sound_duplicate(sound, &packets);
    CHECK(copy && local == 2 && !mounted);
    CHECK(mm_scene_sound_dispose(copy, &memory) && local == 1);
    added = mm_scene_sound_append(sound, &f.input[0], &packets);
    CHECK(added && added->ctagc == 3 && local == 2 && !mounted);
    mm_scene_sound_buffer_free(sound, mm_scene_sound_size(sound->ctagc), &memory);
    wire = mm_scene_sound_encode(added, &wire_bytes, &packets);
    CHECK(wire && wire_bytes == mm_scene_sound_wire_size(3));
    copy = mm_scene_sound_decode(wire, wire_bytes, 0, &packets);
    CHECK(copy && local == 2);
    mm_scene_sound_get_tag(copy, 0, &tag);
    CHECK(!tag.tag.cache && !tag.tag.sid);
    CHECK(mm_scene_sound_dispose(copy, &memory) && local == 2);
    mm_scene_sound_buffer_free(wire, wire_bytes, &memory);
    CHECK(mm_scene_sound_dispose(added, &memory) && !local && !mounted);
    clean(&f);
}

static void groups(void)
{
    Fixture f;
    MMSceneSound *p, *copy;
    int mode, previous;
    for (mode = 0; mode < 2; ++mode)
    {
        init(&f);
        p = make(&f, 3);
        f.group_bytes = mm_scene_sound_size(3);
        f.group = (unsigned char *)malloc((size_t)f.group_bytes);
        CHECK(f.group);
        memcpy(f.group, p, (size_t)f.group_bytes);
        f.fail = 1;
        previous = f.retains;
        CHECK(!mm_scene_sound_group(&f, 0, mode, &f.s));
        CHECK(f.lookups == 1 && f.retains == previous);
        f.fail = 0;
        f.relocate = 1;
        f.lookups = 0;
        copy = mm_scene_sound_group(&f, 0, mode, &f.s);
        CHECK(copy && f.lookups == 2 && f.stale);
        CHECK(f.retains == previous + (mode ? 2 : 0));
        CHECK(at(copy, 1)->tag.cache == (mode ? (void *)&f : NULL));
        if (!mode)
            CHECK(!at(copy, 0)->tag.cache && !at(copy, 2)->tag.cache);
        drop(&f, copy);
        f.group_bytes = 15;
        f.lookups = 0;
        previous = f.allocs;
        CHECK(!mm_scene_sound_group(&f, 0, 1, &f.s) && !f.lookups && f.allocs == previous);
        f.group_bytes = 16;
        CHECK(!mm_scene_sound_group(&f, 0, 1, &f.s) && f.allocs == previous);
        f.group_bytes = mm_scene_sound_size(3);
        ((MMSceneSound *)f.group)->ctagc = -1;
        CHECK(!mm_scene_sound_group(&f, 0, 1, &f.s));
        drop(&f, p);
        clean(&f);
    }
}
static MMU32 load(const unsigned char *p)
{
    MMU32 n;
    memcpy(&n, p, 4);
    return n;
}
static void store(unsigned char *p, MMU32 n)
{
    memcpy(p, &n, 4);
}
static void swap_words(unsigned char *p, int bytes)
{
    int i;
    MMU32 n;
    for (i = 0; i < bytes; i += 4)
    {
        n = load(p + i);
        store(p + i, ((n & 255) << 24) | ((n & 65280) << 8) | ((n >> 8) & 65280) | (n >> 24));
    }
}
static void codecs(void)
{
    Fixture f;
    MMSceneSound *p, *copy;
    MMSceneSoundWire view;
    MMTag tag;
    MMU32 child;
    const unsigned short one = 1;
    const int native_big = *(const unsigned char *)&one == 0;
    unsigned char *wire, *buffer, *encoded;
    unsigned char canonical[56], saved[61];
    MMI32 bytes, output;
    int swapped, length, i, before;
    init(&f);
    p = mm_scene_sound_allocate(2, &f.s);
    CHECK(p);
    p->vlm = -123;
    p->sty = 2147483647;
    p->fLoop = 0x01020304;
    p->ctagc = 2;
    memcpy(at(p, 0), f.input, 2 * sizeof(Record));
    at(p, 0)->tag.sid = -1;
    at(p, 0)->tag.type = 0xfedcba98U;
    at(p, 0)->tag.number = 0x89abcdefU;
    at(p, 0)->child = 0x80000000U;
    f.fail = 1;
    bytes = 99;
    CHECK(!mm_scene_sound_encode(p, &bytes, &f.s) && !bytes);
    f.fail = 0;
    wire = (unsigned char *)mm_scene_sound_encode(p, &bytes, &f.s);
    CHECK(wire && bytes == 56);
    CHECK(load(wire + 16) == 0x80000000U && load(wire + 20) == 0xffffffffU && !load(wire + 24));
    CHECK(load(wire + 28) == 0xfedcba98U && load(wire + 32) == 0x89abcdefU && !load(wire + 44));
    memcpy(canonical, wire, 56);
    store(canonical + 24, 0x12345678U);
    for (swapped = 0; swapped < 2; ++swapped)
    {
        buffer = (unsigned char *)malloc(63);
        CHECK(buffer);
        memset(buffer, 0xee, 63);
        memcpy(buffer + 1, canonical, 56);
        if (swapped)
            swap_words(buffer + 1, 56);
        memcpy(saved, buffer + 1, 61);
        before = f.allocs;
        for (length = 0; length < 56; ++length)
        {
            CHECK(!mm_scene_sound_wire(buffer + 1, length, native_big != swapped, &view));
            CHECK(!mm_scene_sound_decode(buffer + 1, length, swapped, &f.s));
            CHECK(!memcmp(saved, buffer + 1, 61));
        }
        CHECK(mm_scene_sound_wire(buffer + 1, 61, native_big != swapped, &view) &&
              !memcmp(&view.header, p, sizeof(view.header)));
        mm_scene_sound_wire_tag(&view, 0, &child, &tag);
        CHECK(child == 0x80000000U && tag.sid == -1 && tag.type == 0xfedcba98U &&
              tag.number == 0x89abcdefU && !tag.cache);
        CHECK(!memcmp(saved, buffer + 1, 61));
        CHECK(f.allocs == before);
        f.fail = 1;
        CHECK(!mm_scene_sound_decode(buffer + 1, 61, swapped, &f.s));
        f.fail = 0;
        CHECK(!memcmp(buffer + 1, canonical, 56) && buffer[0] == 0xee && buffer[62] == 0xee);
        if (swapped)
            swap_words(buffer + 1, 56);
        copy = mm_scene_sound_decode(buffer + 1, 61, swapped, &f.s);
        CHECK(copy && !memcmp(copy, p, 16));
        for (i = 0; i < 2; ++i)
            CHECK(!at(copy, i)->tag.cache && at(copy, i)->tag.sid == at(p, i)->tag.sid &&
                  at(copy, i)->child == at(p, i)->child);
        encoded = (unsigned char *)mm_scene_sound_encode(copy, &output, &f.s);
        CHECK(encoded && output == 56 && !memcmp(encoded, wire, 56));
        raw_free(&f, encoded);
        raw_free(&f, copy);
        free(buffer);

        memcpy(saved, wire, 56);
        store(saved + 12, 0);
        if (swapped)
            swap_words(saved, 56);
        CHECK(mm_scene_sound_wire(saved, 16, native_big != swapped, &view) && !view.header.ctagc);
        copy = mm_scene_sound_decode(saved, 56, swapped, &f.s);
        CHECK(copy && !copy->ctagc && copy->vlm == p->vlm && copy->sty == p->sty && copy->fLoop == p->fLoop);
        encoded = (unsigned char *)mm_scene_sound_encode(copy, &output, &f.s);
        CHECK(encoded && output == 16 && !memcmp(encoded, saved, 16));
        raw_free(&f, encoded);
        raw_free(&f, copy);
    }
    for (i = 0; i < 2; ++i)
    {
        memcpy(saved, wire, 56);
        store(saved + 12, i == 0 ? 0xffffffffU : 0x7fffffffU);
        before = f.allocs;
        CHECK(!mm_scene_sound_decode(saved, 56, 0, &f.s) && f.allocs == before);
    }
    CHECK(!mm_scene_sound_decode(NULL, 56, 0, &f.s));
    p->ctagc = -1;
    output = 99;
    CHECK(!mm_scene_sound_encode(p, &output, &f.s) && !output);
    CHECK(!mm_scene_sound_duplicate(p, &f.s) && !mm_scene_sound_append(p, f.input, &f.s));
    raw_free(&f, wire);
    raw_free(&f, p);
    clean(&f);
}
static void playback(void)
{
    Fixture f;
    MMSceneSound *p;
    int i;
    static const int normal[] = {11, 21, 31, 41, 51, 22, 32, 42, 52, 13, 23, 33, 43, 53};
    static const int skipped[] = {11, 22, 32, 42, 52, 13, 23, 33, 43, 53};
    init(&f);
    p = f.packet = make(&f, 3);
    f.enqueue_fail = 1;
    mm_scene_sound_play(p, 0xffffffffU, &f.s);
    CHECK(f.used == (int)(sizeof(normal) / sizeof(*normal)) && !memcmp(f.ops, normal, sizeof(normal)) && f.plays == 3 &&
          !f.resources);
    CHECK(f.starts[1] == 0xffffffffU && !f.starts[2] && !f.starts[3] && !f.queues[1] && f.queues[2] && f.queues[3]);
    for (i = 1; i < 4; ++i)
        CHECK(f.loop_tools[i] == 1 && f.loops[i] == 1 && f.volumes[i] == 80);
    f.used = f.plays = 0;
    p->fLoop = 0;
    f.resolve_fail = 1 << 1;
    f.mutate = 1;
    mm_scene_sound_play(p, 99, &f.s);
    CHECK(f.used == (int)(sizeof(skipped) / sizeof(*skipped)) && !memcmp(f.ops, skipped, sizeof(skipped)) &&
          f.plays == 2);
    CHECK(f.queues[2] && !f.starts[2] && f.loops[2] == 0 && f.loops[3] == 1 && f.volumes[3] == 33 &&
          f.loop_tools[3] == 0);
    f.used = f.plays = 0;
    f.resolve_fail = 0;
    f.fetch_fail = 2;
    f.mutate = 0;
    mm_scene_sound_play(p, 99, &f.s);
    CHECK(f.plays == 1 && !f.resources && f.ops[f.used - 1] == 22);
    f.used = f.plays = 0;
    f.fetch_fail = 0;
    f.resolve_fail = (1 << 1) | (1 << 3);
    mm_scene_sound_play(p, 99, &f.s);
    CHECK(f.plays == 1 && f.queues[2] && !f.starts[2]);
    f.used = f.plays = 0;
    f.resolve_fail = 0;
    f.shrink = 1;
    mm_scene_sound_play(p, 99, &f.s);
    CHECK(f.plays == 1 && p->ctagc == 1);
    p->ctagc = 0;
    f.used = 0;
    mm_scene_sound_play(p, 99, &f.s);
    CHECK(!f.used);
    p->ctagc = 3;
    drop(&f, p);
    clean(&f);
}
static int fail_after_update(void *context, MMSceneSoundTag *tag)
{
    (void)context;
    tag->tag.number = 200;
    return 0;
}
static void four_byte_aligned_record(void)
{
    Fixture f;
    MMSceneSound *p, *row;
    MMSceneSoundTag tag;
    unsigned char *storage;
    MMI32 bytes = mm_scene_sound_size(1);
    init(&f);
    p = make(&f, 1);
    storage = (unsigned char *)malloc(bytes + 4);
    CHECK(storage);
    row = (MMSceneSound *)(storage + 4);
    memcpy(row, p, bytes);
    f.s.resolve = fail_after_update;
    mm_scene_sound_play(row, 0, &f.s);
    mm_scene_sound_get_tag(row, 0, &tag);
    CHECK(tag.child == 1 && tag.tag.number == 200 && tag.tag.cache == &f && !f.plays);
    free(storage);
    drop(&f, p);
    clean(&f);
}
typedef struct BoundCache
{
    ChunkIndexFixture index;
    MMResourceCache *resource;
    int references;
} BoundCache;
typedef struct BoundSoundFixture
{
    BoundCache current;
    MMResourceManager external;
    MMTagServices tags;
    MMSoundOwner *music, *speech;
    MMU32 fetched[4];
    MMSceneTrack *track;
    void *stale[8];
    int moves, move_copy, move_resolve, move_fetch, move_queue;
    int count, miss, missing, reads;
} BoundSoundFixture;
static void *moving_track_resize(void *p, void *old, MMU32 old_bytes, MMU32 bytes, int priority)
{
    BoundSoundFixture *f = p;
    void *next = malloc((size_t)bytes);
    (void)priority;
    CHECK(next);
    if (old)
    {
        CHECK(f->moves < (int)(sizeof(f->stale) / sizeof(f->stale[0])));
        memcpy(next, old, (size_t)(old_bytes < bytes ? old_bytes : bytes));
        memset(old, 0, (size_t)old_bytes);
        f->stale[f->moves++] = old;
    }
    return next;
}
static void move_frame_payload(BoundSoundFixture *f)
{
    MMCollectionStorage *storage = &f->track->storage;
    CHECK(mm_storage_resize_exact(storage, 0, storage->buffers[0].capacity + 32,
                                  MM_STORAGE_NORMAL) == MM_STORAGE_OK);
}
static void *moving_packet_resize(void *p, void *old, MMU32 old_bytes, MMU32 bytes, int priority)
{
    BoundSoundFixture *f = p;
    (void)old_bytes;
    (void)priority;
    if (f->move_copy)
    {
        f->move_copy = 0;
        move_frame_payload(f);
    }
    return realloc(old, (size_t)bytes);
}
static void *moving_queue_resize(void *p, void *old, MMU32 old_bytes, MMU32 bytes, int priority)
{
    BoundSoundFixture *f = p;
    (void)old_bytes;
    (void)priority;
    if (f->move_queue)
    {
        f->move_queue = 0;
        move_frame_payload(f);
    }
    return realloc(old, (size_t)bytes);
}
static void moving_release(void *p, void *data, MMU32 bytes)
{
    (void)p;
    (void)bytes;
    free(data);
}

static void bound_retain_cache(void *p) { ++((BoundCache *)p)->references; }
static void bound_release_cache(void *p) { CHECK(--((BoundCache *)p)->references >= 0); }
static void bound_read_movie(void *p, MMMovieSoundState *state)
{
    BoundSoundFixture *f = p;
    if (f->move_resolve)
    {
        f->move_resolve = 0;
        move_frame_payload(f);
    }
    state->cache = &f->current;
    state->movie = 10;
    state->scene = 0;
}
static MMChunkEdit bound_edit(void *p)
{
    return fixture_chunk_edit(&((BoundCache *)p)->index);
}
static MMMovieSoundServices bound_movie(void *p)
{
    BoundSoundFixture *f = p;
    MMMovieSoundServices s = {0};
    s.context = p;
    s.read = bound_read_movie;
    s.edit = bound_edit;
    s.tags = &f->tags;
    return s;
}
static MMResourceCache *bound_resource(void *p)
{
    BoundCache *cache = p;
    BoundSoundFixture *f = cache->resource->services.context;
    CHECK(cache == &f->current);
    CHECK(f->count < 4);
    f->fetched[f->count++] = 201;
    if (f->move_fetch)
    {
        MMSceneSound *row;
        f->move_fetch = 0;
        move_frame_payload(f);
        row = mm_scene_track_payload(f->track, 0, NULL);
        CHECK(row);
        row->vlm = 77;
        row->fLoop = 0;
    }
    return f->miss ? NULL : cache->resource;
}
static MMResourceManager *bound_source(void *p, MMI32 sid, int local_only, const MMTag *tag)
{
    BoundSoundFixture *f = p;
    CHECK(sid == 3 && local_only && tag->type == MM_SOUND_CHUNK && tag->number == 300 && f->count < 4);
    f->fetched[f->count++] = tag->number;
    return &f->external;
}
static void bound_missing(void *p, const MMTag *tag)
{
    BoundSoundFixture *f = p;
    CHECK(!tag->sid && tag->cache == &f->current && tag->type == MM_SOUND_CHUNK && tag->number == 201);
    ++f->missing;
}
static int bound_contains(void *p, MMU32 type, MMU32 number)
{
    (void)p;
    return type == MM_SOUND_CHUNK && (number == 201 || number == 300);
}
static int bound_locate(void *p, MMU32 type, MMU32 number, MMBlockFile *file, int *packed)
{
    if (!bound_contains(p, type, number))
        return 0;
    file->file = p;
    file->offset = 0;
    file->length = 1;
    *packed = 0;
    return 1;
}
static void bound_file_ref(void *p) { CHECK(p); }
static int bound_block_read(void *context, void *file, MMU32 offset, void *out, size_t bytes)
{
    CHECK(context == file && offset == 0 && bytes == 1);
    *(unsigned char *)out = 42;
    return 1;
}
static int bound_block_write(void *context, void *file, MMU32 offset, const void *data, size_t bytes)
{
    (void)context;
    (void)file;
    (void)offset;
    (void)data;
    (void)bytes;
    return 0;
}
static int bound_read_sound(MMResourceCache *cache, MMU32 type, MMU32 number, MMOwnedBlock *block,
                            void **out, MMI32 *bytes)
{
    BoundSoundFixture *f = cache->services.context;
    const int embedded = cache == f->current.resource;
    MMSoundOwner *sound = embedded ? f->music : f->speech;
    CHECK(out && block->file == f && type == MM_SOUND_CHUNK && number == (embedded ? 201 : 300));
    CHECK(embedded || cache == mm_resource_manager_at(&f->external, 0));
    ++f->reads;
    mm_sound_owner_retain(sound);
    *out = sound;
    *bytes = 1;
    return 1;
}
static void bound_retain_sound(void *p) { mm_sound_owner_retain(p); }
static void bound_release_sound(void *p) { mm_sound_owner_release(p); }
static void bound_dirty(void *p) { (void)p; }
static void bound_indicator(void *p, int value) { (void)p; CHECK(value == 1); }

static void bound_playback(void)
{
    BoundSoundFixture f = {0};
    BoundCache old = {0};
    MMSoundResourceHost host = {0};
    ResourceTestBlock block = {0};
    MMResourceServices resources = {0};
    MMResourceSource source = {0};
    MMResourceCache *external_cache;
    MMSceneSoundMemory memory = {0};
    MMSceneSoundPacketServices packets = {0};
    MMSceneSoundEditServices edit = {0};
    MMSceneOwner owner = {0};
    MMFrameSoundQueue queue = {0};
    MMSceneSoundTag records[3] = {{0}};
    MMSceneSoundTag rebound;
    MMFrameSoundRequest played;
    const MMFrameSoundRequest *request;
    MMSceneSound *sound;
    const MMSceneSound empty = {64, MM_SOUND_STYLE_MUSIC, 0, 0};
    const MMSceneTrackEvent event = {31, MM_SCENE_PLAY_SOUND};
    const MMSceneTrackEvent empty_event = {32, MM_SCENE_PLAY_SOUND};
    MMStorageAllocator track_allocator = {NULL, moving_track_resize, moving_release};
    MMStorageAllocator packet_allocator = {NULL, moving_packet_resize, moving_release};
    MMStorageAllocator queue_allocator = {NULL, moving_queue_resize, moving_release};
    int move, moves_before;
    track_allocator.context = packet_allocator.context = queue_allocator.context = &f;

    f.tags.retain = bound_retain_cache;
    f.tags.release = bound_release_cache;
    f.tags.context = &f;
    f.tags.cache = bound_resource;
    f.tags.source = bound_source;
    f.tags.missing = bound_missing;
    memory.tags = &f.tags;
    packets.memory = &memory;
    fixture_chunk_seed_link(&f.current.index, MM_SOUND_MOVIE, 10, MM_SOUND_SCENE, 20, 0);
    fixture_chunk_seed_link(&f.current.index, MM_SOUND_SCENE, 20, MM_SOUND_CHUNK, 201, 1);
    host.name_unit = 1;
    f.music = mm_sound_owner_create(&host);
    f.speech = mm_sound_owner_create(&host);
    CHECK(f.music && f.speech);
    mm_sound_owner_state(f.music)->resource.style = MM_SOUND_STYLE_MUSIC;
    mm_sound_owner_state(f.speech)->resource.style = MM_SOUND_STYLE_SPEECH;
    resource_block_init(&block, &f, bound_block_read, bound_block_write);
    resources.context = &f;
    resources.handles = block.owner.handles;
    resources.block_files = &block.files;
    resources.contains = bound_contains;
    resources.locate = bound_locate;
    resources.retain_file = resources.release_file = bound_file_ref;
    source.live = &f;
    f.current.resource = mm_resource_cache_create(&source, 64, &resources, NULL, NULL);
    external_cache = mm_resource_cache_create(&source, 64, &resources, NULL, NULL);
    CHECK(f.current.resource && external_cache);
    CHECK(mm_resource_manager_init(&f.external, NULL, NULL) == MM_STORAGE_OK);
    CHECK(mm_resource_manager_add_cache(&f.external, external_cache, NULL) == MM_STORAGE_OK);
    mm_resource_cache_release(external_cache);
    mm_frame_sound_queue_prepare(&queue);
    CHECK(mm_frame_sound_queue_init(&queue, NULL, bound_retain_sound, bound_release_sound, 0));
    queue.duration = MM_FRAME_SOUND_LONG;

    records[0].child = 1;
    records[0].tag.cache = &old;
    records[0].tag.type = MM_SOUND_CHUNK;
    records[0].tag.number = 100;
    records[1] = records[0];
    records[1].child = 2;
    records[1].tag.number = 101;
    records[2].tag.sid = 3;
    records[2].tag.type = MM_SOUND_CHUNK;
    records[2].tag.number = 300;
    sound = mm_scene_sound_make(80, MM_SOUND_STYLE_MUSIC, 1, 3, records, &packets);
    CHECK(sound && old.references == 2);
    owner.owned[MM_SCENE_BACKGROUND_SOUND] = sound;
    owner.data.currentFrame = 19;
    owner.runtime.background_frame = 4;
    edit.events.owner = &owner;
    edit.events.sound_playback.context = &f;
    edit.events.sound_playback.movie = bound_movie;
    edit.events.sound_playback.lookup.tags = f.tags;
    edit.events.sound_playback.lookup.read = bound_read_sound;
    edit.events.sound_playback.queue = &queue;
    mm_scene_sound_background_play(&edit.events);
    CHECK(f.count == 2 && f.fetched[0] == 201 && f.fetched[1] == 300 && queue.count == 2);
    CHECK(old.references == 1 && f.current.references == 1);
    mm_scene_sound_get_tag(sound, 0, &rebound);
    CHECK(rebound.tag.cache == &f.current && rebound.tag.number == 201);
    CHECK(mm_sound_owner_references(f.music) == 2 && mm_sound_owner_references(f.speech) == 2);
    CHECK(mm_frame_sound_queue_dequeue(&queue, &played));
    CHECK(played.sound == f.music && played.offset == 2500 && !played.queued &&
          !played.actor && !played.object && played.loop && played.volume == 80 && played.priority == 1);
    mm_sound_owner_release(played.sound);
    CHECK(mm_frame_sound_queue_dequeue(&queue, &played));
    CHECK(played.sound == f.speech && played.queued && !played.offset && played.priority == 3);
    mm_sound_owner_release(played.sound);

    f.count = 0;
    f.miss = 1;
    mm_scene_sound_background_play(&edit.events);
    CHECK(f.count == 1 && f.missing == 1 && !queue.count);
    mm_scene_sound_audition_tag(&records[2].tag, 0, 1, 29, &edit.events.sound_playback);
    CHECK(f.count == 2 && queue.count == 1);
    request = mm_frame_sound_queue_at(&queue, 0);
    CHECK(request->sound == f.speech && request->queued && !request->loop && !request->offset &&
          request->priority == 1 && request->volume == 29);
    mm_frame_sound_queue_clear(&queue);
    CHECK(mm_scene_sound_dispose(sound, &memory) && !old.references && !f.current.references);

    CHECK(mm_scene_owner_init(&owner, NULL, 1, &track_allocator));
    owner.runtime.disabled = 0;
    edit.events.owners.sound.memory = &memory;
    edit.values.packets = packets;
    edit.dirty = bound_dirty;
    edit.sound_frame = bound_indicator;
    f.count = f.miss = 0;
    CHECK(mm_scene_sound_restore(1, 0, 80, MM_SOUND_STYLE_MUSIC, 1, records, &edit));
    CHECK(f.count == 1 && f.fetched[0] == 201 && queue.count == 1);
    CHECK(old.references == 2 && !f.current.references);
    sound = mm_scene_track_payload(&owner.tracks[MM_SCENE_FRAMES], 0, NULL);
    mm_scene_sound_get_tag(sound, 0, &rebound);
    CHECK(rebound.tag.number == 100 && rebound.tag.cache == &old);
    mm_scene_owner_drop(&owner, MM_SCENE_BACKGROUND_SOUND, &edit.events.owners);
    CHECK(mm_scene_owner_erase_frame(&owner, 0, &edit.events.owners));
    CHECK(!old.references && !f.current.references);

    /* Each effect moves the track independently and poisons its old bytes. */
    mm_frame_sound_queue_dispose(&queue);
    mm_frame_sound_queue_prepare(&queue);
    CHECK(mm_frame_sound_queue_init(&queue, &queue_allocator, bound_retain_sound, bound_release_sound, 0));
    /* Force the first enqueue to allocate instead of using the initial reserve. */
    CHECK(mm_storage_resize_exact(&queue.storage, 0, 0, MM_STORAGE_NORMAL) == MM_STORAGE_OK);
    queue.duration = MM_FRAME_SOUND_LONG;
    memory.allocator = &packet_allocator;
    f.track = &owner.tracks[MM_SCENE_FRAMES];
    sound = mm_scene_sound_make(80, MM_SOUND_STYLE_MUSIC, 1, 3, records, &packets);
    CHECK(sound && mm_scene_track_insert(f.track, 0, mm_scene_sound_size(3), sound, &event));
    mm_scene_sound_buffer_free(sound, mm_scene_sound_size(3), &memory);
    owner.runtime.next_event = 1;
    owner.data.currentFrame = event.frame;
    f.count = 0;
    moves_before = f.moves;
    f.move_copy = f.move_resolve = f.move_fetch = f.move_queue = 1;
    CHECK(mm_scene_play_frame_event(0, 0, &edit.events));
    CHECK(f.moves == moves_before + 4 && f.count == 2 && f.fetched[0] == 201 && f.fetched[1] == 300);
    CHECK(owner.runtime.background_frame == event.frame && old.references == 3 && f.current.references == 1);
    sound = owner.owned[MM_SCENE_BACKGROUND_SOUND];
    CHECK(sound && sound->vlm == 80 && sound->fLoop && sound->ctagc == 3);
    mm_scene_sound_get_tag(sound, 0, &rebound);
    CHECK(rebound.tag.cache == &old && rebound.tag.number == 100);
    sound = mm_scene_track_payload(f.track, 0, NULL);
    mm_scene_sound_get_tag(sound, 0, &rebound);
    CHECK(rebound.tag.cache == &f.current && rebound.tag.number == 201);
    CHECK(mm_frame_sound_queue_dequeue(&queue, &played));
    CHECK(played.sound == f.music && !played.queued && !played.loop && played.volume == 77);
    mm_sound_owner_release(played.sound);
    CHECK(mm_frame_sound_queue_dequeue(&queue, &played));
    CHECK(played.sound == f.speech && played.queued && !played.loop && played.volume == 77 && played.priority == 3);
    mm_sound_owner_release(played.sound);

    f.move_copy = 1;
    ++owner.data.currentFrame;
    CHECK(mm_scene_unplay_event(MM_SCENE_PLAY_SOUND, &edit.events));
    CHECK(f.moves == moves_before + 5 && f.count == 2 && !queue.count && owner.runtime.background_frame == event.frame);
    sound = owner.owned[MM_SCENE_BACKGROUND_SOUND];
    CHECK(sound && sound->vlm == 77 && !sound->fLoop);
    mm_scene_sound_get_tag(sound, 0, &rebound);
    CHECK(rebound.tag.cache == &f.current && rebound.tag.number == 201);
    CHECK(old.references == 2 && f.current.references == 2);

    CHECK(mm_scene_track_insert(f.track, 1, sizeof(empty), &empty, &empty_event));
    f.move_copy = 1;
    CHECK(mm_scene_play_frame_event(1, 0, &edit.events));
    CHECK(f.moves == moves_before + 6 && f.count == 2 && !queue.count);
    CHECK(owner.runtime.background_frame == empty_event.frame && old.references == 1 && f.current.references == 1);
    sound = owner.owned[MM_SCENE_BACKGROUND_SOUND];
    CHECK(sound && !memcmp(sound, &empty, sizeof(empty)));

    mm_scene_owner_dispose(&owner, &edit.events.owners);
    CHECK(!old.references && !f.current.references);
    for (move = 0; move < f.moves; ++move)
        free(f.stale[move]);

    mm_frame_sound_queue_dispose(&queue);
    CHECK(mm_sound_owner_references(f.music) == 1 && mm_sound_owner_references(f.speech) == 1);
    CHECK(f.reads == 2 && f.missing == 1);
    mm_sound_owner_release(f.music);
    mm_sound_owner_release(f.speech);
    mm_resource_cache_release(f.current.resource);
    CHECK(mm_resource_manager_dispose(&f.external) == MM_STORAGE_OK);
}

int main(void)
{
    factories();
    typed_packet_memory();
    groups();
    codecs();
    playback();
    bound_playback();
    four_byte_aligned_record();
    puts("C89 Scene sound packets: ownership, relocation/faults, wire codecs and indexed playback passed.");
    return 0;
}
