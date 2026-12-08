#include "vmm_work.h"
#include "movie_stage.h"
#include "mm/native_files.h"
#include <SDL3/SDL_stdinc.h>
#include <stdlib.h>
#include <string.h>

typedef struct WorkPath
{
    struct WorkPath *previous;
    int directory;
} WorkPath;

struct MarcusVmmWork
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

static const char *remember(MarcusVmmWork *work, WorkPath *entry)
{
    entry->previous = work->last;
    work->last = entry;
    return (const char *)(entry + 1);
}

static MMMovieStageResult reserve_directory(MarcusVmmWork *work, const char *parent, const char *leaf,
                                            const char **path, int *status)
{
    WorkPath *entry = new_path(parent, leaf, 1);
    int result;
    if (!entry)
    {
        *status = MARCUS_VMM_WORK_MEMORY;
        return MM_MOVIE_STAGE_ERROR;
    }
    result = mm_native_directory_create_exclusive_utf8((const char *)(entry + 1));
    if (result != MM_NATIVE_DIRECTORY_CREATED)
    {
        free(entry);
        *status = MARCUS_VMM_WORK_DIRECTORY;
        return result == MM_NATIVE_DIRECTORY_EXISTS ? MM_MOVIE_STAGE_COLLISION : MM_MOVIE_STAGE_ERROR;
    }
    *path = remember(work, entry);
    *status = MARCUS_VMM_WORK_OK;
    return MM_MOVIE_STAGE_OK;
}

typedef struct RootReservation
{
    MarcusVmmWork *work;
    const char *temporary;
    int *status;
} RootReservation;

static MMMovieStageResult reserve_root(void *context, const char *directory, const char *leaf)
{
    RootReservation *root = context;
    (void)leaf;
    return reserve_directory(root->work, root->temporary, directory, &root->work->root, root->status);
}

MarcusVmmWork *marcus_vmm_work_create(const char *temporary, int *status)
{
    MarcusVmmWork *work = calloc(1, sizeof(*work));
    RootReservation root;
    *status = MARCUS_VMM_WORK_MEMORY;
    if (!work)
        return NULL;
    root.work = work;
    root.temporary = temporary;
    root.status = status;
    *status = MARCUS_VMM_WORK_DIRECTORY;
    if (marcus_stage_reserve(MARCUS_WORKING_CONTENT, NULL, NULL, reserve_root, &root))
        return work;
    free(work);
    return NULL;
}

void marcus_vmm_work_close(MarcusVmmWork *work)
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

const char *marcus_vmm_work_movie(MarcusVmmWork *work)
{
    WorkPath *entry;
    if (work->movie)
        return work->movie;
    entry = new_path(work->root, "movie.3mm", 0);
    if (!entry)
        return NULL;
    work->movie = remember(work, entry);
    return work->movie;
}

const char *marcus_vmm_work_package(MarcusVmmWork *work, MMU32 index, int *status)
{
    char leaf[32];
    int size = SDL_snprintf(leaf, sizeof(leaf), "package-%lu", (unsigned long)index);
    work->package = NULL;
    *status = MARCUS_VMM_WORK_DIRECTORY;
    if (size < 0 || (size_t)size >= sizeof(leaf))
        return NULL;
    reserve_directory(work, work->root, leaf, &work->package, status);
    return work->package;
}

int marcus_vmm_work_record_member(MarcusVmmWork *work, const char *leaf)
{
    WorkPath *entry;
    if (!work->package || !*leaf || strpbrk(leaf, "/\\:") || !strcmp(leaf, ".") || !strcmp(leaf, ".."))
        return 0;
    entry = new_path(work->package, leaf, 0);
    if (!entry)
        return 0;
    remember(work, entry);
    return 1;
}
