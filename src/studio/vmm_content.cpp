// Licensed under the MIT License.
#include "studio_vmm_content.h"
#include "mm/vmm_private.h"
#include "mm/vxp_mount.h"
#include <exception>
#include <stdexcept>

namespace StudioV3dmm
{
namespace
{
namespace V = MM::V3dmm;

std::string ArchivePath(const MMMoviePackageEntry &entry)
{
    const auto &package = *static_cast<const Installation *>(entry.installation);
    return std::filesystem::absolute(package.archive).u8string();
}

void CheckArchive(MMVmmResult status)
{
    if (status == MM_VMM_NO_MEMORY) throw std::bad_alloc();
    if (status != MM_VMM_OK) throw std::runtime_error(mm_vmm_error(status));
}

int RetainPackageArchive(void *context, const MMMoviePackageEntry *entry, MMVmmDependencyList *dependencies) noexcept
{
    try
    {
        const auto path = ArchivePath(*entry);
        CheckArchive(mm_vmm_retain_archive_file(dependencies, entry->name, path.c_str()));
        return 1;
    }
    catch (...)
    {
        static_cast<PackageFileAccess *>(context)->error = std::current_exception();
        return 0;
    }
}

void CheckDependencies(MMVmmDependencyResult status, const MMVmmDependencyList &dependencies, std::size_t failed,
                       const V::PublicationChecks &checks, MMVmmResult opened, bool privateContent)
{
    if (opened == MM_VMM_NO_MEMORY) throw std::bad_alloc();
    checks.Check(opened);
    if (status == MM_VMM_LIBRARY_MISSING)
    {
        const auto *row = mm_vmm_dependency_list_at(&dependencies, failed);
        const std::string name(row->name, row->name_length);
        if (privateContent) throw std::runtime_error("This VMM requires an unavailable or disabled library: " + name);
        throw std::runtime_error("This VMM needs an external expansion that is not installed or enabled: " +
                                 name + ". Use Options > Expansions.");
    }
    if (status == MM_VMM_PACKAGE_NAME_MISMATCH)
        throw std::runtime_error("Embedded VXP name does not match its VMM dependency");
    if (status == MM_VMM_DEPENDENCIES_MEMORY) throw std::bad_alloc();
    if (status != MM_VMM_DEPENDENCIES_OK) throw std::runtime_error("Cannot resolve VMM dependencies");
}

struct MoviePackageProvider
{
    const MMVmmDependencyList &dependencies;
    const std::function<bool(const char *)> &libraryAvailable;
    const std::function<Store *()> &openCatalog;
    Store *catalog = nullptr;
    std::unique_ptr<Installation> pending;
    MovieSelection result{nullptr, mm_movie_package_selection_close};
    std::exception_ptr error;

    const MMVmmRetainedDependency &Row(std::size_t slot) const
    {
        return *mm_vmm_dependency_list_at(&dependencies, slot);
    }

    template<class Action> int Call(Action action) noexcept
    {
        try { return action(); }
        catch (...) { error = std::current_exception(); return 0; }
    }

    static int Library(void *context, std::size_t i)
    {
        auto &self = *static_cast<MoviePackageProvider *>(context);
        return self.Call([&] { return self.libraryAvailable(self.Row(i).name); });
    }
    static int Open(void *context, const MMVmmPackageCatalog **snapshot)
    {
        auto &self = *static_cast<MoviePackageProvider *>(context);
        return self.Call([&] {
            self.catalog = self.openCatalog();
            if (!self.catalog) throw std::runtime_error("Cannot open the VXP catalog");
            *snapshot = self.catalog->CatalogSnapshot();
            return 1;
        });
    }
    static int Select(void *context, std::size_t i, const char *id, MMVmmPackage *, const char **name)
    {
        auto &self = *static_cast<MoviePackageProvider *>(context);
        return self.Call([&] {
            if (id)
                self.pending = std::make_unique<Installation>(self.catalog->Resolve(id));
            else
                self.pending = std::make_unique<Installation>(self.catalog->Install(V::DependencyArchive(self.Row(i))));
            *name = self.pending->name.c_str();
            return 1;
        });
    }
    static const char *KeptName(void *context, std::size_t index)
    {
        const auto &selection = static_cast<MoviePackageProvider *>(context)->result;
        return mm_movie_package_selection_at(selection.get(), index)->name;
    }
    static int Keep(void *context)
    {
        auto &self = *static_cast<MoviePackageProvider *>(context);
        return self.Call([&] {
            const MMMoviePackageEntry row{self.pending->hash.c_str(), self.pending->name.c_str(), self.pending.get()};
            if (!mm_movie_package_selection_append(self.result.get(), &row))
                throw std::bad_alloc();
            self.pending.release();
            return 1;
        });
    }
};

struct InstalledMembers
{
    PackageFiles files;
    std::string directory;
};

struct PrivateCatalogHost
{
    const std::function<Store *()> &openCatalog;
    Store *catalog = nullptr;
    std::exception_ptr error;

    static int Open(void *context, const MMVmmPackageCatalog **snapshot) noexcept
    {
        auto &host = *static_cast<PrivateCatalogHost *>(context);
        try
        {
            host.catalog = host.openCatalog();
            *snapshot = host.catalog ? host.catalog->CatalogSnapshot() : nullptr;
            return 1;
        }
        catch (...) { host.error = std::current_exception(); return 0; }
    }

    static int Resolve(void *context, const char *id, MMVmmStagedPackage *view, void **owner) noexcept
    {
        auto &host = *static_cast<PrivateCatalogHost *>(context);
        try
        {
            auto installed = host.catalog->Resolve(id);
            auto members = std::make_unique<InstalledMembers>(
                InstalledMembers{std::move(installed.files), installed.memberDirectory.u8string()});
            *view = {members->directory.c_str(), members->files.get()};
            *owner = members.release();
            return 1;
        }
        catch (...) { host.error = std::current_exception(); return 0; }
    }

    static void FileError(void *context, const char *location) noexcept
    {
        auto &host = *static_cast<PrivateCatalogHost *>(context);
        try { throw std::runtime_error(std::string("Cannot read size of VXP member: ") + location); }
        catch (...) { host.error = std::current_exception(); }
    }
};

int ReadMembers(void *context, const MMMoviePackageEntry *entry, MMVfsVisit *visit, void *receiver) noexcept
{
    auto &files = *static_cast<PackageFileAccess *>(context);
    try
    {
        const auto &package = *static_cast<const Installation *>(entry->installation);
        const auto directory = package.memberDirectory.u8string();
        return mm_vxp_read_mounts(package.files.get(), directory.c_str(), visit, receiver);
    }
    catch (...)
    {
        files.error = std::current_exception();
        return MM_VFS_IO;
    }
}

int FileSize(void *context, const char *location, MMVfsPosition *size) noexcept
{
    auto &files = *static_cast<PackageFileAccess *>(context);
    try
    {
        if (files.validatePath) files.validatePath(location);
        if (!mm_vxp_mount_file_size(location, size))
            throw std::runtime_error(std::string("Cannot read size of VXP member: ") + location);
        return 1;
    }
    catch (...)
    {
        files.error = std::current_exception();
        return 0;
    }
}
} // namespace

MMMoviePackageFiles PackageFileAccess::Services(bool archivesFirst)
{
    return {ReadMembers, FileSize, archivesFirst};
}

void PackageFileAccess::CheckMount(int status) const
{
    if (error) std::rethrow_exception(error);
    if (status == MM_VFS_MEMORY)
        throw std::bad_alloc();
    if (status == MM_VFS_BUDGET)
        throw std::runtime_error(validatePath ? "Active VXP content exceeds its disk budget"
                                             : "Applied portable content exceeds its disk budget");
    if (status != MM_VFS_OK)
        throw std::runtime_error(std::string(mm_vfs_error(status)) + " in v3dmm");
}

void ReleaseMovieInstallation(void *installation)
{
    delete static_cast<Installation *>(installation);
}

void WriteMoviePackage(const std::filesystem::path &movie, const std::filesystem::path &destination,
                       MMMoviePackageWrite *write, void *writer)
{
    struct ArchiveAccess
    {
        std::string path;
        std::exception_ptr error;
    } archive;
    const auto path = [](void *context, const MMMoviePackageEntry *entry) noexcept -> const char * {
        auto &access = *static_cast<ArchiveAccess *>(context);
        try { access.path = ArchivePath(*entry); return access.path.c_str(); }
        catch (...) { access.error = std::current_exception(); return nullptr; }
    };
    const auto source = std::filesystem::absolute(movie).u8string();
    const auto output = std::filesystem::absolute(destination).u8string();
    V::PublicationChecks checks;
    const auto hooks = checks.Hooks();
    const MMMoviePackageSaveFiles files{source.c_str(), output.c_str(), &hooks, &archive, path,
        mm_vmm_retain_archive_file, mm_vmm_source_close, mm_vmm_publish_movie};
    MMMoviePackageSaveResult result{};
    if (write(writer, &files, &result))
        return;
    if (archive.error) std::rethrow_exception(archive.error);
    CheckArchive(result.archive);
    if (result.plan != MM_VMM_DEPENDENCIES_OK)
        throw std::runtime_error("Cannot plan active VMM dependencies");
    checks.CheckPublished(result.publish, result.write);
}

MovieSelection ResolveMoviePackages(const MMVmmDependencyList &dependencies,
                                    const std::function<bool(const char *)> &libraryAvailable,
                                    const std::function<Store *()> &openCatalog, MMVmmDependencyList *libraries)
{
    MoviePackageProvider provider{dependencies, libraryAvailable, openCatalog, nullptr,
        {}, {nullptr, mm_movie_package_selection_close}, {}};
    provider.result.reset(mm_movie_package_selection_create(ReleaseMovieInstallation));
    if (!provider.result) throw std::bad_alloc();
    const MMVmmDependencyServices services = {&provider, MoviePackageProvider::Library,
        MoviePackageProvider::Open, MoviePackageProvider::Select, MoviePackageProvider::KeptName, MoviePackageProvider::Keep};
    V::PublicationChecks checks;
    const auto hooks = checks.Hooks();
    MMVmmResult opened;
    std::size_t failed;
    const auto status = mm_vmm_resolve_file_dependencies(&dependencies, MM_VMM_WRITABLE_CATALOG, &services, libraries,
        &failed, hooks.package_error, hooks.context, &opened);
    if (provider.error) std::rethrow_exception(provider.error);
    CheckDependencies(status, dependencies, failed, checks, opened, false);
    return std::move(provider.result);
}

MovieSelection DefaultMoviePackages(Store *catalog)
{
    struct Selection
    {
        Store *catalog;
        std::exception_ptr error;
    } selection{catalog, {}};
    const MMMoviePackageCatalog host{&selection, catalog ? catalog->CatalogSnapshot() : nullptr,
        [](void *p, const char *id, MMMoviePackageEntry *entry) noexcept -> int {
            auto &state = *static_cast<Selection *>(p);
            try
            {
                auto package = std::make_unique<Installation>(state.catalog->Resolve(id));
                *entry = {package->hash.c_str(), package->name.c_str(), package.get()};
                package.release();
                return 1;
            }
            catch (...) { state.error = std::current_exception(); return 0; }
        }, ReleaseMovieInstallation};
    MMMoviePackageSelection *prepared = nullptr;
    const auto result = mm_movie_package_select_defaults(&host, &prepared);
    if (selection.error) std::rethrow_exception(selection.error);
    if (result == MM_MOVIE_PACKAGE_MEMORY) throw std::bad_alloc();
    if (result != MM_MOVIE_PACKAGE_CHANGED) throw std::runtime_error("Cannot resolve the default VXP packages");
    return {prepared, mm_movie_package_selection_close};
}

void MountMovieDefaults(MM::Content::Vfs &filesystem, const MMMoviePackageSelection &selection,
                         MMVmmDependencyList &dependencies)
{
    PackageFileAccess files;
    const auto services = PackageFileAccess::Services(false);
    int mountError = MM_VFS_OK;
    const auto result = mm_movie_package_mount_defaults(filesystem.Handle(), &selection, &dependencies, &services,
        RetainPackageArchive, &files, &mountError);
    files.CheckMount(mountError);
    if (result != MM_VMM_DEPENDENCIES_OK) throw std::runtime_error("Cannot mount the default VXP packages");
}

void MountPrivateMoviePackages(MM::Content::Vfs &filesystem, const MMVmmDependencyList &dependencies, MMVmmWork &work,
                               const std::function<Store *()> &openCatalog)
{
    PrivateCatalogHost host{openCatalog, nullptr, {}};
    const MMVmmPrivateCatalog catalog{&host, PrivateCatalogHost::Open, PrivateCatalogHost::Resolve,
        [](void *owner) { delete static_cast<InstalledMembers *>(owner); }, PrivateCatalogHost::FileError};
    V::PublicationChecks checks;
    const auto hooks = checks.Hooks();
    MMVmmPrivateResult result;
    const auto status = mm_vmm_mount_private_dependencies(&work, filesystem.Handle(), &dependencies, &catalog,
        hooks.package_error, hooks.context, &result);
    if (host.error) std::rethrow_exception(host.error);
    if (result.staged == MM_VXP_MEMORY) throw std::bad_alloc();
    if (result.staged != MM_VXP_OK) throw std::runtime_error(mm_vxp_error(result.staged));
    PackageFileAccess{}.CheckMount(result.mount);
    CheckDependencies(status, dependencies, result.failed, checks, result.opened, true);
}
} // namespace StudioV3dmm
