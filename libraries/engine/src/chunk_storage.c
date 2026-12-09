/* Chunk storage policy converted from Kauai chunk.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/chunk_storage.h"
#include "mm/handle_memory.h"
#include "mm/codec_registry.h"
#include <stdlib.h>

typedef struct ChunkBytes
{
    const MMBlockFileServices *files;
    const void *data;
    MMU32 bytes;
} ChunkBytes;

static int write_chunk_bytes(void *p, const MMChunkLocation *location, int added)
{
    const ChunkBytes *payload = (const ChunkBytes *)p;
    const MMBlockFileServices *files = payload->files;
    (void)added;
    return location->bytes == payload->bytes &&
           (!payload->bytes || (location->file && files->write(files->context, location->file,
                                                             location->offset, payload->data, payload->bytes)));
}

int mm_chunk_put_bytes(const MMChunkEdit *index, const MMBlockFileServices *files, MMU32 type,
                       MMU32 number, const void *data, MMU32 bytes)
{
    MMChunkEdit edit;
    ChunkBytes payload;
    if (!index || (bytes && (!data || !files || !files->write)))
        return MM_CHUNK_BAD_FILE;
    edit = *index;
    payload.files = files;
    payload.data = data;
    payload.bytes = bytes;
    edit.payload_context = &payload;
    edit.output = NULL;
    edit.write = write_chunk_bytes;
    return mm_chunk_put(&edit, type, number, bytes);
}

static int add_chunk_extent(const MMChunkEdit *edit, MMU32 type, MMU32 bytes, MMU32 *number,
                            MMChunkLocation *location)
{
    MMChunkEdit index;
    MMU32 position;
    int status;
    if (!edit || !edit->child || !edit->free_space || !edit->reset_runtime)
        return MM_CHUNK_BAD_FILE;
    status = mm_chunk_unique(edit, type, &position, number);
    if (status != MM_CHUNK_OK)
        return status;
    index = *edit;
    index.output = NULL;
    return mm_chunk_add(&index, type, *number, position, bytes, location);
}

int mm_chunk_add_bytes(const MMChunkEdit *edit, const MMBlockFileServices *files, MMU32 type,
                       const void *data, MMU32 bytes, MMU32 *number)
{
    ChunkBytes payload;
    MMChunkLocation location;
    MMU32 added;
    int status;
    if (!number || (bytes && (!data || !files || !files->write)))
        return MM_CHUNK_BAD_FILE;
    status = add_chunk_extent(edit, type, bytes, &added, &location);
    if (status != MM_CHUNK_OK)
        return status;
    payload.files = files;
    payload.data = data;
    payload.bytes = bytes;
    if (!write_chunk_bytes(&payload, &location, 1))
    {
        mm_chunk_delete(edit, type, added);
        return MM_CHUNK_IO;
    }
    *number = added;
    return MM_CHUNK_OK;
}

typedef struct ChunkBlockWrite
{
    MMOwnedBlock *source;
    const MMBlockFileServices *files;
    const MMStorageAllocator *allocator;
} ChunkBlockWrite;

static int write_chunk_block(void *p, const MMChunkLocation *location, int added)
{
    const ChunkBlockWrite *write = p;
    MMBlockFile file;
    MMOwnedBlock block;
    MMBlockIO input, output;
    int ok;
    (void)added;
    if (location->bytes != write->source->view.length ||
        mm_owned_block_init(&block, write->source->handles, write->files) != MM_DATA_OK)
        return 0;
    file.file = location->file;
    file.offset = location->offset;
    file.length = location->bytes;
    ok = mm_owned_block_set_file(&block, &file, 0) == MM_DATA_OK &&
         mm_owned_block_io(write->source, &input) == MM_DATA_OK &&
         mm_owned_block_io(&block, &output) == MM_DATA_OK &&
         mm_block_copy(&input, &output, 1, write->allocator) == MM_DATA_OK;
    mm_owned_block_clear(&block);
    return ok;
}

int mm_chunk_put_block(const MMChunkEdit *index, const MMBlockFileServices *files,
                       const MMStorageAllocator *allocator, MMU32 type, MMU32 number, MMOwnedBlock *source)
{
    MMChunkEdit edit;
    ChunkBlockWrite write;
    int status;
    if (!index || mm_owned_block_check(source) != MM_DATA_OK)
        return MM_CHUNK_BAD_FILE;
    edit = *index;
    write.source = source;
    write.files = files;
    write.allocator = allocator;
    edit.payload_context = &write;
    edit.output = NULL;
    edit.write = write_chunk_block;
    status = mm_chunk_put(&edit, type, number, source->view.length);
    return status == MM_CHUNK_OK ? mm_chunk_set_flag(index, type, number, MM_CHUNK_PACKED, source->view.packed) : status;
}

int mm_chunk_add_block_copy(const MMChunkEdit *edit, const MMBlockFileServices *files,
                            const MMStorageAllocator *allocator, MMU32 type, MMOwnedBlock *source, MMU32 *number)
{
    MMChunkLocation location;
    ChunkBlockWrite write;
    MMU32 added;
    int status;
    if (!number || mm_owned_block_check(source) != MM_DATA_OK)
        return MM_CHUNK_BAD_FILE;
    status = add_chunk_extent(edit, type, source->view.length, &added, &location);
    if (status != MM_CHUNK_OK)
        return status;
    write.source = source;
    write.files = files;
    write.allocator = allocator;
    if (!write_chunk_block(&write, &location, 1))
    {
        mm_chunk_delete(edit, type, added);
        return MM_CHUNK_IO;
    }
    status = mm_chunk_set_flag(edit, type, added, MM_CHUNK_PACKED, source->view.packed);
    if (status == MM_CHUNK_OK)
        *number = added;
    return status;
}

static int bind_empty_file(MMOwnedBlock *block, const MMBlockFileServices *files, const MMBlockFile *extent, int packed)
{
    return mm_owned_block_bind_file(block, files ? files : block->files, extent, packed) == MM_DATA_OK;
}

static int add_block(const MMChunkEdit *edit, MMU32 type, MMU32 bytes, MMU32 *number, MMOwnedBlock *block)
{
    MMChunkLocation location;
    MMBlockFile extent;
    int status;
    if (!number || (block && (mm_owned_block_check(block) != MM_DATA_OK || block->view.kind != MM_BLOCK_EMPTY)))
        return MM_CHUNK_BAD_FILE;
    status = add_chunk_extent(edit, type, bytes, number, &location);
    if (status != MM_CHUNK_OK)
        return status;
    if (block)
    {
        extent.file = location.file;
        extent.offset = location.offset;
        extent.length = location.bytes;
        if (extent.length != bytes || !bind_empty_file(block, edit->output_files, &extent, 0))
        {
            mm_chunk_delete(edit, type, *number);
            return MM_CHUNK_IO;
        }
    }
    return MM_CHUNK_OK;
}

int mm_chunk_add_block(const MMChunkEdit *edit, MMU32 type, MMU32 bytes, MMU32 *number, MMOwnedBlock *block)
{
    MMU32 added;
    int status;
    if (!number)
        return MM_CHUNK_BAD_FILE;
    status = add_block(edit, type, bytes, &added, block);
    if (status == MM_CHUNK_OK)
        *number = added;
    return status;
}

int mm_archive_add_block(const MMArchiveWriter *archive, MMU32 type, MMU32 bytes, MMU32 *number, MMOwnedBlock *block)
{
    int status = add_block(&archive->edit, type, bytes, number, block);
    if (status != MM_CHUNK_OK && number && archive->invalidate_number)
        archive->invalidate_number(number);
    return status;
}

int mm_chunk_add_child_block(const MMChunkEdit *edit, MMU32 parent_type, MMU32 parent,
                              MMChunkChild *child, MMU32 bytes, MMOwnedBlock *block)
{
    MMChunkChild added;
    const MMBlockFileServices *files = block ? block->files : NULL;
    int status;
    if (!child)
        return MM_CHUNK_BAD_FILE;
    added = *child;
    status = mm_chunk_add_block(edit, added.type, bytes, &added.number, block);
    if (status != MM_CHUNK_OK)
        return status;
    status = mm_chunk_adopt(edit, parent_type, parent, &added, 1);
    if (status != MM_CHUNK_OK)
    {
        mm_chunk_delete(edit, added.type, added.number);
        if (block)
        {
            mm_owned_block_clear(block);
            block->files = files;
        }
        return status;
    }
    child->number = added.number;
    return MM_CHUNK_OK;
}

typedef struct ArchiveBlockWrite
{
    MMOwnedBlock *block;
    const MMBlockFileServices *files;
    MMChunkWriteBlock write;
    void *context;
    MMU32 bytes;
} ArchiveBlockWrite;

static int write_archive_extent(void *p, const MMChunkLocation *location, int added)
{
    const ArchiveBlockWrite *payload = p;
    MMBlockFile file;
    int ok;
    (void)added;
    if (location->bytes != payload->bytes)
        return 0;
    file.file = location->file;
    file.offset = location->offset;
    file.length = location->bytes;
    ok = ((!file.file && !file.offset && !file.length) ||
          mm_owned_block_bind_file(payload->block, payload->files, &file, 0) == MM_DATA_OK) &&
         payload->write(payload->context, payload->block);
    mm_owned_block_clear(payload->block);
    return ok;
}

int mm_archive_write_block(const MMArchiveWriter *archive, MMChunkRecordKey key, MMU32 bytes,
                           const MMArchivePayloadOptions *options, MMOwnedBlock *workspace,
                           MMChunkWriteBlock write, void *context)
{
    MMOwnedBlock temporary, *block = workspace ? workspace : &temporary;
    const MMBlockFileServices *files, *original_files;
    const MMU32 flags = options ? options->flags : 0;
    MMChunkEdit edit;
    ArchiveBlockWrite payload;
    int status;
    if (!archive || !archive->payloads || !write || (flags & ~(MMU32)(MM_CHUNK_PACKED | MM_CHUNK_FOREST)))
        return MM_CHUNK_BAD_FILE;
    files = archive->payloads->files;
    if (workspace ? (mm_owned_block_check(block) != MM_DATA_OK || block->view.kind != MM_BLOCK_EMPTY)
                  : mm_owned_block_init(block, archive->payloads->handles, files) != MM_DATA_OK)
        return MM_CHUNK_BAD_FILE;
    original_files = block->files;

    if (options && options->pack)
    {
        status = mm_owned_block_set_temp_with_files(block, files, bytes, (flags & MM_CHUNK_FOREST) != 0);
        if (status != MM_DATA_OK)
            status = status == MM_DATA_MEMORY ? MM_CHUNK_MEMORY : MM_CHUNK_BAD_FILE;
        else if (!write(context, block))
            status = MM_CHUNK_IO;
        else
        {
            mm_owned_block_code(block, 1, options->pack_context, options->pack, NULL);
            if (flags & MM_CHUNK_PACKED)
                block->view.packed = 1;
            status = mm_chunk_put_block(&archive->edit, files, archive->transfer_allocator, key.ctg, key.cno, block);
        }
        mm_owned_block_clear(block);
    }
    else
    {
        edit = archive->edit;
        payload.block = block;
        payload.files = files;
        payload.write = write;
        payload.context = context;
        payload.bytes = bytes;
        edit.payload_context = &payload;
        edit.output = NULL;
        edit.write = write_archive_extent;
        status = mm_chunk_put(&edit, key.ctg, key.cno, bytes);
        if (status == MM_CHUNK_OK)
            status = mm_chunk_set_flag(&edit, key.ctg, key.cno, MM_CHUNK_PACKED, (flags & MM_CHUNK_PACKED) != 0);
    }
    block->files = original_files;
    if (status == MM_CHUNK_OK && (flags & MM_CHUNK_FOREST))
        status = mm_chunk_set_flag(&archive->edit, key.ctg, key.cno, MM_CHUNK_FOREST, 1);
    return status;
}

typedef struct ArchivePayloadWrite
{
    MMChunkWritePayload write;
    void *context;
} ArchivePayloadWrite;

static int write_archive_payload(void *context, MMOwnedBlock *block)
{
    const ArchivePayloadWrite *payload = context;
    MMBlockIO io;
    MMStorageWriter writer;
    return mm_owned_block_io(block, &io) == MM_DATA_OK && mm_block_io_writer(&io, &writer) == MM_DATA_OK &&
           payload->write(payload->context, &writer);
}

int mm_archive_write_payload(const MMArchiveWriter *archive, MMChunkRecordKey key, MMU32 bytes,
                             const MMArchivePayloadOptions *options, MMChunkWritePayload write, void *context)
{
    ArchivePayloadWrite payload;
    if (!write)
        return MM_CHUNK_BAD_FILE;
    payload.write = write;
    payload.context = context;
    return mm_archive_write_block(archive, key, bytes, options, NULL, write_archive_payload, &payload);
}

int mm_chunk_put_payload(const MMArchiveWriter *archive, MMU32 type, MMU32 number, MMU32 bytes,
                         MMChunkWritePayload write, void *context)
{
    MMChunkRecordKey key;
    key.ctg = type;
    key.cno = number;
    return mm_archive_write_payload(archive, key, bytes, NULL, write, context);
}

int mm_chunk_payload_bind_block(const MMChunkPayloadServices *s, void *archive, MMU32 type,
                                MMU32 number, MMOwnedBlock *block)
{
    MMBlockFile file;
    int packed;
    if (!s || !s->locate || !archive || mm_owned_block_check(block) != MM_DATA_OK || block->view.kind != MM_BLOCK_EMPTY)
        return MM_CHUNK_PAYLOAD_INVALID;
    if (!s->locate(archive, type, number, &file, &packed))
        return MM_CHUNK_PAYLOAD_MISSING;
    if ((file.file || file.offset || file.length) && !bind_empty_file(block, s->files, &file, packed))
        return MM_CHUNK_PAYLOAD_INVALID;
    return MM_CHUNK_PAYLOAD_OK;
}

static int payload_stream(MMOwnedBlock *block, MMBlockIO *io, MMReadStream *stream)
{
    return mm_owned_block_io(block, io) == MM_DATA_OK &&
           mm_block_io_stream(io, stream) == MM_DATA_OK;
}

typedef struct PatchedPayload
{
    MMReadStream stream;
    const MMStorageAllocator *allocator;
} PatchedPayload;

static int copy_patched_payload(void *p, const MMStorageWriter *writer)
{
    PatchedPayload *payload = p;
    return mm_stream_copy(&payload->stream, writer, payload->allocator) == MM_DATA_OK;
}

int mm_chunk_patch_payload(const MMArchiveWriter *writer, void *archive, MMU32 type, MMU32 number,
                           MMU32 offset, const void *data, MMU32 bytes)
{
    const MMChunkPayloadServices *services;
    MMOwnedBlock block;
    MMBlockIO io;
    PatchedPayload payload;
    int status, packed;
    if (!writer || !writer->payloads || (bytes && !data))
        return MM_CHUNK_BAD_FILE;
    services = writer->payloads;
    if (mm_owned_block_init(&block, services->handles, services->files) != MM_DATA_OK)
        return MM_CHUNK_BAD_FILE;
    status = mm_chunk_payload_bind_block(services, archive, type, number, &block);
    if (status != MM_CHUNK_PAYLOAD_OK)
        return status == MM_CHUNK_PAYLOAD_MISSING ? MM_CHUNK_NOT_FOUND : MM_CHUNK_BAD_FILE;
    packed = block.view.packed;
    status = MM_CHUNK_IO;
    if ((!packed || mm_owned_block_code(&block, 0, services->decode_context, services->decode, NULL) == MM_DATA_OK) &&
        mm_owned_block_io(&block, &io) == MM_DATA_OK &&
        mm_block_write(&io, offset, data, bytes, 0) == MM_DATA_OK)
    {
        status = MM_CHUNK_OK;
        if (packed)
        {
            payload.allocator = writer->transfer_allocator;
            status = payload_stream(&block, &io, &payload.stream) ?
                     mm_chunk_put_payload(writer, type, number, payload.stream.length, copy_patched_payload, &payload) :
                     MM_CHUNK_IO;
        }
    }
    mm_owned_block_clear(&block);
    return status;
}

static int can_decode(const MMChunkPayloadServices *s)
{
    return s->decode || (s->handles && s->handles->decode);
}

static int visit_payload(const MMChunkPayloadServices *s, void *archive, MMU32 type, MMU32 number,
                          int decode_payload, MMReadReceiver receive, void *context, int *result)
{
    MMOwnedBlock block;
    MMBlockIO io;
    MMReadStream stream;
    int opened, status = MM_CHUNK_BAD_FILE;
    if (!s || !s->locate || (decode_payload && !can_decode(s)) || !archive || !receive || !result ||
        mm_owned_block_init(&block, s->handles, s->files) != MM_DATA_OK)
        return MM_CHUNK_BAD_FILE;
    opened = mm_chunk_payload_bind_block(s, archive, type, number, &block);
    if (opened == MM_CHUNK_PAYLOAD_MISSING)
        return MM_CHUNK_NOT_FOUND;
    if (opened == MM_CHUNK_PAYLOAD_OK &&
        (decode_payload ? mm_owned_block_decoded_stream(&block, s->decode_context, s->decode, &io, &stream)
                        : mm_owned_block_stored_stream(&block, &io, &stream)) == MM_DATA_OK)
    {
        *result = receive(context, &stream);
        status = MM_CHUNK_OK;
    }
    mm_owned_block_clear(&block);
    return status;
}

int mm_chunk_read_payload(const MMChunkPayloadServices *s, void *archive, MMU32 type,
                          MMU32 number, MMReadReceiver receive, void *context, int *result)
{
    return visit_payload(s, archive, type, number, 1, receive, context, result);
}

int mm_chunk_visit_stored(const MMChunkPayloadServices *s, void *archive, MMU32 type,
                          MMU32 number, MMReadReceiver receive, void *context, int *result)
{
    return visit_payload(s, archive, type, number, 0, receive, context, result);
}

int mm_chunk_read_stored(const MMChunkPayloadServices *s, void *archive, MMU32 type,
                         MMU32 number, void *bytes, MMU32 count)
{
    MMOwnedBlock block;
    MMBlockIO io;
    int located, ok;
    if (!s || !s->locate || !archive || mm_owned_block_init(&block, s->handles, s->files) != MM_DATA_OK)
        return 0;
    located = mm_chunk_payload_bind_block(s, archive, type, number, &block);
    ok = located == MM_CHUNK_PAYLOAD_OK && mm_owned_block_io(&block, &io) == MM_DATA_OK &&
         mm_block_read(&io, 0, bytes, count, 1) == MM_DATA_OK;
    mm_owned_block_clear(&block);
    return ok;
}

int mm_chunk_payload_cache_init(MMChunkPayloadCache *cache, const MMChunkPayloadServices *s)
{
    if (!cache || !s || !s->locate || !can_decode(s) ||
        mm_owned_block_init(&cache->block, s->handles, s->files) != MM_DATA_OK)
        return MM_CHUNK_PAYLOAD_INVALID;
    cache->services = s;
    cache->position = (size_t)-1;
    return MM_CHUNK_PAYLOAD_OK;
}

int mm_chunk_payload_cache_clear(MMChunkPayloadCache *cache)
{
    if (!cache)
        return MM_CHUNK_PAYLOAD_INVALID;
    cache->position = (size_t)-1;
    return mm_owned_block_clear(&cache->block) == MM_DATA_OK ?
               MM_CHUNK_PAYLOAD_OK : MM_CHUNK_PAYLOAD_INVALID;
}

MMU32 mm_chunk_packed_decoded_length(const unsigned char header[8])
{
    return ((MMU32)header[4] << 24) | ((MMU32)header[5] << 16) | ((MMU32)header[6] << 8) | header[7];
}

static int check_packed_length(MMOwnedBlock *block, MMU32 limit)
{
    MMBlockIO io;
    unsigned char header[8];
    MMU32 decoded;
    if (mm_owned_block_io(block, &io) != MM_DATA_OK ||
        mm_block_read(&io, 0, header, sizeof(header), 1) != MM_DATA_OK)
        return MM_CHUNK_PAYLOAD_BAD_HEADER;
    decoded = mm_chunk_packed_decoded_length(header);
    return decoded > limit || io.view.length > limit ? MM_CHUNK_PAYLOAD_LIMIT : MM_CHUNK_PAYLOAD_OK;
}

int mm_chunk_payload_cache_load(MMChunkPayloadCache *cache, void *archive, size_t position,
                                const MMChunkEntry *entry, MMU32 limit,
                                const MMChunkPayloadCacheCallbacks *callbacks)
{
    const MMChunkPayloadServices *s;
    int status;
    if (!cache || !cache->services || !archive || !entry || position == (size_t)-1)
        return MM_CHUNK_PAYLOAD_INVALID;
    if (cache->position == position)
        return MM_CHUNK_PAYLOAD_OK;

    s = cache->services;
    cache->position = (size_t)-1;
    if (callbacks && callbacks->invalidate)
        callbacks->invalidate(callbacks->context);
    if (mm_chunk_payload_cache_clear(cache) != MM_CHUNK_PAYLOAD_OK)
        return MM_CHUNK_PAYLOAD_INVALID;

    status = mm_chunk_payload_bind_block(s, archive, entry->type, entry->number, &cache->block);
    if (status == MM_CHUNK_PAYLOAD_OK && (entry->flags & MM_CHUNK_PACKED))
        status = check_packed_length(&cache->block, limit);
    if (status == MM_CHUNK_PAYLOAD_OK &&
        mm_owned_block_code(&cache->block, 0, s->decode_context, s->decode, NULL) != MM_DATA_OK)
        status = MM_CHUNK_PAYLOAD_DECODE_FAILED;
    if (status == MM_CHUNK_PAYLOAD_OK && callbacks && callbacks->accept &&
        !callbacks->accept(callbacks->context))
        status = MM_CHUNK_PAYLOAD_INVALID;
    if (status == MM_CHUNK_PAYLOAD_OK)
        cache->position = position;
    else
        mm_chunk_payload_cache_clear(cache);
    return status;
}

int mm_chunk_payload_cache_stream(MMChunkPayloadCache *cache, MMBlockIO *io, MMReadStream *stream)
{
    return cache && cache->position != (size_t)-1 && payload_stream(&cache->block, io, stream);
}

int mm_chunk_packed_decode(const void *input, MMU32 bytes, void *output, MMU32 capacity, MMI32 *written)
{
    return mm_codec_registry_code(NULL, 0, input, bytes, output, capacity, written, NULL);
}

typedef union ChunkHandlePrefix
{
    MMHandleState state;
    void *pointer;
    double scalar;
} ChunkHandlePrefix;

static const MMHandleLayout handle_layout = {sizeof(ChunkHandlePrefix), MM_STORAGE_LIMIT, 0, 0, 0};

static int allocate_handle(void *context, MMU32 bytes, void **out)
{
    (void)context;
    return mm_handle_allocate(&handle_layout, NULL, out, bytes, 0, 0);
}

static void release_handle(void *context, void *handle)
{
    (void)context;
    mm_handle_free(&handle_layout, NULL, &handle);
}

static MMU32 handle_size(void *context, void *handle)
{
    (void)context;
    return mm_handle_size(&handle_layout, NULL, handle);
}

static void *lock_handle(void *context, void *handle)
{
    (void)context;
    return mm_handle_lock(&handle_layout, NULL, handle);
}

static void unlock_handle(void *context, void *handle)
{
    (void)context;
    mm_handle_unlock(&handle_layout, NULL, handle);
}

static int resize_handle(void *context, void **handle, MMU32 bytes)
{
    (void)context;
    return mm_handle_resize(&handle_layout, NULL, handle, bytes, 0, 0);
}

static int decode_handle_bytes(void *context, const void *input, MMU32 bytes, void *out, MMU32 capacity, MMI32 *written)
{
    (void)context;
    return mm_chunk_packed_decode(input, bytes, out, capacity, written) == MM_DATA_OK;
}

static int decode_handle(void *context, void **owned)
{
    (void)context;
    return mm_handle_code(mm_chunk_handle_services(), owned, NULL, decode_handle_bytes, NULL) == MM_DATA_OK;
}

const MMHandleServices *mm_chunk_handle_services(void)
{
    static const MMHandleServices handles = {NULL, allocate_handle, release_handle, handle_size,
                                             lock_handle, unlock_handle, resize_handle, decode_handle};
    return &handles;
}

int mm_chunk_stored_slice(const MMReadStream *stream, const MMChunkHeader *header, const MMChunkEntry *entry,
                          MMReadSlice *slice)
{
    return mm_chunk_stored_extent(header, entry) && mm_read_slice_init(slice, stream, entry->offset, entry->bytes);
}

int mm_chunk_payload_open(const MMReadStream *stream, const MMChunkHeader *header, const MMChunkEntry *entry,
                          MMU32 exact_size, MMU32 max_packed_bytes, MMChunkStreamPayload *payload)
{
    MMU32 bytes = entry->bytes;
    unsigned char *packed;
    MMI32 expected, written;
    int status;
    payload->decoded = NULL;
    if (!mm_chunk_stored_slice(stream, header, entry, &payload->slice))
        return MM_CHUNK_BAD_FILE;
    payload->stream = &payload->slice.stream;
    if (!(entry->flags & MM_CHUNK_PACKED))
        return !exact_size || bytes == exact_size ? MM_CHUNK_OK : MM_CHUNK_BAD_FILE;
    if (bytes <= 8 || bytes >= MM_STORAGE_LIMIT || bytes > max_packed_bytes || (size_t)bytes != bytes)
        return MM_CHUNK_BAD_FILE;
    packed = (unsigned char *)malloc((size_t)bytes);
    if (!packed)
        return MM_CHUNK_MEMORY;
    if (!mm_read_exact(payload->stream, 0, packed, (size_t)bytes))
        status = MM_CHUNK_IO;
    else if (mm_chunk_packed_decode(packed, bytes, NULL, 0, &expected) != MM_DATA_OK ||
             (MMU32)(size_t)expected != (MMU32)expected || (MMU32)expected > max_packed_bytes ||
             (exact_size && (MMU32)expected != exact_size))
        status = MM_CHUNK_BAD_FILE;
    else if (!(payload->decoded = (unsigned char *)malloc((size_t)expected)))
        status = MM_CHUNK_MEMORY;
    else if (mm_chunk_packed_decode(packed, bytes, payload->decoded, (MMU32)expected, &written) != MM_DATA_OK)
    {
        free(payload->decoded);
        payload->decoded = NULL;
        status = MM_CHUNK_BAD_FILE;
    }
    else
    {
        mm_memory_stream_init(&payload->memory, payload->decoded, (size_t)written);
        payload->stream = &payload->memory.stream;
        status = MM_CHUNK_OK;
    }
    free(packed);
    return status;
}

static int child_ordered(const MMChunkAccess *access, MMU32 parent, MMU32 count)
{
    MMChunkChild child, previous = {0};
    MMU32 i;
    for (i = 0; i < count; ++i)
    {
        if (mm_chunk_child_at(access, parent, i, &child) != MM_CHUNK_OK ||
            (i && (child.slot < previous.slot ||
                   (child.slot == previous.slot && (child.type < previous.type ||
                       (child.type == previous.type && child.number <= previous.number))))))
            return 0;
        previous = child;
    }
    return 1;
}

MMChunkArchiveResult mm_chunk_archive_validate(const MMReadStream *stream, const MMChunkPolicy *policy,
                                               MMU32 max_packed_bytes, int allow_empty)
{
    MMChunkIndex *index;
    MMChunkAccess access;
    MMChunkEntry entry;
    MMChunkStreamPayload payload;
    const MMChunkHeader *header;
    MMChunkArchiveResult result = MM_CHUNK_ARCHIVE_INDEX;
    MMU32 position, remaining;
    unsigned char first;
    int readable;
    if (mm_chunk_index_open(stream, policy, &index) != MM_CHUNK_OK)
        return result;
    access = mm_chunk_index_access(index);
    header = mm_chunk_index_header(index);
    remaining = header->index_offset - MM_CHUNK_PREFIX_BYTES;
    if ((!access.count && !allow_empty) || !mm_chunk_keys_ordered(&access))
        goto done;
    if (mm_chunk_validate_graph(&access, policy->expanded_runtime ? MM_STORAGE_LIMIT : 65535U) != MM_CHUNK_OK)
    {
        result = MM_CHUNK_ARCHIVE_GRAPH;
        goto done;
    }
    for (position = 0; position < access.count; ++position)
    {
        if (mm_chunk_at(&access, position, &entry) != MM_CHUNK_OK)
        {
            result = MM_CHUNK_ARCHIVE_INDEX;
            goto done;
        }
        if (!child_ordered(&access, position, entry.child_count))
        {
            result = MM_CHUNK_ARCHIVE_GRAPH;
            goto done;
        }
        result = MM_CHUNK_ARCHIVE_PAYLOAD;
        if (entry.bytes > remaining ||
            mm_chunk_payload_open(stream, header, &entry, 0, max_packed_bytes, &payload) != MM_CHUNK_OK)
            goto done;
        remaining -= entry.bytes;
        readable = !payload.stream->length || mm_read_exact(payload.stream, 0, &first, 1);
        free(payload.decoded);
        if (!readable)
            goto done;
    }
    result = MM_CHUNK_ARCHIVE_OK;
done:
    mm_chunk_index_close(index);
    return result;
}

int mm_chunk_storage_allocate(const MMChunkStoragePolicy *policy,
                                    const MMChunkStorageServices *services, MMU32 bytes, int force_extra,
                                    MMChunkLocation *output)
{
    MMChunkLocation location;
    int extra;
    if (!policy || !services || !services->file || !services->create_extra || !services->reserve || !output ||
        bytes > policy->max_bytes)
        return MM_CHUNK_BAD_FILE;
    extra = bytes && (force_extra || policy->add_to_extra);
    if (extra && !services->file(services->context, 1) && !services->create_extra(services->context))
        return MM_CHUNK_IO;
    if (!extra && bytes && policy->free_map_unread)
        return MM_CHUNK_BAD_FILE;
    location.file = services->file(services->context, extra);
    location.bytes = bytes;
    location.flags = extra ? 1 : 0;
    location.offset = 0;
    if (bytes && !services->reserve(services->context, extra, bytes, &location.offset))
        return MM_CHUNK_IO;
    *output = location;
    return MM_CHUNK_OK;
}
int mm_chunk_storage_cache(const MMChunkStoragePolicy *policy, const MMChunkStorageServices *services,
                                 MMU32 position, MMChunkLocation *output)
{
    MMChunkEntry entry;
    MMChunkLocation source, destination;
    int result;
    if (!policy || !services || !services->file || !services->entry || !services->cache_place || !services->copy ||
        !services->release_space)
        return MM_CHUNK_BAD_FILE;
    services->entry(services->context, position, &entry);
    if ((entry.flags & 1) || !entry.bytes)
    {
        destination.file = services->file(services->context, 1);
        destination.offset = entry.offset;
        destination.bytes = entry.bytes;
        destination.flags = 1;
    }
    else
    {
        if (services->trace)
            services->trace(services->context, MM_STORAGE_CACHE, &entry);
        source.file = services->file(services->context, 0);
        source.offset = entry.offset;
        source.bytes = entry.bytes;
        source.flags = 0;
        result = mm_chunk_storage_allocate(policy, services, entry.bytes, 1, &destination);
        if (result != MM_CHUNK_OK)
            return result;
        if (!services->copy(services->context, &source, &destination))
        {
            services->release_space(services->context, 1, destination.offset, destination.bytes);
            return MM_CHUNK_IO;
        }
        services->cache_place(services->context, position, destination.offset);
    }
    if (output)
    {
        *output = destination;
        if (services->trace)
        {
            services->entry(services->context, position, &entry);
            services->trace(services->context, MM_STORAGE_FETCH_EXTRA, &entry);
        }
    }
    return MM_CHUNK_OK;
}
int mm_chunk_storage_fetch(const MMChunkStoragePolicy *policy, const MMChunkStorageServices *services,
                                 MMU32 position, MMChunkLocation *output)
{
    MMChunkEntry entry;
    MMChunkLocation location;
    if (!policy || !services || !services->entry || !services->file || !output)
        return MM_CHUNK_BAD_FILE;
    if (policy->read_from_extra &&
        mm_chunk_storage_cache(policy, services, position, output) == MM_CHUNK_OK)
        return MM_CHUNK_OK;
    services->entry(services->context, position, &entry);
    location.file = services->file(services->context, (entry.flags & 1) != 0);
    location.offset = entry.offset;
    location.bytes = entry.bytes;
    location.flags = entry.flags & 1;
    *output = location;
    if (services->trace)
        services->trace(services->context, MM_STORAGE_FETCH_DIRECT, &entry);
    return MM_CHUNK_OK;
}
