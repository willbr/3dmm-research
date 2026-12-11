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
/* Create a new directory and return an MM_NATIVE_DIRECTORY_* result.
 * POSIX applies the umask to 0700 for a private directory and 0777 for an
 * ordinary directory. Windows uses its default ACL. Report the OS error
 * through the optional output. */
int mm_native_directory_create_utf8(const char *path, int private_directory, int *error);
/* Rename a directory on its filesystem using the operating system's
 * replacement rules. Publish the native error code on failure, zero on
 * success. The caller may omit the error output. */
int mm_native_directory_rename_utf8(const char *source, const char *destination, int *error);
/* Return an absolute path to the OS temporary directory if it exists and is
 * a directory. The result is owned by the caller and freed with free(). */
char *mm_native_temp_directory_utf8(void);

#ifdef __cplusplus
}
#endif
#endif
