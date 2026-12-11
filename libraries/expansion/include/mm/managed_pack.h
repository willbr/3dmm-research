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
    typedef struct MMManagedStage MMManagedStage;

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
        MM_MANAGED_WRONG_STORE,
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
        /* Supply four words of entropy after source admission. */
        int (*generation_words)(void *, MMU32 words[4]);
        MMManagedDirectoryError directory_error;
        /* Optional notification before the first copy. Borrow the path for
         * this call. Returning zero aborts and rolls back the stage. */
        int (*stage_reserved)(void *, const char *);
    } MMManagedStageServices;

    /* Inventory source and validate each required file before reserving a
     * pending generation. Transfer a stage on success, otherwise set it to
     * NULL. The stage borrows the pack definition until destruction. On an
     * invalid source, detail is its borrowed canonical filename. */
    MMManagedResult mm_managed_stage(const char *root, const char *source, const MMStockExpansionDefinition *,
                                     const MMManagedStageServices *, MMManagedStage **, const char **detail);

    /* Borrow stage metadata. A published stage keeps its generation and has
     * no pending path. A discarded or null stage has an empty generation. */
    const char *mm_managed_stage_generation(const MMManagedStage *);
    const char *mm_managed_stage_pending_path(const MMManagedStage *);
    /* Release metadata without altering the filesystem. */
    void mm_managed_stage_destroy(MMManagedStage *);

    typedef enum MMManagedPathResult
    {
        MM_MANAGED_PATH_OK, MM_MANAGED_PATH_MEMORY, MM_MANAGED_PATH_INVALID, MM_MANAGED_PATH_LINK,
        MM_MANAGED_PATH_OUTSIDE_ROOT, MM_MANAGED_PATH_STATUS, MM_MANAGED_PATH_CANONICAL
    } MMManagedPathResult;

    typedef enum MMManagedPackRootResult
    {
        MM_MANAGED_PACK_ROOT_OK, MM_MANAGED_PACK_ROOT_RELATIVE, MM_MANAGED_PACK_ROOT_MEMORY
    } MMManagedPackRootResult;

    /* Select a nonempty override or content/packs beside the settings file.
     * Preserve path components and allow an empty settings filename. With
     * require_absolute, reject relative roots. On success *path is owned
     * UTF-8 (free with free()). On failure leave it untouched. */
    MMManagedPackRootResult mm_managed_pack_root_utf8(const char *settings, const char *override_path,
                                                      int require_absolute, char **path);

    /* Resolve a managed generation beneath the absolute, normalized UTF-8
     * store root. Folder is a single component. Missing paths are allowed.
     * Return the logical path on success, a link or an escape, or the
     * failing path on a native error. Free any returned path with free(). */
    MMManagedPathResult mm_managed_generation_path_utf8(const char *root, const char *folder, const char *generation,
                                                       size_t length, char **path, int *native_error);

    /* Verify and publish the pending generation in its original store. A
     * failure leaves the stage available for retry. */
    MMManagedResult mm_managed_publish(const char *root, MMManagedStage *, const char **detail,
                                       MMManagedDirectoryError, void *context);

    /* Retire the stage's pending or published generation in its original
     * store. Clear the stage only after retirement succeeds. */
    MMManagedResult mm_managed_discard(const char *root, MMManagedStage *, const char **detail,
                                       MMManagedDirectoryError, void *context);

    /* Return the owned logical path after path admission, even if the manifest
     * or its archives fail inspection. Free that path with free(). */
    MMManagedResult mm_managed_inspect(const char *root, const MMStockExpansionDefinition *, const char *generation,
                                       size_t length, int hashes, char **path, const char **detail,
                                       MMManagedDirectoryError, void *context);

    /* Remove unchanged owned files in manifest order, then retire the manifest
     * and any empty generation. A failed owned-file removal preserves the
     * manifest for retry. Installed removals also admit a previously retired
     * generation, preserving its remaining files. */
    MMManagedResult mm_managed_remove(const char *root, const MMStockExpansionDefinition *, const char *generation,
                                      size_t length, size_t *kept, const char **detail,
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
                                         const MMManagedIsoStageServices *, MMManagedStage **, const char **detail);

#ifdef __cplusplus
}
#endif
#endif
