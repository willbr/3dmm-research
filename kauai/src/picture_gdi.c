/* Metafile operations moved from Kauai gfxwin.cpp and picwin.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "picture_gdi.h"
#include "mm/file_owner.h"
#include "mm/wide.h"
#include <string.h>
#include <windows.h>

static RECT native_rect(const MMPixelRect *rectangle)
{
    RECT rect;
    rect.left = rectangle->left;
    rect.top = rectangle->top;
    rect.right = rectangle->right;
    rect.bottom = rectangle->bottom;
    return rect;
}

void *mm_gdi_metafile_begin(const MMPixelRect *bounds)
{
    /* The recording frame is specified in hundredths of a millimetre.
     * Keep the original null frame and mark bounds in logical coordinates. */
    HDC recording = CreateEnhMetaFile(NULL, NULL, NULL, NULL);
    if (recording)
    {
        RECT rect = native_rect(bounds);
        rect.right = mm_signed_word((MMU32)bounds->right + 1U);
        rect.bottom = mm_signed_word((MMU32)bounds->bottom + 1U);
        FillRect(recording, &rect, (HBRUSH)GetStockObject(NULL_BRUSH));
    }
    return recording;
}

void *mm_gdi_metafile_finish(void *recording)
{
    return recording ? CloseEnhMetaFile((HDC)recording) : NULL;
}

void mm_gdi_metafile_discard(void *recording)
{
    mm_gdi_metafile_release(mm_gdi_metafile_finish(recording));
}

void mm_gdi_metafile_release(void *picture)
{
    if (picture)
        DeleteEnhMetaFile((HENHMETAFILE)picture);
}

void *mm_gdi_metafile_open_emf(const void *path, unsigned path_unit)
{
    if (path && path_unit == 1)
        return GetEnhMetaFileA((LPCSTR)path);
    if (path && path_unit == 2)
        return GetEnhMetaFileW((LPCWSTR)path);
    return NULL;
}

static MMU32 little_word(const unsigned char *bytes)
{
    return (MMU32)bytes[0] | ((MMU32)bytes[1] << 8);
}

static MMU32 little_dword(const unsigned char *bytes)
{
    return little_word(bytes) | (little_word(bytes + 2) << 16);
}

void *mm_gdi_metafile_open_wmf(const MMReadStream *stream, const MMStorageAllocator *allocator)
{
    enum { HEADER_BYTES = 18, PLACEABLE_BYTES = 22 };
    unsigned char header[HEADER_BYTES];
    MMU32 offset, words, bytes;
    MMCollectionStorage storage;
    HENHMETAFILE picture = NULL;
    unsigned char *payload;

    if (!mm_read_exact(stream, 0, header, 4))
        return NULL;
    /* Legacy conversion derives bounds from the converted EMF. Skip the
     * placeable header without passing its bounds or mapping mode to GDI. */
    offset = little_dword(header) == 0x9AC6CDD7UL ? PLACEABLE_BYTES : 0;
    if (!mm_read_exact(stream, offset, header, sizeof(header)) ||
        little_word(header + 2) != HEADER_BYTES / 2 || little_word(header + 4) < 0x0300)
        return NULL;
    words = little_dword(header + 6);
    if (words <= HEADER_BYTES / 2 || words >= MM_STORAGE_LIMIT / 2)
        return NULL;
    bytes = words * 2;
    if (bytes > stream->length - offset || mm_storage_init(&storage, allocator) != MM_STORAGE_OK ||
        mm_storage_resize_exact(&storage, 0, bytes, MM_STORAGE_NORMAL) != MM_STORAGE_OK)
        return NULL;

    payload = storage.buffers[0].data;
    memcpy(payload, header, sizeof(header));
    if (mm_read_exact(stream, offset + HEADER_BYTES, payload + HEADER_BYTES, bytes - HEADER_BYTES))
        picture = SetWinMetaFileBits(bytes, payload, NULL, NULL);
    mm_storage_dispose(&storage);
    return picture;
}

void *mm_gdi_metafile_open_file(MMFilenameValue *name, const MMBlockFileServices *files,
                                const MMStorageAllocator *allocator, MMPixelRect *bounds)
{
    void *picture = NULL;
    if (!name || !name->state || !bounds)
        return NULL;
    switch (name->state->type)
    {
    case MM_GDI_METAFILE_WMF:
    {
        MMBlockFileView file;
        MMReadStream stream;
        file.files = files;
        if (!mm_block_file_open_extent(files, name, MM_FILE_DENY_WRITE, &file.extent))
            return NULL;
        if (mm_block_file_reader(&file, &stream) == MM_DATA_OK)
            picture = mm_gdi_metafile_open_wmf(&stream, allocator);
        files->release(files->context, file.extent.file);
        break;
    }
    case MM_GDI_METAFILE_EMF:
        if (name->path.buffer)
            picture = mm_gdi_metafile_open_emf((const unsigned char *)name->path.buffer + name->path.unit,
                                               name->path.unit);
        break;
    default:
        return NULL;
    }
    if (picture && !mm_gdi_metafile_bounds(picture, bounds))
    {
        mm_gdi_metafile_release(picture);
        return NULL;
    }
    return picture;
}

static void *open_registered_metafile(void *context, void *name, MMPixelRect *bounds)
{
    return mm_gdi_metafile_open_file(name, context, NULL, bounds);
}

MMPictureImportHost mm_gdi_metafile_import_host(const MMBlockFileServices *files)
{
    MMPictureImportHost host;
    host.handles = mm_chunk_handle_services();
    host.big_endian = 0;
    host.open = open_registered_metafile;
    host.release = mm_gdi_metafile_release;
    host.bits = mm_gdi_metafile_bits;
    host.context = (void *)files;
    return host;
}

void *mm_gdi_metafile_from_bits(const void *bytes, MMU32 length)
{
    return bytes && length ? SetEnhMetaFileBits(length, (const BYTE *)bytes) : NULL;
}

MMU32 mm_gdi_metafile_bits(void *picture, void *bytes, MMU32 capacity)
{
    return GetEnhMetaFileBits((HENHMETAFILE)picture, capacity, (BYTE *)bytes);
}

static MMI32 frame_points(MMI32 value)
{
    const MMU32 magnitude = value < 0 ? 0U - (MMU32)value : (MMU32)value;
    const MMU32 points = mm_pixel_muldiv(magnitude, 72, 2540);
    return mm_signed_word(value < 0 ? 0U - points : points);
}

int mm_gdi_metafile_bounds(void *picture, MMPixelRect *bounds)
{
    ENHMETAHEADER header;
    if (GetEnhMetaFileHeader((HENHMETAFILE)picture, sizeof(header), &header) <
        offsetof(ENHMETAHEADER, rclFrame) + sizeof(header.rclFrame))
        return 0;
    bounds->left = frame_points(header.rclFrame.left);
    bounds->top = frame_points(header.rclFrame.top);
    bounds->right = frame_points(header.rclFrame.right);
    bounds->bottom = frame_points(header.rclFrame.bottom);
    return 1;
}

int mm_gdi_metafile_play(void *native_dc, void *picture, const MMPixelRect *destination)
{
    HDC dc = (HDC)native_dc;
    RECT rect = native_rect(destination);
    int saved = SaveDC(dc);
    if (!saved)
        return 0;
    PlayEnhMetaFile(dc, (HENHMETAFILE)picture, &rect);
    RestoreDC(dc, saved);
    return 1;
}
