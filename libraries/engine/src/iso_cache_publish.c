/* Licensed under the MIT License. */
#include "mm/iso_cache_publish.h"
#include <stdlib.h>
#include <string.h>

enum
{
    MAX_GENERATIONS = 1000,
    MAX_STAGES = 100,
    MAX_RENAME_RETRIES = 20,
    RENAME_RETRY_MS = 50
};
static const char prefix[] = "retail-v1-";
static const char staging_prefix[] = ".partial-";
static const char marker[] = ".complete-v1";
static const char sample_directory[] = "Microsoft Kids/Users/Melanie";

static void number_name(char *out, const char *base, const char *separator, unsigned index)
{
    char digits[sizeof(index) * CHAR_BIT];
    size_t length = strlen(base), count = 0;
    memcpy(out, base, length);
    out += length;
    length = strlen(separator);
    memcpy(out, separator, length);
    out += length;
    if (length)
    {
        do
        {
            digits[count++] = (char)('0' + index % 10);
            index /= 10;
        } while (index);
    }
    while (count)
        *out++ = digits[--count];
    *out = '\0';
}

static MMIsoCachePublishResult complete(const MMIsoCachePlan *plan, const MMIsoCacheServices *services,
                                        const char *directory, int *matches)
{
    const char *manifest = mm_iso_cache_manifest(plan);
    size_t expected = strlen(manifest), size, i;
    void *context = services->context;
    char *contents;
    int status, link, equal;
    *matches = 0;
    status = services->is_link(context, directory);
    if (status < 0)
        return MM_ISO_CACHE_PUBLISH_IO;
    if (status)
        return MM_ISO_CACHE_PUBLISHED;
    status = services->file_info(context, directory, marker, &size, NULL);
    if (status < 0)
        return MM_ISO_CACHE_PUBLISH_IO;
    if (!status || size != expected || size > 1024UL * 1024)
        return MM_ISO_CACHE_PUBLISHED;
    contents = (char *)malloc(expected);
    if (!contents)
        return MM_ISO_CACHE_PUBLISH_MEMORY;
    status = services->read_file(context, directory, marker, contents, expected);
    equal = status > 0 && !memcmp(contents, manifest, expected);
    free(contents);
    if (status < 0)
        return MM_ISO_CACHE_PUBLISH_IO;
    if (!equal)
        return MM_ISO_CACHE_PUBLISHED;
    for (i = 0; i < mm_iso_cache_file_count(plan); ++i)
    {
        const MMIsoCacheFile *file = mm_iso_cache_file_at(plan, i);
        status = services->file_info(context, directory, file->path, &size, &link);
        if (status < 0)
            return MM_ISO_CACHE_PUBLISH_IO;
        if (!status || link || size != file->bytes)
            return MM_ISO_CACHE_PUBLISHED;
    }
    *matches = 1;
    return MM_ISO_CACHE_PUBLISHED;
}

static MMIsoCachePublishResult write_stage(const MMIsoCachePlan *plan, const MMIsoCacheServices *services,
                                           const char *staging)
{
    const char *manifest = mm_iso_cache_manifest(plan);
    void *context = services->context;
    size_t i;
    for (i = 0; i < mm_iso_cache_file_count(plan); ++i)
        if (!services->copy_file(context, staging, mm_iso_cache_file_at(plan, i)))
            return MM_ISO_CACHE_PUBLISH_IO;
    if (!services->make_directory(context, staging, sample_directory) ||
        !services->write_file(context, staging, marker, manifest, strlen(manifest)))
        return MM_ISO_CACHE_PUBLISH_IO;
    return MM_ISO_CACHE_PUBLISHED;
}

static MMIsoCachePublishResult publish_stage(const MMIsoCachePlan *plan, const MMIsoCacheServices *services,
                                             const char *base, const char *staging, MMIsoCachePublication *candidate)
{
    unsigned race, retries = 0;
    void *context = services->context;
    for (race = 0;; ++race)
    {
        MMIsoCacheRename rename = services->rename(context, staging, candidate->directory);
        MMIsoCachePublishResult result;
        int exists;
        if (rename == MM_ISO_CACHE_RENAMED)
            return MM_ISO_CACHE_PUBLISHED;
        if (rename == MM_ISO_CACHE_RENAME_IO)
            return MM_ISO_CACHE_PUBLISH_IO;
        exists = services->exists(context, candidate->directory);
        if (exists < 0)
            return MM_ISO_CACHE_PUBLISH_IO;
        if (!exists && rename == MM_ISO_CACHE_RENAME_TRANSIENT && retries < MAX_RENAME_RETRIES)
        {
            ++retries;
            if (!services->wait(context, RENAME_RETRY_MS))
                return MM_ISO_CACHE_PUBLISH_IO;
            continue;
        }
        if (!exists || race >= MAX_GENERATIONS)
            return MM_ISO_CACHE_RENAME_EXHAUSTED;
        result = complete(plan, services, candidate->directory, &candidate->reused);
        if (result != MM_ISO_CACHE_PUBLISHED || candidate->reused)
            return result;
        number_name(candidate->directory, base, "-concurrent-", race);
    }
}

MMIsoCachePublishResult mm_iso_cache_publish(const MMIsoCachePlan *plan, const MMIsoCacheServices *services,
                                             MMIsoCachePublication *publication)
{
    char base[sizeof(prefix) + 16], staging[sizeof(staging_prefix) - 1 + sizeof(base) + 17];
    size_t base_length = sizeof(base) - 1;
    void *context = services->context;
    MMIsoCachePublication candidate = {{0}, 0};
    MMIsoCachePublishResult result;
    unsigned attempt;
    memcpy(base, prefix, sizeof(prefix) - 1);
    memcpy(base + sizeof(prefix) - 1, mm_iso_cache_key(plan), 17);
    for (attempt = 0; attempt < MAX_GENERATIONS; ++attempt)
    {
        int exists;
        number_name(candidate.directory, base, attempt ? "-" : "", attempt);
        exists = services->exists(context, candidate.directory);
        if (exists < 0)
            return MM_ISO_CACHE_PUBLISH_IO;
        if (!exists)
            break;
        result = complete(plan, services, candidate.directory, &candidate.reused);
        if (result != MM_ISO_CACHE_PUBLISHED)
            return result;
        if (candidate.reused)
        {
            *publication = candidate;
            return MM_ISO_CACHE_PUBLISHED;
        }
    }
    if (attempt == MAX_GENERATIONS)
        return MM_ISO_CACHE_GENERATIONS_EXHAUSTED;

    memcpy(staging, staging_prefix, sizeof(staging_prefix) - 1);
    memcpy(staging + sizeof(staging_prefix) - 1, base, base_length);
    staging[sizeof(staging_prefix) - 1 + base_length] = '-';
    for (attempt = 0; attempt < MAX_STAGES; ++attempt)
    {
        int reserved;
        if (!services->nonce(context, staging + sizeof(staging_prefix) + base_length))
            return MM_ISO_CACHE_PUBLISH_IO;
        reserved = services->reserve(context, staging);
        if (reserved < 0)
            return MM_ISO_CACHE_PUBLISH_IO;
        if (reserved)
            break;
    }
    if (attempt == MAX_STAGES)
        return MM_ISO_CACHE_STAGES_EXHAUSTED;

    result = write_stage(plan, services, staging);
    if (result == MM_ISO_CACHE_PUBLISHED)
        result = publish_stage(plan, services, base, staging, &candidate);
    if (result != MM_ISO_CACHE_PUBLISHED || candidate.reused)
    {
        if (!services->discard(context, staging) && result == MM_ISO_CACHE_PUBLISHED)
        {
            services->discard(context, staging);
            result = MM_ISO_CACHE_PUBLISH_IO;
        }
    }
    if (result == MM_ISO_CACHE_PUBLISHED)
        *publication = candidate;
    return result;
}
