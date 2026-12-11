/* Licensed under the MIT License. */
#ifndef MM_VMM_PRIVATE_H
#define MM_VMM_PRIVATE_H
#include "mm/vmm_work.h"
#include "mm/vxp_installed.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMVfs;

typedef struct MMVmmPrivateCatalog
{
    /* Look up installed content only when an embedded dependency is reached. */
    const MMVxpCatalogLookup *lookup;
    /* Required for installed content or file diagnostics. Package hooks are optional. */
    const MMVxpInstallServices *install;
    MMVxpMountFileError *file_error; /* Uses the install context. */
} MMVmmPrivateCatalog;

typedef struct MMVmmPrivateResult
{
    size_t failed;
    MMVmmResult opened;
    MMVxpResult staged;
    MMVxpCatalogResult package;
    MMVxpCatalogPathStatus catalog;
    int mount;
} MMVmmPrivateResult;

/* Resolve and mount in authored order, using the current VFS to check stock
 * libraries. The workspace owns newly staged members after success and must
 * outlive their mounts. Failure preserves earlier mounts and workspace files. */
MMVmmDependencyResult mm_vmm_mount_private_dependencies(MMVmmWork *, struct MMVfs *, const MMVmmDependencyList *,
    const MMVmmPrivateCatalog *, MMVmmPrivateResult *);

typedef struct MMVmmPrivateAdmission
{
    struct MMVfs *files;
    const MMVmmPrivateCatalog *catalog;
    void *context;
    /* Borrow the failing declarations before native admission releases them. */
    void (*failed)(void *, const MMVmmDependencyList *, MMVmmDependencyResult, const MMVmmPrivateResult *);
} MMVmmPrivateAdmission;

/* Package callback for mm_vmm_admit_movie in private mode. */
MMVmmResult mm_vmm_admit_private_packages(void *, const MMVmmDependencyList *, MMVmmWork *);

#ifdef __cplusplus
}
#endif
#endif
