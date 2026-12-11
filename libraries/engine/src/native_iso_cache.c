/* Licensed under the MIT License. */
#ifdef _WIN32
#define _CRT_RAND_S
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#define _POSIX_C_SOURCE 200809L
#include <time.h>
#endif
#include "mm/native_iso_cache.h"
#include "mm/native_files.h"
#include "mm/native_path.h"
#include "mm/native_stdio.h"
#include "native_stage_platform.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

MMNativeIsoCacheOutput mm_native_iso_cache_write_asset(const MMNativeIsoImage *image, const char *path,
                                                      const MMIsoCacheFile *file)
{
    unsigned char buffer[128UL * 1024];
    MMNativeIsoCacheOutput status = MM_NATIVE_ISO_CACHE_WRITTEN;
    size_t offset = 0;
    FILE *output = mm_native_stdio_open_output_utf8(path);
    if (!output)
        return MM_NATIVE_ISO_CACHE_CREATE_ERROR;
    while (offset < file->bytes)
    {
        size_t count = file->bytes - offset;
        const unsigned char *data;
        if (count > sizeof(buffer))
            count = sizeof(buffer);
        if (file->data)
            data = file->data + offset;
        else
        {
            const MMIsoResult read = mm_native_iso_read_extent(image, file->sector, (MMU32)offset,
                                                              buffer, (MMU32)count);
            if (read != MM_ISO_OK)
            {
                status = read == MM_ISO_EXTENT ? MM_NATIVE_ISO_CACHE_EXTENT_ERROR : MM_NATIVE_ISO_CACHE_READ_ERROR;
                break;
            }
            data = buffer;
        }
        if (fwrite(data, 1, count, output) != count)
        {
            status = MM_NATIVE_ISO_CACHE_WRITE_ERROR;
            break;
        }
        offset += count;
    }
    if (fclose(output) != 0 && status == MM_NATIVE_ISO_CACHE_WRITTEN)
        status = MM_NATIVE_ISO_CACHE_CLOSE_ERROR;
    return status;
}

int mm_native_iso_cache_write_manifest(const char *path, const void *data, size_t bytes)
{
    FILE *output = mm_native_stdio_open_output_utf8(path);
    int written;
    if (!output)
        return 0;
    written = !bytes || fwrite(data, 1, bytes, output) == bytes;
    return fclose(output) == 0 && written;
}

int mm_native_iso_cache_file_info(const char *path, size_t *bytes, int *link)
{
    const size_t max_high = (((size_t)-1 >> 16) >> 16);
    MMWide size;
    if (link)
    {
        *link = mm_native_path_is_symlink_utf8(path);
        if (*link)
            return 1;
    }
    if (mm_native_path_is_regular_utf8(path, NULL) != 1 ||
        mm_native_path_file_size_utf8(path, &size) != 0 || (MMU32)size.high > max_high)
        return 0;
    *bytes = ((size_t)(MMU32)size.high << 16 << 16) | size.low;
    return 1;
}

int mm_native_iso_cache_read_manifest(const char *path, void *data, size_t bytes)
{
    FILE *input = mm_native_stdio_open_input_utf8(path);
    int exact;
    if (!input)
        return 0;
    exact = (!bytes || fread(data, 1, bytes, input) == bytes) && fgetc(input) == EOF && !ferror(input);
    fclose(input);
    return exact;
}

int mm_native_iso_cache_discard(const char *parent, const char *stage)
{
    static const char prefix[] = ".partial-retail-v1-";
    if (strncmp(stage, prefix, sizeof(prefix) - 1) || strpbrk(stage, "/\\:"))
        return -1;
    return mm_native_remove_stage_tree_utf8(parent, stage);
}

typedef struct CacheFiles
{
    const MMNativeIsoImage *image;
    const char *parent;
    char *canonical_parent;
    char *path;
    char *destination;
    size_t prefix;
    MMNativeIsoCacheFailure *failure;
} CacheFiles;

/* Both buffers start with the parent and have space for the longest
 * generation or stage name and any validated plan path. Internal separators
 * in the plan remain unchanged, including in a Windows extended path. */
static void cache_path(const CacheFiles *cache, char *path, const char *directory, const char *name)
{
    char *suffix = path + cache->prefix;
    size_t length = strlen(directory);
    memcpy(suffix, directory, length + 1);
    if (name)
    {
        suffix[length] = (char)mm_native_separator();
        memcpy(suffix + length + 1, name, strlen(name) + 1);
    }
}

static void record_failure(CacheFiles *cache, MMNativeIsoCacheOperation operation, int code, const char *path)
{
    MMNativeIsoCacheFailure *failure = cache->failure;
    if (failure->operation != MM_NATIVE_ISO_CACHE_NO_FAILURE)
        return;
    failure->operation = operation;
    failure->native_error = code;
    if (path)
    {
        const size_t size = strlen(path) + 1;
        failure->path = (char *)malloc(size);
        if (failure->path)
            memcpy(failure->path, path, size);
        else
            failure->operation = MM_NATIVE_ISO_CACHE_DIAGNOSTIC_MEMORY;
    }
}

static int ensure_directory(CacheFiles *cache, const char *path)
{
    int error;
    const int result = mm_native_directory_ensure_utf8(path, &error);
    if (result > 0)
        return 1;
    if (cache->failure->operation == MM_NATIVE_ISO_CACHE_NO_FAILURE)
        cache->failure->occupied_leaf = result == 0;
    record_failure(cache, MM_NATIVE_ISO_CACHE_CREATE_PARENT, error, path);
    return 0;
}

static int cache_exists(void *context, const char *directory)
{
    CacheFiles *cache = (CacheFiles *)context;
    int error, result;
    cache_path(cache, cache->path, directory, NULL);
    result = mm_native_path_exists_utf8(cache->path, &error);
    if (result < 0)
        record_failure(cache, MM_NATIVE_ISO_CACHE_EXISTS, error, cache->path);
    return result;
}

static int cache_is_link(void *context, const char *directory)
{
    CacheFiles *cache = (CacheFiles *)context;
    cache_path(cache, cache->path, directory, NULL);
    return mm_native_path_is_symlink_utf8(cache->path);
}

static int cache_file_info(void *context, const char *directory, const char *name, size_t *bytes, int *link)
{
    CacheFiles *cache = (CacheFiles *)context;
    cache_path(cache, cache->path, directory, name);
    return mm_native_iso_cache_file_info(cache->path, bytes, link);
}

static int cache_read(void *context, const char *directory, const char *name, void *buffer, size_t bytes)
{
    CacheFiles *cache = (CacheFiles *)context;
    cache_path(cache, cache->path, directory, name);
    return mm_native_iso_cache_read_manifest(cache->path, buffer, bytes);
}

static int cache_nonce(void *context, char hex[17])
{
    static const char digits[] = "0123456789abcdef";
    CacheFiles *cache = (CacheFiles *)context;
    MMU32 values[2];
    unsigned i, j;
#ifdef _WIN32
    int error = rand_s(&values[0]);
    if (!error)
        error = rand_s(&values[1]);
    if (error)
    {
        record_failure(cache, MM_NATIVE_ISO_CACHE_NONCE_READ, error, NULL);
        return 0;
    }
#else
    FILE *random = fopen("/dev/urandom", "rb");
    size_t bytes;
    int error;
    if (!random)
    {
        record_failure(cache, MM_NATIVE_ISO_CACHE_NONCE_OPEN, errno, NULL);
        return 0;
    }
    bytes = fread(values, 1, sizeof(values), random);
    error = ferror(random) ? errno : EIO;
    fclose(random);
    if (bytes != sizeof(values))
    {
        record_failure(cache, MM_NATIVE_ISO_CACHE_NONCE_READ, error, NULL);
        return 0;
    }
#endif
    for (i = 0; i < 2; ++i)
        for (j = 8; j > 0; --j)
        {
            hex[i * 8 + j - 1] = digits[values[i] & 15];
            values[i] >>= 4;
        }
    hex[16] = '\0';
    return 1;
}

static int cache_reserve(void *context, const char *staging)
{
    CacheFiles *cache = (CacheFiles *)context;
    int error, result;
    cache_path(cache, cache->path, staging, NULL);
    free(cache->canonical_parent);
    cache->canonical_parent = mm_native_canonical_stage_parent_utf8(cache->parent, &error);
    if (cache->canonical_parent)
    {
        result = mm_native_directory_reserve_utf8(cache->path, &error);
        if (result != MM_NATIVE_DIRECTORY_ERROR)
            return result == MM_NATIVE_DIRECTORY_CREATED;
    }
    record_failure(cache, MM_NATIVE_ISO_CACHE_RESERVE, error, cache->path);
    return -1;
}

static int cache_copy(void *context, const char *staging, const MMIsoCacheFile *file)
{
    CacheFiles *cache = (CacheFiles *)context;
    MMNativeIsoCacheOutput result;
    char separator, *leaf;
    cache_path(cache, cache->path, staging, file->path);
    leaf = strrchr(cache->path + cache->prefix, '/');
    if (!leaf)
        leaf = cache->path + cache->prefix + strlen(staging);
    separator = *leaf;
    *leaf = '\0';
    if (!ensure_directory(cache, cache->path))
        return 0;
    *leaf = separator;
    result = mm_native_iso_cache_write_asset(cache->image, cache->path, file);
    if (result == MM_NATIVE_ISO_CACHE_WRITTEN)
        return 1;
    if (cache->failure->operation == MM_NATIVE_ISO_CACHE_NO_FAILURE)
        cache->failure->asset_error = result;
    record_failure(cache, MM_NATIVE_ISO_CACHE_ASSET, 0, NULL);
    return 0;
}

static int cache_make_directory(void *context, const char *staging, const char *name)
{
    CacheFiles *cache = (CacheFiles *)context;
    cache_path(cache, cache->path, staging, name);
    return ensure_directory(cache, cache->path);
}

static int cache_write(void *context, const char *staging, const char *name, const void *buffer, size_t bytes)
{
    CacheFiles *cache = (CacheFiles *)context;
    cache_path(cache, cache->path, staging, name);
    if (mm_native_iso_cache_write_manifest(cache->path, buffer, bytes))
        return 1;
    record_failure(cache, MM_NATIVE_ISO_CACHE_MANIFEST, 0, NULL);
    return 0;
}

static MMIsoCacheRename cache_rename(void *context, const char *staging, const char *directory)
{
    CacheFiles *cache = (CacheFiles *)context;
    cache_path(cache, cache->path, staging, NULL);
    cache_path(cache, cache->destination, directory, NULL);
#ifdef _WIN32
    if (mm_native_directory_rename_utf8(cache->path, cache->destination, &cache->failure->rename_error))
        return MM_ISO_CACHE_RENAMED;
    /* Permission errors, including short-lived scanner sharing violations,
     * used the standard Windows permission_denied mapping. */
    switch (cache->failure->rename_error)
    {
    case ERROR_ACCESS_DENIED:
    case ERROR_INVALID_ACCESS:
    case ERROR_CURRENT_DIRECTORY:
    case ERROR_WRITE_PROTECT:
    case ERROR_SHARING_VIOLATION:
    case ERROR_CANNOT_MAKE:
    case ERROR_NOACCESS:
    case WSAEACCES:
        return MM_ISO_CACHE_RENAME_TRANSIENT;
    }
#else
    if (mm_native_directory_publish_utf8(cache->path, cache->destination))
        return MM_ISO_CACHE_RENAMED;
    cache->failure->rename_error = errno;
#endif
    return MM_ISO_CACHE_RENAME_FAILED;
}

static int cache_wait(void *context, unsigned milliseconds)
{
#ifdef _WIN32
    Sleep(milliseconds);
#else
    struct timespec remaining, requested;
    requested.tv_sec = milliseconds / 1000;
    requested.tv_nsec = (long)(milliseconds % 1000) * 1000000L;
    while (nanosleep(&requested, &remaining) < 0 && errno == EINTR)
        requested = remaining;
#endif
    (void)context;
    return 1;
}

static int cache_discard(void *context, const char *staging)
{
    CacheFiles *cache = (CacheFiles *)context;
    const int error = mm_native_iso_cache_discard(cache->canonical_parent, staging);
    if (!error)
        return 1;
    cache_path(cache, cache->path, staging, NULL);
    record_failure(cache, MM_NATIVE_ISO_CACHE_DISCARD, error, error > 0 ? cache->path : NULL);
    return 0;
}

MMIsoCachePublishResult mm_native_iso_cache_publish(const MMIsoCachePlan *plan, const MMNativeIsoImage *image,
                                                    const char *parent, char **product, int *reused,
                                                    MMNativeIsoCacheFailure *failure)
{
    CacheFiles cache = {0};
    MMIsoCacheServices services = {NULL, cache_exists, cache_is_link, cache_file_info, cache_read, cache_nonce,
        cache_reserve, cache_copy, cache_make_directory, cache_write, cache_rename, cache_wait, cache_discard};
    MMIsoCachePublication publication;
    MMIsoCachePublishResult result;
    const size_t length = strlen(parent);
    const size_t extra = sizeof(publication.directory) + sizeof(((MMIsoCacheFile *)0)->path) + 2;
    size_t capacity;
    memset(failure, 0, sizeof(*failure));
    services.context = &cache;
    cache.failure = failure;
    if (!ensure_directory(&cache, parent))
        return MM_ISO_CACHE_PUBLISH_IO;
    if (length > (size_t)-1 / 2 - extra)
        return MM_ISO_CACHE_PUBLISH_MEMORY;
    capacity = length + extra;
    cache.path = (char *)malloc(2 * capacity);
    if (!cache.path)
        return MM_ISO_CACHE_PUBLISH_MEMORY;
    cache.image = image;
    cache.parent = parent;
    cache.destination = cache.path + capacity;
    cache.prefix = length;
    memcpy(cache.path, parent, length);
    if (length && !mm_native_is_separator(parent[length - 1]))
        cache.path[cache.prefix++] = (char)mm_native_separator();
    memcpy(cache.destination, cache.path, cache.prefix);
    result = mm_iso_cache_publish(plan, &services, &publication);
    free(cache.canonical_parent);
    if (result == MM_ISO_CACHE_PUBLISHED)
    {
        cache_path(&cache, cache.path, publication.directory, "Microsoft Kids");
        *product = cache.path;
        *reused = publication.reused;
    }
    else
        free(cache.path);
    return result;
}

MMFilePathResult mm_native_iso_cache_asset_path(const char *product, const char *relative_path, char **path, int *error)
{
    const size_t asset = strlen(relative_path);
    size_t prefix = strlen(product);
    char *candidate;
    int present;
    *error = 0;
    while (prefix && !mm_native_is_separator((unsigned char)product[prefix - 1]))
        --prefix;
    if (!prefix)
        return MM_FILE_PATH_MISSING;
    if (asset == (size_t)-1 || prefix > (size_t)-1 - asset - 1)
        return MM_FILE_PATH_MEMORY;
    candidate = malloc(prefix + asset + 1);
    if (!candidate)
        return MM_FILE_PATH_MEMORY;
    memcpy(candidate, product, prefix);
    memcpy(candidate + prefix, relative_path, asset + 1);
    present = mm_native_path_exists_utf8(candidate, error);
    if (!present)
    {
        free(candidate);
        return MM_FILE_PATH_MISSING;
    }
    *path = candidate;
    return present < 0 ? MM_FILE_PATH_STATUS_ERROR : MM_FILE_PATH_FOUND;
}

void mm_native_iso_cache_prepared_clear(MMNativeIsoCachePrepared *prepared)
{
    free(prepared->source);
    free(prepared->product);
    prepared->source = NULL;
    prepared->product = NULL;
    prepared->reused = 0;
}

MMFileClock mm_native_iso_cache_clock(void)
{
#ifdef _WIN32
    return MM_FILE_CLOCK_WINDOWS_FILETIME;
#elif defined(MM_ISO_USES_LIBSTDCXX)
    return MM_FILE_CLOCK_GNU_NANOSECONDS;
#else
    /* The previous libc++ ISO cache stored the count as signed 64-bit. */
    return MM_FILE_CLOCK_UNIX_NANOSECONDS_64;
#endif
}

MMNativeIsoCachePrepareResult mm_native_iso_cache_prepare(const MMNativeIsoCacheRequest *request,
                                                          MMNativeIsoCachePrepared *prepared,
                                                          MMNativeIsoCachePrepareFailure *failure)
{
    MMNativeIsoImage image = {0};
    MMIsoCachePlan *plan = NULL;
    char *source = NULL;
    char *parent = NULL;
    MMFilePathResult path_status;
    MMFileMetadata metadata;
    MMFileMetadataResult metadata_status;
    MMNativeIsoCachePrepareResult result = MM_NATIVE_ISO_CACHE_PREPARED;
    memset(failure, 0, sizeof(*failure));
    if (request->reject_empty_image && !*request->image)
    {
        failure->native_error = EINVAL;
        return MM_NATIVE_ISO_CACHE_PREPARE_SOURCE;
    }
    path_status = mm_file_resolve_utf8(request->image, 0, &source, &failure->native_error);
    if (path_status == MM_FILE_PATH_MEMORY)
        return MM_NATIVE_ISO_CACHE_PREPARE_MEMORY;
    if (path_status != MM_FILE_PATH_FOUND)
        return MM_NATIVE_ISO_CACHE_PREPARE_SOURCE;
#ifdef _WIN32
    /* The Windows adapter historically passed an empty absolute result
     * onward to publication, which reports the invalid cache directory. */
    if (request->parent && !*request->parent)
    {
        parent = mm_native_child_path_utf8("", "");
        if (!parent)
        {
            result = MM_NATIVE_ISO_CACHE_PREPARE_MEMORY;
            goto done;
        }
    }
    else
#endif
    if (request->parent)
        parent = mm_native_absolute_path_utf8_result(request->parent, &failure->native_error);
    if (!parent)
    {
        result = MM_NATIVE_ISO_CACHE_PREPARE_PARENT;
        goto done;
    }
    mm_native_lexical_normalize_utf8(parent);
    failure->scan.directory = mm_native_iso_open(&image, source, &failure->native_error);
    if (failure->native_error)
    {
        result = MM_NATIVE_ISO_CACHE_PREPARE_SIZE;
        goto done;
    }
    if (failure->scan.directory != MM_ISO_OK)
    {
        result = MM_NATIVE_ISO_CACHE_PREPARE_DECODE;
        goto done;
    }
    failure->scan = mm_iso_cache_scan_disc(request->lowercase_product, image.range.length, mm_native_input_read_at,
                                         &image.range, &image.root, &plan);
    if (failure->scan.directory != MM_ISO_OK)
    {
        result = MM_NATIVE_ISO_CACHE_PREPARE_DECODE;
        goto done;
    }
    if (failure->scan.cache != MM_ISO_CACHE_OK)
    {
        result = MM_NATIVE_ISO_CACHE_PREPARE_PLAN;
        goto done;
    }
    if (failure->scan.missing_file)
    {
        result = MM_NATIVE_ISO_CACHE_PREPARE_REQUIRED;
        goto done;
    }
    metadata_status = mm_file_read_metadata_utf8(source, request->file_clock, &metadata, &failure->native_error);
    if (metadata_status != MM_FILE_METADATA_READY)
    {
        result = metadata_status == MM_FILE_METADATA_SIZE_ERROR ? MM_NATIVE_ISO_CACHE_PREPARE_SIZE
                                                               : MM_NATIVE_ISO_CACHE_PREPARE_TIME;
        goto done;
    }
    failure->scan.cache = mm_iso_cache_finish(plan, source, metadata.size, metadata.modified, request->supplements,
                                             request->supplement_count);
    if (failure->scan.cache != MM_ISO_CACHE_OK)
    {
        result = MM_NATIVE_ISO_CACHE_PREPARE_PLAN;
        goto done;
    }
    failure->publication = mm_native_iso_cache_publish(plan, &image, parent, &prepared->product, &prepared->reused,
                                                       &failure->output);
    if (failure->publication != MM_ISO_CACHE_PUBLISHED)
        result = MM_NATIVE_ISO_CACHE_PREPARE_PUBLICATION;

done:
    free(parent);
    mm_iso_cache_plan_destroy(plan);
    mm_native_iso_close(&image);
    if (result == MM_NATIVE_ISO_CACHE_PREPARED)
        prepared->source = source;
    else if (result == MM_NATIVE_ISO_CACHE_PREPARE_SIZE || result == MM_NATIVE_ISO_CACHE_PREPARE_TIME)
        failure->source = source;
    else
        free(source);
    return result;
}
