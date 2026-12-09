#ifndef MM_ENGINE_NATIVE_CHUNKY_IMPORT_H
#define MM_ENGINE_NATIVE_CHUNKY_IMPORT_H

#include "chunky_assembly.h"
#include "native_named_file.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMNativeChunkyImport
{
    MMFilenameValue filename;
    MMFilenameCaseHost lookup;
    int include_search; /* Classic Windows uses INCLUDE. Portable builds resolve case. */
} MMNativeChunkyImport;

/* Resolve the counted lexer text into the caller's native filename storage.
 * Returned file, owner and display views are borrowed until the next lookup. */
MMChunkyImportPath mm_native_chunky_resolve_import(void *, const MMLexText *);

#ifdef __cplusplus
}
#endif
#endif
