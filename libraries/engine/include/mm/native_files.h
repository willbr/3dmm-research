/* Native file services converted from Kauai platform_files backends.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_NATIVE_FILES_H
#define MM_ENGINE_NATIVE_FILES_H
#include "read_stream.h"
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
#ifdef UNICODE
typedef unsigned short MMNativePathChar;
#else
typedef char MMNativePathChar;
#endif
enum { MM_NATIVE_OPEN_EXISTING, MM_NATIVE_CREATE_ALWAYS, MM_NATIVE_CREATE_EXCLUSIVE };
enum { MM_NATIVE_FILE_OPEN_OK, MM_NATIVE_FILE_OPEN_FAILED, MM_NATIVE_FILE_OPEN_INVALID_PATH,
       MM_NATIVE_FILE_OPEN_ENCODING, MM_NATIVE_FILE_OPEN_MEMORY };
enum { MM_NATIVE_FOUND, MM_NATIVE_MISSING, MM_NATIVE_ERROR };
enum { MM_NATIVE_ENTRY, MM_NATIVE_END, MM_NATIVE_ITERATION_ERROR };
typedef struct MMNativeOpenOptions { int write, deny_read, deny_write, creation; } MMNativeOpenOptions;
typedef struct MMNativePathInfo { int directory, hidden, system, read_only, link; } MMNativePathInfo;
/* Windows implementation: ANSI or UTF-16 native paths selected by UNICODE.
 * All translation units sharing an instance use the same selection. Handles
 * are opaque owned OS resources; close once. Directory names borrow at least
 * 1024 native units; first/next publish SDK name bytes and metadata on entry.
 * Sizes/seek/resize stop at signed 32-bit; I/O uses unsigned 32-bit byte counts.
 * I/O requires exact byte
 * transfers, with no retries. Failed resize may move the Windows file position.
 * Size failure leaves its output untouched. Info failure leaves metadata alone.
 * Native no-clobber/sharing/read-only and missing-parent classification remain.
 * Path outputs/leaf/error publication retain the original SDK wrapper rules;
 * current/executable/leaf queries clear nonempty output on failure, whereas
 * full/search/temp preserve the underlying SDK output. Inputs are readable
 * terminated native strings; output capacity is in units, including terminator.
 * Invalid arguments are supported only where explicitly checked by the wrapper.
 * Lookup input/output do not overlap. Native process cwd/error-mode changes are
 * process-wide and require caller coordination. Make-directories uses C heap
 * storage and the existing ownerless shell call. No C++ types or allocations.
 * POSIX uses byte paths, case-sensitive lexical normalization, C heap buffers,
 * signed 32-bit sizes/positions and retrying exact transfers (EINTR/short I/O).
 * Cooperative flock locking precedes truncation; no-clobber rename uses
 * linkat/unlink. Directory iteration owns a stream and its path. POSIX info
 * leaves metadata untouched if lstat fails, but clears it and sets link before
 * following a symlink; a target error can therefore publish partial metadata.
 * Iteration may similarly publish a name/partial metadata before an error.
 * POSIX full/search/temp failure leaves output/leaf untouched; cwd/executable/
 * leaf queries clear nonempty output on failure. See platform-files.md for
 * per-OS creation/sharing/symlink/root/temporary-directory policies. */
void mm_native_open_options_init(MMNativeOpenOptions *);
void *mm_native_file_open(const MMNativePathChar *, const MMNativeOpenOptions *);
/* Open a write-only append handle, creating the file if needed. Existing
 * bytes are preserved and each write appends even after seeking. */
void *mm_native_file_open_append(const MMNativePathChar *);
void *mm_native_file_open_append_utf8(const char *);
#ifdef _WIN32
/* Open a Windows UTF-16 path in either native path build profile. */
void *mm_native_file_open_utf16(const wchar_t *, const MMNativeOpenOptions *);
void *mm_native_file_open_append_utf16(const wchar_t *);
#endif
/* Windows opens a strict UTF-8 path through the wide API. POSIX opens the
 * original path bytes. The caller chooses the same access and creation flags. */
void *mm_native_file_open_utf8(const char *, const MMNativeOpenOptions *);
/* As above, with a classified result when supplied. */
void *mm_native_file_open_utf8_result(const char *, const MMNativeOpenOptions *, int *result);
/* Open a private read/write scratch file that is removed automatically. */
void *mm_native_file_temporary(void);
void mm_native_file_close(void *);
/* Consume the handle and report the result. A null handle is already closed. */
int mm_native_file_close_checked(void *);
int mm_native_file_flush(void *);
int mm_native_file_seek(void *, MMU32);
int mm_native_file_resize(void *, MMU32);
int mm_native_file_size(void *, MMU32 *);
int mm_native_file_read(void *, void *, MMU32);
int mm_native_file_write(void *, const void *, MMU32);
/* Create a private new output. An existing path is left untouched. */
void *mm_native_file_create_output(const char *path);
/* Exact sequential writes, with no 32-bit limit on the file position. */
int mm_native_file_write_exact(void *, const void *, size_t);
/* Snapshot the length of a borrowed open file and expose exact positional
 * reads via mm_read_exact. The handle must outlive the stream. Reads change the
 * native file position, so serialize access to the handle. Output is unchanged
 * on failure. */
int mm_native_file_read_stream(void *file, MMReadStream *stream);
int mm_native_path_info(const MMNativePathChar *, MMNativePathInfo *);
int mm_native_path_delete(const MMNativePathChar *);
int mm_native_path_rename(const MMNativePathChar *, const MMNativePathChar *);
int mm_native_path_delete_utf8(const char *);
/* Rename without replacing an existing destination. */
int mm_native_path_rename_utf8(const char *, const char *);
/* Atomically replace a file on the same filesystem. */
int mm_native_path_replace_utf8(const char *, const char *);
typedef enum MMNativeFileMatch
{
    MM_NATIVE_FILE_DISTINCT, MM_NATIVE_FILE_SAME, MM_NATIVE_FILE_MATCH_ERROR
} MMNativeFileMatch;
/* Compare existing path identities, following links. Also protect the
 * optional open source handle if its pathname has been renamed or replaced.
 * Missing leaf names can match through their containing directory. This
 * borrows the handle and does not change its position. */
MMNativeFileMatch mm_native_file_match_utf8(void *source_file, const char *source, const char *destination);
enum { MM_NATIVE_DIRECTORY_CREATED, MM_NATIVE_DIRECTORY_EXISTS, MM_NATIVE_DIRECTORY_ERROR };
int mm_native_directory_create_exclusive_utf8(const char *);
int mm_native_directory_remove_utf8(const char *);
/* Move a complete staged directory to a new name on the same filesystem. */
int mm_native_directory_publish_utf8(const char *source, const char *destination);
int mm_native_make_directory(const MMNativePathChar *);
int mm_native_make_directories(const MMNativePathChar *);
int mm_native_delete_directory(const MMNativePathChar *);
int mm_native_paths_equal(const MMNativePathChar *, const MMNativePathChar *);
int mm_native_is_separator(MMNativePathChar);
MMNativePathChar mm_native_separator(void);
size_t mm_native_full_path(const MMNativePathChar *, MMNativePathChar *, size_t, MMNativePathChar **);
size_t mm_native_find_path(const MMNativePathChar *, const MMNativePathChar *, MMNativePathChar *, size_t);
#ifdef _WIN32
/* Chomp's include search keeps the first nonempty INCLUDE list for the process.
 * An unavailable or oversized list uses an empty search list. Return zero on
 * miss, the path length on success, or the required capacity if it cannot fit.
 * Serialize calls and process environment changes as for the native cwd. */
size_t mm_native_find_include_path(const MMNativePathChar *, MMNativePathChar *, size_t);
#endif
size_t mm_native_temp_path(MMNativePathChar *, size_t);
size_t mm_native_current_directory(MMNativePathChar *, size_t);
int mm_native_change_directory(const MMNativePathChar *, MMU32 *);
size_t mm_native_executable_path(MMNativePathChar *, size_t);
size_t mm_native_lookup_leaf(const MMNativePathChar *, MMNativePathChar *, size_t);
MMU32 mm_native_root_mask(void);
int mm_native_root_path(unsigned, MMNativePathChar *, size_t);
enum
{
    MM_NATIVE_VOLUME_FLOPPY = 1,
    MM_NATIVE_VOLUME_NETWORK = 2,
    MM_NATIVE_VOLUME_CD = 4,
    MM_NATIVE_VOLUME_REMOVABLE = 8
};
MMU32 mm_native_volume_kinds(const MMNativePathChar *);
MMU32 mm_native_suppress_media_errors(void);
void mm_native_restore_media_errors(MMU32);
int mm_native_directory_first(const MMNativePathChar *, void **, MMNativePathChar *, MMNativePathInfo *);
int mm_native_directory_next(void *, MMNativePathChar *, MMNativePathInfo *);
void mm_native_directory_close(void *);
/* Visit immediate regular files by their UTF-8 leaf names (native bytes on
 * POSIX). Skip links and directories. The name is borrowed during the call.
 * Return zero on enumeration error or if the visitor stops. */
int mm_native_visit_regular_files_utf8(const char *directory, int (*visit)(void *, const char *name), void *context);
#ifdef __cplusplus
}
#endif
#endif
