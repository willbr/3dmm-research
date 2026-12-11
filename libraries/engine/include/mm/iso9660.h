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
        MM_ISO_FILENAME,
        MM_ISO_MEMORY,
        MM_ISO_DIRECTORY_SIZE,
        MM_ISO_DIRECTORY_ENTRIES,
        MM_ISO_REQUEST_NAME,
        MM_ISO_REQUEST_FILE
    } MMIsoResult;

    /* Borrow the diagnostic for an ISO decoder result. Memory failures use
     * the calling application's allocation diagnostic. */
    const char *mm_iso_decode_error(MMIsoResult result);

    typedef struct MMIsoRecord
    {
        MMU32 sector, bytes;
        int directory;
        char name[MM_ISO_NAME_MAX + 1];
    } MMIsoRecord;

    /* Read exactly one logical sector. The caller retains the image. */
    typedef int (*MMIsoReadSector)(void *context, MMU32 sector, unsigned char *destination);
    /* Read exactly count bytes at a bounded image offset. */
    typedef int (*MMIsoReadAt)(void *context, MMWide offset, void *destination, size_t count);

    int mm_iso_leaf(const char *name, size_t length);
    int mm_iso_compare_names(const char *left, const char *right);
    MMWide mm_iso_sector_offset(MMU32 sector);
    MMIsoResult mm_iso_read_root(MMWide image_bytes, MMIsoReadSector read_sector, void *context, MMIsoRecord *root);

    /* Start position at zero in the complete directory extent. Advances past a
     * named entry or to the end and skips padding and self/parent records.
     * Errors leave the position and result untouched. */
    MMIsoResult mm_iso_next_record(MMWide image_bytes, const unsigned char *data, size_t length, size_t *position,
                                   MMIsoRecord *record);

    typedef struct MMIsoDirectory MMIsoDirectory;

    /* The extent comes from a decoded directory record. Reads and admission must
     * finish before publication, and a failure leaves the output untouched. */
    MMIsoResult mm_iso_read_directory(MMWide image_bytes, MMIsoReadAt read_at, void *context, const MMIsoRecord *record,
                                      MMIsoDirectory **directory);
    void mm_iso_directory_destroy(MMIsoDirectory *directory);
    size_t mm_iso_directory_count(const MMIsoDirectory *directory);
    /* Borrowed until the directory is destroyed. Order matches the disc. */
    const MMIsoRecord *mm_iso_directory_at(const MMIsoDirectory *directory, size_t index);
    const MMIsoRecord *mm_iso_find_folder(const MMIsoDirectory *directory, const char *name, size_t length);
    /* A null directory denotes a missing folder. Validate the requested leaf
     * first, then require a nonempty regular member within the importer budget. */
    MMIsoResult mm_iso_select_file(const MMIsoDirectory *directory, const char *name, size_t length,
                                   const MMIsoRecord **record);

    typedef struct MMIsoMemberRequests
    {
        const char *directory;
        size_t directory_length, count;
        void *context;
        const char *(*name_at)(void *, size_t index, size_t *length);
        /* Return storage for the admitted member, or NULL if allocation failed. */
        void *(*buffer_at)(void *, size_t index, size_t bytes);
    } MMIsoMemberRequests;

    /* Read the root and named folder, then select and read each requested
     * file before advancing. The caller discards staged buffers on failure.
     * Write failed_request only for a failure on a particular request. */
    MMIsoResult mm_iso_read_members(MMWide image_bytes, MMIsoReadAt read_at, void *context,
        const MMIsoRecord *root_record, const MMIsoMemberRequests *, size_t *failed_request);

#ifdef __cplusplus
}
#endif
#endif
