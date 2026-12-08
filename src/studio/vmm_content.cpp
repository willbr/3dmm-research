// Licensed under the MIT License.
#include "studio_vmm_content.h"
#include "mm/vmm_dependencies.h"
#include <exception>
#include <stdexcept>

namespace StudioV3dmm
{
namespace
{
namespace V = MM::V3dmm;

struct MoviePackageProvider
{
    const MMVmmDependencyList &dependencies;
    const std::function<bool(const char *)> &libraryAvailable;
    const std::function<Store *()> &openCatalog;
    const PrivatePackage &materialize;
    Store *catalog = nullptr;
    V::Package metadata;
    Installation pending;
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
            if (!self.catalog && !self.materialize) throw std::runtime_error("Cannot open the VXP catalog");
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
            self.metadata = V::ReadPackage(V::DependencyArchive(self.Row(i)));
            *identity = {self.metadata.name.c_str(), self.metadata.shortName.c_str()};
            return 1;
        });
    }
    static int Select(void *context, std::size_t i, std::size_t slot, const char **name)
    {
        auto &self = *static_cast<MoviePackageProvider *>(context);
        return self.Call([&] {
            if (slot != MM_VMM_NO_CATALOG_ENTRY)
                self.pending = self.catalog->Resolve(self.catalog->Entries()[slot].hash);
            else
            {
                const auto archive = V::DependencyArchive(self.Row(i));
                self.pending = self.materialize ? self.materialize(archive, i, self.metadata)
                                                : self.catalog->Install(archive);
            }
            *name = self.pending.name.c_str();
            return 1;
        });
    }
    static const char *KeptName(void *context, std::size_t index)
    {
        return static_cast<MoviePackageProvider *>(context)->result.portable[index].name.c_str();
    }
    static int Keep(void *context)
    {
        auto &self = *static_cast<MoviePackageProvider *>(context);
        return self.Call([&] {
            self.result.portable.push_back(std::move(self.pending));
            return 1;
        });
    }
};

struct PortableInspection
{
    const std::function<void(const std::filesystem::path &)> &validatePath;
    std::exception_ptr error;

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
void AppendPackageMounts(std::vector<MM::Content::File> &files, const Installation &package)
{
    for (const auto &member : package.members)
        files.push_back({member.first, member.second});
}

void MountPackageFiles(MM::Content::Vfs &filesystem, const std::vector<MM::Content::File> &files,
                       const std::function<void(const std::filesystem::path &)> &validatePath,
                       MMVfsPortableMounts **previous)
{
    PortableInspection inspection{validatePath, {}};
    const auto limit = V::Limits{}.expandedBytes;
    const MMVfsPortableCheck check = {&inspection, PortableInspection::Size,
        {static_cast<unsigned long>(limit >> 32), static_cast<unsigned long>(limit & 0xffffffffU)},
        validatePath ? 1 : 0};
    const int status = filesystem.ReplacePortable(files, check, previous);
    if (inspection.error) std::rethrow_exception(inspection.error);
    if (status == MM_VFS_BUDGET)
        throw std::runtime_error(validatePath ? "Active VXP content exceeds its disk budget"
                                             : "Applied portable content exceeds its disk budget");
    if (status != MM_VFS_OK)
        throw std::runtime_error(std::string(mm_vfs_error(status)) + " in v3dmm");
}
} // namespace

void ReleaseMovieInstallation(void *installation)
{
    delete static_cast<Installation *>(installation);
}

MovieSelection RetainMoviePackages(std::vector<Installation> portable)
{
    MovieSelection selection(mm_movie_package_selection_create(ReleaseMovieInstallation),
                             mm_movie_package_selection_close);
    if (!selection)
        throw std::bad_alloc();
    for (auto &package : portable)
    {
        auto native = std::make_unique<Installation>(std::move(package));
        const MMMoviePackageEntry row{native->hash.c_str(), native->name.c_str(), native.get()};
        if (!mm_movie_package_selection_append(selection.get(), &row))
            throw std::bad_alloc();
        native.release();
    }
    return selection;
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
            const auto &package = *static_cast<const Installation *>(entry->installation);
            V::AppendDependency(*dependencies, entry->name, V::WholeFile(package.archive));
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
                                  const std::function<Store *()> &openCatalog, const PrivatePackage &materialize)
{
    MoviePackageProvider provider{dependencies, libraryAvailable, openCatalog, materialize, nullptr, {}, {}, {}, {}};
    const MMVmmDependencyServices services = {&provider, MoviePackageProvider::Library, MoviePackageProvider::External,
        MoviePackageProvider::Open, MoviePackageProvider::Installed, MoviePackageProvider::Embedded,
        MoviePackageProvider::Select, MoviePackageProvider::KeptName, MoviePackageProvider::Keep};
    const auto mode = materialize ? MM_VMM_PRIVATE_CONTENT : MM_VMM_WRITABLE_CATALOG;
    std::size_t failed;
    const auto status = mm_vmm_resolve_dependencies(&dependencies, mode, &services, &failed);
    if (provider.error) std::rethrow_exception(provider.error);
    if (status == MM_VMM_LIBRARY_MISSING)
    {
        const auto &row = provider.Row(failed);
        const std::string name(row.name, row.name_length);
        if (materialize) throw std::runtime_error("This VMM requires an unavailable or disabled library: " + name);
        throw std::runtime_error("This VMM needs an external expansion that is not installed or enabled: " +
                                 name + ". Use Options > Expansions.");
    }
    if (status == MM_VMM_PACKAGE_NAME_MISMATCH)
        throw std::runtime_error("Embedded VXP name does not match its VMM dependency");
    if (status != MM_VMM_DEPENDENCIES_OK) throw std::runtime_error("Cannot resolve VMM dependencies");
    return std::move(provider.result);
}

std::vector<Installation> DefaultMoviePackages(Store &catalog)
{
    struct Selection
    {
        Store &catalog;
        std::vector<Installation> packages;
        std::exception_ptr error;
    } selection{catalog, {}, {}};
    if (!mm_vmm_select_defaults(catalog.Entries().size(), &selection,
        [](void *p, std::size_t slot) -> int {
            return static_cast<Selection *>(p)->catalog.Entries()[slot].enabled;
        },
        [](void *p, std::size_t slot) -> int {
            auto &state = *static_cast<Selection *>(p);
            try
            {
                state.packages.push_back(state.catalog.Resolve(state.catalog.Entries()[slot].hash));
                return 1;
            }
            catch (...) { state.error = std::current_exception(); return 0; }
        }))
        std::rethrow_exception(selection.error);
    return std::move(selection.packages);
}

void MountMoviePackages(MM::Content::Vfs &filesystem, const std::vector<Installation> &selection,
                        const std::function<void(const std::filesystem::path &)> &validatePath)
{
    std::vector<MM::Content::File> files;
    for (const auto &package : selection)
        AppendPackageMounts(files, package);
    MountPackageFiles(filesystem, files, validatePath, nullptr);
}

void MountMoviePackages(MM::Content::Vfs &filesystem, const MMMoviePackageSelection &selection,
                        const std::function<void(const std::filesystem::path &)> &validatePath,
                        MMVfsPortableMounts **previous)
{
    std::vector<MM::Content::File> files;
    const auto count = mm_movie_package_selection_count(&selection);
    for (std::size_t i = 0; i < count; ++i)
        AppendPackageMounts(files, *static_cast<const Installation *>(mm_movie_package_selection_at(&selection, i)->installation));
    MountPackageFiles(filesystem, files, validatePath, previous);
}
} // namespace StudioV3dmm
