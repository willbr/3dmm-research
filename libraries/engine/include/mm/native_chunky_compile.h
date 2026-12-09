#ifndef MM_NATIVE_CHUNKY_COMPILE_H
#define MM_NATIVE_CHUNKY_COMPILE_H

#include "chunky_assembly.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMNativeChunkyCompileHost
{
    const MMChunkyArchiveOutput *output;
    void *context;
    void (*write_line)(void *, const void *);
    void (*setup_error)(void *, int);
    void (*read_failed)(void);
    void (*save_error)(void *, int missing_main);
    const MMBitmapImportDiagnostics *bitmap;
    const MMPictureImportHost *picture;
    int include_search;
    /* Optional legacy filename binding. With this override, picture imports
     * use the returned native object instead of the registered path. */
    void *import_workspace;
    MMChunkyImportPath (*resolve_import)(void *, const MMLexText *);
} MMNativeChunkyCompileHost;

/* Bind one standalone compile to the supplied registered file and naming
 * services. Paths and callbacks are borrowed until the call returns. */
int mm_native_chunky_compile(MMFilenameValue *source, MMFilenameValue *destination,
                             const MMNativeChunkyCompileHost *);

#ifdef __cplusplus
}
#endif
#endif
