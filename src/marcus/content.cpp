#include "content.h"
#include "managed_pack_errors.h"
#include "movie_input.h"
#include "movie_open.h"
#include "stock_mounts.h"
#include "studio_settings_reader.h"
#include "studio_vmm_content.h"
#include "mm/movie_content_resolver.h"
#include "mm/vmm_dependencies.h"
#include "mm/vxp_installed.h"
#include <cstdlib>
#include <exception>
#include <stdexcept>

namespace fs = std::filesystem;
namespace C = MM::Content;
namespace
{
struct StockStoreHost
{
    fs::path &root;
    std::string managedRoot;
    std::exception_ptr failure;

    static void Report(void *context, MMNativeScanOperation operation, const char *path, int error) noexcept
    {
        auto &host = *static_cast<StockStoreHost *>(context);
        try { C::ThrowDirectoryError(operation, path, error); }
        catch (...) { host.failure = std::current_exception(); }
    }
    static const char *StoreRoot(void *context) noexcept
    {
        auto &host = *static_cast<StockStoreHost *>(context);
        try
        {
            const auto settings = fs::u8path(studio_settings_ini_path());
            const auto overridePath = std::getenv("THREEDMM_PACK_DIR");
            host.root = overridePath && *overridePath ? fs::u8path(overridePath) : settings.parent_path() / "content/packs";
            if (!host.root.is_absolute())
                throw std::runtime_error("THREEDMM_PACK_DIR must be absolute");
            host.managedRoot = fs::absolute(host.root).lexically_normal().u8string();
            return host.managedRoot.c_str();
        }
        catch (...)
        {
            host.failure = std::current_exception();
            return nullptr;
        }
    }
};
}

struct MarcusContent::Impl
{
    MarcusMovieOpenInput input{};
    fs::path root;
    StudioV3dmm::InstalledCatalog packages{nullptr, mm_vxp_installed_catalog_close};
    bool catalogRead = false;
    int defaultsLoaded = 0;
    ~Impl() { marcus_movie_open_input_close(&input); }
    MMVxpInstalledCatalog *Catalog()
    {
        if (!catalogRead)
        {
            packages = StudioV3dmm::OpenInstalledCatalog(root / "v3dmm");
            catalogRead = true;
        }
        return packages.get();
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
    StockStoreHost stock{impl->root, {}, {}};
    const MarcusStockServices stockServices{&stock, StockStoreHost::Report, StockStoreHost::StoreRoot};
    MarcusStockMountError mountError{};
    const auto stockResult = marcus_mount_stock(files.Handle(), directory.c_str(), adjacent.c_str(), &stockServices, &mountError);
    if (stock.failure) std::rethrow_exception(stock.failure);
    if (stockResult == MARCUS_STOCK_SETTINGS)
    {
        StudioPacks::CheckPreferences(mountError.preference_result, mountError.preference_detail);
        throw std::runtime_error("Cannot read Studio's expansion preferences");
    }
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
        std::exception_ptr error;
    } host{*impl, files, {}};
    const MarcusMovieInputServices services{&host,
        [](void *p, const MMVmmDependencyList *dependencies, MMVmmWork *work) noexcept -> MMVmmResult {
            auto &state = *static_cast<InputHost *>(p);
            try
            {
                StudioV3dmm::MountPrivateMoviePackages(state.files, *dependencies, *work,
                    [&] { return state.content.Catalog(); });
                return MM_VMM_OK;
            }
            catch (...) { state.error = std::current_exception(); return MM_VMM_READ_FAILED; }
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
            StudioV3dmm::MountInstalledDefaults(state.files, state.impl.Catalog(), *dependencies);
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
