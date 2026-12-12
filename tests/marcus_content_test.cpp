#include "content.h"
#include "movie_input.h"
#include "movie_open.h"
#include "studio_packs.h"
#include "studio_vxp_store.h"
#include "studio_settings_reader.h"
#include "mm/movie_content_resolver.h"
#include "mm/stock_content.h"
#include "mm/vmm_dependencies.h"
#include <SDL3/SDL.h>
#include <miniz.h>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string_view>
#include "soc_core.h"
#undef size
ASSERTNAME
namespace fs = std::filesystem;
namespace V = MM::V3dmm;
void WarnProc(schar *file, LegacyLong line, schar *message)
{
    std::fprintf(stderr, "%s:%d %s\n", file, int(line), message);
}
bool FAssertProc(schar *file, LegacyLong line, schar *message, void *, LegacyLong)
{
    WarnProc(file, line, message);
    std::exit(2);
}
void Check(bool value)
{
    if (!value)
        throw std::runtime_error("Marcus content test failed");
}
[[noreturn]] void ThrowContentDiagnostic(char *diagnostic)
{
    const std::unique_ptr<char, decltype(&std::free)> owned(diagnostic, std::free);
    if (!owned)
        throw std::bad_alloc();
    throw std::runtime_error(owned.get());
}
using ContentRef = std::unique_ptr<MarcusContent, decltype(&marcus_content_close)>;
ContentRef OpenContent(const MarcusFileLease *file, const fs::path &directory)
{
    const auto base = directory.u8string();
    char *diagnostic;
    auto *content = marcus_content_open(file, base.c_str(), &diagnostic);
    if (!content)
        ThrowContentDiagnostic(diagnostic);
    return {content, marcus_content_close};
}
ContentRef OpenContent(const fs::path &movie, const fs::path &directory = {})
{
    const auto file = MarcusFileFromPath(movie);
    return OpenContent(file.get(), directory);
}
void PrepareSource(MarcusContent *content, std::string_view name)
{
    char *diagnostic;
    if (!marcus_content_prepare_source(content, name.data(), name.size(), &diagnostic))
        ThrowContentDiagnostic(diagnostic);
}
std::size_t CountMounts(const MarcusContent *content, const char *source, const char *extension = nullptr)
{
    const auto *vfs = marcus_content_vfs(content);
    std::size_t count = 0, cursor = 0;
    MMVfsMount mount;
    while (extension ? mm_vfs_next_extension(vfs, source, extension, &cursor, &mount)
                     : mm_vfs_next(vfs, source, &cursor, &mount))
        ++count;
    return count;
}
fs::path ResolveContent(const MarcusContent *content, const char *source, const char *name)
{
    const auto *path = mm_vfs_resolve(marcus_content_vfs(content), source, name);
    Check(path != nullptr);
    return fs::u8path(path);
}
V::Dependency DependencyAt(const MMVmmDependencyList &dependencies, std::size_t slot)
{
    const auto *row = mm_vmm_dependency_list_at(&dependencies, slot);
    Check(row != nullptr);
    return {std::string(row->name, row->name_length), V::DependencyArchive(*row)};
}

std::string Read(const fs::path &path)
{
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
void Write(const fs::path &path, const std::string &bytes)
{
    std::ofstream file(path, std::ios::binary);
    file.write(bytes.data(), bytes.size());
    Check(bool(file));
}
void Environment(const char *name, const std::string &value)
{
#ifdef _WIN32
    Check(_putenv_s(name, value.c_str()) == 0);
#else
    Check(setenv(name, value.c_str(), 1) == 0);
#endif
    Check(std::getenv(name) && value == std::getenv(name));
}
void Fixture(const fs::path &path, byte value)
{
    auto absolute = path.string();
    String text;
    text.SetSzs(absolute.data());
    Filename filename;
    Check(filename.FBuildFromPath(&text));
    auto file = ChunkyFile::PcflCreate(&filename, fcflWriteEnable);
    Check(file && file->FPutPv(&value, 1, 'TEST', value) && file->FSave(kctgSoc));
    ReleasePpo(&file);
}
void Package(const fs::path &path, const std::string &shortName, const fs::path &content,
             const std::string &displayName = "Stage", const char *sharedName = "shared.3cn")
{
    mz_zip_archive zip{};
    Check(mz_zip_writer_init_heap(&zip, 0, 0) != 0);
    const auto cfg = "Name=" + displayName + "\nAuthor=3DMMForever\nType=Portable\n";
    Check(mz_zip_writer_add_mem(&zip, (shortName + ".cfg").c_str(), cfg.data(), cfg.size(), 0) != 0);
    const auto data = Read(content);
    for (auto ext : {".3cn", ".3th"})
        Check(mz_zip_writer_add_mem(&zip, (shortName + ext).c_str(), data.data(), data.size(), 0) != 0);
    Check(mz_zip_writer_add_mem(&zip, sharedName, data.data(), data.size(), 0) != 0);
    void *bytes = nullptr;
    std::size_t length = 0;
    Check(mz_zip_writer_finalize_heap_archive(&zip, &bytes, &length) != 0);
    Write(path, std::string(static_cast<char *>(bytes), length));
    mz_free(bytes);
    mz_zip_writer_end(&zip);
}
void Open(const fs::path &movie, const fs::path &first, const fs::path &second, const std::string &shared,
          const fs::path &installed = {})
{
    const auto before = Read(movie);
    fs::path extracted, package;
    MarcusFileRef worker(nullptr, marcus_file_lease_release);
    {
        auto content = OpenContent(movie);
        Check(marcus_content_is_bundled(content.get()) && marcus_content_selected(content.get()) != marcus_content_archive(content.get()));
        Check(fs::u8path(marcus_file_lease_path(marcus_content_selected(content.get()))) == movie);
        PrepareSource(content.get(), "N3DMM Expansion");
        PrepareSource(content.get(), "Virtual3DMM");
        const auto &dependencies = *marcus_content_dependencies(content.get());
        Check(mm_vmm_dependency_list_has_embedded(&dependencies));
        const auto original = V::ReadBundle(movie);
        Check(mm_vmm_dependency_list_count(&dependencies) == original.DependencyCount());
        for (std::size_t i = 0; i < original.DependencyCount(); ++i)
        {
            const auto dependency = DependencyAt(dependencies, i);
            const auto expected = original.DependencyAt(i);
            Check(dependency.name == expected.name && dependency.archive.file == movie &&
                dependency.archive.offset == expected.archive.offset &&
                dependency.archive.length == expected.archive.length);
        }
        extracted = fs::u8path(marcus_file_lease_path(marcus_content_archive(content.get())));
        const auto copied = extracted.parent_path() / "comparison.vmm";
        V::WriteBundle(V::WholeFile(extracted), dependencies, copied);
        Check(Read(copied) == before && fs::remove(copied));
        Check(Read(extracted) == "CHN2fixture");
        Check(CountMounts(content.get(), "v3dmm", ".3cn") == 3);
        Check(Read(ResolveContent(content.get(), "v3dmm", "pkabj_stage.3cn")) == Read(first));
        package = ResolveContent(content.get(), "v3dmm", "Stage.3cn");
        Check(Read(package) == Read(second));
        Check(Read(ResolveContent(content.get(), "v3dmm", "shared.3cn")) == shared);
        if (!installed.empty())
            Check(ResolveContent(content.get(), "v3dmm", "pkabj_stage.3cn") == installed);
        // An edited inner movie still resolves its original VMM's embedded
        // packages, without substituting the unedited inner movie on reload.
        const auto edited = movie.parent_path() / "edited.3mm";
        Write(edited, "CHN2edited");
        const auto editedName = edited.u8string(), originName = movie.u8string();
        const MarcusMoviePaths editedPaths{editedName.c_str(), originName.c_str(), nullptr};
        const MarcusFileRef selected(marcus_file_lease_take_input(nullptr, &editedPaths, nullptr, nullptr),
                                     marcus_file_lease_release);
        Check(bool(selected));
        auto working = OpenContent(selected.get(), {});
        const auto workingPath = fs::u8path(marcus_file_lease_path(marcus_content_archive(working.get())));
        Check(marcus_content_is_bundled(working.get()) && workingPath == edited && Read(workingPath) == "CHN2edited");
        Check(Read(ResolveContent(working.get(), "v3dmm", "pkabj_stage.3cn")) == Read(first));
        Check(Read(ResolveContent(working.get(), "v3dmm", "Stage.3cn")) == Read(second));
        worker.reset(static_cast<MarcusFileLease *>(marcus_file_lease_pin(marcus_content_archive(content.get()))));
    }
    Check(Read(extracted) == "CHN2fixture" && Read(package) == Read(second));
    worker.reset();
    Check(!fs::exists(extracted.parent_path()) && Read(movie) == before);
}

void RejectBundleMount(const fs::path &movie)
{
    struct Host
    {
        std::string workspace;
        bool movieStaged = false;
        bool reject = true;
    } host;
    const MarcusMovieInputServices services{&host,
        [](void *p, const MMVmmDependencyList *, MMVmmWork *work) noexcept -> MMVmmResult {
            auto &state = *static_cast<Host *>(p);
            try
            {
                state.workspace = mm_vmm_work_directory(work);
                state.movieStaged = fs::is_regular_file(fs::u8path(state.workspace) / "movie.3mm");
            }
            catch (...) {}
            return state.reject ? MM_VMM_READ_FAILED : MM_VMM_OK;
        }};
    struct Input : MarcusMovieOpenInput
    {
        Input() : MarcusMovieOpenInput{} {}
        ~Input() { marcus_movie_open_input_close(this); }
    } previous;
    Check(marcus_movie_open_input(&previous, nullptr, nullptr) == MM_VMM_OK);
    const auto *dependencies = previous.dependencies;
    const auto path = movie.u8string();
    MarcusFileRef selected(marcus_file_lease_create_path(nullptr, nullptr, path.c_str()), marcus_file_lease_release);
    Check(bool(selected));
    Check(marcus_movie_open_input(&previous, selected.get(), &services) == MM_VMM_READ_FAILED);
    Check(!previous.selected && !previous.archive && previous.dependencies == dependencies);
    Check(host.movieStaged && !host.workspace.empty() && !fs::exists(fs::u8path(host.workspace)));

    host.reject = false;
    Check(marcus_movie_open_input(&previous, selected.get(), &services) == MM_VMM_OK && previous.bundled);
    const auto extracted = fs::u8path(marcus_file_lease_path(previous.archive));
    MarcusFileRef worker(static_cast<MarcusFileLease *>(marcus_file_lease_pin(previous.archive)),
                         marcus_file_lease_release);
    Check(fs::exists(extracted) && marcus_movie_open_input(&previous, nullptr, nullptr) == MM_VMM_OK);
    Check(!previous.bundled && !previous.selected && !previous.archive &&
          mm_vmm_dependency_list_count(previous.dependencies) == 1 && fs::exists(extracted));
    worker.reset();
    Check(!fs::exists(extracted.parent_path()) && fs::exists(movie));
}

void DeferredDependencies()
{
    struct Defaults
    {
        int released = 0;
        bool mount = false;
    } defaults;
    int loaded = 0;
    std::unique_ptr<MMVmmDependencyList, decltype(&mm_vmm_dependency_list_close)> list(
        mm_vmm_dependency_list_create([](void *archive) { ++*static_cast<int *>(archive); }),
        mm_vmm_dependency_list_close);
    Check(list && mm_vmm_dependency_list_add_library(list.get(), "3dmm"));
    const auto load = [](void *context, MMVmmDependencyList *rows) -> int {
        auto &defaults = *static_cast<Defaults *>(context);
        const MMVmmRetainedDependency archive{"Default", 7, {0, 0}, {42, 0}, &defaults.released};
        return mm_vmm_dependency_list_append(rows, &archive) && defaults.mount;
    };
    Check(!mm_movie_content_prepare_source("Virtual3DMM", 11, 0, &loaded, list.get(), load, &defaults));
    Check(!loaded && defaults.released == 1 && mm_vmm_dependency_list_count(list.get()) == 1 &&
          !mm_vmm_dependency_list_has_embedded(list.get()));
    defaults.mount = true;
    Check(mm_movie_content_prepare_source("Virtual3DMM", 11, 0, &loaded, list.get(), load, &defaults));
    Check(loaded && defaults.released == 1 && mm_vmm_dependency_list_count(list.get()) == 2 &&
          mm_vmm_dependency_list_has_embedded(list.get()));
    list.reset();
    Check(defaults.released == 2);
}

void RejectDefaultMount(const fs::path &root)
{
    const auto packs = root / "collision-packs";
    const auto first = root / "first.vxp", second = root / "collision.vxp";
    Package(second, "Collision", root / "second.3cn", "Case collision", "Shared.3cn");
    Environment("THREEDMM_PACK_DIR", packs.u8string());
    StudioV3dmm::Store store(packs / "v3dmm");
    store.Install(V::WholeFile(first));
    store.Install(V::WholeFile(second));
    const auto prior = root / "first.3cn";
    auto content = OpenContent(root / "movie.3mm");
    PrepareSource(content.get(), "Nickelodeon");
    const auto priorPath = prior.u8string();
    const MMVfsMount priorMount{"prior.3cn", priorPath.c_str()};
    Check(mm_vfs_mount(marcus_content_vfs(content.get()), "v3dmm", &priorMount, 1, 0) == MM_VFS_OK);
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        std::string error;
        try { PrepareSource(content.get(), "Virtual3DMM"); }
        catch (const std::exception &failure) { error = failure.what(); }
        Check(error == "Content mounts have ambiguous filename casing in v3dmm");
        Check(CountMounts(content.get(), "v3dmm") == 1 && ResolveContent(content.get(), "v3dmm", "prior.3cn") == prior);
        const auto &dependencies = *marcus_content_dependencies(content.get());
        Check(mm_vmm_dependency_list_count(&dependencies) == 2 && DependencyAt(dependencies, 0).name == "3dmm" &&
              DependencyAt(dependencies, 1).name == "Nickelodeon");
    }
}
void StockMounts(const fs::path &root, const fs::path &privateSettings)
{
    const auto &nick = *mm_stock_expansion_definition(MM_STOCK_NICK);
    const auto disc = root / fs::u8path(u8"disc-\u6f22");
    const auto base = disc / "3D Movie Maker";
    const auto marker = base / ".marcus-media", retail = base / "retail.3cn";
    const auto shortName = base / nick.source_folder, title = base / nick.source_title, sibling = disc / nick.source_title;
    for (const auto &directory : {shortName, title, sibling})
        fs::create_directories(directory);
    for (const auto &directory : {title, sibling})
        fs::copy_file(root / "first.3cn", directory / "stock.3cn");
    fs::copy_file(root / "first.3cn", retail);
    fs::create_directory(marker);
    {
        const auto relative = base.lexically_relative(fs::current_path());
        auto content = OpenContent(root / "movie.3mm", relative.empty() ? base : relative);
        // The empty short-name directory wins at its root, then the sibling
        // supplies the pack. The title inside the first root is skipped.
        Check(fs::equivalent(ResolveContent(content.get(), nick.source_folder, "stock.3cn"), sibling / "stock.3cn"));
    }
    fs::copy_file(root / "second.3cn", shortName / "stock.3cn");
    fs::copy_file(root / "first.3cn", shortName / "cover.3TH");
    Write(shortName / ".3cn", "not a mounted content leaf");
    fs::create_directory(shortName / "nested.3cn");
    Write(shortName / "readme.txt", "ignored");
    {
        auto content = OpenContent(root / "movie.3mm", base);
        Check(fs::equivalent(ResolveContent(content.get(), "3dmovie", "retail.3cn"), retail));
        Check(fs::equivalent(ResolveContent(content.get(), nick.source_folder, "stock.3cn"), shortName / "stock.3cn"));
        Check(fs::equivalent(ResolveContent(content.get(), nick.source_folder, "cover.3th"), shortName / "cover.3TH"));
        Check(CountMounts(content.get(), nick.source_folder) == 2);
    }
    const std::string malformed = "[User]\nExpansionPacks=\"{}\"\n";
    if (!privateSettings.empty())
    {
        fs::create_directories(privateSettings.parent_path());
        const std::string disabled =
            "[User]\nExpansionPacks=\"{\\\"nickelodeon\\\":{\\\"enabled\\\":false,"
            "\\\"remove\\\":false,\\\"source\\\":3,\\\"generation\\\":\\\"\\\"}}\"\n"
            "[user.types]\nExpansionPacks=string\n";
        Write(privateSettings, disabled);
        {
            auto content = OpenContent(root / "movie.3mm", base);
            Check(!mm_vfs_mounted(marcus_content_vfs(content.get()), nick.source_folder));
        }
        Check(Read(privateSettings) == disabled);

        const auto packFiles = root / "managed-source";
        fs::create_directory(packFiles);
        for (std::size_t i = 0; i < nick.archive_count; ++i)
            fs::copy_file(root / "first.3cn", packFiles / nick.archives[i]);
        StudioPacks::Store store(root / "packs");
        auto stage = store.StageFolder(StudioPacks::Id::Nickelodeon, packFiles);
        const std::string generation = stage.Generation();
        store.Publish(stage);
        const auto installed = store.Inspect(StudioPacks::Id::Nickelodeon, {generation});
        Check(installed.valid);
        const auto managedSettings =
            "[User]\nExpansionPacks=\"{\\\"nickelodeon\\\":{\\\"enabled\\\":true,"
            "\\\"remove\\\":false,\\\"source\\\":3,\\\"generation\\\":\\\"" + generation +
            "\\\"}}\"\n[user.types]\nExpansionPacks=string\n";
        Write(privateSettings, managedSettings);
        // Managed inspection uses the lexical root even if an intermediate component is absent.
        Environment("THREEDMM_PACK_DIR", (root / "absent" / ".." / "packs").u8string());
        {
            auto content = OpenContent(root / "movie.3mm", base);
            Check(fs::equivalent(ResolveContent(content.get(), nick.source_folder, nick.archives[0]),
                                 fs::u8path(installed.path) / nick.archives[0]));
            Check(CountMounts(content.get(), nick.source_folder) == nick.archive_count);
        }
        Environment("THREEDMM_PACK_DIR", (root / "packs").u8string());
        Check(fs::remove(fs::u8path(installed.path) / nick.archives[0]));
        {
            auto content = OpenContent(root / "movie.3mm", base);
            Check(!mm_vfs_mounted(marcus_content_vfs(content.get()), nick.source_folder));
        }
        Check(Read(privateSettings) == managedSettings);

        const std::string missingField =
            "[User]\nExpansionPacks=\"{\\\"nickelodeon\\\":{}}\"\n[user.types]\nExpansionPacks=string\n";
        Write(privateSettings, missingField);
        bool missingGeneration = false;
        try { auto content = OpenContent(root / "movie.3mm", base); }
        catch (const std::exception &error)
        { missingGeneration = std::string(error.what()) == "[json.exception.out_of_range.403] key 'generation' not found"; }
        Check(missingGeneration && Read(privateSettings) == missingField);

        Write(privateSettings, malformed);
        bool rejected = false;
        try { auto content = OpenContent(root / "movie.3mm", base); }
        catch (const std::exception &error)
        { rejected = std::string(error.what()) == "Cannot read Studio's expansion preferences"; }
        Check(rejected && Read(privateSettings) == malformed);
    }
    Check(fs::remove(marker));
    Write(marker, "");
    {
        auto content = OpenContent(root / "movie.3mm", base);
        Check(fs::equivalent(ResolveContent(content.get(), nick.source_folder, "stock.3cn"), sibling / "stock.3cn"));
    }
    if (!privateSettings.empty())
    {
        Check(Read(privateSettings) == malformed);
        Check(!fs::exists(privateSettings.string() + ".lock"));
        Check(fs::remove(privateSettings));
        Check(fs::remove(privateSettings.parent_path()));
    }
}
void Tests(const fs::path &root)
{
    DeferredDependencies();
    const auto temporary = root / "temporary";
    fs::create_directory(temporary);
#ifdef _WIN32
    Environment("TMP", temporary.u8string());
    Environment("TEMP", temporary.u8string());
#else
    Environment("TMPDIR", temporary.u8string());
#endif
    Check(fs::equivalent(fs::temp_directory_path(), temporary));
    const auto run = "c89-" + std::to_string(SDL_GetPerformanceCounter());
    Environment("KAUAI_TEST_SETTINGS_RUN", run);
    const auto settings = fs::u8path(studio_settings_ini_path());
    const bool settingsExisted = fs::exists(settings);
    const auto settingsBefore = Read(settings);
    fs::path privateSettings;
#if defined(DEBUG) || defined(STUDIO_TEST_TOOLS)
    Check(!settingsExisted && settings.parent_path().filename() == run);
    privateSettings = settings;
#endif
    Write(root / "movie.3mm", "CHN2fixture");
    Fixture(root / "first.3cn", 1);
    Fixture(root / "second.3cn", 2);
    Package(root / "first.vxp", "pkabj_stage", root / "first.3cn");
    Package(root / "second.vxp", "Stage", root / "second.3cn", "sTaGe");
    const auto first = V::WholeFile(root / "first.vxp"), second = V::WholeFile(root / "second.vxp");
    const auto firstBytes = Read(first.file), secondBytes = Read(second.file);
    V::WriteBundle(V::WholeFile(root / "movie.3mm"), {{"Stage", first}, {"sTaGe", second}}, root / "movie.vmm");
    Environment("THREEDMM_PACK_DIR", "relative/packs");
    bool rejectedRelativeRoot = false;
    try { auto content = OpenContent(root / "movie.3mm"); }
    catch (const std::exception &error)
    { rejectedRelativeRoot = std::string(error.what()) == "THREEDMM_PACK_DIR must be absolute"; }
    Check(rejectedRelativeRoot);
    Environment("THREEDMM_PACK_DIR", (root / "packs").u8string());
    StockMounts(root, privateSettings);
    {
        auto content = OpenContent(root / "movie.3mm");
        PrepareSource(content.get(), "N3DMM EXPANSION/N3DMMExp");
        PrepareSource(content.get(), "Nickelodeon");
        PrepareSource(content.get(), "Doraemon Character Kit");
        PrepareSource(content.get(), "Expansions");
        const auto &dependencies = *marcus_content_dependencies(content.get());
        const char *expected[] = {"3dmm", "Nickelodeon", "Doraemon", "3DMM Expansion Pack"};
        Check(mm_vmm_dependency_list_count(&dependencies) == std::size(expected));
        for (std::size_t i = 0; i < std::size(expected); ++i)
        {
            const auto dependency = DependencyAt(dependencies, i);
            Check(dependency.name == expected[i] && dependency.archive.length == 0);
        }
    }
    Open(root / "movie.vmm", root / "first.3cn", root / "second.3cn", Read(root / "first.3cn"));
    Check(!fs::exists(root / "packs/v3dmm/catalog.json"));
    {
        const auto badPackage = root / "broken.vxp";
        const auto badBundle = root / "broken.vmm";
        const auto neighbor = temporary / "neighbor.3cn";
        const auto content = Read(root / "second.3cn");
        Package(badPackage, "broken", root / "second.3cn", "Broken");
        auto bytes = Read(badPackage);
        const auto offset = bytes.find(content);
        Check(!content.empty() && offset != std::string::npos);
        bytes[offset] ^= 1;
        Write(badPackage, bytes);
        V::WriteBundle(V::WholeFile(root / "movie.3mm"), {{"Stage", first}, {"Broken", V::WholeFile(badPackage)}}, badBundle);
        const auto bundleBytes = Read(badBundle);
        const auto noWorkingDirectory = [&] {
            return std::none_of(fs::directory_iterator(temporary), fs::directory_iterator{}, [](const auto &entry) {
                return entry.path().filename().u8string().rfind("marcus-content-", 0) == 0;
            });
        };
        Check(noWorkingDirectory());
        Write(neighbor, "neighbor");
        bool failed = false;
        try { auto invalid = OpenContent(badBundle); }
        catch (const std::exception &error)
        { failed = std::string(error.what()).find("extract") != std::string::npos; }
        Check(failed && Read(badBundle) == bundleBytes && Read(neighbor) == "neighbor");
        Check(fs::remove(neighbor) && noWorkingDirectory());
    }
    {
        const auto packages = root / "retry-defaults";
        const auto directory = packages / "v3dmm";
        const auto legacy = directory / "catalog.json";
        fs::create_directories(directory);
        Write(legacy, "invalid JSON");
        Environment("THREEDMM_PACK_DIR", packages.u8string());
        auto content = OpenContent(root / "movie.3mm");
        PrepareSource(content.get(), "Nickelodeon");
        Check(!fs::exists(directory / "catalog.sqlite3"));
        bool failed = false;
        try { PrepareSource(content.get(), "Virtual3DMM"); }
        catch (const std::exception &error)
        { failed = std::string(error.what()) == "Invalid legacy VXP catalog entries"; }
        Check(failed && !mm_vfs_mounted(marcus_content_vfs(content.get()), "v3dmm") && mm_vmm_dependency_list_count(marcus_content_dependencies(content.get())) == 2);
        Write(legacy, "[]");
        StudioV3dmm::Store repaired(directory);
        const auto package = repaired.Install(first);
        PrepareSource(content.get(), "Virtual3DMM");
        PrepareSource(content.get(), "Localized title/v3dmm");
        Check(mm_vmm_dependency_list_count(marcus_content_dependencies(content.get())) == 3 &&
              DependencyAt(*marcus_content_dependencies(content.get()), 1).name == "Nickelodeon" &&
              DependencyAt(*marcus_content_dependencies(content.get()), 2).name == package.name);
        Check(ResolveContent(content.get(), "v3dmm", "pkabj_stage.3cn") == package.MemberPath("pkabj_stage.3cn"));
        Environment("THREEDMM_PACK_DIR", (root / "packs").u8string());
    }
    // An installed same-name package may satisfy its own shortname, never
    // swallow the other embedded package. No new imports/catalog edits occur.
    StudioV3dmm::Store store(root / "packs/v3dmm");
    const auto installed = store.Install(first);
    Package(root / "unused.vxp", "unused", root / "second.3cn", "Unused");
    const auto unused = store.Install(V::WholeFile(root / "unused.vxp"));
    fs::remove(unused.archive); // An unrelated installed package must not block this VMM.
    {
        auto content = OpenContent(root / "movie.3mm");
        Check(!mm_vfs_mounted(marcus_content_vfs(content.get()), "v3dmm") && mm_vmm_dependency_list_count(marcus_content_dependencies(content.get())) == 1);
        bool failed = false;
        try { PrepareSource(content.get(), "Portable content/Virtual3DMM"); }
        catch (const std::exception &) { failed = true; }
        Check(failed && !mm_vfs_mounted(marcus_content_vfs(content.get()), "v3dmm") && mm_vmm_dependency_list_count(marcus_content_dependencies(content.get())) == 1);
        fs::copy_file(root / "unused.vxp", unused.archive);
        PrepareSource(content.get(), "Virtual3DMM");
        PrepareSource(content.get(), "Localized title/v3dmm");
        const auto &dependencies = *marcus_content_dependencies(content.get());
        Check(mm_vmm_dependency_list_count(&dependencies) == 3 && DependencyAt(dependencies, 0).name == "3dmm");
        const auto firstDependency = DependencyAt(dependencies, 1), secondDependency = DependencyAt(dependencies, 2);
        Check(firstDependency.name == installed.name && secondDependency.name == unused.name &&
            firstDependency.archive.length && secondDependency.archive.length);
        Check(Read(ResolveContent(content.get(), "v3dmm", "shared.3cn")) == Read(root / "first.3cn"));
        Check(Read(ResolveContent(content.get(), "v3dmm", "unused.3cn")) == Read(root / "second.3cn"));
    }
    fs::remove(unused.archive);
    store.SetEnabled(unused.hash, false);
    {
        auto content = OpenContent(root / "movie.3mm");
        PrepareSource(content.get(), "Virtual3DMM");
        const auto &dependencies = *marcus_content_dependencies(content.get());
        Check(mm_vmm_dependency_list_count(&dependencies) == 2 && DependencyAt(dependencies, 1).name == installed.name);
        Check(CountMounts(content.get(), "v3dmm", ".3cn") == 2);
    }
    store.SetEnabled(unused.hash, true);
    const auto catalog = Read(root / "packs/v3dmm/catalog.sqlite3");
    const auto archived = Read(installed.archive);
    Open(root / "movie.vmm", root / "first.3cn", root / "second.3cn", Read(root / "first.3cn"),
         installed.MemberPath("pkabj_stage.3cn"));
    V::WriteBundle(V::WholeFile(root / "movie.3mm"), {{"sTaGe", second}, {"Stage", first}}, root / "reverse.vmm");
    Open(root / "reverse.vmm", root / "first.3cn", root / "second.3cn", Read(root / "second.3cn"));
    RejectBundleMount(root / "movie.vmm");
    Check(Read(root / "packs/v3dmm/catalog.sqlite3") == catalog && Read(installed.archive) == archived);
    Check(fs::exists(installed.MemberPath("pkabj_stage.3cn")));
    Check(Read(root / "first.vxp") == Read(installed.archive));
    // A repeated declaration must still validate its embedded CFG before it
    // can reuse installed content with the same shortname.
    Package(root / "mismatch.vxp", "pkabj_stage", root / "second.3cn", "Wrong name");
    V::WriteBundle(V::WholeFile(root / "movie.3mm"), {{"Stage", first}, {"Stage", V::WholeFile(root / "mismatch.vxp")}},
                   root / "mismatch.vmm");
    bool rejected = false;
    try
    {
        auto invalid = OpenContent(root / "mismatch.vmm");
    }
    catch (const std::exception &error)
    {
        rejected = std::string(error.what()) == "Embedded VXP name does not match its VMM dependency";
    }
    Check(rejected && Read(root / "packs/v3dmm/catalog.sqlite3") == catalog);
    Check(Read(first.file) == firstBytes && Read(second.file) == secondBytes);
    RejectDefaultMount(root);
    Check(fs::exists(settings) == settingsExisted && Read(settings) == settingsBefore);
}
int main(int argc, char **argv)
{
    try
    {
        const auto parent = fs::absolute(argc > 1 ? argv[1] : "tmp/marcus-content");
        const auto root =
            parent / ("run-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(root);
        Tests(root);
        std::cout << "Marcus content: repeated names, installed shortnames, mount order, failed extraction cleanup "
                     "and read-only inputs passed.\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
