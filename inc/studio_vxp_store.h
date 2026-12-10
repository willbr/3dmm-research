// Licensed under the MIT License.
#ifndef STUDIO_VXP_STORE_H
#define STUDIO_VXP_STORE_H
#include "mm/v3dmm.h"
#include "mm/vxp_database.h"
#include <functional>
#include <memory>

struct MMVxpInstalledCatalog;
struct MMVxpInstalledMembers;
struct MMMoviePackageSelection;
struct MMMovieSaveState;

namespace StudioV3dmm
{
using InstalledCatalog = std::unique_ptr<MMVxpInstalledCatalog, void (*)(MMVxpInstalledCatalog *)>;
using InstalledMembers = std::unique_ptr<MMVxpInstalledMembers, void (*)(void *)>;
using MovieSelection = std::unique_ptr<MMMoviePackageSelection, void (*)(MMMoviePackageSelection *)>;
struct PackageFileAccess;
InstalledCatalog OpenInstalledCatalog(const std::filesystem::path &root);
MMVxpInstalledMembers *ResolveInstalledMembers(MMVxpInstalledCatalog &, const char *id);

using PackageFiles = std::shared_ptr<MMVxpFiles>;
PackageFiles CreatePackageFiles();

struct Installation
{
    std::string name, author, hash;
    bool enabled = true;
    std::filesystem::path archive;
    PackageFiles files;
    std::string shortName, error;
    std::filesystem::path memberDirectory;
    std::size_t MemberCount() const { return mm_vxp_files_member_count(files.get()); }
    std::filesystem::path MemberPath(const std::string &name) const;
};
class Store
{
    std::filesystem::path root;
    std::vector<Installation> entries;
    InstalledCatalog catalog;
    Installation DescribeMembers(InstalledMembers) const;

  public:
    explicit Store(std::filesystem::path directory);
    ~Store();
    Store(const Store &) = delete;
    Store &operator=(const Store &) = delete;
    const std::vector<Installation> &Entries() const
    {
        return entries;
    }
    const MMVmmPackageCatalog *CatalogSnapshot() const;
    const std::filesystem::path &Root() const
    {
        return root;
    }
    Installation Install(const MM::V3dmm::Range &source);
    InstalledMembers InstallMembers(const MMVmmRetainedDependency &source);
    // Metadata listing performs no package I/O. Resolve only applied packages;
    // unchanged, previously verified files reuse their persisted fingerprints.
    Installation Resolve(std::string hash, bool forceValidation = false);
    InstalledMembers ResolveMembers(std::string hash, bool forceValidation = false);
    // Open the catalogue lazily after checking the movie's stock libraries.
    static MovieSelection ResolveMoviePackages(const MMVmmDependencyList &,
        const std::function<bool(const char *)> &libraryAvailable, const std::function<Store *()> &openCatalog,
        MMVmmDependencyList *libraries);
    MovieSelection DefaultMoviePackages();
    void ApplyMoviePackages(MMMovieSaveState *, const char *const *ids, std::size_t count, PackageFileAccess &);
    void SetEnabled(const std::string &hash, bool enabled);
};
} // namespace StudioV3dmm
#endif
