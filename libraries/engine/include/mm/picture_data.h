#ifndef MM_ENGINE_PICTURE_DATA_H
#define MM_ENGINE_PICTURE_DATA_H
#include "block_io.h"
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
int mm_picture_data_write(const MMPictureData *, const MMStorageWriter *);
void mm_picture_data_clear(MMPictureData *);

#ifdef __cplusplus
}
#endif
#endif
