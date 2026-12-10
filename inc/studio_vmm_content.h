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

// Build the active-catalog VMM declarations and open only selected archives.
MM::V3dmm::DependencyList ActiveMovieDependencies(const MMVmmDependencyList *libraries,
                                                 const MMMoviePackageSelection &portable);

// A private workspace leaves the installed catalog unchanged. The catalog
// provider is called lazily when the movie has an embedded dependency. An
// optional output list receives the movie's external declarations.
MovieSelection ResolveMoviePackages(const MMVmmDependencyList &,
                                    const std::function<bool(const char *)> &libraryAvailable,
                                    const std::function<Store *()> &openCatalog,
                                    MMVmmDependencyList *libraries, MMVmmWork *privateWorkspace = nullptr);

MovieSelection DefaultMoviePackages(Store *);
void MountMovieDefaults(MM::Content::Vfs &, const MMMoviePackageSelection &, MMVmmDependencyList &);
void MountMoviePackages(MM::Content::Vfs &, const MMMoviePackageSelection &);

struct PackageFileAccess
{
    void (*validatePath)(const std::filesystem::path &) = nullptr;
    std::exception_ptr error;

    static MMMoviePackageFiles Services(bool archivesFirst);
    void CheckMount(int status) const;
};
} // namespace StudioV3dmm
#endif
