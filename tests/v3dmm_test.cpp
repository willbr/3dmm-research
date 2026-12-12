// Licensed under the MIT License.
#include "mm/v3dmm.h"
#include "mm/native_movie_publish.h"
#include "mm/native_movie_save.h"
#include "mm/native_stage.h"
#include "mm/vmm_file.h"
#include "mm/vxp_installed.h"
#include "mm/vxp_mount.h"
#include "studio_vmm_content.h"
#include "mm/vxp_admission.h"
#include "studio_vxp_store.h"
#include <miniz.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winioctl.h>
#undef small
#endif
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
        throw std::runtime_error("V3DMM test failed");
}
template <class F> void Reject(F action, const std::string &expected = {})
{
    bool rejected = false;
    try
    {
        action();
    }
    catch (const std::exception &error)
    {
        rejected = true;
        Check(expected.empty() || expected == error.what());
    }
    Check(rejected);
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
void CopyTests(const fs::path &root)
{
    const auto source = root / "copy-source", output = root / "copy-target", blocked = root / "copy-directory";
    const auto data = std::string(65536, 'a') + std::string(65536, 'b') + "tail";
    Write(source, data);
    Write(output, "old output");
    Reject([&] { V::Copy({source, data.size() - 1, 2}, output); });
    Check(Read(output) == "old output");
    const V::Range selection{source, 13, data.size() - 15};
    V::Copy(selection, output);
    Check(Read(output) == data.substr(13, data.size() - 15));
    Reject([&] { V::Copy(selection, source); });
    Check(Read(source) == data);
    fs::create_directory(blocked);
    const auto entries = std::distance(fs::directory_iterator(root), fs::directory_iterator());
    Reject([&] { V::Copy(selection, blocked); });
    Check(fs::is_empty(blocked) && std::distance(fs::directory_iterator(root), fs::directory_iterator()) == entries);
}

void NativeMovieStageTests(const fs::path &root)
{
    const auto parent = root / "legacy-stage";
    const auto destination = parent / "movie.3mm";
    fs::create_directory(parent);
#ifdef UNICODE
    const auto units = destination.u16string();
    const std::basic_string<MMNativePathChar> input(units.begin(), units.end());
    const auto nativePath = [](const MMNativePathChar *path) {
        return fs::path(std::u16string(path, path + std::char_traits<MMNativePathChar>::length(path)));
    };
#else
    const auto input = destination.string();
    const auto nativePath = [](const MMNativePathChar *path) { return fs::path(path); };
#endif
    Check(mm_native_stage_parent_bytes("movie.3mm") == 0);
    Check(mm_native_stage_parent_bytes("/movie.3mm") == 1);
#ifdef _WIN32
    Check(mm_native_stage_parent_bytes("C:movie.3mm") == 2);
    Check(mm_native_stage_parent_bytes("C:\\movie.3mm") == 3);
#endif
    int status;
    MMNativePathChar output[256] = {'X', 0};
    Check(!mm_native_stage_open_movie(nullptr, input.c_str(), output, 2, &status) && status == MM_NATIVE_STAGE_FAILED &&
          output[0] == 'X' && output[1] == 0 && fs::is_empty(parent));
    auto stage = mm_native_stage_open_movie(nullptr, input.c_str(), output, 256, &status);
    Check(stage && status == MM_NATIVE_STAGE_OK);
    const auto candidate = fs::u8path(mm_native_stage_path(stage));
    Check(candidate == nativePath(output) && candidate.filename() == "m" && !fs::exists(candidate));
    Check(candidate.parent_path().parent_path() == parent && fs::is_directory(candidate.parent_path()));
    mm_native_stage_close(stage);
    Check(fs::is_empty(parent));

    MMNativePathChar temporary[256];
    Check(mm_native_temp_path(temporary, 256) != 0);
    stage = mm_native_stage_open_movie(nullptr, nullptr, output, 256, &status);
    Check(stage && status == MM_NATIVE_STAGE_OK);
    const auto workspace = nativePath(output).parent_path();
    Check(fs::equivalent(workspace.parent_path(), nativePath(temporary)));
    mm_native_stage_close(stage);
    Check(!fs::exists(workspace));
}

void FailedBundleOutputTests(const fs::path &root)
{
    unsigned calls = 0;
    const MMVmmReader reader{&calls, {70000, 0},
        [](void *context, MMWide offset, void *bytes, std::size_t count) -> int {
            ++*static_cast<unsigned *>(context);
            if (offset.high || offset.low)
                return 0;
            std::fill_n(static_cast<unsigned char *>(bytes), count, 'A');
            return 1;
        }};
    const auto output = root / "failed-native-output";
    Check(mm_vmm_copy_file(output.u8string().c_str(), &reader) == MM_VMM_READ_FAILED &&
          calls == 2 && !fs::exists(output));
    calls = 0;
    const MMVmmEntry library{"3dmm", 4, 0, {}};
    Check(mm_vmm_write_file(output.u8string().c_str(), &reader, &library, nullptr, 1) == MM_VMM_READ_FAILED &&
          calls == 2 && !fs::exists(output));
    calls = 0;
    Write(output, "existing candidate");
    Check(mm_vmm_write_file(output.u8string().c_str(), &reader, &library, nullptr, 1) == MM_VMM_CREATE_FAILED &&
          calls == 0 && Read(output) == "existing candidate");

    const auto parent = root / fs::u8path(u8"working-\u03a9");
    fs::create_directory(parent);
    const auto parentText = parent.u8string();
    MMVmmWork *failed = nullptr;
    const char untouched[] = "unchanged";
    const char *staged = untouched;
    Check(mm_vmm_work_prepare_movie(&failed, parentText.c_str(), "test-", &reader, &staged) == MM_VMM_READ_FAILED &&
          calls == 2 && !failed && staged == untouched && fs::is_empty(parent));

    auto first = V::CreateWorkingFiles(parent, "");
    const auto firstRoot = fs::directory_iterator(parent)->path();
    auto *firstOwner = first.get();
    calls = 0;
    Check(mm_vmm_work_prepare_movie(&firstOwner, nullptr, nullptr, &reader, &staged) == MM_VMM_READ_FAILED &&
          calls == 2 && firstOwner == first.get() && staged == untouched && fs::is_empty(firstRoot));
    const auto occupied = firstRoot / "movie.3mm";
    Write(occupied, "unowned movie");
    calls = 0;
    Check(mm_vmm_work_stage_movie(first.get(), &reader, &staged) == MM_VMM_CREATE_FAILED &&
          calls == 0 && staged == untouched && Read(occupied) == "unowned movie");

    V::WorkingFiles second(nullptr, mm_vmm_work_close);
    const auto movie = V::PrepareWorkingMovie(second, parent, "", V::WholeFile(output));
    Check(movie.parent_path() != firstRoot && Read(movie) == "existing candidate");
    first.reset();
    Check(Read(occupied) == "unowned movie" && Read(movie) == "existing candidate");
    Check(mm_vmm_work_stage_movie(second.get(), &reader, &staged) == MM_VMM_CREATE_FAILED &&
          staged == untouched && calls == 0);
    MMVmmResult status;
    const auto *stagedArchive = mm_vmm_work_reserve_file(second.get(), "backgrounds.vxp", &status);
    Check(stagedArchive && status == MM_VMM_OK);
    Write(fs::u8path(stagedArchive), "export artifact");
    Check(!mm_vmm_work_reserve_file(second.get(), "backgrounds.vxp", &status) && status == MM_VMM_CREATE_FAILED);
    Check(!mm_vmm_work_reserve_file(second.get(), "../backgrounds.vxp", &status) && status == MM_VMM_CREATE_FAILED);
    second.reset();
    Check(!fs::exists(movie.parent_path()) && Read(occupied) == "unowned movie");
}

void PrivateWorkspaceTest(const fs::path &root, MMVmmPackage &package, const std::string &movieBytes)
{
    const auto parent = root / fs::u8path(u8"private-package-\u03a9");
    fs::create_directory(parent);
    auto work = V::CreateWorkingFiles(parent, "package-test-");
    const auto directory = fs::u8path(mm_vmm_work_directory(work.get()));
    const auto staged = directory / "package-29";
    struct Reported
    {
        std::map<std::string, fs::path> paths;
        bool rejectSecond = true;
    } reported;
    const auto collect = [](void *p, const MMVxpMember *member, const char *path) noexcept -> int {
        auto &out = *static_cast<Reported *>(p);
        try { out.paths.emplace(member->name, fs::u8path(path)); }
        catch (...) { return 0; }
        return !out.rejectSecond || out.paths.size() != 2;
    };
    const auto earlier = directory / "package-3";
    MMVmmStagedPackage catalogue{};
    Check(mm_vmm_work_stage_package_catalog(work.get(), 3, &package, &catalogue) == MM_VXP_OK);
    Check(fs::u8path(catalogue.directory) == earlier && mm_vxp_files_count(catalogue.files) == 2);
    const auto *contentRow = mm_vxp_files_at(catalogue.files, 0);
    const auto *thumbRow = mm_vxp_files_at(catalogue.files, 1);
    Check(std::string(contentRow->name) == "fixture.3cn" && std::string(thumbRow->name) == "fixture.3th");
    Check(mm_vxp_stored_name_valid(contentRow->filename) && mm_vxp_stored_name_valid(thumbRow->filename) &&
          !contentRow->bytes.high && contentRow->bytes.low == movieBytes.size());
    const auto firstContent = earlier / fs::u8path(contentRow->filename);
    Check(Read(firstContent) == movieBytes && fs::exists(earlier / fs::u8path(thumbRow->filename)));
    Check(mm_vmm_work_stage_package(work.get(), 29, &package, collect, &reported) == MM_VXP_OUTPUT_RECORD &&
          reported.paths.size() == 2 && !fs::exists(staged) && fs::exists(earlier));
    reported.paths.clear();
    reported.rejectSecond = false;
    Check(mm_vmm_work_stage_package(work.get(), 29, &package, collect, &reported) == MM_VXP_OK &&
          reported.paths.size() == 2);
    const auto content = reported.paths.at("fixture.3cn"), thumbnails = reported.paths.at("fixture.3th");
    Check(content.parent_path() == staged && Read(content) == movieBytes && fs::exists(thumbnails));
    MMVmmStagedPackage duplicate = catalogue;
    Check(mm_vmm_work_stage_package_catalog(work.get(), 29, &package, &duplicate) == MM_VXP_OUTPUT_DIRECTORY &&
          duplicate.directory == catalogue.directory && duplicate.files == catalogue.files &&
          Read(content) == movieBytes && fs::exists(thumbnails) && Read(firstContent) == movieBytes);
    work.reset();
    Check(fs::is_empty(parent));
}

void MovieAdmissionTest(const fs::path &root, const std::string &bundleBytes, const std::string &movieBytes)
{
    const auto parent = root / fs::u8path(u8"admission-\u03a9");
    fs::create_directory(parent);
    struct Host
    {
        std::string parent;
        fs::path origin, renamed;
        char order[3]{};
        std::size_t calls = 0;
        bool reject = false, replace = false, staged = false;
    } host{parent.u8string(), root / "admission.vmm", root / "renamed-admission.vmm"};
    const auto origin = host.origin.u8string(), renamed = host.renamed.u8string();
    const auto editedPath = root / "edited-admission.3mm";
    const auto edited = editedPath.u8string();
    Write(host.origin, bundleBytes);
    Write(editedPath, movieBytes);
    MMVmmAdmissionServices services{&host, "test-", MM_VMM_PRIVATE_CONTENT,
        [](void *context, const char **path) -> MMVmmResult {
            auto &state = *static_cast<Host *>(context);
            state.order[state.calls++] = 'W';
            *path = state.parent.c_str();
            return MM_VMM_OK;
        },
        [](void *context, const MMVmmDependencyList *dependencies, MMVmmWork *work) noexcept -> MMVmmResult {
            auto &state = *static_cast<Host *>(context);
            state.order[state.calls++] = 'P';
            try
            {
                Check(mm_vmm_dependency_list_count(dependencies) == 3);
                state.staged = work && fs::exists(fs::u8path(mm_vmm_work_directory(work)) / "movie.3mm");
                if (state.replace)
                {
                    Check(!work);
                    fs::rename(state.origin, state.renamed);
                    Write(state.origin, "replaced input");
                }
                return state.reject ? MM_VMM_READ_FAILED : MM_VMM_OK;
            }
            catch (...) { return MM_VMM_INVALID_RANGE; }
        }};
    const char untouched[] = "unchanged";
    MMVmmMovieAdmission input{};
    input.archive.path = untouched;
    Check(mm_vmm_admit_movie(edited.c_str(), 0, nullptr, &services, &input) == MM_VMM_NOT_BUNDLE);
    Check(!host.calls && !input.archive.owner && !input.dependencies && input.archive.path == untouched);
    host.reject = true;
    Check(mm_vmm_admit_movie(origin.c_str(), 1, nullptr, &services, &input) == MM_VMM_READ_FAILED);
    Check(host.calls == 2 && std::string(host.order) == "WP" && host.staged && fs::is_empty(parent));
    Check(!input.archive.owner && !input.dependencies && input.archive.path == untouched);

    host.calls = 0;
    host.reject = false;
    host.replace = true;
    services.catalog_mode = MM_VMM_WRITABLE_CATALOG;
    Check(mm_vmm_admit_movie(origin.c_str(), 1, nullptr, &services, &input) == MM_VMM_OK);
    Check(host.calls == 2 && std::string(host.order) == "PW" && !host.staged);
    const auto stagedMovie = fs::u8path(input.archive.path);
    Check(Read(stagedMovie) == movieBytes && Read(host.origin) == "replaced input");
    const auto &embedded = *mm_vmm_dependency_list_at(input.dependencies, 1);
    Check(V::ReadPackage(V::DependencyArchive(embedded)).name == "Synthetic VXP");
    host.calls = 0;
    host.replace = false;
    services.catalog_mode = MM_VMM_PRIVATE_CONTENT;
    host.reject = true;
    const auto *originalDependencies = input.dependencies;
    Check(mm_vmm_admit_movie(renamed.c_str(), 0, edited.c_str(), &services, &input) == MM_VMM_READ_FAILED);
    Check(host.calls == 2 && input.dependencies == originalDependencies && Read(stagedMovie) == movieBytes);
    host.calls = 0;
    host.reject = false;
    Check(mm_vmm_admit_movie(renamed.c_str(), 0, edited.c_str(), &services, &input) == MM_VMM_OK);
    Check(host.calls == 2 && std::string(host.order) == "WP" && !host.staged && input.archive.path == edited.c_str());
    Check(!fs::exists(stagedMovie.parent_path()));
    MMMovieWorkingArchive working{};
    mm_movie_working_archive_take(&working, &input.archive);
    mm_vmm_admission_close(&input);
    Check(!input.archive.owner && !input.archive.path && Read(fs::u8path(working.path)) == movieBytes &&
          !fs::is_empty(parent));
    mm_movie_working_archive_close(&working);
    Check(Read(editedPath) == movieBytes && fs::is_empty(parent));
}

constexpr auto RejectedPackagePath = "VXP content path cannot be represented by the movie engine";

struct TestPackageFileAccess : StudioV3dmm::PackageFileAccess
{
    bool reject = false;

    explicit TestPackageFileAccess(bool reject = false) : reject(reject) {}

    static MMMoviePackageFiles Services()
    {
        auto files = StudioV3dmm::PackageFileAccess::Services(true);
        files.file_size = [](void *context, const char *location, MMVfsPosition *size) {
            const auto &access = *static_cast<MMVxpMountFileAccess *>(context);
            const auto &test = *static_cast<TestPackageFileAccess *>(static_cast<StudioV3dmm::PackageFileAccess *>(access.context));
            if (!test.reject)
                return mm_vxp_measure_mount_file(context, location, size);
            access.failed(access.context, location, MM_VXP_MOUNT_FILE_NAME);
            return 0;
        };
        return files;
    }
};

void StudioBundleTest(const fs::path &root, const std::string &name, const V::Range &archive)
{
    auto libraries = V::CreateDependencies();
    Check(mm_vmm_dependency_list_add_library(libraries.get(), "Doraemon") &&
          mm_vmm_dependency_list_add_library(libraries.get(), "doraemon") &&
          mm_vmm_dependency_list_add_library(libraries.get(), "3DMM") &&
          mm_vmm_dependency_list_add_library(libraries.get(), "Pack\xe9"));
    auto authored = V::CreateDependencies();
    V::AppendDependency(*authored, name, archive);
    const auto bundle = root / "studio-bundle.vmm";
    V::WriteBundle(V::WholeFile(root / "fixture.3mm"), *authored, bundle);
    fs::path installedArchive, duplicateArchive;
    StudioV3dmm::MovieSelection selection(nullptr, mm_movie_package_selection_close);
    {
        StudioV3dmm::Store installed(root / "movie-store"), duplicate(root / "duplicate-movie-store");
        StudioV3dmm::WritableMovieAdmission admission;
        Check(installed.AdmitMovie(bundle.u8string().c_str(), true, []() -> MMVmmStockLibraries { return 0; },
                                   admission.value));
        selection.reset(admission.value.selection);
        admission.value.selection = nullptr;
        Check(mm_movie_package_selection_count(selection.get()) == 1);
        const auto *row = mm_movie_package_selection_at(selection.get(), 0);
        installedArchive = fs::u8path(mm_vxp_installed_movie_archive(nullptr, row));
        auto same = duplicate.InstallMembers(*mm_vmm_dependency_list_at(authored.get(), 0));
        MMMoviePackageEntry repeated;
        mm_vxp_installed_movie_entry(same.get(), &repeated);
        duplicateArchive = fs::u8path(mm_vxp_installed_movie_archive(nullptr, &repeated));
        const auto folded = V::Fold(name);
        repeated.name = folded.c_str();
        repeated.id = "duplicate-package";
        Check(mm_movie_package_selection_append(selection.get(), &repeated));
        same.release();
    }
    struct SaveFile
    {
        fs::path movie;
        std::exception_ptr error;
    } files{root / "fixture.3mm", {}};
    const MMMoviePackageHost host{
        TestPackageFileAccess::Services(),
        [](void *working, void *destination, MMMoviePackageWrite *write, void *context) -> int {
            auto &input = *static_cast<SaveFile *>(working);
            try
            {
                const auto source = input.movie.u8string();
                const auto target = static_cast<fs::path *>(destination)->u8string();
                StudioV3dmm::WriteMoviePackage(source.c_str(), target.c_str(), write, context);
                return 1;
            }
            catch (...)
            {
                input.error = std::current_exception();
                return 0;
            }
        }, [] {}, nullptr};
    const std::unique_ptr<MMVfs, decltype(&mm_vfs_destroy)> vfs(mm_vfs_create(nullptr), mm_vfs_destroy);
    const std::unique_ptr<MMMoviePackageState, decltype(&mm_movie_package_state_close)> state(
        mm_movie_package_state_create(vfs.get(), &host), mm_movie_package_state_close);
    Check(bool(vfs) && bool(state));
    MMMovieWorkingArchive working{};
    MMMovieSaveState saveState{};
    auto &container = saveState.container;
    TestPackageFileAccess invalidPath(true);
    int mountError = MM_VFS_OK;
    auto *selected = selection.get();
    auto *external = libraries.get();
    Check(mm_movie_package_open(state.get(), &working, 0, &selected, &external, invalidPath.Context(),
                               &container, &mountError) == MM_MOVIE_PACKAGE_MOUNT_FAILED && mountError == MM_VFS_IO);
    Reject([&] { invalidPath.CheckMount(mountError); }, RejectedPackagePath);
    Check(!mm_vfs_mounted(vfs.get(), "v3dmm"));
    TestPackageFileAccess access;
    const auto opened = mm_movie_package_open(state.get(), &working, 0, &selected, &external, access.Context(),
                                              &container, nullptr);
    if (!selected) selection.release();
    if (!external) libraries.release();
    Check(opened == MM_MOVIE_PACKAGE_CHANGED);
    const auto *mounted = mm_vfs_resolve(vfs.get(), "v3dmm", "fixture.3cn");
    Check(mounted && fs::u8path(mounted).parent_path() == installedArchive.parent_path());
    const std::unique_ptr<void, void (*)(void *)> document(container.document, container.services->release);
    const auto save = [&](fs::path output) {
        files.error = {};
        const bool ok = container.services->package(container.document, &files, &output);
        if (files.error) std::rethrow_exception(files.error);
        Check(ok);
    };
    const auto output = root / "studio-publication.vmm";
    Write(output, "before first save");
    const auto movedInstalled = root / "moved-installed.vxp";
    fs::rename(installedArchive, movedInstalled);
    Reject([&] { save(output); }, "Cannot open v3dmm input");
    Check(Read(output) == "before first save" && !container.services->bundled(container.document));
    fs::rename(movedInstalled, installedArchive);
    fs::rename(duplicateArchive, root / "moved-duplicate.vxp");
    save(output);
    Check(container.services->bundled(container.document));
    const auto written = V::ReadBundle(output);
    Check(written.DependencyCount() == 4 && written.DependencyAt(0).name == "3dmm" &&
          written.DependencyAt(1).name == "Doraemon" && written.DependencyAt(2).name == "Pack\xe9" &&
          written.DependencyAt(3).name == name && V::ReadPackage(written.DependencyAt(3).archive).name == name);

    auto dependencies = V::CreateDependencies();
    Check(mm_vmm_dependency_list_add_library(dependencies.get(), "3dmm") &&
          mm_vmm_dependency_list_add_library(dependencies.get(), "Doraemon") &&
          mm_vmm_dependency_list_add_library(dependencies.get(), "Pack\xe9"));
    V::AppendDependency(*dependencies, name, archive);
    const auto movie = V::WholeFile(files.movie);
    const auto reference = root / "studio-reference.vmm";
    V::WriteBundle(movie, *dependencies, reference);
    Check(Read(reference) == Read(output));

    const auto alias = root / "alias";
    fs::create_directory(alias);
    const auto movieBytes = Read(movie.file), archiveBytes = Read(archive.file);
    Reject([&] { V::WriteBundle(movie, *dependencies, alias / ".." / movie.file.filename()); },
           "Cannot overwrite working movie");
    Reject([&] { V::WriteBundle(movie, *dependencies, alias / ".." / archive.file.filename()); },
           "Cannot overwrite an expansion archive");
    Check(Read(movie.file) == movieBytes && Read(archive.file) == archiveBytes);

    const auto published = root / "studio-atomic-publication.vmm";
    Write(published, "previous bundle");
    save(published);
    Check(Read(published) == Read(output));

    MMNativeFilename workingStorage{}, destinationStorage{};
    auto workingName = mm_native_filename_view(&workingStorage);
    auto destinationName = mm_native_filename_view(&destinationStorage);
    String nativeName;
    auto sourceName = files.movie.string();
    nativeName.SetSzs(sourceName.data());
    Check(mm_native_filename_build(&workingName, nativeName.Psz(), MM_FILENAME_NIL));
    int namedWrites = 0;
    const auto verifyNames = [](void *context, const MMMoviePackageSaveFiles *paths, MMMoviePackageSaveResult *result) {
        ++*static_cast<int *>(context);
        if (fs::u8path(paths->movie).filename() == "fixture.3mm" &&
            fs::u8path(paths->destination).filename() == "studio-atomic-publication.vmm")
            return 1;
        result->write = MM_VMM_INVALID_RANGE;
        return 0;
    };
    Reject([&] { StudioV3dmm::WriteNamedMoviePackage(&workingName, &workingName, verifyNames, &namedWrites); },
           "This movie uses V3DMM content. Save it with a .vmm filename.");
    auto publishedName = published.string();
    nativeName.SetSzs(publishedName.data());
    Check(mm_native_filename_build(&destinationName, nativeName.Psz(), MM_FILENAME_NIL));
    Reject([&] { StudioV3dmm::WriteNamedMoviePackage(nullptr, &destinationName, verifyNames, &namedWrites); },
           "This movie uses V3DMM content. Save it with a .vmm filename.");
    Check(!namedWrites && Read(published) == Read(output));
    StudioV3dmm::WriteNamedMoviePackage(&workingName, &destinationName, verifyNames, &namedWrites);
    Check(namedWrites == 1);
    MMNativeFilename emptyStorage{};
    const auto emptyName = mm_native_filename_view(&emptyStorage);
    MMNativeMovieSaveNames names{"previous source", "previous destination"};
    Check(mm_native_movie_save_names(&emptyName, &destinationName, &names) == MM_NATIVE_MOVIE_SAVE_INVALID_NAME &&
          std::string_view(names.working) == "previous source" && std::string_view(names.destination) == "previous destination");

    const auto relativeSource = files.movie.lexically_relative(fs::current_path());
    const auto relativeOutput = (root / fs::u8path(u8"studio-relative-\u03a9.vmm")).lexically_relative(fs::current_path());
    if (!relativeSource.empty() && !relativeOutput.empty())
    {
        files.movie = relativeSource;
        save(relativeOutput);
        files.movie = movie.file;
        Check(Read(relativeOutput) == Read(output));
    }
    bool invalidDestination = false;
    try { save({}); }
    catch (const fs::filesystem_error &error) { invalidDestination = error.path1().empty() && bool(error.code()); }
    Check(invalidDestination && Read(published) == Read(output));
    Reject([&] { save(alias / ".." / movie.file.filename()); },
           "Cannot overwrite working movie");
    Reject([&] { save(alias / ".." / installedArchive.lexically_relative(root)); },
           "Cannot overwrite an expansion archive");
    Check(Read(movie.file) == movieBytes && Read(installedArchive) == archiveBytes);
    const auto hardlink = alias / "same-archive.vxp";
    std::error_code linkError;
    fs::create_hard_link(installedArchive, hardlink, linkError);
    if (!linkError)
    {
        Reject([&] { save(hardlink); }, "Cannot overwrite an expansion archive");
        Check(fs::equivalent(installedArchive, hardlink) && Read(hardlink) == archiveBytes);
    }
    const auto occupied = root / "directory-destination.vmm";
    fs::create_directory(occupied);
    Write(occupied / "keep", "existing destination contents");
    Reject([&] { save(occupied); }, "Cannot publish v3dmm file");
    Check(Read(occupied / "keep") == "existing destination contents");

    V::AppendDependency(*dependencies, "Bad range", {archive.file, archive.length, 1});
    const auto rejected = root / "studio-bad-range.vmm";
    Reject([&] { V::WriteBundle(movie, *dependencies, rejected); }, "Invalid v3dmm file range");
    Check(!fs::exists(rejected));
    Reject([&] { V::PublishBundle(movie.file, *dependencies, published); }, "Invalid v3dmm file range");
    Check(Read(published) == Read(output));

    const auto archivePath = root / "retained-save.vxp", movedArchive = root / "moved-save.vxp";
    Write(archivePath, archiveBytes);
    const auto retained = V::CreateDependencies();
    V::AppendDependency(*retained, name, V::WholeFile(archivePath));
    fs::rename(archivePath, movedArchive);
    Write(archivePath, "new file at old archive name");
    Reject([&] { V::WriteBundle(movie, *retained, movedArchive); }, "Cannot overwrite an expansion archive");
    Reject([&] { V::PublishBundle(movie.file, *retained, movedArchive); }, "Cannot overwrite an expansion archive");
    Check(Read(movedArchive) == archiveBytes);

    const auto workingPath = root / "retained-save.3mm", movedMovie = root / "moved-save.3mm";
    Write(workingPath, movieBytes);
    const auto retainedMovie = V::WholeFile(workingPath);
    fs::rename(workingPath, movedMovie);
    Write(workingPath, "new file at old movie name");
    Reject([&] { V::WriteBundle(retainedMovie, *retained, movedMovie); }, "Cannot overwrite working movie");
    Check(Read(movedMovie) == movieBytes);
    for (const auto &entry : fs::directory_iterator(root))
        Check(entry.path().filename().u8string().find(".3dmm-save-") != 0);

    StudioV3dmm::Store applyStore(root / "movie-store");
    const auto *previous = mm_movie_package_selection(&saveState);
    const std::string kept = mm_movie_package_selection_at(previous, 0)->id;
    const char *const ids[] = {kept.c_str(), "missing-id"};
    Reject([&] { applyStore.ApplyMoviePackages(&saveState, ids, 2, access); },
           "An applied package is missing or selected more than once.");
    invalidPath.error = {};
    Reject([&] { applyStore.ApplyMoviePackages(&saveState, ids, 1, invalidPath); }, RejectedPackagePath);
    const auto *retainedMount = mm_vfs_resolve(vfs.get(), "v3dmm", "fixture.3cn");
    Check(mm_movie_package_selection(&saveState) == previous && !saveState.autosaveDirty && retainedMount &&
          fs::u8path(retainedMount).parent_path() == installedArchive.parent_path());
    applyStore.ApplyMoviePackages(&saveState, ids, 1, access);
    Check(saveState.autosaveDirty && mm_movie_package_selection_count(mm_movie_package_selection(&saveState)) == 1);
    saveState.autosaveDirty = 0;
    applyStore.ApplyMoviePackages(&saveState, ids, 1, access);
    Check(!saveState.autosaveDirty);
    applyStore.ApplyMoviePackages(&saveState, nullptr, 0, access);
    Check(saveState.autosaveDirty && !mm_vfs_mounted(vfs.get(), "v3dmm"));
    const MMVxpTagSourceNames portable{"Doraemon", "v3dmm", 8, 5, 1};
    MMStockAccessState packs[MM_STOCK_EXPANSION_COUNT]{};
    const auto doraPath = root.u8string();
    packs[MM_STOCK_DORAEMON] = {1, 0, MM_STOCK_READY, MM_STOCK_MISSING, doraPath.c_str()};
    Check(applyStore.SourceDirectory(portable, packs, state.get(), &destinationName) == MM_STOCK_ACCESS_MISSING &&
          destinationName.state->type == MM_SAVE_BUNDLE);

    static int stockReads;
    stockReads = 0;
    const auto readStock = []() -> MMVmmStockLibraries {
        ++stockReads;
        return (1u << MM_VMM_NICKELODEON) | (1u << MM_VMM_DORAEMON);
    };
    MMMovieSaveState loose{};
    invalidPath.error = {};
    Reject([&] { applyStore.OpenMovie(&workingName, false, nullptr, state.get(), invalidPath, loose.container,
                                     readStock); },
           RejectedPackagePath);
    Check(stockReads == 1 && !loose.container.document && !loose.container.services &&
          mm_movie_package_active_count(state.get()) == 0 && !mm_vfs_mounted(vfs.get(), "v3dmm"));

    applyStore.ActivateDefaultPackages(state.get(), access, nullptr, readStock);
    Check(stockReads == 1 && mm_movie_package_active_count(state.get()) == 1 && mm_vfs_mounted(vfs.get(), "v3dmm"));
    char rootPath[MM_STRING_UTF8_MAX + 1];
    const unsigned short portableTitle[] = {'V', 'i', 'r', 't', 'u', 'a', 'l', '3', 'd', 'm', 'm'};
    const MMVxpTagSourceNames portableWide{portableTitle, nullptr, std::size(portableTitle), 0, 2};
    Check(applyStore.SourceDirectory(portableWide, packs, state.get(), &destinationName) == MM_STOCK_ACCESS_AVAILABLE &&
          destinationName.state->type == MM_FILENAME_DIRECTORY &&
          mm_native_filename_utf8(&destinationName, rootPath, sizeof(rootPath)) &&
          fs::equivalent(fs::u8path(rootPath), applyStore.Root()));
    Reject([&] { applyStore.OpenMovie(&workingName, false, nullptr, state.get(), access, loose.container,
        []() -> MMVmmStockLibraries { throw std::runtime_error("Stock read failed"); }); }, "Stock read failed");
    Check(!loose.container.document && mm_movie_package_active_count(state.get()) == 1 &&
          mm_vfs_mounted(vfs.get(), "v3dmm"));

    Check(!applyStore.OpenMovie(&workingName, false, nullptr, state.get(), access, loose.container, readStock));
    const std::unique_ptr<void, void (*)(void *)> looseDocument(loose.container.document, loose.container.services->release);
    const auto *looseSelection = mm_movie_package_selection(&loose);
    Check(stockReads == 2 && mm_movie_package_selection_count(looseSelection) == 1 &&
          mm_movie_package_selection_at(looseSelection, 0)->id == kept && !loose.container.services->bundled(looseDocument.get()));
    auto looseOutput = root / "studio-loose-publication.vmm";
    files.error = {};
    Check(loose.container.services->package(looseDocument.get(), &files, &looseOutput));
    const auto looseBundle = V::ReadBundle(looseOutput);
    Check(looseBundle.DependencyCount() == 4 && looseBundle.DependencyAt(0).name == "3dmm" &&
          looseBundle.DependencyAt(1).name == "Nickelodeon" && looseBundle.DependencyAt(2).name == "Doraemon" &&
          looseBundle.DependencyAt(3).name == name);

    const auto truncated = (root / "studio-truncated.vmm").u8string();
    Write(fs::u8path(truncated), "v3dmm\1");
    MMNativeFilename bundleStorage{}, truncatedStorage{}, wrappedStorage{};
    const auto bundleName = mm_native_filename_view(&bundleStorage);
    const auto truncatedName = mm_native_filename_view(&truncatedStorage);
    const auto wrappedName = mm_native_filename_view(&wrappedStorage);
    Check(mm_native_filename_build_utf8(&bundleName, bundle.u8string().c_str(), MM_FILENAME_NIL));
    Check(mm_native_filename_build_utf8(&truncatedName, truncated.c_str(), MM_FILENAME_NIL));
    mm_filename_owned_copy(&wrappedName, &workingName, 1, nullptr);
    Reject([&] { applyStore.OpenMovie(&emptyName, false, nullptr, state.get(), access, loose.container, readStock); },
           "Movie path cannot be represented as UTF-8");
    Reject([&] { applyStore.OpenMovie(&truncatedName, false, nullptr, state.get(), access, loose.container, readStock); },
           "Truncated v3dmm data");
    Reject([&] { applyStore.OpenMovie(&workingName, true, nullptr, state.get(), access, loose.container, readStock); },
           "Unsupported VMM signature or version");
    Check(stockReads == 2 && loose.container.document == looseDocument.get() && mm_vfs_mounted(vfs.get(), "v3dmm"));

    MMMovieContainer wrapped{};
    Reject([&] { applyStore.OpenMovie(&bundleName, false, nullptr, state.get(), access, wrapped, readStock); },
           "VMM working path is unavailable");
    auto incompatible = wrappedName;
    incompatible.path.unit = 0;
    Reject([&] { applyStore.OpenMovie(&bundleName, false, &incompatible, state.get(), access, wrapped, readStock); },
           "VMM working path cannot be represented by the movie engine");
    const auto workspace = applyStore.Root() / "work";
    Check(stockReads == 4 && !wrapped.document && !wrapped.services && fs::is_empty(workspace) &&
          mm_vfs_mounted(vfs.get(), "v3dmm"));

    const std::unique_ptr<MMMoviePackageState, decltype(&mm_movie_package_state_close)> retryState(
        mm_movie_package_state_create(vfs.get(), &host), mm_movie_package_state_close);
    Check(bool(retryState));
    invalidPath.error = {};
    Reject([&] { applyStore.OpenMovie(&bundleName, false, &wrappedName, retryState.get(), invalidPath, wrapped, readStock); },
           RejectedPackagePath);
    char stagedPath[MM_STRING_UTF8_MAX + 1];
    Check(!wrapped.document && !wrapped.services && fs::is_empty(workspace) &&
          mm_native_filename_utf8(&wrappedName, stagedPath, sizeof(stagedPath)) && fs::equivalent(fs::u8path(stagedPath), files.movie));

    Check(applyStore.OpenMovie(&bundleName, false, &wrappedName, retryState.get(), access, wrapped, readStock));
    std::unique_ptr<void, void (*)(void *)> wrappedDocument(wrapped.document, wrapped.services->release);
    Check(stockReads == 6 && wrapped.services->bundled(wrappedDocument.get()) &&
          mm_native_filename_utf8(&wrappedName, stagedPath, sizeof(stagedPath)) && Read(fs::u8path(stagedPath)) == movieBytes);
    wrappedDocument.reset();
    Check(fs::is_empty(workspace));
}

void NativeMountTest(const fs::path &root, const fs::path &wide)
{
    const auto directory = root / fs::u8path(u8"mounted-\u6f22");
    const auto leaf = fs::u8path(u8"member-\u6f22.bin");
    fs::create_directory(directory);
    Write(directory / leaf, "CHN2");

    struct MountFixture
    {
        std::string directory;
        StudioV3dmm::PackageFiles files;
    } installation{(directory / "missing" / "..").u8string(), StudioV3dmm::CreatePackageFiles()};
    const auto read = [](void *, const MMMoviePackageEntry *row, MMVfsVisit *visit, void *receiver) -> int {
        const auto &fixture = *static_cast<const MountFixture *>(row->installation);
        return mm_vxp_read_mounts(fixture.files.get(), fixture.directory.c_str(), visit, receiver);
    };
    const auto utf8 = leaf.u8string();
    const MMVxpFile member{"fixture.3cn", utf8.c_str(), "", "", {0, 0}, 0};
    const MMVxpFile ignored{"readme.txt", "absent.txt", "", "", {0, 0}, 0};
    Check(mm_vxp_files_append(installation.files.get(), &ignored));
    Check(mm_vxp_files_append(installation.files.get(), &member));
    StudioV3dmm::MovieSelection selection(mm_movie_package_selection_create([](void *) {}),
                                           mm_movie_package_selection_close);
    const MMMoviePackageEntry entry{"mount", "Mount fixture", &installation};
    Check(selection && mm_movie_package_selection_append(selection.get(), &entry));
    MM::Content::Vfs filesystem;
    const auto mount = [&] {
        StudioV3dmm::PackageFileAccess files;
        auto services = StudioV3dmm::PackageFileAccess::Services(false);
        services.read = read;
        files.CheckMount(mm_movie_package_mount(filesystem.Handle(), selection.get(), &services, files.Context(), nullptr));
    };
    mount();
    const auto published = filesystem.Resolve("v3dmm", "fixture.3cn");
    Check(published == directory / leaf && Read(published) == "CHN2");

    installation.directory = (directory / std::string(256, 'x')).u8string();
    StudioV3dmm::PackageFileAccess validation(true);
    auto services = StudioV3dmm::PackageFileAccess::Services(true);
    services.read = read;
    const auto status = mm_movie_package_mount(filesystem.Handle(), selection.get(), &services, validation.Context(), nullptr);
    Check(status == MM_VFS_IO);
    Reject([&] { validation.CheckMount(status); }, RejectedPackagePath);
    Check(filesystem.Resolve("v3dmm", "fixture.3cn") == published);

    const auto filename = wide.filename().u8string();
    MMVfsPosition size{18, 42};
    Check(!mm_vxp_measure_mount_file(nullptr, directory.u8string().c_str(), &size) && size.high == 18 && size.low == 42);
    Check(mm_vxp_measure_mount_file(nullptr, wide.u8string().c_str(), &size) && size.high == 1);
    installation.directory = wide.parent_path().u8string();
    installation.files = StudioV3dmm::CreatePackageFiles();
    const MMVxpFile oversized{"fixture.3cn", filename.c_str(), "", "", {0, 0}, 0};
    Check(mm_vxp_files_append(installation.files.get(), &oversized));
    Reject(mount, "Applied portable content exceeds its disk budget");
    Check(filesystem.Resolve("v3dmm", "fixture.3cn") == published);

    MM::Content::Vfs archives;
    const auto tooLong = std::string(256, 'x') + ".3cn";
    const MMVfsMount portable[] = {{"a.3cn", "first.3cn"}, {"b.3cn", "second.3cn"}, {"c.3cn", tooLong.c_str()},
                                   {"a.3th", "thumb.3th"}};
    const MMVfsMount stock[] = {{"stock.3cn", "stock.3cn"}};
    Check(mm_vfs_mount(archives.Handle(), "v3dmm", portable, std::size(portable), 1) == MM_VFS_OK);
    Check(mm_vfs_mount(archives.Handle(), "oldfixture", stock, std::size(stock), 1) == MM_VFS_OK);
    MMNativeFilename storage{};
    const auto output = mm_native_filename_view(&storage);
    const auto leafIs = [&](const char *expected) {
        char path[MM_STRING_UTF8_MAX + 1];
        return mm_native_filename_utf8(&output, path, sizeof(path)) && fs::u8path(path).filename() == expected;
    };
    Check(mm_vxp_movie_archive_filename(archives.Handle(), 6, ".3cn", 1, nullptr, nullptr, &output) == 1 &&
          leafIs("second.3cn"));
    Check(mm_vxp_movie_archive_filename(archives.Handle(), 6, nullptr, -1, nullptr, nullptr, &output) == 1 &&
          leafIs("second.3cn"));
    Check(mm_vxp_movie_archive_filename(archives.Handle(), 6, ".3cn", 2, nullptr, nullptr, &output) == 0 &&
          leafIs("second.3cn"));
    Check(mm_vxp_movie_archive_filename(archives.Handle(), 6, ".3th", 0, nullptr, nullptr, &output) == 1 &&
          leafIs("thumb.3th"));

    const auto productAt = [](void *, std::size_t index, MMStockProduct *row) {
        static const MMStockProduct products[] = {{"11", "newfixture", 2, 10, 1}, {"11", "oldfixture", 2, 10, 1}};
        if (index >= std::size(products)) return 0;
        *row = products[index];
        return 1;
    };
    Check(mm_vxp_movie_archive_filename(archives.Handle(), 11, ".3cn", 0, productAt, nullptr, &output) == 0 &&
          leafIs("thumb.3th"));
    Check(mm_vfs_mount(archives.Handle(), "newfixture", stock, std::size(stock), 1) == MM_VFS_OK);
    Check(mm_vxp_movie_archive_filename(archives.Handle(), 11, ".3cn", 0, productAt, nullptr, &output) == 1 &&
          leafIs("stock.3cn"));

    const auto managedDirectory = root.u8string();
    MMStockAccessState packs[MM_STOCK_EXPANSION_COUNT]{};
    auto &doraemon = packs[MM_STOCK_DORAEMON];
    doraemon = {1, 0, MM_STOCK_READY, MM_STOCK_MISSING, managedDirectory.c_str()};
    packs[MM_STOCK_NICK] = {1, 0, MM_STOCK_INVALID, MM_STOCK_MISSING, nullptr};
    const MMVxpTagSourceNames managed{"N3DMM EXPANSION", "dOrAeMoN", 15, 8, 1};
    const auto sourceDirectory = [&](const MMVxpTagSourceNames &names) {
        return mm_vxp_movie_source_directory(&names, packs, nullptr, nullptr, &output);
    };
    Check(sourceDirectory(managed) == MM_STOCK_ACCESS_AVAILABLE && output.state->type == MM_FILENAME_DIRECTORY);
    char path[MM_STRING_UTF8_MAX + 1];
    Check(mm_native_filename_utf8(&output, path, sizeof(path)) && fs::equivalent(fs::u8path(path), root));
    Check(mm_vxp_movie_archive_filename(archives.Handle(), 6, ".3th", 0, nullptr, nullptr, &output) == 1);
    doraemon.enabled = 0;
    Check(sourceDirectory(managed) == MM_STOCK_ACCESS_DISABLED && leafIs("thumb.3th"));
    doraemon.enabled = 1;
    doraemon.managed_path = tooLong.c_str();
    Check(sourceDirectory(managed) == MM_STOCK_ACCESS_MISSING && leafIs("thumb.3th"));
    doraemon.managed = MM_STOCK_INVALID;
    Check(sourceDirectory(managed) == MM_STOCK_ACCESS_MISSING && leafIs("thumb.3th"));
    doraemon.managed = MM_STOCK_MISSING;
    doraemon.external = MM_STOCK_READY;
    Check(sourceDirectory(managed) == MM_STOCK_ACCESS_LEGACY && leafIs("thumb.3th"));
    const unsigned short unrelated[] = {0x0144, 'O', 'R', 'A', 'E', 'M', 'O', 'N'};
    const MMVxpTagSourceNames wideName{nullptr, unrelated, 0, std::size(unrelated), 2};
    doraemon.enabled = 0;
    Check(sourceDirectory(wideName) == MM_STOCK_ACCESS_LEGACY && leafIs("thumb.3th"));
}

void WideBundleTest(const fs::path &root, const std::string &vxp, const std::string &movie, const std::string &name)
{
    const auto path = root / "wide.vmm";
    struct RemoveFixture
    {
        const fs::path &path;
        ~RemoveFixture()
        {
            std::error_code error;
            fs::remove(path, error);
        }
    } cleanup{path};
    std::string header = "v3dmm\1\2";
    header.append(3, '\0');
    header.append("\xff\xff\xff\xff\1\0A", 7);
    Check(vxp.size() <= UINT32_MAX);
    for (unsigned byte = 0; byte < 4; ++byte)
        header += static_cast<char>((static_cast<std::uint32_t>(vxp.size()) >> (8 * byte)) & 0xff);
    header.append("\1\0B\xf0\x0b", 5);
#ifdef _WIN32
    const auto file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD returned;
    Check(file != INVALID_HANDLE_VALUE);
    const bool sparse = DeviceIoControl(file, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &returned, nullptr) != 0;
    Check(CloseHandle(file) && sparse);
#endif
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream.write(header.data(), header.size());
    stream.seekp(static_cast<std::streamoff>(header.size()) + UINT32_MAX);
    stream.write("\xfe\xeb\xf0\x0b", 4);
    stream.write(vxp.data(), vxp.size());
    stream.write("\xfe\xeb", 2);
    stream.write(movie.data(), movie.size());
    stream.close();
    Check(bool(stream));

    MM::Content::Vfs files;
    files.Mount("bundles", {{"wide.3cn", path}});
    const std::unique_ptr<MMVfsFile, decltype(&mm_vfs_close)> opened(
        mm_vfs_open(files.Handle(), "bundles", "wide.3cn"), mm_vfs_close);
    char bytes[8];
    Check(opened && mm_vfs_seek(opened.get(), {0, 0xfffffffeUL}));
    Check(mm_vfs_read(opened.get(), bytes, 4) == 4);
    const auto position = mm_vfs_tell(opened.get());
    Check(position.low == 2 && position.high == 1);
    Check(mm_vfs_seek(opened.get(), {1, static_cast<unsigned long>(header.size() - 1)}));
    Check(mm_vfs_read(opened.get(), bytes, 4) == 4 && std::string(bytes, 4) == "\xfe\xeb\xf0\x0b");
    Check(mm_vfs_seek(opened.get(), {0x7fffffffUL, 0xffffffffUL}));
    Check(mm_vfs_read(opened.get(), bytes, sizeof(bytes)) == 0);
    Check(mm_vfs_seek(opened.get(), {0x80000000UL, 0}));
    Check(mm_vfs_read(opened.get(), bytes, sizeof(bytes)) == 0);

    const auto bundle = V::ReadBundle(path);
    Check(bundle.DependencyCount() == 2 && bundle.DependencyAt(0).archive.length == UINT32_MAX);
    const auto package = bundle.DependencyAt(1);
    Check(package.archive.offset > UINT32_MAX && bundle.movie.offset > UINT32_MAX);
    Check(V::ReadPackage(package.archive).name == name);
    auto workspace = V::CreateWorkingFiles(root, "");
    Check(Read(V::StageWorkingMovie(*workspace, bundle.movie)) == movie);
    NativeMountTest(root, path);
}
void Fixture(const fs::path &path, bool empty = false, bool packed = false)
{
    auto absolute = fs::absolute(path).string();
    String text;
    text.SetSzs(absolute.data());
    Filename filename;
    Check(filename.FBuildFromPath(&text));
    auto file = ChunkyFile::PcflCreate(&filename, fcflWriteEnable);
    Check(bool(file));
    if (!empty)
    {
        byte bytes[256] = {1, 3, 5, 7};
        Check(file->FPutPv(bytes, packed ? sizeof(bytes) : 4, 'TEST', 0xf1234567));
        if (packed)
            Check(file->FPackData('TEST', 0xf1234567));
    }
    Check(file->FSave(kctgSoc));
    ReleasePpo(&file);
}
void Zip(const fs::path &path, const fs::path &content, const std::string &extra = {}, const std::string &settings = {},
         const std::string &name = "Synthetic VXP", const fs::path &thumbnails = {})
{
    auto data = Read(content);
    mz_zip_archive zip{};
    Check(mz_zip_writer_init_heap(&zip, 0, 0) != 0);
    std::string cfg = "Name=" + name + "\r\nAuthor=3DMMForever\r\nType=Portable\r\nUnknown=retained\r\n";
    cfg += settings;
    Check(mz_zip_writer_add_mem(&zip, "fixture.cfg", cfg.data(), cfg.size(), MZ_BEST_COMPRESSION) != 0);
    const auto thumbs = thumbnails.empty() ? data : Read(thumbnails);
    Check(mz_zip_writer_add_mem(&zip, "fixture.3cn", data.data(), data.size(), MZ_BEST_COMPRESSION) != 0);
    Check(mz_zip_writer_add_mem(&zip, "fixture.3th", thumbs.data(), thumbs.size(), MZ_BEST_COMPRESSION) != 0);
    if (!extra.empty())
        Check(mz_zip_writer_add_mem(&zip, extra.c_str(), data.data(), data.size(), 0) != 0);
    void *bytes = nullptr;
    std::size_t length = 0;
    Check(mz_zip_writer_finalize_heap_archive(&zip, &bytes, &length) != 0);
    Write(path, std::string(static_cast<char *>(bytes), length));
    mz_free(bytes);
    mz_zip_writer_end(&zip);
}
void DuplicateTests(const fs::path &root)
{
    // Frozen answers from v3dmm 0.14's PhysicsFS 1.0.60 DLL. Winners vary
    // between members in the same ZIP; neither first nor last entry wins.
    struct Expected
    {
        unsigned count, cfg, content, thumbnail;
    };
    for (const auto &expected :
         {Expected{2, 1, 0, 0}, Expected{3, 2, 0, 2}, Expected{6, 5, 4, 2}, Expected{8, 7, 0, 3}})
    {
        mz_zip_archive zip{};
        Check(mz_zip_writer_init_heap(&zip, 0, 0) != 0);
        for (unsigned i = 0; i < expected.count; ++i)
        {
            const auto suffix = std::to_string(i);
            for (const auto &entry : std::vector<std::pair<std::string, std::string>>{
                     {"fixture.cfg", "Name=Choice " + suffix + "\nAuthor=Oracle\nType=Portable\n"},
                     {"fixture.3cn", "content-" + suffix},
                     {"fixture.3th", "thumbnail-" + suffix}})
                Check(mz_zip_writer_add_mem(&zip, entry.first.c_str(), entry.second.data(), entry.second.size(),
                                            MZ_BEST_COMPRESSION) != 0);
        }
        void *bytes = nullptr;
        std::size_t length = 0;
        Check(mz_zip_writer_finalize_heap_archive(&zip, &bytes, &length) != 0);
        const auto archive = root / ("duplicates-" + std::to_string(expected.count) + ".vxp");
        Write(archive, std::string(static_cast<char *>(bytes), length));
        mz_free(bytes);
        mz_zip_writer_end(&zip);
        const auto package = V::ReadPackage(V::WholeFile(archive));
        Check(package.members.size() == 3 && package.name == "Choice " + std::to_string(expected.cfg));
        const auto output = root / ("duplicates-" + std::to_string(expected.count));
        fs::create_directory(output);
        const auto files = V::Materialize(V::WholeFile(archive), output);
        Check(files.size() == 2 && Read(files.at("fixture.3cn")) == "content-" + std::to_string(expected.content));
        Check(Read(files.at("fixture.3th")) == "thumbnail-" + std::to_string(expected.thumbnail));
        // Budgets still count all central-directory records, including losers.
        V::Limits small;
        small.expandedBytes = 100;
        Reject([&] { V::ReadPackage(V::WholeFile(archive), small); });
    }
}
void CatalogTests(const fs::path &root)
{
    fs::create_directories(root);
    Fixture(root / "content.3cn");
    Zip(root / "one.vxp", root / "content.3cn", {}, {}, "One");
    Zip(root / "two.vxp", root / "content.3cn", {}, {}, "Two");
    StudioV3dmm::Store store(root / "store");
    const auto *catalog = store.CatalogSnapshot();
    Check(mm_vmm_package_catalog_count(catalog) == 0);
    const auto one = store.Install(V::WholeFile(root / "one.vxp"));
    const auto two = store.Install(V::WholeFile(root / "two.vxp"));

    // Preflight checks external libraries before imports. Completed imports
    // survive a later validation failure and appear in the published rows.
    {
        StudioV3dmm::Store imports(root / fs::u8path(u8"bundle-store-\u03a9"));
        const auto work = imports.Root() / "work";
        const auto *snapshot = imports.CatalogSnapshot();
        auto authored = V::CreateDependencies();
        V::AppendDependency(*authored, "Two", V::WholeFile(root / "two.vxp"));
        Check(mm_vmm_dependency_list_add_library(authored.get(), "Nickelodeon"));
        V::AppendDependency(*authored, "Wrong name", V::WholeFile(root / "one.vxp"));
        const auto movie = V::WholeFile(root / "content.3cn");
        const auto broken = root / "broken.vmm";
        V::WriteBundle(movie, *authored, broken);
        StudioV3dmm::WritableMovieAdmission admission;
        auto &output = admission.value;
        static int stockReads;
        static MMVmmStockLibraries stock;
        stockReads = 0;
        stock = 0;
        const MMI32 sources[] = {17, 23, 29};
        const auto admit = [&](const fs::path &source, bool required = true) {
            return imports.AdmitMovie(source.u8string().c_str(), required, [] {
                ++stockReads;
                return stock;
            }, output);
        };
        Check(!admit(movie.file, false) && !stockReads);
        Reject([&] { admit(broken); }, "This VMM needs an external expansion that is not installed or enabled: "
                                      "Nickelodeon. Use Options > Expansions.");
        Check(stockReads == 1 && imports.Entries().empty() && !output.selection && !output.libraries &&
              !fs::exists(work));
        stock = mm_vmm_stock_product_libraries(sources, "17", 2) | mm_vmm_stock_product_libraries(sources, "23", 2);
        Reject([&] { admit(broken); }, "Embedded VXP name does not match its VMM dependency");
        Check(stockReads == 2 && imports.CatalogSnapshot() == snapshot && imports.Entries().size() == 1 &&
              imports.Entries()[0].hash == two.hash && !output.selection && !output.libraries &&
              !fs::exists(work));
        Check(StudioV3dmm::Store(imports.Root()).Entries().at(0).hash == two.hash);

        mm_vmm_dependency_list_truncate(authored.get(), 2);
        V::AppendDependency(*authored, "One", V::WholeFile(root / "one.vxp"));
        V::AppendDependency(*authored, "tWO", V::WholeFile(root / "two.vxp"));
        const auto valid = root / "retry.vmm";
        V::WriteBundle(movie, *authored, valid);
        Write(work, "occupied workspace parent");
        bool blocked = false;
        try { admit(valid); }
        catch (const fs::filesystem_error &error) { blocked = error.path1() == work && bool(error.code()); }
        Check(blocked && stockReads == 3 && Read(work) == "occupied workspace parent" &&
              !output.selection && !output.libraries && !output.bundle.archive.path && imports.Entries().size() == 2 &&
              imports.Entries()[1].hash == one.hash && StudioV3dmm::Store(imports.Root()).Entries().at(1).hash == one.hash);
        fs::remove(work);

        Check(admit(valid));
        const auto *selection = output.selection;
        const auto *libraries = output.libraries;
        const auto *staged = output.bundle.archive.path;
        Check(stockReads == 4 && imports.CatalogSnapshot() == snapshot && imports.Entries().size() == 2 &&
              imports.Entries()[1].hash == one.hash && mm_movie_package_selection_count(selection) == 2 &&
              mm_movie_package_selection_at(selection, 0)->id == two.hash &&
              mm_movie_package_selection_at(selection, 1)->id == one.hash &&
              mm_vmm_dependency_list_count(libraries) == 3 &&
              std::string(mm_vmm_dependency_list_at(libraries, 1)->name) == "Doraemon" &&
              std::string(mm_vmm_dependency_list_at(libraries, 2)->name) == "Nickelodeon" &&
              fs::equivalent(fs::u8path(staged).parent_path().parent_path(), work) &&
              Read(fs::u8path(staged)) == Read(movie.file));
        Reject([&] { admit(broken); }, "Embedded VXP name does not match its VMM dependency");
        Check(output.selection == selection && output.libraries == libraries && output.bundle.archive.path == staged &&
              fs::exists(fs::u8path(staged)));

        MM::Content::Vfs vfs;
        const MMMoviePackageHost host{TestPackageFileAccess::Services(), nullptr, [] {}, nullptr};
        const std::unique_ptr<MMMoviePackageState, decltype(&mm_movie_package_state_close)> state(
            mm_movie_package_state_create(vfs.Handle(), &host), mm_movie_package_state_close);
        Check(bool(state));
        const auto stagedPath = fs::u8path(staged);
        const auto *dependencies = output.bundle.dependencies;
        MMMovieContainer container{};
        TestPackageFileAccess denied(true);
        int mountError = MM_VFS_OK;
        Check(mm_vxp_writable_movie_activate(&output, state.get(), denied.Context(), &container, &mountError) ==
              MM_MOVIE_PACKAGE_MOUNT_FAILED && mountError == MM_VFS_IO);
        Check(output.selection == selection && output.libraries == libraries && output.bundle.archive.path == staged &&
              output.bundle.dependencies == dependencies && fs::exists(stagedPath) && !container.document &&
              !container.services && !mm_movie_package_active_count(state.get()));

        TestPackageFileAccess files;
        Check(mm_vxp_writable_movie_activate(&output, state.get(), files.Context(), &container, nullptr) == MM_MOVIE_PACKAGE_CHANGED);
        std::unique_ptr<void, void (*)(void *)> document(container.document, container.services->release);
        Check(!output.selection && !output.libraries && !output.bundle.archive.path && !output.bundle.dependencies &&
              container.services->bundled(document.get()) && mm_movie_package_active_count(state.get()) == 2);
        Check(mm_vxp_writable_movie_activate(&output, state.get(), files.Context(), &container, nullptr) ==
              MM_MOVIE_PACKAGE_NO_DOCUMENT && container.document == document.get());
        mm_vxp_writable_movie_close(&output);
        Check(Read(stagedPath) == Read(movie.file));
        document.reset();
        Check(!fs::exists(stagedPath.parent_path()) && mm_movie_package_active_count(state.get()) == 0);
    }
#if defined(_WIN32) && defined(_MSVC_STL_VERSION)
    // Older Windows catalogues stored the MSVC filesystem clock count directly.
    const auto *fingerprint = mm_vxp_files_find(one.files.get(), "fixture.3cn");
    const auto legacyStamp = fs::last_write_time(one.MemberPath("fixture.3cn")).time_since_epoch().count();
    Check(fingerprint && fingerprint->verified && fingerprint->stamp == std::to_string(legacyStamp));
#endif
    Check(catalog == store.CatalogSnapshot() && mm_vmm_package_catalog_count(catalog) == 2);
    Check(mm_vmm_package_catalog_at(catalog, 0)->id == one.hash &&
          mm_vmm_package_catalog_at(catalog, 1)->id == two.hash);
    Check(fs::exists(store.Root() / "catalog.sqlite3") && !fs::exists(store.Root() / "catalog.json"));

    // A failed view refresh leaves the previous snapshot live. Retrying the
    // already committed import can publish the view from the same catalogue.
    const auto viewRoot = root / "view-retry";
    StudioV3dmm::Store viewStore(viewRoot);
    const auto nativeWrite = StudioV3dmm::OpenInstalledCatalog(viewRoot);
    const auto *viewSnapshot = mm_vxp_installed_catalog_entries(nativeWrite.get());
    const MMVxpCatalogView rejectedView{nullptr, [](void *, const MMVxpInstallation *, MMVxpFiles *files) -> int {
        mm_vxp_files_close(files);
        return 0;
    }};
    auto input = V::CreateDependencies();
    V::AppendDependency(*input, one.name, V::WholeFile(root / "one.vxp"));
    const auto *selected = mm_vmm_dependency_list_at(input.get(), 0);
    const MMVxpInstallServices install{};
    MMVxpCatalogResult update;
    mm_vxp_installed_catalog_install(nativeWrite.get(), selected, &install, &rejectedView, &update);
    Check(update.status == MM_VXP_INSTALL_DATABASE && !update.refreshed && !mm_vmm_package_catalog_count(viewSnapshot));
    Check(StudioV3dmm::Store(viewRoot).Entries().size() == 1);
    mm_vxp_installed_catalog_install(nativeWrite.get(), selected, &install, nullptr, &update);
    Check(update.status == MM_VXP_INSTALL_EXISTING && update.refreshed &&
          viewSnapshot == mm_vxp_installed_catalog_entries(nativeWrite.get()) &&
          mm_vmm_package_catalog_at(viewSnapshot, 0)->id == one.hash);
    mm_vxp_installed_catalog_set_enabled(nativeWrite.get(), one.hash.c_str(), false, &rejectedView, &update);
    Check(update.status == MM_VXP_INSTALL_DATABASE && !update.refreshed && mm_vmm_package_catalog_at(viewSnapshot, 0)->enabled);
    mm_vxp_installed_catalog_set_enabled(nativeWrite.get(), one.hash.c_str(), false, nullptr, &update);
    Check(update.status == MM_VXP_INSTALL_OK && update.refreshed &&
          viewSnapshot == mm_vxp_installed_catalog_entries(nativeWrite.get()) &&
          !mm_vmm_package_catalog_at(viewSnapshot, 0)->enabled);

    // Migrate an old catalog without changing its order, enable flags or files.
    const auto legacy = root / "legacy";
    fs::create_directory(legacy);
    for (const auto &entry : {one, two})
    {
        fs::create_directory(legacy / entry.hash);
        for (const auto &file : fs::directory_iterator(entry.archive.parent_path()))
            fs::copy_file(file.path(), legacy / entry.hash / file.path().filename());
    }
    const auto old =
        "[{\"hash\":\"" + two.hash + "\",\"enabled\":false},{\"hash\":\"" + one.hash + "\",\"enabled\":true}]";
    Write(legacy / "catalog.json", old);
    {
        const auto native = StudioV3dmm::OpenInstalledCatalog(legacy);
        const auto *entries = mm_vxp_installed_catalog_entries(native.get());
        Check(mm_vmm_package_catalog_count(entries) == 2 && mm_vmm_package_catalog_at(entries, 0)->id == two.hash &&
              !mm_vmm_package_catalog_at(entries, 0)->enabled);
        auto dependencies = V::CreateDependencies();
        MM::Content::Vfs files;
        char *diagnostic = nullptr;
        if (!mm_vxp_mount_installed_defaults(native.get(), files.Handle(), dependencies.get(), &diagnostic))
            StudioV3dmm::ThrowDiagnostic(diagnostic);
        Check(mm_vmm_dependency_list_count(dependencies.get()) == 1);
        const auto &mounted = *mm_vmm_dependency_list_at(dependencies.get(), 0);
        Check(std::string(mounted.name) == "One" &&
              Read(files.Resolve("v3dmm", "fixture.3cn")) == Read(one.MemberPath("fixture.3cn")));
        StudioV3dmm::Store migrated(legacy);
        Check(Read(legacy / "catalog.json") == old);
        Check(migrated.Entries().size() == 2 && migrated.Entries()[0].hash == two.hash &&
              !migrated.Entries()[0].enabled);
        Check(migrated.Entries()[1].hash == one.hash && migrated.Entries()[1].shortName == "fixture");
        const auto *first = mm_vmm_package_catalog_at(migrated.CatalogSnapshot(), 0);
        Check(first && first->id == two.hash && !first->enabled);
        const MMVxpInstallServices installServices{};
        const MMVxpSelectionServices selectionServices{&installServices, nullptr, nullptr, nullptr};
        MMVxpCatalogResult result;
        MMMoviePackageSelection *selected = nullptr;
        Check(mm_vxp_installed_select_defaults(native.get(), &selectionServices, &selected, &result) ==
              MM_MOVIE_PACKAGE_CHANGED);
        const StudioV3dmm::MovieSelection defaults(selected, mm_movie_package_selection_close);
        Check(mm_movie_package_selection_count(defaults.get()) == 1 &&
              mm_movie_package_selection_at(defaults.get(), 0)->id == one.hash);
        Check(migrated.Resolve(one.hash).MemberCount() == 2);
    }
    // SQLite is authoritative after migration, including across connections.
    Write(legacy / "catalog.json", "not JSON");
    StudioV3dmm::Store a(legacy), b(legacy);
    const auto *aCatalog = a.CatalogSnapshot();
    a.SetEnabled(one.hash, false);
    Check(aCatalog == a.CatalogSnapshot() && !mm_vmm_package_catalog_at(aCatalog, 1)->enabled);
    b.SetEnabled(two.hash, true);
    StudioV3dmm::Store current(legacy);
    Check(current.Entries()[0].enabled && !current.Entries()[1].enabled);
    // Missing/corrupt unrelated packages do not block metadata or a used package.
    Write(legacy / two.hash / "package.vxp", "broken");
    StudioV3dmm::Store unrelated(legacy);
    Check(unrelated.Entries().size() == 2 && unrelated.Resolve(one.hash).name == "One");
    Reject([&] { unrelated.Resolve(two.hash); });
    // A changed used file invalidates the persisted verification fingerprint.
    const auto member = unrelated.Resolve(one.hash).MemberPath("fixture.3cn");
    const auto original = Read(member);
    const auto stamp = fs::last_write_time(member);
    auto changed = original;
    changed.back() ^= 1;
    Write(member, changed);
    fs::last_write_time(member, stamp + std::chrono::seconds(2));
    Reject([&] { unrelated.Resolve(one.hash); });
    Write(member, original);
    unrelated.Resolve(one.hash);
    // Explicit verification also detects edits with preserved size/timestamp.
    const auto verifiedStamp = fs::last_write_time(member);
    Write(member, changed);
    fs::last_write_time(member, verifiedStamp);
    Reject([&] { unrelated.Resolve(one.hash, true); });
    Write(member, original);
    unrelated.Resolve(one.hash, true);
    // Reject ambiguous installed names and leave the catalog unchanged.
    Zip(root / "conflict.vxp", root / "content.3cn", "extra.3cn", {}, "One");
    Reject([&] { store.Install(V::WholeFile(root / "conflict.vxp")); });
    Check(StudioV3dmm::Store(store.Root()).Entries().size() == 2);
    // A failed migration rolls back; correcting its input permits a clean retry.
    const auto retry = root / "retry";
    fs::create_directory(retry);
    fs::create_directory(retry / one.hash);
    for (const auto &file : fs::directory_iterator(one.archive.parent_path()))
        fs::copy_file(file.path(), retry / one.hash / file.path().filename());
    const auto row = "{\"hash\":\"" + one.hash + "\",\"enabled\":true}";
    Write(retry / "catalog.json", "[" + row + "," + row + "]");
    Reject([&] { StudioV3dmm::Store bad(retry); });
    Write(retry / "catalog.json", "[" + row.substr(0, row.size() - 1) + ",\"unused\":\"\\ud800\"}]");
    Reject([&] { StudioV3dmm::Store bad(retry); });
    Write(retry / "catalog.json", "\xef\xbb\xbf[{\"hash\":0,\"ha\\u0073h\":\"" + one.hash +
          "\",\"enabled\":false,\"en\\u0061bled\":true,\"unused\":\"\\ud83d\\ude00\\u0000\"}]");
    const auto retried = StudioV3dmm::Store(retry).Resolve(one.hash);
    Check(retried.name == "One" && retried.enabled);
    const auto repair = root / "repair";
    fs::create_directory(repair);
    fs::create_directory(repair / one.hash);
    for (const auto &file : fs::directory_iterator(one.archive.parent_path()))
        if (file.path().filename() != "content.json")
            fs::copy_file(file.path(), repair / one.hash / file.path().filename());
    const auto absentRow = "{\"hash\":\"" + two.hash + "\",\"enabled\":false}";
    Write(repair / "catalog.json", "[" + absentRow + "," + row + "]");
    auto nativeRepair = StudioV3dmm::OpenInstalledCatalog(repair);
    const auto *nativeSnapshot = mm_vxp_installed_catalog_entries(nativeRepair.get());
    const MMVxpInstallServices nativeServices{};
    MMVxpCatalogResult nativeResult;
    StudioV3dmm::InstalledMembers nativeMembers(mm_vxp_installed_catalog_resolve(nativeRepair.get(), one.hash.c_str(),
        0, &nativeServices, nullptr, &nativeResult), mm_vxp_installed_members_close);
    Check(!nativeMembers && nativeResult.status != MM_VXP_INSTALL_OK);
    StudioV3dmm::Store incomplete(repair);
    const auto *repairCatalog = incomplete.CatalogSnapshot();
    Check(incomplete.Entries().size() == 2 && incomplete.Entries()[0].name == two.hash &&
          !incomplete.Entries()[0].error.empty() && !incomplete.Entries()[0].enabled);
    const auto diagnostic = incomplete.Entries()[1].error;
    Check(incomplete.Entries()[1].name == "One" && incomplete.Entries()[1].shortName == one.shortName &&
          !diagnostic.empty() && incomplete.Entries()[1].enabled);
    Reject([&] { incomplete.Resolve(one.hash); });
    fs::copy_file(one.archive.parent_path() / "content.json", repair / one.hash / "content.json");
    const auto repairMember = repair / one.hash / one.MemberPath("fixture.3cn").filename();
    const auto originalRepairMember = Read(repairMember);
    auto damagedRepairMember = originalRepairMember;
    damagedRepairMember.back() ^= 1;
    Write(repairMember, damagedRepairMember);
    Reject([&] { incomplete.Resolve(one.hash); });
    StudioV3dmm::Store updated(repair);
    Check(updated.Entries()[1].error == diagnostic && updated.Entries()[1].MemberCount() == 0);
    updated.SetEnabled(one.hash, false);
    Write(repairMember, originalRepairMember);
    nativeMembers.reset(mm_vxp_installed_catalog_resolve(nativeRepair.get(),
        mm_vmm_package_catalog_at(nativeSnapshot, 1)->id, 0, &nativeServices, nullptr, &nativeResult));
    Check(nativeMembers && nativeResult.status == MM_VXP_INSTALL_OK && nativeResult.refreshed &&
          nativeSnapshot == mm_vxp_installed_catalog_entries(nativeRepair.get()) &&
          !mm_vmm_package_catalog_at(nativeSnapshot, 1)->enabled);
    nativeRepair.reset();
    const auto *nativeMember = mm_vxp_files_find(mm_vxp_installed_members_files(nativeMembers.get()), "fixture.3cn");
    Check(nativeMember && Read(fs::u8path(mm_vxp_installed_members_directory(nativeMembers.get())) /
                              fs::u8path(nativeMember->filename)) == originalRepairMember);
    const auto repaired = incomplete.Resolve(incomplete.Entries()[1].hash);
    Check(repaired.MemberCount() == 2 && repaired.author == one.author && !repaired.enabled &&
          incomplete.Entries()[0].hash == two.hash && incomplete.Entries()[1].error.empty());
    Check(repairCatalog == incomplete.CatalogSnapshot() &&
          mm_vmm_package_catalog_at(repairCatalog, 1)->short_name == one.shortName &&
          !mm_vmm_package_catalog_at(repairCatalog, 1)->enabled);

    // Retry after publication stopped between the directory rename and the SQLite write.
    const auto orphan = root / "orphan";
    StudioV3dmm::Store interrupted(orphan);
    const auto published = orphan / one.hash;
    fs::copy(one.archive.parent_path(), published, fs::copy_options::recursive);
    const auto cachedMember = published / one.MemberPath("fixture.3cn").filename();
    const auto goodMember = Read(cachedMember);
    auto invalidMember = goodMember;
    invalidMember.back() ^= 1;
    Write(cachedMember, invalidMember);
    Write(published / "keep.txt", "unrelated");
    Reject([&] { interrupted.Install(V::WholeFile(root / "one.vxp")); });
    Check(interrupted.Entries().empty() && Read(cachedMember) == invalidMember);
    Write(cachedMember, goodMember);
    const auto manifestPath = published / "content.json";
    const auto manifest = Read(manifestPath);
    const auto leaf = cachedMember.filename().u8string();
    const auto fileRow = mm_vxp_files_find(one.files.get(), "fixture.3cn");
    Check(fileRow && leaf.front() >= '0' && leaf.front() <= '9');
    const auto duplicate = manifest.substr(0, manifest.rfind('}')) + ",\"" + leaf + "\":false";
    Write(manifestPath, duplicate + "}");
    Reject([&] { interrupted.Install(V::WholeFile(root / "one.vxp")); });
    Check(interrupted.Entries().empty());
    Write(manifestPath, duplicate + ",\"\\u003" + leaf + "\":\"" + fileRow->hash + "\"}");
    const auto adopted = interrupted.Install(V::WholeFile(root / "one.vxp"));
    Check(adopted.hash == one.hash && adopted.archive == published / "package.vxp" &&
          Read(adopted.MemberPath("fixture.3cn")) == goodMember && Read(published / "keep.txt") == "unrelated");
    for (const auto &file : fs::directory_iterator(orphan))
        Check(file.path().filename().u8string().find(".pending-") != 0);
}
void ArchiveTests(const fs::path &root)
{
    fs::create_directories(root);
    const auto content = root / "content.3cn", empty = root / "empty.3th", broken = root / "broken.3th";
    const auto invalidPacked = root / "bad-packed.3cn";
    Fixture(content, false, true);
    Fixture(empty, true);
    const auto thumbnails = Read(empty);
    Write(broken, thumbnails.substr(0, thumbnails.size() - 1));
    auto packed = Read(content);
    const auto packedHeader = packed.find("KCD", 128);
    Check(packedHeader != std::string::npos && packed.size() - packedHeader > 8);
    packed[packedHeader + 4] = char(0x7f);
    Write(invalidPacked, packed);

    const auto package = root / "archive.vxp";
    StudioV3dmm::Store store(root / "store");
    Zip(package, empty, {}, {}, "Empty content", content);
    Reject([&] { store.Install(V::WholeFile(package)); });
    Zip(package, content, {}, {}, "Truncated thumbnails", broken);
    Reject([&] { store.Install(V::WholeFile(package)); });
    Zip(package, invalidPacked, {}, {}, "Invalid packed length", empty);
    Reject([&] { store.Install(V::WholeFile(package)); });
    Check(store.Entries().empty());

    Zip(package, content, {}, {}, "Empty thumbnails", empty);
    const auto installed = store.Install(V::WholeFile(package));
    Check(Read(installed.MemberPath("fixture.3th")) == thumbnails);
}
void Tests(const fs::path &root)
{
    DuplicateTests(root);
    ArchiveTests(root / "chunk-archives");
    Fixture(root / "fixture.3mm");
    Zip(root / "fixture.vxp", root / "fixture.3mm");
    auto package = V::ReadPackage(V::WholeFile(root / "fixture.vxp"));
    Check(package.name == "Synthetic VXP" && package.metadata.at("unknown") == "retained");
    auto archive = V::WholeFile(root / "fixture.vxp");
    StudioBundleTest(root, package.name, archive);
    V::WriteBundle(V::WholeFile(root / "fixture.3mm"), {{"3dmm", {}}, {package.name, archive}, {"Doraemon", {}}},
                   root / "fixture.vmm");
    auto bundle = V::ReadBundle(root / "fixture.vmm");
    Check(bundle.DependencyCount() == 3 && bundle.DependencyAt(2).archive.length == 0);
    const auto embedded = bundle.DependencyAt(1);
    Check(V::ReadPackage(embedded.archive).name == package.name);
    V::Copy(bundle.movie, root / "inner.3mm");
    Check(Read(root / "inner.3mm") == Read(root / "fixture.3mm"));
    fs::create_directory(root / "extract");
    auto files = V::Materialize(embedded.archive, root / "extract");
    Check(files.size() == 2 && Read(files.at("fixture.3cn")) == Read(root / "fixture.3mm"));
    const auto collision = root / fs::u8path(u8"extraction-\u03a9");
    fs::create_directory(collision);
    const auto occupied = collision / files.at("fixture.3th").filename();
    Write(occupied, "existing thumbnails");
    Reject([&] { V::Materialize(embedded.archive, collision); });
    Check(Read(occupied) == "existing thumbnails" && std::distance(fs::directory_iterator(collision), fs::directory_iterator()) == 1);
    auto original = Read(root / "fixture.vmm");
    MovieAdmissionTest(root, original, Read(root / "fixture.3mm"));
    Check(!V::ProbeBundle(root / "missing.vmm"));
    Reject([&] { V::ReadBundle(root / "missing.vmm"); });
    Check(!V::ProbeBundle(root / "fixture.3mm"));
    Reject([&] { V::ReadBundle(root / "fixture.3mm"); });
    Write(root / "bundled.3mm", original);
    auto detected = V::ProbeBundle(root / "bundled.3mm");
    Check(detected && detected->DependencyCount() == bundle.DependencyCount() &&
          detected->DependencyAt(1).name == embedded.name &&
          detected->movie.offset == bundle.movie.offset && detected->movie.length == bundle.movie.length);
    MMVmmFileBundle native{};
    Check(mm_vmm_open_retained_file((root / "bundled.3mm").u8string().c_str(), 10000, 0, &native) == MM_VMM_OK);
    MMVmmSourceRange nativeMovie{}, nativeArchive{};
    Check(mm_vmm_source_open_range(native.source, native.ranges.movie_offset, native.ranges.movie_length,
                                   &nativeMovie) == MM_VMM_OK);
    mm_vmm_source_close(native.source);
    const auto *nativeRow = mm_vmm_dependency_list_at(native.ranges.dependencies, 1);
    Check(nativeRow && mm_vmm_source_open_range(static_cast<MMVmmSource *>(nativeRow->archive),
                                               nativeRow->archive_offset, nativeRow->archive_length,
                                               &nativeArchive) == MM_VMM_OK);
    auto retainedPackage = V::ReadRetainedPackage(*nativeRow);
    mm_vmm_dependency_list_close(native.ranges.dependencies);
    const auto renamed = root / "renamed-bundle";
    fs::rename(root / "bundled.3mm", renamed);
    Write(root / "bundled.3mm", std::string(original.size(), '\0'));
    Check(!V::ProbeBundle(root / "bundled.3mm"));
    Check(V::ReadPackage(detected->DependencyAt(1).archive).name == package.name);
    V::Copy(detected->movie, root / "retained-inner.3mm");
    const auto movieBytes = Read(root / "fixture.3mm"), vxpBytes = Read(root / "fixture.vxp");
    PrivateWorkspaceTest(root, *retainedPackage, movieBytes);
    Check(Read(root / "retained-inner.3mm") == movieBytes);
    const auto nativeMovieReader = mm_vmm_source_range_reader(&nativeMovie);
    const auto nativeArchiveReader = mm_vmm_source_range_reader(&nativeArchive);
    const auto nativeMoviePath = root / "native-retained.3mm", nativeArchivePath = root / "native-retained.vxp";
    Check(mm_vmm_copy_file(nativeMoviePath.u8string().c_str(), &nativeMovieReader) == MM_VMM_OK &&
          Read(nativeMoviePath) == movieBytes);
    Check(mm_vmm_copy_file(nativeArchivePath.u8string().c_str(), &nativeArchiveReader) == MM_VMM_OK &&
          Read(nativeArchivePath) == vxpBytes);
    mm_vmm_source_range_close(&nativeMovie);
    mm_vmm_source_range_close(&nativeArchive);
    fs::create_directory(root / "retained-extract");
    const auto retainedFiles = V::Materialize(detected->DependencyAt(1).archive, root / "retained-extract");
    Check(Read(retainedFiles.at("fixture.3cn")) == movieBytes);
    V::WriteBundle(detected->movie, *detected->dependencies, root / "retained-roundtrip.vmm");
    Check(Read(root / "retained-roundtrip.vmm") == original);
    Write(root / "original.vxp", vxpBytes);
    const auto retainedArchive = V::WholeFile(root / "original.vxp");
    V::SaveAtomically(root / "original.vxp", [&](const fs::path &candidate) {
        Write(candidate, std::string(vxpBytes.size(), '\0'));
    });
    Check(V::ReadPackage(retainedArchive).name == package.name);
    Reject([&] { V::ReadPackage(V::WholeFile(root / "original.vxp")); });
    WideBundleTest(root, vxpBytes, movieBytes, package.name);
    Write(root / "bad.vmm", original.substr(0, original.size() - bundle.movie.length));
    Reject([&] { V::ReadBundle(root / "bad.vmm"); });
    Reject([&] { V::ProbeBundle(root / "bad.vmm"); });
    auto corrupt = original;
    corrupt[std::size_t(embedded.archive.offset) - 2] = 0;
    Write(root / "bad.vmm", corrupt);
    Reject([&] { V::ReadBundle(root / "bad.vmm"); });
    V::Limits small;
    small.memberBytes = 1;
    Reject([&] { V::ReadPackage(archive, small); });
    Zip(root / "unsafe.vxp", root / "fixture.3mm", "../escaped.3cn");
    const auto unsafe = V::WholeFile(root / "unsafe.vxp");
    const auto badMember = std::string(mm_vxp_error(MM_VXP_UNSAFE_MEMBER)) + ": ../escaped.3cn";
    Reject([&] { V::ReadPackage(unsafe); }, badMember);
    const auto rejectedStoryboard = root / "rejected-storyboard.vmm";
    const std::vector<V::Dependency> malformed{{"3dmm", {}}, {"Unsafe package", unsafe}};
    Reject([&] { V::WriteStoryboardBundle(bundle.movie, malformed, {package.name, archive}, rejectedStoryboard); },
           badMember);
    Check(!fs::exists(rejectedStoryboard));
    Check(!fs::exists(root / "escaped.3cn"));
    Zip(root / "duplicate.vxp", root / "fixture.3mm", "FIXTURE.3CN");
    Reject([&] { V::ReadPackage(V::WholeFile(root / "duplicate.vxp")); });
    Zip(root / "identical.vxp", root / "fixture.3mm", "fixture.3cn");
    Check(V::ReadPackage(V::WholeFile(root / "identical.vxp")).members.size() == 3);
    StudioV3dmm::Store duplicateStore(root / "duplicate-store");
    duplicateStore.Install(V::WholeFile(root / "identical.vxp"));
    StudioV3dmm::Store duplicateReopened(root / "duplicate-store");
    Check(duplicateReopened.Entries().size() == 1 && duplicateReopened.Entries().front().MemberCount() == 2);
    Zip(root / "override.vxp", root / "fixture.3mm", {}, "RegID=27\r\n");
    Reject([&] { V::ReadPackage(V::WholeFile(root / "override.vxp")); });
    Zip(root / "legacy.vxp", root / "fixture.3mm", "caf\xe9.3cn");
    auto legacy = V::ReadPackage(V::WholeFile(root / "legacy.vxp"));
    Check(legacy.members.back().name == "caf\xe9.3cn");
    // Corrupt the thumbnail CRC, leaving the CFG and first extracted member readable.
    auto damaged = Read(root / "fixture.vxp");
    auto central = damaged.find(std::string("PK\1\2", 4));
    central = damaged.find(std::string("PK\1\2", 4), central + 4);
    central = damaged.find(std::string("PK\1\2", 4), central + 4);
    Check(central != std::string::npos && central + 16 < damaged.size());
    damaged[central + 16] ^= 1;
    Write(root / "crc.vxp", damaged);
    fs::create_directory(root / "crc-extract");
    Reject([&] { V::Materialize(V::WholeFile(root / "crc.vxp"), root / "crc-extract"); });
    Check(fs::is_empty(root / "crc-extract"));
    {
        auto damagedDependencies = V::CreateDependencies();
        V::AppendDependency(*damagedDependencies, package.name, V::WholeFile(root / "crc.vxp"));
        auto damagedPackage = V::ReadRetainedPackage(*mm_vmm_dependency_list_at(damagedDependencies.get(), 0));
        auto work = V::CreateWorkingFiles(root / "crc-extract", "package-test-");
        const auto workspace = fs::u8path(mm_vmm_work_directory(work.get()));
        int reported = 0;
        const auto countClosed = [](void *context, const MMVxpMember *, const char *) -> int {
            ++*static_cast<int *>(context);
            return 1;
        };
        Check(mm_vmm_work_stage_package(work.get(), 0, damagedPackage.get(), countClosed, &reported) ==
              MM_VXP_OUTPUT_EXTRACT && reported == 1 && fs::is_empty(workspace));

        MMVmmStagedPackage previous{};
        Check(mm_vmm_work_stage_package_catalog(work.get(), 1, retainedPackage.get(), &previous) == MM_VXP_OK);
        const auto *previousContent = mm_vxp_files_find(previous.files, "fixture.3cn");
        Check(previousContent != nullptr);
        const auto previousPath = fs::u8path(previous.directory) / fs::u8path(previousContent->filename);
        MMVmmStagedPackage output = previous;
        Check(mm_vmm_work_stage_package_catalog(work.get(), 0, damagedPackage.get(), &output) ==
              MM_VXP_OUTPUT_EXTRACT && output.directory == previous.directory && output.files == previous.files &&
              !fs::exists(workspace / "package-0") && Read(previousPath) == movieBytes);
        Check(mm_vmm_work_stage_package_catalog(work.get(), 0, retainedPackage.get(), &output) == MM_VXP_OK &&
              fs::u8path(output.directory) == workspace / "package-0" && mm_vxp_files_count(output.files) == 2);
    }
    Check(fs::is_empty(root / "crc-extract"));
    {
        auto work = V::CreateWorkingFiles(root / "crc-extract", "resolve-test-");
        const auto workspace = fs::u8path(mm_vmm_work_directory(work.get()));
        MM::Content::Vfs filesystem;
        const auto mountPackages = [&](const MMVmmDependencyList &dependencies, MMVxpLazyCatalog *catalog = nullptr,
                                       const char *directory = nullptr) {
            MMVxpPrivateAdmission admission{filesystem.Handle(), catalog, directory, nullptr};
            if (mm_vxp_admit_private_packages(&admission, &dependencies, work.get()) != MM_VMM_OK)
                StudioV3dmm::ThrowDiagnostic(admission.diagnostic);
        };
        const auto resolve = [&](const char *name, const V::Range &source) {
            auto dependencies = V::CreateDependencies();
            V::AppendDependency(*dependencies, name, source);
            mountPackages(*dependencies);
        };
        Reject([&] { resolve("Wrong package", V::WholeFile(root / "fixture.vxp")); },
               "Embedded VXP name does not match its VMM dependency");
        Check(fs::is_empty(workspace));
        Reject([&] { resolve(package.name.c_str(), unsafe); }, badMember);
        Check(fs::is_empty(workspace));
        Reject([&] { resolve(package.name.c_str(), V::WholeFile(root / "crc.vxp")); },
               mm_vxp_error(MM_VXP_OUTPUT_EXTRACT));
        Check(fs::is_empty(workspace));
        resolve(package.name.c_str(), V::WholeFile(root / "fixture.vxp"));
        const auto mounted = filesystem.Resolve("v3dmm", "fixture.3cn");
        Check(mounted.parent_path() == workspace / "package-0" && Read(mounted) == movieBytes);

        auto dependencies = V::CreateDependencies();
        Check(mm_vmm_dependency_list_add_library(dependencies.get(), "Localized/Nickelodeon"));
        V::AppendDependency(*dependencies, package.name, V::WholeFile(root / "fixture.vxp"));
        V::AppendDependency(*dependencies, package.name, V::WholeFile(root / "crc.vxp"));
        const auto mount = [&] { mountPackages(*dependencies); };
        Reject(mount, "This VMM requires an unavailable or disabled library: Localized/Nickelodeon");
        filesystem.Mount("n3dmmexp", {{"stock.3cn", root / "fixture.3mm"}});
        const auto checkPreserved = [&] {
            Check(!fs::exists(workspace / "package-1") && !fs::exists(workspace / "package-2") &&
                  filesystem.Resolve("v3dmm", "fixture.3cn") == mounted && Read(mounted) == movieBytes);
        };
        Reject(mount, mm_vxp_error(MM_VXP_OUTPUT_EXTRACT));
        checkPreserved();

        const auto lower = root / "lower.vxp", upper = root / "upper.vxp";
        Zip(lower, root / "fixture.3mm", "mixed.3cn", {}, "Lower");
        Zip(upper, root / "fixture.3mm", "Mixed.3cn", {}, "Upper");
        mm_vmm_dependency_list_truncate(dependencies.get(), 1);
        V::AppendDependency(*dependencies, "Lower", V::WholeFile(lower));
        V::AppendDependency(*dependencies, "Upper", V::WholeFile(upper));
        Reject(mount, "Content mounts have ambiguous filename casing in v3dmm");
        checkPreserved();

        StudioV3dmm::Store privateStore(root / "private-store");
        const auto installed = privateStore.Install(V::WholeFile(lower));
        const auto cached = installed.MemberPath("mixed.3cn");
        const auto cachedBytes = Read(cached);
        const auto stamp = fs::last_write_time(cached);
        auto corrupt = cachedBytes;
        corrupt.back() ^= 1;
        Write(cached, corrupt);
        fs::last_write_time(cached, stamp + std::chrono::seconds(2));
        struct LazyCatalog
        {
            MMVxpLazyCatalog native{};
            ~LazyCatalog() { mm_vxp_lazy_catalog_close(&native); }
        } catalog;
        const auto directory = privateStore.Root().u8string();
        mm_vmm_dependency_list_truncate(dependencies.get(), 1);
        V::AppendDependency(*dependencies, package.name, V::WholeFile(root / "fixture.vxp"));
        V::AppendDependency(*dependencies, "Lower", V::WholeFile(lower));
        const auto mountMixed = [&] { mountPackages(*dependencies, &catalog.native, directory.c_str()); };
        Reject(mountMixed, "Installed VXP content has changed: " +
            cached.parent_path().u8string() + "/" + cached.filename().u8string());
        const auto *opened = catalog.native.catalog;
        Check(opened != nullptr);
        checkPreserved();

        Write(cached, cachedBytes);
        mountMixed();
        Check(catalog.native.catalog == opened);
        mm_vxp_lazy_catalog_close(&catalog.native);
        const auto next = filesystem.Resolve("v3dmm", "fixture.3cn");
        Check(next.parent_path() == workspace / "package-1" && Read(next) == movieBytes && Read(mounted) == movieBytes);
        Check(!fs::exists(workspace / "package-2") &&
              filesystem.Resolve("v3dmm", "mixed.3cn") == cached && Read(cached) == cachedBytes);
    }
    Check(fs::is_empty(root / "crc-extract"));
    StudioV3dmm::Store crcStore(root / "crc-store");
    Reject([&] { crcStore.Install(V::WholeFile(root / "crc.vxp")); });
    Check(crcStore.Entries().empty());
    for (const auto &file : fs::directory_iterator(root / "crc-store"))
        Check(file.is_regular_file() && file.path().filename().u8string().find("catalog.sqlite3") == 0);
    const auto roundtrip = root / fs::u8path(u8"roundtrip-\u03a9.vmm");
    V::WriteBundle(bundle.movie, *bundle.dependencies, roundtrip);
    Check(Read(roundtrip) == original);
    StudioV3dmm::Store store(root / "store");
    auto entry = store.Install(embedded.archive);
    Check(entry.name == package.name && store.Entries().size() == 1);
    Check(Read(entry.archive) == Read(root / "fixture.vxp"));
    store.Install(archive);
    Check(store.Entries().size() == 1);
    store.SetEnabled(entry.hash, false);
    StudioV3dmm::Store reopened(root / "store");
    Check(reopened.Entries().size() == 1 && !reopened.Entries().front().enabled);
    const auto member = entry.MemberPath("fixture.3cn");
    auto changed = Read(member);
    changed.back() ^= 1;
    Write(member, changed);
    StudioV3dmm::Store altered(root / "store");
    Check(altered.Entries().size() == 1); // Listing does not read unused package content.
    Reject([&] { altered.Resolve(entry.hash); });
    auto failed = root / "bad-publication";
    fs::create_directory(failed);
    Write(root / "candidate", "new data");
    Reject([&] { V::Publish(root / "candidate", failed); });
    Check(fs::is_directory(failed) && Read(root / "candidate") == "new data");
    const auto destination = root / "published.vmm";
    Write(destination, "previous data");
    fs::path stage;
    bool emptyCandidate = false;
    Reject([&] { V::SaveAtomically(destination, [&](const fs::path &candidate) {
        stage = candidate.parent_path();
        emptyCandidate = stage.parent_path() == root && fs::is_directory(stage) && !fs::exists(candidate);
        Write(candidate, "partial data");
        throw std::runtime_error("Incomplete movie");
    }); });
    Check(emptyCandidate && !fs::exists(stage) && Read(destination) == "previous data");
    struct BundleFailure
    {
        fs::path directory;
        bool wroteBoth = false;
    } interrupted;
    const auto result = mm_native_movie_publish_utf8(destination.u8string().c_str(), &interrupted,
        [](void *p, const char *candidate, const char *inner) noexcept -> int {
            auto &attempt = *static_cast<BundleFailure *>(p);
            try
            {
                attempt.directory = fs::u8path(inner).parent_path();
                Write(fs::u8path(inner), "staged native movie");
                Write(fs::u8path(candidate), "partial bundle");
                attempt.wroteBoth = true;
            }
            catch (...) {}
            return 0;
        });
    Check(result == MM_MOVIE_PUBLISH_WRITE_FAILED && interrupted.wroteBoth && !fs::exists(interrupted.directory) &&
          Read(destination) == "previous data");
    stage.clear();
    Reject([&] { V::SaveAtomically(failed, [&](const fs::path &candidate) {
        stage = candidate.parent_path();
        Write(candidate, "complete movie");
    }); });
    Check(!stage.empty() && !fs::exists(stage) && fs::is_directory(failed));
    V::SaveAtomically(destination, [&](const fs::path &candidate) {
        stage = candidate.parent_path();
        V::WriteBundle(bundle.movie, *bundle.dependencies, candidate);
    });
    Check(!fs::exists(stage) && Read(destination) == original);
    Check(Read(root / "fixture.vmm") == original);
}
int main(int argc, char **argv)
{
    try
    {
        if (argc == 3 && std::string(argv[1]) == "--inspect")
        {
            auto bundle = V::ReadBundle(fs::u8path(argv[2]));
            unsigned embedded = 0;
            const auto count = bundle.DependencyCount();
            for (std::size_t slot = 0; slot < count; ++slot)
            {
                const auto dependency = bundle.DependencyAt(slot);
                if (dependency.archive.length)
                {
                    V::ReadPackage(dependency.archive);
                    ++embedded;
                }
            }
            std::cout << "dependencies=" << count << " embedded=" << embedded
                      << " movie_offset=" << bundle.movie.offset << " movie_bytes=" << bundle.movie.length << '\n';
            return 0;
        }
        if (argc == 4 && std::string(argv[1]) == "--materialize")
        {
            fs::create_directories(fs::u8path(argv[3]));
            auto files = V::Materialize(V::WholeFile(fs::u8path(argv[2])), fs::u8path(argv[3]));
            std::cout << "Name\t" << V::ReadPackage(V::WholeFile(fs::u8path(argv[2]))).name << '\n';
            for (const auto &file : files)
                std::cout << file.first << '\t' << file.second.u8string() << '\n';
            return 0;
        }
        auto parent = fs::absolute(argc > 1 ? argv[1] : "tmp/v3dmm-unit");
        fs::create_directories(parent);
        auto root = parent / ("run-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directory(root);
        CopyTests(root);
        NativeMovieStageTests(root);
        FailedBundleOutputTests(root);
        Tests(root);
        CatalogTests(root / "catalog-checks");
        std::cout << "V3DMM format/store tests passed: " << root << '\n';
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
