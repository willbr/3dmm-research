// Licensed under the MIT License.
#ifndef STUDIO_VXP_STORE_H
#define STUDIO_VXP_STORE_H
#include "mm/v3dmm.h"
#include "mm/stock_content.h"
#include "mm/vxp_database.h"
#include <memory>

struct MMVxpInstalledCatalog;
struct MMVxpInstalledMembers;
struct MMVxpLazyCatalog;
struct MMVxpTagSourceNames;
struct MMVxpWritableMovie;
struct MMFilenameValue;
struct MMMovieContainer;
struct MMMoviePackageSelection;
struct MMMoviePackageState;
struct MMMovieSaveState;

namespace StudioV3dmm
{
using InstalledCatalog = std::unique_ptr<MMVxpInstalledCatalog, void (*)(MMVxpInstalledCatalog *)>;
using InstalledMembers = std::unique_ptr<MMVxpInstalledMembers, void (*)(void *)>;
using MovieSelection = std::unique_ptr<MMMoviePackageSelection, void (*)(MMMoviePackageSelection *)>;
struct PackageFileAccess;
InstalledCatalog OpenInstalledCatalog(const std::filesystem::path &root);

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
    bool AdmitMovie(const char *source, bool required, MMVmmStockLibraries (*readStock)(),
                    MMVxpWritableMovie &);
    bool OpenMovie(const MMFilenameValue *original, bool required, const MMFilenameValue *working,
                   MMMoviePackageState *, PackageFileAccess &, MMMovieContainer &, MMVmmStockLibraries (*readStock)());
    MMStockAccess SourceDirectory(const MMVxpTagSourceNames &, const MMStockAccessState *,
                                  const MMMoviePackageState *, const MMFilenameValue *) const;
    void ActivateDefaultPackages(MMMoviePackageState *, PackageFileAccess &, MMMovieContainer *,
                                 MMVmmStockLibraries (*readStock)());
    void ApplyMoviePackages(MMMovieSaveState *, const char *const *ids, std::size_t count, PackageFileAccess &);
    void SetEnabled(const std::string &hash, bool enabled);
};
} // namespace StudioV3dmm
#endif
