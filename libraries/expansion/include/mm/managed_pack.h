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

    typedef enum MMManagedDirectoryOperation
    {
        MM_MANAGED_DIRECTORY_GENERATION, MM_MANAGED_DIRECTORY_LINK, MM_MANAGED_DIRECTORY_OUTSIDE_ROOT,
        MM_MANAGED_DIRECTORY_CREATE_PARENT, MM_MANAGED_DIRECTORY_CANONICAL, MM_MANAGED_DIRECTORY_CREATE,
        MM_MANAGED_DIRECTORY_COLLISION, MM_MANAGED_DIRECTORY_REMOVE, MM_MANAGED_DIRECTORY_PATH_STATUS,
        MM_MANAGED_DIRECTORY_PUBLISH_COLLISION, MM_MANAGED_DIRECTORY_RENAME, MM_MANAGED_DIRECTORY_EXISTS,
        MM_MANAGED_DIRECTORY_IS_EMPTY, MM_MANAGED_FILE_SIZE, MM_MANAGED_FILE_HASH_OPEN, MM_MANAGED_FILE_HASH_READ,
        MM_MANAGED_DIRECTORY_SCAN, MM_MANAGED_FILE_COPY, MM_MANAGED_FILE_ARCHIVE_INDEX, MM_MANAGED_FILE_ARCHIVE_GRAPH,
        MM_MANAGED_FILE_ARCHIVE_PAYLOAD, MM_MANAGED_FILE_MANIFEST_WRITE
    } MMManagedDirectoryOperation;

    /* Borrow path details until the callback returns. Other identifies an ISO
     * cleanup leaf or the destination for a failed copy or rename. */
    typedef void (*MMManagedDirectoryError)(void *, MMManagedDirectoryOperation, const char *path,
                                            const char *other, int native_error);

    typedef struct MMManagedStageServices
    {
        void *context;
        /* Supply the generation after source admission. Lend it until the
         * outer folder or ISO staging call returns. */
        const char *(*new_generation)(void *);
        MMManagedDirectoryError directory_error;
        /* Bind a successfully reserved stage before the first copy. */
        int (*stage_path)(void *, const char *);
    } MMManagedStageServices;

    /* Inventory source and validate each required file before reserving a
     * pending generation. On an invalid source, detail is its borrowed
     * canonical filename. */
    MMManagedResult mm_managed_stage(const char *root, const char *source, const MMStockExpansionDefinition *,
                                     const MMManagedStageServices *, const char **detail);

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
         * the host path representation. */
        int (*match_pending)(void *, const char *directory);
    } MMManagedPublishServices;

    MMManagedResult mm_managed_publish(const char *root, const MMStockExpansionDefinition *, const char *generation,
                                       size_t length, const MMManagedPublishServices *, const char **detail);

    /* Return the owned logical path after path admission, even if the manifest
     * or its archives fail inspection. Free that path with free(). */
    MMManagedResult mm_managed_inspect(const char *root, const MMStockExpansionDefinition *, const char *generation,
                                       size_t length, int hashes, char **path, const char **detail,
                                       MMManagedDirectoryError, void *context);

    typedef enum MMManagedRetirement
    {
        MM_MANAGED_REMOVE_INSTALLED, MM_MANAGED_DISCARD_INSTALLED, MM_MANAGED_DISCARD_PENDING
    } MMManagedRetirement;

    /* Remove unchanged owned files in manifest order, then retire the manifest
     * and any empty generation. A failed owned-file removal preserves the
     * manifest for retry. Installed removals also admit a previously retired
     * generation, preserving its remaining files. */
    MMManagedResult mm_managed_retire(const char *root, const MMStockExpansionDefinition *, const char *generation,
                                      size_t length, MMManagedRetirement, size_t *kept, const char **detail,
                                      MMManagedDirectoryError, void *context);

    typedef struct MMManagedIsoStageServices
    {
        MMManagedStageServices pending;
        /* Import reporters receive the same context as pending. */
        MMManagedDirectoryError import_directory_error;
        MMStockIsoErrorReporter import_error;
    } MMManagedIsoStageServices;

    /* Reserve .imports/generation under the UTF-8 store root, import the
     * catalogued archives, then stage them in a pending generation. If the
     * import cannot be removed, retire the pending generation best-effort
     * while preserving the first cleanup error. Detail follows folder staging. */
    MMManagedResult mm_managed_stage_iso(const MMStockIsoSource *, const char *root, const char *generation,
                                         const MMManagedIsoStageServices *, const char **detail);

#ifdef __cplusplus
}
#endif
#endif
