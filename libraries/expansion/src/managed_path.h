/* Licensed under the MIT License. */
#ifndef MM_MANAGED_PATH_INTERNAL_H
#define MM_MANAGED_PATH_INTERNAL_H
#include "mm/managed_pack.h"

int mm_managed_path_beneath(const char *root, const char *path);
MMManagedResult mm_managed_check_path(const char *root, const char *folder, const char *generation, size_t length,
                                      char **output, void *context, MMManagedDirectoryError report);

#endif
