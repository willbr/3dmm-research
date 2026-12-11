#ifndef MARCUS_MEDIA_PREPARE_H
#define MARCUS_MEDIA_PREPARE_H

#include "media.h"
#include "media_pack.h"
#include "mm/native_iso_cache.h"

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
    /* Borrow the preference directory until media preparation returns. The
     * ISO service defaults to native preparation and transfers the paths to
     * the coordinator. The request and diagnostics are borrowed by base_error. */
    const char *(*preference_directory)(void *);
    MMNativeIsoCachePrepareResult (*prepare_base)(void *, const MMNativeIsoCacheRequest *, MMNativeIsoCachePrepared *,
                                                  MMNativeIsoCachePrepareFailure *);
    void (*base_error)(void *, const MMNativeIsoCacheRequest *, MMNativeIsoCachePrepareResult,
                       const MMNativeIsoCachePrepareFailure *);
    const MarcusMediaPackFiles *pack_files;
    MarcusMediaPackResult (*prepare_pack)(const MMStockExpansionDefinition *, const char *root, const char *target,
                                          const MarcusMediaPackInput *, const MarcusMediaPackFiles *, int *publish_error);
    void (*pack_error)(void *, const MMStockExpansionDefinition *, MarcusMediaPackResult, int publish_error);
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
