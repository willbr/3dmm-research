#ifndef MARCUS_MEDIA_PREPARE_H
#define MARCUS_MEDIA_PREPARE_H

#include "media.h"
#include "mm/native_iso_cache.h"
#include "mm/stock_content.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MarcusMediaSource
{
    MARCUS_MEDIA_BASE, MARCUS_MEDIA_DORAEMON, MARCUS_MEDIA_COMMUNITY, MARCUS_MEDIA_NICK_ISO,
    MARCUS_MEDIA_NICK_FIXUPS, MARCUS_MEDIA_FRANKIE, MARCUS_MEDIA_SOURCE_COUNT
} MarcusMediaSource;

typedef enum MarcusMediaLocation
{
    MARCUS_MEDIA_EXPLICIT, MARCUS_MEDIA_BESIDE_EXECUTABLE, MARCUS_MEDIA_WORKSPACE
} MarcusMediaLocation;

typedef enum MarcusMediaFileError
{
    MARCUS_MEDIA_FILE_STATUS, MARCUS_MEDIA_FILE_CANONICAL, MARCUS_MEDIA_FILE_SIZE, MARCUS_MEDIA_FILE_TIME
} MarcusMediaFileError;

typedef struct MarcusMediaOutput
{
    char *resources, *content, *description;
    size_t resources_size, content_size, description_size;
} MarcusMediaOutput;

typedef struct MarcusMediaServices
{
    void *context;
    const char *beside, *workspace;
    MMFileClock cache_clock, iso_clock;
    /* Optional file services. The defaults use the native UTF-8 identities.
     * A matching path belongs to the coordinator and is released with free(). */
    MMFilePathResult (*resolve_file)(void *, MarcusMediaSource, MarcusMediaLocation, const char *candidate,
                                      char **resolved, int *error);
    MMFileMetadataResult (*read_metadata)(void *, MarcusMediaSource, const char *path, MMFileClock,
                                           MMFileMetadata *, int *error);
    void (*file_error)(void *, MarcusMediaFileError, const char *path, int error);
    /* Supply the cache parent or its resolver. The ISO service transfers the
     * root to the coordinator, which lends diagnostics to base_error. */
    int (*base_request)(void *, const char *cache_directory, const char *cache_key, MMNativeIsoCacheRequest *);
    MMNativeIsoCachePrepareResult (*prepare_base)(const MMNativeIsoCacheRequest *, char **root, int *reused,
                                                  MMNativeIsoCachePrepareFailure *);
    void (*base_error)(void *, const char *image, MMNativeIsoCachePrepareResult, const MMNativeIsoCachePrepareFailure *);
    /* Pack callbacks borrow the prepared root and canonical input paths.
     * A pack without a base or fixups receives NULL for those paths. */
    int (*prepare_iso_pack)(void *, const char *root, MMStockExpansion, const char *image,
                            const char *base, const char *fixups);
    int (*prepare_community_pack)(void *, const char *root, MMStockExpansion, const char *archive,
                                  const char *installer);
    /* Optional marker service. The default opens and holds the native file
     * until the media paths have been published. */
    int (*mark_media)(void *, const char *path);
} MarcusMediaServices;

typedef enum MarcusMediaResult
{
    MARCUS_MEDIA_READY, MARCUS_MEDIA_SKIPPED, MARCUS_MEDIA_OPTION_CONFLICT, MARCUS_MEDIA_NEEDS_BASE,
    MARCUS_MEDIA_HOST_ERROR, MARCUS_MEDIA_PATH_LIMIT, MARCUS_MEDIA_MEMORY, MARCUS_MEDIA_MARK_ERROR
} MarcusMediaResult;

MarcusMediaResult marcus_prepare_media_inputs(const MarcusMediaOptions *, const MarcusMediaOutput *,
                                               const MarcusMediaServices *);

#ifdef __cplusplus
}
#endif
#endif
