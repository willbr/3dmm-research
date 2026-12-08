/* Licensed under the MIT License. */
#include "mm/vmm_work.h"
#include "mm/vmm_file.h"
#include "mm/movie_publish.h"
#include "mm/native_files.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct WorkPath
{
    struct WorkPath *previous;
    int directory;
} WorkPath;

struct MMVmmWork
{
    WorkPath *last;
    const char *root, *package, *movie;
};

static WorkPath *new_path(const char *parent, const char *leaf, int directory)
{
    const size_t parent_bytes = strlen(parent), leaf_bytes = strlen(leaf);
    const size_t overhead = sizeof(WorkPath) + 2;
    WorkPath *entry;
    char *path;
    size_t end = parent_bytes;
    if (parent_bytes > (size_t)-1 - overhead || leaf_bytes > (size_t)-1 - overhead - parent_bytes)
        return NULL;
    entry = malloc(overhead + parent_bytes + leaf_bytes);
    if (!entry)
        return NULL;
    entry->directory = directory;
    path = (char *)(entry + 1);
    memcpy(path, parent, parent_bytes);
    if (end && !mm_native_is_separator((MMNativePathChar)path[end - 1]))
        path[end++] = mm_native_separator();
    memcpy(path + end, leaf, leaf_bytes + 1);
    return entry;
}

static const char *remember(MMVmmWork *work, WorkPath *entry)
{
    entry->previous = work->last;
    work->last = entry;
    return (const char *)(entry + 1);
}

static MMMovieStageResult reserve_directory(MMVmmWork *work, const char *parent, const char *leaf,
                                            const char **path, MMVmmResult *status)
{
    WorkPath *entry = new_path(parent, leaf, 1);
    int result;
    if (!entry)
    {
        *status = MM_VMM_NO_MEMORY;
        return MM_MOVIE_STAGE_ERROR;
    }
    result = mm_native_directory_create_exclusive_utf8((const char *)(entry + 1));
    if (result != MM_NATIVE_DIRECTORY_CREATED)
    {
        free(entry);
        *status = MM_VMM_CREATE_FAILED;
        return result == MM_NATIVE_DIRECTORY_EXISTS ? MM_MOVIE_STAGE_COLLISION : MM_MOVIE_STAGE_ERROR;
    }
    *path = remember(work, entry);
    *status = MM_VMM_OK;
    return MM_MOVIE_STAGE_OK;
}

MMVmmWork *mm_vmm_work_create(const char *parent, const char *prefix, MMVmmResult *status)
{
    char leaf[64];
    size_t prefix_bytes;
    unsigned attempt;
    MMU32 stamp = (MMU32)time(NULL) ^ (MMU32)clock();
    MMVmmWork *work;
    *status = MM_VMM_CREATE_FAILED;
    if (!parent || !*parent || !prefix || strpbrk(prefix, "/\\:"))
        return NULL;
    prefix_bytes = strlen(prefix);
    if (prefix_bytes > sizeof(leaf) - sizeof("00000000"))
        return NULL;
    *status = MM_VMM_NO_MEMORY;
    work = calloc(1, sizeof(*work));
    if (!work)
        return NULL;
    memcpy(leaf, prefix, prefix_bytes);
    for (attempt = 0; attempt < 100; ++attempt)
    {
        /* Each root name has a fixed width to fit legacy filename buffers. */
        sprintf(leaf + prefix_bytes, "%08lx", (unsigned long)stamp++);
        if (reserve_directory(work, parent, leaf, &work->root, status) != MM_MOVIE_STAGE_COLLISION)
            break;
    }
    if (work->root)
        return work;
    free(work);
    return NULL;
}

void mm_vmm_work_close(MMVmmWork *work)
{
    if (work)
    {
        WorkPath *entry = work->last;
        while (entry)
        {
            WorkPath *previous = entry->previous;
            const char *path = (const char *)(entry + 1);
            if (entry->directory)
                mm_native_directory_remove_utf8(path);
            else
                mm_native_path_delete_utf8(path);
            free(entry);
            entry = previous;
        }
        free(work);
    }
}

MMVmmResult mm_vmm_work_stage_movie(MMVmmWork *work, const MMVmmReader *input, const char **path)
{
    WorkPath *entry;
    MMVmmResult status;
    if (work->movie)
        return MM_VMM_CREATE_FAILED;
    entry = new_path(work->root, "movie.3mm", 0);
    if (!entry)
        return MM_VMM_NO_MEMORY;
    status = mm_vmm_copy_file((const char *)(entry + 1), input);
    if (status != MM_VMM_OK)
    {
        free(entry);
        return status;
    }
    work->movie = remember(work, entry);
    *path = work->movie;
    return MM_VMM_OK;
}

const char *mm_vmm_work_package(MMVmmWork *work, MMU32 index, MMVmmResult *status)
{
    char leaf[32];
    sprintf(leaf, "package-%lu", (unsigned long)index);
    work->package = NULL;
    reserve_directory(work, work->root, leaf, &work->package, status);
    return work->package;
}

int mm_vmm_work_record_member(MMVmmWork *work, const char *leaf)
{
    WorkPath *entry;
    if (!work->package || !leaf || !*leaf || strpbrk(leaf, "/\\:") || !strcmp(leaf, ".") || !strcmp(leaf, ".."))
        return 0;
    entry = new_path(work->package, leaf, 0);
    if (!entry)
        return 0;
    remember(work, entry);
    return 1;
}
