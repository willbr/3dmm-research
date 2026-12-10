/* Licensed under the MIT License. */
#ifndef MM_V3DMM_VXP_INSTALL_H
#define MM_V3DMM_VXP_INSTALL_H
#include "mm/chunk_storage.h"
#include "mm/vmm_file.h"
#include "mm/vxp_database.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMVxpInstallStatus
{
    MM_VXP_INSTALL_OK, MM_VXP_INSTALL_EXISTING, MM_VXP_INSTALL_MEMORY, MM_VXP_INSTALL_STAGE,
    MM_VXP_INSTALL_SOURCE, MM_VXP_INSTALL_HASH, MM_VXP_INSTALL_CHUNKY, MM_VXP_INSTALL_EXTRACT,
    MM_VXP_INSTALL_MANIFEST, MM_VXP_INSTALL_PUBLISH, MM_VXP_INSTALL_DATABASE, MM_VXP_INSTALL_HOST,
    MM_VXP_INSTALL_INVALID_ID, MM_VXP_INSTALL_ARCHIVE
} MMVxpInstallStatus;

typedef struct MMVxpInstallResult
{
    char hash[MM_SHA256_TEXT_BYTES];
    MMVmmResult source;
    MMVxpResult extract;
    MMChunkArchiveResult chunky;
} MMVxpInstallResult;

typedef struct MMVxpInstallServices
{
    void *context;
    /* Check the hash directory's containment. Return absent, present or
     * error as 0, 1 or -1. Called again after a competing publication. */
    int (*location)(void *, const char *hash);
    int (*read_manifest)(void *, const char *path);
    int (*expected_hash)(void *, const char *leaf, char digest[MM_SHA256_TEXT_BYTES]);
    int (*verify)(void *, const char *hash, MMVxpFiles *);
    void (*name_conflict)(void *, const char *name);
    const MMVmmWriteHooks *package_errors;
} MMVxpInstallServices;

/* Hash one open, regular file. Reject links at the leaf. */
int mm_vxp_file_digest(const char *path, char digest[MM_SHA256_TEXT_BYTES]);

/* Stage beside the store, publish the complete directory, then commit its
 * catalogue row. If publication succeeded and the row failed, a later
 * install can verify and adopt the existing directory. */
MMVxpInstallStatus mm_vxp_install(MMVxpDatabase *, const char *root, const MMVmmPackageCatalog *installed,
                                  const MMVmmRetainedDependency *, const MMVxpInstallServices *,
                                  MMVxpInstallResult *);

typedef const char *MMVxpLegacyDiagnostic(void *, MMVxpInstallStatus, const MMVxpInstallResult *);
/* Inspect one legacy entry without hashing members. An inspection failure
 * writes a retryable row with the readable archive's labels when available.
 * The diagnostic text is borrowed until the writer returns. */
MMVxpInstallStatus mm_vxp_import_legacy_installation(const char *root, const char *hash, int enabled,
    const MMVxpInstallServices *, MMVxpLegacyDiagnostic *, MMVxpDbImportRow *, void *writer, MMVxpInstallResult *);

/* Reopen and force verification of a retryable entry before replacing its
 * records. The database preserves the current enable flag and order. */
MMVxpInstallStatus mm_vxp_repair_installation(MMVxpDatabase *, const char *root, const char *hash,
                                             const MMVxpInstallServices *, MMVxpInstallResult *);

#ifdef __cplusplus
}
#endif
#endif
