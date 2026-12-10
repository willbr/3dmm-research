/* Licensed under the MIT License. */
#ifndef MM_NATIVE_PATH_H
#define MM_NATIVE_PATH_H
#include "wide.h"
#ifdef __cplusplus
extern "C" {
#endif

/* Resolve against the current directory without requiring the path to exist.
 * Windows uses the wide path API. POSIX keeps the original components so the
 * kernel can resolve symlinks and parent traversal in order. Free with free(). */
char *mm_native_absolute_path_utf8(const char *path);
/* Lexically normalize an absolute UTF-8 path without opening it. Free with free(). */
char *mm_native_normalized_path_utf8(const char *path);
/* Query the size of a regular file by UTF-8 path, following links. Publish
 * both words on success. This needs only metadata access and leaves the
 * output untouched on failure. */
int mm_native_path_size_utf8(const char *path, MMWide *size);
/* Return an absolute path to the OS temporary directory if it exists and is
 * a directory. The result is owned by the caller and freed with free(). */
char *mm_native_temp_directory_utf8(void);

#ifdef __cplusplus
}
#endif
#endif
