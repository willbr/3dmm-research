/* Licensed under the MIT License. */
#include "mm/native_files.h"
#include "mm/native_path.h"
#include <stdlib.h>
#include <string.h>

char *mm_native_child_path_utf8(const char *directory, const char *leaf)
{
    size_t length = strlen(directory);
    const size_t name = strlen(leaf) + 1;
    int append_separator = length && !mm_native_is_separator((unsigned char)directory[length - 1]);
    char *path;
#ifdef _WIN32
    if (length == 2 && directory[1] == ':' &&
        ((directory[0] >= 'A' && directory[0] <= 'Z') || (directory[0] >= 'a' && directory[0] <= 'z')))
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
