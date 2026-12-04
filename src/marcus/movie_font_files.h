/* Licensed under the MIT License. */
#ifndef MARCUS_MOVIE_FONT_FILES_H
#define MARCUS_MOVIE_FONT_FILES_H
#include "mm/content_vfs.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusBundledFontSink
{
    void *context;
    /* The buffer remains writable until add or until loading fails. */
    void *(*buffer)(void *, size_t bytes);
    int (*add)(void *);
} MarcusBundledFontSink;

/* Mount the regular font files in a UTF-8 directory and send their bytes to
 * the sink in VFS order. The caller owns the VFS and sink and discards both
 * on failure. The optional detail is borrowed from the VFS on read errors. */
const char *marcus_read_bundled_fonts(const char *directory, MMVfs *, const MarcusBundledFontSink *, const char **detail);

#ifdef __cplusplus
}
#endif
#endif
