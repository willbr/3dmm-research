/* Indexed bitmap files converted from Kauai mbmp.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_BITMAP_FILE_H
#define MM_ENGINE_BITMAP_FILE_H
#include "chunk_storage.h"
#include "types.h"
#ifdef __cplusplus
extern "C"
{
#endif
    enum
    {
        MM_BITMAP_PIXELS,
        MM_BITMAP_PALETTE
    };
    enum
    {
        MM_BITMAP_HEADER,
        MM_BITMAP_BITS,
        MM_BITMAP_COMPRESSION,
        MM_BITMAP_EMPTY,
        MM_BITMAP_SIZE,
        MM_BITMAP_COLOURS,
        MM_BITMAP_RLE
    };
    typedef struct MMBitmapHeader
    {
        MMI32 width, height, row_bytes, pixel_bytes, source_bytes, pixel_offset;
        MMU32 colours;
        int upside_down, rle;
    } MMBitmapHeader;
    typedef struct MMBitmapServices
    {
        void *context;
        void *(*open)(void *, void *filename), *(*create)(void *, void *filename);
        void (*release)(void *, void *);
        MMI32 (*size)(void *, void *file);
        int (*read)(void *, void *file, void *, MMI32 bytes, MMI32 offset);
        int (*write)(void *, void *file, const void *, MMI32 bytes, MMI32 offset);
        int (*allocate)(void *, MMI32 bytes, void **);
        void (*free_memory)(void *, void **);
        void *(*palette_create)(void *);
        void *(*palette_lock)(void *, void *palette);
        void (*palette_unlock)(void *, void *palette);
        void (*publish)(void *, int kind, void *);
        void (*dimensions)(void *, int valid, MMI32 width, MMI32 height, int upside_down);
        void (*warning)(void *, int reason), (*bad_bitmap)(void *);
        void (*make_temporary)(void *, void *file);
    } MMBitmapServices;
    /* Eight-bit BMP only. Rows/palette bytes retain original order; orientation is
     * reported separately. Palette admission/read is conditional on want_palette.
     * Failed open clears requested owner outputs but leaves dimensions untouched.
     * Other failures release partial owners and invalidate dimensions. Success
     * transfers requested pixel/palette ownership through publish. Callbacks must
     * not reenter or mutate the ongoing transaction. */
    int mm_bitmap_header(const unsigned char[54], MMI32 file_bytes, MMBitmapHeader *, int *reason);
    int mm_bitmap_rle8(const unsigned char *, MMI32 source_bytes, unsigned char *, MMI32 pixel_bytes,
                             MMI32 row_bytes, unsigned char transparent);
    int mm_bitmap_read(void *filename, int want_pixels, int want_palette, unsigned char transparent,
                             const MMBitmapServices *);
    int mm_bitmap_write(void *filename, const void *pixels, void *palette, MMI32 width, MMI32 height,
                              int flip_rows, const MMBitmapServices *);

    enum MMBitmapImportKind
    {
        MM_BITMAP_IMPORT_IMAGE,
        MM_BITMAP_IMPORT_MASK,
        MM_BITMAP_IMPORT_PALETTE
    };
    enum MMBitmapImportResult
    {
        MM_BITMAP_IMPORT_OK,
        MM_BITMAP_IMPORT_INPUT,
        MM_BITMAP_IMPORT_OUTPUT
    };
    typedef struct MMBitmapImportOptions
    {
        int kind;
        MMI32 x, y;
        unsigned char transparent;
    } MMBitmapImportOptions;
    struct MMMaskedServices;
    typedef struct MMBitmapImportHost
    {
        const MMBlockFileServices *files;
        /* Only allocate, free_memory, warning and bad_bitmap are used. */
        const MMBitmapServices *input;
        const struct MMMaskedServices *masked;
    } MMBitmapImportHost;
    /* Read a registered BMP, then publish its native masked bitmap or palette
     * payload. A null archive decodes the same resource without writing it. */
    int mm_bitmap_import_archive(const MMBitmapImportHost *, void *filename, const MMBitmapImportOptions *,
                                 const MMArchiveWriter *, MMChunkRecordKey, const MMArchivePayloadOptions *);

    struct MMMemoryHost;
    typedef struct MMBitmapImportDiagnostics
    {
        void *context;
        void (*warning)(void *, int reason);
        void (*bad_bitmap)(void *);
        void (*masked)(void *, int reason);
        const struct MMMemoryHost *memory;
    } MMBitmapImportDiagnostics;
    /* Import from a registered file using C-owned pixel and mask storage.
     * System is the native payload encoding. Diagnostics and their memory
     * size/failure hooks are optional and borrowed for this call. */
    int mm_bitmap_import_registered(const MMBlockFileServices *, MMU32 system, const MMBitmapImportDiagnostics *,
                                    void *filename, const MMBitmapImportOptions *, const MMArchiveWriter *,
                                    MMChunkRecordKey, const MMArchivePayloadOptions *);
#ifdef __cplusplus
}
#endif
#endif
