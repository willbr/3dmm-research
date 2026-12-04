#include "mm/native_files.h"

static int read_at(void *file, MMU32 offset, void *bytes, size_t count)
{
    return mm_native_file_seek(file, offset) && mm_native_file_read(file, bytes, (MMU32)count);
}

int mm_native_file_read_stream(void *file, MMReadStream *stream)
{
    MMU32 length;
    if (!file || !stream || !mm_native_file_size(file, &length))
        return 0;
    stream->context = file;
    stream->length = length;
    stream->read_at = read_at;
    return 1;
}

void *mm_native_file_create_output(const char *path)
{
    MMNativeOpenOptions options;
    mm_native_open_options_init(&options);
    options.write = 1;
    options.deny_read = 1;
    options.creation = MM_NATIVE_CREATE_EXCLUSIVE;
    return mm_native_file_open_utf8(path, &options);
}

int mm_native_file_write_exact(void *file, const void *bytes, size_t count)
{
    const unsigned char *input = bytes;
    while (count)
    {
        const MMU32 block = count > 1024UL * 1024 ? 1024UL * 1024 : (MMU32)count;
        if (!mm_native_file_write(file, input, block))
            return 0;
        input += block;
        count -= block;
    }
    return 1;
}
