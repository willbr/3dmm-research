/* Chunk metadata converted from Kauai chunk.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/chunk_metadata.h"
#include "mm/string_wire.h"
#include <string.h>

void mm_chunk_type_label(MMU32 type, char text[MM_CHUNK_TYPE_LABEL_CAPACITY])
{
    unsigned i;
    for (i = 0; i < 4; ++i)
    {
        const unsigned byte = (type >> (24 - 8 * i)) & 255;
        text[i] = (byte >= 32 && byte < 127) ? (char)byte : '.';
    }
    text[MM_CHUNK_TYPE_LABEL_CAPACITY - 1] = 0;
}

void mm_chunk_identity(MMU32 type, MMU32 number, char text[MM_CHUNK_IDENTITY_CAPACITY])
{
    static const char hex[] = "0123456789abcdef";
    unsigned i;
    mm_chunk_type_label(type, text);
    memcpy(text + 4, " / ", 3);
    for (i = 0; i < 8; ++i)
        text[7 + i] = hex[(number >> (28 - 4 * i)) & 15];
    text[MM_CHUNK_IDENTITY_CAPACITY - 1] = 0;
}

static MMArray runtime_view(MMChunkRuntime *runtime)
{
    MMArray view;
    memset(&view, 0, sizeof(view));
    view.storage = &runtime->storage;
    view.width = sizeof(MMChunkRuntimeEntry);
    view.count = runtime->count;
    view.free_count = -1;
    return view;
}
int mm_chunk_runtime_init(MMChunkRuntime *runtime, const MMStorageAllocator *allocator)
{
    if (!runtime || mm_storage_init(&runtime->storage, allocator) != MM_STORAGE_OK)
        return MM_CHUNK_BAD_FILE;
    runtime->storage.min_grow[0] = 128;
    runtime->count = 0;
    runtime->created = 0;
    return MM_CHUNK_OK;
}
int mm_chunk_runtime_dispose(MMChunkRuntime *runtime)
{
    if (!runtime || mm_storage_dispose(&runtime->storage) != MM_STORAGE_OK)
        return MM_CHUNK_BAD_FILE;
    runtime->count = 0;
    runtime->created = 0;
    return MM_CHUNK_OK;
}
int mm_chunk_runtime_swap(MMChunkRuntime *a, MMChunkRuntime *b)
{
    MMChunkRuntime saved;
    if (!a || !b || a->storage.buffers[0].locks || a->storage.buffers[1].locks || b->storage.buffers[0].locks ||
        b->storage.buffers[1].locks)
        return MM_CHUNK_BAD_FILE;
    saved = *a;
    *a = *b;
    *b = saved;
    return MM_CHUNK_OK;
}
int mm_chunk_runtime_at(const MMChunkRuntime *runtime, MMU32 position, MMChunkRuntimeEntry *entry)
{
    if (!runtime || !entry || position >= runtime->count || !runtime->storage.buffers[0].data ||
        runtime->count > runtime->storage.buffers[0].capacity / sizeof(*entry))
        return MM_CHUNK_BAD_FILE;
    memcpy(entry, runtime->storage.buffers[0].data + position * sizeof(*entry), sizeof(*entry));
    return MM_CHUNK_OK;
}
static int runtime_find(const MMChunkRuntime *runtime, MMU32 type, MMU32 number, MMU32 *position,
                        MMChunkRuntimeEntry *out)
{
    MMU32 low = 0, high = runtime->count, middle;
    MMChunkRuntimeEntry entry;
    while (low < high)
    {
        middle = low + (high - low) / 2;
        if (mm_chunk_runtime_at(runtime, middle, &entry) != MM_CHUNK_OK)
            return -1;
        if (entry.type < type || (entry.type == type && entry.number < number))
            low = middle + 1;
        else if (entry.type > type || entry.number > number)
            high = middle;
        else
        {
            *position = middle;
            if (out)
                *out = entry;
            return 1;
        }
    }
    *position = low;
    return 0;
}
MMI32 mm_chunk_runtime_get(const MMChunkRuntime *runtime, MMU32 type, MMU32 number)
{
    MMChunkRuntimeEntry entry;
    MMU32 position;
    return runtime && runtime_find(runtime, type, number, &position, &entry) == 1 ? entry.runtime : 0;
}
int mm_chunk_runtime_set(MMChunkRuntime *runtime, MMU32 type, MMU32 number, MMI32 value)
{
    MMArray view;
    MMChunkRuntimeEntry entry;
    MMU32 position;
    int found, result;
    if (!runtime)
        return MM_CHUNK_BAD_FILE;
    found = runtime_find(runtime, type, number, &position, &entry);
    if (found < 0)
        return MM_CHUNK_BAD_FILE;
    view = runtime_view(runtime);
    if (found)
    {
        if (!value)
        {
            mm_array_delete(&view, position, 1);
            runtime->count = view.count;
        }
        else
        {
            entry.runtime = value;
            memcpy(runtime->storage.buffers[0].data + position * sizeof(entry), &entry, sizeof(entry));
        }
        return MM_CHUNK_OK;
    }
    if (!value)
        return MM_CHUNK_OK;
    if (!runtime->created)
    {
        if (mm_array_reserve(&view, 1, 0) != MM_STORAGE_OK)
            return MM_CHUNK_MEMORY;
        runtime->created = 1;
    }
    entry.type = type;
    entry.number = number;
    entry.runtime = value;
    result = mm_array_insert(&view, position, &entry, 1);
    if (result != MM_STORAGE_OK)
        return MM_CHUNK_MEMORY;
    runtime->count = view.count;
    return MM_CHUNK_OK;
}
static int name_range(const MMChunkNames *names, MMU32 position, MMU32 *offset, MMU32 *bytes)
{
    MMChunkEntry entry;
    if (!names || !names->count || !names->entry || !names->pin || !names->unpin ||
        position >= names->count(names->context) || !names->entry(names->context, position, &entry) ||
        entry.child_count > entry.variable_bytes / 12)
        return 0;
    *offset = entry.child_count * 12;
    *bytes = entry.variable_bytes - *offset;
    return *bytes <= names->max_bytes;
}
int mm_chunk_name_encode(const MMStringValue *value, int encoding, void *wire, MMU32 capacity, MMChunkNameValue *out)
{
    const unsigned short order = 1;
    MMStringWire name = {0};
    MMChunkNameValue encoded = {NULL, 0, 0};
    MMU32 size;
    name.buffer = value->buffer;
    name.unit = value->unit;
    name.current_encoding = encoding;
    name.native_big_endian = *(const unsigned char *)&order == 0;
    size = mm_string_wire_size(&name);
    if (!size)
        return 0;
    encoded.characters = (size - 2) / name.unit - 2;
    if (encoded.characters)
    {
        if (!mm_string_wire_get(&name, wire, capacity))
            return 0;
        encoded.wire = wire;
        encoded.bytes = size;
    }
    *out = encoded;
    return 1;
}

int mm_chunk_name_set(const MMChunkNames *names, MMU32 position, const MMChunkNameValue *value)
{
    MMU32 offset, old_bytes, bytes;
    unsigned char *data;
    if (!name_range(names, position, &offset, &old_bytes) || !names->insert || !names->erase)
        return MM_CHUNK_BAD_FILE;
    bytes = value && value->characters ? value->bytes : 0;
    if (bytes > names->max_bytes || (bytes && !value->wire) || (value && value->characters && !bytes))
        return MM_CHUNK_BAD_FILE;
    if (old_bytes > bytes)
        names->erase(names->context, position, offset, old_bytes - bytes);
    else if (old_bytes < bytes && !names->insert(names->context, position, offset, bytes - old_bytes))
        return MM_CHUNK_MEMORY;
    if (bytes)
    {
        data = (unsigned char *)names->pin(names->context, position);
        if (!data)
            return MM_CHUNK_BAD_FILE;
        memcpy(data + offset, value->wire, bytes);
        names->unpin(names->context);
    }
    return MM_CHUNK_OK;
}
int mm_chunk_name_set_key(const MMChunkEdit *edit, const MMChunkNames *names, MMU32 type, MMU32 number,
                          const MMChunkNameValue *value)
{
    MMChunkAccess access = mm_chunk_edit_access(edit);
    MMU32 position;
    int status;
    if (!edit || !edit->reset_runtime)
        return MM_CHUNK_BAD_FILE;
    status = mm_chunk_find(&access, type, number, &position);
    if (status == MM_CHUNK_OK)
    {
        status = mm_chunk_name_set(names, position, value);
        if (status == MM_CHUNK_OK)
            edit->reset_runtime(edit->context, type, number);
    }
    return status;
}
int mm_chunk_name_get(const MMChunkNames *names, MMU32 position, const MMChunkNameDecoder *decoder)
{
    MMU32 offset, bytes;
    const unsigned char *data;
    if (!decoder || !decoder->decode || !decoder->clear || !decoder->characters)
        return 0;
    if (!name_range(names, position, &offset, &bytes) || !bytes)
    {
        decoder->clear(decoder->context);
        return 0;
    }
    data = (const unsigned char *)names->pin(names->context, position);
    if (!data)
    {
        decoder->clear(decoder->context);
        return 0;
    }
    if (!decoder->decode(decoder->context, data + offset, bytes))
        decoder->clear(decoder->context);
    names->unpin(names->context);
    return decoder->characters(decoder->context) > 0;
}
