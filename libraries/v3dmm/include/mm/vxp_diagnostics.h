/* Licensed under the MIT License. */
#ifndef MM_V3DMM_VXP_DIAGNOSTICS_H
#define MM_V3DMM_VXP_DIAGNOSTICS_H
#include "mm/vxp_installed.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Format a failed operation. The caller frees the message with free().
 * A null result denotes a memory failure. */
char *mm_vxp_package_error_message(MMVxpResult, MMZip *, MMU32 failed);
char *mm_vxp_name_conflict_message(const char *name);
char *mm_vxp_install_error_message(const char *root, MMVxpInstallStatus, const MMVxpInstallResult *, const MMVxpDbError *);
char *mm_vxp_catalog_error_message(MMVxpCatalogPathOperation, const char *path, int native_error);
char *mm_vxp_mount_file_error_message(const char *location, MMVxpMountFileFailure);
char *mm_vxp_mount_error_message(int status, int require_native_name);
char *mm_vmm_dependency_error_message(MMVmmDependencyResult, const MMVmmDependencyList *, size_t failed, int private_content);

#ifdef __cplusplus
}
#endif
#endif
