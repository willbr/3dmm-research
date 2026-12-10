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
struct MoviePackages
{
    MovieSelection portable{nullptr, mm_movie_package_selection_close};
    std::vector<std::string> libraries;
};

void ReleaseMovieInstallation(void *);

// Build the active-catalog VMM declarations and open only selected archives.
MM::V3dmm::DependencyList ActiveMovieDependencies(const std::vector<std::string> &libraries,
                                                 const MMMoviePackageSelection &portable);

// A private workspace leaves the installed catalog unchanged. The catalog
// provider is called lazily when the movie has an embedded dependency.
MoviePackages ResolveMoviePackages(const MMVmmDependencyList &,
                                  const std::function<bool(const char *)> &libraryAvailable,
                                  const std::function<Store *()> &openCatalog,
                                  MMVmmWork *privateWorkspace = nullptr);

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
