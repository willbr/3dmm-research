/* Licensed under the MIT License. */
#include "mm/vmm_work.h"
#include "mm/vmm_file.h"
#include "mm/native_files.h"
#include "mm/native_stage.h"
#include "mm/vxp_catalog.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct WorkPath
{
    struct WorkPath *previous;
    MMVxpFiles *package_files;
    int directory;
} WorkPath;

struct MMVmmWork
{
    WorkPath *last;
    MMNativeStage *root;
    const char *movie;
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
    entry->package_files = NULL;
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

static void release_paths(MMVmmWork *work, const WorkPath *stop, int delete_files)
{
    while (work->last != stop)
    {
        WorkPath *entry = work->last;
        const char *path = (const char *)(entry + 1);
        work->last = entry->previous;
        if (entry->directory)
        {
            mm_vxp_files_close(entry->package_files);
            mm_native_directory_remove_utf8(path);
        }
        else if (delete_files)
            mm_native_path_delete_utf8(path);
        free(entry);
    }
}

void mm_vmm_work_close(MMVmmWork *work)
{
    if (work)
    {
        release_paths(work, NULL, 1);
        mm_native_stage_close(work->root);
        free(work);
    }
}

static void release_archive_work(void *work)
{
    mm_vmm_work_close(work);
}

MMMovieWorkingArchive mm_vmm_work_archive(MMVmmWork *work, const char *path)
{
    MMMovieWorkingArchive archive = {0};
    archive.path = path;
    archive.owner = work;
    archive.release = work ? release_archive_work : NULL;
    return archive;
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

void mm_vmm_admission_close(MMVmmMovieAdmission *admission)
{
    mm_movie_working_archive_close(&admission->archive);
    mm_vmm_dependency_list_close(admission->dependencies);
    memset(admission, 0, sizeof(*admission));
}

static MMVmmResult stage_admitted_movie(MMVmmMovieAdmission *admission, const MMVmmFileBundle *bundle,
                                        const char *edited_movie, const MMVmmAdmissionServices *services)
{
    const char *parent = services->workspace_parent ? services->workspace_parent(services->context) : NULL;
    MMVmmWork *work;
    MMVmmSourceRange range;
    MMVmmResult result;
    if (services->workspace_parent && !parent)
        return MM_VMM_WORK_DIRECTORY;
    work = mm_vmm_work_create(parent, services->prefix, &result);
    if (!work)
        return services->catalog_mode == MM_VMM_WRITABLE_CATALOG && result != MM_VMM_NO_MEMORY
            ? MM_VMM_WORK_DIRECTORY : result;
    admission->archive = mm_vmm_work_archive(work, NULL);
    if (edited_movie && *edited_movie)
    {
        admission->archive.path = edited_movie;
        return MM_VMM_OK;
    }
    result = mm_vmm_source_open_range(bundle->source, bundle->ranges.movie_offset, bundle->ranges.movie_length, &range);
    if (result == MM_VMM_OK)
    {
        const MMVmmReader reader = mm_vmm_source_range_reader(&range);
        result = mm_vmm_work_stage_movie(work, &reader, &admission->archive.path);
        mm_vmm_source_range_close(&range);
    }
    return result;
}

MMVmmResult mm_vmm_admit_movie(const char *source, int required, const char *edited_movie,
                               const MMVmmAdmissionServices *services, MMVmmMovieAdmission *out)
{
    MMVmmFileBundle bundle;
    MMVmmMovieAdmission admission = {0};
    const int writable = services && services->catalog_mode == MM_VMM_WRITABLE_CATALOG;
    MMVmmResult result;
    if (!source || !*source)
        return required ? MM_VMM_OPEN_FAILED : MM_VMM_NOT_BUNDLE;
    result = mm_vmm_open_retained_file(source, MM_VMM_OUTPUT_ENTRY_LIMIT, required, &bundle);
    if (result != MM_VMM_OK)
        return result;
    admission.dependencies = bundle.ranges.dependencies;
    if (!services)
        result = MM_VMM_WORK_DIRECTORY;
    else if (writable && services->packages)
        result = services->packages(services->context, admission.dependencies, NULL);
    if (result == MM_VMM_OK)
        result = stage_admitted_movie(&admission, &bundle, edited_movie, services);
    if (result == MM_VMM_OK && !writable && services->packages)
        result = services->packages(services->context, admission.dependencies, admission.archive.owner);
    mm_vmm_source_close(bundle.source);
    if (result == MM_VMM_OK)
    {
        MMVmmMovieAdmission previous = *out;
        *out = admission;
        mm_vmm_admission_close(&previous);
    }
    else
        mm_vmm_admission_close(&admission);
    return result;
}

typedef struct WorkPackage
{
    MMVmmWork *work;
    const char *directory;
    MMVxpFiles *files;
    MMVmmWorkMember report;
    void *context;
    int allocation_failed;
} WorkPackage;

static int record_member(void *context, const MMVxpMember *member, const char *leaf)
{
    WorkPackage *output = context;
    WorkPath *entry = new_path(output->directory, leaf, 0);
    if (!entry)
    {
        output->allocation_failed = 1;
        return 0;
    }
    remember(output->work, entry);
    if (output->files)
    {
        MMVxpFile row = {NULL, NULL, "", "", {0, 0}, 0};
        row.name = member->name;
        row.filename = leaf;
        row.bytes.high = (MMI32)member->bytes.high;
        row.bytes.low = member->bytes.low;
        if (!mm_vxp_files_append(output->files, &row))
        {
            output->allocation_failed = 1;
            return 0;
        }
    }
    return !output->report || output->report(output->context, member, (const char *)(entry + 1));
}

static MMVxpResult stage_package(MMVmmWork *work, MMU32 slot, MMVmmPackage *package,
                                 MMVmmWorkMember report, void *context, MMVmmStagedPackage *catalogue)
{
    const WorkPath *before = work->last;
    WorkPackage output = {0};
    MMVxpResult result;
    WorkPath *directory;
    char leaf[32];
    sprintf(leaf, "package-%lu", (unsigned long)slot);
    directory = new_path(mm_vmm_work_directory(work), leaf, 1);
    if (!directory)
        return MM_VXP_MEMORY;
    if (mm_native_directory_create_exclusive_utf8((const char *)(directory + 1)) != MM_NATIVE_DIRECTORY_CREATED)
    {
        free(directory);
        return MM_VXP_OUTPUT_DIRECTORY;
    }
    output.work = work;
    output.directory = remember(work, directory);
    output.report = report;
    output.context = context;
    if (catalogue)
    {
        output.files = directory->package_files = mm_vxp_files_create();
        if (!output.files)
        {
            release_paths(work, before, 0);
            return MM_VXP_MEMORY;
        }
    }
    result = mm_vmm_package_materialize(package, output.directory, record_member, &output);
    if (result != MM_VXP_OK)
    {
        release_paths(work, before, 0); /* The extractor already removed its outputs. */
        return output.allocation_failed ? MM_VXP_MEMORY : result;
    }
    if (catalogue)
    {
        mm_vxp_files_sort(output.files);
        catalogue->directory = output.directory;
        catalogue->files = output.files;
    }
    return MM_VXP_OK;
}

MMVxpResult mm_vmm_work_stage_package(MMVmmWork *work, MMU32 slot, MMVmmPackage *package,
                                      MMVmmWorkMember report, void *context)
{
    return stage_package(work, slot, package, report, context, NULL);
}

MMVxpResult mm_vmm_work_stage_package_catalog(MMVmmWork *work, MMU32 slot, MMVmmPackage *package,
                                              MMVmmStagedPackage *catalogue)
{
    return stage_package(work, slot, package, NULL, NULL, catalogue);
}
