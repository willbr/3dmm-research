/* Licensed under the MIT License. */
#ifndef MM_ENGINE_NATIVE_ISO_CACHE_H
#define MM_ENGINE_NATIVE_ISO_CACHE_H
#include "file_identity.h"
#include "iso_cache_publish.h"
#include "native_iso.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMNativeIsoCacheOutput
{
    MM_NATIVE_ISO_CACHE_WRITTEN,
    MM_NATIVE_ISO_CACHE_CREATE_ERROR,
    MM_NATIVE_ISO_CACHE_EXTENT_ERROR,
    MM_NATIVE_ISO_CACHE_READ_ERROR,
    MM_NATIVE_ISO_CACHE_WRITE_ERROR,
    MM_NATIVE_ISO_CACHE_CLOSE_ERROR
} MMNativeIsoCacheOutput;

/* Write a planned asset into the caller's stage. Borrow image and file.
 * The first failure wins and the output stream is closed before returning.
 * The stage owner deals with any partial output. */
MMNativeIsoCacheOutput mm_native_iso_cache_write_asset(const MMNativeIsoImage *image, const char *path,
                                                      const MMIsoCacheFile *file);
/* Write and close the publication manifest. All failures return zero. */
int mm_native_iso_cache_write_manifest(const char *path, const void *data, size_t bytes);

/* If link is supplied, report a symbolic-link leaf without reading its size.
 * Otherwise follow the leaf and return the size of a regular file. A missing
 * entry or failed metadata lookup is a miss and leaves bytes untouched. */
int mm_native_iso_cache_file_info(const char *path, size_t *bytes, int *link);
/* Read exactly bytes and check EOF on the same open stream. A failed read
 * may leave a prefix of the file in data. */
int mm_native_iso_cache_read_manifest(const char *path, void *data, size_t bytes);

/* Remove a reserved ISO stage under its recorded canonical parent. Return
 * zero on removal or confirmed absence, a native error on failure, or minus
 * one if the stage name is invalid. */
int mm_native_iso_cache_discard(const char *parent, const char *stage);

typedef enum MMNativeIsoCacheOperation
{
    MM_NATIVE_ISO_CACHE_NO_FAILURE,
    MM_NATIVE_ISO_CACHE_EXISTS,
    MM_NATIVE_ISO_CACHE_CREATE_PARENT,
    MM_NATIVE_ISO_CACHE_RESERVE,
    MM_NATIVE_ISO_CACHE_ASSET,
    MM_NATIVE_ISO_CACHE_MANIFEST,
    MM_NATIVE_ISO_CACHE_DISCARD,
    MM_NATIVE_ISO_CACHE_NONCE_OPEN,
    MM_NATIVE_ISO_CACHE_NONCE_READ,
    MM_NATIVE_ISO_CACHE_DIAGNOSTIC_MEMORY
} MMNativeIsoCacheOperation;

typedef struct MMNativeIsoCacheFailure
{
    MMNativeIsoCacheOperation operation;
    int native_error;
    int rename_error;
    int occupied_leaf;
    MMNativeIsoCacheOutput asset_error;
    char *path;
} MMNativeIsoCacheFailure;

/* Use a finished plan and a normalized, absolute UTF-8 cache parent.
 * On success publish the owned product path and reuse flag. On failure leave
 * both untouched. Initialize failure on every call and record the first
 * failed operation, with its path if applicable. Free the product path
 * and failure.path with free(). */
MMIsoCachePublishResult mm_native_iso_cache_publish(const MMIsoCachePlan *, const MMNativeIsoImage *,
                                                    const char *parent, char **product, int *reused,
                                                    MMNativeIsoCacheFailure *);

/* Probe a cache-relative asset at the generation containing product. The
 * caller supplies a published product and a relative asset name. On FOUND
 * or STATUS_ERROR, path owns the candidate and must be freed with free().
 * A miss or allocation failure leaves path untouched. */
MMFilePathResult mm_native_iso_cache_asset_path(const char *product, const char *relative_path,
                                               char **path, int *error);

typedef struct MMNativeIsoCacheRequest
{
    const char *image;
    const char *parent;
    const MMIsoCacheSupplement *supplements;
    size_t supplement_count;
    MMFileClock file_clock;
    int lowercase_product;
    int reject_empty_image;
} MMNativeIsoCacheRequest;

/* Match the cache key used by the former filesystem adapter on this build. */
MMFileClock mm_native_iso_cache_clock(void);

typedef struct MMNativeIsoCachePrepared
{
    char *product, *source;
    int reused;
} MMNativeIsoCachePrepared;

/* Release both owned paths and reset an initialized cache result. */
void mm_native_iso_cache_prepared_clear(MMNativeIsoCachePrepared *);

typedef enum MMNativeIsoCachePrepareResult
{
    MM_NATIVE_ISO_CACHE_PREPARED,
    MM_NATIVE_ISO_CACHE_PREPARE_MEMORY,
    MM_NATIVE_ISO_CACHE_PREPARE_SOURCE,
    MM_NATIVE_ISO_CACHE_PREPARE_PARENT,
    MM_NATIVE_ISO_CACHE_PREPARE_DECODE,
    MM_NATIVE_ISO_CACHE_PREPARE_SIZE,
    MM_NATIVE_ISO_CACHE_PREPARE_TIME,
    MM_NATIVE_ISO_CACHE_PREPARE_PLAN,
    MM_NATIVE_ISO_CACHE_PREPARE_REQUIRED,
    MM_NATIVE_ISO_CACHE_PREPARE_PUBLICATION
} MMNativeIsoCachePrepareResult;

typedef struct MMNativeIsoCachePrepareFailure
{
    int native_error;
    char *source;
    MMIsoCacheScanResult scan;
    MMIsoCachePublishResult publication;
    MMNativeIsoCacheFailure output;
} MMNativeIsoCachePrepareFailure;

/* Resolve the image, read its retail directory, assemble the plan, and
 * publish through the native cache. Borrow request strings and supplements.
 * Resolve and normalize the UTF-8 parent after resolving the image path
 * and before opening the image. On success, prepared owns the product
 * path and the canonical ISO source used to build it. Release them with
 * mm_native_iso_cache_prepared_clear or free(). On failure prepared remains untouched.
 * Diagnostics are initialized on every call. Free failure.source and
 * failure.output.path with free(). The missing filename is static. */
MMNativeIsoCachePrepareResult mm_native_iso_cache_prepare(const MMNativeIsoCacheRequest *,
                                                          MMNativeIsoCachePrepared *, MMNativeIsoCachePrepareFailure *);

#ifdef __cplusplus
}
#endif
#endif
