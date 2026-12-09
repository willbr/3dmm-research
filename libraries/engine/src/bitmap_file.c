/* Indexed bitmap files converted from Kauai mbmp.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/bitmap_file.h"
#include "mm/collections.h"
#include "mm/file_owner.h"
#include "mm/masked_bitmap.h"
#include "mm/memory.h"
#include "mm/wide.h"
#include <string.h>
enum { BMP_HEADER_BYTES = 54, PALETTE_ENTRIES = 256, PALETTE_ENTRY_BYTES = 4, PALETTE_ARRAY_HEADER = 12 };
static MMU32 word(const unsigned char *p, unsigned n)
{
    MMU32 v = 0;
    while (n)
        v = (v << 8) | p[--n];
    return v;
}
static void put(unsigned char *p, unsigned n, MMU32 v)
{
    while (n--)
    {
        *p++ = (unsigned char)v;
        v >>= 8;
    }
}
static int layout(MMI32 width, MMI32 height, MMI32 *row, MMI32 *bytes)
{
    if (width < 0 || width > 2147483644 || height < 0)
        return 0;
    *row = (width + 3) & ~3;
    if (*row && (MMU32)height > 0x7fffffffUL / (MMU32)*row)
        return 0;
    *bytes = *row * height;
    return 1;
}
int mm_bitmap_header(const unsigned char *b, MMI32 bytes, MMBitmapHeader *h, int *reason)
{
    MMU32 compression = word(b + 30, 4), image = word(b + 34, 4), offset = word(b + 10, 4);
    MMI32 height = mm_signed_word(word(b + 22, 4));
    *reason = MM_BITMAP_HEADER;
    if (bytes <= 54 || word(b, 2) != 0x4d42 || word(b + 2, 4) != (MMU32)bytes || offset < 54 ||
        offset >= (MMU32)bytes || word(b + 6, 2) || word(b + 8, 2) || word(b + 14, 4) != 40 ||
        word(b + 26, 2) != 1)
        return 0;
    *reason = MM_BITMAP_BITS;
    if (word(b + 28, 2) != 8)
        return 0;
    *reason = MM_BITMAP_COMPRESSION;
    h->rle = compression == 1;
    if ((compression != 0 && !h->rle) || (image != (MMU32)bytes - offset && (image || h->rle)))
        return 0;
    h->width = mm_signed_word(word(b + 18, 4));
    h->upside_down = height < 0;
    *reason = MM_BITMAP_EMPTY;
    if (height == (-2147483647 - 1) || h->width <= 0 || height == 0)
        return 0;
    h->height = height < 0 ? -height : height;
    if (!layout(h->width, h->height, &h->row_bytes, &h->pixel_bytes))
        return 0;
    *reason = MM_BITMAP_SIZE;
    if (!h->rle && image && image != (MMU32)h->pixel_bytes)
        return 0;
    h->source_bytes = (!h->rle && !image) ? h->pixel_bytes : (MMI32)image;
    h->pixel_offset = (MMI32)offset;
    h->colours = word(b + 46, 4);
    return 1;
}
int mm_bitmap_rle8(const unsigned char *src, MMI32 count, unsigned char *dst, MMI32 bytes,
                         MMI32 row, unsigned char transparent)
{
    MMI32 at = 0, pos = 0, x = 0, n, padded, dx, dy;
    unsigned char code;
    if (count < 0 || bytes < 0 || row <= 0 || !src || (bytes && !dst))
        return 0;
    for (;;)
    {
        if (count - at < 2)
            return 0;
        code = src[at++];
        n = src[at++];
        if (code)
        {
            if (code > bytes - pos || code > row - x)
                return 0;
            memset(dst + pos, n, code);
            pos += code;
            x += code;
            continue;
        }
        if (n == 0)
        {
            if (row - x > bytes - pos)
                return 0;
            if (row > x)
                memset(dst + pos, transparent, row - x);
            pos += row - x;
            x = 0;
        }
        else if (n == 1)
        {
            if (bytes > pos)
                memset(dst + pos, transparent, bytes - pos);
            return 1;
        }
        else if (n == 2)
        {
            if (count - at < 2)
                return 0;
            dx = src[at++];
            dy = src[at++];
            if (dx > row - x || dx > bytes - pos || dy > (bytes - pos - dx) / row)
                return 0;
            n = dx + row * dy;
            if (n)
                memset(dst + pos, transparent, n);
            pos += n;
            x += dx;
        }
        else
        {
            padded = (n + 1) & ~1;
            if (padded > count - at || n > bytes - pos || n > row - x)
                return 0;
            memcpy(dst + pos, src + at, n);
            pos += n;
            at += padded;
            x += n;
        }
    }
}
static int read_header(const MMReadStream *stream, MMBitmapHeader *h, const MMBitmapServices *s)
{
    unsigned char header[BMP_HEADER_BYTES];
    int reason;
    if (stream->length <= BMP_HEADER_BYTES || stream->length > 0x7fffffffUL ||
        !mm_read_exact(stream, 0, header, sizeof(header)))
        return 0;
    if (mm_bitmap_header(header, (MMI32)stream->length, h, &reason))
        return 1;
    s->warning(s->context, reason);
    return 0;
}

static int palette_allowed(const MMBitmapHeader *h, const MMBitmapServices *s)
{
    if (!h->colours || h->colours == PALETTE_ENTRIES)
        return 1;
    s->warning(s->context, MM_BITMAP_COLOURS);
    return 0;
}

static int read_palette(const MMReadStream *stream, void *palette)
{
    return mm_read_exact(stream, BMP_HEADER_BYTES, palette, PALETTE_ENTRIES * PALETTE_ENTRY_BYTES);
}

static int read_pixels(const MMReadStream *stream, const MMBitmapHeader *h, unsigned char transparent,
                       const MMBitmapServices *s, void **pixels)
{
    void *source = NULL;
    if (h->rle)
    {
        int ok = 0;
        if (!s->allocate(s->context, h->source_bytes, &source))
            return 0;
        if (mm_read_exact(stream, h->pixel_offset, source, h->source_bytes) &&
            s->allocate(s->context, h->pixel_bytes, pixels))
        {
            if (s->publish)
                s->publish(s->context, MM_BITMAP_PIXELS, *pixels);
            ok = mm_bitmap_rle8(source, h->source_bytes, *pixels, h->pixel_bytes, h->row_bytes, transparent);
        }
        s->free_memory(s->context, &source);
        if (!ok)
            s->warning(s->context, MM_BITMAP_RLE);
        return ok;
    }
    if (!s->allocate(s->context, h->pixel_bytes, pixels))
        return 0;
    if (s->publish)
        s->publish(s->context, MM_BITMAP_PIXELS, *pixels);
    if (mm_read_exact(stream, h->pixel_offset, *pixels, h->pixel_bytes))
        return 1;
    s->free_memory(s->context, pixels);
    if (s->publish)
        s->publish(s->context, MM_BITMAP_PIXELS, NULL);
    return 0;
}

typedef struct BitmapFile
{
    void *token;
    const MMBitmapServices *services;
} BitmapFile;

static int bitmap_file_read(void *context, MMU32 offset, void *out, size_t bytes)
{
    BitmapFile *file = context;
    const MMBitmapServices *s = file->services;
    return s->read(s->context, file->token, out, (MMI32)bytes, (MMI32)offset);
}
int mm_bitmap_read(void *filename, int want_pixels, int want_palette, unsigned char transparent,
                         const MMBitmapServices *s)
{
    BitmapFile file;
    MMReadStream stream = {NULL, 0, bitmap_file_read};
    void *pixels = NULL, *palette = NULL, *data;
    MMBitmapHeader h;
    MMI32 bytes;
    int ok;
    if (want_pixels)
        s->publish(s->context, MM_BITMAP_PIXELS, NULL);
    if (want_palette)
        s->publish(s->context, MM_BITMAP_PALETTE, NULL);
    file.token = s->open(s->context, filename);
    if (!file.token)
        return 0;
    file.services = s;
    bytes = s->size(s->context, file.token);
    stream.context = &file;
    if (bytes > 0)
        stream.length = (MMU32)bytes;
    if (!read_header(&stream, &h, s))
        goto fail;
    if (want_palette)
    {
        if (!palette_allowed(&h, s))
            goto fail;
        palette = s->palette_create(s->context);
        if (!palette)
            goto fail;
        s->publish(s->context, MM_BITMAP_PALETTE, palette);
        data = s->palette_lock(s->context, palette);
        ok = read_palette(&stream, data);
        s->palette_unlock(s->context, palette);
        if (!ok)
            goto fail;
    }
    if (want_pixels && !read_pixels(&stream, &h, transparent, s, &pixels))
        goto fail;
    s->dimensions(s->context, 1, h.width, h.height, h.upside_down);
    s->release(s->context, file.token);
    return 1;
fail:
    s->bad_bitmap(s->context);
    /* Original malformed-RLE failures discarded this pointer without freeing it. */
    s->free_memory(s->context, &pixels);
    if (want_pixels)
        s->publish(s->context, MM_BITMAP_PIXELS, NULL);
    if (palette)
        s->release(s->context, palette);
    if (want_palette)
        s->publish(s->context, MM_BITMAP_PALETTE, NULL);
    s->dimensions(s->context, 0, 0, 0, 0);
    s->release(s->context, file.token);
    return 0;
}
int mm_bitmap_write(void *filename, const void *pixels, void *palette, MMI32 width, MMI32 height,
                          int flip, const MMBitmapServices *s)
{
    unsigned char header[54];
    MMI32 row, n, at = 1078, y;
    void *file, *data;
    int ok = 0;
    if (!layout(width, height, &row, &n) || n > 2147482569 || (n && !pixels))
        return 0;
    memset(header, 0, sizeof(header));
    put(header, 2, 0x4d42);
    put(header + 2, 4, (MMU32)n + 1078);
    put(header + 10, 4, 1078);
    put(header + 14, 4, 40);
    put(header + 18, 4, (MMU32)width);
    put(header + 22, 4, (MMU32)height);
    put(header + 26, 2, 1);
    put(header + 28, 2, 8);
    put(header + 46, 4, 256);
    put(header + 50, 4, 256);
    file = s->create(s->context, filename);
    if (!file)
        return 0;
    if (!s->write(s->context, file, header, 54, 0))
        goto done;
    data = s->palette_lock(s->context, palette);
    ok = s->write(s->context, file, data, 1024, 54);
    s->palette_unlock(s->context, palette);
    if (!ok)
        goto done;
    if (flip)
    {
        ok = 1;
        if (row)
            for (y = height; y > 0 && ok;)
            {
                --y;
                ok = s->write(s->context, file, (const unsigned char *)pixels + y * row, row, at);
                at += row;
            }
    }
    else
        ok = s->write(s->context, file, pixels, n, 1078);
done:
    if (!ok)
        s->make_temporary(s->context, file);
    s->release(s->context, file);
    return ok;
}

typedef struct BitmapImport
{
    MMMaskedBitmap bitmap;
    const MMMaskedServices *services;
} BitmapImport;

static int write_masked_import(void *context, const MMStorageWriter *writer)
{
    BitmapImport *bitmap = context;
    return mm_masked_write(&bitmap->bitmap, writer, bitmap->services);
}

static int write_palette_import(void *context, const MMStorageWriter *writer)
{
    return writer->write_at(writer->context, 0, context, writer->length);
}

int mm_bitmap_import_archive(const MMBitmapImportHost *host, void *filename, const MMBitmapImportOptions *bitmap,
                             const MMArchiveWriter *archive, MMChunkRecordKey key,
                             const MMArchivePayloadOptions *options)
{
    MMBlockFileView file;
    MMReadStream stream;
    MMBitmapHeader header;
    MMBitmapServices input = *host->input;
    BitmapImport output = {{0}, NULL};
    unsigned char palette[PALETTE_ARRAY_HEADER + PALETTE_ENTRIES * PALETTE_ENTRY_BYTES];
    const int palette_only = bitmap->kind == MM_BITMAP_IMPORT_PALETTE;
    void *pixels = NULL;
    int ready, result;
    if (bitmap->kind != MM_BITMAP_IMPORT_IMAGE && bitmap->kind != MM_BITMAP_IMPORT_MASK && !palette_only)
        return MM_BITMAP_IMPORT_INPUT;
    file.files = host->files;
    file.extent.offset = 0;
    file.extent.file = mm_block_file_open(file.files, filename, MM_FILE_DENY_WRITE, 0);
    if (!file.extent.file)
        return MM_BITMAP_IMPORT_INPUT;

    input.publish = NULL;
    ready = mm_block_file_size(file.files, file.extent.file, &file.extent.length) &&
            mm_block_file_reader(&file, &stream) == MM_DATA_OK && read_header(&stream, &header, &input);
    if (ready)
        ready = palette_only ? palette_allowed(&header, &input) && read_palette(&stream, palette + PALETTE_ARRAY_HEADER) :
                               read_pixels(&stream, &header, bitmap->transparent, &input, &pixels);
    file.files->release(file.files->context, file.extent.file);
    if (!ready)
    {
        input.bad_bitmap(input.context);
        input.free_memory(input.context, &pixels);
        return MM_BITMAP_IMPORT_INPUT;
    }

    if (palette_only)
    {
        MMCollectionHeader wire = {0};
        if (!archive)
            return MM_BITMAP_IMPORT_OK;
        wire.kind = MM_COLLECTION_ARRAY;
        wire.big_endian = host->masked->host_big_endian;
        wire.system = host->masked->system;
        wire.width = PALETTE_ENTRY_BYTES;
        wire.count = PALETTE_ENTRIES;
        if (mm_collection_header_write(&wire, palette, PALETTE_ARRAY_HEADER) != MM_STORAGE_OK ||
            mm_archive_write_payload(archive, key, sizeof(palette), options, write_palette_import, palette) != MM_CHUNK_OK)
            return MM_BITMAP_IMPORT_OUTPUT;
        return MM_BITMAP_IMPORT_OK;
    }
    else
    {
        MMMaskedRect rect;
        unsigned flags = bitmap->kind == MM_BITMAP_IMPORT_MASK ? 2 : 0;
        if (!header.upside_down)
            flags |= 1;
        rect.left = rect.top = 0;
        rect.right = header.width;
        rect.bottom = header.height;
        output.services = host->masked;
        ready = mm_masked_init(&output.bitmap, pixels, header.row_bytes, header.height, &rect,
                               bitmap->x, bitmap->y, bitmap->transparent, flags, 0, output.services);
        input.free_memory(input.context, &pixels);
        if (!ready)
            return MM_BITMAP_IMPORT_INPUT;
    }

    result = MM_BITMAP_IMPORT_OK;
    if (archive && mm_archive_write_payload(archive, key, (MMU32)output.bitmap.bytes, options,
                                           write_masked_import, &output) != MM_CHUNK_OK)
        result = MM_BITMAP_IMPORT_OUTPUT;
    mm_masked_dispose(&output.bitmap, output.services);
    return result;
}

typedef struct RegisteredBitmapImport
{
    MMFixedMemory memory;
    const MMBitmapImportDiagnostics *diagnostics;
    MMMemoryHost memory_diagnostics;
} RegisteredBitmapImport;

static const MMMemoryLayout bitmap_memory = {0, 0, MM_FIXED_MEMORY_LIMIT, 0, 0};

static int allocate_registered_pixels(void *context, MMI32 bytes, void **out)
{
    RegisteredBitmapImport *binding = context;
    return mm_fixed_allocate(&binding->memory, &bitmap_memory, &binding->memory_diagnostics, NULL, out,
                             (MMU32)bytes, 0, 0);
}

static void free_registered_pixels(void *context, void **pixels)
{
    (void)context;
    mm_fixed_free(&bitmap_memory, NULL, NULL, pixels);
}

static void registered_bitmap_warning(void *context, int reason)
{
    const MMBitmapImportDiagnostics *diagnostics = ((const RegisteredBitmapImport *)context)->diagnostics;
    if (diagnostics && diagnostics->warning)
        diagnostics->warning(diagnostics->context, reason);
}

static void registered_bitmap_failure(void *context)
{
    const MMBitmapImportDiagnostics *diagnostics = ((const RegisteredBitmapImport *)context)->diagnostics;
    if (diagnostics && diagnostics->bad_bitmap)
        diagnostics->bad_bitmap(diagnostics->context);
}

static void registered_masked_issue(void *context, int reason)
{
    const MMBitmapImportDiagnostics *diagnostics = ((const RegisteredBitmapImport *)context)->diagnostics;
    if (diagnostics && diagnostics->masked)
        diagnostics->masked(diagnostics->context, reason);
}

int mm_bitmap_import_registered(const MMBlockFileServices *files, MMU32 system,
                                const MMBitmapImportDiagnostics *diagnostics, void *filename,
                                const MMBitmapImportOptions *bitmap, const MMArchiveWriter *archive,
                                MMChunkRecordKey key, const MMArchivePayloadOptions *options)
{
    RegisteredBitmapImport binding = {0};
    MMBitmapServices input = {0};
    MMMaskedServices masked = {0};
    MMBitmapImportHost host;

    binding.diagnostics = diagnostics;
    if (diagnostics && diagnostics->memory)
    {
        binding.memory_diagnostics.context = diagnostics->memory->context;
        binding.memory_diagnostics.too_large = diagnostics->memory->too_large;
        binding.memory_diagnostics.failed = diagnostics->memory->failed;
    }
    input.context = &binding;
    input.allocate = allocate_registered_pixels;
    input.free_memory = free_registered_pixels;
    input.warning = registered_bitmap_warning;
    input.bad_bitmap = registered_bitmap_failure;
    masked.context = &binding;
    masked.host_big_endian = mm_masked_native_big_endian();
    masked.system = system;
    masked.allocate = allocate_registered_pixels;
    masked.free_memory = free_registered_pixels;
    masked.diagnostic = registered_masked_issue;
    host.files = files;
    host.input = &input;
    host.masked = &masked;
    return mm_bitmap_import_archive(&host, filename, bitmap, archive, key, options);
}
