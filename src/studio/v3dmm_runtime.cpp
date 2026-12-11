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
#include "studio_v3dmm.h"
#undef size
ASSERTNAME
namespace StudioV3dmm
{
namespace
{
std::unique_ptr<Store> store;
std::unique_ptr<MMMoviePackageState, decltype(&mm_movie_package_state_close)> packageState{
    nullptr, mm_movie_package_state_close};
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
struct ProductRows
{
    std::optional<StudioContent::Products> products;
    std::string id, title;
    std::exception_ptr error;

    static int Read(void *context, std::size_t reverseIndex, MMMovieContentProduct *output) noexcept
    {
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
        catch (...)
        {
            rows.error = std::current_exception();
            return -1;
        }
    }

    void CheckResult(int status) const
    {
        if (error)
            std::rethrow_exception(error);
        if (status < 0)
            throw std::bad_alloc();
    }
};

MMVmmStockLibraries AvailableStock()
{
    const auto &preferences = StudioPacks::ActivePreferences();
    std::array<MMI32, MM_VMM_LIBRARY_COUNT - MM_VMM_NICKELODEON> sources;
    static_assert(std::tuple_size<decltype(sources)>::value == std::tuple_size<StudioPacks::Preferences>::value);
    for (std::size_t i = 0; i < sources.size(); ++i)
        sources[i] = preferences[i].sourceId;
    ProductRows rows;
    MMVmmStockLibraries stock = 0;
    rows.CheckResult(mm_movie_content_stock_libraries(sources.data(), ProductRows::Read, &rows, &stock));
    return stock;
}

int WithPackageSaveFiles(void *working, void *output, MMMoviePackageWrite *write, void *context)
{
    try
    {
        WriteNamedMoviePackage(static_cast<const MMFilenameValue *>(working), static_cast<const MMFilenameValue *>(output),
                               write, context);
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

int Prepare(void *, void *original, void *working, int *bundled, MMMovieContainer *result)
{
    try
    {
        PackageFileAccess files(true);
        *bundled = store->OpenMovie(static_cast<const MMFilenameValue *>(original), *bundled != 0,
            static_cast<const MMFilenameValue *>(working), packageState.get(), files, *result, AvailableStock);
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
    const auto root = StudioPacks::PackRoot(StudioSettings::IniPath().c_str(), false);
    store.reset(new Store(root / "v3dmm"));
    packageState.reset(mm_movie_package_state_create(StudioPacks::Filesystem().Handle(), &packageHost));
    if (!packageState)
        throw std::bad_alloc();
    PackageFileAccess files(true);
    store->ActivateDefaultPackages(packageState.get(), files, nullptr, nullptr);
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
    PackageFileAccess files(true);
    std::vector<const char *> ids;
    ids.reserve(hashes.size());
    for (const auto &hash : hashes)
    {
        if (hash.find('\0') != std::string::npos)
            CheckActivation(MM_MOVIE_PACKAGE_INVALID_ID, files, MM_VFS_OK);
        ids.push_back(hash.c_str());
    }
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
TagSourceAccess SourceDirectory(const void *title, MMU32 titleCount, const void *shortName, MMU32 shortCount,
                                const MMFilenameValue *path)
{
    static_assert(static_cast<int>(TagSourceAccess::Legacy) == MM_STOCK_ACCESS_LEGACY &&
                  static_cast<int>(TagSourceAccess::Available) == MM_STOCK_ACCESS_AVAILABLE &&
                  static_cast<int>(TagSourceAccess::Disabled) == MM_STOCK_ACCESS_DISABLED &&
                  static_cast<int>(TagSourceAccess::Missing) == MM_STOCK_ACCESS_MISSING);
    const MMVxpTagSourceNames names{title, shortName, titleCount, shortCount, sizeof(achar)};
    const auto packs = StudioPacks::AccessStates();
    const auto access = store ? store->SourceDirectory(names, packs.data(), packageState.get(), path)
                              : mm_vxp_movie_source_directory(&names, packs.data(), nullptr, nullptr, path);
    return static_cast<TagSourceAccess>(access);
}
bool Archive(LegacyLong sid, FileType type, LegacyLong index, const MMFilenameValue *path)
{
    ProductRows rows;
    const int found = mm_vxp_movie_archive_filename(StudioPacks::Filesystem().Handle(), sid,
        type == kftgContent ? ".3cn" : ".3th", index, ProductRows::Read, &rows, path);
    rows.CheckResult(found);
    return found != 0;
}
} // namespace StudioV3dmm
