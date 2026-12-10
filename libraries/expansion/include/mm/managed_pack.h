/* Licensed under the MIT License. */
#ifndef MM_MANAGED_PACK_H
#define MM_MANAGED_PACK_H
#include "mm/sha256.h"
#include "mm/wide.h"

#ifdef __cplusplus
extern "C"
{
#endif

#define MM_MANAGED_MANIFEST_LIMIT (1024UL * 1024)

    typedef struct MMManagedManifest MMManagedManifest;

    typedef enum MMManagedResult
    {
        MM_MANAGED_OK,
        MM_MANAGED_MEMORY,
        MM_MANAGED_INVALID_JSON,
        MM_MANAGED_MISSING_KEY,
        MM_MANAGED_EXPECTED_OBJECT,
        MM_MANAGED_EXPECTED_STRING,
        MM_MANAGED_WRONG_PACK,
        MM_MANAGED_BAD_RECORD,
        MM_MANAGED_FILE_CHANGED,
        MM_MANAGED_REMOVE_FAILED,
        MM_MANAGED_HOST_ERROR
    } MMManagedResult;

    /* A successful manifest borrows the canonical filenames. JSON input is
     * needed only for this call. Field error details are static strings. */
    MMManagedResult mm_managed_manifest_read(const char *json, size_t json_size, const char *pack,
                                             const char *const *names, size_t count, MMManagedManifest **,
                                             const char **detail);
    void mm_managed_manifest_destroy(MMManagedManifest *);

    typedef enum MMManagedFileType
    {
        MM_MANAGED_MISSING,
        MM_MANAGED_REGULAR,
        MM_MANAGED_OTHER
    } MMManagedFileType;

    typedef struct MMManagedFileInfo
    {
        MMManagedFileType type;
        MMWide size;
    } MMManagedFileInfo;

    typedef struct MMManagedServices
    {
        void *context;
        /* Report links as OTHER. The size is required only when with_size is set. */
        int (*stat_file)(void *, const char *name, int with_size, MMManagedFileInfo *);
        int (*hash_file)(void *, const char *name, char digest[MM_SHA256_TEXT_BYTES]);
        /* Return 1 for a removed file, 0 for a file that vanished, -1 on error. */
        int (*remove_file)(void *, const char *name);
        /* Retire the manifest and remove the generation directory if empty. */
        int (*finish_removal)(void *);
    } MMManagedServices;

    typedef enum MMManagedCheck
    {
        MM_MANAGED_INSPECT_SIZE,
        MM_MANAGED_INSPECT_CONTENT,
        MM_MANAGED_PUBLISH
    } MMManagedCheck;

    MMManagedResult mm_managed_verify(const MMManagedManifest *, const MMManagedServices *, MMManagedCheck);
    /* Process records in manifest order and retain changed files and links.
     * An owned-file failure leaves the manifest available for retry. */
    MMManagedResult mm_managed_cleanup(const MMManagedManifest *, const MMManagedServices *, size_t *kept);

#ifdef __cplusplus
}
#endif
#endif
