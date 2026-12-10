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
    MM_VXP_INSTALL_INVALID_ID, MM_VXP_INSTALL_ARCHIVE, MM_VXP_INSTALL_LOCATION, MM_VXP_INSTALL_VERIFY,
    MM_VXP_INSTALL_MANIFEST_HASH, MM_VXP_INSTALL_LEGACY_CATALOG, MM_VXP_INSTALL_DUPLICATE_ID
} MMVxpInstallStatus;

typedef struct MMVxpInstallResult
{
    char hash[MM_SHA256_TEXT_BYTES];
    MMVmmResult source;
    MMVxpResult extract;
    MMChunkArchiveResult chunky;
    MMVxpFileResult verification;
    char failed_filename[256];
} MMVxpInstallResult;

typedef struct MMVxpInstallServices
{
    void *context;
    void (*name_conflict)(void *, const char *name);
    const MMVmmWriteHooks *package_errors;
} MMVxpInstallServices;

/* Use a canonical store root. Stage beside the store, publish the complete directory, then commit its
 * catalogue row. If publication succeeded and the row failed, a later
 * install can verify and adopt the existing directory. */
MMVxpInstallStatus mm_vxp_install(MMVxpDatabase *, const char *root, const MMVmmPackageCatalog *installed,
                                  const MMVmmRetainedDependency *, const MMVxpInstallServices *,
                                  MMVxpInstallResult *);

typedef const char *MMVxpLegacyDiagnostic(void *, MMVxpInstallStatus, const MMVxpInstallResult *);
/* Migrate catalog.json inside the initial database transaction. An inspection
 * failure writes a retryable row with the readable archive's labels when
 * available. The diagnostic text is borrowed until the row is written. */
MMVxpInstallStatus mm_vxp_migrate_legacy_catalog(MMVxpDatabase *, const char *root,
    const MMVxpInstallServices *, MMVxpLegacyDiagnostic *, MMVxpInstallResult *);

/* Verify the cached records or reconstruct and force verification of a retryable
 * entry. Return owned file rows on success. Repair preserves enable and order. */
MMVxpInstallStatus mm_vxp_resolve_installation(MMVxpDatabase *, const char *root, const char *hash,
    int retryable, int force, const MMVxpInstallServices *, MMVxpFiles **, MMVxpInstallResult *);

#ifdef __cplusplus
}
#endif
#endif
