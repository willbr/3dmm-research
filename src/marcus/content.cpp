#include "content.h"
#include "movie_input.h"
#include "movie_open.h"
#include "stock_mounts.h"
#include "studio_packs.h"
#include "studio_settings_reader.h"
#include "studio_vmm_content.h"
#include "mm/movie_content_resolver.h"
#include "mm/vmm_dependencies.h"
#include <cstdlib>
#include <exception>
#include <optional>
#include <stdexcept>

namespace fs = std::filesystem;
namespace V = MM::V3dmm;
namespace C = MM::Content;
namespace
{
struct StockStoreHost
{
    fs::path &root;
    std::optional<StudioPacks::Store> store;
    StudioPacks::Preferences preferences;
    std::array<MarcusStockPreference, std::tuple_size_v<StudioPacks::Preferences>> rows;
    StudioPacks::Info installation;
    std::exception_ptr failure;

    template<class Result, class Operation> static Result Run(void *context, Result failed, Operation operation) noexcept
    {
        auto &host = *static_cast<StockStoreHost *>(context);
        try { return operation(host); }
        catch (...) { host.failure = std::current_exception(); return failed; }
    }
    static int Probe(void *context, const char *path, int regularFile)
    {
        return Run(context, -1, [&](auto &) {
            const auto status = fs::status(fs::u8path(path));
            return regularFile ? fs::is_regular_file(status) : fs::is_directory(status);
        });
    }
    static int ReadDirectory(void *context, const char *path, MMVfsVisit *visit, void *data)
    {
        return Run(context, int(MM_VFS_IO), [&](auto &) { return C::ReadDirectory(fs::u8path(path), visit, data); });
    }
    static int OpenStore(void *context)
    {
        return Run(context, 0, [](auto &host) {
            const auto settings = fs::u8path(studio_settings_ini_path());
            const auto overridePath = std::getenv("THREEDMM_PACK_DIR");
            host.root = overridePath && *overridePath ? fs::u8path(overridePath) : settings.parent_path() / "content/packs";
            if (!host.root.is_absolute())
                throw std::runtime_error("THREEDMM_PACK_DIR must be absolute");
            host.store.emplace(host.root);
            return 1;
        });
    }
    static int Preferences(void *context, const char *text, size_t bytes, const MarcusStockPreference **rows, size_t *count)
    {
        return Run(context, 0, [&](auto &host) {
            host.preferences = StudioPacks::Parse(std::string(text, bytes));
            const auto &definitions = StudioPacks::Definitions();
            for (std::size_t i = 0; i < host.rows.size(); ++i)
            {
                const auto &definition = definitions[i];
                const auto &preference = host.preferences[i];
                host.rows[i] = {definition.sourceTitle, definition.sourceFolder, preference.enabled, preference.remove};
            }
            *rows = host.rows.data();
            *count = host.rows.size();
            return 1;
        });
    }
    static MMStockStatus Managed(void *context, size_t pack, const char **path)
    {
        return Run(context, MM_STOCK_ERROR, [&](auto &host) {
            host.installation = host.store->Inspect(StudioPacks::Definitions()[pack].id, host.preferences[pack]);
            if (!host.installation.installed)
                return MM_STOCK_MISSING;
            if (!host.installation.valid)
                return MM_STOCK_INVALID;
            *path = host.installation.path.c_str();
            return MM_STOCK_READY;
        });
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
    : MarcusContent(MarcusFileFromPath(fs::u8path(input)).get(), baseDirectory)
{
}

MarcusContent::MarcusContent(const MarcusFileLease *input, const std::string &baseDirectory) : impl(new Impl)
{
    const auto base = baseDirectory.empty() ? fs::path{} : fs::absolute(fs::u8path(baseDirectory));
    const auto directory = base.u8string(), adjacent = base.parent_path().u8string();
    StockStoreHost stock{impl->root, {}, {}, {}, {}, {}};
    const MarcusStockServices stockServices{&stock, StockStoreHost::Probe, StockStoreHost::ReadDirectory,
        StockStoreHost::OpenStore, StockStoreHost::Preferences, StockStoreHost::Managed};
    MarcusStockMountError mountError{};
    const auto stockResult = marcus_mount_stock(files.Handle(), directory.c_str(), adjacent.c_str(), &stockServices, &mountError);
    if (stock.failure) std::rethrow_exception(stock.failure);
    if (stockResult == MARCUS_STOCK_SETTINGS)
        throw std::runtime_error("Cannot read Studio's expansion preferences");
    if (stockResult != MARCUS_STOCK_OK)
    {
        if (mountError.vfs_status == MM_VFS_MEMORY) throw std::bad_alloc();
        if (mountError.source) throw std::runtime_error(std::string(mm_vfs_error(mountError.vfs_status)) + " in " + mountError.source);
        throw std::runtime_error("Cannot mount stock movie content.");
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
