// Licensed under the MIT License.
#ifndef STUDIO_VMM_CONTENT_H
#define STUDIO_VMM_CONTENT_H
#include "studio_vxp_store.h"
#include "mm/content_vfs.hpp"
#include "mm/movie_package.h"
#include "mm/vmm_private.h"
#include "mm/vxp_selection.h"
#include <exception>
#include <string_view>

namespace StudioV3dmm
{
// Bind native VMM file operations and translate the save diagnostics.
void WriteMoviePackage(const std::filesystem::path &movie, const std::filesystem::path &destination,
                       MMMoviePackageWrite *, void *context);

void CheckDependencies(MMVmmDependencyResult, const MMVmmDependencyList &, std::size_t failed,
                       const MM::V3dmm::PublicationChecks &, MMVmmResult opened, bool privateContent);

void MountInstalledDefaults(MM::Content::Vfs &, MMVxpInstalledCatalog *, MMVmmDependencyList &);
void PrepareMovieSource(MM::Content::Vfs &, MMVxpLazyCatalog &, const char *directory, MMVmmDependencyList &,
                        std::string_view name, int bundled, int &defaultsLoaded);
struct InstallAccess
{
    const std::filesystem::path &root;
    std::exception_ptr error;
    MM::V3dmm::PublicationChecks checks;
    MMVmmWriteHooks hooks;
    std::string diagnostic;

    explicit InstallAccess(const std::filesystem::path &);
    MMVxpInstallServices Services();
    void FileError(const char *) noexcept;
    static void ReportFileError(void *, const char *) noexcept;
};

class PrivateMovieAdmission
{
    std::filesystem::path root;
    InstallAccess access;
    std::exception_ptr catalogError;
    MMVxpInstallServices install;
    MMVxpCatalogLookup lookup;
    MMVmmPrivateCatalog catalog;
    MMVmmPrivateAdmission admission;

    static void Failed(void *, const MMVmmDependencyList *, MMVmmDependencyResult, const MMVmmPrivateResult *) noexcept;

  public:
    PrivateMovieAdmission(MM::Content::Vfs &, MMVxpLazyCatalog *, const char *directory);
    PrivateMovieAdmission(const PrivateMovieAdmission &) = delete;
    PrivateMovieAdmission &operator=(const PrivateMovieAdmission &) = delete;
    MMVmmPrivateAdmission *Handle() { return &admission; }
    void Check() const;
};

struct WritableMovieAdmission
{
    MMVxpWritableMovie value{};
    WritableMovieAdmission() = default;
    ~WritableMovieAdmission() { mm_vxp_writable_movie_close(&value); }
    WritableMovieAdmission(const WritableMovieAdmission &) = delete;
    WritableMovieAdmission &operator=(const WritableMovieAdmission &) = delete;
};

struct PackageFileAccess
{
    void (*validatePath)(const char *utf8) = nullptr;
    std::exception_ptr error;

    static MMMoviePackageFiles Services(bool archivesFirst);
    void CheckMount(int status) const;
};

void CheckActivation(MMMoviePackageResult, const PackageFileAccess &, int mountError);
} // namespace StudioV3dmm
#endif
