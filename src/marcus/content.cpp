#include "content.h"
#include "live_edits.h"
#include "movie_input.h"
#include "movie_open.h"
#include "studio_packs.h"
#include "studio_settings_reader.h"
#include "studio_vmm_content.h"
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
    MarcusMovieOpenInput input{};
    fs::path root;
    std::unique_ptr<StudioV3dmm::Store> packages;
    bool catalogRead = false;
    int defaultsLoaded = 0;
    ~Impl() { marcus_movie_open_input_close(&input); }
    void Catalog()
    {
        if (catalogRead)
            return;
        if (fs::exists(root / "v3dmm/catalog.sqlite3") || fs::exists(root / "v3dmm/catalog.json"))
            packages = std::make_unique<StudioV3dmm::Store>(root / "v3dmm");
        catalogRead = true;
    }
    static StudioV3dmm::Installation Materialize(MMVmmWork *stage, const V::Range &archive, std::size_t index,
                                                const V::Package &metadata)
    {
        MMVmmResult status;
        const char *directory = mm_vmm_work_package(stage, static_cast<MMU32>(index), &status);
        if (status == MM_VMM_NO_MEMORY)
            throw std::bad_alloc();
        if (!directory)
            throw std::runtime_error("Portable package staging path already exists");
        auto members = V::Materialize(archive, fs::u8path(directory), {}, [stage](const char *filename) {
            if (!mm_vmm_work_record_member(stage, filename))
                throw std::bad_alloc();
        });
        return {metadata.name, metadata.author,         {},
                true,          archive.file, std::move(members)};
    }
};
MarcusContent::MarcusContent(const std::string &input, const std::string &baseDirectory)
    : MarcusContent(std::make_shared<MarcusMovieFile>(fs::u8path(input)), baseDirectory)
{
}
MarcusContent::MarcusContent(std::shared_ptr<MarcusMovieFile> input, const std::string &baseDirectory)
    : MarcusContent(MarcusEditFile::Hold(input).get(), baseDirectory)
{
}

MarcusContent::MarcusContent(const MarcusFileLease *input, const std::string &baseDirectory) : impl(new Impl)
{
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
    struct InputHost
    {
        Impl &content;
        C::Vfs &files;
        std::string temporary;
        std::exception_ptr error;
    } host{*impl, files, {}, {}};
    const MarcusMovieInputServices services{&host,
        [](void *p) noexcept -> const char * {
            auto &state = *static_cast<InputHost *>(p);
            try
            {
                state.temporary = fs::temp_directory_path().u8string();
                return state.temporary.c_str();
            }
            catch (...) { state.error = std::current_exception(); return nullptr; }
        },
        [](void *p, const MMVmmDependencyList *dependencies, MMVmmWork *work) noexcept -> int {
            auto &state = *static_cast<InputHost *>(p);
            try
            {
                const auto resolved = StudioV3dmm::ResolveMoviePackages(*dependencies,
                    [&](const char *name) { return state.files.Mounted(C::SourceKey(name)); },
                    [&] { state.content.Catalog(); return state.content.packages.get(); },
                    [&](const V::Range &archive, std::size_t index, const V::Package &metadata) {
                        return Impl::Materialize(work, archive, index, metadata);
                    });
                StudioV3dmm::MountMoviePackages(state.files, resolved.portable);
                return 1;
            }
            catch (...) { state.error = std::current_exception(); return 0; }
        }};
    const auto result = marcus_movie_open_input(&impl->input, input, &services);
    if (host.error) std::rethrow_exception(host.error);
    if (result == MM_VMM_NO_MEMORY) throw std::bad_alloc();
    if (result != MM_VMM_OK) throw std::runtime_error(mm_vmm_error(result));
}
MarcusContent::~MarcusContent() = default;

MarcusFileLease *MarcusContent::Selected() const noexcept { return impl->input.selected; }
const MarcusFileLease *MarcusContent::Archive() const noexcept { return impl->input.archive; }
bool MarcusContent::IsBundled() const noexcept { return impl->input.bundled != 0; }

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
                V::AppendDependency(*dependencies, package.name, V::WholeFile(package.archive));
            StudioV3dmm::MountMoviePackages(state.files, selection);
            return 1;
        }
        catch (...) { state.error = std::current_exception(); return 0; }
    };
    if (!mm_movie_content_prepare_source(name.data(), name.size(), impl->input.bundled, &impl->defaultsLoaded,
                                         impl->input.dependencies, loadDefaults, &preparation))
    {
        if (preparation.error)
            std::rethrow_exception(preparation.error);
        throw std::bad_alloc();
    }
}

bool MarcusContent::HasEmbeddedDependencies() const
{
    return mm_vmm_dependency_list_has_embedded(impl->input.dependencies) != 0;
}

const MMVmmDependencyList &MarcusContent::Dependencies() const
{
    return *impl->input.dependencies;
}
