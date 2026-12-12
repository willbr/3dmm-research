/* Licensed under the MIT License. */
#include "mm/vxp_admission.h"
#include "mm/content_vfs.h"
#include "mm/file_diagnostics.h"
#include "mm/movie_content_resolver.h"
#include "mm/vxp_diagnostics.h"
#include <stdlib.h>

typedef struct VxpError
{
    char *message;
    int reported;
} VxpError;

typedef struct PackageAccess
{
    MMVmmWriteHooks hooks;
    MMVxpInstallServices install;
    const char *root;
    VxpError operation, package;
    char *legacy;
} PackageAccess;

typedef struct CatalogueAccess
{
    MMVxpCatalogLookup lookup;
    VxpError error;
} CatalogueAccess;

static char *message(const char *text)
{
    return mm_diagnostic_join(&text, 1);
}

static void record(VxpError *error, char *text)
{
    free(error->message);
    error->message = text;
    error->reported = 1;
}

static char *take_error(VxpError *error)
{
    char *text = error->message;
    error->message = NULL;
    error->reported = 0;
    return text;
}

static void name_conflict(void *context, const char *name)
{
    PackageAccess *access = context;
    record(&access->operation, mm_vxp_name_conflict_message(name));
}

static void mount_file_error(void *context, const char *location, MMVxpMountFileFailure failure)
{
    PackageAccess *access = context;
    record(&access->operation, mm_vxp_mount_file_error_message(location, failure));
}

static void package_error(void *context, MMVxpResult status, MMZip *zip, MMU32 failed)
{
    PackageAccess *access = context;
    record(&access->package, mm_vxp_package_error_message(status, zip, failed));
}

static void init_package_access(PackageAccess *access, const char *root)
{
    access->root = root;
    access->hooks.context = access;
    access->hooks.package_error = package_error;
    access->install.context = access;
    access->install.name_conflict = name_conflict;
    access->install.package_errors = &access->hooks;
}

static void clear_package_access(PackageAccess *access)
{
    free(access->operation.message);
    free(access->package.message);
    free(access->legacy);
}

static int install_failed(const PackageAccess *access, MMVxpInstallStatus status)
{
    return access->operation.reported || (status != MM_VXP_INSTALL_OK && status != MM_VXP_INSTALL_EXISTING);
}

static char *install_error(PackageAccess *access, MMVxpInstallStatus status, const MMVxpInstallResult *result,
                          const MMVxpDbError *database)
{
    if (access->operation.reported)
        return take_error(&access->operation);
    if (status == MM_VXP_INSTALL_SOURCE && result->source != MM_VMM_NO_MEMORY && access->package.reported)
        return take_error(&access->package);
    return mm_vxp_install_error_message(access->root, status, result, database);
}

static const char *describe_legacy_failure(void *context, MMVxpInstallStatus status, const MMVxpInstallResult *result)
{
    PackageAccess *access = context;
    free(access->legacy);
    access->legacy = install_error(access, status, result, NULL);
    free(take_error(&access->operation));
    free(take_error(&access->package));
    return access->legacy ? access->legacy : mm_diagnostic_memory_error();
}

static int open_admitted_catalogue(void *context, const char *root, const char *database, MMVxpInstalledCatalog **output)
{
    CatalogueAccess *catalogue = context;
    PackageAccess access = {0};
    MMVxpCatalogResult result;
    MMVxpInstalledCatalog *opened;
    init_package_access(&access, root);
    opened = mm_vxp_installed_catalog_open(root, database, &access.install, describe_legacy_failure, NULL, &result);
    if (!opened || install_failed(&access, result.status))
    {
        record(&catalogue->error, install_error(&access, result.status, &result.install, &result.database));
        mm_vxp_installed_catalog_close(opened);
        opened = NULL;
    }
    clear_package_access(&access);
    if (!opened)
        return 0;
    *output = opened;
    return 1;
}

static void catalogue_path_error(void *context, MMVxpCatalogPathOperation operation, const char *path, int error)
{
    CatalogueAccess *catalogue = context;
    record(&catalogue->error, mm_vxp_catalog_error_message(operation, path, error));
}

static void init_catalogue_access(CatalogueAccess *access, MMVxpLazyCatalog *owner, const char *directory)
{
    access->lookup.owner = owner;
    access->lookup.directory = directory;
    access->lookup.open = open_admitted_catalogue;
    access->lookup.path_error = catalogue_path_error;
    access->lookup.context = access;
}

static int catalogue_failed(const CatalogueAccess *access, MMVxpCatalogPathStatus status)
{
    return access->error.reported || status == MM_VXP_CATALOG_PATH_FAILED || status == MM_VXP_CATALOG_PATH_MEMORY;
}

static char *catalogue_error(CatalogueAccess *access, MMVxpCatalogPathStatus status)
{
    if (access->error.reported)
        return take_error(&access->error);
    return status == MM_VXP_CATALOG_PATH_MEMORY ? NULL : message("Cannot open the VXP catalog");
}

static char *private_error(PackageAccess *packages, CatalogueAccess *catalogue, const MMVmmDependencyList *dependencies,
                            MMVmmDependencyResult status, const MMVmmPrivateResult *result)
{
    if (catalogue_failed(catalogue, result->catalog))
        return catalogue_error(catalogue, result->catalog);
    if (install_failed(packages, result->package.status))
        return install_error(packages, result->package.status, &result->package.install, &result->package.database);
    if (result->staged != MM_VXP_OK)
        return result->staged == MM_VXP_MEMORY ? NULL : message(mm_vxp_error(result->staged));
    if (result->mount != MM_VFS_OK)
        return mm_vxp_mount_error_message(result->mount, 0);
    if (result->opened == MM_VMM_NO_MEMORY)
        return NULL;
    if (packages->package.reported)
        return take_error(&packages->package);
    if (result->opened != MM_VMM_OK)
        return message(mm_vmm_error(result->opened));
    return mm_vmm_dependency_error_message(status, dependencies, result->failed, 1);
}

MMVmmResult mm_vxp_admit_private_packages(void *context, const MMVmmDependencyList *dependencies, MMVmmWork *work)
{
    MMVxpPrivateAdmission *admission = context;
    MMVmmPrivateCatalog catalog;
    MMVmmPrivateResult result;
    MMVmmDependencyResult status;
    PackageAccess packages = {0};
    CatalogueAccess catalogue = {0};
    init_package_access(&packages, NULL);
    init_catalogue_access(&catalogue, admission->catalog, admission->directory);
    catalog.lookup = admission->catalog ? &catalogue.lookup : NULL;
    catalog.install = &packages.install;
    catalog.file_error = mount_file_error;
    status = mm_vmm_mount_private_dependencies(work, admission->files, dependencies, &catalog, &result);
    if (status != MM_VMM_DEPENDENCIES_OK)
    {
        if (result.package.status == MM_VXP_INSTALL_VERIFY && admission->catalog && admission->catalog->catalog)
            packages.root = mm_vxp_installed_catalog_root(admission->catalog->catalog);
        admission->diagnostic = private_error(&packages, &catalogue, dependencies, status, &result);
    }
    clear_package_access(&packages);
    free(catalogue.error.message);
    if (status == MM_VMM_DEPENDENCIES_OK)
        return MM_VMM_OK;
    return admission->diagnostic ? MM_VMM_READ_FAILED : MM_VMM_NO_MEMORY;
}

static char *default_mount_error(PackageAccess *packages, MMVmmDependencyResult status, const MMVxpDefaultMountResult *result)
{
    if (install_failed(packages, result->package.status))
        return install_error(packages, result->package.status, &result->package.install, &result->package.database);
    if (result->archive != MM_VMM_OK)
        return result->archive == MM_VMM_NO_MEMORY ? NULL : message(mm_vmm_error(result->archive));
    if (result->mount != MM_VFS_OK)
        return mm_vxp_mount_error_message(result->mount, 0);
    if (status == MM_VMM_DEPENDENCIES_MEMORY || status == MM_VMM_DEPENDENCIES_OK)
        return NULL;
    return message("Cannot resolve the default VXP packages");
}

int mm_vxp_prepare_movie_source(MMVfs *vfs, MMVxpLazyCatalog *owner, const char *directory,
                                MMVmmDependencyList *dependencies, const char *name, size_t bytes,
                                int bundled, int *defaults_loaded, char **diagnostic)
{
    MMVxpDefaultSource source = {0};
    PackageAccess packages = {0};
    CatalogueAccess catalogue = {0};
    int ready;
    init_package_access(&packages, NULL);
    init_catalogue_access(&catalogue, owner, directory);
    source.lookup = &catalogue.lookup;
    source.files = vfs;
    source.install = &packages.install;
    source.file_error = mount_file_error;
    *diagnostic = NULL;
    ready = mm_movie_content_prepare_source(name, bytes, bundled, defaults_loaded, dependencies,
                                             mm_vxp_load_default_source, &source);
    if (!ready)
    {
        if (catalogue_failed(&catalogue, source.catalog_status))
            *diagnostic = catalogue_error(&catalogue, source.catalog_status);
        else
        {
            if (source.mount.package.status == MM_VXP_INSTALL_VERIFY && owner->catalog)
                packages.root = mm_vxp_installed_catalog_root(owner->catalog);
            *diagnostic = default_mount_error(&packages, source.mount_status, &source.mount);
        }
    }
    clear_package_access(&packages);
    free(catalogue.error.message);
    return ready;
}

int mm_vxp_mount_installed_defaults(MMVxpInstalledCatalog *catalog, MMVfs *vfs, MMVmmDependencyList *dependencies,
                                     char **diagnostic)
{
    PackageAccess packages = {0};
    MMVxpDefaultMountResult result;
    MMVmmDependencyResult status;
    int ready;
    init_package_access(&packages, catalog ? mm_vxp_installed_catalog_root(catalog) : NULL);
    status = mm_vxp_installed_mount_defaults(catalog, vfs, dependencies, &packages.install,
                                             mount_file_error, &packages, &result);
    ready = status == MM_VMM_DEPENDENCIES_OK && !install_failed(&packages, result.package.status);
    *diagnostic = ready ? NULL : default_mount_error(&packages, status, &result);
    clear_package_access(&packages);
    return ready;
}
