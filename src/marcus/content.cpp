#include "content.h"
#include "movie_input.h"
#include "studio_packs.h"
#include "studio_settings_reader.h"
#include "studio_vmm_content.h"
#include "vmm_work.h"
#include "mm/movie_content_resolver.h"
#include "mm/stock_content.h"
#include "mm/vmm_dependencies.h"
#include <cstdlib>
#include <exception>
#include <stdexcept>

namespace fs = std::filesystem;
namespace V = MM::V3dmm;
namespace C = MM::Content;
namespace
{
MMWide Wide(std::uint64_t value)
{
    return {static_cast<MMU32>(value), mm_signed_word(static_cast<MMU32>(value >> 32))};
}

std::uint64_t Position(MMWide value)
{
    return (std::uint64_t(value.high) << 32) | value.low;
}

void AppendDependency(MMVmmDependencyList *list, const std::string &name, const V::Range &range)
{
    auto input = range.file.empty() ? nullptr : std::make_unique<V::Range>(range);
    const MMVmmRetainedDependency row{name.data(), name.size(), Wide(range.offset), Wide(range.length), input.get()};
    if (!mm_vmm_dependency_list_append(list, &row))
        throw std::bad_alloc();
    input.release();
}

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
    fs::path root;
    std::unique_ptr<MarcusVmmWork, decltype(&marcus_vmm_work_close)> work{nullptr, marcus_vmm_work_close};
    std::unique_ptr<StudioV3dmm::Store> packages;
    std::unique_ptr<MMVmmDependencyList, decltype(&mm_vmm_dependency_list_close)> dependencies{
        mm_vmm_dependency_list_create([](void *archive) noexcept { delete static_cast<V::Range *>(archive); }),
        mm_vmm_dependency_list_close};
    bool catalogRead = false;
    int defaultsLoaded = 0;
    Impl()
    {
        if (!dependencies)
            throw std::bad_alloc();
    }
    MarcusVmmWork *Working()
    {
        if (!work)
        {
            const auto temporary = fs::temp_directory_path().u8string();
            int status;
            work.reset(marcus_vmm_work_create(temporary.c_str(), &status));
            if (status == MARCUS_VMM_WORK_MEMORY)
                throw std::bad_alloc();
            if (!work)
                throw std::runtime_error("Cannot create a private movie content directory");
        }
        return work.get();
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
        auto *stage = Working();
        int status;
        const char *directory = marcus_vmm_work_package(stage, static_cast<MMU32>(index), &status);
        if (status == MARCUS_VMM_WORK_MEMORY)
            throw std::bad_alloc();
        if (!directory)
            throw std::runtime_error("Portable package staging path already exists");
        auto members = V::Materialize(dependency.archive, fs::u8path(directory), {}, [stage](const char *filename) {
            if (!marcus_vmm_work_record_member(stage, filename))
                throw std::bad_alloc();
        });
        return {metadata.name, metadata.author,         {},
                true,          dependency.archive.file, std::move(members)};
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
        if (!mm_vmm_dependency_list_add_library(impl->dependencies.get(), mm_vmm_library_name(MM_VMM_BASE_LIBRARY)))
            throw std::bad_alloc();
        movie = impl->input->path;
        return;
    }
    for (const auto &dependency : bundle->dependencies)
        AppendDependency(impl->dependencies.get(), dependency.name, dependency.archive);
    const auto resolved = StudioV3dmm::ResolveMoviePackages(*bundle,
        [&](const std::string &name) { return files.Mounted(C::SourceKey(name)); },
        [&] { impl->Catalog(); return impl->packages.get(); },
        [&](const V::Dependency &dependency, std::size_t index, const V::Package &metadata) {
            return impl->Materialize(dependency, index, metadata);
        });
    StudioV3dmm::MountMoviePackages(files, resolved.portable);
    const char *workingMovie = marcus_vmm_work_movie(impl->Working());
    if (!workingMovie)
        throw std::bad_alloc();
    movie = fs::u8path(workingMovie);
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
    const auto loadDefaults = [](void *p, MMVmmDependencyList *dependencies) -> int {
        auto &state = *static_cast<SourcePreparation *>(p);
        try
        {
            auto &impl = state.impl;
            impl.Catalog();
            const auto selection = impl.packages ? StudioV3dmm::DefaultMoviePackages(*impl.packages)
                                                : std::vector<StudioV3dmm::Installation>{};
            for (const auto &package : selection)
                AppendDependency(dependencies, package.name, V::WholeFile(package.archive));
            StudioV3dmm::MountMoviePackages(state.files, selection);
            return 1;
        }
        catch (...) { state.error = std::current_exception(); return 0; }
    };
    if (!mm_movie_content_prepare_source(name.data(), name.size(), bundled, &impl->defaultsLoaded,
                                         impl->dependencies.get(), loadDefaults, &preparation))
    {
        if (preparation.error)
            std::rethrow_exception(preparation.error);
        throw std::bad_alloc();
    }
}

bool MarcusContent::HasEmbeddedDependencies() const
{
    return mm_vmm_dependency_list_has_embedded(impl->dependencies.get()) != 0;
}

std::vector<V::Dependency> MarcusContent::Dependencies() const
{
    const auto *list = impl->dependencies.get();
    const auto count = mm_vmm_dependency_list_count(list);
    std::vector<V::Dependency> result;
    result.reserve(count);
    for (std::size_t slot = 0; slot < count; ++slot)
    {
        const auto &row = *mm_vmm_dependency_list_at(list, slot);
        auto archive = row.archive ? *static_cast<const V::Range *>(row.archive) : V::Range{};
        archive.offset = Position(row.archive_offset);
        archive.length = Position(row.archive_length);
        result.push_back({std::string(row.name, row.name_length), std::move(archive)});
    }
    return result;
}
