/* Licensed under the MIT License. */
#ifndef MM_ENGINE_NATIVE_ISO_H
#define MM_ENGINE_NATIVE_ISO_H
#include "iso9660.h"
#include "native_input.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMNativeIsoImage
{
    MMNativeInput input;
    MMNativeInputRange range;
    MMIsoRecord root;
} MMNativeIsoImage;

/* Start with a zero-initialized owner and keep it in place until close.
 * Success holds an open image and its root. Failure releases the input.
 * Report any native path size error separately from the ISO status. */
MMIsoResult mm_native_iso_open(MMNativeIsoImage *image, const char *path, int *size_error);
void mm_native_iso_close(MMNativeIsoImage *image);

/* Read exactly count bytes at offset from sector. Return MM_ISO_EXTENT
 * for a read beyond the measured image, MM_ISO_READ_FAILED for I/O. */
MMIsoResult mm_native_iso_read_extent(const MMNativeIsoImage *image, MMU32 sector, MMU32 offset,
                                      void *destination, MMU32 count);

/* Open the image by path, service member requests, and always close before
 * returning. Size errors follow mm_native_iso_open's diagnostic contract. */
MMIsoResult mm_native_iso_read_members_utf8(const char *path, const MMIsoMemberRequests *requests, size_t *failed,
                                           int *size_error);

#ifdef __cplusplus
}
#endif
#endif
