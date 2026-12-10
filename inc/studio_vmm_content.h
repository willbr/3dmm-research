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
using MovieSelection = std::unique_ptr<MMMoviePackageSelection, decltype(&mm_movie_package_selection_close)>;

void ReleaseMovieInstallation(void *);

// Bind native VMM file operations and translate the save diagnostics.
void WriteMoviePackage(const std::filesystem::path &movie, const std::filesystem::path &destination,
                       MMMoviePackageWrite *, void *context);

// The catalogue provider is called lazily when the movie has an embedded
// dependency. An optional output list receives its external declarations.
MovieSelection ResolveMoviePackages(const MMVmmDependencyList &,
                                    const std::function<bool(const char *)> &libraryAvailable,
                                    const std::function<Store *()> &openCatalog,
                                    MMVmmDependencyList *libraries);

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
