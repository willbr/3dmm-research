/* Licensed under the MIT License. */
#ifndef MM_ENGINE_NATIVE_ISO_CACHE_H
#define MM_ENGINE_NATIVE_ISO_CACHE_H
#include "iso_cache_plan.h"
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

#ifdef __cplusplus
}
#endif
#endif
