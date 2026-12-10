// Licensed under the MIT License.
#ifndef STUDIO_VXP_STORE_H
#define STUDIO_VXP_STORE_H
#include "mm/v3dmm.h"
#include "mm/vxp_database.h"
#include <memory>

struct MMVxpInstalledCatalog;
struct MMVxpInstalledMembers;

namespace StudioV3dmm
{
using InstalledCatalog = std::unique_ptr<MMVxpInstalledCatalog, void (*)(MMVxpInstalledCatalog *)>;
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
    std::unique_ptr<MMVmmPackageCatalog, decltype(&mm_vmm_package_catalog_close)> identities{
        nullptr, mm_vmm_package_catalog_close};
    std::unique_ptr<MMVxpDatabase, decltype(&mm_vxp_db_close)> catalog{nullptr, mm_vxp_db_close};
    void ReloadCatalog();

  public:
    explicit Store(std::filesystem::path directory);
    ~Store();
    Store(const Store &) = delete;
    Store &operator=(const Store &) = delete;
    const std::vector<Installation> &Entries() const
    {
        return entries;
    }
    const MMVmmPackageCatalog *CatalogSnapshot() const { return identities.get(); }
    const std::filesystem::path &Root() const
    {
        return root;
    }
    Installation Install(const MM::V3dmm::Range &source);
    // Metadata listing performs no package I/O. Resolve only applied packages;
    // unchanged, previously verified files reuse their persisted fingerprints.
    Installation Resolve(std::string hash, bool forceValidation = false);
    void SetEnabled(const std::string &hash, bool enabled);
};
} // namespace StudioV3dmm
#endif
