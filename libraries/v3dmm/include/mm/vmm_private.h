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
    void *context;
    /* Borrow a catalogue for the mount. A missing catalogue is a successful
     * null result. Open is called only when an embedded dependency is reached. */
    int (*open)(void *, MMVxpInstalledCatalog **);
    /* Required when open returns a catalogue. Package error hooks are optional. */
    const MMVxpInstallServices *install;
    void (*file_error)(void *, const char *location); /* Optional size-read diagnostic. */
} MMVmmPrivateCatalog;

typedef struct MMVmmPrivateResult
{
    size_t failed;
    MMVmmResult opened;
    MMVxpResult staged;
    MMVxpCatalogResult package;
    int mount;
} MMVmmPrivateResult;

/* Resolve and mount in authored order, using the current VFS to check stock
 * libraries. The workspace owns newly staged members after success and must
 * outlive their mounts. Failure preserves earlier mounts and workspace files. */
MMVmmDependencyResult mm_vmm_mount_private_dependencies(MMVmmWork *, struct MMVfs *, const MMVmmDependencyList *,
    const MMVmmPrivateCatalog *, MMVmmPrivateResult *);

#ifdef __cplusplus
}
#endif
#endif
