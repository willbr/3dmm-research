/* Licensed under the MIT License. */
#ifndef MM_NATIVE_MOVIE_SAVE_H
#define MM_NATIVE_MOVIE_SAVE_H
#include "native_named_file.h"
#include "string_wire.h"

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

/* Encode a counted native filename into a terminated UTF-8 path. */
int mm_native_filename_utf8(const MMFilenameValue *, char *, size_t capacity);
/* Build a native filename from a UTF-8 path, keeping the prior value on failure. */
int mm_native_filename_build_utf8(const MMFilenameValue *, const char *, MMI32 default_type);

typedef struct MMNativeMovieSaveNames
{
    char working[MM_STRING_UTF8_MAX + 1];
    char destination[MM_STRING_UTF8_MAX + 1];
} MMNativeMovieSaveNames;

typedef enum MMNativeMovieSaveNameStatus
{
    MM_NATIVE_MOVIE_SAVE_NAMES_OK, MM_NATIVE_MOVIE_SAVE_NEEDS_VMM, MM_NATIVE_MOVIE_SAVE_INVALID_NAME
} MMNativeMovieSaveNameStatus;

/* Accept a VMM destination and lend both UTF-8 names through the caller's
 * save scope. Leave output unchanged when a format or name check fails. */
MMNativeMovieSaveNameStatus mm_native_movie_save_names(const MMFilenameValue *working,
    const MMFilenameValue *destination, MMNativeMovieSaveNames *);

#ifdef __cplusplus
}
#endif
#endif
