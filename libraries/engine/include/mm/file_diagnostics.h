/* Licensed under the MIT License. */
#ifndef MM_ENGINE_FILE_DIAGNOSTICS_H
#define MM_ENGINE_FILE_DIAGNOSTICS_H
#include "file_identity.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMFileDiagnosticStyle
{
    MM_FILE_DIAGNOSTIC_WINDOWS, MM_FILE_DIAGNOSTIC_LIBSTDCXX, MM_FILE_DIAGNOSTIC_LIBCPP
} MMFileDiagnosticStyle;

MMFileDiagnosticStyle mm_file_diagnostic_style(void);
MMFileClock mm_file_cache_clock(void);
int mm_file_error_is_memory(int error);
int mm_file_error_is_permission(int error);
const char *mm_diagnostic_memory_error(void);

/* Free returned strings with free(). A null result denotes a memory failure. */
char *mm_diagnostic_join(const char *const *parts, size_t count);
char *mm_file_system_error(const char *operation, int error);
char *mm_file_path_error(const char *operation, int error, const char *path, const char *second_path);
char *mm_file_status_error(const char *path, int error);
char *mm_file_absolute_error(const char *path, int error);
char *mm_file_canonical_error(const char *path, int error);
char *mm_file_metadata_error(const char *path, int error, int size);

#ifdef __cplusplus
}
#endif
#endif
