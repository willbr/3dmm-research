/* Licensed under the MIT License. */
#include "stock_files.h"
#include "mm/native_path.h"
#include "mm/native_stdio.h"
#include <stdlib.h>

char *mm_stock_path_utf8(const char *directory, const char *leaf)
{
    return mm_native_child_path_utf8(directory, leaf);
}

int mm_stock_write_path_utf8(const char *path, const void *bytes, size_t size)
{
    FILE *file = mm_native_stdio_open_output_utf8(path);
    int complete;
    if (!file)
        return 0;
    complete = !size || fwrite(bytes, 1, size, file) == size;
    /* The staging stream reports the write result before closing. */
    fclose(file);
    return complete;
}

int mm_stock_allocate_buffer(void *context, size_t size, void **bytes)
{
    MMNickFixupBuffer *buffer = context;
    buffer->data = size ? malloc(size) : NULL;
    buffer->size = size;
    *bytes = buffer->data;
    return !size || *bytes != NULL;
}

MMNickReadResult mm_stock_read_path_utf8(const char *path, MMU32 limit, MMNickFixupBuffer *out, int *native_error)
{
    MMWide length;
    MMNickFixupBuffer buffer;
    void *bytes;
    FILE *file;
    int complete = 0;
    *native_error = mm_native_path_file_size_utf8(path, &length);
    if (*native_error)
        return MM_NICK_READ_SIZE_ERROR;
    if (length.high || length.low > limit)
        return MM_NICK_READ_LIMIT;
    if (!mm_stock_allocate_buffer(&buffer, (size_t)length.low, &bytes))
        return MM_NICK_READ_MEMORY;
    file = mm_native_stdio_open_input_utf8(path);
    if (file)
    {
        complete = !buffer.size || fread(bytes, 1, buffer.size, file) == buffer.size;
        fclose(file);
    }
    if (!complete)
    {
        free(bytes);
        return MM_NICK_READ_ERROR;
    }
    *out = buffer;
    return MM_NICK_READ_OK;
}
