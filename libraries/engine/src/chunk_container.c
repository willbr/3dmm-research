/* Container construction converted from Kauai chunk.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/chunk_container.h"
#include "mm/chunk_context.h"
#include "mm/chunk_forest.h"
#include "chunk_owner_file.h"
#include "mm/file_ops.h"
#include <string.h>
void *mm_chunk_construct_forest(const MMForestConstruction *s, void *source, MMU32 offset,
                                      MMU32 bytes, int copy)
{
    const MMChunkLink *link;
    MMChunkOwnerRead *reader;
    MMChunkOwnerStorage *storage;
    const MMBlockFileServices *blocks;
    MMChunkOwner *owner;
    MMBlockFileView view;
    MMReadStream stream;
    if (!s || !source || !s->allocate || !s->release || offset > 0x7fffffffUL ||
        bytes > 0x7fffffffUL - offset)
        return NULL;
    link = s->allocate(s->context);
    if (!link)
        return NULL;
    reader = link->reader;
    storage = reader->storage;
    blocks = storage->block_files;
    owner = storage->owner;
    if (!blocks || (copy ? !blocks->create_temp : !blocks->retain) ||
        mm_chunk_reader_create_index(reader) != MM_CHUNK_OK)
        goto fail;
    if (copy)
    {
        owner->files.main_file = blocks->create_temp(blocks->context);
        if (!owner->files.main_file ||
            !mm_chunk_owner_file_resize(&storage->io, owner->files.main_file, MM_CHUNK_PREFIX_BYTES))
            goto fail;
        owner->files.main_end = MM_CHUNK_PREFIX_BYTES;
    }
    else
    {
        blocks->retain(blocks->context, source);
        owner->files.main_file = source;
        owner->files.main_end = offset + bytes;
        owner->files.invalid_main = 1;
        owner->add_to_extra = 1;
    }
    stream = mm_chunk_owner_file_stream(storage, source, &view);
    if (mm_chunk_reader_import_forest(reader, &stream, source, offset, bytes, copy) != MM_CHUNK_OK)
        goto fail;
    if (s->finish)
        s->finish(s->context, link->owner);
    return link->owner;
fail:
    s->release(s->context, link->owner);
    return NULL;
}

void *mm_chunk_construct_forest_from_chunk(const MMForestConstruction *services, const MMChunkOwnerRead *reader,
                                          MMU32 type, MMU32 number, int copy)
{
    const MMChunkPayloadServices *payloads = &reader->payloads;
    MMBlockFile extent;
    MMOwnedBlock block;
    void *archive;
    int packed, ok;
    if (!mm_chunk_owner_locate(reader->storage, type, number, &extent, &packed))
        return NULL;
    if (!packed)
        return mm_chunk_construct_forest(services, extent.file, extent.offset, extent.length, copy);
    if (mm_owned_block_init(&block, payloads->handles, payloads->files) != MM_DATA_OK)
        return NULL;
    ok = mm_owned_block_set_file(&block, &extent, 1) == MM_DATA_OK &&
         mm_owned_block_code(&block, 0, payloads->decode_context, payloads->decode, NULL) == MM_DATA_OK &&
         mm_owned_block_materialize(&block, 0, &extent) == MM_DATA_OK;
    mm_owned_block_clear(&block);
    if (!ok || !extent.file)
        return NULL;
    archive = mm_chunk_construct_forest(services, extent.file, extent.offset, extent.length, 0);
    payloads->files->release(payloads->files->context, extent.file);
    return archive;
}
static void issue(const MMChunkConstruction *services, int kind)
{
    if (services->issue)
        services->issue(services->context, kind);
}
void *mm_chunk_construct(const MMChunkConstruction *services, void *name, MMU32 flags, int create)
{
    const MMRegisteredFile *file;
    const MMChunkLink *link;
    MMChunkOwnerRead *reader;
    MMChunkOwnerStorage *storage;
    int error = create ? MM_CONTAINER_CREATE_FAILED : MM_CONTAINER_OPEN_FAILED;
    if (!services || !services->files || !services->archives || !services->allocate || !services->retain ||
        !services->release)
        return NULL;
    if (create)
        flags |= MM_CHUNK_WRITE;
    file = mm_file_ops_find(services->files, name);
    link = file ? mm_chunk_context_find(services->archives, file->object, services->extra_collision) : NULL;
    if (link)
    {
        if (create)
        {
            issue(services, MM_CONTAINER_ALREADY_OPEN);
            issue(services, error);
            return NULL;
        }
        if (mm_chunk_owner_registered_options(link->reader->storage, file, flags, 0xffffffffUL) != MM_CHUNK_OK)
            return NULL;
        services->retain(services->context, link->owner);
        return link->owner;
    }
    link = services->allocate(services->context);
    if (!link)
        goto fail;
    reader = link->reader;
    storage = reader->storage;
    if (create && mm_chunk_reader_create_index(reader) != MM_CHUNK_OK)
        goto fail;
    file = create ? mm_file_ops_create(services->files, name, mm_chunk_file_flags(flags)) :
                    mm_file_ops_open(services->files, name, mm_chunk_file_flags(flags));
    if (!file)
        goto fail;
    storage->owner->files.main_file = file->object;
    if (create)
    {
        if (!mm_chunk_owner_file_resize(&storage->io, file->object, MM_CHUNK_PREFIX_BYTES))
            goto fail;
        storage->owner->files.main_end = MM_CHUNK_PREFIX_BYTES;
    }
    else if (mm_chunk_reader_read_index(reader) != MM_CHUNK_OK || mm_chunk_reader_validate_index(reader) != MM_CHUNK_OK)
        goto fail;
    if (mm_chunk_owner_registered_options(storage, file, flags, 0xffffffffUL) != MM_CHUNK_OK)
        issue(services, MM_CONTAINER_INITIAL_OPTIONS);
    if (services->finish)
        services->finish(services->context, link->owner, create != 0);
    return link->owner;
fail:
    if (link)
        services->release(services->context, link->owner);
    issue(services, error);
    return NULL;
}
void *mm_chunk_construct_temp(const MMChunkConstruction *services, void *basis, void *scratch)
{
    if (!services || !services->files || !scratch)
        return NULL;
    if (mm_file_ops_temp_name(services->files, basis, scratch))
        return mm_chunk_construct(services, scratch, MM_CHUNK_TEMP, 1);
    issue(services, MM_CONTAINER_CREATE_FAILED);
    return NULL;
}
int mm_chunk_dispose(MMChunkReopenState *state, MMChunkRuntime *runtime,
                           const MMChunkDisposal *services)
{
    MMChunkReopenState old;
    if (!state || !services || !services->release_file || !services->release_index || !services->publish)
        return MM_CHUNK_BAD_FILE;
    if (runtime && (runtime->storage.buffers[0].locks || runtime->storage.buffers[1].locks))
        return MM_CHUNK_BAD_FILE;
    if ((state->main_map && (state->main_map->storage.buffers[0].locks || state->main_map->storage.buffers[1].locks)) ||
        (state->extra_map &&
         (state->extra_map->storage.buffers[0].locks || state->extra_map->storage.buffers[1].locks)))
        return MM_CHUNK_BAD_FILE;
    old = *state;
    memset(state, 0, sizeof(*state));
    services->publish(services->context, state);
    if (old.main_file)
        services->release_file(services->context, old.main_file);
    mm_free_map_close(old.main_map);
    if (old.extra_file)
        services->release_file(services->context, old.extra_file);
    mm_free_map_close(old.extra_map);
    if (old.index)
        services->release_index(services->context, old.index);
    if (runtime && mm_chunk_runtime_dispose(runtime) != MM_CHUNK_OK)
        return MM_CHUNK_BAD_FILE;
    return MM_CHUNK_OK;
}
