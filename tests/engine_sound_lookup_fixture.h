#ifndef ENGINE_SOUND_LOOKUP_FIXTURE_H
#define ENGINE_SOUND_LOOKUP_FIXTURE_H

#include "engine_resource_block_fixture.h"
#include "mm/sound_resource.h"

typedef struct SoundLookupFixture
{
    ResourceTestBlock block;
    MMSoundResourceHost host;
    MMStorageAllocator allocator;
    MMResourceCache *cache;
    void *context;
    int (*find)(void *, const MMTag *);
    void (*describe)(void *, MMU32 number, MMSoundState *);
    void (*name)(void *, MMU32 number, MMSoundOwner *);
    void (*destroy)(void *);
    int live, destroyed;
} SoundLookupFixture;

static void *lookup_sound_allocate(void *p, void *old, MMU32 before, MMU32 bytes, int priority)
{
    SoundLookupFixture *f = p;
    void *object = malloc(bytes);
    (void)priority;
    assert(!old && !before && object);
    ++f->live;
    return object;
}

static void lookup_sound_free(void *p, void *object, MMU32 bytes)
{
    SoundLookupFixture *f = p;
    (void)bytes;
    assert(f->live > 0);
    --f->live;
    ++f->destroyed;
    if (f->destroy)
        f->destroy(f->context);
    free(object);
}

static int lookup_sound_contains(void *p, MMU32 type, MMU32 number)
{
    (void)p;
    (void)number;
    return type == MM_SOUND_TYPE;
}

static int lookup_sound_locate(void *p, MMU32 type, MMU32 number, MMBlockFile *extent, int *packed)
{
    if (!lookup_sound_contains(p, type, number))
        return 0;
    extent->file = p;
    extent->offset = 0;
    extent->length = 1;
    *packed = 0;
    return 1;
}

static void lookup_sound_file(void *p) { assert(p); }

static int lookup_sound_read_bytes(void *context, void *file, MMU32 offset, void *out, size_t bytes)
{
    (void)context;
    (void)file;
    (void)offset;
    (void)out;
    (void)bytes;
    return 0;
}

static int lookup_sound_write_bytes(void *context, void *file, MMU32 offset, const void *data, size_t bytes)
{
    (void)context;
    (void)file;
    (void)offset;
    (void)data;
    (void)bytes;
    return 0;
}

static int lookup_sound_read(MMResourceCache *cache, MMU32 type, MMU32 number, MMOwnedBlock *block,
                             void **out, MMI32 *bytes)
{
    SoundLookupFixture *f = cache->services.context;
    MMSoundOwner *sound = mm_sound_owner_create(&f->host);
    assert(sound && out && block->file == f && type == MM_SOUND_TYPE);
    f->describe(f->context, number, mm_sound_owner_state(sound));
    if (f->name)
        f->name(f->context, number, sound);
    *out = sound;
    *bytes = 1;
    return 1;
}

static MMResourceCache *lookup_sound_mounted(void *p, const MMTag *tag)
{
    SoundLookupFixture *f = p;
    return f->find(f->context, tag) ? f->cache : NULL;
}

static MMSoundLookup lookup_sound_open(SoundLookupFixture *f, void *context,
                                       int (*find)(void *, const MMTag *),
                                       void (*describe)(void *, MMU32, MMSoundState *))
{
    MMResourceServices services = {0};
    MMResourceSource source = {0};
    MMSoundLookup lookup = {0};
    f->context = context;
    f->find = find;
    f->describe = describe;
    f->allocator.context = f;
    f->allocator.resize = lookup_sound_allocate;
    f->allocator.release = lookup_sound_free;
    f->host.objects = &f->allocator;
    f->host.name_unit = 1;
    resource_block_init(&f->block, f, lookup_sound_read_bytes, lookup_sound_write_bytes);
    services.context = f;
    services.handles = f->block.owner.handles;
    services.block_files = &f->block.files;
    services.contains = lookup_sound_contains;
    services.locate = lookup_sound_locate;
    services.retain_file = services.release_file = lookup_sound_file;
    source.live = f;
    /* Zero budget releases each sound when the last fetch or queue reference drops. */
    f->cache = mm_resource_cache_create(&source, 0, &services, NULL, NULL);
    assert(f->cache);
    lookup.tags = *mm_tag_local_cache_services();
    lookup.tags.context = f;
    lookup.tags.mounted_cache = lookup_sound_mounted;
    lookup.read = lookup_sound_read;
    return lookup;
}

static void lookup_sound_close(SoundLookupFixture *f)
{
    assert(!f->live);
    mm_resource_cache_release(f->cache);
}

#endif
