// Licensed under the MIT License.
#include "studio_vmm_content.h"
#include "mm/movie_content_resolver.h"
#include "mm/movie_package.h"
#include "mm/vmm_dependencies.h"
#include "studio_pack_runtime.h"
#include "studio_settings.h"
#include "sdl_dialog.h"
#include "platform_text.h"
#include "text_utf8.h"
#include "mm/content_vfs.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <optional>
#include <stdexcept>
#include "studio.h"
#include "studio_pack_options.h"
#include "studio_v3dmm.h"
#undef size
ASSERTNAME
namespace StudioV3dmm
{
namespace
{
namespace fs = std::filesystem;
namespace V = MM::V3dmm;
std::unique_ptr<Store> store;
std::unique_ptr<MMMoviePackageState, decltype(&mm_movie_package_state_close)> packageState{
    nullptr, mm_movie_package_state_close};
fs::path Path(const MMFilenameValue *filename)
{
    return fs::u8path(StudioPacks::UTF8(mm_native_filename_path(filename), mm_string_value_count(&filename->path)));
}
void Report(const std::exception &error)
{
    std::fprintf(stderr, "v3dmm: %s\n", error.what());
    const auto batch = std::getenv("THREEDMM_BATCH_TEST");
    if (!batch || std::string(batch) != "1")
    {
        KauaiDialogs::Session alert;
        if (alert.InitAlert(error.what(), "V3DMM content", KauaiDialogs::AlertButtons::ok))
            KauaiSDL::RunDialog(alert);
    }
    PushErc(ercSocBadFile);
}
void ValidatePackagePath(const char *path)
{
    MMNativeFilename storage;
    const auto name = mm_native_filename_view(&storage);
    mm_filename_owned_init(&name, nullptr);
    if (!StudioPacks::SetFilename(&name, path))
        throw std::runtime_error("VXP content path cannot be represented by the movie engine");
}
MMVmmStockLibraries AvailableStock()
{
    const auto &preferences = StudioPacks::ActivePreferences();
    std::array<MMI32, MM_VMM_LIBRARY_COUNT - MM_VMM_NICKELODEON> sources;
    static_assert(std::tuple_size<decltype(sources)>::value == std::tuple_size<StudioPacks::Preferences>::value);
    for (std::size_t i = 0; i < sources.size(); ++i)
        sources[i] = preferences[i].sourceId;
    MMVmmStockLibraries stock = 0;
    for (const auto &product : StudioPacks::Products().entries)
    {
        const std::string id(product.sourceId.begin(), product.sourceId.end());
        stock |= mm_vmm_stock_product_libraries(sources.data(), id.data(), id.size());
    }
    return stock;
}

V::DependencyList StockLibraries(MMVmmStockLibraries stock)
{
    auto libraries = V::CreateDependencies();
    if (mm_vmm_append_available_stock(libraries.get(), stock) != MM_VMM_DEPENDENCIES_OK)
        throw std::bad_alloc();
    return libraries;
}

int WithPackageSaveFiles(void *working, void *output, MMMoviePackageWrite *write, void *context)
{
    try
    {
        const auto *movie = static_cast<const MMFilenameValue *>(working);
        const auto *destination = static_cast<const MMFilenameValue *>(output);
        if (!movie || !destination || destination->state->type != MM_SAVE_BUNDLE)
            throw std::runtime_error("This movie uses V3DMM content. Save it with a .vmm filename.");
        WriteMoviePackage(Path(movie), Path(destination), write, context);
        return 1;
    }
    catch (const std::exception &error)
    {
        Report(error);
        return 0;
    }
}

const MMMoviePackageHost packageHost = {
    PackageFileAccess::Services(true), WithPackageSaveFiles,
    [] {
        if (vptagm)
            vptagm->InvalidateSource(6);
    },
    [] {
        if (auto studio = vpapp->Pstdio())
            studio->ReleaseBrcn();
    }};

struct StudioMovieAdmission
{
    void *working = nullptr;
    MovieSelection selection{nullptr, mm_movie_package_selection_close};
    V::DependencyList libraries{nullptr, mm_vmm_dependency_list_close};
    MMVmmMovieAdmission admitted{};
    std::string directory;
    std::exception_ptr error;

    ~StudioMovieAdmission() { mm_vmm_admission_close(&admitted); }

    static const char *WorkspaceParent(void *context) noexcept
    {
        auto &host = *static_cast<StudioMovieAdmission *>(context);
        try
        {
            const auto work = store->Root() / "work";
            fs::create_directories(work);
            host.directory = work.u8string();
            return host.directory.c_str();
        }
        catch (...) { host.error = std::current_exception(); return nullptr; }
    }

    static MMVmmResult Packages(void *context, const MMVmmDependencyList *authored, MMVmmWork *) noexcept
    {
        auto &host = *static_cast<StudioMovieAdmission *>(context);
        try
        {
            // Include installed stock libraries even when this movie uses none of their assets.
            const auto stock = AvailableStock();
            host.libraries = StockLibraries(stock);
            if (!host.working)
                throw std::runtime_error("VMM working path is unavailable");
            host.selection = Store::ResolveMoviePackages(*authored, stock, [] { return store.get(); },
                                                         host.libraries.get());
            return MM_VMM_OK;
        }
        catch (...) { host.error = std::current_exception(); return MM_VMM_READ_FAILED; }
    }
};

int Prepare(void *, void *original, void *working, int *bundled, MMMovieContainer *result)
{
    try
    {
        const auto source = original ? fs::absolute(Path(static_cast<const MMFilenameValue *>(original))).u8string()
                                     : std::string{};
        StudioMovieAdmission host;
        host.working = working;
        const MMVmmAdmissionServices services{&host, "", MM_VMM_WRITABLE_CATALOG,
            StudioMovieAdmission::WorkspaceParent, StudioMovieAdmission::Packages};
        const auto admission = mm_vmm_admit_movie(source.c_str(), original && *bundled, nullptr, &services, &host.admitted);
        if (host.error) std::rethrow_exception(host.error);
        if (admission == MM_VMM_NO_MEMORY) throw std::bad_alloc();
        if (admission != MM_VMM_OK && admission != MM_VMM_NOT_BUNDLE)
            throw std::runtime_error(mm_vmm_error(admission));
        const bool isBundled = admission == MM_VMM_OK;
        if (isBundled)
        {
            String path;
            if (!StudioPacks::SetText(&path, host.admitted.archive.path) ||
                !mm_native_filename_build(static_cast<MMFilenameValue *>(working), path.Psz(), MM_FILENAME_NIL))
                throw std::runtime_error("VMM working path cannot be represented by the movie engine");
        }
        else
        {
            host.selection = store->DefaultMoviePackages();
            host.libraries = StockLibraries(AvailableStock());
        }
        PackageFileAccess files{ValidatePackagePath, {}};
        int mountError = MM_VFS_OK;
        const auto status = mm_movie_package_open(packageState.get(), &host.admitted.archive, isBundled,
            host.selection.get(), host.libraries.get(), &files, result, &mountError);
        CheckActivation(status, files, mountError);
        host.libraries.release();
        host.selection.release();
        *bundled = isBundled;
        return true;
    }
    catch (const std::exception &error)
    {
        Report(error);
        return false;
    }
}
} // namespace
void Initialize()
{
    auto overridePath = std::getenv("THREEDMM_PACK_DIR");
    auto root = overridePath && *overridePath ? fs::u8path(overridePath)
                                              : fs::u8path(StudioSettings::IniPath()).parent_path() / "content/packs";
    store.reset(new Store(root / "v3dmm"));
    packageState.reset(mm_movie_package_state_create(StudioPacks::Filesystem().Handle(), &packageHost));
    if (!packageState)
        throw std::bad_alloc();
    auto selection = store->DefaultMoviePackages();
    PackageFileAccess files{ValidatePackagePath, {}};
    int mountError = MM_VFS_OK;
    const auto status = mm_movie_package_defaults(packageState.get(), selection.get(), &files, &mountError);
    CheckActivation(status, files, mountError);
    selection.release();
    Movie::SetContainerPrepare(Prepare);
}
Store &Packages()
{
    return *store;
}
std::vector<std::string> AppliedPackages(PMovie movie)
{
    const auto *selection = mm_movie_package_selection(movie ? movie->SaveState() : nullptr);
    std::vector<std::string> result;
    if (selection)
    {
        const auto count = mm_movie_package_selection_count(selection);
        result.reserve(count);
        for (std::size_t i = 0; i < count; ++i)
            result.emplace_back(mm_movie_package_selection_at(selection, i)->id);
    }
    return result;
}
void SetAppliedPackages(PMovie movie, const std::vector<std::string> &hashes)
{
    auto *save = movie ? movie->SaveState() : nullptr;
    if (!mm_movie_package_selection(save))
        throw std::runtime_error("Open a movie before applying packages.");
    if (movie->FPlaying())
        throw std::runtime_error("Stop playback before changing the movie's packages.");
    std::vector<const char *> ids;
    ids.reserve(hashes.size());
    for (const auto &hash : hashes)
    {
        if (hash.find('\0') != std::string::npos)
            CheckActivation(MM_MOVIE_PACKAGE_INVALID_ID, {}, MM_VFS_OK);
        ids.push_back(hash.c_str());
    }
    PackageFileAccess files{ValidatePackagePath, {}};
    store->ApplyMoviePackages(save, ids.data(), ids.size(), files);
}
std::string Display(const std::string &bytes)
{
    auto count = KauaiText::ToUtf16(bytes.data(), bytes.size(), KauaiText::Encoding::WindowsAnsi, nullptr, 0);
    std::vector<std::uint16_t> units(count);
    std::string text;
    if (count && KauaiText::ToUtf16(bytes.data(), bytes.size(), KauaiText::Encoding::WindowsAnsi, units.data(), count))
        KauaiText::EncodeUtf8(units, text);
    return text;
}
bool SourceRoot(const MMFilenameValue *path)
{
    if (!mm_movie_package_active_count(packageState.get()))
        return false;
    return StudioPacks::SetFilename(path, store->Root().u8string(), kftgDir);
}
bool Archive(LegacyLong sid, FileType type, LegacyLong index, const MMFilenameValue *path)
{
    struct ProductRows
    {
        std::optional<StudioContent::Products> products;
        std::string id, title;
        std::exception_ptr error;
    } rows;
    const auto productAt = [](void *context, std::size_t reverseIndex, MMMovieContentProduct *output) noexcept -> int {
        auto &rows = *static_cast<ProductRows *>(context);
        try
        {
            if (!rows.products)
                rows.products.emplace(StudioPacks::Products());
            const auto &entries = rows.products->entries;
            if (reverseIndex >= entries.size())
                return 0;
            const auto &product = entries[entries.size() - 1 - reverseIndex];
            rows.id.assign(product.sourceId.begin(), product.sourceId.end());
            rows.title.assign(product.title.begin(), product.title.end());
            *output = {rows.id.data(), rows.title.c_str(), rows.id.size()};
            return 1;
        }
        catch (...) { rows.error = std::current_exception(); return -1; }
    };
    const char *location = nullptr;
    const int found = mm_movie_content_find_archive(StudioPacks::Filesystem().Handle(), sid,
        type == kftgContent ? ".3cn" : ".3th", index, productAt, &rows, &location);
    if (rows.error)
        std::rethrow_exception(rows.error);
    if (found < 0)
        throw std::bad_alloc();
    return found && (!location || StudioPacks::SetFilename(path, location));
}
} // namespace StudioV3dmm
