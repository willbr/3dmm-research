// Licensed under the MIT License.
#include "studio_vmm_content.h"
#include "mm/vmm_private.h"
#include "mm/vxp_installed.h"
#include "mm/vxp_mount.h"
#include <exception>
#include <stdexcept>

namespace StudioV3dmm
{
namespace
{
namespace V = MM::V3dmm;

void CheckArchive(MMVmmResult status)
{
    if (status == MM_VMM_NO_MEMORY) throw std::bad_alloc();
    if (status != MM_VMM_OK) throw std::runtime_error(mm_vmm_error(status));
}
} // namespace

void CheckDependencies(MMVmmDependencyResult status, const MMVmmDependencyList &dependencies, std::size_t failed,
                       const V::PublicationChecks &checks, MMVmmResult opened, bool privateContent)
{
    if (opened == MM_VMM_NO_MEMORY) throw std::bad_alloc();
    checks.Check(opened);
    if (status == MM_VMM_LIBRARY_MISSING)
    {
        const auto *row = mm_vmm_dependency_list_at(&dependencies, failed);
        const std::string name(row->name, row->name_length);
        if (privateContent) throw std::runtime_error("This VMM requires an unavailable or disabled library: " + name);
        throw std::runtime_error("This VMM needs an external expansion that is not installed or enabled: " +
                                 name + ". Use Options > Expansions.");
    }
    if (status == MM_VMM_PACKAGE_NAME_MISMATCH)
        throw std::runtime_error("Embedded VXP name does not match its VMM dependency");
    if (status == MM_VMM_DEPENDENCIES_MEMORY) throw std::bad_alloc();
    if (status != MM_VMM_DEPENDENCIES_OK) throw std::runtime_error("Cannot resolve VMM dependencies");
}

namespace
{
struct PrivateCatalogHost
{
    const std::function<MMVxpInstalledCatalog *()> &openCatalog;
    MMVxpInstalledCatalog *catalog = nullptr;
    std::exception_ptr error;

    static int Open(void *context, const MMVmmPackageCatalog **snapshot) noexcept
    {
        auto &host = *static_cast<PrivateCatalogHost *>(context);
        try
        {
            host.catalog = host.openCatalog();
            *snapshot = mm_vxp_installed_catalog_entries(host.catalog);
            return 1;
        }
        catch (...) { host.error = std::current_exception(); return 0; }
    }

    static int Resolve(void *context, const char *id, MMVmmStagedPackage *view, void **owner) noexcept
    {
        auto &host = *static_cast<PrivateCatalogHost *>(context);
        try
        {
            auto *members = ResolveInstalledMembers(*host.catalog, id);
            *view = {mm_vxp_installed_members_directory(members), mm_vxp_installed_members_files(members)};
            *owner = members;
            return 1;
        }
        catch (...) { host.error = std::current_exception(); return 0; }
    }

    static void FileError(void *context, const char *location) noexcept
    {
        auto &host = *static_cast<PrivateCatalogHost *>(context);
        try { throw std::runtime_error(std::string("Cannot read size of VXP member: ") + location); }
        catch (...) { host.error = std::current_exception(); }
    }
};

int FileSize(void *context, const char *location, MMVfsPosition *size) noexcept
{
    auto &files = *static_cast<PackageFileAccess *>(context);
    try
    {
        if (files.validatePath) files.validatePath(location);
        if (!mm_vxp_mount_file_size(location, size))
            throw std::runtime_error(std::string("Cannot read size of VXP member: ") + location);
        return 1;
    }
    catch (...)
    {
        files.error = std::current_exception();
        return 0;
    }
}
} // namespace

MMMoviePackageFiles PackageFileAccess::Services(bool archivesFirst)
{
    return {mm_vxp_installed_movie_mounts, FileSize, archivesFirst};
}

void PackageFileAccess::CheckMount(int status) const
{
    if (error) std::rethrow_exception(error);
    if (status == MM_VFS_MEMORY)
        throw std::bad_alloc();
    if (status == MM_VFS_BUDGET)
        throw std::runtime_error(validatePath ? "Active VXP content exceeds its disk budget"
                                             : "Applied portable content exceeds its disk budget");
    if (status != MM_VFS_OK)
        throw std::runtime_error(std::string(mm_vfs_error(status)) + " in v3dmm");
}

void WriteMoviePackage(const std::filesystem::path &movie, const std::filesystem::path &destination,
                       MMMoviePackageWrite *write, void *writer)
{
    const auto source = std::filesystem::absolute(movie).u8string();
    const auto output = std::filesystem::absolute(destination).u8string();
    V::PublicationChecks checks;
    const auto hooks = checks.Hooks();
    const MMMoviePackageSaveFiles files{source.c_str(), output.c_str(), &hooks, nullptr, mm_vxp_installed_movie_archive,
        mm_vmm_retain_archive_file, mm_vmm_source_close, mm_vmm_publish_movie};
    MMMoviePackageSaveResult result{};
    if (write(writer, &files, &result))
        return;
    CheckArchive(result.archive);
    if (result.plan != MM_VMM_DEPENDENCIES_OK)
        throw std::runtime_error("Cannot plan active VMM dependencies");
    checks.CheckPublished(result.publish, result.write);
}

MovieSelection DefaultMoviePackages(Store *catalog)
{
    struct Selection
    {
        Store *catalog;
        std::exception_ptr error;
    } selection{catalog, {}};
    const MMMoviePackageCatalog host{&selection, catalog ? catalog->CatalogSnapshot() : nullptr,
        [](void *p, const char *id, MMMoviePackageEntry *entry) noexcept -> int {
            auto &state = *static_cast<Selection *>(p);
            try
            {
                auto package = state.catalog->ResolveMembers(id);
                mm_vxp_installed_movie_entry(package.release(), entry);
                return 1;
            }
            catch (...) { state.error = std::current_exception(); return 0; }
        }, mm_vxp_installed_members_close};
    MMMoviePackageSelection *prepared = nullptr;
    const auto result = mm_movie_package_select_defaults(&host, &prepared);
    if (selection.error) std::rethrow_exception(selection.error);
    if (result == MM_MOVIE_PACKAGE_MEMORY) throw std::bad_alloc();
    if (result != MM_MOVIE_PACKAGE_CHANGED) throw std::runtime_error("Cannot resolve the default VXP packages");
    return {prepared, mm_movie_package_selection_close};
}

void MountPrivateMoviePackages(MM::Content::Vfs &filesystem, const MMVmmDependencyList &dependencies, MMVmmWork &work,
                               const std::function<MMVxpInstalledCatalog *()> &openCatalog)
{
    PrivateCatalogHost host{openCatalog, nullptr, {}};
    const MMVmmPrivateCatalog catalog{&host, PrivateCatalogHost::Open, PrivateCatalogHost::Resolve,
        mm_vxp_installed_members_close, PrivateCatalogHost::FileError};
    V::PublicationChecks checks;
    const auto hooks = checks.Hooks();
    MMVmmPrivateResult result;
    const auto status = mm_vmm_mount_private_dependencies(&work, filesystem.Handle(), &dependencies, &catalog,
        hooks.package_error, hooks.context, &result);
    if (host.error) std::rethrow_exception(host.error);
    if (result.staged == MM_VXP_MEMORY) throw std::bad_alloc();
    if (result.staged != MM_VXP_OK) throw std::runtime_error(mm_vxp_error(result.staged));
    PackageFileAccess{}.CheckMount(result.mount);
    CheckDependencies(status, dependencies, result.failed, checks, result.opened, true);
}
} // namespace StudioV3dmm
