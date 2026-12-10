/* Licensed under the MIT License. */
#include "mm/vmm_work.h"
#include "mm/vmm_file.h"
#include "mm/movie_publish.h"
#include "mm/native_files.h"
#include "mm/native_stage.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct WorkPath
{
    struct WorkPath *previous;
    int directory;
} WorkPath;

struct MMVmmWork
{
    WorkPath *last;
    MMNativeStage *root;
    const char *package, *movie;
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
    int result;
    MMVmmWork *work;
    *status = MM_VMM_NO_MEMORY;
    work = calloc(1, sizeof(*work));
    if (!work)
        return NULL;
    work->root = mm_native_stage_open(parent, prefix, NULL, &result);
    *status = result == MM_NATIVE_STAGE_OK ? MM_VMM_OK :
              result == MM_NATIVE_STAGE_MEMORY ? MM_VMM_NO_MEMORY : MM_VMM_CREATE_FAILED;
    if (work->root)
        return work;
    free(work);
    return NULL;
}

const char *mm_vmm_work_directory(const MMVmmWork *work)
{
    return mm_native_stage_directory(work->root);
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
        mm_native_stage_close(work->root);
        free(work);
    }
}

static int flat_leaf(const char *leaf)
{
    return leaf && *leaf && !strpbrk(leaf, "/\\:") && strcmp(leaf, ".") && strcmp(leaf, "..");
}

const char *mm_vmm_work_reserve_file(MMVmmWork *work, const char *leaf, MMVmmResult *status)
{
    WorkPath *entry, *previous;
    const char *path;
    *status = MM_VMM_CREATE_FAILED;
    if (!flat_leaf(leaf))
        return NULL;
    entry = new_path(mm_vmm_work_directory(work), leaf, 0);
    if (!entry)
    {
        *status = MM_VMM_NO_MEMORY;
        return NULL;
    }
    path = (const char *)(entry + 1);
    for (previous = work->last; previous; previous = previous->previous)
        if (!strcmp((const char *)(previous + 1), path))
        {
            free(entry);
            return NULL;
        }
    *status = MM_VMM_OK;
    return remember(work, entry);
}

MMVmmResult mm_vmm_work_stage_movie(MMVmmWork *work, const MMVmmReader *input, const char **path)
{
    WorkPath *entry;
    MMVmmResult status;
    if (work->movie)
        return MM_VMM_CREATE_FAILED;
    entry = new_path(mm_native_stage_directory(work->root), "movie.3mm", 0);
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

MMVmmResult mm_vmm_work_prepare_movie(MMVmmWork **output, const char *parent, const char *prefix,
                                     const MMVmmReader *input, const char **path)
{
    MMVmmWork *work = *output;
    MMVmmResult status;
    if (work)
        return mm_vmm_work_stage_movie(work, input, path);
    work = mm_vmm_work_create(parent, prefix, &status);
    if (!work)
        return status == MM_VMM_NO_MEMORY ? status : MM_VMM_WORK_DIRECTORY;
    status = mm_vmm_work_stage_movie(work, input, path);
    if (status == MM_VMM_OK)
        *output = work;
    else
        mm_vmm_work_close(work);
    return status;
}

const char *mm_vmm_work_package(MMVmmWork *work, MMU32 index, MMVmmResult *status)
{
    char leaf[32];
    sprintf(leaf, "package-%lu", (unsigned long)index);
    work->package = NULL;
    reserve_directory(work, mm_native_stage_directory(work->root), leaf, &work->package, status);
    return work->package;
}

int mm_vmm_work_record_member(MMVmmWork *work, const char *leaf)
{
    WorkPath *entry;
    if (!work->package || !flat_leaf(leaf))
        return 0;
    entry = new_path(work->package, leaf, 0);
    if (!entry)
        return 0;
    remember(work, entry);
    return 1;
}
