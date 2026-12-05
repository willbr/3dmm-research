/* DIB frame policy converted from Kauai dib_frame.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/dib_frame.h"
#include "mm/pixel_storage.h"
#include <string.h>

int mm_dib_info(const void *data, size_t available, MMDibInfo *info)
{
    const unsigned char *header = (const unsigned char *)data;
    MMU32 width, raw_height, depth, height, declared;
    MMI32 pitch;
    size_t bytes;
    if (!header || available < MM_DIB_RGB_HEADER_BYTES || mm_pixel_read(header, 0, 32) != MM_DIB_RGB_HEADER_BYTES)
        return 0;
    width = mm_pixel_read(header, 1, 32);
    raw_height = mm_pixel_read(header, 2, 32);
    depth = mm_pixel_read(header + 14, 0, 16);
    if (!width || width > 2147483647UL || !raw_height || raw_height == 0x80000000UL ||
        header[12] != 1 || header[13] || (depth != 24 && depth != 32) || mm_pixel_read(header, 4, 32) ||
        mm_pixel_read(header, 8, 32))
        return 0;
    height = raw_height & 0x80000000UL ? 0U - raw_height : raw_height;
    if (!mm_pixel_layout((MMI32)width, (MMI32)height, 32, 4, &pitch, &bytes) ||
        !mm_pixel_layout((MMI32)width, (MMI32)height, (MMI32)depth, 4, &pitch, &bytes))
        return 0;
    declared = mm_pixel_read(header, 5, 32);
    if (bytes > (size_t)-1 - MM_DIB_RGB_HEADER_BYTES || (declared && declared < bytes))
        return 0;

    info->width = (MMI32)width;
    info->height = (MMI32)height;
    info->depth = (MMI32)depth;
    info->pitch = pitch;
    info->bottom_up = (raw_height & 0x80000000UL) == 0;
    info->bytes = bytes + MM_DIB_RGB_HEADER_BYTES;
    return 1;
}

static void decode_rows(const unsigned char *pixels, const MMDibInfo *info, const MMPixelSurface *target)
{
    const unsigned char *row;
    unsigned char *output;
    MMI32 y, x, source_y;
    for (y = 0; y < info->height; ++y)
    {
        source_y = info->bottom_up ? info->height - y - 1 : y;
        row = pixels + (size_t)source_y * (size_t)info->pitch;
        output = (unsigned char *)target->pixels + (size_t)y * (size_t)target->pitch;
        if (info->depth == 32)
            memcpy(output, row, (size_t)info->width * 4);
        else
            for (x = 0; x < info->width; ++x)
                mm_pixel_write(output, x, 32, mm_pixel_read(row, x, 24));
    }
}

int mm_dib_decode(const void *data, size_t bytes, const MMPixelSurface *target)
{
    MMDibInfo info;
    if (!mm_dib_info(data, bytes, &info) || bytes < info.bytes || target->depth != 32 ||
        target->width != info.width || target->height != info.height || !mm_pixel_surface_valid(target))
        return 0;
    decode_rows((const unsigned char *)data + MM_DIB_RGB_HEADER_BYTES, &info, target);
    return 1;
}

int mm_dib_frame_read(MMDibFrame *frame, const void *data, size_t bytes)
{
    MMDibInfo info;
    MMDibFrame replacement = {0};
    if (!mm_dib_info(data, bytes, &info) || bytes < info.bytes ||
        !mm_pixel_buffer_init(&replacement.buffer, info.width, info.height, 32, 4))
        return 0;
    decode_rows((const unsigned char *)data + MM_DIB_RGB_HEADER_BYTES, &info, &replacement.buffer.surface);
    replacement.source_depth = info.depth;
    mm_dib_frame_reset(frame);
    *frame = replacement;
    return 1;
}

void mm_dib_frame_reset(MMDibFrame *frame)
{
    mm_pixel_buffer_reset(&frame->buffer);
    frame->source_depth = 0;
}
