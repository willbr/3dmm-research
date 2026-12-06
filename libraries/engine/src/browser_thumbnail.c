/* Thumbnail archive handling converted from Studio browser.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/browser_thumbnail.h"
#include "mm/source.h"
#include "mm/wide.h"

#define GRAPHIC_TYPE 0x474f4b44UL

static MMBrowserThumbnailRow *thumbnail_row(const MMArray *rows, MMU32 index)
{
    return rows && rows->width == sizeof(MMBrowserThumbnailRow) ? mm_array_at(rows, index) : NULL;
}

static MMI32 sort_key(const MMBrowserThumbnailRow *row, MMBrowserThumbnailKey key)
{
    return mm_signed_word(key == MM_BROWSER_THUMBNAIL_BY_CHILD ? row->slot : row->tag.number);
}

static int remove_duplicate(MMArray *rows, MMStringTable *labels, MMU32 index, MMU32 label)
{
    MMU32 next;
    if (labels && label < labels->count && (label != index || !mm_strings_delete(labels, label)))
        return 0;
    if (mm_array_delete(rows, index, 1) != MM_STORAGE_OK)
        return 0;
    for (next = index; next < rows->count; ++next)
        --thumbnail_row(rows, next)->label_index;
    return 1;
}

int mm_browser_thumbnail_sort(MMArray *rows, MMStringTable *labels, MMBrowserThumbnailKey key,
                              MMI32 preferred_source, int *preferred_source_conflict)
{
    const MMBrowserThumbnailRow *row, *earlier;
    MMU32 index = 1, first = 0, position;
    MMI32 source, value;
    if (preferred_source_conflict)
        *preferred_source_conflict = 0;
    if (key == MM_BROWSER_THUMBNAIL_BY_INDEX)
        return 1;
    if (!rows || rows->allocated || (key != MM_BROWSER_THUMBNAIL_BY_CHUNK && key != MM_BROWSER_THUMBNAIL_BY_CHILD))
        return 0;
    if (!rows->count)
        return 1;
    earlier = thumbnail_row(rows, 0);
    if (!earlier)
        return 0;
    source = earlier->tag.sid;
    while (index < rows->count)
    {
        row = thumbnail_row(rows, index);
        if (key == MM_BROWSER_THUMBNAIL_BY_CHUNK && row->tag.sid != source)
        {
            first = index;
            source = row->tag.sid;
        }
        value = sort_key(row, key);
        for (position = first; position < index; ++position)
        {
            earlier = thumbnail_row(rows, position);
            if (sort_key(earlier, key) >= value)
                break;
        }
        if (position < index)
        {
            if (sort_key(earlier, key) == value)
            {
                if (preferred_source_conflict && row->tag.sid == preferred_source && earlier->tag.sid != preferred_source)
                    *preferred_source_conflict = 1;
                if (!remove_duplicate(rows, labels, index, row->label_index))
                    return 0;
                continue;
            }
            if (mm_array_move(rows, index, position) != MM_STORAGE_OK)
                return 0;
        }
        ++index;
    }
    return 1;
}

long mm_browser_thumbnail_find(const MMArray *rows, MMBrowserThumbnailKey key, MMI32 value, MMI32 source)
{
    MMU32 index;
    const MMBrowserThumbnailRow *row;
    if (key == MM_BROWSER_THUMBNAIL_BY_INDEX)
        return value;
    if (!rows || value == -1 || (key != MM_BROWSER_THUMBNAIL_BY_CHUNK && key != MM_BROWSER_THUMBNAIL_BY_CHILD))
        return -1;
    for (index = 0; (row = thumbnail_row(rows, index)) != NULL; ++index)
        if (row->tag.number == (MMU32)value && (source == -1 || row->tag.sid == source))
            return index;
    return -1;
}

int mm_browser_thumbnail_selection(const MMArray *rows, MMBrowserThumbnailKey key, long index, MMI32 *value, MMI32 *source)
{
    const MMBrowserThumbnailRow *row;
    if (!rows || index < 0 || (unsigned long)index >= rows->count)
        return 0;
    if (key == MM_BROWSER_THUMBNAIL_BY_INDEX)
    {
        *value = (MMI32)index;
        *source = 0;
        return 1;
    }
    if (key != MM_BROWSER_THUMBNAIL_BY_CHUNK && key != MM_BROWSER_THUMBNAIL_BY_CHILD)
        return 0;
    row = thumbnail_row(rows, (MMU32)index);
    if (!row)
        return 0;
    *value = mm_signed_word(row->tag.number);
    *source = row->tag.sid;
    return 1;
}

long mm_browser_thumbnail_find_style(const MMArray *rows, MMU32 style)
{
    MMU32 remaining = rows ? rows->count : 0;
    const MMBrowserThumbnailRow *row;
    while (remaining)
    {
        row = thumbnail_row(rows, --remaining);
        if (row && row->tag.number == (style & row->tag.type))
            return remaining;
    }
    return -1;
}

int mm_browser_thumbnail_first(const MMChunkAccess *chunks, MMU32 type, MMU32 number, MMU32 *position)
{
    MMChunkEntry entry;
    if (number != MM_BROWSER_THUMBNAIL_ANY)
        return mm_chunk_find(chunks, type, number, position);
    return mm_chunk_type_at(chunks, type, 0, &entry, position);
}

int mm_browser_thumbnail_visit(const MMChunkAccess *chunks, MMU32 first, MMU32 child_type,
                               MMBrowserThumbnailVisit visit, void *context)
{
    MMChunkEntry entry;
    MMChunkChild child;
    MMU32 i, type;
    if (mm_chunk_at(chunks, first, &entry) != MM_CHUNK_OK)
        return 0;
    if (child_type)
    {
        for (i = 0; i < entry.child_count; ++i)
        {
            if (mm_chunk_child_at(chunks, first, i, &child) != MM_CHUNK_OK)
                return 0;
            if (child.type == child_type && visit(context, child.type, child.number, child.slot) < 0)
                return 0;
        }
        return 1;
    }
    type = entry.type;
    for (i = first; i < chunks->count; ++i)
    {
        if (mm_chunk_at(chunks, i, &entry) != MM_CHUNK_OK)
            return 0;
        if (entry.type != type)
            break;
        if (visit(context, type, entry.number, MM_BROWSER_THUMBNAIL_ANY) <= 0)
            return 0;
    }
    return 1;
}

static MMU32 word(const unsigned char *bytes, int big_endian)
{
    if (!big_endian)
        return (MMU32)bytes[0] | (MMU32)bytes[1] << 8 | (MMU32)bytes[2] << 16 | (MMU32)bytes[3] << 24;
    return (MMU32)bytes[0] << 24 | (MMU32)bytes[1] << 16 | (MMU32)bytes[2] << 8 | (MMU32)bytes[3];
}

int mm_browser_thumbnail_decode(const MMReadStream *stream, MMBrowserThumbnail *thumbnail)
{
    unsigned char bytes[12];
    int big_endian;
    if (!stream || stream->length != sizeof(bytes) || !mm_read_exact(stream, 0, bytes, sizeof(bytes)))
        return 0;
    big_endian = bytes[0] == 0 && bytes[1] == 1;
    if (!big_endian && (bytes[0] != 1 || bytes[1] != 0))
        return 0;
    thumbnail->type = word(bytes + 4, big_endian);
    thumbnail->value = word(bytes + 8, big_endian);
    thumbnail->graphic = thumbnail->value;
    thumbnail->has_graphic = 0;
    return 1;
}

static int read_thumbnail(void *context, const MMReadStream *stream)
{
    return mm_browser_thumbnail_decode(stream, context);
}

int mm_browser_thumbnail_read(MMResourceCache *cache, MMU32 type, MMU32 number, MMBlockTransform decode,
                              MMBrowserThumbnail *thumbnail)
{
    MMChunkAccess chunks;
    int result;
    if (mm_resource_cache_visit_payload(cache, type, number, decode, NULL,
                                        read_thumbnail, thumbnail, &result) != MM_CHUNK_OK || !result)
        return 0;
    chunks = mm_resource_cache_chunks(cache);
    thumbnail->has_graphic = mm_chunk_link_number(&chunks, type, number, 0, GRAPHIC_TYPE,
                                                  &thumbnail->graphic) == MM_CHUNK_OK;
    return 1;
}

typedef struct ThumbnailPopulation
{
    const MMBrowserThumbnailFiles *files;
    const MMBrowserThumbnailList *list;
    MMResourceCache *cache;
    MMI32 sid;
    MMU32 next_row;
} ThumbnailPopulation;

static int populate_thumbnail(void *context, MMU32 type, MMU32 number, MMU32 slot)
{
    ThumbnailPopulation *population = (ThumbnailPopulation *)context;
    const MMBrowserThumbnailList *list = population->list;
    MMBrowserThumbnail thumbnail;
    MMBrowserThumbnailRow row = {0};
    int status;
    if (list->add_label)
    {
        status = list->add_label(list->context, population->cache, type, number);
        if (status <= 0)
            return status;
    }
    status = mm_browser_thumbnail_read(population->cache, type, number, NULL, &thumbnail);
    if (status && list->add_actor_graphic)
    {
        if (thumbnail.has_graphic)
            return list->add_actor_graphic(list->context, thumbnail.value, thumbnail.graphic);
        if (list->missing_actor_graphic)
            list->missing_actor_graphic(list->context);
        return 1;
    }
    if (status)
    {
        row.tag.sid = population->sid;
        row.tag.type = thumbnail.type;
        row.tag.number = thumbnail.value;
        row.graphic = thumbnail.graphic;
        row.slot = slot;
        row.label_index = population->next_row;
        status = list->add_row(list->context, &row);
        if (status > 0)
            ++population->next_row;
    }
    if (status <= 0 && list->add_label && list->remove_label(list->context) <= 0)
        return -1;
    return status;
}

static int attach_thumbnail_cache(const ThumbnailPopulation *population)
{
    MMResourceManager *manager = population->list->manager;
    return !manager || mm_resource_manager_add_cache(manager, population->cache, NULL) == MM_STORAGE_OK;
}

static int populate_archive(void *context, const MMBrowserThumbnailFile *file)
{
    ThumbnailPopulation *population = (ThumbnailPopulation *)context;
    const MMBrowserThumbnailFiles *files = population->files;
    const MMBrowserThumbnailList *list = population->list;
    MMChunkAccess chunks;
    MMU32 first;
    int ok, status;
    if (!file->is_thumbnail)
        return 1;
    population->sid = file->sid;
    status = files->open(files->context, list->budget, &population->cache);
    if (status <= 0)
        return status == 0 && !list->add_actor_graphic;

    ok = !list->add_actor_graphic || attach_thumbnail_cache(population);
    if (ok)
    {
        chunks = mm_resource_cache_chunks(population->cache);
        status = mm_browser_thumbnail_first(&chunks, list->root_type, list->root_number, &first);
        ok = status == MM_CHUNK_NOT_FOUND;
        if (status == MM_CHUNK_OK && (list->add_actor_graphic || attach_thumbnail_cache(population)))
            ok = mm_browser_thumbnail_visit(&chunks, first, list->child_type, populate_thumbnail, population);
    }
    mm_resource_cache_release(population->cache);
    return ok;
}

static int discover_files(const MMBrowserThumbnailFiles *files, MMI32 sid, int mounted,
                          MMBrowserThumbnailFileVisit visit, void *context)
{
    MMBrowserThumbnailFile file = {0};
    int status;
    file.sid = sid;
    while ((status = files->file(files->context, mounted ? MM_BROWSER_THUMBNAIL_NEXT_ARCHIVE :
                                                          MM_BROWSER_THUMBNAIL_NEXT_FILE, &file)) > 0)
    {
        if (!visit(context, &file))
            return 0;
        ++file.index;
    }
    return status == 0;
}

int mm_browser_thumbnail_discover(const MMBrowserThumbnailFiles *files, int resolve_product_source,
                                 MMBrowserThumbnailFileVisit visit, void *context)
{
    MMBrowserThumbnailFile file = {0};
    MMU32 source;
    int status, mounted;
    status = !resolve_product_source ? 1 :
        files->file(files->context, MM_BROWSER_THUMBNAIL_DIRECTORY_SOURCE, &file);
    if (status < 0 || (status > 0 && !discover_files(files, file.sid, 0, visit, context)))
        return 0;

    status = files->file(files->context, MM_BROWSER_THUMBNAIL_BEGIN_LEGACY, &file);
    if (status <= 0)
        return status == 0;
    while ((status = files->file(files->context, MM_BROWSER_THUMBNAIL_NEXT_LEGACY, &file)) > 0)
    {
        if (file.is_product)
            continue;
        status = files->file(files->context, MM_BROWSER_THUMBNAIL_DIRECTORY_SOURCE, &file);
        if (status < 0)
            return 0;
        if (status == 0)
            continue;
        status = files->file(files->context, MM_BROWSER_THUMBNAIL_LEGACY_ACCESS, &file);
        if (status < 0)
            return 0;
        if (status != MM_SOURCE_LEGACY)
            continue;
        status = files->file(files->context, MM_BROWSER_THUMBNAIL_BEGIN_FILES, &file);
        if (status <= 0)
            return status == 0;
        if (!discover_files(files, file.sid, 0, visit, context))
            return 0;
    }
    if (status < 0)
        return 0;

    for (source = 0; ; ++source)
    {
        file.index = source;
        status = files->file(files->context, MM_BROWSER_THUMBNAIL_SOURCE_AT, &file);
        if (status <= 0)
            return status == 0;
        status = files->file(files->context, MM_BROWSER_THUMBNAIL_MANAGED_ACCESS, &file);
        if (status < 0)
            return 0;
        if (status != MM_SOURCE_AVAILABLE)
            continue;
        mounted = file.sid ? files->file(files->context, MM_BROWSER_THUMBNAIL_HAS_ARCHIVES, &file) : 0;
        if (mounted < 0)
            return 0;
        if (!mounted)
        {
            status = files->file(files->context, MM_BROWSER_THUMBNAIL_BEGIN_FILES, &file);
            if (status <= 0)
                return status == 0;
            if (!file.sid && resolve_product_source)
            {
                status = files->file(files->context, MM_BROWSER_THUMBNAIL_DIRECTORY_SOURCE, &file);
                if (status < 0)
                    return 0;
                if (status == 0)
                    continue;
            }
        }
        if (!discover_files(files, file.sid, mounted, visit, context))
            return 0;
    }
}

int mm_browser_thumbnail_populate(const MMBrowserThumbnailFiles *files, const MMBrowserThumbnailList *list)
{
    ThumbnailPopulation population = {0};
    population.files = files;
    population.list = list;
    population.next_row = list->first_row;
    return mm_browser_thumbnail_discover(files, !list->add_actor_graphic, populate_archive, &population);
}
