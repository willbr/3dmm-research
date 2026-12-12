#include "preview_cache.h"
#include "mm/native_input.h"
#include "mm/native_path.h"
#include "mm/native_stage.h"
#include <stdlib.h>
#include <string.h>

struct MarcusPreviewCache
{
    char *directory;
    char key[17];
    size_t file_limit;
    int available;
};

static Uint64 hash_field(Uint64 hash, const char *field)
{
    const Uint64 prime = ((Uint64)1 << 40) + 435;
    const unsigned char *byte = (const unsigned char *)field;
    while (*byte)
        hash = (hash ^ *byte++) * prime;
    return hash * prime;
}

static Uint64 wide_bits(MMWide value)
{
    return ((Uint64)(MMU32)value.high << 32) | value.low;
}

static Uint64 hash_source(MarcusPreviewCache *cache, Uint64 hash, const char *source)
{
    MMWide size;
    MMNativeFileTime time;
    char number[48];
    char *canonical = mm_native_canonical_path_utf8(source, NULL);
    hash = hash_field(hash, canonical ? canonical : source);
    free(canonical);
    if (mm_native_path_file_size_utf8(source, &size))
    {
        cache->available = 0;
        return hash_field(hash, "missing");
    }
    SDL_snprintf(number, sizeof(number), "%" SDL_PRIu64, wide_bits(size));
    hash = hash_field(hash, number);
    if (mm_native_path_modified_utf8(source, &time))
    {
        cache->available = 0;
        return hash_field(hash, "unreadable");
    }
#ifdef _WIN32
    /* The Windows v1 cache used FILETIME ticks formatted as a signed count. */
    SDL_snprintf(number, sizeof(number), "%" SDL_PRIs64, (Sint64)wide_bits(time.count));
#else
    SDL_snprintf(number, sizeof(number), "%" SDL_PRIs64 ".%09lu", (Sint64)wide_bits(time.count),
                 (unsigned long)time.nanoseconds);
#endif
    return hash_field(hash, number);
}

MarcusPreviewCache *marcus_preview_cache_create(const char *directory, const char *const *sources,
                                               size_t count, size_t file_limit)
{
#ifdef _WIN32
    const char *version = "Marcus background preview v1";
#else
    /* Native timestamps are independent of the C++ library's file clock. */
    const char *version = "Marcus background preview v2";
#endif
    MarcusPreviewCache *cache = calloc(1, sizeof(*cache));
    Uint64 hash = ((Uint64)0xcbf29ce4UL << 32) | 0x84222325UL;
    size_t i;
    if (!cache)
        return NULL;
    if (directory && *directory)
        cache->directory = mm_native_absolute_path_utf8(directory);
    cache->available = cache->directory != NULL;
    cache->file_limit = file_limit;
    hash = hash_field(hash, version);
    for (i = 0; i < count; ++i)
        hash = hash_source(cache, hash, sources[i]);
    SDL_snprintf(cache->key, sizeof(cache->key), "%016" SDL_PRIx64, hash);
    return cache;
}

MarcusPreviewCache *marcus_preview_cache_for_content(const char *folder, const char *resources,
                                                    const char *archive, size_t file_limit)
{
    char *pref = SDL_GetPrefPath("3DMMForever", "Marcus");
    char *directory = pref ? mm_native_child_path_utf8(pref, folder) : NULL;
    char *executable = marcus_preview_executable();
    const char *sources[3];
    MarcusPreviewCache *cache;
    sources[0] = resources;
    sources[1] = archive;
    sources[2] = executable ? executable : "";
    cache = marcus_preview_cache_create(directory, sources, 3, file_limit);
    SDL_free(executable);
    SDL_free(pref);
    free(directory);
    return cache;
}

void marcus_preview_cache_destroy(MarcusPreviewCache *cache)
{
    if (cache)
    {
        free(cache->directory);
        free(cache);
    }
}

const char *marcus_preview_cache_key(const MarcusPreviewCache *cache)
{
    return cache->key;
}

static void entry_name(const MarcusPreviewCache *cache, unsigned long chunk, char name[48])
{
    SDL_snprintf(name, 48, "%s-%lu.mpr", cache->key, chunk);
}

int marcus_preview_cache_load(const MarcusPreviewCache *cache, unsigned long chunk, MarcusPreviewReply *reply)
{
    enum { max_cache_packet = 5 * 1024 * 1024 };
    const MMWide start = {0, 0};
    char name[48];
    char *path;
    MMNativeInput input = {0};
    MarcusPreviewReply loaded = {0};
    size_t size;
    int ok = 0;

    if (!cache->available)
        return 0;
    entry_name(cache, chunk, name);
    path = mm_native_child_path_utf8(cache->directory, name);
    if (path && mm_native_input_open(&input, path) && !input.length.high &&
        input.length.low >= MARCUS_PREVIEW_HEADER_BYTES && input.length.low <= max_cache_packet)
    {
        size = input.length.low;
        loaded.bytes = malloc(size);
        ok = loaded.bytes && mm_native_input_read_some_at(&input, start, loaded.bytes, size) == size &&
            marcus_preview_wire_read(loaded.bytes, size, &loaded.packet) == MARCUS_PREVIEW_WIRE_OK &&
            !loaded.packet.error.size && loaded.packet.rgba.size;
    }
    mm_native_input_close(&input);
    free(path);
    if (ok)
    {
        marcus_preview_reply_dispose(reply);
        *reply = loaded;
    }
    else
        marcus_preview_reply_dispose(&loaded);
    return ok;
}

typedef struct CacheEntry
{
    char *path;
    MMNativeFileTime time;
} CacheEntry;

typedef struct CacheEntries
{
    const char *directory, *newest;
    CacheEntry *entries;
    size_t count, capacity;
} CacheEntries;

static int collect_entry(void *context, const char *name)
{
    CacheEntries *list = context;
    const size_t bytes = strlen(name);
    CacheEntry entry;
    if (bytes <= 4 || strcmp(name + bytes - 4, ".mpr") || !strcmp(name, list->newest))
        return 1;
    entry.path = mm_native_child_path_utf8(list->directory, name);
    if (!entry.path)
        return 0;
    if (mm_native_path_modified_utf8(entry.path, &entry.time))
    {
        free(entry.path);
        return 1;
    }
    if (list->count == list->capacity)
    {
        const size_t capacity = list->capacity ? list->capacity * 2 : 16;
        CacheEntry *grown = capacity >= list->capacity && capacity <= (size_t)-1 / sizeof(*grown)
            ? realloc(list->entries, capacity * sizeof(*grown)) : NULL;
        if (!grown)
        {
            free(entry.path);
            return 0;
        }
        list->entries = grown;
        list->capacity = capacity;
    }
    list->entries[list->count++] = entry;
    return 1;
}

static int older_first(const void *a, const void *b)
{
    const CacheEntry *left = a, *right = b;
    const int cmp = mm_wide_compare(left->time.count, right->time.count);
    if (cmp)
        return cmp;
    if (left->time.nanoseconds != right->time.nanoseconds)
        return left->time.nanoseconds < right->time.nanoseconds ? -1 : 1;
    return strcmp(left->path, right->path);
}

static void trim_cache(const MarcusPreviewCache *cache, const char *newest)
{
    CacheEntries list = {0};
    size_t i;
    int error;
    if (!cache->file_limit)
        return;
    list.directory = cache->directory;
    list.newest = newest;
    if (mm_native_visit_regular_files_utf8(list.directory, collect_entry, &list) && list.count >= cache->file_limit)
    {
        qsort(list.entries, list.count, sizeof(*list.entries), older_first);
        for (i = 0; i <= list.count - cache->file_limit; ++i)
            mm_native_remove_entry_utf8(list.entries[i].path, &error);
    }
    for (i = 0; i < list.count; ++i)
        free(list.entries[i].path);
    free(list.entries);
}

void marcus_preview_cache_store(const MarcusPreviewCache *cache, unsigned long chunk, const MarcusPreviewPacket *packet)
{
    char name[48];
    char *destination;
    const char *temporary;
    MMNativeStage *stage;
    void *file;
    int status, written, closed, error;
    if (!cache->available || packet->error.size || !packet->rgba.size ||
        mm_native_directory_ensure_utf8(cache->directory, NULL) != 1)
        return;
    entry_name(cache, chunk, name);
    destination = mm_native_child_path_utf8(cache->directory, name);
    if (!destination)
        return;
    stage = mm_native_stage_open(cache->directory, "mpr-", "preview.mpr", &status);
    if (stage)
    {
        temporary = mm_native_stage_path(stage);
        file = mm_native_file_create_output(temporary);
        if (file)
        {
            written = marcus_preview_wire_write(packet, 0, file, mm_native_file_write_exact);
            closed = mm_native_file_close_checked(file);
            if (written && closed && mm_native_path_replace_utf8(temporary, destination))
                trim_cache(cache, name);
            else
                mm_native_remove_entry_utf8(temporary, &error);
        }
        mm_native_stage_close(stage);
    }
    free(destination);
}
