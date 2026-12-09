#include "mm/file_sink.h"

static void append(MMFileSink *sink, const void *bytes, MMU32 count)
{
    if (!count)
        return;
    if (!bytes || !mm_range_contains(0x7fffffffUL, sink->position, count) ||
        !sink->files->write(sink->files->context, sink->file, sink->position, bytes, count))
    {
        sink->failed = 1;
        return;
    }
    sink->position += count;
}

static void install_file(MMFileSink *sink, void *file)
{
    if (sink->file)
        sink->files->release(sink->files->context, sink->file);
    sink->file = file;
    sink->position = 0;
    sink->failed = 0;
    if (file)
    {
        sink->failed = !mm_block_file_resize(sink->files, file, 0);
        append(sink, sink->prefix, sink->prefix_size);
    }
}

void mm_file_sink_init(MMFileSink *sink, const MMBlockFileServices *files, const void *prefix, MMU32 prefix_size)
{
    sink->files = files;
    sink->prefix = prefix;
    sink->prefix_size = prefix_size;
    sink->file = NULL;
    sink->position = 0;
    sink->failed = 0;
}

void mm_file_sink_set_file(MMFileSink *sink, void *file)
{
    if (file)
        sink->files->retain(sink->files->context, file);
    install_file(sink, file);
}

int mm_file_sink_create(MMFileSink *sink, void *path, MMU32 flags)
{
    void *file = mm_block_file_open(sink->files, path, flags, 1);
    if (!file)
        return 0;
    install_file(sink, file);
    return 1;
}

void mm_file_sink_write(MMFileSink *sink, const void *bytes, MMU32 count)
{
    if (!sink->file)
    {
        void *file = sink->files->create_temp(sink->files->context);
        if (!file)
        {
            sink->failed = 1;
            return;
        }
        install_file(sink, file);
    }
    append(sink, bytes, count);
}

void *mm_file_sink_take_file(MMFileSink *sink)
{
    void *file = sink->file;
    sink->file = NULL;
    return file;
}
