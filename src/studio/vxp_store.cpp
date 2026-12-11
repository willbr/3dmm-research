// Licensed under the MIT License.
#include "studio_vmm_content.h"
#include "mm/file_identity.hpp"
#include "mm/movie_content_resolver.h"
#include "mm/vxp_selection.h"
#include <cstdlib>
#include <exception>
#include <stdexcept>
namespace StudioV3dmm
{
namespace
{
namespace fs = std::filesystem;
namespace V = MM::V3dmm;
void Require(bool value, const std::string &message)
{
    if (!value)
        throw std::runtime_error(message);
}
bool HashIdentity(const std::string &hash)
{
    return mm_sha256_text_valid(hash.data(), hash.size()) != 0;
}

[[noreturn]] void ThrowCatalogError(const MMVxpDbError &error)
{
    if (error.memory)
        throw std::bad_alloc();
    throw std::runtime_error(error.message);
}

} // namespace

InstallAccess::InstallAccess(const fs::path &root) : root(root), hooks(checks.Hooks()) {}

MMVxpInstallServices InstallAccess::Services()
{
    return {this,
        [](void *context, const char *name) noexcept {
            auto &store = *static_cast<InstallAccess *>(context);
            try { throw std::runtime_error(std::string("A different VXP with this name is already installed: ") + name); }
            catch (...) { store.error = std::current_exception(); }
        },
        &hooks};
}

void InstallAccess::FileError(const char *location) noexcept
{
    try { throw std::runtime_error(std::string("Cannot read size of VXP member: ") + location); }
    catch (...) { error = std::current_exception(); }
}

void InstallAccess::ReportFileError(void *context, const char *path) noexcept
{
    static_cast<InstallAccess *>(context)->FileError(path);
}

namespace
{
[[noreturn]] void ThrowVerification(const MMVxpInstallResult &result, const fs::path &root)
{
    const char *message;
    switch (result.verification)
    {
    case MM_VXP_FILES_EMPTY: throw std::runtime_error("Installed VXP has no cached files");
    case MM_VXP_FILES_INVALID: throw std::runtime_error("Invalid VXP cached filename or hash");
    case MM_VXP_FILES_UNSTABLE: throw std::runtime_error("Installed VXP changed during verification");
    case MM_VXP_FILES_MEMORY: throw std::bad_alloc();
    case MM_VXP_FILES_MISSING: message = "Installed VXP content is missing or changed: "; break;
    case MM_VXP_FILES_HASH_READ: message = "Cannot hash file: "; break;
    case MM_VXP_FILES_HASH_CHANGED: message = "Installed VXP content has changed: "; break;
    default: throw std::runtime_error("Cannot verify VXP files");
    }
    throw std::runtime_error(message + (root / result.hash).u8string() + "/" + result.failed_filename);
}

void CheckInstall(MMVxpInstallStatus status, const MMVxpInstallResult &result, const MMVxpDbError *databaseError,
                  const InstallAccess &access)
{
    if (access.error)
        std::rethrow_exception(access.error);
    switch (status)
    {
    case MM_VXP_INSTALL_OK:
    case MM_VXP_INSTALL_EXISTING: return;
    case MM_VXP_INSTALL_MEMORY: throw std::bad_alloc();
    case MM_VXP_INSTALL_STAGE: throw std::runtime_error("Cannot create VXP staging directory");
    case MM_VXP_INSTALL_SOURCE:
        if (result.source == MM_VMM_NO_MEMORY)
            throw std::bad_alloc();
        access.checks.Check(result.source);
        break;
    case MM_VXP_INSTALL_HASH: throw std::runtime_error("Cannot hash staged VXP content");
    case MM_VXP_INSTALL_CHUNKY:
        if (result.chunky == MM_CHUNK_ARCHIVE_GRAPH)
            throw std::runtime_error("VXP content has an invalid child graph");
        if (result.chunky == MM_CHUNK_ARCHIVE_PAYLOAD)
            throw std::runtime_error("Invalid VXP chunk payload");
        throw std::runtime_error("Invalid VXP chunky content");
    case MM_VXP_INSTALL_EXTRACT:
        if (result.extract == MM_VXP_MEMORY)
            throw std::bad_alloc();
        throw std::runtime_error(mm_vxp_error(result.extract));
    case MM_VXP_INSTALL_MANIFEST: throw std::runtime_error("Cannot save or read VXP content hashes");
    case MM_VXP_INSTALL_MANIFEST_HASH: throw std::runtime_error("Invalid installed VXP content hash");
    case MM_VXP_INSTALL_LEGACY_CATALOG: throw std::runtime_error("Invalid legacy VXP catalog entries");
    case MM_VXP_INSTALL_DUPLICATE_ID: throw std::runtime_error("Duplicate VXP catalog identity");
    case MM_VXP_INSTALL_PUBLISH: throw std::runtime_error("Cannot publish VXP installation");
    case MM_VXP_INSTALL_DATABASE:
        if (databaseError)
            ThrowCatalogError(*databaseError);
        break;
    case MM_VXP_INSTALL_INVALID_ID: throw std::runtime_error("Invalid VXP installation identity");
    case MM_VXP_INSTALL_ARCHIVE: throw std::runtime_error("Cannot open installed VXP archive");
    case MM_VXP_INSTALL_LOCATION: throw std::runtime_error("Invalid VXP installation directory");
    case MM_VXP_INSTALL_VERIFY: ThrowVerification(result, access.root);
    case MM_VXP_INSTALL_HOST: break;
    }
    throw std::runtime_error("Cannot install VXP package");
}

const char *DescribeLegacyFailure(void *context, MMVxpInstallStatus status, const MMVxpInstallResult *result) noexcept
{
    auto &access = *static_cast<InstallAccess *>(context);
    try
    {
        try { CheckInstall(status, *result, nullptr, access); }
        catch (const std::exception &error)
        {
            access.diagnostic = error.what();
            access.error = nullptr;
            access.checks = {};
            return access.diagnostic.c_str();
        }
    }
    catch (...) { access.error = std::current_exception(); }
    return nullptr;
}

void CaptureCatalogPathError(void *context, MMVxpCatalogPathOperation operation, const char *path, int error) noexcept
{
    try
    {
#if defined(__GLIBCXX__) && !defined(_WIN32)
        constexpr auto absolute = "cannot make absolute path", create = "cannot create directories";
#elif defined(_LIBCPP_VERSION) && !defined(_WIN32)
        constexpr auto absolute = "in absolute", create = "in create_directories";
#else
        constexpr auto absolute = "absolute", create = "create_directories";
#endif
        const auto nativePath = fs::u8path(path);
        switch (operation)
        {
        case MM_VXP_CATALOG_PATH_STATUS: throw MM::FileStatusError(nativePath, error);
        case MM_VXP_CATALOG_PATH_ABSOLUTE: throw fs::filesystem_error(absolute, nativePath, MM::NativeFileError(error));
        case MM_VXP_CATALOG_PATH_CREATE: throw fs::filesystem_error(create, nativePath, MM::NativeFileError(error));
        case MM_VXP_CATALOG_PATH_CANONICAL: throw MM::CanonicalFileError(nativePath, error);
        case MM_VXP_CATALOG_PATH_LINK_STATUS: throw fs::filesystem_error("symlink_status", nativePath, MM::NativeFileError(error));
        case MM_VXP_CATALOG_PATH_SYMLINK: throw std::runtime_error("VXP catalog is a symbolic link");
        }
    }
    catch (...) { *static_cast<std::exception_ptr *>(context) = std::current_exception(); }
}

struct CatalogView
{
    const fs::path &root;
    std::vector<Installation> entries;
    std::exception_ptr error;

    MMVxpCatalogView Services()
    {
        return {this, [](void *context, const MMVxpInstallation *row, MMVxpFiles *members) noexcept -> int {
            auto &view = *static_cast<CatalogView *>(context);
            try
            {
                PackageFiles files(members, mm_vxp_files_close);
                auto directory = view.root / row->hash;
                view.entries.push_back({row->name, row->author, row->hash, row->enabled != 0, directory / "package.vxp",
                                        std::move(files), row->short_name, row->error, std::move(directory)});
                return 1;
            }
            catch (...) { view.error = std::current_exception(); return 0; }
        }};
    }

    void Publish(const MMVxpCatalogResult &result, const InstallAccess &access, std::vector<Installation> &output)
    {
        if (error) std::rethrow_exception(error);
        CheckInstall(result.status, result.install, &result.database, access);
        if (result.refreshed)
            PublishRows(output);
    }

    void PublishRows(std::vector<Installation> &output) noexcept
    {
        output.swap(entries);
        entries.clear();
    }
};

struct SelectionAccess
{
    InstallAccess diagnostics;
    CatalogView view;
    MMVxpInstallServices install;
    MMVxpCatalogView visitor;
    std::vector<Installation> &output;

    SelectionAccess(const fs::path &root, std::vector<Installation> &entries)
        : diagnostics(root), view{root, {}, {}}, install(diagnostics.Services()), visitor(view.Services()), output(entries) {}

    MMVxpSelectionServices Services()
    {
        return {&install, &visitor, this, [](void *context) noexcept {
            auto &self = *static_cast<SelectionAccess *>(context);
            self.view.PublishRows(self.output);
        }};
    }

    void Check(const MMVxpCatalogResult &result) const
    {
        if (view.error) std::rethrow_exception(view.error);
        CheckInstall(result.status, result.install, &result.database, diagnostics);
    }
};

InstalledCatalog OpenAdmittedCatalog(const char *rootPath, const char *database, fs::path &root,
                                     std::vector<Installation> *entries)
{
    root = fs::u8path(rootPath);
    InstallAccess access(root);
    const auto services = access.Services();
    CatalogView view{root, {}, {}};
    const auto visitor = view.Services();
    MMVxpCatalogResult result;
    InstalledCatalog catalog(mm_vxp_installed_catalog_open(rootPath, database,
        &services, DescribeLegacyFailure, entries ? &visitor : nullptr, &result), mm_vxp_installed_catalog_close);
    if (entries)
        view.Publish(result, access, *entries);
    else
        CheckInstall(result.status, result.install, &result.database, access);
    return catalog;
}

void CheckCatalogPath(MMVxpCatalogPathStatus status, const std::exception_ptr &failure)
{
    if (failure) std::rethrow_exception(failure);
    if (status == MM_VXP_CATALOG_PATH_MEMORY) throw std::bad_alloc();
    if (status == MM_VXP_CATALOG_PATH_FAILED) throw std::runtime_error("Cannot open the VXP catalog");
}

int OpenAdmittedPath(void *context, const char *rootPath, const char *database, MMVxpInstalledCatalog **output) noexcept
{
    try
    {
        fs::path root;
        *output = OpenAdmittedCatalog(rootPath, database, root, nullptr).release();
        return 1;
    }
    catch (...) { *static_cast<std::exception_ptr *>(context) = std::current_exception(); return 0; }
}

void CheckDefaultMount(MMVmmDependencyResult status, const MMVxpDefaultMountResult &result, const InstallAccess &access)
{
    CheckInstall(result.package.status, result.package.install, &result.package.database, access);
    if (result.archive == MM_VMM_NO_MEMORY) throw std::bad_alloc();
    if (result.archive != MM_VMM_OK) throw std::runtime_error(mm_vmm_error(result.archive));
    PackageFileAccess{}.CheckMount(result.mount);
    if (status == MM_VMM_DEPENDENCIES_MEMORY) throw std::bad_alloc();
    if (status != MM_VMM_DEPENDENCIES_OK) throw std::runtime_error("Cannot resolve the default VXP packages");
}

InstalledCatalog OpenCatalog(const fs::path &directory, bool create, fs::path &root, std::vector<Installation> *entries)
{
    const auto input = directory.u8string();
    char *nativeRoot = nullptr, *nativeDatabase = nullptr;
    std::exception_ptr failure;
    const auto status = mm_vxp_installed_catalog_paths_utf8(input.c_str(), create, &nativeRoot, &nativeDatabase,
                                                            CaptureCatalogPathError, &failure);
    const std::unique_ptr<char, decltype(&std::free)> rootPath(nativeRoot, std::free), database(nativeDatabase, std::free);
    CheckCatalogPath(status, failure);
    if (status == MM_VXP_CATALOG_PATH_ABSENT)
        return {nullptr, mm_vxp_installed_catalog_close};
    return OpenAdmittedCatalog(rootPath.get(), database.get(), root, entries);
}

} // namespace

InstalledCatalog OpenInstalledCatalog(const fs::path &directory)
{
    fs::path root;
    return OpenCatalog(directory, false, root, nullptr);
}

PrivateMovieAdmission::PrivateMovieAdmission(MM::Content::Vfs &files, MMVxpLazyCatalog *owner, const char *directory)
    : access(root), install(access.Services()), lookup{owner, directory, OpenAdmittedPath, CaptureCatalogPathError,
        &catalogError}, catalog{owner ? &lookup : nullptr, &install, InstallAccess::ReportFileError},
      admission{files.Handle(), &catalog, this, Failed}
{
}

void PrivateMovieAdmission::Failed(void *context, const MMVmmDependencyList *dependencies, MMVmmDependencyResult status,
                                  const MMVmmPrivateResult *result) noexcept
{
    auto &self = *static_cast<PrivateMovieAdmission *>(context);
    try
    {
        CheckCatalogPath(result->catalog, self.catalogError);
        if (result->package.status == MM_VXP_INSTALL_VERIFY)
            self.root = fs::u8path(mm_vxp_installed_catalog_root(self.lookup.owner->catalog));
        CheckInstall(result->package.status, result->package.install, &result->package.database, self.access);
        if (result->staged == MM_VXP_MEMORY) throw std::bad_alloc();
        if (result->staged != MM_VXP_OK) throw std::runtime_error(mm_vxp_error(result->staged));
        PackageFileAccess{}.CheckMount(result->mount);
        CheckDependencies(status, *dependencies, result->failed, self.access.checks, result->opened, true);
    }
    catch (...) { self.access.error = std::current_exception(); }
}

void PrivateMovieAdmission::Check() const
{
    if (access.error) std::rethrow_exception(access.error);
}

void MountInstalledDefaults(MM::Content::Vfs &files, MMVxpInstalledCatalog *catalog, MMVmmDependencyList &dependencies)
{
    const auto root = catalog ? fs::u8path(mm_vxp_installed_catalog_root(catalog)) : fs::path{};
    InstallAccess access(root);
    const auto services = access.Services();
    MMVxpDefaultMountResult result;
    const auto status = mm_vxp_installed_mount_defaults(catalog, files.Handle(), &dependencies, &services,
                                                       InstallAccess::ReportFileError, &access, &result);
    CheckDefaultMount(status, result, access);
}

void PrepareMovieSource(MM::Content::Vfs &files, MMVxpLazyCatalog &catalog, const char *directory,
                        MMVmmDependencyList &dependencies, std::string_view name, int bundled, int &defaultsLoaded)
{
    fs::path root;
    InstallAccess access(root);
    const auto services = access.Services();
    std::exception_ptr failure;
    const MMVxpCatalogLookup lookup{&catalog, directory, OpenAdmittedPath, CaptureCatalogPathError, &failure};
    MMVxpDefaultSource source{&lookup, files.Handle(), &services, InstallAccess::ReportFileError, {}, {}, {}};
    if (mm_movie_content_prepare_source(name.data(), name.size(), bundled, &defaultsLoaded, &dependencies,
                                        mm_vxp_load_default_source, &source))
        return;
    CheckCatalogPath(source.catalog_status, failure);
    if (source.mount.package.status == MM_VXP_INSTALL_VERIFY)
        root = fs::u8path(mm_vxp_installed_catalog_root(catalog.catalog));
    CheckDefaultMount(source.mount_status, source.mount, access);
    throw std::bad_alloc();
}

PackageFiles CreatePackageFiles()
{
    auto *files = mm_vxp_files_create();
    if (!files)
        throw std::bad_alloc();
    return {files, mm_vxp_files_close};
}

fs::path Installation::MemberPath(const std::string &name) const
{
    const auto *file = mm_vxp_files_find(files.get(), name.c_str());
    if (!file || !*file->name || name.find('\0') != std::string::npos)
        throw std::out_of_range("VXP member is missing");
    return memberDirectory / fs::u8path(file->filename);
}

Store::Store(std::filesystem::path directory)
    : catalog(nullptr, mm_vxp_installed_catalog_close)
{
    catalog = OpenCatalog(directory, true, root, &entries);
}
Store::~Store() = default;

const MMVmmPackageCatalog *Store::CatalogSnapshot() const
{
    return mm_vxp_installed_catalog_entries(catalog.get());
}

Installation Store::Resolve(std::string hash, bool forceValidation)
{
    return DescribeMembers(ResolveMembers(std::move(hash), forceValidation));
}

InstalledMembers Store::ResolveMembers(std::string hash, bool forceValidation)
{
    Require(HashIdentity(hash), "VXP is not installed");
    Require(mm_vmm_package_catalog_find(CatalogSnapshot(), hash.c_str()) != MM_VMM_NO_CATALOG_ENTRY,
            "VXP is not installed");
    InstallAccess access(root);
    const auto services = access.Services();
    CatalogView view{root, {}, {}};
    const auto visitor = view.Services();
    MMVxpCatalogResult outcome;
    InstalledMembers members(
        mm_vxp_installed_catalog_resolve(catalog.get(), hash.c_str(), forceValidation, &services, &visitor, &outcome),
        mm_vxp_installed_members_close);
    view.Publish(outcome, access, entries);
    return members;
}

Installation Store::DescribeMembers(InstalledMembers members) const
{
    MMMoviePackageEntry selected;
    mm_vxp_installed_movie_entry(members.get(), &selected);
    const auto slot = mm_vmm_package_catalog_find(CatalogSnapshot(), selected.id);
    Require(slot != MM_VMM_NO_CATALOG_ENTRY, "VXP is not installed");
    auto result = entries[slot];
    result.memberDirectory = fs::u8path(mm_vxp_installed_members_directory(members.get()));
    result.archive = fs::u8path(mm_vxp_installed_movie_archive(nullptr, &selected));
    result.files = PackageFiles(mm_vxp_installed_members_take_files(members.get()), mm_vxp_files_close);
    return result;
}
Installation Store::Install(const MM::V3dmm::Range &source)
{
    auto input = V::CreateDependencies();
    V::AppendDependency(*input, "VXP", source);
    return DescribeMembers(InstallMembers(*mm_vmm_dependency_list_at(input.get(), 0)));
}

InstalledMembers Store::InstallMembers(const MMVmmRetainedDependency &source)
{
    InstallAccess access(root);
    const auto services = access.Services();
    CatalogView view{root, {}, {}};
    const auto visitor = view.Services();
    MMVxpCatalogResult result;
    mm_vxp_installed_catalog_install(catalog.get(), &source, &services, &visitor, &result);
    view.Publish(result, access, entries);
    return ResolveMembers(result.install.hash);
}

namespace
{
struct MovieAdmissionAccess
{
    SelectionAccess selection;
    MMVmmStockLibraries (*readStock)();
    std::exception_ptr error;
    bool workingAvailable = true;
    void *working = nullptr;
    void (*bindWorking)(void *, const char *) = nullptr;

    int ReadStock(MMVmmStockLibraries *stock, bool bundled) noexcept
    {
        try
        {
            if (readStock) *stock = readStock();
            if (bundled && !workingAvailable) throw std::runtime_error("VMM working path is unavailable");
            return 1;
        }
        catch (...) { error = std::current_exception(); return 0; }
    }

    static int ReadLooseStock(void *context, MMVmmStockLibraries *stock) noexcept
    {
        return static_cast<MovieAdmissionAccess *>(context)->ReadStock(stock, false);
    }

    static int BindWorkingPath(void *context, const char *path) noexcept
    {
        auto &self = *static_cast<MovieAdmissionAccess *>(context);
        try { self.bindWorking(self.working, path); return 1; }
        catch (...) { self.error = std::current_exception(); return 0; }
    }

    MMVxpWritableMovieServices WritableServices(MMVxpInstalledCatalog *catalog)
    {
        return {this, catalog, selection.Services(),
            [](void *context, MMVmmStockLibraries *stock) noexcept {
                return static_cast<MovieAdmissionAccess *>(context)->ReadStock(stock, true);
            },
            [](void *context, MMVxpCatalogPathOperation operation, const char *path, int error) noexcept {
                auto &self = *static_cast<MovieAdmissionAccess *>(context);
                CaptureCatalogPathError(&self.error, operation, path, error);
            },
            [](void *context, const MMVmmDependencyList *dependencies, MMVmmDependencyResult status,
               const MMVxpWritableSelectionResult *result) noexcept {
                auto &self = *static_cast<MovieAdmissionAccess *>(context);
                try
                {
                    self.selection.Check(result->package);
                    CheckDependencies(status, *dependencies, result->failed, self.selection.diagnostics.checks,
                                      result->opened, false);
                }
                catch (...) { self.error = std::current_exception(); }
            }};
    }

    void CheckAdmission(MMVmmResult status) const
    {
        if (error) std::rethrow_exception(error);
        if (status == MM_VMM_NO_MEMORY) throw std::bad_alloc();
        if (status != MM_VMM_OK && status != MM_VMM_NOT_BUNDLE) throw std::runtime_error(mm_vmm_error(status));
    }

    void CheckDefaults(MMMoviePackageResult status, const MMVxpCatalogResult &result, const PackageFileAccess &files,
                       int mountError) const
    {
        selection.Check(result);
        if (error) std::rethrow_exception(error);
        if (status == MM_MOVIE_PACKAGE_RESOLVE_FAILED) throw std::runtime_error("Cannot resolve the default VXP packages");
        CheckActivation(status, files, mountError);
    }
};
} // namespace

bool Store::AdmitMovie(const char *source, bool required, bool workingAvailable, MMVmmStockLibraries (*readStock)(),
                      MMVxpWritableMovie &movie)
{
    MovieAdmissionAccess access{{root, entries}, readStock, {}, workingAvailable};
    const auto services = access.WritableServices(catalog.get());
    const auto status = mm_vxp_installed_admit_movie(source, required, &services, &movie);
    access.CheckAdmission(status);
    return status == MM_VMM_OK;
}

bool Store::OpenMovie(const char *source, bool required, MMMoviePackageState *state, PackageFileAccess &files,
                      MMMovieContainer &out, MMVmmStockLibraries (*readStock)(), void *working,
                      void (*bindWorking)(void *, const char *))
{
    MovieAdmissionAccess access{{root, entries}, readStock, {}, working && bindWorking, working, bindWorking};
    const auto writable = access.WritableServices(catalog.get());
    const MMVxpMovieOpenServices services{&writable, MovieAdmissionAccess::ReadLooseStock,
                                          MovieAdmissionAccess::BindWorkingPath, &files};
    int bundled;
    MMVxpMovieOpenResult result;
    if (mm_vxp_installed_open_movie(source, required, &services, state, &bundled, &out, &result))
        return bundled != 0;
    access.CheckAdmission(result.admission);
    if (result.admission == MM_VMM_NOT_BUNDLE)
        access.CheckDefaults(result.activation, result.defaults, files, result.mount);
    else
        CheckActivation(result.activation, files, result.mount);
    throw std::runtime_error("Cannot prepare movie packages");
}

void Store::ActivateDefaultPackages(MMMoviePackageState *state, PackageFileAccess &files, MMMovieContainer *out,
                                    MMVmmStockLibraries (*readStock)())
{
    MovieAdmissionAccess access{{root, entries}, readStock, {}};
    const auto services = access.selection.Services();
    MMVxpCatalogResult result;
    int mountError = MM_VFS_OK;
    const auto status = mm_vxp_installed_activate_defaults(catalog.get(), &services, state, &files, out,
        MovieAdmissionAccess::ReadLooseStock, &access, &result, &mountError);
    access.CheckDefaults(status, result, files, mountError);
}

void Store::ApplyMoviePackages(MMMovieSaveState *save, const char *const *ids, std::size_t count,
                               PackageFileAccess &files)
{
    SelectionAccess access(root, entries);
    const auto services = access.Services();
    MMVxpCatalogResult result;
    int mountError = MM_VFS_OK;
    const auto status = mm_vxp_installed_apply_packages(catalog.get(), &services, save, ids, count, &files,
                                                        &mountError, &result);
    access.Check(result);
    CheckActivation(status, files, mountError);
}

void Store::SetEnabled(const std::string &hash, bool enabled)
{
    Require(HashIdentity(hash), "VXP is not installed");
    InstallAccess access(root);
    CatalogView view{root, {}, {}};
    const auto visitor = view.Services();
    MMVxpCatalogResult result;
    mm_vxp_installed_catalog_set_enabled(catalog.get(), hash.c_str(), enabled, &visitor, &result);
    view.Publish(result, access, entries);
}
} // namespace StudioV3dmm
