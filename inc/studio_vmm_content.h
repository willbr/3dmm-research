// Licensed under the MIT License.
#ifndef STUDIO_VMM_CONTENT_H
#define STUDIO_VMM_CONTENT_H
#include "studio_vxp_store.h"
#include "mm/content_vfs.hpp"
#include <functional>

namespace StudioV3dmm
{
struct MoviePackages
{
    std::vector<Installation> portable;
    std::vector<std::string> libraries;
};

// Build the active-catalog VMM declarations and open only selected archives.
MM::V3dmm::DependencyList ActiveMovieDependencies(const std::vector<std::string> &libraries,
                                                 const std::vector<Installation> &portable);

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
                        const std::function<void(const std::filesystem::path &)> &validatePath = {},
                        MMVfsPortableMounts **previous = nullptr);
} // namespace StudioV3dmm
#endif
