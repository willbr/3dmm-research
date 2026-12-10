/* Licensed under the MIT License. */
#ifndef MM_ENGINE_ISO9660_H
#define MM_ENGINE_ISO9660_H
#include "wide.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C"
{
#endif

    enum
    {
        MM_ISO_SECTOR_BYTES = 2048,
        MM_ISO_NAME_MAX = 128
    };
#define MM_ISO_DIRECTORY_MAX_BYTES 16777216UL

    typedef enum MMIsoResult
    {
        MM_ISO_OK,
        MM_ISO_END,
        MM_ISO_SHORT_IMAGE,
        MM_ISO_READ_FAILED,
        MM_ISO_SIGNATURE,
        MM_ISO_SECTOR_SIZE,
        MM_ISO_TRUNCATED,
        MM_ISO_NO_PRIMARY,
        MM_ISO_RECORD,
        MM_ISO_ENDIAN,
        MM_ISO_EXTENT,
        MM_ISO_VERSION,
        MM_ISO_FILENAME
    } MMIsoResult;

    typedef struct MMIsoRecord
    {
        MMU32 sector, bytes;
        int directory;
        char name[MM_ISO_NAME_MAX + 1];
    } MMIsoRecord;

    /* Read exactly one logical sector. The caller retains the image. */
    typedef int (*MMIsoReadSector)(void *context, MMU32 sector, unsigned char *destination);

    int mm_iso_leaf(const char *name, size_t length);
    MMIsoResult mm_iso_read_root(MMWide image_bytes, MMIsoReadSector read_sector, void *context, MMIsoRecord *root);

    /* Start position at zero in the complete directory extent. Advances past a
     * named entry or to the end and skips padding and self/parent records.
     * Errors leave the position and result untouched. */
    MMIsoResult mm_iso_next_record(MMWide image_bytes, const unsigned char *data, size_t length, size_t *position,
                                   MMIsoRecord *record);

#ifdef __cplusplus
}
#endif
#endif
