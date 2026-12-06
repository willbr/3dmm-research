/* Rich-text cache traversal converted from Kauai rtxt2.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/rich_text_cache.h"
#include "mm/wide.h"
#include <string.h>

typedef struct CachedLine
{
    MMI32 character, top;
    short count, left, height, ascent;
} CachedLine;

static void unpack(const CachedLine *row, MMRichTextLine *line)
{
    line->cpMin = row->character;
    line->dypTot = row->top;
    line->ccp = row->count;
    line->xpLeft = row->left;
    line->dyp = row->height;
    line->dypAscent = row->ascent;
}

static CachedLine pack(const MMRichTextLine *line)
{
    CachedLine row;
    row.character = line->cpMin;
    row.top = line->dypTot;
    row.count = (short)line->ccp;
    row.left = (short)line->xpLeft;
    row.height = (short)line->dyp;
    row.ascent = (short)line->dypAscent;
    return row;
}

int mm_rich_text_cache_init(MMRichTextLineCache *cache, const MMStorageAllocator *allocator, int trash_unused)
{
    int status;
    memset(cache, 0, sizeof(*cache));
    status = mm_storage_init(&cache->storage, allocator);
    if (status != MM_STORAGE_OK)
        return status;
    cache->rows.storage = &cache->storage;
    cache->rows.width = sizeof(CachedLine);
    cache->rows.free_count = -1;
    cache->rows.trash_unused = trash_unused;
    cache->storage.min_grow[0] = 20 * sizeof(CachedLine);
    return MM_STORAGE_OK;
}

int mm_rich_text_cache_dispose(MMRichTextLineCache *cache)
{
    int status = cache->rows.storage ? mm_storage_dispose(&cache->storage) : MM_STORAGE_OK;
    if (status == MM_STORAGE_OK)
        memset(cache, 0, sizeof(*cache));
    return status;
}

int mm_rich_text_cache_read(const MMRichTextLineCache *cache, MMI32 index, MMRichTextLine *line)
{
    const CachedLine *row = mm_array_at(&cache->rows, (MMU32)index);
    if (!row)
        return MM_STORAGE_ARGUMENT;
    unpack(row, line);
    return MM_STORAGE_OK;
}

static int invalidate_edit(MMRichTextLineCache *cache, MMI32 index, int status)
{
    if (status == MM_STORAGE_OK && index < cache->valid)
        cache->valid = index;
    return status;
}

int mm_rich_text_cache_insert(MMRichTextLineCache *cache, MMI32 index, const MMRichTextLine *line)
{
    CachedLine row = pack(line);
    return invalidate_edit(cache, index, mm_array_insert(&cache->rows, (MMU32)index, &row, 1));
}

int mm_rich_text_cache_put(MMRichTextLineCache *cache, MMI32 index, const MMRichTextLine *line)
{
    CachedLine *row = mm_array_at(&cache->rows, (MMU32)index);
    if (!row)
        return MM_STORAGE_ARGUMENT;
    *row = pack(line);
    return invalidate_edit(cache, index, MM_STORAGE_OK);
}

int mm_rich_text_cache_delete(MMRichTextLineCache *cache, MMI32 index)
{
    return invalidate_edit(cache, index, mm_array_delete(&cache->rows, (MMU32)index, 1));
}

static MMI32 advance(MMI32 base, MMI32 count)
{
    return mm_signed_word((MMU32)base + (MMU32)count);
}

static int reached(int lookup, MMI32 key, MMI32 next, MMI32 character, MMI32 top)
{
    if (lookup == MM_RICH_CACHE_BY_INDEX)
        return key < next;
    return key < (lookup == MM_RICH_CACHE_BY_CHARACTER ? character : top);
}

static MMI32 find_in_prefix(const CachedLine *rows, MMI32 count, int lookup, MMI32 key)
{
    MMI32 low = 0, high = count, mid, start, span;
    int by_character = lookup == MM_RICH_CACHE_BY_CHARACTER;
    while (low < high)
    {
        mid = low + (high - low) / 2;
        start = by_character ? rows[mid].character : rows[mid].top;
        span = by_character ? rows[mid].count : rows[mid].height;
        if (key < start)
            high = mid;
        else if (key >= advance(start, span))
            low = mid + 1;
        else
            return mid;
    }
    return -1;
}

int mm_rich_text_cache_lookup(MMRichTextLineCache *cache, int lookup, MMI32 key, int calculate,
                              const MMRichTextCacheServices *host, MMRichTextLine *line, MMI32 *index)
{
    CachedLine *rows = (CachedLine *)cache->storage.buffers[0].data, row;
    MMRichTextLine found = {0};
    MMI32 next = cache->valid, stored = (MMI32)cache->rows.count, character = 0, top = 0, length, match;
    int status, append = 1;
    if (!cache->rows.storage || key < 0 || next < 0 || next > stored ||
        lookup < MM_RICH_CACHE_BY_INDEX || lookup > MM_RICH_CACHE_BY_HEIGHT)
        return -1;
    if (lookup == MM_RICH_CACHE_BY_INDEX && key < next)
    {
        match = key;
        unpack(&rows[match], &found);
        goto publish;
    }
    if (next > 0)
    {
        unpack(&rows[next - 1], &found);
        character = advance(found.cpMin, found.ccp);
        top = advance(found.dypTot, found.dyp);
    }
    if (reached(lookup, key, next, character, top))
    {
        match = find_in_prefix(rows, next, lookup, key);
        if (match >= 0)
        {
            unpack(&rows[match], &found);
            goto publish;
        }
        if (host->invalid_offsets)
        {
            status = host->invalid_offsets(host->context);
            if (status < 0)
                return status;
        }
        cache->valid = next = character = top = 0;
    }
    while (next < stored && !reached(lookup, key, next, character, top))
    {
        rows[next].character = character;
        rows[next].top = top;
        unpack(&rows[next], &found);
        character = advance(character, found.ccp);
        top = advance(top, found.dyp);
        cache->valid = ++next;
    }
    if (reached(lookup, key, next, character, top))
        match = next - 1;
    else if (!calculate)
        match = next ? next - 1 : 0;
    else
    {
        status = host->length(host->context, &length);
        if (status < 0)
            return status;
        while (character < length && !reached(lookup, key, next, character, top))
        {
            status = host->format(host->context, character, top, &found);
            if (status < 0)
                return status;
            if (found.ccp <= 0 || found.dyp <= 0)
                return MM_RICH_RUN_STALLED;
            if (append)
            {
                row = pack(&found);
                append = mm_array_add(&cache->rows, &row, NULL) == MM_STORAGE_OK;
                if (append)
                    ++cache->valid;
            }
            ++next;
            character = advance(character, found.ccp);
            top = advance(top, found.dyp);
        }
        match = next - 1;
    }

publish:
    if (line)
        *line = found;
    if (index)
        *index = match;
    return 0;
}
