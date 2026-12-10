/* Licensed under the MIT License. */
#ifndef MM_VMM_PRIVATE_H
#define MM_VMM_PRIVATE_H
#include "mm/vmm_file.h"
#include "mm/vmm_work.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMVfs;

typedef struct MMVmmPrivateCatalog
{
    void *context;
    /* Open lazily. A missing installed catalogue is a successful null result. */
    int (*open)(void *, const MMVmmPackageCatalog **);
    /* Lend the member view through release. Transfer an owner on success.
     * Dispose any partial owner and leave both outputs untouched on failure. */
    int (*resolve)(void *, const char *id, MMVmmStagedPackage *, void **owner);
    void (*release)(void *owner);
    void (*file_error)(void *, const char *location); /* Optional size-read diagnostic. */
} MMVmmPrivateCatalog;

typedef struct MMVmmPrivateResult
{
    size_t failed;
    MMVmmResult opened;
    MMVxpResult staged;
    int mount;
} MMVmmPrivateResult;

/* Resolve and mount in authored order, using the current VFS to check stock
 * libraries. The workspace owns newly staged members after success and must
 * outlive their mounts. Failure preserves earlier mounts and workspace files. */
MMVmmDependencyResult mm_vmm_mount_private_dependencies(MMVmmWork *, struct MMVfs *, const MMVmmDependencyList *,
    const MMVmmPrivateCatalog *, MMVmmPackageError, void *report_context, MMVmmPrivateResult *);

#ifdef __cplusplus
}
#endif
#endif
