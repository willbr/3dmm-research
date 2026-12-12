/* Licensed under the MIT License. */
#ifndef MM_V3DMM_VXP_ADMISSION_H
#define MM_V3DMM_VXP_ADMISSION_H
#include "mm/vmm_private.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMVxpPrivateAdmission
{
    struct MMVfs *files;
    MMVxpLazyCatalog *catalog;
    const char *directory;
    char *diagnostic;
} MMVxpPrivateAdmission;

/* Native private-admission callback. Initialize diagnostic to null and free
 * any reported diagnostic before reusing the context. */
MMVmmResult mm_vxp_admit_private_packages(void *, const MMVmmDependencyList *, MMVmmWork *);

/* Load enabled installed packages for a plain movie's portable source.
 * Success leaves diagnostic null. Failure returns an owned diagnostic or
 * null for memory failure. Free diagnostics with free(). */
int mm_vxp_prepare_movie_source(struct MMVfs *, MMVxpLazyCatalog *, const char *directory, MMVmmDependencyList *,
                                const char *name, size_t bytes, int bundled, int *defaults_loaded, char **diagnostic);
int mm_vxp_mount_installed_defaults(MMVxpInstalledCatalog *, struct MMVfs *, MMVmmDependencyList *, char **diagnostic);

#ifdef __cplusplus
}
#endif
#endif
