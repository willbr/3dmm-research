// Licensed under the MIT License.
#ifndef STUDIO_VMM_CONTENT_H
#define STUDIO_VMM_CONTENT_H
#include "studio_vxp_store.h"
#include "mm/content_vfs.hpp"
#include "mm/movie_package.h"
#include <exception>
#include <functional>

namespace StudioV3dmm
{
// Bind native VMM file operations and translate the save diagnostics.
void WriteMoviePackage(const std::filesystem::path &movie, const std::filesystem::path &destination,
                       MMMoviePackageWrite *, void *context);

void CheckDependencies(MMVmmDependencyResult, const MMVmmDependencyList &, std::size_t failed,
                       const MM::V3dmm::PublicationChecks &, MMVmmResult opened, bool privateContent);

MovieSelection DefaultMoviePackages(Store *);
void MountInstalledDefaults(MM::Content::Vfs &, MMVxpInstalledCatalog *, MMVmmDependencyList &);
void MountPrivateMoviePackages(MM::Content::Vfs &, const MMVmmDependencyList &, MMVmmWork &,
                               const std::function<MMVxpInstalledCatalog *()> &openCatalog);

struct PackageFileAccess
{
    void (*validatePath)(const char *utf8) = nullptr;
    std::exception_ptr error;

    static MMMoviePackageFiles Services(bool archivesFirst);
    void CheckMount(int status) const;
};
} // namespace StudioV3dmm
#endif
