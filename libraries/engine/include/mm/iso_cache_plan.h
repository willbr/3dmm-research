/* Licensed under the MIT License. */
#ifndef MM_ENGINE_ISO_CACHE_PLAN_H
#define MM_ENGINE_ISO_CACHE_PLAN_H
#include "iso9660.h"

#ifdef __cplusplus
extern "C"
{
#endif

    typedef enum MMIsoCacheFolder
    {
        MM_ISO_CACHE_SKIP,
        MM_ISO_CACHE_PRODUCT,
        MM_ISO_CACHE_SAMPLES,
        MM_ISO_CACHE_SETUP,
        MM_ISO_CACHE_SUPPORT
    } MMIsoCacheFolder;

    typedef enum MMIsoCacheResult
    {
        MM_ISO_CACHE_OK,
        MM_ISO_CACHE_MEMORY,
        MM_ISO_CACHE_DUPLICATE,
        MM_ISO_CACHE_BAD_SUPPLEMENT,
        MM_ISO_CACHE_SUPPLEMENT_CONFLICT
    } MMIsoCacheResult;

    typedef struct MMIsoCachePlan MMIsoCachePlan;

    typedef struct MMIsoCacheSupplement
    {
        const char *name;
        size_t name_length;
        const unsigned char *data;
        size_t bytes;
    } MMIsoCacheSupplement;

    typedef struct MMIsoCacheFile
    {
        char path[241];
        MMU32 sector;
        size_t bytes;
        const unsigned char *data;
    } MMIsoCacheFile;

    MMIsoCachePlan *mm_iso_cache_plan_create(int lowercase_product);
    void mm_iso_cache_plan_destroy(MMIsoCachePlan *plan);
    MMIsoCacheFolder mm_iso_cache_folder(const MMIsoRecord *folder);
    MMIsoCacheResult mm_iso_cache_add_file(MMIsoCachePlan *plan, MMIsoCacheFolder folder, const MMIsoRecord *file);
    /* Returns the first required product filename missing from the plan, or NULL. */
    const char *mm_iso_cache_missing_file(const MMIsoCachePlan *plan);

    typedef struct MMIsoCacheScanResult
    {
        MMIsoResult directory;
        MMIsoCacheResult cache;
        const char *missing_file;
    } MMIsoCacheScanResult;

    /* Read the root and selected directories in disc order. Report the first
     * directory or cache error, then check the required files after a complete
     * scan. Publish the owned plan only on success. */
    MMIsoCacheScanResult mm_iso_cache_scan_disc(int lowercase_product, MMWide image_bytes, MMIsoReadAt read_at,
        void *context, const MMIsoRecord *root_record, MMIsoCachePlan **out);

    /* Finish once after adding disc files and checking required product files.
     * The host provides its canonical UTF-8 path and decimal file metadata.
     * Supplement bytes are borrowed through extraction. On error discard the plan. */
    MMIsoCacheResult mm_iso_cache_finish(MMIsoCachePlan *plan, const char *source_path, const char *source_size,
                                         const char *source_stamp, const MMIsoCacheSupplement *supplements,
                                         size_t count);
    /* Borrowed outputs from a finished plan. Files are in case-insensitive path order. */
    const char *mm_iso_cache_key(const MMIsoCachePlan *plan);
    const char *mm_iso_cache_manifest(const MMIsoCachePlan *plan);
    size_t mm_iso_cache_file_count(const MMIsoCachePlan *plan);
    const MMIsoCacheFile *mm_iso_cache_file_at(const MMIsoCachePlan *plan, size_t index);

#ifdef __cplusplus
}
#endif
#endif
