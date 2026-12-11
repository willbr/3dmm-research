/* Licensed under the MIT License. */
#ifndef MM_MANAGED_FILES_INTERNAL_H
#define MM_MANAGED_FILES_INTERNAL_H
#include "mm/managed_pack.h"

typedef enum MMManagedFileType
{
    MM_MANAGED_MISSING, MM_MANAGED_REGULAR, MM_MANAGED_OTHER
} MMManagedFileType;

MMManagedResult mm_managed_file_type(const char *path, MMManagedFileType *, MMManagedDirectoryError, void *context);
MMManagedResult mm_managed_hash_file(const char *path, char digest[MM_SHA256_TEXT_BYTES],
                                     MMManagedDirectoryError, void *context);

#endif
