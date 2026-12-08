// Licensed under the MIT License.
#include "studio_vmm_content.h"
#include "mm/movie_package.h"
#include "mm/vmm_dependencies.h"
#include "studio_pack_runtime.h"
#include "studio_settings.h"
#include "sdl_dialog.h"
#include "platform_text.h"
#include "text_utf8.h"
#include "mm/content_vfs.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <random>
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
fs::path Path(PFilename filename)
{
    String text;
    filename->GetStnPath(&text);
    return fs::u8path(StudioPacks::UTF8(&text));
}
bool FilenameOf(const fs::path &path, PFilename result, FileType type = ftgNil)
{
    String text;
    return StudioPacks::SetText(&text, path.u8string()) && result->FBuildFromPath(&text, type);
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
int MountSelection(void *context, const MMMoviePackageSelection *selection, MMVfsPortableMounts **previous) noexcept
{
    try
    {
        MountMoviePackages(StudioPacks::Filesystem(), *selection,
            [](const fs::path &path) {
                Filename name;
                if (!FilenameOf(path, &name))
                    throw std::runtime_error("VXP content path cannot be represented by the movie engine");
            }, previous);
        return 1;
    }
    catch (...)
    {
        *static_cast<std::exception_ptr *>(context) = std::current_exception();
        return 0;
    }
}
int ResolvePackageId(void *context, const char *id, MMMoviePackageEntry *result) noexcept
{
    try
    {
        const auto &entries = store->Entries();
        const auto installed = std::find_if(entries.begin(), entries.end(),
            [&](const Installation &entry) { return entry.hash == id; });
        if (installed == entries.end())
            return 0;
        auto package = std::make_unique<Installation>(store->Resolve(installed->hash));
        *result = {package->hash.c_str(), package->name.c_str(), package.get()};
        package.release();
        return 1;
    }
    catch (...)
    {
        *static_cast<std::exception_ptr *>(context) = std::current_exception();
        return -1;
    }
}
void CheckActivation(MMMoviePackageResult status, const std::exception_ptr &error)
{
    if (error)
        std::rethrow_exception(error);
    if (status == MM_MOVIE_PACKAGE_MEMORY)
        throw std::bad_alloc();
    if (status == MM_MOVIE_PACKAGE_INVALID_ID)
        throw std::runtime_error("An applied package is missing or selected more than once.");
    if (status == MM_MOVIE_PACKAGE_RESOLVE_FAILED)
        throw std::runtime_error("Cannot resolve an applied VXP package.");
    if (status == MM_MOVIE_PACKAGE_MOUNT_FAILED)
        throw std::runtime_error("Cannot activate the movie's portable packages");
}
bool LibraryAvailable(const char *name)
{
    const auto library = mm_vmm_library_id(name);
    if (library == MM_VMM_BASE_LIBRARY)
        return true;
    if (library == MM_VMM_UNKNOWN_LIBRARY)
        return false;
    const auto index = library - MM_VMM_NICKELODEON;
    auto products = StudioPacks::Products();
    auto source = std::to_string(StudioPacks::ActivePreferences()[index].sourceId);
    return std::any_of(products.entries.begin(), products.entries.end(), [&](const StudioContent::Product &product) {
        return std::string(product.sourceId.begin(), product.sourceId.end()) == source;
    });
}
struct NativeDocument
{
    std::vector<std::string> libraries;
    fs::path working;
    ~NativeDocument()
    {
        if (!working.empty())
        {
            std::error_code ignored;
            fs::remove(working, ignored); // The engine may still own it; never force deletion.
        }
    }
    bool Save(const MMMoviePackageSelection &selection, PFilename movie, PFilename destination) const
    {
        try
        {
            if (!movie || !destination || destination->Ftg() != MM_SAVE_BUNDLE)
                throw std::runtime_error("This movie uses V3DMM content. Save it with a .vmm filename.");
            V::SaveAtomically(Path(destination), [&](const fs::path &candidate) {
                const auto dependencies = ActiveMovieDependencies(libraries, selection);
                V::WriteBundle(V::WholeFile(Path(movie)), *dependencies, candidate);
            });
            return true;
        }
        catch (const std::exception &error)
        {
            Report(error);
            return false;
        }
    }
};

const MMMoviePackageHost packageHost = {
    MountSelection, ResolvePackageId, ReleaseMovieInstallation,
    [](void *document) { delete static_cast<NativeDocument *>(document); },
    [](void *document, const MMMoviePackageSelection *selection, void *working, void *destination) -> int {
        return static_cast<NativeDocument *>(document)->Save(*selection,
            static_cast<PFilename>(working), static_cast<PFilename>(destination));
    },
    [] {
        if (vptagm)
            vptagm->InvalidateSource(6);
    }};

MMMoviePackageDocument *PackageDocument(PMovie movie)
{
    return movie ? static_cast<MMMoviePackageDocument *>(movie->ContainerDocument(mm_movie_package_container_services()))
                 : nullptr;
}

int Prepare(void *, void *original, void *working, int *bundled, MMMovieContainer *result)
{
    try
    {
        std::optional<V::Bundle> bundle;
        if (original)
        {
            const auto path = Path(static_cast<PFilename>(original));
            bundle = *bundled ? std::optional<V::Bundle>(V::ReadBundle(path)) : V::ProbeBundle(path);
        }
        auto document = std::make_unique<NativeDocument>();
        std::vector<Installation> portable;
        if (!bundle)
            portable = DefaultMoviePackages(*store);
        // Preserve legacy library dependencies, even when a movie does not use
        // every enabled pack. Portable exports must never embed these packs.
        for (int id = MM_VMM_NICKELODEON; id < MM_VMM_LIBRARY_COUNT; ++id)
        {
            const auto name = mm_vmm_library_name(static_cast<MMVmmLibrary>(id));
            if (LibraryAvailable(name))
                document->libraries.push_back(name);
        }
        if (bundle)
        {
            if (!working)
                throw std::runtime_error("VMM working path is unavailable");
            // A VMM records its own applied set. Installed/default packages
            // from another movie must not silently reappear in this document.
            auto resolved = ResolveMoviePackages(*bundle->dependencies, LibraryAvailable, [] { return store.get(); });
            portable = std::move(resolved.portable);
            document->libraries.insert(document->libraries.end(), resolved.libraries.begin(), resolved.libraries.end());
            auto work = store->Root() / "work";
            fs::create_directories(work);
            auto candidate = work / ("movie-" + std::to_string(std::random_device{}()) + ".3mm");
            if (fs::exists(candidate))
                throw std::runtime_error("VMM working path already exists");
            V::Copy(bundle->movie, candidate);
            document->working = std::move(candidate);
            if (!FilenameOf(document->working, static_cast<PFilename>(working)))
                throw std::runtime_error("VMM working path cannot be represented by the movie engine");
        }
        auto selection = RetainMoviePackages(std::move(portable));
        std::exception_ptr error;
        const auto status = mm_movie_package_open(packageState.get(), document.get(), bundle.has_value(),
                                                  selection.get(), &error, result);
        CheckActivation(status, error);
        document.release();
        selection.release();
        *bundled = bundle.has_value();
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
    auto selection = RetainMoviePackages(DefaultMoviePackages(*store));
    std::exception_ptr error;
    const auto status = mm_movie_package_defaults(packageState.get(), selection.get(), &error);
    CheckActivation(status, error);
    selection.release();
    Movie::SetContainerPrepare(Prepare);
}
Store &Packages()
{
    return *store;
}
std::vector<std::string> AppliedPackages(PMovie movie)
{
    auto document = PackageDocument(movie);
    std::vector<std::string> result;
    if (document)
    {
        const auto *selection = mm_movie_package_selection(document);
        const auto count = mm_movie_package_selection_count(selection);
        result.reserve(count);
        for (std::size_t i = 0; i < count; ++i)
            result.emplace_back(mm_movie_package_selection_at(selection, i)->id);
    }
    return result;
}
void SetAppliedPackages(PMovie movie, const std::vector<std::string> &hashes)
{
    auto document = PackageDocument(movie);
    if (!document)
        throw std::runtime_error("Open a movie before applying packages.");
    if (movie->FPlaying())
        throw std::runtime_error("Stop playback before changing the movie's packages.");
    std::vector<const char *> ids;
    ids.reserve(hashes.size());
    for (const auto &hash : hashes)
    {
        if (hash.find('\0') != std::string::npos)
            CheckActivation(MM_MOVIE_PACKAGE_INVALID_ID, {});
        ids.push_back(hash.c_str());
    }
    std::exception_ptr error;
    const auto status = mm_movie_package_apply(document, ids.data(), ids.size(), &error);
    CheckActivation(status, error);
    if (status == MM_MOVIE_PACKAGE_UNCHANGED)
        return;
    movie->SetDirty();
    if (auto studio = vpapp->Pstdio())
        studio->ReleaseBrcn();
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
bool Resolve(PString longName, PString shortName, PFilename path)
{
    auto title = V::Fold(StudioPacks::UTF8(longName));
    auto folder = V::Fold(StudioPacks::UTF8(shortName));
    if (title != "virtual3dmm" && folder != "v3dmm")
        return false;
    if (!mm_movie_package_active_count(packageState.get()))
        return false;
    return FilenameOf(store->Root(), path, kftgDir);
}
bool Archive(LegacyLong sid, FileType type, LegacyLong index, PFilename path)
{
    std::string source;
    if (sid == 6)
        source = "v3dmm";
    else
        for (const auto &product : StudioPacks::Products().entries)
            if (std::string(product.sourceId.begin(), product.sourceId.end()) == std::to_string(sid))
                source = MM::Content::SourceKey(std::string(product.title.begin(), product.title.end()));
    auto &vfs = StudioPacks::Filesystem();
    if (source.empty() || !vfs.Mounted(source))
        return false;
    if (index < 0)
        return true;
    const auto files = vfs.Files(source, type == kftgContent ? ".3cn" : ".3th");
    return std::size_t(index) < files.size() && FilenameOf(files[index], path);
}
} // namespace StudioV3dmm
