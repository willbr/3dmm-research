// Licensed under the MIT License.
#include "studio_vmm_content.h"
#include "mm/vmm_file.h"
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

Installation PrivateInstallation(MMVmmWork &workspace, MMU32 slot, MMVmmPackage &package,
                                 const MMVmmRetainedDependency &row)
{
    const auto &metadata = *mm_vmm_package_metadata(&package);
    Installation result;
    result.name = metadata.name;
    result.author = metadata.author;
    result.archive = std::filesystem::u8path(mm_vmm_source_path(static_cast<MMVmmSource *>(row.archive)));
    result.files = CreatePackageFiles();
    struct Members
    {
        Installation &package;
        std::exception_ptr error;
    } members{result, {}};
    const auto report = [](void *context, const MMVxpMember *member, const char *path) noexcept -> int {
        auto &out = *static_cast<Members *>(context);
        try
        {
            const auto physical = std::filesystem::u8path(path);
            const auto filename = physical.filename().u8string();
            out.package.memberDirectory = physical.parent_path();
            const MMVxpFile row{member->name, filename.c_str(), "", "",
                                {member->bytes.low, static_cast<MMI32>(member->bytes.high)}, 0};
            if (!mm_vxp_files_append(out.package.files.get(), &row))
                throw std::bad_alloc();
            return 1;
        }
        catch (...) { out.error = std::current_exception(); return 0; }
    };
    const auto status = mm_vmm_work_stage_package(&workspace, slot, &package, report, &members);
    if (members.error) std::rethrow_exception(members.error);
    if (status == MM_VXP_MEMORY) throw std::bad_alloc();
    if (status != MM_VXP_OK) throw std::runtime_error(mm_vxp_error(status));
    mm_vxp_files_sort(result.files.get());
    return result;
}

struct MoviePackageProvider
{
    const MMVmmDependencyList &dependencies;
    const std::function<bool(const char *)> &libraryAvailable;
    const std::function<Store *()> &openCatalog;
    MMVmmWork *privateWorkspace;
    Store *catalog = nullptr;
    V::RetainedPackage embedded;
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
            if (!self.catalog && !self.privateWorkspace) throw std::runtime_error("Cannot open the VXP catalog");
            *snapshot = self.catalog ? self.catalog->CatalogSnapshot() : nullptr;
            return 1;
        });
    }
    static int Embedded(void *context, std::size_t i, MMVmmPackageIdentity *identity)
    {
        auto &self = *static_cast<MoviePackageProvider *>(context);
        return self.Call([&] {
            self.embedded = V::ReadRetainedPackage(self.Row(i));
            const auto &metadata = *mm_vmm_package_metadata(self.embedded.get());
            *identity = {metadata.name, metadata.short_name};
            return 1;
        });
    }
    static int Select(void *context, std::size_t i, const char *id, const char **name)
    {
        auto &self = *static_cast<MoviePackageProvider *>(context);
        return self.Call([&] {
            if (id)
                self.pending = std::make_unique<Installation>(self.catalog->Resolve(id));
            else if (self.privateWorkspace)
                self.pending = std::make_unique<Installation>(PrivateInstallation(*self.privateWorkspace,
                    static_cast<MMU32>(i), *self.embedded, self.Row(i)));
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

int ReadMembers(void *context, const MMMoviePackageEntry *entry, MMVfsVisit *visit, void *receiver) noexcept
{
    auto &files = *static_cast<PackageFileAccess *>(context);
    try
    {
        const auto &package = *static_cast<const Installation *>(entry->installation);
        for (std::size_t i = 0; i < mm_vxp_files_count(package.files.get()); ++i)
        {
            const auto &member = *mm_vxp_files_at(package.files.get(), i);
            if (!mm_vfs_is_portable_member(member.name))
                continue;
            const auto path = std::filesystem::absolute(
                package.memberDirectory / std::filesystem::u8path(member.filename)).lexically_normal().u8string();
            const MMVfsMount row{member.name, path.c_str()};
            if (!visit(receiver, &row))
                return MM_VFS_IO;
        }
        return MM_VFS_OK;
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
        const auto path = std::filesystem::u8path(location);
        if (files.validatePath) files.validatePath(path);
        const auto bytes = std::filesystem::file_size(path);
        *size = {static_cast<unsigned long>(bytes >> 32), static_cast<unsigned long>(bytes & 0xffffffffU)};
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
                                    const std::function<Store *()> &openCatalog, MMVmmDependencyList *libraries,
                                    MMVmmWork *privateWorkspace)
{
    MoviePackageProvider provider{dependencies, libraryAvailable, openCatalog, privateWorkspace, nullptr,
        {nullptr, mm_vmm_package_close}, {}, {nullptr, mm_movie_package_selection_close}, {}};
    provider.result.reset(mm_movie_package_selection_create(ReleaseMovieInstallation));
    if (!provider.result) throw std::bad_alloc();
    const MMVmmDependencyServices services = {&provider, MoviePackageProvider::Library,
        MoviePackageProvider::Open, MoviePackageProvider::Embedded,
        MoviePackageProvider::Select, MoviePackageProvider::KeptName, MoviePackageProvider::Keep};
    const auto mode = privateWorkspace ? MM_VMM_PRIVATE_CONTENT : MM_VMM_WRITABLE_CATALOG;
    std::size_t failed;
    const auto status = mm_vmm_resolve_dependencies(&dependencies, mode, &services, libraries, &failed);
    if (provider.error) std::rethrow_exception(provider.error);
    if (status == MM_VMM_LIBRARY_MISSING)
    {
        const auto &row = provider.Row(failed);
        const std::string name(row.name, row.name_length);
        if (privateWorkspace) throw std::runtime_error("This VMM requires an unavailable or disabled library: " + name);
        throw std::runtime_error("This VMM needs an external expansion that is not installed or enabled: " +
                                 name + ". Use Options > Expansions.");
    }
    if (status == MM_VMM_PACKAGE_NAME_MISMATCH)
        throw std::runtime_error("Embedded VXP name does not match its VMM dependency");
    if (status == MM_VMM_DEPENDENCIES_MEMORY) throw std::bad_alloc();
    if (status != MM_VMM_DEPENDENCIES_OK) throw std::runtime_error("Cannot resolve VMM dependencies");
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

void MountMoviePackages(MM::Content::Vfs &filesystem, const MMMoviePackageSelection &selection)
{
    PackageFileAccess files;
    const auto services = PackageFileAccess::Services(false);
    const int status = mm_movie_package_mount(filesystem.Handle(), &selection, &services, &files, nullptr);
    files.CheckMount(status);
}
} // namespace StudioV3dmm
