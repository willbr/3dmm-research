/* Licensed under the MIT License. */
#include "mm/native_iso.h"
#include "mm/native_path.h"

static int read_sector(void *context, MMU32 sector, unsigned char *destination)
{
    return mm_native_input_read_at(context, mm_iso_sector_offset(sector), destination, MM_ISO_SECTOR_BYTES);
}

MMIsoResult mm_native_iso_open(MMNativeIsoImage *image, const char *path, int *size_error)
{
    const MMWide zero = {0U, 0};
    MMIsoResult result = MM_ISO_SHORT_IMAGE;
    *size_error = 0;
    if (!mm_native_input_open(&image->input, path))
    {
        MMWide size;
        /* Retain file-size diagnostics even if the open also failed. */
        *size_error = mm_native_path_file_size_utf8(path, &size);
        return result;
    }
    if (mm_native_input_range(&image->input, zero, image->input.length, &image->range))
        result = mm_iso_read_root(image->range.length, read_sector, &image->range, &image->root);
    if (result != MM_ISO_OK)
        mm_native_iso_close(image);
    return result;
}

void mm_native_iso_close(MMNativeIsoImage *image)
{
    const MMNativeIsoImage empty = {0};
    mm_native_input_close(&image->input);
    *image = empty;
}

MMIsoResult mm_native_iso_read_extent(const MMNativeIsoImage *image, MMU32 sector, MMU32 offset,
                                      void *destination, MMU32 count)
{
    const MMWide zero = {0U, 0};
    MMWide relative, length, position;
    MMNativeInputRange extent;
    relative.low = offset;
    relative.high = 0;
    length.low = count;
    length.high = 0;
    position = mm_wide_add(mm_iso_sector_offset(sector), relative);
    if (!mm_native_input_range(&image->input, position, length, &extent))
        return MM_ISO_EXTENT;
    return mm_native_input_read_at(&extent, zero, destination, count) ? MM_ISO_OK : MM_ISO_READ_FAILED;
}

MMIsoResult mm_native_iso_read_members_utf8(const char *path, const MMIsoMemberRequests *requests, size_t *failed,
                                           int *size_error)
{
    MMNativeIsoImage image = {0};
    MMIsoResult result = mm_native_iso_open(&image, path, size_error);
    if (result == MM_ISO_OK)
        result = mm_iso_read_members(image.range.length, mm_native_input_read_at, &image.range, &image.root,
                                     requests, failed);
    mm_native_iso_close(&image);
    return result;
}
