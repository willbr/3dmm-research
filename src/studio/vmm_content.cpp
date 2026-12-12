// Licensed under the MIT License.
#include "studio_vmm_content.h"
#include "mm/file_identity.hpp"
#include "mm/native_movie_save.h"
#include "mm/vxp_diagnostics.h"
#include "mm/vxp_installed.h"
#include "mm/vxp_mount.h"
#include <cstdlib>
#include <exception>
#include <memory>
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

[[noreturn]] void ThrowDiagnostic(char *text)
{
    const std::unique_ptr<char, decltype(&std::free)> message(text, std::free);
    if (!message)
        throw std::bad_alloc();
    throw std::runtime_error(message.get());
}

void CheckDependencies(MMVmmDependencyResult status, const MMVmmDependencyList &dependencies, std::size_t failed,
                       const V::PublicationChecks &checks, MMVmmResult opened, bool privateContent)
{
    if (opened == MM_VMM_NO_MEMORY) throw std::bad_alloc();
    checks.Check(opened);
    if (status != MM_VMM_DEPENDENCIES_OK)
        ThrowDiagnostic(mm_vmm_dependency_error_message(status, &dependencies, failed, privateContent));
}

std::exception_ptr MountFileError(const char *location, MMVxpMountFileFailure failure) noexcept
{
    try
    {
        ThrowDiagnostic(mm_vxp_mount_file_error_message(location, failure));
    }
    catch (...) { return std::current_exception(); }
}

PackageFileAccess::PackageFileAccess(bool requireNativeName) : native{this, ReportFileError, requireNativeName} {}

void PackageFileAccess::ReportFileError(void *context, const char *location, MMVxpMountFileFailure failure) noexcept
{
    static_cast<PackageFileAccess *>(context)->error = MountFileError(location, failure);
}

MMMoviePackageFiles PackageFileAccess::Services(bool archivesFirst)
{
    return {mm_vxp_installed_movie_mounts, mm_vxp_measure_mount_file, archivesFirst};
}

void PackageFileAccess::CheckMount(int status) const
{
    if (error) std::rethrow_exception(error);
    if (status != MM_VFS_OK)
        ThrowDiagnostic(mm_vxp_mount_error_message(status, native.require_native_name));
}

void WriteMoviePackage(const char *movie, const char *destination, MMMoviePackageWrite *write, void *writer)
{
    V::PublicationChecks checks;
    const auto hooks = checks.Hooks();
    MMVxpMovieSaveResult result;
    if (mm_vxp_write_movie_package(movie, destination, &hooks, write, writer, &result))
        return;
    if (result.path_error)
        throw std::filesystem::filesystem_error("absolute", std::filesystem::u8path(result.path ? result.path : ""),
                                                MM::NativeFileError(result.path_error));
    CheckArchive(result.written.archive);
    if (result.written.plan != MM_VMM_DEPENDENCIES_OK)
        throw std::runtime_error("Cannot plan active VMM dependencies");
    checks.CheckPublished(result.written.publish, result.written.write);
}

void WriteNamedMoviePackage(const MMFilenameValue *working, const MMFilenameValue *destination,
                            MMMoviePackageWrite *write, void *writer)
{
    MMNativeMovieSaveNames names;
    const auto status = mm_native_movie_save_names(working, destination, &names);
    if (status == MM_NATIVE_MOVIE_SAVE_NEEDS_VMM)
        throw std::runtime_error("This movie uses V3DMM content. Save it with a .vmm filename.");
    if (status != MM_NATIVE_MOVIE_SAVE_NAMES_OK)
        throw std::runtime_error("VMM save path cannot be represented as UTF-8");
    WriteMoviePackage(names.working, names.destination, write, writer);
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
