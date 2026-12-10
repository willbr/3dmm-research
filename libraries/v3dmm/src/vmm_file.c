/* Licensed under the MIT License. */
#include "mm/vmm_file.h"
#include "mm/native_files.h"
#include "mm/native_movie_publish.h"
#include <stdlib.h>
#include <string.h>

static MMVmmResult retain_archive(void *source, MMWide offset, MMWide length, void **archive)
{
    (void)offset;
    (void)length;
    *archive = mm_vmm_source_retain(source);
    return *archive ? MM_VMM_OK : MM_VMM_NO_MEMORY;
}

MMVmmResult mm_vmm_open_retained_file(const char *path, MMU32 max_entries, int required, MMVmmFileBundle *bundle)
{
    const MMWide start = {0, 0};
    MMVmmSourceRange range;
    MMVmmFileBundle opened;
    MMVmmResult status = mm_vmm_source_open(path, &opened.source);
    if (status != MM_VMM_OK)
        return status == MM_VMM_OPEN_FAILED && !required ? MM_VMM_NOT_BUNDLE : status;
    status = mm_vmm_source_open_range(opened.source, start, mm_vmm_source_length(opened.source), &range);
    if (status == MM_VMM_OK)
    {
        const MMVmmReader reader = mm_vmm_source_range_reader(&range);
        MMVmmInputArchives archives = {NULL, retain_archive, mm_vmm_source_close};
        archives.context = opened.source;
        status = mm_vmm_read_dependencies(&reader, max_entries, required, &archives, &opened.ranges);
        mm_vmm_source_range_close(&range);
    }
    if (status == MM_VMM_OK)
        *bundle = opened;
    else
        mm_vmm_source_close(opened.source);
    return status;
}

MMVmmResult mm_vmm_retain_archive_file(MMVmmDependencyList *dependencies, const char *name, const char *path)
{
    MMVmmRetainedDependency row = {0};
    MMVmmSource *source;
    const MMVmmResult status = mm_vmm_source_open(path, &source);
    if (status != MM_VMM_OK)
        return status == MM_VMM_OPEN_FAILED ? MM_VMM_MOVIE_OPEN : status;
    row.name = name;
    row.name_length = strlen(name);
    row.archive = source;
    row.archive_length = mm_vmm_source_length(source);
    if (mm_vmm_dependency_list_append(dependencies, &row))
        return MM_VMM_OK;
    mm_vmm_source_close(source);
    return MM_VMM_NO_MEMORY;
}

static MMVmmResult transfer_file(const MMVmmReader *input, void *file)
{
    const MMWide start = {0, 0};
    MMVmmTransfer transfer = {NULL, mm_native_file_write_exact, NULL};
    transfer.context = file;
    return mm_vmm_transfer(input, start, input->length, &transfer);
}

static MMVmmResult finish(const char *path, void *file, MMVmmResult result)
{
    if (!file)
        return result;
    if (!mm_native_file_close_checked(file) && result == MM_VMM_OK)
        result = MM_VMM_FINISH_FAILED;
    if (result != MM_VMM_OK)
        mm_native_path_delete_utf8(path);
    return result;
}

MMVmmResult mm_vmm_copy_file(const char *path, const MMVmmReader *input)
{
    void *file = mm_native_file_create_output(path);
    if (!file)
        return MM_VMM_CREATE_FAILED;
    return finish(path, file, transfer_file(input, file));
}

typedef struct BundleOutput
{
    const char *path;
    const MMVmmReader *movie, *archives;
    const MMVmmEntry *entries;
    void *file;
    MMVmmResult result;
} BundleOutput;

static int begin(void *context)
{
    BundleOutput *output = context;
    output->file = mm_native_file_create_output(output->path);
    if (output->file)
        return 1;
    output->result = MM_VMM_CREATE_FAILED;
    return 0;
}

static int write(void *context, const void *bytes, size_t count)
{
    const BundleOutput *output = context;
    return mm_native_file_write_exact(output->file, bytes, count);
}

static int copy_archive(void *context, size_t entry)
{
    BundleOutput *output = context;
    const MMVmmReader *archive = &output->archives[entry];
    if (archive->length.high || archive->length.low != output->entries[entry].archive_length)
        output->result = MM_VMM_INVALID_RANGE;
    else
        output->result = transfer_file(archive, output->file);
    return output->result == MM_VMM_OK;
}

static int copy_movie(void *context)
{
    BundleOutput *output = context;
    output->result = transfer_file(output->movie, output->file);
    return output->result == MM_VMM_OK;
}

MMVmmResult mm_vmm_write_file(const char *path, const MMVmmReader *movie, const MMVmmEntry *entries,
                              const MMVmmReader *archives, size_t count)
{
    BundleOutput output = {0};
    MMVmmWriter writer = {NULL, begin, write, copy_archive, copy_movie};
    MMVmmResult result;
    output.path = path;
    output.movie = movie;
    output.archives = archives;
    output.entries = entries;
    output.result = MM_VMM_OK;
    writer.context = &output;
    result = mm_vmm_write(&writer, entries, count);
    return finish(path, output.file, output.result == MM_VMM_OK ? result : output.result);
}

typedef struct RetainedInspection
{
    const MMVmmDependencyList *dependencies;
    const MMVmmWriteHooks *hooks;
    MMVmmResult result;
} RetainedInspection;

static MMVmmResult open_archive(const MMVmmRetainedDependency *row, MMVmmSourceRange *range)
{
    MMVmmResult result;
    if (!row->archive)
        return MM_VMM_INVALID_RANGE;
    result = mm_vmm_source_open_range(row->archive, row->archive_offset, row->archive_length, range);
    return result == MM_VMM_OPEN_FAILED ? MM_VMM_INVALID_RANGE : result;
}

struct MMVmmPackage
{
    MMVmmSourceRange range;
    MMZip *zip;
    MMVxpPackage metadata;
};

MMVmmResult mm_vmm_package_open(const MMVmmRetainedDependency *row, MMVmmPackage **out,
                               MMVmmPackageError report, void *context)
{
    static const MMVxpLimits limits = {MM_VXP_DEFAULT_MEMBERS, {MM_VXP_DEFAULT_MEMBER_BYTES, 0},
                                      {0, MM_VXP_DEFAULT_EXPANDED_HIGH}};
    MMVmmPackage *package = calloc(1, sizeof(*package));
    MMU32 failed = (MMU32)-1;
    MMVmmResult result;
    if (!package)
        return MM_VMM_NO_MEMORY;
    result = open_archive(row, &package->range);
    if (result == MM_VMM_OK)
    {
        const MMZipResult zip_status = mm_zip_open_range(&package->range.bytes, &package->zip);
        const MMVxpResult status = zip_status == MM_ZIP_OK
            ? mm_vxp_zip_package(package->zip, &limits, &package->metadata, &failed)
            : zip_status == MM_ZIP_MEMORY ? MM_VXP_MEMORY : MM_VXP_ZIP_OPEN;
        if (status == MM_VXP_OK)
        {
            *out = package;
            return MM_VMM_OK;
        }
        if (report)
            report(context, status, package->zip, failed);
        result = MM_VMM_READ_FAILED;
    }
    mm_vmm_package_close(package);
    return result;
}

const MMVxpPackage *mm_vmm_package_metadata(const MMVmmPackage *package)
{
    return &package->metadata;
}

void mm_vmm_package_take_metadata(MMVmmPackage *package, MMVxpPackage *output)
{
    *output = package->metadata;
    memset(&package->metadata, 0, sizeof(package->metadata));
}

MMVxpResult mm_vmm_package_materialize(MMVmmPackage *package, const char *directory,
                                      MMVxpMaterializeMember report, void *context)
{
    return mm_vxp_zip_materialize(package->zip, &package->metadata, directory, report, context);
}

void mm_vmm_package_close(MMVmmPackage *package)
{
    if (package)
    {
        mm_vxp_dispose(&package->metadata);
        mm_zip_close(package->zip);
        mm_vmm_source_range_close(&package->range);
        free(package);
    }
}

typedef struct ResolvePackages
{
    MMVmmPackageError report;
    void *context;
    MMVmmResult opened;
} ResolvePackages;

static int open_resolver_package(void *context, const MMVmmRetainedDependency *row,
                                 MMVmmPackage **package, MMVmmPackageIdentity *identity)
{
    ResolvePackages *resolve = context;
    const MMVxpPackage *metadata;
    resolve->opened = mm_vmm_package_open(row, package, resolve->report, resolve->context);
    if (resolve->opened != MM_VMM_OK)
        return 0;
    metadata = mm_vmm_package_metadata(*package);
    identity->name = metadata->name;
    identity->short_name = metadata->short_name;
    return 1;
}

MMVmmDependencyResult mm_vmm_resolve_file_dependencies(const MMVmmDependencyList *list, MMVmmCatalogMode mode,
    const MMVmmDependencyServices *services, MMVmmDependencyList *external, size_t *failed,
    MMVmmPackageError report, void *report_context, MMVmmResult *package_result)
{
    ResolvePackages resolve = {NULL, NULL, MM_VMM_OK};
    MMVmmDependencyPackages packages = {NULL, open_resolver_package, mm_vmm_package_close};
    MMVmmDependencyResult result;
    resolve.report = report;
    resolve.context = report_context;
    packages.context = &resolve;
    result = mm_vmm_resolve_dependencies(list, mode, services, &packages, external, failed);
    *package_result = resolve.opened;
    return result;
}

static int inspect_storyboard(void *context, size_t slot, int *storyboard)
{
    RetainedInspection *inspection = context;
    const MMVmmWriteHooks *hooks = inspection->hooks;
    const MMVmmRetainedDependency *row = mm_vmm_dependency_list_at(inspection->dependencies, slot);
    MMVmmPackage *package;
    inspection->result = mm_vmm_package_open(row, &package, hooks ? hooks->package_error : NULL,
                                            hooks ? hooks->context : NULL);
    if (inspection->result != MM_VMM_OK)
        return 0;
    *storyboard = mm_vxp_is_storyboard_package(mm_vmm_package_metadata(package));
    mm_vmm_package_close(package);
    return 1;
}

static MMVmmResult check_destination(const MMVmmSource *source, const char *destination, MMVmmResult alias)
{
    const MMNativeFileMatch match = mm_vmm_source_match_path(source, destination);
    if (match == MM_NATIVE_FILE_SAME)
        return alias;
    return match == MM_NATIVE_FILE_DISTINCT ? MM_VMM_OK : MM_VMM_DESTINATION_CHECK;
}

static MMVmmResult prepare_retained(const char *destination, const MMVmmDependencyList *dependencies,
                                    const MMVmmRetainedDependency *replacement,
                                    const size_t *slots, size_t count,
                                    MMVmmEntry *entries, MMVmmReader *readers, MMVmmSourceRange *ranges)
{
    size_t i;
    for (i = 0; i < count; ++i)
    {
        const size_t slot = slots ? slots[i] : i;
        const MMVmmRetainedDependency *row = slot == MM_VMM_SAVE_STORYBOARD ? replacement :
            mm_vmm_dependency_list_at(dependencies, slot);
        MMVmmResult result;
        if (row->archive_length.high)
            return MM_VMM_OUTPUT_ENTRY;
        entries[i].name = row->name;
        entries[i].name_length = row->name_length;
        entries[i].archive_length = row->archive_length.low;
        if (entries[i].archive_length)
        {
            result = open_archive(row, ranges + i);
            if (row->archive)
            {
                const MMVmmSource *source = result == MM_VMM_OK ? ranges[i].source : row->archive;
                const MMVmmResult destination_status = check_destination(source, destination, MM_VMM_ARCHIVE_DESTINATION);
                if (destination_status != MM_VMM_OK)
                    return destination_status;
            }
            if (result != MM_VMM_OK)
                return result;
            readers[i] = mm_vmm_source_range_reader(ranges + i);
        }
    }
    return MM_VMM_OK;
}

static MMVmmResult write_retained(const char *path, const char *destination, MMVmmSourceRange *movie,
                                  const MMVmmDependencyList *dependencies, const MMVmmRetainedDependency *replacement,
                                  const MMVmmWriteHooks *hooks)
{
    const size_t authored = mm_vmm_dependency_list_count(dependencies);
    size_t count = authored, i;
    size_t *slots = NULL;
    MMVmmReader *readers = NULL;
    MMVmmSourceRange *ranges = NULL;
    MMVmmEntry *entries = NULL;
    MMVmmResult result = check_destination(movie->source, destination, MM_VMM_MOVIE_DESTINATION);
    if (result != MM_VMM_OK)
        return result;
    result = MM_VMM_NO_MEMORY;

    if (replacement)
    {
        RetainedInspection inspection;
        if (authored >= (size_t)-1 / sizeof(*slots) || authored >= (size_t)-1 / sizeof(*entries))
            return MM_VMM_NO_MEMORY;
        slots = malloc((authored + 1) * sizeof(*slots));
        entries = calloc(authored + 1, sizeof(*entries));
        if (!slots || !entries)
            goto done;
        for (i = 0; i < authored; ++i)
        {
            const MMWide length = mm_vmm_dependency_list_at(dependencies, i)->archive_length;
            entries[i].archive_length = length.low || length.high;
        }
        inspection.dependencies = dependencies;
        inspection.hooks = hooks;
        inspection.result = MM_VMM_OK;
        if (mm_vmm_save_storyboard_dependencies(entries, authored, inspect_storyboard, &inspection,
                                                 slots, &count) != MM_VMM_DEPENDENCIES_OK)
        {
            result = inspection.result;
            goto done;
        }
    }
    if (!count || count > MM_VMM_OUTPUT_ENTRY_LIMIT)
    {
        result = MM_VMM_OUTPUT_COUNT;
        goto done;
    }
    if (!entries)
        entries = calloc(count, sizeof(*entries));
    readers = calloc(count, sizeof(*readers));
    ranges = calloc(count, sizeof(*ranges));
    if (!entries || !readers || !ranges)
        goto done;
    result = prepare_retained(destination, dependencies, replacement, slots, count, entries, readers, ranges);
    if (result == MM_VMM_OK)
    {
        const MMVmmReader reader = mm_vmm_source_range_reader(movie);
        result = mm_vmm_write_file(path, &reader, entries, readers, count);
    }
done:
    if (ranges)
        for (i = count; i > 0; --i)
            mm_vmm_source_range_close(ranges + i - 1);
    free(ranges);
    free(readers);
    free(entries);
    free(slots);
    return result;
}

MMVmmResult mm_vmm_write_retained_file(const char *path, MMVmmSourceRange *movie,
                                      const MMVmmDependencyList *dependencies, const MMVmmRetainedDependency *replacement,
                                      const MMVmmWriteHooks *hooks)
{
    return write_retained(path, path, movie, dependencies, replacement, hooks);
}

MMVmmResult mm_vmm_write_movie_candidate(const char *movie, const char *candidate, const char *destination,
                                         const MMVmmDependencyList *dependencies,
                                         const MMVmmRetainedDependency *replacement, const MMVmmWriteHooks *hooks)
{
    const MMWide start = {0, 0};
    MMVmmSource *source;
    MMVmmSourceRange range;
    MMVmmResult result;
    result = mm_vmm_source_open(movie, &source);
    if (result != MM_VMM_OK)
    {
        if (mm_native_file_match_utf8(NULL, movie, destination) == MM_NATIVE_FILE_SAME)
            return MM_VMM_MOVIE_DESTINATION;
        return result == MM_VMM_OPEN_FAILED ? MM_VMM_MOVIE_OPEN : result;
    }
    result = mm_vmm_source_open_range(source, start, mm_vmm_source_length(source), &range);
    if (result == MM_VMM_OK)
    {
        result = write_retained(candidate, destination, &range, dependencies, replacement, hooks);
        mm_vmm_source_range_close(&range);
    }
    mm_vmm_source_close(source);
    return result;
}

typedef struct BundlePublish
{
    const char *movie, *destination;
    const MMVmmDependencyList *dependencies;
    const MMVmmRetainedDependency *replacement;
    const MMVmmWriteHooks *hooks;
    MMVmmResult write_result;
} BundlePublish;

static int write_bundle_candidate(void *context, const char *candidate, const char *inner_movie)
{
    BundlePublish *publish = context;
    (void)inner_movie;
    publish->write_result = mm_vmm_write_movie_candidate(publish->movie, candidate, publish->destination,
                                                         publish->dependencies, publish->replacement, publish->hooks);
    return publish->write_result == MM_VMM_OK;
}

MMMoviePublishResult mm_vmm_publish_movie(const char *movie, const char *destination,
                                           const MMVmmDependencyList *dependencies,
                                           const MMVmmRetainedDependency *replacement, const MMVmmWriteHooks *hooks,
                                           MMVmmResult *write_result)
{
    BundlePublish publish;
    MMMoviePublishResult result;
    publish.movie = movie;
    publish.destination = destination;
    publish.dependencies = dependencies;
    publish.replacement = replacement;
    publish.hooks = hooks;
    publish.write_result = MM_VMM_OK;
    result = mm_native_movie_publish_utf8(destination, &publish, write_bundle_candidate);
    *write_result = publish.write_result;
    return result;
}
