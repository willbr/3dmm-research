/* Licensed under the MIT License. */
#include "mm/vmm_file.h"
#include "mm/native_files.h"
#include <stdlib.h>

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
    const MMVmmRetainedInputs *inputs;
} RetainedInspection;

static int inspect_storyboard(void *context, size_t slot, int *storyboard)
{
    const RetainedInspection *inspection = context;
    const MMVmmRetainedInputs *inputs = inspection->inputs;
    return inputs->is_storyboard(inputs->context, mm_vmm_dependency_list_at(inspection->dependencies, slot), storyboard);
}

static MMVmmResult prepare_retained(const MMVmmDependencyList *dependencies, const MMVmmRetainedDependency *replacement,
                                    const MMVmmRetainedInputs *inputs, const size_t *slots, size_t count,
                                    MMVmmEntry *entries, MMVmmReader *readers, void **handles)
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
            result = inputs->open(inputs->context, row, handles + i, readers + i);
            if (result != MM_VMM_OK)
                return result;
            if (!readers[i].read_at || readers[i].length.high || readers[i].length.low != entries[i].archive_length)
                return MM_VMM_INVALID_RANGE;
        }
    }
    return MM_VMM_OK;
}

MMVmmResult mm_vmm_write_retained_file(const char *path, const MMVmmReader *movie,
                                      const MMVmmDependencyList *dependencies, const MMVmmRetainedDependency *replacement,
                                      const MMVmmRetainedInputs *inputs)
{
    const size_t authored = mm_vmm_dependency_list_count(dependencies);
    size_t count = authored, i;
    size_t *slots = NULL;
    MMVmmReader *readers = NULL;
    void **handles = NULL;
    MMVmmEntry *entries = NULL;
    MMVmmResult result = MM_VMM_NO_MEMORY;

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
        inspection.inputs = inputs;
        if (mm_vmm_save_storyboard_dependencies(entries, authored, inspect_storyboard, &inspection,
                                                 slots, &count) != MM_VMM_DEPENDENCIES_OK)
        {
            result = MM_VMM_READ_FAILED;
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
    handles = calloc(count, sizeof(*handles));
    if (!entries || !readers || !handles)
        goto done;
    result = prepare_retained(dependencies, replacement, inputs, slots, count, entries, readers, handles);
    if (result == MM_VMM_OK)
        result = mm_vmm_write_file(path, movie, entries, readers, count);
done:
    if (handles)
        for (i = count; i > 0; --i)
            if (handles[i - 1])
                inputs->close(inputs->context, handles[i - 1]);
    free(handles);
    free(readers);
    free(entries);
    free(slots);
    return result;
}
