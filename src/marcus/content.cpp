#include "content.h"
#include "movie_input.h"
#include "studio_packs.h"
#include "studio_settings_reader.h"
#include "studio_vmm_content.h"
#include "mm/movie_content_resolver.h"
#include "mm/stock_content.h"
#include "mm/vmm_dependencies.h"
#include <SDL3/SDL.h>
#include <cstdlib>
#include <exception>
#include <random>
#include <stdexcept>

namespace fs = std::filesystem;
namespace V = MM::V3dmm;
namespace C = MM::Content;
namespace
{
struct StockMountHost
{
    C::Vfs &files;
    const fs::path &base, &parent;
    const StudioPacks::Store &store;
    const StudioPacks::Definition &definition;
    const StudioPacks::Preference &preference;
    StudioPacks::Info managed;
    std::exception_ptr error;

    const fs::path &Root(MMStockLocation location) const { return location == MM_STOCK_ADJACENT ? parent : base; }
    static MMStockStatus Probe(void *context, MMStockLocation location, const char *child)
    {
        auto &host = *static_cast<StockMountHost *>(context);
        try
        {
            if (location == MM_STOCK_MANAGED)
            {
                host.managed = host.store.Inspect(host.definition.id, host.preference);
                if (!host.managed.installed)
                    return MM_STOCK_MISSING;
                return host.managed.valid ? MM_STOCK_READY : MM_STOCK_INVALID;
            }
            const auto &root = host.Root(location);
            return !root.empty() && fs::is_directory(root / child) ? MM_STOCK_READY : MM_STOCK_MISSING;
        }
        catch (...) { host.error = std::current_exception(); return MM_STOCK_ERROR; }
    }
    static int Mount(void *context, MMStockLocation location, const char *child, const char *source)
    {
        auto &host = *static_cast<StockMountHost *>(context);
        try
        {
            const auto path = location == MM_STOCK_MANAGED ? fs::u8path(host.managed.path) : host.Root(location) / child;
            host.files.MountDirectory(source, path);
            return host.files.Mounted(source);
        }
        catch (...) { host.error = std::current_exception(); return -1; }
    }
};
}

struct MarcusContent::Impl
{
    std::shared_ptr<MarcusMovieFile> input;
    fs::path root, work;
    std::vector<fs::path> ownedFiles, ownedDirectories;
    std::unique_ptr<StudioV3dmm::Store> packages;
    std::vector<V::Dependency> dependencies{{mm_vmm_library_name(MM_VMM_BASE_LIBRARY), {}}};
    bool catalogRead = false;
    int defaultsLoaded = 0;
    ~Impl()
    {
        // Only remove files created by this session, never a shared installation.
        std::error_code ignored;
        for (auto i = ownedFiles.rbegin(); i != ownedFiles.rend(); ++i)
            fs::remove(*i, ignored);
        for (auto i = ownedDirectories.rbegin(); i != ownedDirectories.rend(); ++i)
            fs::remove(*i, ignored);
    }
    fs::path Working()
    {
        if (work.empty())
        {
            for (int attempt = 0; attempt < 16 && work.empty(); ++attempt)
            {
                auto candidate =
                    fs::temp_directory_path() / ("marcus-content-" + std::to_string(std::random_device{}()));
                if (fs::create_directory(candidate))
                {
                    work = candidate;
                    ownedDirectories.push_back(work);
                }
            }
            if (work.empty())
                throw std::runtime_error("Cannot create a private movie content directory");
        }
        return work;
    }
    void Catalog()
    {
        if (catalogRead)
            return;
        if (fs::exists(root / "v3dmm/catalog.sqlite3") || fs::exists(root / "v3dmm/catalog.json"))
            packages = std::make_unique<StudioV3dmm::Store>(root / "v3dmm");
        catalogRead = true;
    }
    StudioV3dmm::Installation Materialize(const V::Dependency &dependency, std::size_t index,
                                          const V::Package &metadata)
    {
        auto directory = Working() / ("package-" + std::to_string(index));
        if (!fs::create_directory(directory))
            throw std::runtime_error("Portable package staging path already exists");
        ownedDirectories.push_back(directory);
        for (const auto &member : metadata.members)
        {
            const auto extension = V::Extension(member.name);
            if (extension == ".3cn" || extension == ".3th")
                ownedFiles.push_back(directory / (std::to_string(member.index) + extension));
        }
        return {metadata.name, metadata.author,         {},
                true,          dependency.archive.file, V::Materialize(dependency.archive, directory)};
    }
};
MarcusContent::MarcusContent(const std::string &input, const std::string &baseDirectory)
    : MarcusContent(std::make_shared<MarcusMovieFile>(fs::u8path(input)), baseDirectory)
{
}
MarcusContent::MarcusContent(std::shared_ptr<MarcusMovieFile> input, const std::string &baseDirectory) : impl(new Impl)
{
    impl->input = std::move(input);
    const auto base = baseDirectory.empty() ? fs::path{} : fs::absolute(fs::u8path(baseDirectory));
    const bool media = !base.empty() && fs::is_regular_file(base / ".marcus-media");
    files.MountRetail(base, MM_STOCK_RETAIL_DIRECT);
    auto settings = fs::u8path(studio_settings_ini_path());
    const auto overridePath = std::getenv("THREEDMM_PACK_DIR");
    impl->root = overridePath && *overridePath ? fs::u8path(overridePath) : settings.parent_path() / "content/packs";
    if (!impl->root.is_absolute())
        throw std::runtime_error("THREEDMM_PACK_DIR must be absolute");
    std::string preferenceText;
    if (!media)
    {
        char *text;
        std::size_t length;
        const auto result = studio_settings_read_string("User", "ExpansionPacks", &text, &length);
        if (result == MM_INI_ERROR)
            throw std::runtime_error("Cannot read Studio's expansion preferences");
        if (result == MM_INI_FOUND)
        {
            const std::unique_ptr<char, decltype(&std::free)> owned(text, std::free);
            preferenceText.assign(owned.get(), length);
        }
    }
    const auto preferences = StudioPacks::Parse(preferenceText);
    StudioPacks::Store libraries(impl->root);
    const auto parent = base.parent_path();
    for (std::size_t i = 0; i < preferences.size(); ++i)
    {
        const auto &preference = preferences[i];
        const auto &definition = StudioPacks::Definitions()[i];
        StockMountHost host{files, base, parent, libraries, definition, preference, {}, {}};
        const MMStockMount services{&host, StockMountHost::Probe, StockMountHost::Mount};
        if (!mm_stock_mount_expansion(media ? MM_STOCK_MEDIA : MM_STOCK_LOOSE, preference.enabled, preference.remove,
                                      definition.sourceTitle, definition.sourceFolder, &services))
            std::rethrow_exception(host.error);
    }
    movie = impl->input->contentOrigin.empty() ? impl->input->path : impl->input->contentOrigin;
    auto bundle = V::ProbeBundle(movie);
    bundled = bundle.has_value();
    if (!bundled)
    {
        movie = impl->input->path;
        return;
    }
    impl->dependencies = bundle->dependencies;
    const auto resolved = StudioV3dmm::ResolveMoviePackages(*bundle,
        [&](const std::string &name) { return files.Mounted(C::SourceKey(name)); },
        [&] { impl->Catalog(); return impl->packages.get(); },
        [&](const V::Dependency &dependency, std::size_t index, const V::Package &metadata) {
            return impl->Materialize(dependency, index, metadata);
        });
    StudioV3dmm::MountMoviePackages(files, resolved.portable);
    movie = impl->Working() / "movie.3mm";
    impl->ownedFiles.push_back(movie);
    V::Copy(bundle->movie, movie);
    if (!impl->input->contentOrigin.empty()) movie = impl->input->path;
}
MarcusContent::~MarcusContent() = default;
void MarcusContent::PrepareSource(std::string_view name)
{
    struct SourcePreparation
    {
        Impl &impl;
        C::Vfs &files;
        std::exception_ptr error;
    } preparation{*impl, files, {}};
    const MMMovieSourceDependencies services{&preparation,
        [](void *p, std::size_t slot, std::size_t *bytes) -> const char * {
            const auto &dependencies = static_cast<SourcePreparation *>(p)->impl.dependencies;
            if (slot >= dependencies.size()) return nullptr;
            const auto &name = dependencies[slot].name;
            *bytes = name.size();
            return name.data();
        },
        [](void *p, const char *library) -> int {
            auto &state = *static_cast<SourcePreparation *>(p);
            try { state.impl.dependencies.push_back({library, {}}); return 1; }
            catch (...) { state.error = std::current_exception(); return 0; }
        },
        [](void *p) -> int {
            auto &state = *static_cast<SourcePreparation *>(p);
            try
            {
                auto &impl = state.impl;
                impl.Catalog();
                const auto selection = impl.packages ? StudioV3dmm::DefaultMoviePackages(*impl.packages)
                                                    : std::vector<StudioV3dmm::Installation>{};
                auto dependencies = impl.dependencies;
                for (const auto &package : selection)
                    dependencies.push_back({package.name, V::WholeFile(package.archive)});
                StudioV3dmm::MountMoviePackages(state.files, selection);
                impl.dependencies.swap(dependencies);
                return 1;
            }
            catch (...) { state.error = std::current_exception(); return 0; }
        }};
    if (!mm_movie_content_prepare_source(name.data(), name.size(), bundled, &impl->defaultsLoaded, &services))
        std::rethrow_exception(preparation.error);
}
std::vector<V::Dependency> MarcusContent::Dependencies() const { return impl->dependencies; }
