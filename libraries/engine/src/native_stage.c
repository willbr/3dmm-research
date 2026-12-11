/* Licensed under the MIT License. */
#include "mm/native_stage.h"
#include "mm/block_owner.h"
#include "mm/native_movie_save.h"
#include "mm/native_path.h"
#include "mm/native_text.h"
#include "mm/string_wire.h"
#include "native_stage_platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct MMNativeStage
{
    char *directory, *path;
    size_t leaf_offset;
    const MMBlockFileServices *files;
    MMFileCleanup cleanup;
};

static int flat(const char *leaf)
{
    return !strpbrk(leaf, "/\\:");
}

static MMNativeStage *open_stage(const char *parent, size_t parent_bytes, int add_separator,
                                const char *prefix, const char *leaf, unsigned attempts,
                                int ordinary, int *status, int *native_error, char **failed_path)
{
    MMNativeStage *stage;
    size_t prefix_bytes, leaf_bytes, capacity, extra, base;
    unsigned attempt;
    MMU32 stamp = (MMU32)time(NULL) ^ (MMU32)clock();

    *status = MM_NATIVE_STAGE_FAILED;
    if (!prefix || !flat(prefix) ||
        (leaf && (!*leaf || !flat(leaf) || !strcmp(leaf, ".") || !strcmp(leaf, ".."))))
        return NULL;
    prefix_bytes = strlen(prefix);
    leaf_bytes = leaf ? strlen(leaf) : 0;
    *status = MM_NATIVE_STAGE_MEMORY;
    if (parent_bytes > (size_t)-1 - 10 || prefix_bytes > (size_t)-1 - 10 - parent_bytes)
        return NULL;
    capacity = parent_bytes + prefix_bytes + 10;
    extra = 0;
    if (leaf)
    {
        if (capacity == (size_t)-1 || leaf_bytes > (size_t)-1 - capacity - 1)
            return NULL;
        extra = capacity + 1 + leaf_bytes;
    }
    if (capacity > (size_t)-1 - sizeof(*stage) || extra > (size_t)-1 - sizeof(*stage) - capacity)
        return NULL;
    stage = malloc(sizeof(*stage) + capacity + extra);
    if (!stage)
        return NULL;
    stage->directory = (char *)(stage + 1);
    stage->path = leaf ? stage->directory + capacity : NULL;
    stage->files = NULL;
    memcpy(stage->directory, parent, parent_bytes);
    base = parent_bytes;
    if (add_separator)
        stage->directory[base++] = (char)mm_native_separator();
    stage->leaf_offset = base;
    memcpy(stage->directory + base, prefix, prefix_bytes);
    base += prefix_bytes;
    *status = MM_NATIVE_STAGE_FAILED;
    for (attempt = 0; attempt < attempts; ++attempt)
    {
        int result, error;
        sprintf(stage->directory + base, "%08lx", (unsigned long)stamp++);
        result = ordinary ? mm_native_directory_reserve_utf8(stage->directory, &error) :
                            mm_native_directory_create_utf8(stage->directory, 1, &error);
        if (result == MM_NATIVE_DIRECTORY_CREATED)
        {
            if (leaf)
            {
                memcpy(stage->path, stage->directory, base + 8);
                stage->path[base + 8] = (char)mm_native_separator();
                memcpy(stage->path + base + 9, leaf, leaf_bytes + 1);
            }
            *status = MM_NATIVE_STAGE_OK;
            return stage;
        }
        if (result != MM_NATIVE_DIRECTORY_EXISTS)
        {
            if (failed_path)
            {
                *failed_path = malloc(base + 9);
                if (*failed_path)
                    memcpy(*failed_path, stage->directory, base + 9);
                else
                    *status = MM_NATIVE_STAGE_MEMORY;
            }
            if (native_error)
                *native_error = error;
            break;
        }
    }
    free(stage);
    return NULL;
}

MMNativeStage *mm_native_stage_open_limited(const char *parent, const char *prefix, const char *leaf,
                                          unsigned attempts, int *status, int *native_error)
{
    char *absolute = parent ? mm_native_absolute_path_utf8(parent) : mm_native_temp_directory_utf8();
    MMNativeStage *stage;
    size_t length;
    if (native_error)
        *native_error = 0;
    if (!absolute)
    {
        *status = MM_NATIVE_STAGE_FAILED;
        return NULL;
    }
    length = strlen(absolute);
    stage = open_stage(absolute, length, !mm_native_is_separator((MMNativePathChar)absolute[length - 1]),
                       prefix, leaf, attempts, 0, status, native_error, NULL);
    free(absolute);
    return stage;
}

MMNativeStage *mm_native_stage_open(const char *parent, const char *prefix, const char *leaf, int *status)
{
    return mm_native_stage_open_limited(parent, prefix, leaf, 100, status, NULL);
}

MMNativeStage *mm_native_stage_open_ordinary(const char *parent, const char *prefix, int *status,
                                            int *native_error, char **failed_path)
{
    const size_t length = strlen(parent);
    if (native_error)
        *native_error = 0;
    if (failed_path)
        *failed_path = NULL;
    return open_stage(parent, length, length && !mm_native_is_separator((MMNativePathChar)parent[length - 1]),
                      prefix, NULL, 100, 1, status, native_error, failed_path);
}

size_t mm_native_stage_parent_bytes(const char *destination)
{
    const char *p;
    size_t parent = 0;
    for (p = destination; *p; ++p)
        if (mm_native_is_separator((MMNativePathChar)*p))
            parent = (size_t)(p - destination) + 1;
#ifdef _WIN32
    if (!parent && destination[0] && destination[1] == ':')
        parent = 2;
#endif
    return parent;
}

static int path_to_utf8(const MMNativePathChar *path, size_t length, char *output, size_t capacity)
{
    if (!length || length > MM_STRING_MAX || !capacity)
        return 0;
#ifdef _WIN32
    {
#ifdef UNICODE
        const unsigned short *units = path;
#else
        unsigned short units[MM_STRING_MAX];
        length = mm_text_utf16(mm_native_text_host(), path, length, MM_TEXT_WINDOWS, units, MM_STRING_MAX);
#endif
        if (!length || mm_text_write_utf8(units, length, output, capacity - 1, &length) != 1)
            return 0;
    }
#else
    if (length >= capacity)
        return 0;
    memcpy(output, path, length);
#endif
    output[length] = 0;
    return 1;
}

int mm_native_filename_utf8(const MMFilenameValue *filename, char *output, size_t capacity)
{
    const MMNativePathChar *path;
    size_t length, i;
    if (!filename || !filename->path.buffer || filename->path.unit != sizeof(MMNativePathChar))
        return 0;
    path = mm_native_filename_path(filename);
    length = (size_t)mm_string_value_count(&filename->path);
    if (length > MM_STRING_MAX)
        return 0;
    for (i = 0; i < length; ++i)
        if (!path[i])
            return 0;
    return path_to_utf8(path, length, output, capacity);
}

static int stage_path_to_utf8(const MMNativePathChar *path, char *output, size_t capacity)
{
    size_t length = 0;
    while (length <= MM_STRING_MAX && path[length])
        ++length;
    return path_to_utf8(path, length, output, capacity);
}

static int stage_path_to_native(const char *path, MMNativePathChar *output, size_t capacity)
{
    size_t length = strlen(path);
#ifdef _WIN32
    unsigned short units[MM_STRING_MAX];
#ifndef UNICODE
    char ansi[MM_STRING_MAX];
#endif
    if (mm_text_read_utf8(path, length, units, MM_STRING_MAX, &length) != 1)
        return 0;
#ifdef UNICODE
    path = (const char *)units;
#else
    length = mm_text_ansi_from_units(mm_native_text_host(), units, length, ansi, sizeof(ansi), 1);
    path = ansi;
#endif
#endif
    if (!length || length >= capacity || length > MM_STRING_MAX)
        return 0;
    memcpy(output, path, length * sizeof(*output));
    output[length] = 0;
    return 1;
}

int mm_native_filename_build_utf8(const MMFilenameValue *filename, const char *path, MMI32 default_type)
{
    MMNativeFilename storage = {0};
    const MMFilenameValue candidate = mm_native_filename_view(&storage);
    MMNativePathChar native[MM_STRING_MAX + 1];
    if (!filename || !filename->state || !filename->path.buffer || filename->path.unit != candidate.path.unit ||
        !path || !stage_path_to_native(path, native, sizeof(native) / sizeof(native[0])) ||
        !mm_native_filename_build(&candidate, native, default_type))
        return 0;
    mm_filename_owned_copy(filename, &candidate, 1, NULL);
    return 1;
}

MMNativeStage *mm_native_stage_open_movie(const MMBlockFileServices *files, const MMNativePathChar *destination,
                                         MMNativePathChar *output, size_t capacity, int *status)
{
    MMNativePathChar temporary[MM_STRING_MAX + 1];
    char path[3 * MM_STRING_MAX + 1];
    MMNativeStage *stage;
    *status = MM_NATIVE_STAGE_FAILED;
    if (!output || !capacity || (!destination && !mm_native_temp_path(temporary, MM_STRING_MAX + 1)) ||
        !stage_path_to_utf8(destination ? destination : temporary, path, sizeof(path)))
        return NULL;
    stage = destination ? open_stage(path, mm_native_stage_parent_bytes(path), 0, "", "m", 100, 0, status, NULL, NULL) :
                          mm_native_stage_open(path, "", "m", status);
    if (stage && !stage_path_to_native(stage->path, output, capacity))
    {
        mm_native_stage_close(stage);
        *status = MM_NATIVE_STAGE_FAILED;
        return NULL;
    }
    if (stage)
        stage->files = files;
    return stage;
}

const char *mm_native_stage_directory(const MMNativeStage *stage) { return stage->directory; }
const char *mm_native_stage_path(const MMNativeStage *stage) { return stage->path; }

static int remove_stage(void *context, int final)
{
    MMNativeStage *stage = context;
    if (!mm_native_directory_remove_utf8(stage->directory) && !final)
        return 0;
    free(stage);
    return 1;
}

void mm_native_stage_close(MMNativeStage *stage)
{
    if (!stage)
        return;
    stage->cleanup.context = stage;
    stage->cleanup.finish = remove_stage;
    mm_block_file_defer_cleanup(stage->files, &stage->cleanup);
}

void mm_native_stage_release(void *stage)
{
    mm_native_stage_close(stage);
}

int mm_native_stage_remove_tree(MMNativeStage *stage)
{
    char *parent;
    int removed = 0;
    if (!stage)
        return 1;
    if (stage->files || !stage->leaf_offset)
    {
        mm_native_stage_close(stage);
        return 0;
    }
    parent = malloc(stage->leaf_offset + 1);
    if (parent)
    {
        memcpy(parent, stage->directory, stage->leaf_offset);
        parent[stage->leaf_offset] = '\0';
        removed = mm_native_remove_stage_tree_utf8(parent, stage->directory + stage->leaf_offset) == 0;
        free(parent);
    }
    free(stage);
    return removed;
}
