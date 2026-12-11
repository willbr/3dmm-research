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

#ifdef __cplusplus
}
#endif
#endif
