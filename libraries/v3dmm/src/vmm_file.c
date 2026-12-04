/* Licensed under the MIT License. */
#include "mm/vmm_file.h"
#include "mm/native_files.h"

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
