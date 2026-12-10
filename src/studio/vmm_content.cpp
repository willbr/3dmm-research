// Licensed under the MIT License.
#include "studio_vmm_content.h"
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

void CheckActivation(MMMoviePackageResult status, const PackageFileAccess &files, int mountError)
{
    files.CheckMount(mountError);
    if (status == MM_MOVIE_PACKAGE_MEMORY)
        throw std::bad_alloc();
    if (status == MM_MOVIE_PACKAGE_INVALID_ID)
        throw std::runtime_error("An applied package is missing or selected more than once.");
    if (status == MM_MOVIE_PACKAGE_RESOLVE_FAILED)
        throw std::runtime_error("Cannot resolve an applied VXP package.");
    if (status == MM_MOVIE_PACKAGE_MOUNT_FAILED)
        throw std::runtime_error("Cannot activate the movie's portable packages");
    if (status == MM_MOVIE_PACKAGE_NO_DOCUMENT)
        throw std::runtime_error("Open a movie before applying packages.");
}

} // namespace StudioV3dmm
