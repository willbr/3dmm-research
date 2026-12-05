/* Picture envelope policy moved from Kauai picture_data.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/picture_data.h"
#include "mm/wide.h"
#include <string.h>

static MMU32 read_word(const unsigned char *bytes, int big_endian)
{
    MMU32 value = 0;
    unsigned index;
    for (index = 0; index < 4; ++index)
        value |= (MMU32)bytes[index] << (8 * (big_endian ? 3 - index : index));
    return value;
}

static void write_word(unsigned char *bytes, MMU32 value, int big_endian)
{
    unsigned index;
    for (index = 0; index < 4; ++index)
        bytes[index] = (unsigned char)(value >> (8 * (big_endian ? 3 - index : index)));
}

static int valid_length(MMU32 length)
{
    return length > MM_PICTURE_HEADER_BYTES && length <= MM_STORAGE_LIMIT;
}

static int valid_bounds(const MMPixelRect *bounds)
{
    return bounds->left < bounds->right && bounds->top < bounds->bottom;
}

int mm_picture_header_decode(const unsigned char *header, MMU32 length, int big_endian, MMPixelRect *bounds)
{
    MMPixelRect decoded;
    if (!header || !bounds || !valid_length(length) || read_word(header + 16, big_endian) != length)
        return 0;
    decoded.left = mm_signed_word(read_word(header, big_endian));
    decoded.top = mm_signed_word(read_word(header + 4, big_endian));
    decoded.right = mm_signed_word(read_word(header + 8, big_endian));
    decoded.bottom = mm_signed_word(read_word(header + 12, big_endian));
    if (!valid_bounds(&decoded))
        return 0;
    *bounds = decoded;
    return 1;
}

int mm_picture_header_encode(unsigned char *header, MMU32 length, int big_endian, const MMPixelRect *bounds)
{
    if (!header || !bounds || !valid_length(length) || !valid_bounds(bounds))
        return 0;
    write_word(header, (MMU32)bounds->left, big_endian);
    write_word(header + 4, (MMU32)bounds->top, big_endian);
    write_word(header + 8, (MMU32)bounds->right, big_endian);
    write_word(header + 12, (MMU32)bounds->bottom, big_endian);
    write_word(header + 16, length, big_endian);
    return 1;
}

void mm_picture_data_clear(MMPictureData *picture)
{
    static const MMPictureData empty = {0};
    if (picture->handle)
        picture->handles->release(picture->handles->context, picture->handle);
    *picture = empty;
}

static int allocate_record(MMPictureData *record, MMU32 length, const MMHandleServices *handles)
{
    if (!handles || !handles->allocate || !handles->release || !handles->lock || !handles->unlock ||
        !handles->allocate(handles->context, length, &record->handle))
        return 0;
    record->handles = handles;
    record->length = length;
    return 1;
}

int mm_picture_data_read(MMPictureData *picture, const MMReadStream *input, int big_endian,
                         const MMHandleServices *handles)
{
    MMPictureData staged = {0};
    unsigned char *bytes;
    int success = 0;
    if (!picture || !input || !valid_length(input->length) || !allocate_record(&staged, input->length, handles))
        return 0;
    bytes = handles->lock(handles->context, staged.handle);
    if (bytes)
    {
        success = mm_read_exact(input, 0, bytes, staged.length) &&
                  mm_picture_header_decode(bytes, staged.length, big_endian, &staged.bounds);
        handles->unlock(handles->context, staged.handle);
    }
    if (!success)
    {
        mm_picture_data_clear(&staged);
        return 0;
    }
    mm_picture_data_clear(picture);
    *picture = staged;
    return 1;
}

int mm_picture_data_from_payload(MMPictureData *picture, const MMPixelRect *bounds, const void *payload,
                                 MMU32 payload_length, int big_endian, const MMHandleServices *handles)
{
    MMPictureData staged = {0};
    unsigned char header[MM_PICTURE_HEADER_BYTES], *bytes;
    MMU32 length;
    if (!picture || !payload || payload_length > MM_STORAGE_LIMIT - MM_PICTURE_HEADER_BYTES)
        return 0;
    length = payload_length + MM_PICTURE_HEADER_BYTES;
    if (!mm_picture_header_encode(header, length, big_endian, bounds) || !allocate_record(&staged, length, handles))
        return 0;
    bytes = handles->lock(handles->context, staged.handle);
    if (!bytes)
    {
        mm_picture_data_clear(&staged);
        return 0;
    }
    memcpy(bytes, header, sizeof(header));
    memcpy(bytes + sizeof(header), payload, payload_length);
    handles->unlock(handles->context, staged.handle);
    staged.bounds = *bounds;
    mm_picture_data_clear(picture);
    *picture = staged;
    return 1;
}

int mm_picture_data_write(const MMPictureData *picture, const MMStorageWriter *output)
{
    const MMHandleServices *handles;
    const void *bytes;
    int success;
    if (!picture || !picture->handle || !output || !output->write_at || output->length != picture->length)
        return 0;
    handles = picture->handles;
    bytes = handles->lock(handles->context, picture->handle);
    if (!bytes)
        return 0;
    success = output->write_at(output->context, 0, bytes, picture->length);
    handles->unlock(handles->context, picture->handle);
    return success;
}
