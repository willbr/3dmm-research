/* Licensed under the MIT License. */
#include "mm/managed_pack.h"
#include "mm/managed_preferences.h"
#include "mm/native_files.h"
#include "mm/native_path.h"
#include "managed_path.h"
#include "stock_files.h"
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
static size_t pack_root_name(const char *path, size_t length)
{
    size_t end;
    if (length >= 2 && path[1] == ':' &&
        ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')))
        return 2;
    if (length < 3 || !mm_native_is_separator(path[0]))
        return 0;
    /* The NT device namespace starts with a single separator. */
    if (length >= 4 && path[1] == '?' && path[2] == '?' && mm_native_is_separator(path[3]) &&
        (length == 4 || !mm_native_is_separator(path[4])))
        return 3;
    if (!mm_native_is_separator(path[1]) || mm_native_is_separator(path[2]))
        return 0;
    for (end = 3; end < length && !mm_native_is_separator(path[end]); ++end)
        ;
    return end;
}
#endif

static int pack_root_is_absolute(const char *path)
{
#ifdef _WIN32
    const size_t name = pack_root_name(path, strlen(path));
    return name == 2 ? mm_native_is_separator(path[2]) : name != 0;
#else
    return path[0] == '/';
#endif
}

static char *default_pack_root(const char *settings)
{
    const size_t length = strlen(settings);
#ifdef _WIN32
    size_t root = pack_root_name(settings, length);
#else
    size_t root = 0;
#endif
    size_t parent = length;
    char *directory, *result;
    while (root < length && mm_native_is_separator(settings[root]))
        ++root;
    while (parent > root && !mm_native_is_separator(settings[parent - 1]))
        --parent;
    while (parent > root && mm_native_is_separator(settings[parent - 1]))
        --parent;
    directory = malloc(parent + 1);
    if (!directory)
        return NULL;
    memcpy(directory, settings, parent);
    directory[parent] = '\0';
    result = mm_native_child_path_utf8(directory, "content/packs");
    free(directory);
    return result;
}

MMManagedPackRootResult mm_managed_pack_root_utf8(const char *settings, const char *override_path,
                                                  int require_absolute, char **path)
{
    char *root = override_path && *override_path ? mm_native_child_path_utf8("", override_path) :
                                                default_pack_root(settings);
    if (!root)
        return MM_MANAGED_PACK_ROOT_MEMORY;
    if (require_absolute && !pack_root_is_absolute(root))
    {
        free(root);
        return MM_MANAGED_PACK_ROOT_RELATIVE;
    }
    *path = root;
    return MM_MANAGED_PACK_ROOT_OK;
}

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
