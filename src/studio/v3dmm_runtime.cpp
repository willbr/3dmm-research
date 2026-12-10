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
void ValidatePackagePath(const fs::path &path)
{
    MMNativeFilename storage;
    const auto name = mm_native_filename_view(&storage);
    mm_filename_owned_init(&name, nullptr);
    if (!StudioPacks::SetFilename(&name, path.u8string()))
        throw std::runtime_error("VXP content path cannot be represented by the movie engine");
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
        static_cast<PackageFileAccess *>(context)->error = std::current_exception();
        return -1;
    }
}
void CheckActivation(MMMoviePackageResult status, const PackageFileAccess &files, int mountError)
{
    files.CheckMount(mountError);
    if (status == MM_MOVIE_PACKAGE_MEMORY)
        throw std::bad_alloc();
    if (status == MM_MOVIE_PACKAGE_INVALID_ID)
        throw std::runtime_error("An applied package is missing or selected more than once.");
    if (status == MM_MOVIE_PACKAGE_RESOLVE_FAILED)
        throw std::runtime_error("Cannot resolve an applied VXP package.");
    if (status == MM_MOVIE_PACKAGE_MOUNT_FAILED)
        throw std::runtime_error("Cannot activate the movie's portable packages");
}
bool LibraryAvailable(MMVmmLibrary library)
{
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

V::DependencyList StockLibraries()
{
    auto libraries = V::CreateDependencies();
    std::exception_ptr error;
    const auto available = [](void *context, MMVmmLibrary library) noexcept -> int {
        try { return LibraryAvailable(library); }
        catch (...)
        {
            *static_cast<std::exception_ptr *>(context) = std::current_exception();
            return -1;
        }
    };
    const auto status = mm_vmm_append_available_stock(libraries.get(), available, &error);
    if (error) std::rethrow_exception(error);
    if (status != MM_VMM_DEPENDENCIES_OK) throw std::bad_alloc();
    return libraries;
}

int WithPackageSaveFiles(void *, void *working, void *output, MMMoviePackageWrite *write, void *context)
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
    PackageFileAccess::Services(true), ResolvePackageId, ReleaseMovieInstallation,
    [](void *work) { mm_vmm_work_close(static_cast<MMVmmWork *>(work)); }, WithPackageSaveFiles,
    [] {
        if (vptagm)
            vptagm->InvalidateSource(6);
    }};

MMMoviePackageDocument *PackageDocument(PMovie movie)
{
    return movie ? static_cast<MMMoviePackageDocument *>(movie->ContainerDocument(mm_movie_package_container_services()))
                 : nullptr;
}

struct StudioMovieAdmission
{
    void *working;
    MovieSelection selection{nullptr, mm_movie_package_selection_close};
    V::DependencyList libraries{nullptr, mm_vmm_dependency_list_close};
    std::string directory;
    std::exception_ptr error;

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
            host.libraries = StockLibraries();
            if (!host.working)
                throw std::runtime_error("VMM working path is unavailable");
            host.selection = ResolveMoviePackages(*authored,
                [](const char *name) { return LibraryAvailable(mm_vmm_library_id(name)); },
                [] { return store.get(); }, host.libraries.get());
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
        StudioMovieAdmission host{working, {nullptr, mm_movie_package_selection_close},
            {nullptr, mm_vmm_dependency_list_close}, {}, {}};
        const MMVmmAdmissionServices services{&host, "", MM_VMM_WRITABLE_CATALOG,
            StudioMovieAdmission::WorkspaceParent, StudioMovieAdmission::Packages};
        MMVmmMovieAdmission admitted{};
        const auto admission = mm_vmm_admit_movie(source.c_str(), original && *bundled, nullptr, &services, &admitted);
        V::WorkingFiles workingFiles(admitted.work, mm_vmm_work_close);
        const V::DependencyList authored(admitted.dependencies, mm_vmm_dependency_list_close);
        if (host.error) std::rethrow_exception(host.error);
        if (admission == MM_VMM_NO_MEMORY) throw std::bad_alloc();
        if (admission != MM_VMM_OK && admission != MM_VMM_NOT_BUNDLE)
            throw std::runtime_error(mm_vmm_error(admission));
        const bool isBundled = admission == MM_VMM_OK;
        if (isBundled)
        {
            String path;
            if (!StudioPacks::SetText(&path, admitted.movie) ||
                !mm_native_filename_build(static_cast<MMFilenameValue *>(working), path.Psz(), MM_FILENAME_NIL))
                throw std::runtime_error("VMM working path cannot be represented by the movie engine");
        }
        else
        {
            host.selection = DefaultMoviePackages(store.get());
            host.libraries = StockLibraries();
        }
        PackageFileAccess files{ValidatePackagePath, {}};
        int mountError = MM_VFS_OK;
        const auto status = mm_movie_package_open(packageState.get(), workingFiles.get(), isBundled,
            host.selection.get(), host.libraries.get(), &files, result, &mountError);
        CheckActivation(status, files, mountError);
        workingFiles.release();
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
    auto selection = DefaultMoviePackages(store.get());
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
            CheckActivation(MM_MOVIE_PACKAGE_INVALID_ID, {}, MM_VFS_OK);
        ids.push_back(hash.c_str());
    }
    PackageFileAccess files{ValidatePackagePath, {}};
    int mountError = MM_VFS_OK;
    const auto status = mm_movie_package_apply(document, ids.data(), ids.size(), &files, &mountError);
    CheckActivation(status, files, mountError);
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
bool SourceRoot(const MMFilenameValue *path)
{
    if (!mm_movie_package_active_count(packageState.get()))
        return false;
    return StudioPacks::SetFilename(path, store->Root().u8string(), kftgDir);
}
bool Archive(LegacyLong sid, FileType type, LegacyLong index, const MMFilenameValue *path)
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
    return std::size_t(index) < files.size() && StudioPacks::SetFilename(path, files[index].u8string());
}
} // namespace StudioV3dmm
