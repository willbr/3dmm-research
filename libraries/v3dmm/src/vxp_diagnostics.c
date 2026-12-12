/* Licensed under the MIT License. */
#include "mm/vxp_diagnostics.h"
#include "mm/content_vfs.h"
#include "mm/file_diagnostics.h"
#include "mm/native_path.h"
#include <stdlib.h>

static char *message(const char *text)
{
    return mm_diagnostic_join(&text, 1);
}

static char *with_detail(const char *prefix, const char *detail, const char *suffix)
{
    const char *parts[3];
    parts[0] = prefix;
    parts[1] = detail;
    parts[2] = suffix;
    return mm_diagnostic_join(parts, 3);
}

char *mm_vxp_package_error_message(MMVxpResult status, MMZip *zip, MMU32 failed)
{
    const char *text = mm_vxp_error(status);
    const size_t length = zip ? mm_zip_name(zip, failed, NULL, 0) : 0;
    char *name, *result;
    if (length <= 1)
        return message(text);
    name = malloc(length);
    if (!name)
        return NULL;
    result = mm_zip_name(zip, failed, name, length) == length ? with_detail(text, ": ", name) : message(text);
    free(name);
    return result;
}

char *mm_vxp_name_conflict_message(const char *name)
{
    return with_detail("A different VXP with this name is already installed: ", name, "");
}

static char *verification_error(const char *root, const MMVxpInstallResult *result)
{
    const char *parts[4];
    char *directory, *text;
    switch (result->verification)
    {
    case MM_VXP_FILES_EMPTY: return message("Installed VXP has no cached files");
    case MM_VXP_FILES_INVALID: return message("Invalid VXP cached filename or hash");
    case MM_VXP_FILES_UNSTABLE: return message("Installed VXP changed during verification");
    case MM_VXP_FILES_MEMORY: return NULL;
    case MM_VXP_FILES_MISSING: parts[0] = "Installed VXP content is missing or changed: "; break;
    case MM_VXP_FILES_HASH_READ: parts[0] = "Cannot hash file: "; break;
    case MM_VXP_FILES_HASH_CHANGED: parts[0] = "Installed VXP content has changed: "; break;
    default: return message("Cannot verify VXP files");
    }
    directory = mm_native_child_path_utf8(root ? root : "", result->hash);
    if (!directory)
        return NULL;
    parts[1] = directory;
    parts[2] = "/";
    parts[3] = result->failed_filename;
    text = mm_diagnostic_join(parts, 4);
    free(directory);
    return text;
}

char *mm_vxp_install_error_message(const char *root, MMVxpInstallStatus status, const MMVxpInstallResult *result,
                                   const MMVxpDbError *database)
{
    switch (status)
    {
    case MM_VXP_INSTALL_MEMORY: return NULL;
    case MM_VXP_INSTALL_STAGE: return message("Cannot create VXP staging directory");
    case MM_VXP_INSTALL_SOURCE:
        if (result->source == MM_VMM_NO_MEMORY)
            return NULL;
        if (result->source != MM_VMM_OK)
            return message(mm_vmm_error(result->source));
        break;
    case MM_VXP_INSTALL_HASH: return message("Cannot hash staged VXP content");
    case MM_VXP_INSTALL_CHUNKY:
        if (result->chunky == MM_CHUNK_ARCHIVE_GRAPH)
            return message("VXP content has an invalid child graph");
        if (result->chunky == MM_CHUNK_ARCHIVE_PAYLOAD)
            return message("Invalid VXP chunk payload");
        return message("Invalid VXP chunky content");
    case MM_VXP_INSTALL_EXTRACT:
        return result->extract == MM_VXP_MEMORY ? NULL : message(mm_vxp_error(result->extract));
    case MM_VXP_INSTALL_MANIFEST: return message("Cannot save or read VXP content hashes");
    case MM_VXP_INSTALL_MANIFEST_HASH: return message("Invalid installed VXP content hash");
    case MM_VXP_INSTALL_LEGACY_CATALOG: return message("Invalid legacy VXP catalog entries");
    case MM_VXP_INSTALL_DUPLICATE_ID: return message("Duplicate VXP catalog identity");
    case MM_VXP_INSTALL_PUBLISH: return message("Cannot publish VXP installation");
    case MM_VXP_INSTALL_DATABASE:
        if (database)
            return database->memory ? NULL : message(database->message);
        break;
    case MM_VXP_INSTALL_INVALID_ID: return message("Invalid VXP installation identity");
    case MM_VXP_INSTALL_ARCHIVE: return message("Cannot open installed VXP archive");
    case MM_VXP_INSTALL_LOCATION: return message("Invalid VXP installation directory");
    case MM_VXP_INSTALL_VERIFY: return verification_error(root, result);
    case MM_VXP_INSTALL_OK:
    case MM_VXP_INSTALL_EXISTING:
    case MM_VXP_INSTALL_HOST:
        break;
    }
    return message("Cannot install VXP package");
}

char *mm_vxp_catalog_error_message(MMVxpCatalogPathOperation operation, const char *path, int error)
{
    const MMFileDiagnosticStyle style = mm_file_diagnostic_style();
    const char *absolute = "absolute", *create = "create_directories";
    if (style == MM_FILE_DIAGNOSTIC_LIBSTDCXX)
    {
        absolute = "cannot make absolute path";
        create = "cannot create directories";
    }
    else if (style == MM_FILE_DIAGNOSTIC_LIBCPP)
    {
        absolute = "in absolute";
        create = "in create_directories";
    }
    switch (operation)
    {
    case MM_VXP_CATALOG_PATH_STATUS: return mm_file_status_error(path, error);
    case MM_VXP_CATALOG_PATH_ABSOLUTE: return mm_file_path_error(absolute, error, path, NULL);
    case MM_VXP_CATALOG_PATH_CREATE: return mm_file_path_error(create, error, path, NULL);
    case MM_VXP_CATALOG_PATH_CANONICAL: return mm_file_canonical_error(path, error);
    case MM_VXP_CATALOG_PATH_LINK_STATUS: return mm_file_path_error("symlink_status", error, path, NULL);
    case MM_VXP_CATALOG_PATH_SYMLINK: return message("VXP catalog is a symbolic link");
    }
    return message("Cannot open the VXP catalog");
}

char *mm_vxp_mount_file_error_message(const char *location, MMVxpMountFileFailure failure)
{
    if (failure == MM_VXP_MOUNT_FILE_NAME)
        return message("VXP content path cannot be represented by the movie engine");
    return with_detail("Cannot read size of VXP member: ", location, "");
}

char *mm_vxp_mount_error_message(int status, int require_native_name)
{
    if (status == MM_VFS_MEMORY)
        return NULL;
    if (status == MM_VFS_BUDGET)
        return message(require_native_name ? "Active VXP content exceeds its disk budget" :
                                             "Applied portable content exceeds its disk budget");
    return with_detail(mm_vfs_error(status), " in v3dmm", "");
}

char *mm_vmm_dependency_error_message(MMVmmDependencyResult status, const MMVmmDependencyList *dependencies,
                                       size_t failed, int private_content)
{
    if (status == MM_VMM_LIBRARY_MISSING)
    {
        const MMVmmRetainedDependency *row = mm_vmm_dependency_list_at(dependencies, failed);
        if (row)
        {
            if (private_content)
                return with_detail("This VMM requires an unavailable or disabled library: ", row->name, "");
            return with_detail("This VMM needs an external expansion that is not installed or enabled: ",
                               row->name, ". Use Options > Expansions.");
        }
    }
    if (status == MM_VMM_PACKAGE_NAME_MISMATCH)
        return message("Embedded VXP name does not match its VMM dependency");
    if (status == MM_VMM_DEPENDENCIES_MEMORY)
        return NULL;
    return message("Cannot resolve VMM dependencies");
}
