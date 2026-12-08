// Licensed under the MIT License.
#ifndef STUDIO_VMM_CONTENT_H
#define STUDIO_VMM_CONTENT_H
#include "studio_vxp_store.h"
#include "mm/content_vfs.hpp"
#include "mm/movie_package.h"
#include <functional>

namespace StudioV3dmm
{
struct MoviePackages
{
    std::vector<Installation> portable;
    std::vector<std::string> libraries;
};

using MovieSelection = std::unique_ptr<MMMoviePackageSelection, decltype(&mm_movie_package_selection_close)>;
void ReleaseMovieInstallation(void *);
MovieSelection RetainMoviePackages(std::vector<Installation>);

// Build the active-catalog VMM declarations and open only selected archives.
MM::V3dmm::DependencyList ActiveMovieDependencies(const std::vector<std::string> &libraries,
                                                 const MMMoviePackageSelection &portable);

// A private materializer leaves the installed catalog unchanged. The catalog
// provider is called lazily when the movie has an embedded dependency.
using PrivatePackage = std::function<Installation(const MM::V3dmm::Range &, std::size_t,
                                                  const MM::V3dmm::Package &)>;
MoviePackages ResolveMoviePackages(const MMVmmDependencyList &,
                                  const std::function<bool(const char *)> &libraryAvailable,
                                  const std::function<Store *()> &openCatalog,
                                  const PrivatePackage &materialize = {});

std::vector<Installation> DefaultMoviePackages(Store &);

// Studio supplies its native filename check. Marcus uses filesystem paths.
void MountMoviePackages(MM::Content::Vfs &, const std::vector<Installation> &,
                        const std::function<void(const std::filesystem::path &)> &validatePath = {});
void MountMoviePackages(MM::Content::Vfs &, const MMMoviePackageSelection &,
                        const std::function<void(const std::filesystem::path &)> &validatePath,
                        MMVfsPortableMounts **previous);
} // namespace StudioV3dmm
#endif
