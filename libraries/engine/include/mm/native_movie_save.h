/* Licensed under the MIT License. */
#ifndef MM_NATIVE_MOVIE_SAVE_H
#define MM_NATIVE_MOVIE_SAVE_H
#include "native_named_file.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMMovieSaveServices;
typedef struct MMNativeMovieSavePaths
{
    MMNativeFilename archive_scratch;
    MMFilenameValue scratch, container;
    MMI32 temporary_type;
} MMNativeMovieSavePaths;

/* Lend archive scratch and the document's retained container name to one
 * save scope. Each stage owns its filename and directory reservation. */
void mm_native_movie_save_bind_paths(MMNativeMovieSavePaths *, MMNativeFilename *container,
                                     MMI32 temporary_type, struct MMMovieSaveServices *);

#ifdef __cplusplus
}
#endif
#endif
