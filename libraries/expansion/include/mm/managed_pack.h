/* Licensed under the MIT License. */
#ifndef MM_MANAGED_PACK_H
#define MM_MANAGED_PACK_H
#include "mm/sha256.h"
#include "mm/stock_iso.h"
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
        MM_MANAGED_AMBIGUOUS_SOURCE,
        MM_MANAGED_INVALID_SOURCE,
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

    typedef enum MMManagedDirectoryOperation
    {
        MM_MANAGED_DIRECTORY_GENERATION, MM_MANAGED_DIRECTORY_LINK, MM_MANAGED_DIRECTORY_OUTSIDE_ROOT,
        MM_MANAGED_DIRECTORY_CREATE_PARENT, MM_MANAGED_DIRECTORY_CANONICAL, MM_MANAGED_DIRECTORY_CREATE,
        MM_MANAGED_DIRECTORY_COLLISION, MM_MANAGED_DIRECTORY_REMOVE, MM_MANAGED_DIRECTORY_PATH_STATUS,
        MM_MANAGED_DIRECTORY_PUBLISH_COLLISION, MM_MANAGED_DIRECTORY_RENAME
    } MMManagedDirectoryOperation;

    /* Borrow path details until the callback returns. Other identifies a
     * catalogue leaf for removal, or the destination for a failed rename. */
    typedef void (*MMManagedDirectoryError)(void *, MMManagedDirectoryOperation, const char *path,
                                            const char *other, int native_error);

    typedef struct MMManagedStageServices
    {
        void *context;
        int (*source_info)(void *, size_t source_index, MMManagedFileInfo *);
        /* Supply the generation after source admission. Lend it to this call. */
        const char *(*new_generation)(void *);
        MMManagedDirectoryError directory_error;
        /* Bind a successfully reserved stage before the first copy. */
        int (*stage_path)(void *, const char *);
        int (*copy_file)(void *, size_t source_index, const char *name);
        int (*validate_archive)(void *, const char *name, MMU32 max_packed_bytes);
        int (*file_size)(void *, const char *name, MMWide *);
        int (*hash_file)(void *, const char *name, char digest[MM_SHA256_TEXT_BYTES]);
        int (*write_manifest)(void *, const char *text, size_t bytes);
    } MMManagedStageServices;

    /* Input names follow the host enumeration order and borrow the caller's
     * storage. Validate every required source before reserving a directory.
     * On an invalid source, detail is the borrowed canonical filename. */
    MMManagedResult mm_managed_stage(const char *root, const char *pack, const char *const *names, size_t count,
                                     const char *const *inputs, size_t input_count, const MMManagedStageServices *,
                                     const char **detail);

    typedef enum MMManagedPathResult
    {
        MM_MANAGED_PATH_OK, MM_MANAGED_PATH_MEMORY, MM_MANAGED_PATH_INVALID, MM_MANAGED_PATH_LINK,
        MM_MANAGED_PATH_OUTSIDE_ROOT, MM_MANAGED_PATH_STATUS, MM_MANAGED_PATH_CANONICAL
    } MMManagedPathResult;

    /* Resolve a managed generation beneath the absolute, normalized UTF-8
     * store root. Folder is a single component. Missing paths are allowed.
     * Return the logical path on success, a link or an escape, or the
     * failing path on a native error. Free any returned path with free(). */
    MMManagedPathResult mm_managed_generation_path_utf8(const char *root, const char *folder, const char *generation,
                                                       size_t length, char **path, int *native_error);

    typedef struct MMManagedPublishServices
    {
        void *context;
        MMManagedDirectoryError directory_error;
        /* Compare the caller's staged path with the checked directory using
         * the host path representation. Then transfer the decoded manifest
         * and lend its verification services until publication finishes. */
        int (*load_pending)(void *, const char *directory, MMManagedManifest **, MMManagedServices *);
    } MMManagedPublishServices;

    MMManagedResult mm_managed_publish(const char *root, const char *pack, const char *generation, size_t length,
                                       const MMManagedPublishServices *);

    typedef struct MMManagedIsoStageServices
    {
        void *context;
        MMManagedDirectoryError directory_error;
        MMStockIsoErrorReporter import_error;
        int (*stage_folder)(void *, const char *directory);
        /* Best-effort rollback of a completed folder stage. */
        void (*discard_stage)(void *);
    } MMManagedIsoStageServices;

    /* Reserve .imports/generation under the UTF-8 store root. Source names
     * and nonrecursive cleanup order come from the stock pack catalogue. */
    MMManagedResult mm_managed_stage_iso(const MMStockIsoSource *, const char *root, const char *generation,
                                         const MMManagedIsoStageServices *);

#ifdef __cplusplus
}
#endif
#endif
