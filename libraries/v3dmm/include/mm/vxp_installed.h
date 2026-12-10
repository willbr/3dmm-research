/* Licensed under the MIT License. */
#ifndef MM_VXP_INSTALLED_H
#define MM_VXP_INSTALLED_H
#include "mm/vxp_install.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMVfs;
typedef struct MMVxpInstalledCatalog MMVxpInstalledCatalog;
typedef struct MMVxpInstalledMembers MMVxpInstalledMembers;

typedef struct MMVxpCatalogResult
{
    MMVxpInstallStatus status;
    MMVxpInstallResult install;
    MMVxpDbError database;
} MMVxpCatalogResult;

/* Borrow a canonical root and checked SQLite path. Open and migrate using
 * the supplied diagnostic services, then retain the ordered identities.
 * Package files are verified only when a selected entry is resolved. */
MMVxpInstalledCatalog *mm_vxp_installed_catalog_open(const char *root, const char *database,
    const MMVxpInstallServices *, MMVxpLegacyDiagnostic *, MMVxpCatalogResult *);
void mm_vxp_installed_catalog_close(MMVxpInstalledCatalog *);
const char *mm_vxp_installed_catalog_root(const MMVxpInstalledCatalog *);
/* The snapshot address stays valid through repairs. Its rows are replaced. */
const MMVmmPackageCatalog *mm_vxp_installed_catalog_entries(const MMVxpInstalledCatalog *);

MMVxpInstalledMembers *mm_vxp_installed_catalog_resolve(MMVxpInstalledCatalog *, const char *id,
    const MMVxpInstallServices *, MMVxpCatalogResult *);
/* The returned views remain valid until the member owner is closed. */
const MMVxpFiles *mm_vxp_installed_members_files(const MMVxpInstalledMembers *);
const char *mm_vxp_installed_members_directory(const MMVxpInstalledMembers *);
void mm_vxp_installed_members_close(void *);

typedef void MMVxpMountFileError(void *, const char *location);
typedef struct MMVxpDefaultMountResult
{
    MMVxpCatalogResult package;
    MMVmmResult archive;
    int mount;
} MMVxpDefaultMountResult;

/* A null catalogue has no defaults. Resolve enabled entries in catalogue
 * order, retain their archive ranges and publish the mounts together. On
 * failure the prior dependency rows and mounts stay available. */
MMVmmDependencyResult mm_vxp_installed_mount_defaults(MMVxpInstalledCatalog *, struct MMVfs *,
    MMVmmDependencyList *, const MMVxpInstallServices *, MMVxpMountFileError *, void *, MMVxpDefaultMountResult *);

#ifdef __cplusplus
}
#endif
#endif
