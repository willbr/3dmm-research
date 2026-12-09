/* Converted from Kauai kidspace_descriptor.cpp, kidspace.cpp, cursor_data.cpp and chcm.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/studio_resource.h"
#include "mm/collections.h"
#include "mm/script_kidspace.h"
#include <stdlib.h>
#include <string.h>

enum { KIDSPACE_HEADER = 8, KIDSPACE_LOCATION = 16, KIDSPACE_CURSOR = 28, CURSOR_RECORD = 8 };

static MMU32 word(const unsigned char *p, int big)
{
    if (big)
        return ((MMU32)p[0] << 24) | ((MMU32)p[1] << 16) | ((MMU32)p[2] << 8) | p[3];
    return p[0] | ((MMU32)p[1] << 8) | ((MMU32)p[2] << 16) | ((MMU32)p[3] << 24);
}

static MMI32 signed_word(const unsigned char *p, int big)
{
    MMU32 value = word(p, big);
    return value <= 0x7fffffffUL ? (MMI32)value : -1 - (MMI32)(0xffffffffUL - value);
}

static int record_order(const unsigned char *p)
{
    if (p[0] == 0 && p[1] == 1)
        return 1;
    return p[0] == 1 && p[1] == 0 ? 0 : -1;
}

int mm_kidspace_read(MMKidspaceDescriptor *descriptor, const MMReadStream *stream, const MMStorageAllocator *allocator)
{
    unsigned char header[KIDSPACE_HEADER];
    const unsigned char *records;
    MMU32 remaining, offset;
    int big;
    if (stream->length < KIDSPACE_HEADER + KIDSPACE_LOCATION || stream->length % 4 ||
        !mm_read_exact(stream, 0, header, sizeof(header)))
        return 0;
    big = record_order(header);
    if (big < 0)
        return 0;
    if (mm_storage_init(&descriptor->storage, allocator) != MM_STORAGE_OK)
        return 0;
    remaining = stream->length - KIDSPACE_HEADER;
    if (mm_storage_read(&descriptor->storage, stream, KIDSPACE_HEADER, remaining, 0) != MM_STORAGE_OK)
        goto fail;
    records = descriptor->storage.buffers[0].data;
    for (offset = 0; remaining >= KIDSPACE_LOCATION; offset += KIDSPACE_LOCATION)
    {
        remaining -= KIDSPACE_LOCATION;
        if (!word(records + offset, big))
        {
            if (remaining % KIDSPACE_CURSOR)
                break;
            descriptor->kind = signed_word(header + 4, big);
            descriptor->locations = offset / KIDSPACE_LOCATION + 1;
            descriptor->cursors = remaining / KIDSPACE_CURSOR;
            descriptor->big_endian = big;
            return 1;
        }
    }
fail:
    mm_storage_dispose(&descriptor->storage);
    return 0;
}

static enum MMKidspaceRepresentationStatus load_representation(MMResourceCache *cache, MMU32 type, MMU32 number,
                                                               MMReadReceiver receive, void *out)
{
    int read;
    if (mm_resource_cache_visit_payload(cache, type, number, NULL, NULL, receive, out, &read) != MM_CHUNK_OK)
        return MM_KIDSPACE_REP_UNAVAILABLE;
    return (enum MMKidspaceRepresentationStatus)read;
}

static int read_fill(void *out, const MMReadStream *stream)
{
    unsigned char wire[36];
    MMKidspaceFill *fill = (MMKidspaceFill *)out;
    int big;
    if (stream->length != sizeof(wire) || !mm_read_exact(stream, 0, wire, sizeof(wire)))
        return MM_KIDSPACE_REP_UNAVAILABLE;
    big = record_order(wire);
    if (big < 0)
        return MM_KIDSPACE_REP_BAD_RECORD;
    fill->rect.left = signed_word(wire + 4, big);
    fill->rect.top = signed_word(wire + 8, big);
    fill->rect.right = signed_word(wire + 12, big);
    fill->rect.bottom = signed_word(wire + 16, big);
    fill->foreground = signed_word(wire + 20, big);
    fill->background = signed_word(wire + 24, big);
    memcpy(fill->pattern, wire + 28, sizeof(fill->pattern));
    return MM_KIDSPACE_REP_READY;
}

enum MMKidspaceRepresentationStatus mm_kidspace_fill_load(MMResourceCache *cache, MMU32 type, MMU32 number,
                                                          MMKidspaceFill *fill)
{
    return load_representation(cache, type, number, read_fill, fill);
}

static short tile_word(const unsigned char *p, int big)
{
    unsigned word = big ? ((unsigned)p[0] << 8) | p[1] : ((unsigned)p[1] << 8) | p[0];
    return word <= 0x7fffU ? (short)word : (short)(-1 - (MMI32)(0xffffU - word));
}

static int valid_tile_axis(const short *part)
{
    short left_flex = part[MM_KIDSPACE_TILE_LEFT_FLEX], right_flex = part[MM_KIDSPACE_TILE_RIGHT_FLEX];
    short left_inc = part[MM_KIDSPACE_TILE_LEFT_INCREMENT], right_inc = part[MM_KIDSPACE_TILE_RIGHT_INCREMENT];
    return part[MM_KIDSPACE_TILE_LEFT_BORDER] >= 0 && part[MM_KIDSPACE_TILE_RIGHT_BORDER] >= 0 &&
           part[MM_KIDSPACE_TILE_LEFT] >= 0 && part[MM_KIDSPACE_TILE_RIGHT] >= 0 &&
           left_flex >= 0 && right_flex >= 0 && (left_flex || right_flex) &&
           left_inc >= (left_flex > 0) && left_inc <= left_flex &&
           right_inc >= (right_flex > 0) && right_inc <= right_flex;
}

static MMI32 tile_extent(const short *part)
{
    return (MMI32)part[MM_KIDSPACE_TILE_LEFT] + part[MM_KIDSPACE_TILE_MIDDLE] + part[MM_KIDSPACE_TILE_RIGHT];
}

static int read_tile(void *out, const MMReadStream *stream)
{
    unsigned char wire[4 + 4 * MM_KIDSPACE_TILE_PARTS];
    MMKidspaceTile *tile = (MMKidspaceTile *)out;
    unsigned i;
    int big;
    if (stream->length != sizeof(wire) || !mm_read_exact(stream, 0, wire, sizeof(wire)))
        return MM_KIDSPACE_REP_UNAVAILABLE;
    big = record_order(wire);
    if (big < 0)
        return MM_KIDSPACE_REP_BAD_RECORD;
    for (i = 0; i < MM_KIDSPACE_TILE_PARTS; ++i)
    {
        tile->columns[i] = tile_word(wire + 4 + 2 * i, big);
        tile->rows[i] = tile_word(wire + 4 + 2 * (MM_KIDSPACE_TILE_PARTS + i), big);
    }
    if (!valid_tile_axis(tile->columns) || !valid_tile_axis(tile->rows))
        return MM_KIDSPACE_REP_BAD_RECORD;
    tile->width = tile_extent(tile->columns);
    tile->height = tile_extent(tile->rows);
    return MM_KIDSPACE_REP_READY;
}

enum MMKidspaceRepresentationStatus mm_kidspace_tile_load(MMResourceCache *cache, MMU32 type, MMU32 number,
                                                          MMKidspaceTile *tile)
{
    MMKidspaceTile next;
    MMChunkAccess chunks;
    enum MMKidspaceRepresentationStatus status = load_representation(cache, type, number, read_tile, &next);
    if (status != MM_KIDSPACE_REP_READY)
        return status;
    chunks = mm_resource_cache_chunks(cache);
    if (mm_chunk_link_number(&chunks, type, number, 0, MM_KIDSPACE_TAG_BITMAP, &next.bitmap) != MM_CHUNK_OK)
        return MM_KIDSPACE_REP_MISSING_BITMAP;
    *tile = next;
    return MM_KIDSPACE_REP_READY;
}

enum MMKidspaceSelectionStatus mm_kidspace_rep_select(const MMChunkAccess *chunks, MMU32 descriptor_type,
                                                      MMU32 descriptor_number, MMU32 slot, MMU32 type, int reset,
                                                      const MMKidspaceSelectionServices *host, void *context,
                                                      MMKidspaceRepresentationChoice *choice)
{
    MMU32 parent, row, current_type, current_number;
    MMChunkChild child;
    int status;
    if (slot == 0xffffffffUL || type == MM_KIDSPACE_TAG_ANIMATION ||
        mm_chunk_find(chunks, descriptor_type, descriptor_number, &parent) != MM_CHUNK_OK)
        return MM_KIDSPACE_SELECT_UNAVAILABLE;
    status = mm_chunk_find_child(chunks, parent, slot, 0, 0, &row);
    if (status != MM_CHUNK_OK && status != MM_CHUNK_NOT_FOUND)
        return MM_KIDSPACE_SELECT_UNAVAILABLE;
    for (; mm_chunk_child_at(chunks, parent, row, &child) == MM_CHUNK_OK && child.slot == slot; ++row)
    {
        void *representation;
        if ((type && type != child.type) || child.type == MM_KIDSPACE_TAG_ANIMATION)
            continue;
        if (!reset && host->current(context, &current_type, &current_number) &&
            child.type == current_type && child.number == current_number)
            return MM_KIDSPACE_SELECT_REUSED;
        status = host->load(context, child.type, child.number, &representation);
        if (status < 0)
            return MM_KIDSPACE_SELECT_STOPPED;
        if (status)
        {
            choice->type = child.type;
            choice->number = child.number;
            choice->representation = representation;
            return MM_KIDSPACE_SELECT_LOADED;
        }
    }
    return MM_KIDSPACE_SELECT_UNAVAILABLE;
}

void mm_kidspace_dispose(MMKidspaceDescriptor *descriptor)
{
    mm_storage_dispose(&descriptor->storage);
}

void mm_kidspace_location(const MMKidspaceDescriptor *descriptor, MMI32 parent, MMKidspaceLocation *out)
{
    const unsigned char *row = descriptor->storage.buffers[0].data;
    int big = descriptor->big_endian;
    MMI32 id = signed_word(row, big);
    while (id && id != parent)
    {
        row += KIDSPACE_LOCATION;
        id = signed_word(row, big);
    }
    out->hidPar = id;
    out->xp = signed_word(row + 4, big);
    out->yp = signed_word(row + 8, big);
    out->zp = signed_word(row + 12, big);
}

int mm_kidspace_cursor(const MMKidspaceDescriptor *descriptor, MMU32 flags, MMU32 state, MMKidspaceCursor *out)
{
    const unsigned char *row = descriptor->storage.buffers[0].data + descriptor->locations * KIDSPACE_LOCATION;
    MMU32 i, mask, required, states;
    int big = descriptor->big_endian;
    state = (MMU32)1 << (state & 31);
    for (i = 0; i < descriptor->cursors; ++i, row += KIDSPACE_CURSOR)
    {
        states = word(row + 8, big);
        mask = word(row, big);
        required = word(row + 4, big);
        if ((states & state) && (mask & flags) == required)
        {
            out->grfcustMask = mask;
            out->grfcust = required;
            out->grfbitSno = states;
            out->cnoCurs = word(row + 12, big);
            out->chidScript = word(row + 16, big);
            out->cidDefault = signed_word(row + 20, big);
            out->cnoTopic = word(row + 24, big);
            return 1;
        }
    }
    return 0;
}

struct MMKidspaceOwner
{
    MMKidspaceDescriptor descriptor;
    MMResourceObject binding;
    MMReference references;
    const MMKidspaceOwnerHost *host;
};

static MMResourceObject *kidspace_binding(void *object) { return &((MMKidspaceOwner *)object)->binding; }
static MMReference *kidspace_references(void *object) { return &((MMKidspaceOwner *)object)->references; }

static void kidspace_destroy(void *object)
{
    MMKidspaceOwner *owner = object;
    const MMStorageAllocator *allocator = owner->host ? owner->host->objects : NULL;
    mm_kidspace_dispose(&owner->descriptor);
    mm_resource_object_dispose(owner, mm_kidspace_owner_services());
    if (allocator)
        allocator->release(allocator->context, owner, sizeof(*owner));
    else
        free(owner);
}

static void kidspace_mark(void *object)
{
    MMKidspaceOwner *owner = object;
    if (owner->host && owner->host->mark)
        owner->host->mark(owner);
}

const MMResourceObjectServices *mm_kidspace_owner_services(void)
{
    static const MMResourceObjectServices services = {
        kidspace_binding, kidspace_references, kidspace_destroy, NULL, kidspace_mark};
    return &services;
}

int mm_kidspace_owner_fetch(MMOwnedBlock *block, void **out, MMI32 *bytes, const MMKidspaceOwnerHost *host)
{
    const MMStorageAllocator *allocator = host ? host->objects : NULL;
    MMBlockIO io;
    MMReadStream stream;
    MMKidspaceOwner *owner;
    *bytes = (MMI32)block->view.length;
    if (!out)
        return 1;
    if ((block->view.packed &&
         mm_owned_block_code(block, 0, host ? host->decode_context : NULL, host ? host->decode : NULL, NULL) !=
             MM_DATA_OK) ||
        mm_owned_block_io(block, &io) != MM_DATA_OK || mm_block_io_stream(&io, &stream) != MM_DATA_OK)
        return 0;
    *bytes = (MMI32)block->view.length;
    if (allocator && (!allocator->resize || !allocator->release))
        return 0;
    owner = allocator ? allocator->resize(allocator->context, NULL, 0, sizeof(*owner), MM_STORAGE_NORMAL)
                      : malloc(sizeof(*owner));
    if (!owner)
        return 0;
    memset(owner, 0, sizeof(*owner));
    owner->host = host;
    mm_reference_init(&owner->references);
    mm_resource_object_init(&owner->binding);
    if (!mm_kidspace_read(&owner->descriptor, &stream, host ? host->records : NULL))
    {
        kidspace_destroy(owner);
        return 0;
    }
    *out = owner;
    return 1;
}

const MMKidspaceDescriptor *mm_kidspace_owner_descriptor(const MMKidspaceOwner *owner) { return &owner->descriptor; }
const MMResourceObject *mm_kidspace_owner_binding(const MMKidspaceOwner *owner) { return &owner->binding; }

void mm_kidspace_owner_retain(MMKidspaceOwner *owner)
{
    mm_reference_add(&owner->references);
}

void mm_kidspace_owner_release(MMKidspaceOwner *owner)
{
    if (owner)
        mm_resource_object_release(owner, mm_kidspace_owner_services());
}

void mm_kidspace_owner_priority(MMKidspaceOwner *owner, MMI32 priority)
{
    mm_resource_object_priority(owner, priority, mm_kidspace_owner_services());
}

int mm_studio_cursor_read(const MMReadStream *stream, int width, int height, MMStudioCursor *out)
{
    MMCollectionHeader header;
    MMStudioCursor best;
    unsigned char record[CURSOR_RECORD];
    MMU32 row, offset, planes = 0;
    MMI32 bytes;
    int dimension, status;
    if (width < 1 || height < 1 ||
        mm_collection_header_read(stream, MM_COLLECTION_GROUP, 0, &header) != MM_STORAGE_OK ||
        header.width != CURSOR_RECORD)
        return 0;
    memset(&best, 0, sizeof(best));
    for (row = 0; row < header.count; ++row)
    {
        status = mm_collection_group_read_row(stream, &header, row, &offset, &bytes);
        if (status != MM_STORAGE_OK)
            return 0;
        offset += header.header_bytes;
        if (!mm_read_exact(stream, offset, record, sizeof(record)))
            return 0;
        dimension = record[6];
        if (word(record, header.big_endian) || dimension != record[7] || (dimension != 16 && dimension != 32) ||
            record[4] >= dimension || record[5] >= dimension || dimension > width || dimension > height ||
            dimension <= best.width || bytes != dimension * dimension / 4)
            continue;
        best.width = best.height = dimension;
        best.pitch = dimension / 8;
        best.hot_x = record[4];
        best.hot_y = record[5];
        planes = offset + CURSOR_RECORD;
    }
    bytes = best.pitch * best.height;
    if (!bytes || !mm_read_exact(stream, planes, best.and_bits, bytes) ||
        !mm_read_exact(stream, planes + bytes, best.xor_bits, bytes))
        return 0;
    *out = best;
    return 1;
}

enum { CUR_FILE_HEADER = 6, CUR_DIRECTORY_ENTRY = 16, CUR_DIB = 40, CUR_PALETTE = 8, CUR_ROW = 4 };

static void cursor_planes(unsigned char *bits, MMU32 bytes, unsigned width)
{
    MMU32 low, high, row;
    unsigned char swap[CUR_ROW];
    for (low = 0, high = bytes - CUR_ROW; low < high; low += CUR_ROW, high -= CUR_ROW)
    {
        memcpy(swap, bits + low, CUR_ROW);
        memcpy(bits + low, bits + high, CUR_ROW);
        memcpy(bits + high, swap, CUR_ROW);
    }
    if (width == 16)
        for (row = 0; row < bytes / CUR_ROW; ++row)
        {
            bits[row * 2] = bits[row * CUR_ROW];
            bits[row * 2 + 1] = bits[row * CUR_ROW + 1];
        }
}

static int cursor_import_row(MMGroup *group, unsigned char *body, MMU32 bytes, MMU32 directory_bytes,
                             const unsigned char *entry)
{
    unsigned width = entry[0];
    MMU32 offset, image_bytes, bits_bytes, field;
    unsigned char *dib;
    unsigned char fixed[CURSOR_RECORD] = {0};

    if ((width != 16 && width != 32) || width != entry[1] || entry[2] || entry[3])
        return MM_CURSOR_IMPORT_INVALID;
    bits_bytes = 2 * width * CUR_ROW;
    image_bytes = CUR_DIB + CUR_PALETTE + bits_bytes;
    offset = word(entry + 12, 0);
    if (word(entry + 8, 0) != image_bytes || offset < CUR_FILE_HEADER)
        return MM_CURSOR_IMPORT_INVALID;
    offset -= CUR_FILE_HEADER;
    if (offset < directory_bytes || offset % CUR_ROW || !mm_range_contains(bytes, offset, image_bytes))
        return MM_CURSOR_IMPORT_INVALID;

    dib = body + offset;
    if (word(dib, 0) != CUR_DIB || word(dib + 4, 0) != width || word(dib + 8, 0) != width * 2 ||
        word(dib + 12, 0) != 0x00010001UL || word(dib + 16, 0) ||
        (word(dib + 20, 0) && word(dib + 20, 0) != bits_bytes))
        return MM_CURSOR_IMPORT_INVALID;
    for (field = 24; field < CUR_DIB; field += 4)
        if (word(dib + field, 0))
            return MM_CURSOR_IMPORT_INVALID;

    fixed[4] = entry[4];
    fixed[5] = entry[6];
    fixed[6] = entry[0];
    fixed[7] = entry[1];
    dib += CUR_DIB + CUR_PALETTE;
    /* Preserve the original in-place row transform when entries share image data. */
    cursor_planes(dib, bits_bytes, width);
    if (mm_group_add(group, width * width / 4, dib, fixed, NULL) != MM_STORAGE_OK)
        return MM_CURSOR_IMPORT_STORAGE;
    return MM_CURSOR_IMPORT_OK;
}

typedef struct CursorImport
{
    MMCollectionStorage storage;
    MMCollectionHeader wire;
} CursorImport;

static int write_cursor_group(void *context, const MMStorageWriter *writer)
{
    CursorImport *cursor = context;
    const MMCollectionHeader *wire = &cursor->wire;
    unsigned char header[20];
    return mm_collection_header_write(wire, header, sizeof(header)) == MM_STORAGE_OK &&
           mm_storage_write(&cursor->storage, writer, header, wire->header_bytes,
                            wire->first_bytes, wire->second_bytes) == MM_STORAGE_OK;
}

int mm_studio_cursor_import(const MMReadStream *stream, const MMStorageAllocator *allocator,
                            const MMArchiveWriter *archive, MMChunkRecordKey key,
                            const MMArchivePayloadOptions *options)
{
    const unsigned short order = 1;
    unsigned char header[CUR_FILE_HEADER];
    CursorImport cursor = {0};
    MMCollectionStorage source = {0};
    MMGroup group = {0};
    MMU32 entries, bytes, offset, directory_bytes;
    unsigned char *body;
    int status = MM_CURSOR_IMPORT_STORAGE;

    if (!stream || stream->length < CUR_FILE_HEADER + CUR_DIRECTORY_ENTRY + CUR_DIB + CUR_PALETTE + 32 * CUR_ROW ||
        !mm_read_exact(stream, 0, header, sizeof(header)) || word(header, 0) != 0x00020000UL)
        return MM_CURSOR_IMPORT_INVALID;
    entries = header[4] | ((MMU32)header[5] << 8);
    bytes = stream->length - CUR_FILE_HEADER;
    if (!entries || entries > 0x7fffUL || entries > bytes / CUR_DIRECTORY_ENTRY)
        return MM_CURSOR_IMPORT_INVALID;
    directory_bytes = entries * CUR_DIRECTORY_ENTRY;
    if (mm_storage_init(&source, allocator) != MM_STORAGE_OK ||
        mm_storage_read(&source, stream, CUR_FILE_HEADER, bytes, 0) != MM_STORAGE_OK ||
        mm_storage_init(&cursor.storage, allocator) != MM_STORAGE_OK)
        goto done;
    group.storage = &cursor.storage;
    group.fixed_bytes = CURSOR_RECORD;
    group.free_count = -1;
    cursor.storage.min_grow[0] = 16 * CURSOR_RECORD;
    cursor.storage.min_grow[1] = 16 * 8;
    if (mm_group_reserve(&group, entries, 0, 0) != MM_STORAGE_OK)
        goto done;
    body = source.buffers[0].data;
    for (offset = 0; offset < directory_bytes; offset += CUR_DIRECTORY_ENTRY)
    {
        status = cursor_import_row(&group, body, bytes, directory_bytes, body + offset);
        if (status != MM_CURSOR_IMPORT_OK)
            goto done;
    }
    mm_storage_dispose(&source);
    if (archive)
    {
        MMCollectionHeader *wire = &cursor.wire;
        wire->kind = MM_COLLECTION_GROUP;
        wire->big_endian = archive->big_endian;
        wire->system = archive->system;
        wire->width = group.fixed_bytes;
        wire->count = group.count;
        wire->bytes = group.bytes;
        wire->free_count = group.free_count;
        if ((wire->big_endian != 0) != (*(const unsigned char *)&order == 0))
            mm_group_swap_locations(&group);
        if (mm_collection_layout(wire) != MM_STORAGE_OK ||
            mm_archive_write_payload(archive, key, wire->header_bytes + wire->first_bytes + wire->second_bytes,
                                     options, write_cursor_group, &cursor) != MM_CHUNK_OK)
            status = MM_CURSOR_IMPORT_STORAGE;
    }
done:
    mm_storage_dispose(&cursor.storage);
    mm_storage_dispose(&source);
    return status;
}
