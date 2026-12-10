// Licensed under the MIT License.
#ifndef STUDIO_VMM_CONTENT_H
#define STUDIO_VMM_CONTENT_H
#include "studio_vxp_store.h"
#include "mm/content_vfs.hpp"
#include "mm/movie_package.h"
#include <functional>

namespace StudioV3dmm
{
using MovieSelection = std::unique_ptr<MMMoviePackageSelection, decltype(&mm_movie_package_selection_close)>;
struct MoviePackages
{
    MovieSelection portable{nullptr, mm_movie_package_selection_close};
    std::vector<std::string> libraries;
};

void ReleaseMovieInstallation(void *);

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

MovieSelection DefaultMoviePackages(Store *);
void MountMovieDefaults(MM::Content::Vfs &, const MMMoviePackageSelection &, MMVmmDependencyList &);

// Studio supplies its native filename check. Marcus uses filesystem paths.
void MountMoviePackages(MM::Content::Vfs &, const MMMoviePackageSelection &,
                        const std::function<void(const std::filesystem::path &)> &validatePath = {},
                        MMVfsPortableMounts **previous = nullptr);
} // namespace StudioV3dmm
#endif
