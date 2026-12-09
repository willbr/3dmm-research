#include "mm/chunk_owner.h"
#include "mm/chunk_forest.h"
#include "mm/codec.h"
#include "mm/codec_registry.h"
#include "mm/file_ops.h"
#include "mm/movie_session.h"
#include "mm/private_archive_cache.h"
#include "mm/chunky_lexer.h"
#include "mm/script_compile.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void check(int ok, int line)
{
    if (!ok)
    {
        fprintf(stderr, "chunk owner failed at %d\n", line);
        exit(1);
    }
}
#define CHECK(x) check((x), __LINE__)
typedef struct Token
{
    int refs;
    char name;
} Token;
typedef struct Host
{
    MMChunkOwner owner;
    Token main, extra, index, replacement;
    MMU32 flags;
    int fail, reads, validates, publishes, sets;
    char log[128];
    int used;
} Host;
static void event(Host *h, char c)
{
    CHECK(h->used < 127);
    h->log[h->used++] = c;
    h->log[h->used] = 0;
}
static void retain_file(void *c, void *p)
{
    Host *h = (Host *)c;
    CHECK(p == &h->main && h->main.refs == 1);
    ++h->main.refs;
    event(h, '+');
}
static void release_file(void *c, void *p)
{
    Host *h = (Host *)c;
    Token *t = (Token *)p;
    CHECK(t->refs > 0);
    --t->refs;
    event(h, t->name);
}
static void release_index(void *c, void *p)
{
    Host *h = (Host *)c;
    Token *t = (Token *)p;
    CHECK(t->refs == 1);
    --t->refs;
    event(h, t->name);
}
static void publish(void *c, const MMChunkReopenState *s)
{
    Host *h = (Host *)c;
    CHECK(s == &h->owner.files);
    ++h->publishes;
    event(h, 'P');
}
static int writable(void *c, void *p)
{
    Host *h = (Host *)c;
    CHECK(p == &h->main);
    event(h, 'W');
    return h->fail == 3;
}
static int read_index(void *c, MMChunkReopenState *s)
{
    Host *h = (Host *)c;
    CHECK(s == &h->owner.files && s->main_file == &h->main && h->main.refs == 2);
    CHECK(!s->index && !s->main_map && !s->extra_file && !s->main_end && !h->owner.runtime.count);
    ++h->reads;
    event(h, 'R');
    s->index = &h->replacement;
    h->replacement.refs = 1;
    s->extra_file = &h->extra;
    h->extra.refs = 1;
    s->main_end = 333;
    s->extra_end = 44;
    CHECK(mm_free_map_create(NULL, 1, &s->main_map) == MM_CHUNK_OK);
    CHECK(mm_free_map_create(NULL, 1, &s->extra_map) == MM_CHUNK_OK);
    if (!h->owner.expanded_runtime)
        CHECK(mm_chunk_runtime_set(&h->owner.runtime, 1, 1, 22) == MM_CHUNK_OK);
    h->owner.map_offset = 888;
    h->owner.map_bytes = 16;
    return h->fail != 1;
}
static int validate(void *c)
{
    Host *h = (Host *)c;
    CHECK(h->owner.files.index == &h->replacement && h->owner.files.main_end == 333);
    ++h->validates;
    event(h, 'V');
    return h->fail != 2;
}
static MMU32 file_flags(void *c)
{
    return ((Host *)c)->flags;
}
static int set_flags(void *c, MMU32 flags, MMU32 mask)
{
    Host *h = (Host *)c;
    CHECK(!h->owner.marked && !h->owner.add_to_extra && !h->owner.read_from_extra);
    ++h->sets;
    event(h, 'S');
    if (h->fail)
        return 0;
    h->flags = (h->flags & ~mask) | (flags & mask);
    return 1;
}
static void read_map(void *c)
{
    Host *h = (Host *)c;
    CHECK(h->owner.files.free_map_unread && !h->owner.marked && !h->owner.add_to_extra && !h->owner.read_from_extra);
    h->owner.files.free_map_unread = 0;
    event(h, 'L');
}
static void init(Host *h, int expanded)
{
    memset(h, 0, sizeof(*h));
    h->main.name = 'M';
    h->extra.name = 'E';
    h->index.name = 'I';
    h->replacement.name = 'J';
    CHECK(mm_chunk_owner_init(&h->owner, NULL, expanded) == MM_CHUNK_OK);
}
static void dispose(Host *h)
{
    MMChunkDisposal s;
    s.context = h;
    s.release_file = release_file;
    s.release_index = release_index;
    s.publish = publish;
    CHECK(mm_chunk_owner_dispose(&h->owner, &s) == MM_CHUNK_OK);
    CHECK(!h->main.refs && !h->extra.refs && !h->index.refs && !h->replacement.refs);
    CHECK(!h->owner.files.main_file && !h->owner.files.extra_file && !h->owner.files.index && !h->owner.runtime.count);
    CHECK(mm_chunk_owner_dispose(&h->owner, &s) == MM_CHUNK_OK);
}
static void reopen_cases(void)
{
    Host h;
    MMChunkReopenServices s;
    MMChunkFreeMap *old_map;
    int expanded, fail, result;
    for (expanded = 0; expanded < 2; ++expanded)
    {
        for (fail = 0; fail < 5; ++fail)
        {
            init(&h, expanded);
            h.fail = fail;
            h.owner.files.main_file = &h.main;
            h.main.refs = 1;
            h.owner.files.index = &h.index;
            h.index.refs = 1;
            h.owner.files.main_end = 200;
            h.owner.files.free_map_unread = 1;
            h.owner.files.invalid_main = fail == 4;
            h.owner.marked = h.owner.add_to_extra = h.owner.read_from_extra = 1;
            h.owner.map_offset = 111;
            h.owner.map_bytes = 8;
            CHECK(mm_free_map_create(NULL, 1, &h.owner.files.main_map) == MM_CHUNK_OK);
            old_map = h.owner.files.main_map;
            if (!expanded)
                CHECK(mm_chunk_runtime_set(&h.owner.runtime, 1, 1, 11) == MM_CHUNK_OK);
            s.context = &h;
            s.writable = writable;
            s.retain_file = retain_file;
            s.release_file = release_file;
            s.release_index = release_index;
            s.read_index = read_index;
            s.validate = validate;
            s.publish = publish;
            result = mm_chunk_owner_reopen(&h.owner, &s);
            CHECK(result == (!fail ? MM_CHUNK_OK : fail >= 3 ? MM_CHUNK_BAD_FILE : MM_CHUNK_IO));
            CHECK(h.owner.marked && h.owner.add_to_extra && h.owner.read_from_extra && h.main.refs == 1);
            if (fail)
            {
                CHECK(h.owner.files.index == &h.index && h.owner.files.main_map == old_map &&
                      h.owner.files.main_end == 200);
                CHECK(h.owner.files.free_map_unread && !h.replacement.refs && !h.extra.refs);
                if (!expanded)
                    CHECK(mm_chunk_runtime_get(&h.owner.runtime, 1, 1) == 11);
            }
            else
            {
                CHECK(h.owner.files.index == &h.replacement && h.owner.files.main_map != old_map && !h.index.refs);
                CHECK(h.owner.files.main_end == 333 && h.owner.files.extra_end == 44);
                if (!expanded)
                    CHECK(mm_chunk_runtime_get(&h.owner.runtime, 1, 1) == 22);
            }
            CHECK(h.owner.map_offset == (fail >= 3 ? 111UL : 888UL));
            CHECK(h.owner.map_bytes == (fail >= 3 ? 8UL : 16UL));
            CHECK(h.reads == (fail < 3) && h.validates == (fail < 3 && fail != 1));
            if (fail >= 3)
                CHECK(!h.publishes);
            else
                CHECK(h.publishes == 2 && !strncmp(h.log, "W+PR", 4));
            dispose(&h);
        }
    }
}
static void policy_cases(void)
{
    Host h;
    MMChunkOptionServices s;
    MMChunkSaveState saved;
    MMChunkStoragePolicy storage;
    MMChunkFreeMap *map;
    int fail;
    for (fail = 0; fail < 2; ++fail)
    {
        init(&h, 0);
        h.fail = fail;
        h.owner.files.main_file = &h.main;
        h.main.refs = 1;
        h.owner.files.index = &h.index;
        h.index.refs = 1;
        h.owner.files.free_map_unread = 1;
        s.context = &h;
        s.file_flags = file_flags;
        s.set_file_flags = set_flags;
        s.read_map = read_map;
        CHECK(mm_chunk_owner_options(&h.owner, &s, 1 | 4 | 8 | 16, 31) ==
              (fail ? MM_CHUNK_IO : MM_CHUNK_OK));
        CHECK(h.owner.marked == !fail && h.owner.add_to_extra == !fail && h.owner.read_from_extra == !fail);
        CHECK(h.owner.files.free_map_unread == fail && !strcmp(h.log, fail ? "S" : "SL"));
        dispose(&h);
    }
    init(&h, 0);
    h.owner.marked = h.owner.read_from_extra = 1;
    h.owner.map_offset = 100;
    h.owner.map_bytes = 32;
    h.owner.files.main_file = &h.main;
    h.main.refs = 1;
    h.owner.files.index = &h.index;
    h.index.refs = 1;
    CHECK(mm_free_map_create(NULL, 1, &map) == MM_CHUNK_OK);
    CHECK(mm_chunk_runtime_set(&h.owner.runtime, 2, 3, 99) == MM_CHUNK_OK);
    saved = mm_chunk_owner_save_state(&h.owner);
    CHECK(saved.main_file == &h.main && !saved.extra_file && !saved.main_map && !saved.add_to_extra);
    saved.main_map = map;
    saved.main_end = 400;
    saved.invalid_main = saved.add_to_extra = saved.free_map_unread = 7;
    mm_chunk_owner_publish_save(&h.owner, &saved);
    CHECK(h.owner.files.main_map == map && h.owner.files.main_end == 400 && h.owner.files.index == &h.index);
    CHECK(h.owner.files.invalid_main == 1 && h.owner.files.free_map_unread == 1 && h.owner.add_to_extra == 1);
    CHECK(h.owner.marked && h.owner.read_from_extra && h.owner.map_offset == 100 && h.owner.map_bytes == 32);
    CHECK(mm_chunk_runtime_get(&h.owner.runtime, 2, 3) == 99);
    storage = mm_chunk_owner_storage_policy(&h.owner, 1234);
    CHECK(storage.max_bytes == 1234 && storage.add_to_extra && storage.read_from_extra && storage.free_map_unread);
    h.owner.runtime.storage.buffers[0].locks = 1;
    {
        MMChunkDisposal d;
        d.context = &h;
        d.release_file = release_file;
        d.release_index = release_index;
        d.publish = publish;
        CHECK(mm_chunk_owner_dispose(&h.owner, &d) == MM_CHUNK_BAD_FILE && !h.publishes &&
              h.main.refs == 1);
    }
    h.owner.runtime.storage.buffers[0].locks = 0;
    dispose(&h);
}
static MMI32 test_file_error(void *context, void *p)
{
    (void)context;
    return *(const MMI32 *)p;
}

static void lower_test_file_error(void *context, void *p, MMI32 level)
{
    MMI32 *error = p;
    (void)context;
    if (*error > level)
        *error = level;
}

static void error_cases(void)
{
    MMChunkOwner owner = {0};
    MMChunkOwnerStorage storage = {0};
    MMBlockFileServices files = {0};
    MMI32 main, extra, a, b, level;
    storage.owner = &owner;
    storage.block_files = &files;
    files.error = test_file_error;
    files.lower_error = lower_test_file_error;
    owner.files.main_file = &main;
    owner.files.extra_file = &extra;
    for (a = 0; a < 10; ++a)
        for (b = 0; b < 10; ++b)
            for (level = 0; level < 10; ++level)
            {
                main = a;
                extra = b;
                CHECK(mm_chunk_owner_error(&storage) == (a > b ? a : b));
                mm_chunk_owner_reset_error(&storage, level);
                CHECK(main == (a > level ? level : a) && extra == (b > level ? level : b));
            }
    owner.files.extra_file = NULL;
    main = 4;
    CHECK(mm_chunk_owner_error(&storage) == 4);
    mm_chunk_owner_reset_error(&storage, 3);
    CHECK(main == 3);
    owner.files.main_file = NULL;
    CHECK(mm_chunk_owner_error(&storage) == MM_FILE_ERROR_NONE);
    owner.files.main_file = &main;
    files.error = NULL;
    files.lower_error = NULL;
    CHECK(mm_chunk_owner_error(&storage) == MM_FILE_ERROR_NONE);
    mm_chunk_owner_reset_error(&storage, MM_FILE_ERROR_NONE);
    CHECK(main == 3);
}

typedef struct TestFile
{
    unsigned char bytes[512];
    const MMChunkTable *source;
    MMRegisteredFile *registered;
    MMU32 length, flags, payload_end;
    int size_fails, resize_fails, size_calls, block_reads, resize_calls, retains, releases;
    int prefix_fails, flags_fail;
} TestFile;

typedef struct StorageHost
{
    TestFile main, extra, staging[3];
    MMRegisteredBlockFiles name_binding;
    MMBlockFileServices registered;
    const MMChunkOwner *saving;
    int create_fails, copy_fails, block_read_fails, check_cached_writes, last_issue, creates, copies;
    int saved, swapped, rename_fails, match_fails;
    int trace[3];
} StorageHost;

static int read_file(void *p, MMU32 offset, void *buffer, size_t count)
{
    TestFile *file = p;
    CHECK(offset <= file->length && count <= file->length - offset);
    memcpy(buffer, file->bytes + offset, count);
    return 1;
}

static MMReadStream file_stream(void *p)
{
    TestFile *file = p;
    MMReadStream stream = {NULL, 0, read_file};
    stream.context = file;
    stream.length = file->length;
    return stream;
}

static int file_size(void *context, void *p, MMU32 *bytes)
{
    TestFile *file = p;
    (void)context;
    ++file->size_calls;
    *bytes = file->length;
    return !file->size_fails;
}

static int resize_file(void *context, void *p, MMU32 bytes)
{
    TestFile *file = p;
    (void)context;
    ++file->resize_calls;
    CHECK(bytes <= sizeof(file->bytes));
    if (file->resize_fails)
        return 0;
    file->length = bytes;
    return 1;
}

static void *create_extra(void *p)
{
    StorageHost *host = p;
    ++host->creates;
    return host->create_fails ? NULL : &host->extra;
}

static int write_file(void *p, MMU32 offset, const void *bytes, size_t count)
{
    TestFile *file = p;
    CHECK(offset <= sizeof(file->bytes) && count <= sizeof(file->bytes) - offset);
    if (file->source)
    {
        const int payload = offset >= MM_CHUNK_PREFIX_BYTES && offset < file->payload_end;
        CHECK((file->source->storage.buffers[0].locks != 0) == payload);
        if (!offset)
            CHECK(file->length > file->payload_end);
    }
    if (!offset && file->prefix_fails)
        return 0;
    memcpy(file->bytes + offset, bytes, count);
    if (offset + count > file->length)
        file->length = offset + (MMU32)count;
    return 1;
}

static void storage_trace(void *p, int kind, const MMChunkEntry *entry)
{
    StorageHost *host = p;
    CHECK(kind >= MM_STORAGE_CACHE && kind <= MM_STORAGE_FETCH_DIRECT && entry->type == 1);
    ++host->trace[kind];
}

static void storage_issue(void *p, int kind)
{
    ((StorageHost *)p)->last_issue = kind;
}

static void retain_block(void *context, void *file)
{
    (void)context;
    ++((TestFile *)file)->retains;
}
static void release_block(void *context, void *file)
{
    (void)context;
    ++((TestFile *)file)->releases;
}
static int read_block(void *context, void *file, MMU32 offset, void *out, size_t count)
{
    const StorageHost *host = context;
    ++((TestFile *)file)->block_reads;
    return !host->block_read_fails && read_file(file, offset, out, count);
}
static int write_block(void *context, void *p, MMU32 offset, const void *bytes, size_t count)
{
    StorageHost *host = context;
    TestFile *file = p;
    if (host->check_cached_writes && file == &host->extra)
    {
        CHECK(offset + count <= file->length);
        ++host->copies;
    }
    if (host->copy_fails)
        return 0;
    return write_file(file, offset, bytes, count);
}
static int file_get_flags(void *context, void *file, MMU32 *flags)
{
    const TestFile *backing = file;
    (void)context;
    *flags = backing->registered ? backing->registered->owner->flags : backing->flags;
    return !backing->flags_fail;
}

static int file_set_flags(void *context, void *file, MMU32 flags, MMU32 mask)
{
    TestFile *backing = file;
    (void)context;
    if (backing->registered)
        return mm_registered_file_set_flags(backing->registered, flags, mask);
    backing->flags = (backing->flags & ~mask) | (flags & mask);
    return 1;
}

static MMBlockFileServices storage_blocks(StorageHost *host)
{
    MMBlockFileServices blocks = {NULL, retain_block, release_block, create_extra, read_block, write_block,
                                  file_size, resize_file, file_get_flags, file_set_flags, NULL, NULL, NULL, NULL, NULL};
    blocks.context = host;
    return blocks;
}

static MMRegisteredFile *registered_test_file(void *file)
{
    return file ? ((TestFile *)file)->registered : NULL;
}

static void *find_storage_file(void *context, void *path)
{
    const StorageHost *host = context;
    return mm_block_file_find(&host->registered, path);
}

static void *open_storage_file(void *context, void *path, MMU32 flags, int create)
{
    const StorageHost *host = context;
    return mm_block_file_open(&host->registered, path, flags, create);
}

static int storage_temp_name(void *context, void *basis, void *scratch)
{
    const StorageHost *host = context;
    return mm_block_file_temp_name(&host->registered, basis, scratch);
}

static MMBlockFileServices named_storage_blocks(StorageHost *host, const MMFileOpsHost *ops)
{
    static const MMBlockFileNames names = {
        NULL, NULL, NULL, NULL, find_storage_file, open_storage_file, storage_temp_name, NULL, NULL, NULL
    };
    MMBlockFileServices blocks = storage_blocks(host);
    host->name_binding.ops = ops;
    host->name_binding.registration = registered_test_file;
    host->registered = mm_registered_block_files(&host->name_binding);
    /* Only the registry operations use the real provider. The fixture owns bytes. */
    blocks.names = &names;
    return blocks;
}

static MMChunkOwnerFileIO storage_io(StorageHost *host)
{
    MMChunkOwnerFileIO io = {NULL, storage_trace, storage_issue, NULL};
    io.context = host;
    return io;
}

static void close_table(void *p, void *table)
{
    (void)p;
    CHECK(mm_chunk_table_close(table) == MM_STORAGE_OK);
}

static void publish_storage_disposal(void *p, const MMChunkReopenState *state)
{
    (void)p;
    CHECK(!state->index && !state->main_file && !state->extra_file && !state->main_map && !state->extra_map);
}

static const MMChunkDisposal storage_disposal = {NULL, release_block, close_table, publish_storage_disposal};

static void storage_cases(int expanded)
{
    static const unsigned char wire_map[] = {1, 0, 3, 3, 8, 0, 0, 0, 1, 0, 0, 0, 140, 0, 0, 0, 8, 0, 0, 0};
    MMChunkOwnerFileIO io;
    MMBlockFileServices blocks;
    StorageHost host;
    MMChunkOwner owner;
    MMChunkOwnerStorage storage;
    MMChunkTable *table;
    MMChunkEdit edit;
    MMChunkEntry entry;
    MMChunkLocation location;
    MMChunkFreeRange range;
    int reads;

    memset(&host, 0, sizeof(host));
    host.main.length = 220;
    memcpy(host.main.bytes + 200, wire_map, sizeof(wire_map));
    CHECK(mm_chunk_owner_init(&owner, NULL, expanded) == MM_CHUNK_OK);
    CHECK(mm_chunk_table_create(NULL, expanded ? sizeof(MMChunkRecordBig) : sizeof(MMChunkRecordSmall),
                                0, 0, &table) == MM_STORAGE_OK);
    owner.files.index = table;
    owner.files.main_file = &host.main;
    owner.files.main_end = 200;
    owner.files.free_map_unread = 1;
    owner.map_offset = 200;
    owner.map_bytes = sizeof(wire_map);
    io = storage_io(&host);
    blocks = storage_blocks(&host);
    mm_chunk_owner_bind_storage(&storage, &owner, NULL, 16, &io, &blocks);
    edit = mm_chunk_owner_editor(&storage, 65535, 1);

    CHECK(mm_chunk_add(&edit, 1, 0, 0, 0, &location) == MM_CHUNK_OK);
    CHECK(location.file == &host.main && !location.bytes && !location.flags && !location.offset);
    CHECK(mm_chunk_owner_cache(&storage, 0, &location) == MM_CHUNK_OK);
    CHECK(!location.file && !location.bytes && location.flags == 1 && !host.creates);
    CHECK(mm_chunk_add(&edit, 1, 1, 1, 4, NULL) == MM_CHUNK_IO && table->count == 1);
    CHECK(host.last_issue == MM_CHUNK_OWNER_MAP_UNREAD && !host.main.size_calls && !host.main.block_reads);
    CHECK(mm_chunk_owner_read_free_map(&storage) == MM_CHUNK_OK);
    CHECK(mm_chunk_owner_read_free_map(&storage) == MM_CHUNK_OK && host.main.size_calls == 1 &&
          host.main.block_reads > 0);
    CHECK(mm_chunk_add(&edit, 1, 1, 1, 17, NULL) == MM_CHUNK_IO && table->count == 1);
    CHECK(host.last_issue == MM_CHUNK_OWNER_EXTENT_LIMIT);

    CHECK(mm_chunk_add(&edit, 1, 1, 1, 4, &location) == MM_CHUNK_OK);
    CHECK(location.file == &host.main && location.offset == 140 && location.bytes == 4 && !location.flags);
    CHECK(mm_free_map_get(owner.files.main_map, 0, &range) == MM_CHUNK_OK && range.offset == 144 && range.bytes == 4);
    CHECK(owner.files.main_end == 200 && !host.main.resize_calls);
    memcpy(host.main.bytes + location.offset, "data", location.bytes);
    CHECK(edit.set_runtime(edit.context, 1, 1, 7));
    CHECK(mm_chunk_set_flag(&edit, 1, 1, MM_CHUNK_PACKED, 1) == MM_CHUNK_OK);
    CHECK(!edit.runtime(edit.context, 1, 1));
    CHECK(edit.set_runtime(edit.context, 1, 1, 19));

    owner.read_from_extra = 1;
    host.check_cached_writes = 1;
    host.create_fails = 1;
    CHECK(mm_chunk_owner_fetch(&storage, 1, &location) == MM_CHUNK_OK && location.file == &host.main);
    CHECK(host.creates == 1 && !owner.files.extra_file && !host.copies);
    host.create_fails = 0;
    host.extra.resize_fails = 1;
    CHECK(mm_chunk_owner_cache(&storage, 1, &location) == MM_CHUNK_IO && location.file == &host.main);
    CHECK(host.creates == 2 && owner.files.extra_file == &host.extra && !owner.files.extra_end);
    host.extra.resize_fails = 0;
    host.extra.size_fails = 1;
    CHECK(mm_chunk_owner_cache(&storage, 1, &location) == MM_CHUNK_IO && location.file == &host.main);
    CHECK(!owner.files.extra_end && !host.extra.length && host.extra.resize_calls == 1 && !host.copies);
    host.extra.size_fails = 0;
    host.block_read_fails = 1;
    CHECK(mm_chunk_owner_cache(&storage, 1, &location) == MM_CHUNK_IO && location.file == &host.main);
    CHECK(!host.copies && !owner.files.extra_end && host.extra.resize_calls == 2);
    host.block_read_fails = 0;
    host.copy_fails = 1;
    CHECK(mm_chunk_owner_cache(&storage, 1, &location) == MM_CHUNK_IO && location.file == &host.main);
    CHECK(!owner.files.extra_end && host.extra.length == 4 && host.extra.resize_calls == 2);
    CHECK(edit.entry(edit.context, 1, &entry) && entry.offset == 140 && entry.flags == (MM_CHUNK_LONER | MM_CHUNK_PACKED));
    host.copy_fails = 0;
    CHECK(mm_chunk_owner_fetch(&storage, 1, &location) == MM_CHUNK_OK);
    CHECK(location.file == &host.extra && !location.offset && location.flags == 1 && owner.files.extra_end == 4);
    CHECK(host.copies == 2 && host.extra.resize_calls == 2 && !memcmp(host.extra.bytes, "data", 4));
    CHECK(edit.entry(edit.context, 1, &entry) && !entry.offset && entry.flags == (1 | MM_CHUNK_LONER | MM_CHUNK_PACKED));
    CHECK(edit.runtime(edit.context, 1, 1) == 19);
    CHECK(host.trace[MM_STORAGE_CACHE] == 6 && host.trace[MM_STORAGE_FETCH_EXTRA] == 2 &&
          host.trace[MM_STORAGE_FETCH_DIRECT] == 1);

    CHECK(mm_chunk_remove(&edit, 1) == MM_CHUNK_OK && !owner.files.extra_end && table->count == 1);
    CHECK(!edit.runtime(edit.context, 1, 1));
    CHECK(mm_chunk_owner_fetch(&storage, 1, &location) == MM_CHUNK_NOT_FOUND && location.file == &host.extra);

    CHECK(mm_chunk_add(&edit, 1, 1, 1, 12, &location) == MM_CHUNK_OK);
    CHECK(location.file == &host.main && location.offset == 200 && owner.files.main_end == 212);
    mm_free_map_close(owner.files.main_map);
    owner.files.main_map = NULL;
    owner.files.free_map_unread = 1;
    CHECK(mm_chunk_remove(&edit, 1) == MM_CHUNK_OK && owner.files.main_end == 200);
    CHECK(!owner.files.free_map_unread && host.main.size_calls == 3 && owner.files.main_map);
    mm_free_map_close(owner.files.main_map);
    owner.files.main_map = NULL;
    owner.files.free_map_unread = 1;
    owner.map_offset = host.main.length;
    reads = host.main.block_reads;
    CHECK(mm_chunk_owner_read_free_map(&storage) == MM_CHUNK_BAD_FILE && !owner.files.free_map_unread);
    CHECK(mm_chunk_owner_read_free_map(&storage) == MM_CHUNK_OK && host.main.size_calls == 4 &&
          host.main.block_reads == reads);
    owner.map_offset = 200;
    owner.files.free_map_unread = 1;
    host.main.size_fails = 1;
    CHECK(mm_chunk_owner_read_free_map(&storage) == MM_CHUNK_BAD_FILE && !owner.files.free_map_unread &&
          !owner.files.main_map && host.main.size_calls == 5 && host.main.block_reads == reads);
    CHECK(mm_chunk_owner_dispose(&owner, &storage_disposal) == MM_CHUNK_OK);
    CHECK(host.main.releases == 1 && host.extra.releases == 1);
}

static void bind_archive(MMChunkOwnerStorage *storage, MMChunkOwner *owner, const MMChunkOwnerFileIO *io,
                         const MMBlockFileServices *blocks, TestFile *file, int expanded, int create)
{
    MMChunkTable *table;
    CHECK(mm_chunk_owner_init(owner, NULL, expanded) == MM_CHUNK_OK);
    owner->files.main_file = file;
    if (create)
    {
        CHECK(mm_chunk_table_create(NULL, expanded ? sizeof(MMChunkRecordBig) : sizeof(MMChunkRecordSmall),
                                    0, 1, &table) == MM_STORAGE_OK);
        owner->files.index = table;
        owner->files.main_end = file->length = MM_CHUNK_PREFIX_BYTES;
    }
    mm_chunk_owner_bind_storage(storage, owner, NULL, 32, io, blocks);
}

static int save_path_matches(void *p, void *file, void *path, int *matches)
{
    const StorageHost *host = p;
    *matches = file == path;
    return !host->match_fails;
}

static void *create_save_temp(void *p, void *current, void *path, void *scratch)
{
    StorageHost *host = p;
    TestFile *file;
    CHECK(scratch != NULL);
    CHECK(host->saving->files.main_file == current);
    CHECK(path == (host->saved < 2 ? &host->main : NULL));
    CHECK(host->saved < 3);
    file = host->staging + host->saved++;
    file->flags = MM_FILE_WRITE | MM_FILE_TEMP;
    return file;
}

static int rename_save(void *p, void *file, void *path)
{
    const StorageHost *host = p;
    CHECK(path == &host->main);
    CHECK(host->saving->files.main_file == file && !host->saving->files.extra_file);
    CHECK(!memcmp(((TestFile *)file)->bytes, "CHN2", 4));
    return !host->rename_fails;
}

static int swap_save(void *p, void *file, void *old, void *scratch)
{
    StorageHost *host = p;
    CHECK(scratch != NULL);
    CHECK(host->saving->files.main_file == file && !host->saving->files.extra_file);
    CHECK(old == &host->staging[1] && file == &host->staging[2]);
    CHECK(!memcmp(((TestFile *)file)->bytes, "CHN2", 4));
    ++host->swapped;
    return 1;
}

static void persistence_cases(int expanded)
{
    static const unsigned char counted_name[] = {3, 3, 4, 'n', 'a', 'm', 'e', 0};
    const MMChunkNameValue value = {counted_name, sizeof(counted_name), 4};
    StorageHost host;
    TestFile reopened, output;
    MMChunkOwner owner, loaded, destination;
    MMChunkOwnerStorage storage, source, target;
    MMChunkOwnerFileIO io;
    MMBlockFileServices blocks, target_blocks;
    static const MMBlockFileNames save_names = {
        save_path_matches, create_save_temp, rename_save, swap_save, NULL, NULL, NULL, NULL, NULL, NULL
    };
    MMChunkLocation location;
    MMChunkEdit edit;
    MMChunkNames names;
    MMChunkEntry row, before[4];
    MMChunkChild link = {1, 2, 77}, found;
    MMChunkFreeRange hole;
    MMChunkHeader header;
    MMReadStream stream;
    MMU32 saved_length, i;
    int failure, directory_failed, status, scratch;
    const MMU32 save_creator = 0x53415645UL, copy_creator = 0x434f5059UL;
    const int system = 0x0303;

    memset(&host, 0, sizeof(host));
    io = storage_io(&host);
    blocks = storage_blocks(&host);
    blocks.names = &save_names;
    target_blocks = blocks;
    target_blocks.read = NULL;
    bind_archive(&storage, &owner, &io, &blocks, &host.main, expanded, 1);
    edit = mm_chunk_owner_editor(&storage, 65535, 1);
    CHECK(mm_chunk_add(&edit, 1, 0, 0, 3, &location) == MM_CHUNK_OK && location.offset == 128);
    CHECK(write_file(location.file, location.offset, "one", 3));
    CHECK(mm_chunk_add(&edit, 1, 1, 1, 7, NULL) == MM_CHUNK_OK);
    CHECK(mm_chunk_add(&edit, 1, 2, 2, 4, &location) == MM_CHUNK_OK && location.offset == 138);
    CHECK(write_file(location.file, location.offset, "last", 4));
    CHECK(mm_chunk_adopt(&edit, 1, 0, &link, 1) == MM_CHUNK_OK);
    CHECK(mm_chunk_delete(&edit, 1, 1) == MM_CHUNK_OK);
    CHECK(mm_chunk_add(&edit, 1, 3, 2, 0, NULL) == MM_CHUNK_OK);
    names = mm_chunk_table_names(owner.files.index, 32);
    CHECK(mm_chunk_name_set(&names, 0, &value) == MM_CHUNK_OK);
    owner.files.invalid_main = 1;
    CHECK(mm_chunk_owner_save(&storage, NULL, NULL, save_creator, system) == MM_CHUNK_BAD_FILE);
    owner.files.invalid_main = 0;
    CHECK(mm_chunk_owner_save(&storage, NULL, NULL, save_creator, system) == MM_CHUNK_OK);
    CHECK(mm_chunk_owner_save(&storage, &host.main, NULL, save_creator, system) == MM_CHUNK_OK);
    CHECK(owner.files.main_file == &host.main && !host.saved);
    stream = file_stream(&host.main);
    CHECK(mm_chunk_read_header(&stream, &header) == MM_CHUNK_OK &&
          header.creator == save_creator && header.index_offset == 142 && header.map_bytes == 20);

    reopened = host.main;
    bind_archive(&source, &loaded, &io, &blocks, &reopened, expanded, 0);
    loaded.map_offset = 9;
    loaded.map_bytes = 11;
    reopened.size_fails = 1;
    reopened.block_reads = 0;
    CHECK(mm_chunk_owner_read_index(&source, NULL, 1, 32, NULL, NULL) == MM_CHUNK_BAD_FILE && !reopened.block_reads);
    CHECK(!loaded.files.index && !loaded.files.main_end && loaded.map_offset == 9 && loaded.map_bytes == 11);
    reopened.size_fails = 0;
    saved_length = reopened.length;
    reopened.length = 40;
    CHECK(mm_chunk_owner_read_index(&source, NULL, 1, 32, NULL, NULL) != MM_CHUNK_OK);
    CHECK(!loaded.files.index && !loaded.files.main_end && !loaded.files.free_map_unread &&
          loaded.map_offset == 9 && loaded.map_bytes == 11);
    reopened.length = saved_length;
    CHECK(mm_chunk_owner_read_index(&source, NULL, 1, 32, NULL, NULL) == MM_CHUNK_OK);
    CHECK(loaded.files.main_end == 142 && loaded.files.free_map_unread && !loaded.files.main_map);
    CHECK(mm_chunk_owner_read_free_map(&source) == MM_CHUNK_OK);
    CHECK(mm_free_map_get(loaded.files.main_map, 0, &hole) == MM_CHUNK_OK && hole.offset == 131 && hole.bytes == 7);
    loaded.add_to_extra = 1;
    edit = mm_chunk_owner_editor(&source, 65535, 1);
    CHECK(mm_chunk_add(&edit, 1, 4, 3, 3, &location) == MM_CHUNK_OK && location.file == &host.extra);
    CHECK(write_file(location.file, location.offset, "out", 3));
    CHECK(edit.set_runtime(edit.context, 1, 0, 29));
    for (i = 0; i < 4; ++i)
        CHECK(edit.entry(edit.context, i, before + i));

    for (failure = 0; failure < 3; ++failure)
    {
        memset(&output, 0, sizeof(output));
        output.source = loaded.files.index;
        output.payload_end = 138;
        output.prefix_fails = failure == 1;
        host.copy_fails = failure == 0;
        bind_archive(&target, &destination, &io, &target_blocks, &output, expanded, 1);
        status = mm_chunk_owner_save_copy(&source, &target, copy_creator, system, &directory_failed);
        CHECK(status == (failure < 2 ? MM_CHUNK_IO : MM_CHUNK_OK) && directory_failed == (failure == 1));
        CHECK(!output.source->storage.buffers[0].locks && !memcmp(host.main.bytes, reopened.bytes, saved_length));
        for (i = 0; i < 4; ++i)
        {
            CHECK(edit.entry(edit.context, i, &row));
            CHECK(!memcmp(&row, before + i, sizeof(row)));
        }
        if (failure != 0)
        {
            MMChunkTable *table = destination.files.index;
            MMU32 bytes;
            const unsigned char *variable = mm_chunk_table_variable(table, 0, &bytes);
            CHECK(mm_chunk_table_child(table, 0, 0, &found));
            CHECK(found.type == link.type && found.number == link.number && found.slot == link.slot);
            CHECK(bytes == 12 + sizeof(counted_name) && !memcmp(variable + 12, counted_name, sizeof(counted_name)));
            CHECK(mm_chunk_table_entry(table, 2, &row) && row.number == 3 && row.offset == 135 && !row.bytes);
            CHECK(mm_chunk_table_entry(table, 3, &row) && row.number == 4 && row.offset == 135 && !(row.flags & 1));
            CHECK(!memcmp(output.bytes + 128, "onelastout", 10));
            if (expanded)
                CHECK(((const MMChunkRecordBig *)mm_chunk_table_fixed(table, 0, NULL))->rti == 29);
            stream = file_stream(&output);
            if (failure == 1)
                CHECK(mm_chunk_read_header(&stream, &header) != MM_CHUNK_OK);
            else
                CHECK(mm_chunk_read_header(&stream, &header) == MM_CHUNK_OK && header.creator == copy_creator &&
                      header.index_offset == 138 && !header.map_bytes);
        }
        CHECK(mm_chunk_owner_dispose(&destination, &storage_disposal) == MM_CHUNK_OK && output.releases == 1);
    }

    host.saving = &loaded;
    host.match_fails = 1;
    CHECK(mm_chunk_owner_save(&source, &host.main, &scratch, save_creator, system) == MM_CHUNK_BAD_FILE);
    CHECK(loaded.files.main_file == &reopened && loaded.files.extra_file == &host.extra && !host.saved);
    host.match_fails = 0;
    CHECK(mm_chunk_owner_save(&source, &host.main, NULL, save_creator, system) == MM_CHUNK_BAD_FILE && !host.saved);
    reopened.flags_fail = 1;
    CHECK(mm_chunk_owner_save(&source, &host.main, &scratch, save_creator, system) == MM_CHUNK_IO);
    CHECK(loaded.files.main_file == &reopened && loaded.files.extra_file == &host.extra && !host.saved);
    CHECK(!reopened.releases && !host.extra.releases);
    reopened.flags_fail = 0;
    host.rename_fails = 1;
    CHECK(mm_chunk_owner_save(&source, &host.main, &scratch, save_creator, system) == MM_CHUNK_IO);
    CHECK(loaded.files.main_file == &reopened && loaded.files.main_end == 128 && !loaded.files.main_map);
    CHECK(loaded.files.extra_file == host.staging && loaded.files.extra_end == 138);
    CHECK(host.staging[0].flags == (MM_FILE_WRITE | MM_FILE_TEMP));
    CHECK(!reopened.releases && host.extra.releases == 1 && edit.runtime(edit.context, 1, 0) == 29);
    CHECK(edit.entry(edit.context, 2, &row) && row.number == 3 && !row.offset && !(row.flags & 1));
    host.rename_fails = 0;
    CHECK(mm_chunk_owner_save(&source, &host.main, &scratch, save_creator, system) == MM_CHUNK_OK);
    CHECK(loaded.files.main_file == host.staging + 1 && loaded.files.main_end == 138 && !loaded.files.extra_file);
    CHECK(host.staging[1].flags == MM_FILE_WRITE);
    CHECK(reopened.releases == 1 && host.staging[0].releases == 1 && edit.runtime(edit.context, 1, 0) == 29);
    CHECK(!memcmp(host.staging[1].bytes + 128, "onelastout", 10));
    CHECK(mm_chunk_owner_save(&source, loaded.files.main_file, &scratch, save_creator, system) == MM_CHUNK_OK);
    CHECK(host.swapped == 1 && loaded.files.main_file == host.staging + 2 && loaded.files.main_end == 138);
    CHECK(host.staging[1].flags == (MM_FILE_WRITE | MM_FILE_TEMP) && host.staging[2].flags == MM_FILE_WRITE);
    CHECK(host.staging[1].releases == 1 && !memcmp(host.staging[2].bytes + 128, "onelastout", 10));
    CHECK(mm_chunk_owner_dispose(&loaded, &storage_disposal) == MM_CHUNK_OK && host.staging[2].releases == 1);
    CHECK(mm_chunk_owner_dispose(&owner, &storage_disposal) == MM_CHUNK_OK && host.main.releases == 1);
}

static int receive_name(void *out, const MMReadStream *stream)
{
    return mm_movie_read_fixed(stream, out, 5);
}

static void reader_cases(void)
{
    static const MMChunkPayloadServices payloads = {0};
    static const unsigned char wire[] = {3, 3, 1, 'A', 0};
    const MMChunkNameValue name = {wire, sizeof(wire), 1};
    const MMChunkChild child = {1, 1, 0};
    StorageHost host = {0};
    MMChunkOwnerFileIO io = storage_io(&host);
    const MMBlockFileServices blocks = storage_blocks(&host);
    MMChunkOwner owner;
    MMChunkOwnerStorage storage;
    MMChunkOwnerRead reader;
    MMMovieSessionGraph graph;
    MMChunkTable *old_table, *table;
    MMChunkAccess access;
    MMChunkEdit edit;
    MMChunkNames names;
    MMChunkEntry entry;
    MMBlockFile extent;
    int packed;
    unsigned char title[sizeof(wire)];

    bind_archive(&storage, &owner, &io, &blocks, &host.main, 0, 1);
    reader = mm_chunk_owner_reader(&storage, &payloads, sizeof(wire));
    CHECK(reader.payloads.files == &blocks);
    graph = mm_movie_owner_graph(&reader);
    edit = mm_chunk_owner_editor(&storage, 65535, 1);
    old_table = owner.files.index;
    graph.access(graph.context, &access);
    CHECK(!access.count);
    CHECK(mm_chunk_add(&edit, 1, 0, 0, 0, NULL) == MM_CHUNK_OK);
    graph.access(graph.context, &access);
    CHECK(access.count == 1 && mm_chunk_at(&access, 0, &entry) == MM_CHUNK_OK);
    CHECK(graph.name(graph.context, &entry, receive_name, title) == MM_MOVIE_BAD_FILE);

    CHECK(mm_chunk_table_create(NULL, sizeof(MMChunkRecordSmall), 0, 0, &table) == MM_STORAGE_OK);
    owner.files.index = table;
    close_table(NULL, old_table);
    CHECK(mm_chunk_add(&edit, 1, 0, 0, 4, NULL) == MM_CHUNK_OK);
    CHECK(mm_chunk_add(&edit, 1, 1, 1, 0, NULL) == MM_CHUNK_OK);
    CHECK(mm_chunk_adopt(&edit, 1, 0, &child, 1) == MM_CHUNK_OK);
    names = mm_chunk_table_names(table, sizeof(wire));
    CHECK(mm_chunk_name_set(&names, 0, &name) == MM_CHUNK_OK);
    graph.access(graph.context, &access);
    CHECK(access.context == table && access.count == 2);
    CHECK(graph.name(graph.context, &entry, receive_name, title) == MM_MOVIE_OK && !memcmp(wire, title, sizeof(wire)));
    CHECK(reader.payloads.locate(graph.context, entry.type, entry.number, &extent, &packed));
    CHECK(extent.file == &host.main && extent.length == 4 && !packed);
    CHECK(mm_chunk_owner_dispose(&owner, &storage_disposal) == MM_CHUNK_OK);
}

typedef struct ConstructionHost
{
    StorageHost storage;
    MMChunkContext archives;
    MMFileRegistry files;
    MMFileOpsHost file_ops;
    MMRegisteredFile file;
    MMFileOwner physical;
    MMReference file_refs, archive_refs;
    MMChunkLink link;
    MMChunkArchive *archive;
    MMStorageAllocator table;
    MMBlockFileServices blocks;
    int name, fail, tables, finishes, issues[4];
    MMU32 opened_flags;
} ConstructionHost;

enum { FACTORY_ALLOC = 1, FACTORY_TABLE, FACTORY_OPEN, FACTORY_RESIZE, FACTORY_READ, FACTORY_NAME, FACTORY_UPGRADE };

static void *construction_table(void *p, void *old, MMU32 before, MMU32 bytes, int priority)
{
    ConstructionHost *h = p;
    int fresh = old == NULL;
    void *memory;
    (void)before;
    (void)priority;
    if (h->fail == FACTORY_TABLE)
        return NULL;
    memory = realloc(old, bytes);
    if (memory && fresh)
        ++h->tables;
    return memory;
}

static void construction_free(void *p, void *memory, MMU32 bytes)
{
    ConstructionHost *h = p;
    (void)bytes;
    CHECK(h->tables > 0);
    --h->tables;
    free(memory);
}

static void construction_destroy(void *owner)
{
    ConstructionHost *h = owner;
    const int registered = h->link.reader->storage->owner->files.main_file == &h->storage.main && h->files.head;
    CHECK(h->archive && h->archive_refs.count == 0);
    CHECK(mm_chunk_context_detach(&h->link) == MM_CHUNK_OK);
    CHECK(mm_chunk_archive_close(h->archive) == MM_CHUNK_OK);
    h->archive = NULL;
    if (registered && !mm_reference_drop(&h->file_refs))
        mm_file_registry_detach(&h->files, &h->file);
}

static MMChunkLink *construction_allocate(void *p)
{
    static const MMChunkLinkLifetime lifetime = {NULL, NULL, NULL, construction_destroy};
    ConstructionHost *h = p;
    MMChunkOwnerFileIO io = storage_io(&h->storage);
    MMChunkPayloadServices payloads = {0};
    MMChunkIndexOptions index = {0};
    const MMChunkWriteOptions write = {65535, MM_TEXT_WINDOWS, 1, NULL};
    CHECK(!h->archive);
    if (h->fail == FACTORY_ALLOC)
        return NULL;
    io.trace = NULL;
    payloads.handles = mm_chunk_handle_services();
    payloads.files = &h->blocks;
    index.table_allocator = &h->table;
    h->archive = mm_chunk_archive_new(0, NULL, &io, &payloads, 32, &index, &write);
    CHECK(h->archive != NULL);
    mm_reference_init(&h->archive_refs);
    mm_chunk_link_init(&h->link, h, mm_chunk_archive_reader(h->archive), &h->archive_refs, &lifetime);
    CHECK(mm_chunk_context_attach(&h->archives, &h->link) == MM_CHUNK_OK);
    return &h->link;
}

static void construction_issue(void *p, int kind)
{
    ConstructionHost *h = p;
    CHECK(kind >= 0 && kind < 4);
    ++h->issues[kind];
}

static void construction_finish(void *p, void *owner, int create)
{
    ConstructionHost *h = p;
    const MMChunkReopenState *files = &h->link.reader->storage->owner->files;
    CHECK(p == owner && files->main_file == &h->storage.main && files->index);
    CHECK(files->main_end >= MM_CHUNK_PREFIX_BYTES && (!create || files->main_end == MM_CHUNK_PREFIX_BYTES));
    ++h->finishes;
}

static void *construction_open_file(void *p, int create, MMU32 flags)
{
    ConstructionHost *h = p;
    h->opened_flags = flags;
    if (h->fail == FACTORY_OPEN || (h->fail == FACTORY_UPGRADE && (flags & MM_FILE_WRITE)))
        return NULL;
    if (create)
        h->storage.main.length = 0;
    return &h->storage.main;
}

static void construction_close_file(void *p, void *handle)
{
    CHECK(handle == &((ConstructionHost *)p)->storage.main);
}

static MMFileOwnerHost construction_file_host(void *p)
{
    MMFileOwnerHost host = {0};
    host.context = p;
    host.open = construction_open_file;
    host.close = construction_close_file;
    return host;
}

static MMRegisteredFile *construction_new_file(void *p, void *name, MMU32 flags)
{
    ConstructionHost *h = p;
    CHECK(!h->files.head);
    h->name = *(int *)name;
    mm_reference_init(&h->file_refs);
    mm_file_owner_init(&h->physical, flags);
    mm_registered_file_init(&h->file, &h->storage.main, &h->name, &h->physical, &h->file_refs,
                            h, construction_file_host);
    h->storage.main.registered = &h->file;
    mm_file_registry_attach(&h->files, &h->file);
    return &h->file;
}

static void construction_drop_file(void *p, MMRegisteredFile *file)
{
    ConstructionHost *h = p;
    CHECK(file == &h->file && mm_reference_drop(&h->file_refs) == 0);
    mm_file_registry_detach(&h->files, &h->file);
}

static void construction_retain_file(void *p, void *file)
{
    ConstructionHost *h = p;
    CHECK(file == h->file.object);
    mm_reference_add(&h->file_refs);
}

static int construction_equal(void *p, void *a, void *b)
{
    (void)p;
    return *(int *)a == *(int *)b;
}

static void construction_copy_name(void *p, void *dest, const void *source)
{
    (void)p;
    *(int *)dest = *(const int *)source;
}

static int construction_unique(void *p, void *name)
{
    ++*(int *)name;
    return ((ConstructionHost *)p)->fail != FACTORY_NAME;
}

static int construction_temp(void *p, void *name)
{
    *(int *)name = 99;
    return ((ConstructionHost *)p)->fail != FACTORY_NAME;
}

static MMChunkConstruction construction_setup(ConstructionHost *h)
{
    MMChunkConstruction services = {0};
    memset(h, 0, sizeof(*h));
    mm_file_registry_init(&h->files, NULL, NULL, NULL);
    h->file_ops.context = h;
    h->file_ops.registry = &h->files;
    h->file_ops.equal_names = construction_equal;
    h->file_ops.copy_name = construction_copy_name;
    h->file_ops.unique_name = construction_unique;
    h->file_ops.temp_name = construction_temp;
    h->file_ops.construct = construction_new_file;
    h->file_ops.retain = construction_retain_file;
    h->file_ops.destroy = construction_drop_file;
    h->blocks = named_storage_blocks(&h->storage, &h->file_ops);
    h->table.context = h;
    h->table.resize = construction_table;
    h->table.release = construction_free;
    services.context = h;
    services.files = &h->blocks;
    services.archives = &h->archives;
    services.allocate = construction_allocate;
    services.issue = construction_issue;
    services.finish = construction_finish;
    return services;
}

static void check_construction_closed(const ConstructionHost *h)
{
    CHECK(!h->archive && !h->archives.first && !h->files.head && !h->file_refs.count && !h->tables);
}

static const unsigned char forest_data[] = {
    1,0,3,3, 'T','O','O','R', 255,255,255,255, 0,0,0,0, 1,0,0,0, 0,0,0,0,
    1,0,3,3, 'F','A','E','L', 7,0,0,0, 4,0,0,0, 0,0,0,0, 0,0,0,0, 'd','a','t','a'
};

static void attached_cache_lifetime(void)
{
    ConstructionHost h;
    MMChunkConstruction named = construction_setup(&h);
    MMResourceServices services = {0};
    MMResourceSource source = {0};
    MMResourceCache *cache, *sibling;
    int name = 19;
    CHECK(mm_chunk_construct(&named, &name, 0, 1) == &h);
    source.live = &h;
    source.reader = h.link.reader;
    services.handles = source.reader->payloads.handles;
    services.block_files = &h.blocks;

    h.fail = FACTORY_TABLE;
    CHECK(!mm_resource_cache_create(&source, 0, &services, NULL, &h.table));
    CHECK(h.archive_refs.count == 1 && h.archives.first == &h.link);
    h.fail = 0;
    cache = mm_resource_cache_create(&source, 0, &services, NULL, NULL);
    CHECK(cache && h.archive_refs.count == 2);
    sibling = mm_resource_cache_typed_sibling(cache, 0);
    CHECK(sibling && mm_resource_cache_reader(sibling) == source.reader && h.archive_refs.count == 3);

    h.link.reader->storage->owner->marked = 1;
    mm_chunk_link_release(&h.link);
    mm_resource_cache_release(cache);
    CHECK(h.archive_refs.count == 1);
    mm_resource_cache_release(sibling);
    CHECK(h.archive_refs.count == 0 && h.archives.first == &h.link);

    cache = mm_resource_cache_create(&source, 0, &services, NULL, NULL);
    CHECK(cache && h.archive_refs.count == 1);
    mm_chunk_context_clear_marks(&h.archives, NULL);
    mm_resource_cache_release(cache);
    check_construction_closed(&h);
}

static void archive_construction_cases(void)
{
    ConstructionHost h;
    MMChunkConstruction named;
    MMBlockFileServices other;
    MMForestConstruction forest = {NULL, construction_allocate, NULL};
    MMArchiveWriter writer;
    MMChunkEntry entry;
    int name = 41, scratch, copy, fail, created;
    for (fail = FACTORY_ALLOC; fail <= FACTORY_READ; ++fail)
    {
        named = construction_setup(&h);
        h.fail = fail;
        h.storage.main.resize_fails = fail == FACTORY_RESIZE;
        created = fail != FACTORY_READ;
        CHECK(!mm_chunk_construct(&named, &name, 0, created));
        CHECK(h.issues[created ? MM_CONTAINER_CREATE_FAILED : MM_CONTAINER_OPEN_FAILED] == 1);
        CHECK(h.storage.main.releases == (fail >= FACTORY_RESIZE));
        check_construction_closed(&h);
    }

    named = construction_setup(&h);
    other = h.blocks;
    named.files = &other;
    CHECK(!mm_chunk_construct(&named, &name, 0, 1) && !h.opened_flags && !h.storage.main.releases);
    check_construction_closed(&h);

    named = construction_setup(&h);
    CHECK(mm_chunk_construct(&named, &name, 0, 1) == &h && h.opened_flags == 7);
    CHECK(!mm_chunk_construct(&named, &name, 0, 1) && h.issues[MM_CONTAINER_ALREADY_OPEN] == 1 &&
          h.issues[MM_CONTAINER_CREATE_FAILED] == 1 && h.archive_refs.count == 1);
    writer = mm_chunk_owner_writer(h.link.reader);
    CHECK(mm_chunk_add(&writer.edit, 1, 0, 0, 0, NULL) == MM_CHUNK_OK);
    CHECK(mm_chunk_owner_save(h.link.reader->storage, NULL, NULL, 0, MM_TEXT_WINDOWS) == MM_CHUNK_OK);
    mm_chunk_link_release(&h.link);
    check_construction_closed(&h);
    CHECK(mm_chunk_construct(&named, &name, 0, 0) == &h && h.opened_flags == MM_FILE_DENY_WRITE);
    h.fail = FACTORY_UPGRADE;
    CHECK(!mm_chunk_construct(&named, &name, MM_CHUNK_WRITE, 0) && h.archive_refs.count == 1 &&
          !h.issues[MM_CONTAINER_OPEN_FAILED] && h.physical.open && !(h.physical.flags & MM_FILE_WRITE));
    h.fail = 0;
    CHECK(mm_chunk_construct(&named, &name, MM_CHUNK_READ_EXTRA, 0) == &h && h.archive_refs.count == 2 &&
          h.link.reader->storage->owner->read_from_extra && h.finishes == 2);
    mm_chunk_link_release(&h.link);
    mm_chunk_link_release(&h.link);
    check_construction_closed(&h);

    CHECK(mm_chunk_construct(&named, &name, MM_CHUNK_WRITE, 0) == &h);
    writer = mm_chunk_owner_writer(h.link.reader);
    CHECK(writer.edit.entry(writer.edit.context, 0, &entry));
    entry.parent_count = 1;
    writer.edit.store(writer.edit.context, 0, &entry, 0);
    CHECK(mm_chunk_owner_save(h.link.reader->storage, NULL, NULL, 0, MM_TEXT_WINDOWS) == MM_CHUNK_OK);
    mm_chunk_link_release(&h.link);
    CHECK(!mm_chunk_construct(&named, &name, 0, 0) && h.issues[MM_CONTAINER_OPEN_FAILED] == 1);
    check_construction_closed(&h);

    named = construction_setup(&h);
    h.fail = FACTORY_NAME;
    CHECK(!mm_chunk_construct_temp(&named, &name, &scratch) && h.issues[MM_CONTAINER_CREATE_FAILED] == 1);
    check_construction_closed(&h);
    h.fail = 0;
    CHECK(mm_chunk_construct_temp(&named, &name, &scratch) == &h && name == 41 && scratch == 42 && h.name == 42 &&
          h.opened_flags == 23);
    mm_chunk_link_release(&h.link);
    CHECK(mm_chunk_construct_temp(&named, NULL, &scratch) == &h && scratch == 99 && h.name == 99);
    mm_chunk_link_release(&h.link);
    check_construction_closed(&h);

    forest.context = &h;
    for (copy = 0; copy <= 1; ++copy)
        for (fail = 0; fail <= FACTORY_READ; ++fail)
        {
            const MMU32 offset = 60;
            const MMU32 bytes = sizeof(forest_data) - (fail == FACTORY_READ);
            MMBlockFile extent;
            construction_setup(&h);
            h.fail = fail;
            h.storage.create_fails = fail == FACTORY_OPEN;
            h.storage.extra.resize_fails = fail == FACTORY_RESIZE;
            h.storage.main.length = offset + bytes;
            memcpy(h.storage.main.bytes + offset, forest_data, bytes);
            extent.file = &h.storage.main;
            extent.offset = 0x7fffffffUL;
            extent.length = 1;
            CHECK(!mm_chunk_construct_forest(&forest, &extent, copy));
            extent.offset = offset;
            extent.length = bytes;
            created = !fail || (!copy && (fail == FACTORY_OPEN || fail == FACTORY_RESIZE));
            CHECK((mm_chunk_construct_forest(&forest, &extent, copy) != NULL) == created);
            if (created)
            {
                MMChunkOwner *owner = h.link.reader->storage->owner;
                MMU32 written;
                CHECK(owner->files.index && owner->files.main_file == (copy ? &h.storage.extra : &h.storage.main));
                CHECK(owner->files.main_end == (copy ? MM_CHUNK_PREFIX_BYTES + 4 : offset + bytes) &&
                      owner->files.invalid_main == !copy && owner->add_to_extra == !copy);
                CHECK(mm_chunk_reader_export_forest(h.link.reader, &h.storage.staging[0], 0x524f4f54UL, 0, 0,
                                                     &written) == MM_CHUNK_OK);
                CHECK(written == sizeof(forest_data) && !memcmp(h.storage.staging[0].bytes, forest_data, written));
                mm_chunk_link_release(&h.link);
            }
            CHECK(h.storage.main.retains == h.storage.main.releases);
            CHECK(h.storage.extra.releases == h.storage.extra.retains + (copy && (!fail || fail >= FACTORY_RESIZE)));
            check_construction_closed(&h);
        }

    /* An intact descriptor can advertise a borrowed payload beyond physical EOF. */
    {
        MMBlockFile extent;
        construction_setup(&h);
        extent.file = &h.storage.main;
        extent.offset = 60;
        extent.length = sizeof(forest_data);
        memcpy(h.storage.main.bytes + extent.offset, forest_data, extent.length);
        h.storage.main.length = extent.offset + extent.length - 1;
        CHECK(!mm_chunk_construct_forest(&forest, &extent, 0));
        CHECK(h.storage.main.retains == h.storage.main.releases);
        check_construction_closed(&h);
    }
}

static void packed_forest_cases(void)
{
    ConstructionHost source, destination;
    MMChunkConstruction named = construction_setup(&source);
    MMForestConstruction forest = {NULL, construction_allocate, NULL};
    MMArchiveWriter writer;
    MMChunkOwnerRead *reader;
    MMBlockFile extent;
    unsigned char encoded[128];
    MMU32 number;
    MMI32 bytes;
    int name = 41, packed;
    CHECK(mm_chunk_construct(&named, &name, 0, 1) == &source);
    writer = mm_chunk_owner_writer(source.link.reader);
    CHECK(mm_codec_registry_code(NULL, MM_CODEC_KCDC, forest_data, sizeof(forest_data), encoded, sizeof(encoded),
                                &bytes, NULL) == MM_DATA_OK);
    CHECK(mm_chunk_add_bytes(&writer.edit, &source.blocks, 1, encoded, (MMU32)bytes, &number) == MM_CHUNK_OK);
    CHECK(mm_chunk_set_flag(&writer.edit, 1, number, MM_CHUNK_PACKED, 1) == MM_CHUNK_OK);

    construction_setup(&destination);
    forest.context = &destination;
    CHECK(mm_chunk_construct_forest_from_chunk(&forest, source.link.reader, 1, number, 1) == &destination);
    reader = destination.link.reader;
    CHECK(reader->storage->owner->files.main_file == &source.storage.extra && !destination.storage.creates);
    CHECK(mm_chunk_owner_locate(reader->storage, 0x4c454146UL, 0, &extent, &packed) && !packed &&
          extent.file == &source.storage.extra && extent.length == 4);
    CHECK(!memcmp(source.storage.extra.bytes + extent.offset, "data", 4));
    mm_chunk_link_release(&destination.link);
    CHECK(source.storage.extra.releases == source.storage.extra.retains + 1);
    destination.fail = FACTORY_ALLOC;
    CHECK(!mm_chunk_construct_forest_from_chunk(&forest, source.link.reader, 1, number, 0));
    CHECK(source.storage.extra.releases == source.storage.extra.retains + 2);
    check_construction_closed(&destination);
    mm_chunk_link_release(&source.link);
    check_construction_closed(&source);
}

typedef struct ScriptPackAttempt
{
    StorageHost *storage;
    int calls, fail_write;
} ScriptPackAttempt;

static int script_encode(void *context, const void *input, MMU32 bytes, void *output, MMU32 capacity, MMI32 *written)
{
    (void)context;
    return mm_codec_registry_code(NULL, MM_CODEC_KCD2, input, bytes, output, capacity, written, NULL) == MM_DATA_OK;
}

static int script_pack(void *context, void **handle)
{
    ScriptPackAttempt *attempt = context;
    attempt->storage->copy_fails = ++attempt->calls == attempt->fail_write;
    return mm_handle_code(mm_chunk_handle_services(), handle, NULL, script_encode, NULL) == MM_DATA_OK;
}

typedef struct PayloadWrite
{
    unsigned char bytes[96];
    int refuse;
} PayloadWrite;

static int write_payload(void *context, const MMStorageWriter *writer)
{
    const PayloadWrite *payload = context;
    return writer->length == sizeof(payload->bytes) &&
           writer->write_at(writer->context, 0, payload->bytes, sizeof(payload->bytes)) && !payload->refuse;
}

static int decline_payload_pack(void *context, void **handle)
{
    (void)context;
    (void)handle;
    return 0;
}

static void archive_payload_cases(void)
{
    const MMChunkRecordKey key = {0x44415441UL, 3}, absent = {0x44415441UL, 4};
    const MMU32 parent = 0x5041524eUL;
    ConstructionHost host;
    MMChunkConstruction construction = construction_setup(&host);
    MMArchiveWriter writer;
    MMArchivePayloadOptions options = {NULL, NULL, MM_CHUNK_PACKED};
    MMChunkChild child = {0x44415441UL, 3, 1};
    ScriptPackAttempt pack = {NULL, 0, 0};
    MMChunkAccess chunks;
    PayloadWrite payload;
    MMBlockFile extent;
    MMU32 position, number;
    unsigned char signature[4];
    int packed, name = 41;

    CHECK(mm_chunk_construct(&construction, &name, 0, 1) == &host);
    writer = mm_chunk_owner_writer(host.link.reader);
    memset(&payload, 0, sizeof(payload));
    memset(payload.bytes, 'a', sizeof(payload.bytes));
    CHECK(mm_archive_write_payload(&writer, key, sizeof(payload.bytes), &options, write_payload, &payload) ==
          MM_CHUNK_OK);
    CHECK(mm_chunk_put_bytes(&writer.edit, &host.blocks, parent, 1, NULL, 0) == MM_CHUNK_OK);
    CHECK(mm_chunk_adopt(&writer.edit, parent, 1, &child, 1) == MM_CHUNK_OK);

    memset(payload.bytes, 'b', sizeof(payload.bytes));
    payload.refuse = 1;
    CHECK(mm_archive_write_payload(&writer, key, sizeof(payload.bytes), NULL, write_payload, &payload) == MM_CHUNK_IO);
    CHECK(mm_archive_write_payload(&writer, absent, sizeof(payload.bytes), NULL, write_payload, &payload) ==
          MM_CHUNK_IO);
    chunks = mm_chunk_owner_access(host.link.reader->storage);
    CHECK(mm_chunk_find(&chunks, absent.ctg, absent.cno, &position) == MM_CHUNK_NOT_FOUND);
    pack.storage = &host.storage;
    options.pack = script_pack;
    options.pack_context = &pack;
    options.flags = 0;
    CHECK(mm_archive_write_payload(&writer, key, sizeof(payload.bytes), &options, write_payload, &payload) ==
          MM_CHUNK_IO && !pack.calls);
    payload.refuse = 0;
    pack.fail_write = 1;
    CHECK(mm_archive_write_payload(&writer, key, sizeof(payload.bytes), &options, write_payload, &payload) ==
          MM_CHUNK_IO && pack.calls == 1);
    host.storage.copy_fails = 0;
    CHECK(mm_chunk_owner_locate(host.link.reader->storage, key.ctg, key.cno, &extent, &packed));
    CHECK(packed && extent.length == sizeof(payload.bytes) && ((TestFile *)extent.file)->bytes[extent.offset] == 'a');

    CHECK(mm_archive_write_payload(&writer, key, sizeof(payload.bytes), &options, write_payload, &payload) ==
          MM_CHUNK_OK && pack.calls == 2);
    CHECK(mm_chunk_owner_locate(host.link.reader->storage, key.ctg, key.cno, &extent, &packed));
    CHECK(packed && extent.length < sizeof(payload.bytes) && extent.length >= 8);
    CHECK(mm_chunk_read_stored(writer.payloads, host.link.reader, key.ctg, key.cno, signature, sizeof(signature)) &&
          !memcmp(signature, "KCD2", sizeof(signature)));

    options.pack = decline_payload_pack;
    CHECK(mm_archive_write_payload(&writer, key, sizeof(payload.bytes), &options, write_payload, &payload) ==
          MM_CHUNK_OK);
    CHECK(mm_chunk_owner_locate(host.link.reader->storage, key.ctg, key.cno, &extent, &packed));
    CHECK(!packed && extent.length == sizeof(payload.bytes) &&
          !memcmp(((TestFile *)extent.file)->bytes + extent.offset, payload.bytes, extent.length));
    chunks = mm_chunk_owner_access(host.link.reader->storage);
    CHECK(mm_chunk_link_number(&chunks, parent, 1, 1, key.ctg, &number) == MM_CHUNK_OK && number == key.cno);
    mm_chunk_link_release(&host.link);
    check_construction_closed(&host);
}

static void archive_subfile_cases(void)
{
    const MMChunkRecordKey key = {0x53554246UL, 3};
    const MMU32 leaf = 0x4c454146UL;
    ConstructionHost source, target;
    MMChunkConstruction from = construction_setup(&source), to = construction_setup(&target);
    MMChunkOwnerRead *child, *parent;
    MMArchiveWriter writer;
    MMChunkAccess chunks;
    MMChunkEntry entry;
    MMBlockFile extent;
    ScriptPackAttempt pack = {NULL, 0, 0};
    unsigned char data[64], saved[88];
    MMU32 position;
    int packed, source_name = 41, target_name = 42;

    CHECK(mm_chunk_construct(&from, &source_name, 0, 1) == &source);
    CHECK(mm_chunk_construct(&to, &target_name, 0, 1) == &target);
    child = source.link.reader;
    parent = target.link.reader;
    memset(data, 'x', sizeof(data));
    writer = mm_chunk_owner_writer(child);
    CHECK(mm_chunk_put_bytes(&writer.edit, &source.blocks, leaf, 1, data, sizeof(data)) == MM_CHUNK_OK);
    CHECK(mm_chunk_reader_write_subfile(child, parent, key, NULL, NULL) == MM_CHUNK_OK);
    writer = mm_chunk_owner_writer(parent);
    CHECK(mm_chunk_read_stored(writer.payloads, parent, key.ctg, key.cno, saved, sizeof(saved)));
    CHECK(!memcmp(saved + 24, data, sizeof(data)));
    CHECK(mm_chunk_reader_write_subfile(parent, parent, key, NULL, NULL) == MM_CHUNK_BAD_FILE);

    target.storage.copy_fails = 1;
    CHECK(mm_chunk_reader_write_subfile(child, parent, key, NULL, NULL) == MM_CHUNK_IO);
    target.storage.copy_fails = 0;
    CHECK(mm_chunk_owner_locate(parent->storage, key.ctg, key.cno, &extent, &packed));
    CHECK(!packed && extent.length == sizeof(saved) &&
          !memcmp(((TestFile *)extent.file)->bytes + extent.offset, saved, sizeof(saved)));

    pack.storage = &target.storage;
    CHECK(mm_chunk_reader_write_subfile(child, parent, key, script_pack, &pack) == MM_CHUNK_OK && pack.calls == 1);
    CHECK(mm_chunk_owner_locate(parent->storage, key.ctg, key.cno, &extent, &packed));
    CHECK(packed && extent.length < sizeof(saved));
    chunks = mm_chunk_owner_access(parent->storage);
    CHECK(mm_chunk_find(&chunks, key.ctg, key.cno, &position) == MM_CHUNK_OK);
    CHECK(mm_chunk_at(&chunks, position, &entry) == MM_CHUNK_OK && (entry.flags & MM_CHUNK_FOREST));
    mm_chunk_link_release(&target.link);
    mm_chunk_link_release(&source.link);
    check_construction_closed(&target);
    check_construction_closed(&source);
}

static int reject_script_child(void *context, MMU32 parent, MMU32 position, const MMChunkChild *child)
{
    (void)context;
    (void)parent;
    (void)position;
    CHECK(child->type == 0x47535458UL && child->slot == 0);
    return 0;
}

static int next_script_token(void *context, MMScriptToken *token)
{
    const MMScriptToken **next = context;
    *token = **next;
    if (token->kind == ttNil)
        return 0;
    ++*next;
    return 1;
}

static void script_archive_cases(void)
{
    const MMU32 type = 0x474c4f50UL, literal_type = 0x47535458UL, keeper = 0x54455354UL;
    const unsigned char title[] = {3, 3, 4, 'n', 'a', 'm', 'e', 0};
    static const MMScriptToken code[] = {
        {ttString, 0, "literal", 7}, {ttName, 0, "Return", 6}, {ttEndChunk, 0, NULL, 0}, {ttNil, 0, NULL, 0}
    };
    static const MMScriptToken invalid[] = {
        {ttName, 0, "UnknownOpcode", 13}, {ttEndChunk, 0, NULL, 0}, {ttNil, 0, NULL, 0}
    };
    const MMScriptToken *next;
    MMScriptInput input = {NULL, next_script_token, MM_SCRIPT_KIDSPACE};
    const MMScriptCompileOptions options = {0x101d, 0x101d, 0, ttEndChunk, NULL, NULL};
    unsigned char literal[96], saved_title[32];
    ConstructionHost host;
    MMChunkConstruction construction = construction_setup(&host);
    ScriptPackAttempt attempt = {NULL, 0, 0};
    MMScriptHost script_host = {0};
    MMArchiveWriter writer, rejected;
    MMChunkOwnerRead *reader;
    MMChunkChild link;
    MMChunkAccess chunks;
    MMChunkEntry entry;
    MMBlockFile extent;
    MMCompiledScript *original, *replacement, *reopened;
    const void *text;
    MMU32 pos, length, old_child, new_child, i;
    int name = 41, packed, failure;

    CHECK(mm_chunk_construct(&construction, &name, 0, 1) == &host);
    reader = host.link.reader;
    writer = mm_chunk_owner_writer(reader);
    script_host.encoding = MM_TEXT_WINDOWS;
    script_host.unit_bytes = 1;
    original = mm_script_create(&script_host);
    replacement = mm_script_create(&script_host);
    CHECK(original && replacement);
    CHECK(mm_script_add_word(original, 17) && mm_script_add_literal(original, "old", 3, NULL));
    CHECK(mm_script_save_archive(original, &writer, type, 9, NULL, NULL) == MM_CHUNK_OK);
    CHECK(mm_chunk_owner_title_write(reader, type, 9, title, sizeof(title)));
    chunks = mm_chunk_owner_access(reader->storage);
    CHECK(chunks.count == 2);
    CHECK(mm_chunk_link_number(&chunks, type, 9, 0, literal_type, &old_child) == MM_CHUNK_OK);

    CHECK(mm_chunk_put_bytes(&writer.edit, &host.blocks, keeper, 1, NULL, 0) == MM_CHUNK_OK);
    link.type = type;
    link.number = 9;
    link.slot = 7;
    CHECK(mm_chunk_adopt(&writer.edit, keeper, 1, &link, 1) == MM_CHUNK_OK);
    link.type = literal_type;
    link.number = old_child;
    link.slot = 8;
    CHECK(mm_chunk_adopt(&writer.edit, keeper, 1, &link, 1) == MM_CHUNK_OK);

    memset(literal, 'x', sizeof(literal));
    for (i = 0; i < 24; ++i)
        CHECK(mm_script_add_word(replacement, 87));
    CHECK(mm_script_add_literal(replacement, literal, sizeof(literal), NULL));
    attempt.storage = &host.storage;
    rejected = writer;
    rejected.edit.insert_child = reject_script_child;
    for (failure = 1; failure <= 4; ++failure)
    {
        attempt.calls = 0;
        attempt.fail_write = failure == 4 ? 2 : failure;
        CHECK(mm_script_save_archive(replacement, failure == 3 ? &rejected : &writer, type,
                                     failure == 4 ? 99 : 9, script_pack, &attempt) ==
              (failure == 3 ? MM_CHUNK_MEMORY : MM_CHUNK_IO));
        host.storage.copy_fails = 0;
        chunks = mm_chunk_owner_access(reader->storage);
        CHECK(chunks.count == 3 && mm_chunk_link_number(&chunks, type, 9, 0, literal_type, &new_child) == MM_CHUNK_OK &&
              new_child == old_child);
        reopened = mm_script_resource_archive(&chunks, &reader->payloads, reader, type, 9, &script_host);
        CHECK(reopened && mm_script_word_count(reopened) == 1 && mm_script_word(reopened, 0) == 17);
        mm_script_release(reopened);
    }

    attempt.calls = attempt.fail_write = 0;
    CHECK(mm_script_save_archive(replacement, &writer, type, 9, script_pack, &attempt) == MM_CHUNK_OK);
    CHECK(attempt.calls == 2);
    chunks = mm_chunk_owner_access(reader->storage);
    CHECK(chunks.count == 4 && mm_chunk_find(&chunks, type, 9, &pos) == MM_CHUNK_OK &&
          mm_chunk_at(&chunks, pos, &entry) == MM_CHUNK_OK &&
          entry.parent_count == 1 && !(entry.flags & MM_CHUNK_LONER) && (entry.flags & MM_CHUNK_PACKED));
    CHECK(mm_chunk_owner_title_read(reader, type, 9, saved_title, sizeof(saved_title), &length) &&
          length == sizeof(title) && !memcmp(saved_title, title, length));
    CHECK(mm_chunk_link_number(&chunks, keeper, 1, 7, type, &pos) == MM_CHUNK_OK && pos == 9);
    CHECK(mm_chunk_link_number(&chunks, keeper, 1, 8, literal_type, &pos) == MM_CHUNK_OK && pos == old_child);
    CHECK(mm_chunk_link_number(&chunks, type, 9, 0, literal_type, &new_child) == MM_CHUNK_OK &&
          new_child != old_child && mm_chunk_owner_locate(reader->storage, literal_type, new_child, &extent, &packed) &&
          packed);
    reopened = mm_script_resource_archive(&chunks, &reader->payloads, reader, type, 9, &script_host);
    CHECK(reopened && mm_script_word_count(reopened) == 24 && mm_script_word(reopened, 23) == 87);
    CHECK(mm_script_literal(reopened, 0, &text, &length) && length == sizeof(literal) &&
          !memcmp(text, literal, length));
    mm_script_release(reopened);

    reopened = mm_script_create(&script_host);
    CHECK(reopened && mm_script_add_word(reopened, 3));
    CHECK(mm_script_save_archive(reopened, &writer, type, 9, NULL, NULL) == MM_CHUNK_OK);
    chunks = mm_chunk_owner_access(reader->storage);
    CHECK(chunks.count == 3 && mm_chunk_find(&chunks, literal_type, new_child, &pos) == MM_CHUNK_NOT_FOUND);
    CHECK(mm_chunk_find(&chunks, literal_type, old_child, &pos) == MM_CHUNK_OK &&
          mm_chunk_link_number(&chunks, type, 9, 0, literal_type, &pos) == MM_CHUNK_NOT_FOUND);
    mm_script_release(reopened);

    input.context = &next;
    next = invalid;
    CHECK(mm_script_compile_archive(&script_host, &input, &options, &writer, type, 9, NULL, NULL) ==
          MM_SCRIPT_ARCHIVE_COMPILE_FAILED && next == invalid + 2);
    next = code;
    CHECK(mm_script_compile_archive(&script_host, &input, &options, &rejected, type, 9, NULL, NULL) ==
          MM_SCRIPT_ARCHIVE_SAVE_FAILED && next == code + 3);
    chunks = mm_chunk_owner_access(reader->storage);
    reopened = mm_script_resource_archive(&chunks, &reader->payloads, reader, type, 9, &script_host);
    CHECK(chunks.count == 3 && reopened && mm_script_word_count(reopened) == 1 && mm_script_word(reopened, 0) == 3);
    mm_script_release(reopened);
    next = code;
    CHECK(mm_script_compile_archive(&script_host, &input, &options, &writer, type, 9, NULL, NULL) ==
          MM_SCRIPT_ARCHIVE_SAVED && next == code + 3);
    chunks = mm_chunk_owner_access(reader->storage);
    reopened = mm_script_resource_archive(&chunks, &reader->payloads, reader, type, 9, &script_host);
    CHECK(reopened && mm_script_word(reopened, 0) == 0x101d101dUL &&
          mm_script_literal(reopened, 0, &text, &length) && length == 7 && !memcmp(text, "literal", 7));
    mm_script_release(reopened);
    mm_script_release(replacement);
    mm_script_release(original);
    mm_chunk_link_release(&host.link);
    check_construction_closed(&host);
}

static size_t convert_text(void *context, const void *bytes, size_t count, int encoding, void *out, size_t capacity)
{
    (void)context;
    if (encoding != MM_TEXT_WINDOWS || count > capacity)
        return 0;
    memcpy(out, bytes, count);
    return count;
}
typedef struct NamedFiles
{
    TestFile *file;
    MMFileOwner owner;
    MMReference references;
    MMRegisteredFile registration;
    int opens, name_matches, legacy_validations, fail_open;
} NamedFiles;

static int equal_named_files(void *context, void *a, void *b)
{
    ++((NamedFiles *)context)->name_matches;
    return a == b;
}

static void *open_named_file(void *context, int create, MMU32 flags)
{
    NamedFiles *files = context;
    CHECK(!create && flags == MM_FILE_DENY_WRITE);
    ++files->opens;
    return files->fail_open ? NULL : files->file;
}

static MMFileOwnerHost named_file_host(void *context)
{
    MMFileOwnerHost host = {0};
    host.context = context;
    host.open = open_named_file;
    return host;
}

static void validate_legacy_archive(void *archive)
{
    ++((NamedFiles *)archive)->legacy_validations;
}

static void private_archive_cases(void)
{
    const MMPrivateArchiveProfile profile = {1, MM_TEXT_WINDOWS, MM_TEXT_UTF16_LE, 0, 1, NULL, convert_text};
    StorageHost host = {0};
    MMBlockFileServices blocks, registered_blocks;
    MMChunkContext registry = {0};
    MMChunkContext legacy_registry = {0};
    MMChunkLink legacy_link;
    MMChunkOwner legacy_owner = {0};
    MMChunkOwnerStorage legacy_storage = {0};
    MMChunkOwnerRead legacy_reader = {0};
    MMReference legacy_ref = {0};
    MMChunkTitleIO titles = {0};
    MMMovieTitle title;
    MMChunkOwnerFileIO io = storage_io(&host);
    MMFileRegistry file_registry;
    MMFileOpsHost file_ops = {0};
    MMRegisteredBlockFiles registration_view = {0};
    MMNamedArchiveServices files = {0};
    MMNamedArchiveCacheServices working = {0};
    MMSharedArchiveCacheServices shared = {0};
    NamedFiles name = {0};
    MMPrivateArchive *archive, *alias;
    MMResourceCache *shared_cache, *cache, *sibling;
    MMChunkOwnerRead *borrowed = NULL;
    MMOwnedBlock payload;
    MMBlockIO block;
    MMMovieArchiveEditor editor, cached;
    MMMovieArchiveFile binding;
    MMRichTextArchive rich;
    MMTextLocation text, cache_text;
    MMRichTextStream stream;
    MMMovieSessionGraph graph;
    MMChunkAccess access;
    MMChunkEntry entry;
    MMArchiveWriter writer;
    MMChunkOwner *owner;
    MMChunkHeader header;
    MMReadStream wire;
    MMU32 number;
    char value[4];
    unsigned char magic, valid_bytes[sizeof(host.main.bytes)], invalid_graph[sizeof(host.main.bytes)];
    int live;

    io.trace = NULL;
    files.registry = &registry;
    files.io = &io;
    files.blocks = &blocks;
    files.profile = &profile;
    working.archives = &files;
    shared.working = &working;
    shared.legacy_registry = &legacy_registry;
    shared.legacy_files = &blocks;
    shared.validate_legacy = validate_legacy_archive;
    name.file = &host.main;
    mm_file_registry_init(&file_registry, NULL, NULL, NULL);
    mm_registered_file_init(&name.registration, name.file, &name, &name.owner, &name.references, &name,
                            named_file_host);
    host.main.registered = &name.registration;
    mm_file_registry_attach(&file_registry, &name.registration);
    file_ops.registry = &file_registry;
    file_ops.context = &name;
    file_ops.equal_names = equal_named_files;
    file_ops.retain = retain_block;
    blocks = named_storage_blocks(&host, &file_ops);
    registration_view.ops = &file_ops;
    registered_blocks = mm_registered_block_files(&registration_view);
    CHECK(mm_registered_block_file_peer(&registered_blocks, &host.registered, &name.registration) == name.file);
    CHECK(mm_registered_block_file_peer(&host.registered, &registered_blocks, name.file) == &name.registration);
    name.registration.object = &name.registration;
    CHECK(!mm_registered_block_file_peer(&registered_blocks, &host.registered, &name.registration));
    name.registration.object = name.file;
    legacy_storage.owner = &legacy_owner;
    legacy_storage.block_files = &blocks;
    legacy_reader.storage = &legacy_storage;
    mm_chunk_link_init(&legacy_link, &name, &legacy_reader, &legacy_ref, NULL);
    legacy_owner.files.main_file = name.file;
    archive = mm_private_archive_open_registered(&registry, &host.main, MM_PRIVATE_ARCHIVE_CREATE, &io, &blocks,
                                                  &profile);
    CHECK(archive != NULL && mm_private_archive_find(&registry, &host.main) == archive);
    editor = mm_private_archive_editor(archive);
    graph = mm_movie_owner_graph(mm_private_archive_reader(archive));
    mm_private_archive_retain(archive);
    mm_private_archive_close(archive);
    CHECK(editor.add(editor.context, 1, 0, &number, NULL) && number == 0);
    CHECK(editor.put(editor.context, 1, number, "test", sizeof(value)));
    cache = mm_private_archive_cache_create(archive, 0, NULL, NULL, NULL);
    CHECK(cache && mm_resource_cache_reader(cache) == mm_private_archive_reader(archive));
    titles.encoding = MM_TEXT_WINDOWS;
    titles.swapped_unicode_encoding = MM_TEXT_UTF16_LE;
    titles = mm_resource_cache_title_io(titles);
    CHECK(mm_movie_title_init(&title, 1) && mm_movie_title_set(&title, "Title", 5));
    CHECK(mm_chunk_title_write(&title, cache, 1, number, &titles));
    mm_resource_cache_release(cache);
    graph.access(graph.context, &access);
    CHECK(access.count == 1 && mm_chunk_at(&access, 0, &entry) == MM_CHUNK_OK);
    CHECK(graph.read(graph.context, NULL, 0, &entry, value, sizeof(value)) == MM_MOVIE_OK);
    CHECK(!memcmp(value, "test", sizeof(value)) && host.main.releases == host.main.retains);
    retain_block(NULL, &host.main);
    CHECK(!mm_private_archive_open_registered(&registry, &host.main, MM_PRIVATE_ARCHIVE_CREATE, &io, &blocks,
                                              &profile));
    CHECK(host.main.releases == host.main.retains && mm_private_archive_find(&registry, &host.main) == archive);
    retain_block(NULL, &host.main);
    alias = mm_private_archive_open_registered(&registry, &host.main, MM_PRIVATE_ARCHIVE_WORKING, &io, &blocks,
                                                &profile);
    CHECK(alias == archive && !mm_private_archive_reader(alias)->storage->owner->add_to_extra);
    mm_private_archive_close(alias);
    alias = mm_private_archive_open_named(&files, &name, 0);
    CHECK(alias == archive && !name.opens);
    mm_private_archive_close(alias);
    cache = mm_private_archive_open_named_cache(&working, &name, 0, 128);
    CHECK(cache && cache->budget == 128 && mm_resource_cache_reader(cache) == mm_private_archive_reader(archive) &&
          !name.opens);
    mm_resource_cache_release(cache);
    CHECK(mm_private_archive_save(archive, 0));
    memcpy(valid_bytes, host.main.bytes, host.main.length);
    writer = mm_private_archive_writer(archive);
    CHECK(writer.edit.entry(writer.edit.context, 0, &entry) && !entry.parent_count);
    entry.parent_count = 1;
    writer.edit.store(writer.edit.context, 0, &entry, 0);
    CHECK(mm_private_archive_save(archive, 0));
    memcpy(invalid_graph, host.main.bytes, host.main.length);
    memcpy(host.main.bytes, valid_bytes, host.main.length);
    entry.parent_count = 0;
    writer.edit.store(writer.edit.context, 0, &entry, 0);
    mm_private_archive_close(archive);
    CHECK(host.main.releases == host.main.retains + 1 && !mm_private_archive_find(&registry, &host.main));

    name.name_matches = 0;
    CHECK(!mm_shared_archive_cache_open(&shared, &name, 0, 0, &live, &borrowed) && !live && !borrowed && !name.opens &&
          name.name_matches == 1);
    CHECK(mm_chunk_context_attach(&legacy_registry, &legacy_link) == MM_CHUNK_OK);
    host.main.flags_fail = 1;
    CHECK(!mm_shared_archive_cache_open(&shared, &name, 1, 0, &live, &borrowed) && live && !borrowed && !name.opens &&
          name.legacy_validations == 1 && name.name_matches == 2 && !legacy_owner.add_to_extra);
    CHECK(mm_chunk_context_detach(&legacy_link) == MM_CHUNK_OK);
    name.fail_open = 1;
    host.main.flags_fail = 1;
    CHECK(!mm_shared_archive_cache_open(&shared, &name, 0, 0, &live, &borrowed) && live && !borrowed &&
          name.opens == 1);
    mm_file_owner_init(&name.owner, 0);
    host.main.flags_fail = 0;
    name.fail_open = 1;
    name.owner.flags = MM_FILE_DENY_READ;
    CHECK(!mm_shared_archive_cache_open(&shared, &name, 0, 0, &live, &borrowed) && live && !borrowed &&
          name.opens == 2);
    mm_file_owner_init(&name.owner, 0);
    name.fail_open = 0;
    shared_cache = mm_shared_archive_cache_open(&shared, &name, 1, 0, &live, &borrowed);
    CHECK(shared_cache && live && borrowed && name.opens == 3);
    archive = mm_private_archive_open_named(&files, &name, 0);
    CHECK(archive && borrowed == mm_private_archive_reader(archive) && name.opens == 3);
    mm_resource_cache_release(shared_cache);
    CHECK(mm_chunk_context_attach(&legacy_registry, &legacy_link) == MM_CHUNK_OK);
    shared_cache = mm_shared_archive_cache_open(&shared, &name, 0, 0, &live, &borrowed);
    CHECK(shared_cache && live && borrowed == mm_private_archive_reader(archive) && name.opens == 3 &&
          name.legacy_validations == 1);
    CHECK(mm_chunk_context_detach(&legacy_link) == MM_CHUNK_OK);
    CHECK(archive && mm_private_archive_reader(archive)->storage->owner->add_to_extra);
    cache = shared_cache;
    sibling = mm_resource_cache_typed_sibling(cache, 0);
    CHECK(sibling && mm_resource_cache_reader(sibling) == borrowed);
    CHECK(mm_resource_cache_contains(sibling, 1, number, 0) && mm_resource_cache_chunks(sibling).count == 1);
    mm_chunk_title_read(&title, sibling, 1, number, &titles);
    CHECK(title.count == 5 && !memcmp(mm_movie_title_text(&title), "Title", 5));
    editor = mm_private_archive_editor(archive);
    CHECK(editor.put(editor.context, 1, number, "edit", sizeof(value)));
    CHECK(mm_private_archive_reader(archive)->storage->owner->files.extra_file == &host.extra);
    CHECK(mm_owned_block_init(&payload, sibling->services.handles, &blocks) == MM_DATA_OK);
    CHECK(mm_resource_cache_read_block(sibling, 1, number, &payload) == MM_CHUNK_OK && payload.file == &host.extra);
    CHECK(mm_owned_block_io(&payload, &block) == MM_DATA_OK);
    CHECK(mm_block_read(&block, 0, value, sizeof(value), 0) == MM_DATA_OK && !memcmp(value, "edit", sizeof(value)));
    memcpy(value, host.main.bytes + MM_CHUNK_PREFIX_BYTES, sizeof(value));
    CHECK(!memcmp(value, "test", sizeof(value)));
    graph = mm_movie_owner_graph(mm_private_archive_reader(archive));
    name.owner.flags = MM_FILE_WRITE;
    CHECK(mm_private_archive_reopen(archive) == MM_CHUNK_BAD_FILE);
    mm_resource_cache_reopen(cache);
    CHECK(mm_private_archive_reader(archive)->storage->owner->files.extra_file == &host.extra);
    name.owner.flags = 0;
    host.main.flags_fail = 1;
    CHECK(mm_private_archive_reopen(archive) == MM_CHUNK_BAD_FILE);
    CHECK(mm_private_archive_reader(archive)->storage->owner->files.extra_file == &host.extra);
    host.main.flags_fail = 0;
    host.block_read_fails = 1;
    CHECK(mm_private_archive_reopen(archive) == MM_CHUNK_IO);
    CHECK(mm_private_archive_reader(archive)->storage->owner->files.extra_file == &host.extra);
    host.block_read_fails = 0;
    magic = host.main.bytes[0];
    host.main.bytes[0] ^= 0xff;
    CHECK(mm_private_archive_reopen(archive) == MM_CHUNK_IO);
    CHECK(mm_private_archive_reader(archive)->storage->owner->files.extra_file == &host.extra);
    graph.access(graph.context, &access);
    CHECK(access.count == 1 && mm_chunk_at(&access, 0, &entry) == MM_CHUNK_OK);
    CHECK(graph.read(graph.context, NULL, 0, &entry, value, sizeof(value)) == MM_MOVIE_OK);
    CHECK(!memcmp(value, "edit", sizeof(value)));
    host.main.bytes[0] = magic;
    memcpy(host.main.bytes, invalid_graph, host.main.length);
    wire = file_stream(&host.main);
    CHECK(mm_chunk_read_header(&wire, &header) == MM_CHUNK_OK);
    owner = borrowed->storage->owner;
    owner->map_offset = header.map_offset + 1;
    owner->map_bytes = header.map_bytes + 1;
    CHECK(mm_private_archive_reopen(archive) == MM_CHUNK_IO);
    CHECK(owner->map_offset == header.map_offset + 1 && owner->map_bytes == header.map_bytes + 1);
    borrowed->index.restore_map_on_failure = 0;
    CHECK(mm_chunk_reader_reopen(borrowed) == MM_CHUNK_IO);
    CHECK(owner->map_offset == header.map_offset && owner->map_bytes == header.map_bytes);
    borrowed->index.restore_map_on_failure = 1;
    CHECK(owner->files.extra_file == &host.extra);
    memcpy(host.main.bytes, valid_bytes, host.main.length);
    mm_resource_cache_reopen(cache);
    CHECK(!mm_private_archive_reader(archive)->storage->owner->files.extra_file &&
          mm_private_archive_find(&registry, &host.main) == archive);
    CHECK(mm_resource_cache_writer(sibling).names.context == borrowed->storage->owner->files.index);
    CHECK(mm_resource_cache_read_block(sibling, 1, number, &payload) == MM_CHUNK_OK && payload.file == &host.main);
    CHECK(mm_owned_block_clear(&payload) == MM_DATA_OK);
    graph.access(graph.context, &access);
    CHECK(access.count == 1 && mm_chunk_at(&access, 0, &entry) == MM_CHUNK_OK);
    CHECK(graph.read(graph.context, NULL, 0, &entry, value, sizeof(value)) == MM_MOVIE_OK);
    CHECK(!memcmp(value, "test", sizeof(value)));
    CHECK(mm_movie_title_set(&title, NULL, 0) && mm_chunk_title_write(&title, cache, 1, number, &titles));
    CHECK(mm_movie_title_set(&title, "Title", 5));
    mm_chunk_title_read(&title, sibling, 1, number, &titles);
    CHECK(!title.count);
    rich = mm_private_archive_rich_text(archive, &editor);
    CHECK(!rich.location(&rich, 0, &text));
    CHECK(editor.add(editor.context, MM_TEXT_BYTES, 0, &number, NULL));
    CHECK(editor.put(editor.context, MM_TEXT_BYTES, number, "text", sizeof(value)));
    CHECK(mm_chunk_set_flag(&editor.edit, MM_TEXT_BYTES, number, MM_CHUNK_PACKED, 1) == MM_CHUNK_OK);
    CHECK(rich.location(&rich, number, &text) && text.file == &host.extra && text.bytes == sizeof(value));
    CHECK(mm_movie_archive_cache_init(&binding, sibling, &titles));
    cached = mm_movie_archive_file_editor(&binding, profile.unit, NULL);
    rich = mm_rich_text_file_archive(&cached, NULL, profile.swapped_unicode_encoding);
    CHECK(rich.location(&rich, number, &cache_text) && cache_text.file == text.file &&
          cache_text.offset == text.offset && cache_text.bytes == text.bytes);
    mm_rich_text_archive_stream(&stream, &rich, &cache_text);
    CHECK(mm_read_exact(&stream.stream, 1, value, 2) && !memcmp(value, "ex", 2));
    CHECK(!rich.read_at(&rich, &text, 3, value, 2) && !memcmp(value, "ex", 2));
    CHECK(rich.read_at(&rich, &text, sizeof(value), NULL, 0));
    mm_movie_archive_file_clear(&binding);
    mm_resource_cache_release(cache);
    mm_private_archive_close(archive);
    CHECK(mm_private_archive_find(&registry, &host.main) != NULL);
    mm_resource_cache_release(sibling);
    CHECK(host.main.releases == host.main.retains + 1 && !mm_private_archive_find(&registry, &host.main));
    mm_file_registry_detach(&file_registry, &name.registration);
}

static void private_forest_cases(void)
{
    const MMPrivateArchiveProfile profile = {1, MM_TEXT_WINDOWS, MM_TEXT_UTF16_LE, 0, 1, NULL, convert_text};
    StorageHost host = {0};
    MMChunkOwnerFileIO io = storage_io(&host);
    const MMBlockFileServices blocks = storage_blocks(&host);
    MMBlockFile extent;
    MMPrivateArchive *archive;
    MMChunkOwnerRead *reader;
    MMChunkAccess chunks;
    MMBlockFile payload;
    MMU32 number = 0;
    int packed;
    const MMU32 root = 0x524f4f54UL, leaf = 0x4c454146UL;
    io.trace = NULL;
    extent.file = &host.main;
    extent.offset = 7;
    extent.length = sizeof(forest_data);
    host.main.length = extent.offset + extent.length;
    memcpy(host.main.bytes + extent.offset, forest_data, sizeof(forest_data));
    archive = mm_private_archive_open_forest(&extent, &io, &blocks, &profile);
    CHECK(archive && !host.main.releases && !mm_private_archive_save(archive, 0));
    reader = mm_private_archive_reader(archive);
    chunks = mm_chunk_owner_access(reader->storage);
    CHECK(chunks.count == 2 && mm_chunk_link_number(&chunks, root, 0, 7, leaf, &number) == MM_CHUNK_OK);
    CHECK(mm_chunk_owner_locate(reader->storage, leaf, number, &payload, &packed));
    CHECK(payload.file == &host.main && payload.length == 4 && !packed &&
          !memcmp(host.main.bytes + payload.offset, "data", 4));
    mm_private_archive_close(archive);
    CHECK(host.main.releases == 1);
    retain_block(NULL, &host.main);
    --extent.length;
    CHECK(!mm_private_archive_open_forest(&extent, &io, &blocks, &profile) && host.main.releases == 2);
    retain_block(NULL, &host.main);
    CHECK(!mm_private_archive_open_forest(&extent, NULL, &blocks, &profile) && host.main.releases == 3);
}

int main(void)
{
    reopen_cases();
    policy_cases();
    error_cases();
    storage_cases(0);
    storage_cases(1);
    persistence_cases(0);
    persistence_cases(1);
    reader_cases();
    archive_construction_cases();
    attached_cache_lifetime();
    packed_forest_cases();
    archive_payload_cases();
    archive_subfile_cases();
    script_archive_cases();
    private_archive_cases();
    private_forest_cases();
    puts("chunk owner C89 checks passed");
    return 0;
}
