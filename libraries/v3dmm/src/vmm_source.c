/* Licensed under the MIT License. */
#include "mm/vmm_source.h"
#include "mm/native_runtime.h"
#include <stdlib.h>
#include <string.h>

struct MMVmmSource
{
    MMNativeInput input;
    MMNativeMutex *mutex;
    size_t references;
};

MMVmmSource *mm_vmm_source_named(const char *path)
{
    const size_t bytes = strlen(path);
    MMVmmSource *source;
    if (bytes >= (size_t)-1 - sizeof(*source))
        return NULL;
    source = calloc(1, sizeof(*source) + bytes + 1);
    if (!source)
        return NULL;
    source->mutex = mm_native_mutex_create(NULL);
    if (!source->mutex)
    {
        free(source);
        return NULL;
    }
    source->references = 1;
    memcpy(source + 1, path, bytes + 1);
    return source;
}

static MMVmmResult open_source(const char *path, MMVmmSource **output, int nofollow)
{
    MMVmmSource *source = mm_vmm_source_named(path);
    if (!source)
        return MM_VMM_NO_MEMORY;
    if (!(nofollow ? mm_native_input_open_nofollow(&source->input, path) : mm_native_input_open(&source->input, path)))
    {
        mm_vmm_source_close(source);
        return MM_VMM_OPEN_FAILED;
    }
    *output = source;
    return MM_VMM_OK;
}

MMVmmResult mm_vmm_source_open(const char *path, MMVmmSource **output)
{
    return open_source(path, output, 0);
}

MMVmmResult mm_vmm_source_open_nofollow(const char *path, MMVmmSource **output)
{
    return open_source(path, output, 1);
}

MMVmmSource *mm_vmm_source_retain(MMVmmSource *source)
{
    int retained;
    if (mm_native_mutex_enter(source->mutex))
        return NULL;
    retained = source->references != (size_t)-1;
    if (retained)
        ++source->references;
    mm_native_mutex_leave(source->mutex);
    return retained ? source : NULL;
}

void mm_vmm_source_close(void *owner)
{
    MMVmmSource *source = owner;
    int last;
    if (!source || mm_native_mutex_enter(source->mutex))
        return;
    last = --source->references == 0;
    mm_native_mutex_leave(source->mutex);
    if (last)
    {
        mm_native_input_close(&source->input);
        mm_native_mutex_destroy(source->mutex);
        free(source);
    }
}

const char *mm_vmm_source_path(const MMVmmSource *source)
{
    return (const char *)(source + 1);
}

MMNativeFileMatch mm_vmm_source_match_path(const MMVmmSource *source, const char *path)
{
    return mm_native_file_match_utf8(source->input.file, mm_vmm_source_path(source), path);
}

MMWide mm_vmm_source_length(const MMVmmSource *source)
{
    return source->input.length;
}

MMVmmResult mm_vmm_source_open_range(MMVmmSource *source, MMWide offset, MMWide length, MMVmmSourceRange *out)
{
    MMVmmSourceRange range;
    if (!source->input.file)
    {
        MMVmmResult status = mm_vmm_source_open(mm_vmm_source_path(source), &range.source);
        if (status != MM_VMM_OK)
            return status;
    }
    else
    {
        range.source = mm_vmm_source_retain(source);
        if (!range.source)
            return MM_VMM_NO_MEMORY;
    }
    if (!mm_native_input_range(&range.source->input, offset, length, &range.bytes))
    {
        mm_vmm_source_close(range.source);
        return MM_VMM_INVALID_RANGE;
    }
    *out = range;
    return MM_VMM_OK;
}

MMVmmReader mm_vmm_source_range_reader(MMVmmSourceRange *range)
{
    MMVmmReader reader;
    reader.context = &range->bytes;
    reader.length = range->bytes.length;
    reader.read_at = mm_native_input_read_at;
    return reader;
}

void mm_vmm_source_range_close(MMVmmSourceRange *range)
{
    mm_vmm_source_close(range->source);
    memset(range, 0, sizeof(*range));
}
