/* Licensed under the MIT License. */
#include "mm/managed_pack.h"
#include "mm/managed_preferences.h"
#include "mm/native_files.h"
#include "mm/native_path.h"
#include "managed_path.h"
#include "stock_files.h"
#include <stdlib.h>
#include <string.h>

int mm_managed_path_beneath(const char *root, const char *path)
{
    size_t bytes = strlen(root);
    while (bytes && mm_native_is_separator((unsigned char)root[bytes - 1]))
        --bytes;
    return !strncmp(root, path, bytes) && mm_native_is_separator((unsigned char)path[bytes]) && path[bytes + 1];
}

MMManagedPathResult mm_managed_generation_path_utf8(const char *root, const char *folder, const char *generation,
                                                    size_t length, char **path, int *native_error)
{
    char leaf[MM_MANAGED_GENERATION_BYTES];
    char *paths[2], *canonical_root = NULL, *canonical_path = NULL;
    size_t index, depth;
    int status;
    MMManagedPathResult result = MM_MANAGED_PATH_MEMORY;
    *path = NULL;
    *native_error = 0;
    if (!mm_managed_generation_valid(generation, length) ||
        !*folder || strpbrk(folder, "/\\:") || !strcmp(folder, ".") || !strcmp(folder, ".."))
        return MM_MANAGED_PATH_INVALID;

    memcpy(leaf, generation, length);
    leaf[length] = 0;
    paths[0] = mm_stock_path_utf8(root, folder);
    paths[1] = paths[0] ? mm_stock_path_utf8(paths[0], leaf) : NULL;
    if (!paths[1])
        goto done;
    for (index = 0; index < 2; ++index)
    {
        status = mm_native_path_symlink_status_utf8(paths[index], native_error);
        if (status < 0)
        {
            result = MM_MANAGED_PATH_STATUS;
            goto report_path;
        }
        if (status)
        {
            result = MM_MANAGED_PATH_LINK;
            goto report_generation;
        }
    }

    /* Missing suffixes consist only of the validated flat names. The
     * deepest existing path is the one that can redirect the generation. */
    for (depth = 2; depth; --depth)
    {
        index = depth - 1;
        status = mm_native_path_exists_utf8(paths[index], native_error);
        if (status < 0)
        {
            result = MM_MANAGED_PATH_STATUS;
            goto report_path;
        }
        if (status)
            break;
    }
    if (depth)
    {
        canonical_root = mm_native_canonical_stage_parent_utf8(root, native_error);
        if (!canonical_root)
        {
            *path = mm_stock_path_utf8("", root);
            result = *path ? MM_MANAGED_PATH_CANONICAL : MM_MANAGED_PATH_MEMORY;
            goto done;
        }
        canonical_path = mm_native_canonical_stage_parent_utf8(paths[index], native_error);
        if (!canonical_path)
        {
            result = MM_MANAGED_PATH_CANONICAL;
            goto report_path;
        }
        if (strcmp(canonical_root, canonical_path) && !mm_managed_path_beneath(canonical_root, canonical_path))
        {
            result = MM_MANAGED_PATH_OUTSIDE_ROOT;
            goto report_generation;
        }
    }
    result = MM_MANAGED_PATH_OK;
report_generation:
    index = 1;
report_path:
    *path = paths[index];
    paths[index] = NULL;
done:
    free(canonical_path);
    free(canonical_root);
    free(paths[1]);
    free(paths[0]);
    return result;
}

MMManagedResult mm_managed_check_path(const char *root, const char *folder, const char *generation, size_t length,
                                  char **output, void *context, MMManagedDirectoryError report)
{
    MMManagedDirectoryOperation operation;
    int error;
    const MMManagedPathResult result = mm_managed_generation_path_utf8(root, folder, generation, length, output, &error);
    switch (result)
    {
    case MM_MANAGED_PATH_OK:
        return MM_MANAGED_OK;
    case MM_MANAGED_PATH_MEMORY:
        return MM_MANAGED_MEMORY;
    case MM_MANAGED_PATH_INVALID:
        operation = MM_MANAGED_DIRECTORY_GENERATION;
        break;
    case MM_MANAGED_PATH_LINK:
        operation = MM_MANAGED_DIRECTORY_LINK;
        break;
    case MM_MANAGED_PATH_OUTSIDE_ROOT:
        operation = MM_MANAGED_DIRECTORY_OUTSIDE_ROOT;
        break;
    case MM_MANAGED_PATH_STATUS:
    default:
        operation = MM_MANAGED_DIRECTORY_PATH_STATUS;
        break;
    case MM_MANAGED_PATH_CANONICAL:
        operation = MM_MANAGED_DIRECTORY_CANONICAL;
        break;
    }
    report(context, operation, *output ? *output : root, NULL, error);
    return MM_MANAGED_HOST_ERROR;
}
