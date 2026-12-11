/* Licensed under the MIT License. */
#ifndef MM_ENGINE_FILE_IDENTITY_H
#define MM_ENGINE_FILE_IDENTITY_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMFilePathResult
{
    MM_FILE_PATH_FOUND, MM_FILE_PATH_MISSING, MM_FILE_PATH_STATUS_ERROR,
    MM_FILE_PATH_CANONICAL_ERROR, MM_FILE_PATH_MEMORY
} MMFilePathResult;

/* Resolve a UTF-8 candidate. A regular-file requirement turns missing files
 * and other file types into misses. Free a successful result with free().
 * Leave the path untouched on a miss or failure. Report zero as the error
 * on a match or miss, and the native code on a status or canonical error. */
MMFilePathResult mm_file_resolve_utf8(const char *path, int require_regular, char **resolved, int *error);

typedef enum MMFileClock
{
    MM_FILE_CLOCK_UNIX_NANOSECONDS, MM_FILE_CLOCK_UNIX_NANOSECONDS_64,
    MM_FILE_CLOCK_GNU_NANOSECONDS, MM_FILE_CLOCK_WINDOWS_FILETIME
} MMFileClock;

typedef struct MMFileMetadata
{
    char size[21], modified[31];
} MMFileMetadata;

typedef enum MMFileMetadataResult
{
    MM_FILE_METADATA_READY, MM_FILE_METADATA_SIZE_ERROR, MM_FILE_METADATA_TIME_ERROR
} MMFileMetadataResult;

/* Encode the selected historical file-clock representation in decimal.
 * Publish both fields together and return native errors through error. */
MMFileMetadataResult mm_file_read_metadata_utf8(const char *path, MMFileClock clock,
                                                MMFileMetadata *metadata, int *error);

#ifdef __cplusplus
}
#endif
#endif
