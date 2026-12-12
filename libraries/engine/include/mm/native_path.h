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
/* As above, with a native error code on failure and zero on success. */
char *mm_native_absolute_path_utf8_result(const char *path, int *error);
/* Convert a terminated native path to UTF-8. Windows accepts ANSI bytes
 * or UTF-16 units. POSIX copies native path bytes. Free the returned path
 * with free(). The optional error receives zero or a native error code. */
char *mm_native_path_to_utf8(const void *path, unsigned unit, int *error);
/* Convert a UTF-8 path to the legacy narrow path encoding without replacing
 * characters that cannot be represented. Free with free(). */
char *mm_native_legacy_path_utf8(const char *path, int *error);
#ifdef _WIN32
/* Convert UTF-8 for legacy diagnostic display, allowing unmappable characters
 * to use the code page's default character. Free the result with free(). */
char *mm_native_path_display(const char *path, int *error);
#endif
/* Lexically normalize an absolute UTF-8 path without opening it. Free with free(). */
char *mm_native_normalized_path_utf8(const char *path);
/* As above, with a native error code on failure and zero on success. */
char *mm_native_normalized_path_utf8_result(const char *path, int *error);
/* Test for an absolute native path by syntax, without reading the filesystem
 * or resolving the current directory. Null and empty paths are relative. */
int mm_native_path_is_absolute_utf8(const char *path);
/* Compare stored path components without opening files. Separator runs
 * compare equally. Root names, case, dot components, and a trailing empty
 * component retain their spelling. A null path never compares equal. */
int mm_native_lexical_path_equal_utf8(const char *left, const char *right);
/* Normalize the components of a mutable absolute path in place. Preserve
 * the native root name and replace separator runs with the native separator. */
void mm_native_lexical_normalize_utf8(char *path);
/* Copy the lexical parent, preserving the root and unresolved components.
 * A trailing separator denotes an empty leaf. Free with free(). */
char *mm_native_parent_path_utf8(const char *path);
/* Borrow the last lexical component, or the terminating NUL for a root or
 * a trailing separator. A Windows drive prefix is outside the filename. */
const char *mm_native_path_basename_utf8(const char *path);
/* Resolve path lexically against directory without opening or normalizing it.
 * Absolute paths replace directory. Windows root-relative paths keep the
 * directory's drive and drive-relative paths append only to the same drive.
 * Free with free(). */
char *mm_native_join_path_utf8(const char *directory, const char *path);
/* Append a flat UTF-8 leaf using the native separator. An empty directory
 * copies the leaf. Free the returned path with free(). */
char *mm_native_child_path_utf8(const char *directory, const char *leaf);
/* Resolve an existing UTF-8 path to its absolute path, following links.
 * Free the returned path with free(). The optional error receives the
 * native code on failure and zero on success. */
char *mm_native_canonical_path_utf8(const char *path, int *error);
/* Resolve a staging parent, retaining the extended path on Windows so the
 * cleanup can reopen it. Ownership and errors match canonical_path_utf8. */
char *mm_native_canonical_stage_parent_utf8(const char *path, int *error);
/* Query the target of a UTF-8 path, following links. Return one for an
 * existing object, zero for a missing target and minus one on a lookup
 * failure. Report the native error on failure and zero otherwise. */
int mm_native_path_exists_utf8(const char *path, int *error);
/* Follow links and test for a regular file. Return one for a regular file,
 * zero for a missing target or a different file type, and minus one on
 * lookup failure. Report the native error on failure and zero otherwise. */
int mm_native_path_is_regular_utf8(const char *path, int *error);
/* As above, for directories. Follow links to their targets. */
int mm_native_path_is_directory_utf8(const char *path, int *error);
/* Follow the path and check for an empty directory. Return one for an
 * empty directory, zero for a missing, non-directory or occupied path,
 * and minus one for a native error. On error, scanning distinguishes
 * enumeration failures from the initial status lookup. */
int mm_native_directory_is_empty_utf8(const char *path, int *error, int *scanning);
/* Check the symbolic-link type at the leaf, without following that leaf.
 * Windows junctions have a distinct type. Return zero if lookup fails. */
int mm_native_path_is_symlink_utf8(const char *path);
/* As above, with -1 and a native error on lookup failure. Missing paths
 * return zero, while a dangling symbolic link still returns one. */
int mm_native_path_symlink_status_utf8(const char *path, int *error);
/* Query the size of a regular file by UTF-8 path, following links. Publish
 * both words on success. This needs only metadata access and leaves the
 * output untouched on failure. */
int mm_native_path_size_utf8(const char *path, MMWide *size);
typedef struct MMNativeFileTime
{
    /* Windows FILETIME ticks, or POSIX Unix seconds and fractional nanos. */
    MMWide count;
    MMU32 nanoseconds;
} MMNativeFileTime;
/* Follow links and return zero on success or a native error code on failure.
 * The size is an unsigned count in two words. Windows also reports the native
 * size of directories. Only publish the requested output on success. */
int mm_native_path_file_size_utf8(const char *path, MMWide *size);
int mm_native_path_modified_utf8(const char *path, MMNativeFileTime *modified);
typedef enum MMNativeScanOperation
{
    MM_NATIVE_SCAN_STATUS, MM_NATIVE_SCAN_OPEN, MM_NATIVE_SCAN_NEXT, MM_NATIVE_SCAN_ENTRY, MM_NATIVE_SCAN_NAME
} MMNativeScanOperation;
typedef void (*MMNativeScanFailure)(void *, MMNativeScanOperation, const char *leaf, int native_error);
/* Follow the directory path and visit each entry name, including directories,
 * links and empty files. Return one on completion, zero when the visitor
 * stops, or minus one on a native scan error. */
int mm_native_visit_entries_utf8(const char *directory, int (*visit)(void *, const char *name),
                                MMNativeScanFailure failure, void *context);
typedef struct MMNativeDirectoryEntry
{
    const char *name;
    int metadata, directory;
    MMWide size;
    MMNativeFileTime modified;
} MMNativeDirectoryEntry;
/* As above, with a borrowed row. When metadata is zero, only name is set.
 * Windows supplies metadata from the directory scan for ordinary entries.
 * POSIX reads metadata relative to the open directory and follows links. */
int mm_native_visit_directory_utf8(const char *directory, int (*visit)(void *, const MMNativeDirectoryEntry *),
                                  MMNativeScanFailure failure, void *context);
/* Admit a real directory and visit its nonempty regular entries. Check
 * directory and entry types without following links at either leaf.
 * Return one on completion, zero for an absent or non-directory leaf,
 * and minus one on a scan error or a stopped visitor. The optional
 * failure callback borrows an entry name when available. */
int mm_native_visit_nonempty_files_utf8(const char *directory, int (*visit)(void *, const char *name),
                                        MMNativeScanFailure failure, void *context);
/* Create a new directory and return an MM_NATIVE_DIRECTORY_* result.
 * POSIX applies the umask to 0700 for a private directory and 0777 for an
 * ordinary directory. Windows uses its default ACL. Report the OS error
 * through the optional output. */
int mm_native_directory_create_utf8(const char *path, int private_directory, int *error);
/* Create an ordinary directory. Report a collision only when the occupied
 * path resolves to a directory. Other conflicts report a native error. */
int mm_native_directory_reserve_utf8(const char *path, int *error);
/* Ensure the path and its parents exist with ordinary permissions. Follow
 * existing directory links. Return one on success, zero when a non-directory
 * occupies the requested leaf, and minus one for other failures. Report the
 * native error on failure and zero on success. */
int mm_native_directory_ensure_utf8(const char *path, int *error);
/* Under a canonical parent, remove one flat entry from a real staging
 * directory, or remove the staging directory itself if entry is NULL.
 * Removal is nonrecursive and does not follow entry or stage links.
 * Return zero on removal or confirmed absence, or a native error. */
int mm_native_remove_stage_entry_utf8(const char *parent, const char *stage, const char *entry);
/* Remove one entry without following its final link. Directories must be
 * empty. Return one on removal, zero if absent, or minus one with a native error. */
int mm_native_remove_entry_utf8(const char *path, int *error);
/* Copy a regular file to a new path, preserving source access bits on POSIX
 * and the native copy attributes on Windows. Return zero or a native error.
 * Set cleanup when the copy created the output or may have left a partial
 * output on failure. A detected destination collision has no cleanup. */
int mm_native_copy_file_utf8(const char *source, const char *destination, int *cleanup);
/* Rename a directory on its filesystem using the operating system's
 * replacement rules. Publish the native error code on failure, zero on
 * success. The caller may omit the error output. */
int mm_native_directory_rename_utf8(const char *source, const char *destination, int *error);
/* Publish a directory, returning zero or the native error. Use exclusive
 * rename when available. Otherwise check destination absence before rename. */
int mm_native_directory_publish_utf8_result(const char *source, const char *destination);
/* Rename a file and replace an existing destination. Windows also allows
 * the native cross-volume file move. Return zero or a native error code. */
int mm_native_file_rename_utf8(const char *source, const char *destination);
/* Return an absolute path to the OS temporary directory if it exists and is
 * a directory. The result is owned by the caller and freed with free(). */
char *mm_native_temp_directory_utf8(void);

#ifdef __cplusplus
}
#endif
#endif
