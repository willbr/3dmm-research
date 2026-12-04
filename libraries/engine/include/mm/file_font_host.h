/* Licensed under the MIT License. */
#ifndef MM_ENGINE_FILE_FONT_HOST_H
#define MM_ENGINE_FILE_FONT_HOST_H
#include "font_sources.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { MM_FILE_FONT_DEFAULT_PIXELS = 16 };

typedef struct MMFileFontName
{
    const char *name;
    size_t length;
} MMFileFontName;

typedef struct MMFileFontRoot
{
    const MMNativePathChar *path;
    int recursive;
} MMFileFontRoot;

typedef struct MMFileFontLocations
{
    const MMFileFontRoot *roots;
    size_t root_count;
    const MMNativePathChar *system_bitmap;
    const MMFileFontName *system_families;
    size_t system_family_count;
} MMFileFontLocations;

typedef struct MMFileFontHost
{
    MMFontSources installed;
    MMFontSources bitmap;
    MMFileFontName system_family;
    int explicit_bitmap;
} MMFileFontHost;

/* A zero-initialized host owns no catalogues. The configuration is borrowed
 * during initialization. A failed replacement leaves the host usable.
 * Probe tests a named fallback at the default size with legacy metrics. */
int mm_file_font_host_configure(MMFileFontHost *, const MMFileFontLocations *, MMFontInspect,
                                int (*probe)(const MMFontSource *));
void mm_file_font_host_clear(MMFileFontHost *);

/* Names are counted UTF-8. The selected row belongs to the host. */
const MMFontSource *mm_file_font_host_find(const MMFileFontHost *, const char *, size_t, MMI32 pixels,
                                           int bold, int italic);

/* Visit sorted outline families, followed by the canonical System alias.
 * Return zero on failure or if the visitor stops. */
int mm_file_font_host_families(const MMFileFontHost *, int (*visit)(void *, const char *, size_t, int fixed_pitch),
                               void *);

#ifdef __cplusplus
}
#endif
#endif
