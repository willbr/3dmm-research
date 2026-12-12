/* Licensed under the MIT License. */
#include "mm/native_files.h"
#include "mm/native_path.h"
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
static int has_drive_prefix(const char *path)
{
    return ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) && path[1] == ':';
}

static int is_separator(char character)
{
    return mm_native_is_separator((unsigned char)character);
}

static size_t root_name_length(const char *path)
{
    size_t length;
    if (has_drive_prefix(path))
        return 2;
    if (!is_separator(path[0]) || !path[1])
        return 0;
    if (path[1] == '?' && path[2] == '?' && is_separator(path[3]) && !is_separator(path[4]))
        return 3;
    if (!is_separator(path[1]) || !path[2] || is_separator(path[2]))
        return 0;
    if ((path[2] == '?' || path[2] == '.') && is_separator(path[3]) && !is_separator(path[4]))
        return 3;
    length = 3;
    while (path[length] && !is_separator(path[length]))
        ++length;
    return length;
}
#else
static int is_separator(char character)
{
    return character == '/';
}

static size_t root_name_length(const char *path)
{
    (void)path;
    return 0;
}
#endif

int mm_native_path_is_absolute_utf8(const char *path)
{
    if (!path || !*path)
        return 0;
#ifdef _WIN32
    {
        const size_t root = root_name_length(path);
        return root && (root != 2 || is_separator(path[2]));
    }
#else
    return is_separator(path[0]);
#endif
}

void mm_native_lexical_normalize_utf8(char *path)
{
    const size_t root = root_name_length(path);
    const char separator = (char)mm_native_separator();
    size_t read = root, used = root, base, i;
    for (i = 0; i < root; ++i)
        if (is_separator(path[i]))
            path[i] = separator;
    if (is_separator(path[read]))
    {
        path[used++] = separator;
        do { ++read; } while (is_separator(path[read]));
    }
    base = used;
    while (path[read])
    {
        const size_t start = read;
        size_t count;
        int separated;
        while (path[read] && !is_separator(path[read]))
            ++read;
        count = read - start;
        separated = is_separator(path[read]);
        while (is_separator(path[read]))
            ++read;
        if (count == 1 && path[start] == '.')
            continue;
        if (count == 2 && path[start] == '.' && path[start + 1] == '.')
        {
            if (used > base)
            {
                /* A preceding component already includes its separator. */
                --used;
                while (used > base && !is_separator(path[used - 1]))
                    --used;
            }
            continue;
        }
        memmove(path + used, path + start, count);
        used += count;
        if (separated)
            path[used++] = separator;
    }
    path[used] = '\0';
}

char *mm_native_parent_path_utf8(const char *path)
{
    size_t root = root_name_length(path), parent = strlen(path);
    char *result;
    while (is_separator(path[root]))
        ++root;
    while (parent > root && !is_separator(path[parent - 1]))
        --parent;
    while (parent > root && is_separator(path[parent - 1]))
        --parent;
    result = malloc(parent + 1);
    if (result)
    {
        memcpy(result, path, parent);
        result[parent] = 0;
    }
    return result;
}

char *mm_native_child_path_utf8(const char *directory, const char *leaf)
{
    size_t length = strlen(directory);
    const size_t name = strlen(leaf) + 1;
    int append_separator = length && !mm_native_is_separator((unsigned char)directory[length - 1]);
    char *path;
#ifdef _WIN32
    if (length == 2 && has_drive_prefix(directory))
        append_separator = 0;
#endif
    if (name == (size_t)-1 || length > (size_t)-1 - name - 1)
        return NULL;
    path = malloc(length + name + 1);
    if (!path)
        return NULL;
    memcpy(path, directory, length);
    if (append_separator)
        path[length++] = (char)mm_native_separator();
    memcpy(path + length, leaf, name);
    return path;
}
