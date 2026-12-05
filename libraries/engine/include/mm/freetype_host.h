/* Licensed under the MIT License. */
#ifndef MM_FREETYPE_HOST_H
#define MM_FREETYPE_HOST_H
#include "file_font_host.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Configure a file catalogue using FreeType inspection and legacy metrics.
 * A failed replacement leaves the existing catalogue usable. */
int mm_freetype_host_configure(MMFileFontHost *, const MMFileFontLocations *);

/* Borrow the process-wide default catalogue. Location discovery can retry on
 * failure. A completed discovery with no usable System face has an empty
 * catalogue. The result remains valid until process exit. */
const MMFileFontHost *mm_studio_file_font_host(void);

#ifdef __cplusplus
}
#endif
#endif
