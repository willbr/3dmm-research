/* Licensed under the MIT License. */
#ifndef MM_ENGINE_FONT_SOURCES_H
#define MM_ENGINE_FONT_SOURCES_H
#include "font_catalog.h"
#include "native_files.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMFontBytes
{
    unsigned char *data;
    size_t size;
} MMFontBytes;

typedef struct MMFontSourceInfo
{
    MMFontCatalogFace face;
    MMI32 face_index;
    int fixed_pitch;
} MMFontSourceInfo;

typedef struct MMFontSourceAsset MMFontSourceAsset;
typedef struct MMFontSource
{
    MMFontSourceInfo info;
    const MMNativePathChar *path; /* Null for a bundled source. */
    const MMFontSourceAsset *asset;
} MMFontSource;

typedef struct MMFontSources
{
    MMFontSource *faces;
    size_t count, capacity;
    MMFontSourceAsset *assets;
} MMFontSources;

/* Inspect a font and report faces in collection order. A reported family is
 * borrowed during the callback. Abort and return zero if the callback fails. */
typedef int (*MMFontInspect)(const unsigned char *, size_t, int (*face)(void *, const MMFontSourceInfo *), void *);

/* An empty byte buffer or catalogue is zero-initialized. Allocate replaces
 * the buffer on success. Clear restores the empty state. */
int mm_font_bytes_allocate(MMFontBytes *, size_t);
void mm_font_bytes_clear(MMFontBytes *);
#ifdef _WIN32
/* Read an independently owned font buffer using the Windows read-only share.
 * Failure leaves the output intact. */
int mm_font_bytes_read_utf16(const wchar_t *, MMFontBytes *);
#endif
void mm_font_sources_clear(MMFontSources *);

/* Register all inspected faces or leave the catalogue unchanged. File
 * registration keeps the first face for each exact path and collection index.
 * Memory registration consumes the byte buffer, including on failure. */
int mm_font_sources_add_file(MMFontSources *, const MMNativePathChar *, MMFontInspect);
int mm_font_sources_add_memory(MMFontSources *, MMFontBytes *, MMFontInspect);
/* Register readable fonts in native directory order. A file that cannot be
 * registered does not interrupt the directory walk. */
int mm_font_sources_add_tree(MMFontSources *, const MMNativePathChar *, unsigned depth, MMFontInspect);

/* The view borrows the catalogue. Rows and family strings remain valid until
 * the next successful registration or until the catalogue is cleared. */
MMFontCatalogSource mm_font_sources_catalog(const MMFontSources *);

/* Reopen a file source or copy a bundled source. The resulting buffer owns
 * its bytes independently of the catalogue. Failure leaves it unchanged. */
int mm_font_source_read(const MMFontSource *, MMFontBytes *);

#ifdef __cplusplus
}
#endif
#endif
