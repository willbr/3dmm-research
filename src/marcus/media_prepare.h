#ifndef MARCUS_MEDIA_PREPARE_H
#define MARCUS_MEDIA_PREPARE_H

#include "media.h"
#include "mm/stock_content.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MarcusMediaSource
{
    MARCUS_MEDIA_BASE, MARCUS_MEDIA_DORAEMON, MARCUS_MEDIA_COMMUNITY, MARCUS_MEDIA_NICK_ISO,
    MARCUS_MEDIA_NICK_FIXUPS, MARCUS_MEDIA_FRANKIE, MARCUS_MEDIA_SOURCE_COUNT,
    MARCUS_MEDIA_NO_SOURCE = -1
} MarcusMediaSource;

typedef enum MarcusMediaLocation
{
    MARCUS_MEDIA_EXPLICIT, MARCUS_MEDIA_BESIDE_EXECUTABLE, MARCUS_MEDIA_WORKSPACE
} MarcusMediaLocation;

typedef enum MarcusMediaPathResult
{
    MARCUS_MEDIA_PATH_FOUND, MARCUS_MEDIA_PATH_MISSING, MARCUS_MEDIA_PATH_STATUS_ERROR,
    MARCUS_MEDIA_PATH_CANONICAL_ERROR, MARCUS_MEDIA_PATH_MEMORY
} MarcusMediaPathResult;

/* Resolve a UTF-8 candidate. Inferred candidates must name regular files.
 * On success the caller owns the UTF-8 result and releases it with free().
 * Leave the path untouched on a miss or failure. Report zero as the error
 * on a match or miss, and the native code on a status or canonical error. */
MarcusMediaPathResult marcus_resolve_media_candidate(const char *path, MarcusMediaLocation location,
                                                     char **resolved, int *error);

typedef struct MarcusMediaIdentity
{
    const char *path, *size, *modified;
} MarcusMediaIdentity;

typedef enum MarcusMediaFileClock
{
    MARCUS_MEDIA_UNIX_NANOSECONDS, MARCUS_MEDIA_GNU_NANOSECONDS, MARCUS_MEDIA_WINDOWS_FILETIME
} MarcusMediaFileClock;

typedef struct MarcusMediaMetadata
{
    char size[21], modified[31];
} MarcusMediaMetadata;

typedef enum MarcusMediaMetadataResult
{
    MARCUS_MEDIA_METADATA_READY, MARCUS_MEDIA_METADATA_SIZE_ERROR, MARCUS_MEDIA_METADATA_TIME_ERROR
} MarcusMediaMetadataResult;

/* Preserve the decimal values written by the original file-clock ABI.
 * Publish both fields together and return native errors through error. */
MarcusMediaMetadataResult marcus_read_media_metadata(const char *path, MarcusMediaFileClock clock,
                                                    MarcusMediaMetadata *metadata, int *error);

typedef struct MarcusMediaOutput
{
    char *resources, *content, *description;
    size_t resources_size, content_size, description_size;
} MarcusMediaOutput;

typedef struct MarcusMediaServices
{
    void *context;
    /* Keep a resolved path by source. Return one for a match, zero for a
     * missing inferred candidate, or negative for a native error. */
    int (*resolve)(void *, MarcusMediaSource, MarcusMediaLocation, const char *path);
    /* Lend canonical UTF-8 path and decimal metadata through the next call.
     * The remaining callbacks return nonzero on success. */
    int (*identity)(void *, MarcusMediaSource, MarcusMediaIdentity *);
    int (*prepare_base)(void *, const char *cache_directory, const char *cache_key);
    int (*prepare_iso_pack)(void *, MMStockExpansion, MarcusMediaSource image, MarcusMediaSource base,
                            MarcusMediaSource fixups);
    int (*prepare_community_pack)(void *, MMStockExpansion, MarcusMediaSource, const char *installer);
    int (*mark_media)(void *, const char *product, const char *marker);
    /* Resolve a child of the marked product, or the product itself for a NULL
     * leaf. Lend the UTF-8 path through the next host call. */
    int (*product_path)(void *, const char *leaf, const char **path);
    /* Lend the canonical input path until preparation returns. */
    int (*source_path)(void *, MarcusMediaSource, const char **path);
} MarcusMediaServices;

typedef enum MarcusMediaResult
{
    MARCUS_MEDIA_READY, MARCUS_MEDIA_SKIPPED, MARCUS_MEDIA_OPTION_CONFLICT, MARCUS_MEDIA_NEEDS_BASE,
    MARCUS_MEDIA_HOST_ERROR, MARCUS_MEDIA_PATH_LIMIT
} MarcusMediaResult;

MarcusMediaResult marcus_prepare_media_inputs(const MarcusMediaOptions *, const MarcusMediaOutput *,
                                               const MarcusMediaServices *);

#ifdef __cplusplus
}
#endif
#endif
