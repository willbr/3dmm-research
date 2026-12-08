/* Container ownership converted from Kauai chunk.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "chunk_owner_file.h"
#include "mm/file_ops.h"
#include <stdlib.h>
#include <string.h>
int mm_chunk_owner_init(MMChunkOwner *o, const MMStorageAllocator *allocator, int expanded)
{
    if (!o)
        return MM_CHUNK_BAD_FILE;
    memset(o, 0, sizeof(*o));
    o->expanded_runtime = expanded != 0;
    return expanded ? MM_CHUNK_OK : mm_chunk_runtime_init(&o->runtime, allocator);
}
int mm_chunk_owner_dispose(MMChunkOwner *o, const MMChunkDisposal *services)
{
    if (!o)
        return MM_CHUNK_BAD_FILE;
    return mm_chunk_dispose(&o->files, o->expanded_runtime ? NULL : &o->runtime, services);
}
int mm_chunk_owner_reopen(MMChunkOwner *o, const MMChunkReopenServices *services)
{
    if (!o)
        return MM_CHUNK_BAD_FILE;
    return mm_chunk_reopen(&o->files, o->expanded_runtime ? NULL : &o->runtime, services);
}
int mm_chunk_owner_options(MMChunkOwner *o, const MMChunkOptionServices *s, MMU32 flags,
                                 MMU32 mask)
{
    MMChunkOptions options;
    int result;
    if (!o)
        return MM_CHUNK_BAD_FILE;
    options.marked = o->marked;
    options.add_to_extra = o->add_to_extra;
    options.read_from_extra = o->read_from_extra;
    options.free_map_unread = o->files.free_map_unread;
    options.invalid_main = o->files.invalid_main;
    result = mm_chunk_options_set(&options, s, flags, mask);
    if (result == MM_CHUNK_OK)
    {
        o->marked = options.marked;
        o->add_to_extra = options.add_to_extra;
        o->read_from_extra = options.read_from_extra;
        o->files.free_map_unread = options.free_map_unread;
    }
    return result;
}
typedef struct ChunkFileOptions
{
    MMChunkOwnerStorage *storage;
    const MMRegisteredFile *registered;
} ChunkFileOptions;

static MMU32 option_file_flags(void *context)
{
    const ChunkFileOptions *options = context;
    return options->registered->owner->flags;
}

static int set_option_file_flags(void *context, MMU32 flags, MMU32 mask)
{
    const ChunkFileOptions *options = context;
    return mm_registered_file_set_flags(options->registered, flags, mask);
}

static void read_option_free_map(void *context)
{
    mm_chunk_owner_read_free_map(((ChunkFileOptions *)context)->storage);
}

static MMRegisteredFile *registered_file(const MMChunkOwnerFileIO *io, void *file)
{
    return file && io->registration ? io->registration(file) : NULL;
}

static MMU32 archive_file_size(const MMChunkOwnerFileIO *io, void *file)
{
    const MMRegisteredFile *registered;
    if (io->size)
        return io->size(file);
    registered = registered_file(io, file);
    return registered ? mm_registered_file_size(registered) : 0xffffffffUL;
}

MMReadStream mm_chunk_owner_file_stream(const MMChunkOwnerStorage *storage, void *file, MMBlockFileView *view)
{
    MMReadStream stream = {0};
    if (file && storage->block_files && storage->block_files->read)
    {
        view->files = storage->block_files;
        view->extent.file = file;
        view->extent.offset = 0;
        view->extent.length = archive_file_size(&storage->io, file);
        mm_block_file_reader(view, &stream);
    }
    return stream;
}

int mm_chunk_owner_file_resize(const MMChunkOwnerFileIO *io, void *file, MMU32 bytes)
{
    const MMRegisteredFile *registered;
    if (io->resize)
        return io->resize(file, bytes);
    registered = registered_file(io, file);
    return registered && mm_registered_file_resize(registered, bytes);
}

int mm_chunk_owner_file_copy(const MMChunkOwnerStorage *source, void *input, MMU32 source_offset,
                             const MMChunkOwnerStorage *destination, void *output, MMU32 destination_offset,
                             MMU32 bytes)
{
    MMBlockFileView from, to;
    from.files = source->block_files;
    from.extent.file = input;
    from.extent.offset = source_offset;
    from.extent.length = bytes;
    to.files = destination->block_files;
    to.extent.file = output;
    to.extent.offset = destination_offset;
    to.extent.length = bytes;
    return mm_block_file_copy(&from, &to, source->io.copy_allocator) == MM_DATA_OK;
}

MMRegisteredFile *mm_chunk_owner_main_registration(const MMChunkOwnerStorage *storage)
{
    return registered_file(&storage->io, storage->owner->files.main_file);
}

int mm_chunk_owner_registered_options(MMChunkOwnerStorage *storage, const MMRegisteredFile *file,
                                      MMU32 flags, MMU32 mask)
{
    ChunkFileOptions options;
    MMChunkOptionServices services = {NULL, option_file_flags, set_option_file_flags, read_option_free_map};
    if (!file || file->object != storage->owner->files.main_file)
        return MM_CHUNK_BAD_FILE;
    options.storage = storage;
    options.registered = file;
    services.context = &options;
    return mm_chunk_owner_options(storage->owner, &services, flags, mask);
}

MMChunkSaveState mm_chunk_owner_save_state(const MMChunkOwner *o)
{
    MMChunkSaveState state;
    state.main_file = o->files.main_file;
    state.extra_file = o->files.extra_file;
    state.main_map = o->files.main_map;
    state.extra_map = o->files.extra_map;
    state.main_end = o->files.main_end;
    state.extra_end = o->files.extra_end;
    state.invalid_main = o->files.invalid_main;
    state.add_to_extra = o->add_to_extra;
    state.free_map_unread = o->files.free_map_unread;
    return state;
}
void mm_chunk_owner_publish_save(MMChunkOwner *o, const MMChunkSaveState *s)
{
    o->files.main_file = s->main_file;
    o->files.extra_file = s->extra_file;
    o->files.main_map = (MMChunkFreeMap *)s->main_map;
    o->files.extra_map = (MMChunkFreeMap *)s->extra_map;
    o->files.main_end = s->main_end;
    o->files.extra_end = s->extra_end;
    o->files.invalid_main = s->invalid_main != 0;
    o->files.free_map_unread = s->free_map_unread != 0;
    o->add_to_extra = s->add_to_extra != 0;
}
MMChunkStoragePolicy mm_chunk_owner_storage_policy(const MMChunkOwner *o, MMU32 max_bytes)
{
    MMChunkStoragePolicy policy;
    policy.max_bytes = max_bytes;
    policy.add_to_extra = o->add_to_extra;
    policy.read_from_extra = o->read_from_extra;
    policy.free_map_unread = o->files.free_map_unread;
    return policy;
}

static MMChunkTable *owner_table(void *context)
{
    const MMChunkOwnerStorage *storage = context;
    return storage->owner->files.index;
}

int mm_chunk_owner_read_index(MMChunkOwnerStorage *storage, const MMStorageAllocator *table_allocator,
                             int trash_unused, MMU32 max_name_bytes, MMChunkLegacyName legacy_name,
                             void *name_context)
{
    MMChunkOwner *owner = storage->owner;
    MMChunkReopenState *files = &owner->files;
    MMBlockFileView view;
    MMReadStream stream;
    MMChunkPolicy policy = {0};
    MMChunkIndex *index;
    MMChunkTable *table;
    const MMChunkHeader *header;
    const unsigned short order = 1;
    int status;
    if (!files->main_file || files->invalid_main || files->index || files->main_map ||
        files->extra_file || files->extra_map)
        return MM_CHUNK_BAD_FILE;
    stream = mm_chunk_owner_file_stream(storage, files->main_file, &view);
    policy.expanded_runtime = owner->expanded_runtime;
    policy.native_big_endian = *(const unsigned char *)&order == 0;
    policy.max_name_bytes = max_name_bytes;
    status = mm_chunk_index_open(&stream, &policy, &index);
    if (status != MM_CHUNK_OK)
        return status;
    status = mm_chunk_table_load(index, owner->expanded_runtime ? sizeof(MMChunkRecordBig) : sizeof(MMChunkRecordSmall),
                                 trash_unused, table_allocator, storage->allocator, legacy_name, name_context, &table);
    if (status == MM_CHUNK_OK)
    {
        header = mm_chunk_index_header(index);
        files->index = table;
        files->main_end = header->index_offset;
        files->free_map_unread = header->map_bytes > 0;
        owner->map_offset = header->map_offset;
        owner->map_bytes = header->map_bytes;
    }
    mm_chunk_index_close(index);
    return status;
}

static void owner_issue(void *context, int kind)
{
    const MMChunkOwnerStorage *storage = context;
    if (storage->io.issue)
        storage->io.issue(storage->io.context, kind);
}

int mm_chunk_owner_read_free_map(MMChunkOwnerStorage *storage)
{
    MMChunkOwner *owner = storage->owner;
    MMChunkReopenState *files = &owner->files;
    MMBlockFileView view;
    MMReadStream stream;
    int existed, status;
    if (!files->free_map_unread)
        return MM_CHUNK_OK;
    existed = files->main_map != NULL;
    stream = mm_chunk_owner_file_stream(storage, files->main_file, &view);
    status = mm_free_map_load(&files->main_map, &files->free_map_unread, &stream,
                              owner->map_offset, owner->map_bytes, storage->allocator);
    if (existed)
        owner_issue(storage, MM_CHUNK_OWNER_MAP_PRESENT);
    return status;
}

typedef struct OwnerHeap
{
    MMChunkOwnerStorage *storage;
    void *file;
    MMChunkFreeMap **map;
    MMU32 *end;
} OwnerHeap;

static MMU32 heap_count(void *context)
{
    const OwnerHeap *heap = context;
    return *heap->map ? (*heap->map)->count : 0;
}

static void heap_get(void *context, MMU32 position, MMChunkFreeRange *range)
{
    const OwnerHeap *heap = context;
    mm_free_map_get(*heap->map, position, range);
}

static void heap_put(void *context, MMU32 position, const MMChunkFreeRange *range)
{
    const OwnerHeap *heap = context;
    mm_free_map_put(*heap->map, position, range);
}

static void heap_erase(void *context, MMU32 position)
{
    const OwnerHeap *heap = context;
    mm_free_map_erase(*heap->map, position);
}

static int heap_insert(void *context, MMU32 position, const MMChunkFreeRange *range)
{
    const OwnerHeap *heap = context;
    return mm_free_map_insert(*heap->map, position, range) == MM_CHUNK_OK;
}

static int heap_ensure(void *context)
{
    const OwnerHeap *heap = context;
    return *heap->map || mm_free_map_create(heap->storage->allocator, 1, heap->map) == MM_CHUNK_OK;
}

static MMU32 heap_end(void *context)
{
    const OwnerHeap *heap = context;
    return archive_file_size(&heap->storage->io, heap->file);
}

static int heap_resize(void *context, MMU32 bytes)
{
    const OwnerHeap *heap = context;
    return mm_chunk_owner_file_resize(&heap->storage->io, heap->file, bytes);
}

static MMChunkHeap owner_heap(OwnerHeap *heap, MMChunkOwnerStorage *storage, int extra)
{
    MMChunkReopenState *files = &storage->owner->files;
    MMChunkHeap binding = {NULL, heap_count, heap_get, heap_put, heap_erase,
                          heap_insert, heap_ensure, heap_end, heap_resize};
    heap->storage = storage;
    heap->file = extra ? files->extra_file : files->main_file;
    heap->map = extra ? &files->extra_map : &files->main_map;
    heap->end = extra ? &files->extra_end : &files->main_end;
    binding.context = heap;
    return binding;
}

static void *owner_file(void *context, int extra)
{
    const MMChunkOwnerStorage *storage = context;
    return extra ? storage->owner->files.extra_file : storage->owner->files.main_file;
}

static int owner_create_extra(void *context)
{
    MMChunkOwnerStorage *storage = context;
    MMChunkReopenState *files = &storage->owner->files;
    const MMBlockFileServices *blocks = storage->block_files;
    void *file = blocks && blocks->create_temp ? blocks->create_temp(blocks->context) : NULL;
    if (!file)
        return 0;
    files->extra_end = 0;
    files->extra_file = file;
    return 1;
}

static int owner_reserve(void *context, int extra, MMU32 bytes, MMU32 *offset)
{
    OwnerHeap heap;
    const MMChunkHeap binding = owner_heap(&heap, context, extra);
    return mm_chunk_heap_allocate(&binding, heap.end, bytes, offset) == MM_CHUNK_OK;
}

static void owner_free(void *context, int extra, MMU32 offset, MMU32 bytes)
{
    MMChunkOwnerStorage *storage = context;
    OwnerHeap heap;
    MMChunkHeap binding;
    int status;
    if (!bytes)
        return;
    if (!extra)
        mm_chunk_owner_read_free_map(storage);
    binding = owner_heap(&heap, storage, extra);
    status = mm_chunk_heap_free(&binding, heap.end, offset, bytes);
    if (status != MM_CHUNK_OK && status != MM_CHUNK_MEMORY)
        owner_issue(storage, MM_CHUNK_OWNER_FREE_RANGE);
}

static void owner_entry(void *context, MMU32 position, MMChunkEntry *entry)
{
    mm_chunk_table_entry(owner_table(context), position, entry);
}

static void place_record(void *row, int expanded, MMU32 offset, MMU32 flags, MMU32 mask)
{
    if (expanded)
        ((MMChunkRecordBig *)row)->fp = (MMI32)offset;
    else
        ((MMChunkRecordSmall *)row)->fp = (MMI32)offset;
    mm_chunk_record_set_flags(row, expanded, flags, mask);
}

static void owner_cache_place(void *context, MMU32 position, MMU32 offset)
{
    MMChunkTable *table = owner_table(context);
    void *row = mm_chunk_table_fixed(table, position, NULL);
    place_record(row, table->fixed_bytes == sizeof(MMChunkRecordBig), offset, 1, 1);
}

static int owner_copy(void *context, const MMChunkLocation *source, const MMChunkLocation *destination)
{
    const MMChunkOwnerStorage *storage = context;
    return mm_chunk_owner_file_copy(storage, source->file, source->offset, storage, destination->file,
                                    destination->offset, source->bytes);
}

static void owner_trace(void *context, int kind, const MMChunkEntry *entry)
{
    const MMChunkOwnerStorage *storage = context;
    storage->io.trace(storage->io.context, kind, entry);
}

static MMChunkStorageServices storage_services(MMChunkOwnerStorage *storage)
{
    MMChunkStorageServices services = {NULL, owner_file, owner_create_extra, owner_reserve, owner_free,
                                      owner_entry, owner_cache_place, owner_copy, NULL};
    services.context = storage;
    if (storage->io.trace)
        services.trace = owner_trace;
    return services;
}

static int owner_allocate(void *context, MMU32 bytes, MMChunkLocation *location)
{
    MMChunkOwnerStorage *storage = context;
    const MMChunkStoragePolicy policy = mm_chunk_owner_storage_policy(storage->owner, storage->max_bytes);
    const MMChunkStorageServices services = storage_services(storage);
    if (bytes > policy.max_bytes)
        owner_issue(storage, MM_CHUNK_OWNER_EXTENT_LIMIT);
    else if (bytes && !policy.add_to_extra && policy.free_map_unread)
        owner_issue(storage, MM_CHUNK_OWNER_MAP_UNREAD);
    return mm_chunk_storage_allocate(&policy, &services, bytes, 0, location) == MM_CHUNK_OK;
}

static MMChunkRecordBig *expanded_row(void *context, MMU32 type, MMU32 number)
{
    MMChunkTable *table = owner_table(context);
    const MMChunkAccess access = mm_chunk_table_access(table);
    MMU32 position;
    if (mm_chunk_find(&access, type, number, &position) != MM_CHUNK_OK)
        return NULL;
    return mm_chunk_table_fixed(table, position, NULL);
}

static MMI32 owner_runtime(void *context, MMU32 type, MMU32 number)
{
    MMChunkOwnerStorage *storage = context;
    MMChunkRecordBig *row;
    if (!storage->owner->expanded_runtime)
        return mm_chunk_runtime_get(&storage->owner->runtime, type, number);
    row = expanded_row(context, type, number);
    return row ? row->rti : 0;
}

static int owner_set_runtime(void *context, MMU32 type, MMU32 number, MMI32 runtime)
{
    MMChunkOwnerStorage *storage = context;
    MMChunkRecordBig *row;
    if (!storage->owner->expanded_runtime)
        return mm_chunk_runtime_set(&storage->owner->runtime, type, number, runtime) == MM_CHUNK_OK;
    row = expanded_row(context, type, number);
    if (!row)
        return 0;
    row->rti = runtime;
    return 1;
}

void mm_chunk_owner_bind_storage(MMChunkOwnerStorage *storage, MMChunkOwner *owner,
                                const MMStorageAllocator *allocator, MMU32 max_bytes,
                                const MMChunkOwnerFileIO *io, const MMBlockFileServices *blocks)
{
    const MMChunkTableEditBinding edit = {NULL, owner_table, owner_allocate, owner_free,
                                         owner_runtime, owner_set_runtime, owner_issue};
    storage->owner = owner;
    storage->allocator = allocator;
    storage->block_files = blocks;
    storage->io = *io;
    storage->edit = edit;
    storage->edit.context = storage;
    storage->max_bytes = max_bytes;
}

int mm_chunk_owner_cache(MMChunkOwnerStorage *storage, MMU32 position, MMChunkLocation *out)
{
    const MMChunkStoragePolicy policy = mm_chunk_owner_storage_policy(storage->owner, storage->max_bytes);
    const MMChunkStorageServices services = storage_services(storage);
    if (position >= owner_table(storage)->count)
        return MM_CHUNK_NOT_FOUND;
    return mm_chunk_storage_cache(&policy, &services, position, out);
}

int mm_chunk_owner_fetch(MMChunkOwnerStorage *storage, MMU32 position, MMChunkLocation *out)
{
    const MMChunkStoragePolicy policy = mm_chunk_owner_storage_policy(storage->owner, storage->max_bytes);
    const MMChunkStorageServices services = storage_services(storage);
    if (position >= owner_table(storage)->count)
        return MM_CHUNK_NOT_FOUND;
    return mm_chunk_storage_fetch(&policy, &services, position, out);
}

MMChunkEdit mm_chunk_owner_editor(MMChunkOwnerStorage *storage, MMU32 max_references, int scan_all_references)
{
    return mm_chunk_table_editor(&storage->edit, storage->allocator, max_references, scan_all_references);
}

MMChunkAccess mm_chunk_owner_access(MMChunkOwnerStorage *storage)
{
    return mm_chunk_table_access(owner_table(storage));
}

int mm_chunk_owner_validate_index(MMChunkOwnerStorage *storage, MMU32 max_references)
{
    enum { VALIDATION_MARK = 8 };
    const MMChunkAccess access = mm_chunk_owner_access(storage);
    if (mm_chunk_table_clear_flags(owner_table(storage), VALIDATION_MARK) != MM_STORAGE_OK)
        return MM_CHUNK_BAD_FILE;
    return mm_chunk_validate_graph(&access, max_references);
}

int mm_chunk_owner_locate(MMChunkOwnerStorage *storage, MMU32 type, MMU32 number, MMBlockFile *extent, int *packed)
{
    const MMChunkAccess access = mm_chunk_owner_access(storage);
    MMU32 position;
    MMChunkEntry entry;
    MMChunkLocation location;
    if (mm_chunk_find(&access, type, number, &position) != MM_CHUNK_OK ||
        mm_chunk_at(&access, position, &entry) != MM_CHUNK_OK ||
        mm_chunk_owner_fetch(storage, position, &location) != MM_CHUNK_OK)
        return 0;
    extent->file = location.file;
    extent->offset = location.offset;
    extent->length = location.bytes;
    *packed = (entry.flags & MM_CHUNK_PACKED) != 0;
    return 1;
}

int mm_chunk_owner_read_name(MMChunkOwnerStorage *storage, MMU32 type, MMU32 number, MMU32 max_name_bytes,
                             void *wire, MMU32 capacity, MMU32 *written)
{
    const MMChunkAccess access = mm_chunk_owner_access(storage);
    MMU32 position, skip, bytes;
    MMChunkEntry entry;
    if (!wire || !written || mm_chunk_find(&access, type, number, &position) != MM_CHUNK_OK ||
        mm_chunk_at(&access, position, &entry) != MM_CHUNK_OK ||
        entry.child_count > entry.variable_bytes / sizeof(MMChunkChild))
        return 0;
    skip = entry.child_count * sizeof(MMChunkChild);
    bytes = entry.variable_bytes - skip;
    if (!bytes || bytes > capacity || bytes > max_name_bytes ||
        mm_chunk_table_read(owner_table(storage), position, skip, bytes, wire) != MM_STORAGE_OK)
        return 0;
    *written = bytes;
    return 1;
}

int mm_chunk_owner_write_name(MMChunkOwnerStorage *storage, MMU32 type, MMU32 number, MMU32 max_name_bytes,
                              const void *wire, MMU32 bytes)
{
    const MMChunkEdit edit = mm_chunk_owner_editor(storage, 0, 0);
    const MMChunkNames names = mm_chunk_table_names(owner_table(storage), max_name_bytes);
    MMChunkNameValue value;
    value.wire = wire;
    value.bytes = bytes;
    value.characters = bytes != 0;
    return mm_chunk_name_set_key(&edit, &names, type, number, &value);
}

int mm_chunk_owner_title_read(void *context, MMU32 type, MMU32 number, void *wire, MMU32 capacity, MMU32 *written)
{
    const MMChunkOwnerRead *reader = context;
    return reader && mm_chunk_owner_read_name(reader->storage, type, number, reader->max_name_bytes,
                                              wire, capacity, written);
}

int mm_chunk_owner_title_write(void *context, MMU32 type, MMU32 number, const void *wire, MMU32 bytes)
{
    const MMChunkOwnerRead *reader = context;
    return reader && mm_chunk_owner_write_name(reader->storage, type, number, reader->max_name_bytes,
                                               wire, bytes) == MM_CHUNK_OK;
}

static int reader_locate(void *context, MMU32 type, MMU32 number, MMBlockFile *extent, int *packed)
{
    return mm_chunk_owner_locate(((MMChunkOwnerRead *)context)->storage, type, number, extent, packed);
}

MMChunkOwnerRead mm_chunk_owner_reader(MMChunkOwnerStorage *storage, const MMChunkPayloadServices *payloads,
                                       MMU32 max_name_bytes)
{
    MMChunkOwnerRead reader = {0};
    reader.storage = storage;
    reader.payloads = *payloads;
    reader.payloads.files = storage->block_files;
    reader.payloads.locate = reader_locate;
    reader.max_name_bytes = max_name_bytes;
    return reader;
}

int mm_chunk_reader_create_index(const MMChunkOwnerRead *reader)
{
    MMChunkOwner *owner = reader->storage->owner;
    const MMU32 width = owner->expanded_runtime ? sizeof(MMChunkRecordBig) : sizeof(MMChunkRecordSmall);
    MMChunkTable *table;
    if (owner->files.index)
        return MM_CHUNK_BAD_FILE;
    if (mm_chunk_table_create(reader->index.table_allocator, width, 0, reader->index.trash_unused, &table) !=
        MM_STORAGE_OK)
        return MM_CHUNK_MEMORY;
    owner->files.index = table;
    return MM_CHUNK_OK;
}

int mm_chunk_reader_read_index(const MMChunkOwnerRead *reader)
{
    return mm_chunk_owner_read_index(reader->storage, reader->index.table_allocator, reader->index.trash_unused,
                                     reader->max_name_bytes, reader->index.legacy_name, NULL);
}

int mm_chunk_reader_validate_index(const MMChunkOwnerRead *reader)
{
    int status;
    if (reader->index.validation_scope)
        reader->index.validation_scope(1);
    status = mm_chunk_owner_validate_index(reader->storage, reader->write.max_references);
    if (reader->index.validation_scope)
        reader->index.validation_scope(0);
    return status;
}

MMArchiveWriter mm_chunk_owner_writer(const MMChunkOwnerRead *reader)
{
    const unsigned short order = 1;
    MMArchiveWriter writer = {0};
    if (!reader || !reader->write.max_references)
        return writer;
    writer.edit = mm_chunk_owner_editor(reader->storage, reader->write.max_references,
                                        reader->write.scan_all_references);
    writer.names = mm_chunk_table_names(owner_table(reader->storage), reader->max_name_bytes);
    writer.payloads = &reader->payloads;
    writer.big_endian = *(const unsigned char *)&order == 0;
    writer.system = reader->write.system;
    writer.invalidate_number = reader->write.invalidate_number;
    writer.transfer_allocator = reader->storage->allocator;
    return writer;
}

struct MMChunkArchive
{
    MMChunkOwner owner;
    MMChunkOwnerStorage storage;
    MMChunkOwnerRead reader;
};

MMChunkArchive *mm_chunk_archive_new(int expanded, const MMStorageAllocator *allocator, const MMChunkOwnerFileIO *io,
                                      const MMChunkPayloadServices *payloads, MMU32 max_name_bytes,
                                      const MMChunkIndexOptions *index, const MMChunkWriteOptions *write)
{
    MMChunkArchive *archive;
    if (!io || !payloads || !payloads->files || !payloads->files->release)
        return NULL;
    archive = malloc(sizeof(*archive));
    if (!archive)
        return NULL;
    if (mm_chunk_owner_init(&archive->owner, allocator, expanded) != MM_CHUNK_OK)
    {
        free(archive);
        return NULL;
    }
    mm_chunk_owner_bind_storage(&archive->storage, &archive->owner, allocator,
                                expanded ? 0x7fffffffUL : 0x00ffffffUL, io, payloads->files);
    archive->reader = mm_chunk_owner_reader(&archive->storage, payloads, max_name_bytes);
    if (index)
        archive->reader.index = *index;
    if (write)
        archive->reader.write = *write;
    return archive;
}

MMChunkOwnerRead *mm_chunk_archive_reader(MMChunkArchive *archive)
{
    return &archive->reader;
}

static void release_archive_file(void *context, void *file)
{
    const MMChunkOwnerRead *reader = context;
    const MMBlockFileServices *blocks = reader->storage->block_files;
    blocks->release(blocks->context, file);
}

static void release_archive_table(void *context, void *table)
{
    const MMChunkOwnerRead *reader = context;
    if (mm_chunk_table_close(table) != MM_STORAGE_OK)
        owner_issue(reader->storage, MM_CHUNK_OWNER_TABLE_DISPOSAL);
}

static int archive_writable(void *context, void *file)
{
    const MMChunkOwnerRead *reader = context;
    const MMChunkOwnerFileIO *io = &reader->storage->io;
    const MMRegisteredFile *registered;
    if (io->is_writable)
        return io->is_writable(file);
    registered = registered_file(io, file);
    return registered && (registered->owner->flags & MM_FILE_WRITE) != 0;
}

static void retain_archive_file(void *context, void *file)
{
    const MMChunkOwnerRead *reader = context;
    const MMBlockFileServices *blocks = reader->storage->block_files;
    blocks->retain(blocks->context, file);
}

static int reload_archive_index(void *context, MMChunkReopenState *files)
{
    /* The transaction and reader share the same live state. */
    (void)files;
    return mm_chunk_reader_read_index(context) == MM_CHUNK_OK;
}

static int validate_archive_index(void *context)
{
    return mm_chunk_reader_validate_index(context) == MM_CHUNK_OK;
}

int mm_chunk_reader_reopen(MMChunkOwnerRead *reader)
{
    MMChunkReopenServices services = {NULL, archive_writable, retain_archive_file, release_archive_file,
                                      release_archive_table, reload_archive_index, validate_archive_index, NULL};
    const MMBlockFileServices *blocks;
    MMChunkOwner *owner;
    MMU32 map_offset, map_bytes;
    int status;
    if (!reader || !reader->storage || !reader->storage->owner ||
        (!reader->storage->io.size && !reader->storage->io.registration))
        return MM_CHUNK_BAD_FILE;
    blocks = reader->storage->block_files;
    if (!blocks || !blocks->read || !blocks->retain || !blocks->release)
        return MM_CHUNK_BAD_FILE;
    services.context = reader;
    owner = reader->storage->owner;
    map_offset = owner->map_offset;
    map_bytes = owner->map_bytes;
    status = mm_chunk_owner_reopen(owner, &services);
    if (status != MM_CHUNK_OK && reader->index.restore_map_on_failure)
    {
        owner->map_offset = map_offset;
        owner->map_bytes = map_bytes;
    }
    return status;
}

static void archive_disposed(void *context, const MMChunkReopenState *files)
{
    /* The owner itself already published the empty file state. */
    (void)context;
    (void)files;
}

int mm_chunk_archive_close(MMChunkArchive *archive)
{
    MMChunkDisposal services = {NULL, release_archive_file, release_archive_table, archive_disposed};
    int status;
    if (!archive)
        return MM_CHUNK_OK;
    services.context = &archive->reader;
    status = mm_chunk_owner_dispose(&archive->owner, &services);
    if (status == MM_CHUNK_OK)
        free(archive);
    return status;
}

typedef struct OwnerSave
{
    MMChunkOwnerStorage *storage;
    const MMChunkOwnerSavePaths *paths;
    void *path;
    int system;
} OwnerSave;

static void save_entry(void *p, MMU32 position, MMChunkEntry *entry)
{
    mm_chunk_table_entry(p, position, entry);
}

static void save_place(void *p, MMU32 position, MMU32 offset, MMU32 flags)
{
    MMChunkTable *table = p;
    void *row = mm_chunk_table_fixed(table, position, NULL);
    place_record(row, table->fixed_bytes == sizeof(MMChunkRecordBig), offset, flags, 0xffffffffUL);
}

static MMChunkSaveIndex save_index(MMChunkTable *table)
{
    MMChunkSaveIndex index = {NULL, 0, save_entry, save_place};
    index.context = table;
    index.count = table->count;
    return index;
}

static void *save_temp(void *p)
{
    const OwnerSave *save = p;
    return save->paths->create_temp(save->paths->context, save->storage->owner->files.main_file, save->path);
}

static int save_resize(void *p, void *file, MMU32 bytes)
{
    return mm_chunk_owner_file_resize(&((const OwnerSave *)p)->storage->io, file, bytes);
}

static int save_copy(void *p, void *source, MMU32 from, void *destination, MMU32 to, MMU32 bytes)
{
    const MMChunkOwnerStorage *storage = ((const OwnerSave *)p)->storage;
    return mm_chunk_owner_file_copy(storage, source, from, storage, destination, to, bytes);
}

static void save_release(void *p, void *file)
{
    const MMBlockFileServices *blocks = ((const OwnerSave *)p)->storage->block_files;
    blocks->release(blocks->context, file);
}

static void save_release_map(void *p, void *map)
{
    (void)p;
    mm_free_map_close(map);
}

static int save_is_temp(void *p, void *file)
{
    const MMChunkOwnerFileIO *io = &((const OwnerSave *)p)->storage->io;
    const MMRegisteredFile *registered;
    if (io->is_temp)
        return io->is_temp(file);
    registered = registered_file(io, file);
    return registered && (registered->owner->flags & MM_FILE_TEMP) != 0;
}

static void save_set_temp(void *p, void *file, int temporary)
{
    const MMChunkOwnerFileIO *io = &((const OwnerSave *)p)->storage->io;
    const MMRegisteredFile *registered;
    if (io->set_temp)
        io->set_temp(file, temporary);
    else
    {
        registered = registered_file(io, file);
        if (registered)
            mm_registered_file_set_flags(registered, temporary ? MM_FILE_TEMP : 0, MM_FILE_TEMP);
    }
}

static int write_directory(MMChunkOwnerStorage *storage, void *file, MMChunkFreeMap *map,
                           MMU32 end, MMU32 creator, int system)
{
    MMBlockFileView view = {NULL, {NULL, 0, 0x7fffffffUL}};
    MMStorageWriter writer;
    view.files = storage->block_files;
    view.extent.file = file;
    if (mm_block_file_writer(&view, &writer) != MM_DATA_OK)
        return MM_CHUNK_BAD_FILE;
    return mm_chunk_directory_write(owner_table(storage), map, end, creator, system, &writer, NULL);
}

static int save_directory(void *p, const MMChunkSaveState *state, MMU32 creator)
{
    const OwnerSave *save = p;
    return write_directory(save->storage, state->main_file, state->main_map, state->main_end, creator,
                           save->system) == MM_CHUNK_OK;
}

static int save_rename(void *p, void *file)
{
    const OwnerSave *save = p;
    return save->paths->rename(save->paths->context, file, save->path);
}

static int save_swap(void *p, void *file, void *old)
{
    const OwnerSave *save = p;
    return save->paths->swap_names(save->paths->context, file, old);
}

static void save_publish(void *p, const MMChunkSaveState *state)
{
    mm_chunk_owner_publish_save(((const OwnerSave *)p)->storage->owner, state);
}

int mm_chunk_owner_save(MMChunkOwnerStorage *storage, const MMChunkOwnerSavePaths *paths,
                        void *path, MMU32 creator, int system)
{
    MMChunkSaveState state = mm_chunk_owner_save_state(storage->owner);
    MMChunkTable *table = owner_table(storage);
    const MMChunkOwnerFileIO *io = &storage->io;
    const MMBlockFileServices *blocks = storage->block_files;
    OwnerSave save;
    MMChunkSaveIndex index;
    MMChunkSaveServices services = {NULL, save_temp, save_resize, save_copy, save_release,
                                    save_release_map, save_is_temp, save_set_temp, save_directory,
                                    save_rename, save_swap, save_publish};
    int status;
    if (!table || !blocks || !blocks->write || (state.invalid_main ? !path : !state.main_file))
        return MM_CHUNK_BAD_FILE;
    if (path && !state.invalid_main)
    {
        if (!paths || !paths->matches)
            return MM_CHUNK_BAD_FILE;
        if (paths->matches(paths->context, state.main_file, path))
            path = NULL;
    }
    if ((path || state.add_to_extra || state.extra_file) &&
        (!paths || !paths->create_temp || (path ? !paths->rename : !paths->swap_names) || !blocks->release ||
         !blocks->read || (!io->registration && (!io->resize || !io->is_temp || !io->set_temp))))
        return MM_CHUNK_BAD_FILE;
    save.storage = storage;
    save.paths = paths;
    save.path = path;
    save.system = system;
    index = save_index(table);
    services.context = &save;
    status = mm_chunk_save(&state, &index, &services, creator, path != NULL);
    save_publish(&save, &state);
    return status;
}

typedef struct RegisteredSave
{
    const MMFileOpsHost *files;
    MMRegisteredFile *(*registration)(void *);
    void *scratch;
} RegisteredSave;

static int registered_matches(void *p, void *file, void *path)
{
    const RegisteredSave *save = p;
    return mm_file_ops_matches(save->files, save->registration(file), path);
}

static void *registered_temp(void *p, void *current, void *path)
{
    const RegisteredSave *save = p;
    MMRegisteredFile *file = mm_file_ops_temp(save->files, path ? path : save->registration(current)->name,
                                             save->scratch);
    return file ? file->object : NULL;
}

static int registered_rename(void *p, void *file, void *path)
{
    const RegisteredSave *save = p;
    return mm_file_ops_rename_replacing(save->files, save->registration(file), path);
}

static int registered_swap(void *p, void *file, void *old)
{
    const RegisteredSave *save = p;
    return mm_file_ops_swap(save->files, save->registration(file), save->registration(old), save->scratch);
}

int mm_chunk_owner_save_registered(MMChunkOwnerStorage *storage, const MMFileOpsHost *files,
                                   void *path, void *scratch, MMU32 creator, int system)
{
    RegisteredSave save;
    MMChunkOwnerSavePaths paths = {NULL, registered_matches, registered_temp, registered_rename, registered_swap};
    if (!files || !storage->io.registration || !scratch)
        return MM_CHUNK_BAD_FILE;
    save.files = files;
    save.registration = storage->io.registration;
    save.scratch = scratch;
    paths.context = &save;
    return mm_chunk_owner_save(storage, &paths, path, creator, system);
}

typedef struct OwnerCopy
{
    MMChunkOwnerStorage *source, *destination;
    int system, directory_failed;
} OwnerCopy;

static int copy_pin(void *p)
{
    return mm_chunk_table_lock(owner_table(((const OwnerCopy *)p)->source)) == MM_STORAGE_OK;
}

static void copy_unpin(void *p)
{
    mm_chunk_table_unlock(owner_table(((const OwnerCopy *)p)->source));
}

static int copy_payload(void *p, void *source, MMU32 from, void *destination, MMU32 to, MMU32 bytes)
{
    const OwnerCopy *copy = p;
    return mm_chunk_owner_file_copy(copy->source, source, from, copy->destination, destination, to, bytes);
}

static int copy_row(void *p, MMU32 position, const MMChunkEntry *entry)
{
    const OwnerCopy *copy = p;
    MMChunkTable *source = owner_table(copy->source);
    MMChunkTable *destination = owner_table(copy->destination);
    union { MMChunkRecordSmall compact; MMChunkRecordBig expanded; } row;
    MMU32 variable;
    const void *fixed = mm_chunk_table_fixed(source, position, &variable);
    const int expanded = source->fixed_bytes == sizeof(MMChunkRecordBig);
    memcpy(&row, fixed, source->fixed_bytes);
    place_record(&row, expanded, entry->offset, entry->flags, 0xffffffffUL);
    mm_chunk_record_set_bytes(&row, expanded, (MMI32)entry->bytes);
    return mm_chunk_table_insert(destination, position, variable,
                                  mm_chunk_table_variable(source, position, NULL), &row) == MM_STORAGE_OK;
}

static int copy_finish(void *p, MMU32 end, MMU32 creator)
{
    OwnerCopy *copy = p;
    MMChunkReopenState *destination = &copy->destination->owner->files;
    destination->main_end = end;
    copy->directory_failed = write_directory(copy->destination, destination->main_file, NULL, end, creator,
                                             copy->system) != MM_CHUNK_OK;
    return !copy->directory_failed;
}

int mm_chunk_owner_save_copy(MMChunkOwnerStorage *source, MMChunkOwnerStorage *destination,
                             MMU32 creator, int system, int *directory_failed)
{
    MMChunkTable *table = owner_table(source), *target = owner_table(destination);
    const MMChunkReopenState *from = &source->owner->files, *to = &destination->owner->files;
    OwnerCopy copy;
    MMChunkSaveIndex index;
    MMChunkCopyServices services = {NULL, NULL, NULL, NULL, copy_pin, copy_unpin, copy_payload, copy_row, copy_finish};
    int status;
    if (directory_failed)
        *directory_failed = 0;
    if (!table || !target || table == target || target->count || table->fixed_bytes != target->fixed_bytes ||
        !to->main_file || to->main_file == from->main_file || to->main_file == from->extra_file ||
        to->main_end != MM_CHUNK_PREFIX_BYTES || to->invalid_main || to->extra_file || to->main_map ||
        to->free_map_unread || destination->owner->add_to_extra ||
        !source->block_files || !source->block_files->read || !destination->block_files ||
        !destination->block_files->write)
        return MM_CHUNK_BAD_FILE;
    copy.source = source;
    copy.destination = destination;
    copy.system = system;
    copy.directory_failed = 0;
    index = save_index(table);
    services.context = &copy;
    services.main_file = from->main_file;
    services.extra_file = from->extra_file;
    services.destination_file = to->main_file;
    status = mm_chunk_save_copy(&index, &services, creator);
    if (directory_failed)
        *directory_failed = copy.directory_failed;
    return status;
}

MMI32 mm_chunk_owner_error(const MMChunkOwnerStorage *storage)
{
    const MMRegisteredFile *main = mm_chunk_owner_main_registration(storage);
    const MMRegisteredFile *extra = registered_file(&storage->io, storage->owner->files.extra_file);
    const MMI32 level = main ? main->owner->error : MM_FILE_ERROR_NONE;
    return extra && extra->owner->error > level ? extra->owner->error : level;
}
void mm_chunk_owner_reset_error(const MMChunkOwnerStorage *storage, MMI32 level)
{
    const MMRegisteredFile *main = mm_chunk_owner_main_registration(storage);
    const MMRegisteredFile *extra = registered_file(&storage->io, storage->owner->files.extra_file);
    if (main && main->owner->error > level)
        main->owner->error = level;
    if (extra && extra->owner->error > level)
        extra->owner->error = level;
}
