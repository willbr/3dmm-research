/* Licensed under the MIT License. */
#include "mm/native_iso_cache.h"
#include "mm/native_path.h"
#include "mm/native_stdio.h"
#include "native_stage_platform.h"
#include <string.h>

MMNativeIsoCacheOutput mm_native_iso_cache_write_asset(const MMNativeIsoImage *image, const char *path,
                                                      const MMIsoCacheFile *file)
{
    unsigned char buffer[128UL * 1024];
    MMNativeIsoCacheOutput status = MM_NATIVE_ISO_CACHE_WRITTEN;
    size_t offset = 0;
    FILE *output = mm_native_stdio_open_output_utf8(path);
    if (!output)
        return MM_NATIVE_ISO_CACHE_CREATE_ERROR;
    while (offset < file->bytes)
    {
        size_t count = file->bytes - offset;
        const unsigned char *data;
        if (count > sizeof(buffer))
            count = sizeof(buffer);
        if (file->data)
            data = file->data + offset;
        else
        {
            const MMIsoResult read = mm_native_iso_read_extent(image, file->sector, (MMU32)offset,
                                                              buffer, (MMU32)count);
            if (read != MM_ISO_OK)
            {
                status = read == MM_ISO_EXTENT ? MM_NATIVE_ISO_CACHE_EXTENT_ERROR : MM_NATIVE_ISO_CACHE_READ_ERROR;
                break;
            }
            data = buffer;
        }
        if (fwrite(data, 1, count, output) != count)
        {
            status = MM_NATIVE_ISO_CACHE_WRITE_ERROR;
            break;
        }
        offset += count;
    }
    if (fclose(output) != 0 && status == MM_NATIVE_ISO_CACHE_WRITTEN)
        status = MM_NATIVE_ISO_CACHE_CLOSE_ERROR;
    return status;
}

int mm_native_iso_cache_write_manifest(const char *path, const void *data, size_t bytes)
{
    FILE *output = mm_native_stdio_open_output_utf8(path);
    int written;
    if (!output)
        return 0;
    written = !bytes || fwrite(data, 1, bytes, output) == bytes;
    return fclose(output) == 0 && written;
}

int mm_native_iso_cache_file_info(const char *path, size_t *bytes, int *link)
{
    const size_t max_high = (((size_t)-1 >> 16) >> 16);
    MMWide size;
    if (link)
    {
        *link = mm_native_path_is_symlink_utf8(path);
        if (*link)
            return 1;
    }
    if (mm_native_path_is_regular_utf8(path, NULL) != 1 ||
        mm_native_path_file_size_utf8(path, &size) != 0 || (MMU32)size.high > max_high)
        return 0;
    *bytes = ((size_t)(MMU32)size.high << 16 << 16) | size.low;
    return 1;
}

int mm_native_iso_cache_read_manifest(const char *path, void *data, size_t bytes)
{
    FILE *input = mm_native_stdio_open_input_utf8(path);
    int exact;
    if (!input)
        return 0;
    exact = (!bytes || fread(data, 1, bytes, input) == bytes) && fgetc(input) == EOF && !ferror(input);
    fclose(input);
    return exact;
}

int mm_native_iso_cache_discard(const char *parent, const char *stage)
{
    static const char prefix[] = ".partial-retail-v1-";
    if (strncmp(stage, prefix, sizeof(prefix) - 1) || strpbrk(stage, "/\\:"))
        return -1;
    return mm_native_remove_stage_tree_utf8(parent, stage);
}
