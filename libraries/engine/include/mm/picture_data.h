#ifndef MM_ENGINE_PICTURE_DATA_H
#define MM_ENGINE_PICTURE_DATA_H
#include "chunk_storage.h"
#include "pixel_raster.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { MM_PICTURE_HEADER_BYTES = 20 };

/* The loaded data owns the complete wire record in one host handle.
 * Zero-initialize before first use. The handle services are borrowed. */
typedef struct MMPictureData
{
    void *handle;
    const MMHandleServices *handles;
    MMU32 length;
    MMPixelRect bounds;
} MMPictureData;

/* Both header functions take the total record length, including payload.
 * A failed decode or encode leaves the output untouched. */
int mm_picture_header_decode(const unsigned char *, MMU32 length, int big_endian, MMPixelRect *);
int mm_picture_header_encode(unsigned char *, MMU32 length, int big_endian, const MMPixelRect *);

/* Publish a complete record on success. Failed reads, writes to staging
 * storage and allocations leave the previous owner intact. */
int mm_picture_data_read(MMPictureData *, const MMReadStream *, int big_endian, const MMHandleServices *);
int mm_picture_data_from_payload(MMPictureData *, const MMPixelRect *, const void *payload, MMU32 payload_length,
                                 int big_endian, const MMHandleServices *);
/* A null destination queries the payload size. A fill returns the number
 * of bytes written in the supplied capacity. */
typedef MMU32 (*MMPictureReadBits)(void *picture, void *destination, MMU32 capacity);
int mm_picture_data_capture(MMPictureData *, const MMPixelRect *, void *native, MMPictureReadBits,
                            int big_endian, const MMHandleServices *);
int mm_picture_data_write(const MMPictureData *, const MMStorageWriter *);
void mm_picture_data_clear(MMPictureData *);

enum MMPictureImportResult
{
    MM_PICTURE_IMPORT_OK,
    MM_PICTURE_IMPORT_INPUT,
    MM_PICTURE_IMPORT_OUTPUT
};
typedef struct MMPictureImportHost
{
    const MMHandleServices *handles;
    int big_endian;
    /* Return one owned native picture and its logical bounds on success. */
    void *(*open)(void *context, void *filename, MMPixelRect *);
    void (*release)(void *picture);
    MMPictureReadBits bits;
    void *context;
} MMPictureImportHost;
/* Capture once into C-owned storage and write the complete picture payload.
 * A null archive checks that the host can open the picture without capturing it. */
int mm_picture_import_archive(const MMPictureImportHost *, void *filename, const MMArchiveWriter *,
                              MMChunkRecordKey, const MMArchivePayloadOptions *);

#ifdef __cplusplus
}
#endif
#endif
