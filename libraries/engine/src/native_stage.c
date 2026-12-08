/* Licensed under the MIT License. */
#include "mm/native_stage.h"
#include "mm/file_ops.h"
#include "mm/native_files.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct MMNativeStage
{
    char *directory, *path;
    MMFileCleanup cleanup;
};

static int flat(const char *leaf)
{
    return !strpbrk(leaf, "/\\:");
}

MMNativeStage *mm_native_stage_open(const char *parent, const char *prefix, const char *leaf, int *status)
{
    MMNativeStage *stage;
    size_t parent_bytes, prefix_bytes, leaf_bytes, capacity, extra, base;
    unsigned attempt;
    MMU32 stamp = (MMU32)time(NULL) ^ (MMU32)clock();

    *status = MM_NATIVE_STAGE_FAILED;
    if (!parent || !*parent || !prefix || !flat(prefix) ||
        (leaf && (!*leaf || !flat(leaf) || !strcmp(leaf, ".") || !strcmp(leaf, ".."))))
        return NULL;
    parent_bytes = strlen(parent);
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
    memcpy(stage->directory, parent, parent_bytes);
    base = parent_bytes;
    if (!mm_native_is_separator((MMNativePathChar)parent[base - 1]))
        stage->directory[base++] = (char)mm_native_separator();
    memcpy(stage->directory + base, prefix, prefix_bytes);
    base += prefix_bytes;
    *status = MM_NATIVE_STAGE_FAILED;
    for (attempt = 0; attempt < 100; ++attempt)
    {
        int result;
        sprintf(stage->directory + base, "%08lx", (unsigned long)stamp++);
        result = mm_native_directory_create_exclusive_utf8(stage->directory);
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
            break;
    }
    free(stage);
    return NULL;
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
    if (stage)
        remove_stage(stage, 1);
}

void mm_native_stage_close_registered(MMNativeStage *stage, MMFileRegistry *registry)
{
    stage->cleanup.context = stage;
    stage->cleanup.finish = remove_stage;
    mm_file_registry_defer_cleanup(registry, &stage->cleanup);
}
