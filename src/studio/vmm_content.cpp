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

void RetainPackageArchive(const MMMoviePackageEntry &entry, MMVmmDependencyList &dependencies)
{
    const auto &package = *static_cast<const Installation *>(entry.installation);
    V::AppendDependency(dependencies, entry.name, V::WholeFile(package.archive));
}

Installation PrivateInstallation(MMVmmWork &workspace, MMU32 slot, MMVmmPackage &package,
                                 const MMVmmRetainedDependency &row)
{
    const auto &metadata = *mm_vmm_package_metadata(&package);
    Installation result;
    result.name = metadata.name;
    result.author = metadata.author;
    result.archive = std::filesystem::u8path(mm_vmm_source_path(static_cast<MMVmmSource *>(row.archive)));
    struct Members
    {
        Installation &package;
        std::exception_ptr error;
    } members{result, {}};
    const auto report = [](void *context, const MMVxpMember *member, const char *path) noexcept -> int {
        auto &out = *static_cast<Members *>(context);
        try { out.package.members.emplace(member->name, std::filesystem::u8path(path)); return 1; }
        catch (...) { out.error = std::current_exception(); return 0; }
    };
    const auto status = mm_vmm_work_stage_package(&workspace, slot, &package, report, &members);
    if (members.error) std::rethrow_exception(members.error);
    if (status == MM_VXP_MEMORY) throw std::bad_alloc();
    if (status != MM_VXP_OK) throw std::runtime_error(mm_vxp_error(status));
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
    MoviePackages result;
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
    static int External(void *context, std::size_t i)
    {
        auto &self = *static_cast<MoviePackageProvider *>(context);
        return self.Call([&] {
            const auto &row = self.Row(i);
            self.result.libraries.emplace_back(row.name, row.name_length);
            return 1;
        });
    }
    static int Open(void *context)
    {
        auto &self = *static_cast<MoviePackageProvider *>(context);
        return self.Call([&] {
            self.catalog = self.openCatalog();
            if (!self.catalog && !self.privateWorkspace) throw std::runtime_error("Cannot open the VXP catalog");
            return 1;
        });
    }
    static int Installed(void *context, std::size_t slot, MMVmmPackageIdentity *identity)
    {
        const auto &self = *static_cast<MoviePackageProvider *>(context);
        if (!self.catalog || slot >= self.catalog->Entries().size()) return 0;
        const auto &entry = self.catalog->Entries()[slot];
        *identity = {entry.name.c_str(), entry.shortName.c_str()};
        return 1;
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
    static int Select(void *context, std::size_t i, std::size_t slot, const char **name)
    {
        auto &self = *static_cast<MoviePackageProvider *>(context);
        return self.Call([&] {
            if (slot != MM_VMM_NO_CATALOG_ENTRY)
                self.pending = std::make_unique<Installation>(self.catalog->Resolve(self.catalog->Entries()[slot].hash));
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
        const auto &selection = static_cast<MoviePackageProvider *>(context)->result.portable;
        return mm_movie_package_selection_at(selection.get(), index)->name;
    }
    static int Keep(void *context)
    {
        auto &self = *static_cast<MoviePackageProvider *>(context);
        return self.Call([&] {
            const MMMoviePackageEntry row{self.pending->hash.c_str(), self.pending->name.c_str(), self.pending.get()};
            if (!mm_movie_package_selection_append(self.result.portable.get(), &row))
                throw std::bad_alloc();
            self.pending.release();
            return 1;
        });
    }
};

struct PortableInspection
{
    const std::function<void(const std::filesystem::path &)> &validatePath;
    std::exception_ptr error;

    static int ReadMembers(void *context, const MMMoviePackageEntry *entry, MMVfsVisit *visit, void *receiver) noexcept
    {
        auto &self = *static_cast<PortableInspection *>(context);
        try
        {
            const auto &package = *static_cast<const Installation *>(entry->installation);
            for (const auto &member : package.members)
            {
                if (!mm_vfs_is_portable_member(member.first.c_str()))
                    continue;
                if (member.first.find('\0') != std::string::npos || member.second.empty())
                    throw std::runtime_error("Invalid mounted content file: " + member.first);
                const auto path = std::filesystem::absolute(member.second).lexically_normal().u8string();
                const MMVfsMount row{member.first.c_str(), path.c_str()};
                if (!visit(receiver, &row))
                    return MM_VFS_IO;
            }
            return MM_VFS_OK;
        }
        catch (...)
        {
            self.error = std::current_exception();
            return MM_VFS_IO;
        }
    }

    static int Size(void *context, const char *location, MMVfsPosition *size) noexcept
    {
        auto &self = *static_cast<PortableInspection *>(context);
        try
        {
            const auto path = std::filesystem::u8path(location);
            if (self.validatePath) self.validatePath(path);
            const auto bytes = std::filesystem::file_size(path);
            *size = {static_cast<unsigned long>(bytes >> 32), static_cast<unsigned long>(bytes & 0xffffffffU)};
            return 1;
        }
        catch (...)
        {
            self.error = std::current_exception();
            return 0;
        }
    }
};
} // namespace

void ReleaseMovieInstallation(void *installation)
{
    delete static_cast<Installation *>(installation);
}

V::DependencyList ActiveMovieDependencies(const std::vector<std::string> &libraries,
                                           const MMMoviePackageSelection &portable)
{
    std::vector<const char *> names;
    names.reserve(libraries.size());
    for (const auto &name : libraries) names.push_back(name.c_str());
    auto output = V::CreateDependencies();
    std::exception_ptr error;
    const auto retain = [](void *context, const MMMoviePackageEntry *entry, MMVmmDependencyList *dependencies) noexcept -> int {
        try
        {
            RetainPackageArchive(*entry, *dependencies);
            return 1;
        }
        catch (...)
        {
            *static_cast<std::exception_ptr *>(context) = std::current_exception();
            return 0;
        }
    };
    const auto status = mm_movie_package_save_dependencies(&portable, names.data(), names.size(), retain, &error, output.get());
    if (error) std::rethrow_exception(error);
    if (status != MM_VMM_DEPENDENCIES_OK)
        throw std::runtime_error("Cannot plan active VMM dependencies");
    return output;
}

MoviePackages ResolveMoviePackages(const MMVmmDependencyList &dependencies,
                                  const std::function<bool(const char *)> &libraryAvailable,
                                  const std::function<Store *()> &openCatalog, MMVmmWork *privateWorkspace)
{
    MoviePackageProvider provider{dependencies, libraryAvailable, openCatalog, privateWorkspace,
                                  nullptr, {nullptr, mm_vmm_package_close}, {}, {}, {}};
    provider.result.portable.reset(mm_movie_package_selection_create(ReleaseMovieInstallation));
    if (!provider.result.portable) throw std::bad_alloc();
    const MMVmmDependencyServices services = {&provider, MoviePackageProvider::Library, MoviePackageProvider::External,
        MoviePackageProvider::Open, MoviePackageProvider::Installed, MoviePackageProvider::Embedded,
        MoviePackageProvider::Select, MoviePackageProvider::KeptName, MoviePackageProvider::Keep};
    const auto mode = privateWorkspace ? MM_VMM_PRIVATE_CONTENT : MM_VMM_WRITABLE_CATALOG;
    std::size_t failed;
    const auto status = mm_vmm_resolve_dependencies(&dependencies, mode, &services, &failed);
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
    const MMMoviePackageCatalog host{&selection, catalog ? catalog->Entries().size() : 0,
        [](void *p, std::size_t slot) -> int {
            return static_cast<Selection *>(p)->catalog->Entries()[slot].enabled;
        },
        [](void *p, std::size_t slot, MMMoviePackageEntry *entry) noexcept -> int {
            auto &state = *static_cast<Selection *>(p);
            try
            {
                auto package = std::make_unique<Installation>(state.catalog->Resolve(state.catalog->Entries()[slot].hash));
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
    struct Defaults
    {
        MM::Content::Vfs &files;
        std::exception_ptr error;
    } host{filesystem, {}};
    const auto retain = [](void *p, const MMMoviePackageEntry *entry, MMVmmDependencyList *output) noexcept -> int {
        try { RetainPackageArchive(*entry, *output); return 1; }
        catch (...) { static_cast<Defaults *>(p)->error = std::current_exception(); return 0; }
    };
    const auto mount = [](void *p, const MMMoviePackageSelection *packages) noexcept -> int {
        auto &state = *static_cast<Defaults *>(p);
        try { MountMoviePackages(state.files, *packages); return 1; }
        catch (...) { state.error = std::current_exception(); return 0; }
    };
    const auto result = mm_movie_package_mount_defaults(&selection, &dependencies, retain, mount, &host);
    if (host.error) std::rethrow_exception(host.error);
    if (result != MM_VMM_DEPENDENCIES_OK) throw std::runtime_error("Cannot mount the default VXP packages");
}

void MountMoviePackages(MM::Content::Vfs &filesystem, const MMMoviePackageSelection &selection,
                        const std::function<void(const std::filesystem::path &)> &validatePath,
                        MMVfsPortableMounts **previous)
{
    PortableInspection inspection{validatePath, {}};
    const MMVfsPortableCheck check{&inspection, PortableInspection::Size,
        {MM_VXP_DEFAULT_EXPANDED_HIGH, 0}, validatePath ? 1 : 0};
    const int status = mm_movie_package_mount(filesystem.Handle(), &selection, PortableInspection::ReadMembers,
                                               &inspection, &check, previous);
    if (inspection.error) std::rethrow_exception(inspection.error);
    if (status == MM_VFS_BUDGET)
        throw std::runtime_error(validatePath ? "Active VXP content exceeds its disk budget"
                                             : "Applied portable content exceeds its disk budget");
    if (status != MM_VFS_OK)
        throw std::runtime_error(std::string(mm_vfs_error(status)) + " in v3dmm");
}
} // namespace StudioV3dmm
