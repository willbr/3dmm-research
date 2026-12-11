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
#endif

int mm_native_path_is_absolute_utf8(const char *path)
{
    if (!path || !*path)
        return 0;
#ifdef _WIN32
    if (has_drive_prefix(path))
        return mm_native_is_separator((unsigned char)path[2]);
    if (!mm_native_is_separator((unsigned char)path[0]) || !path[1])
        return 0;
    if (mm_native_is_separator((unsigned char)path[1]))
        return path[2] && !mm_native_is_separator((unsigned char)path[2]);
    /* The DOS device namespace also has a single-leading-slash spelling. */
    return path[1] == '?' && path[2] == '?' && mm_native_is_separator((unsigned char)path[3]) &&
           !mm_native_is_separator((unsigned char)path[4]);
#else
    return path[0] == '/';
#endif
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
