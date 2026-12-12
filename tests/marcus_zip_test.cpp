#include "movie_input.h"
#include "movie_fonts.h"
#include "movie_browser_worker.h"
#include "movie_browser_host.h"
#include "content.h"
#include "live_edits.h"
#include "mm/v3dmm.h"
#include "font_freetype.h"
#include <SDL3/SDL.h>
#include <miniz.h>
#include <chrono>
#include <tuple>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <functional>
#include <iostream>
#include <set>
#include <stdexcept>
#include <vector>

namespace fs = std::filesystem;
namespace V = MM::V3dmm;
void Check(bool value, int line)
{
    if (!value)
        throw std::runtime_error("ZIP check failed at line " + std::to_string(line));
}
#define CHECK(value) Check((value), __LINE__)

class MovieInput
{
    std::unique_ptr<MarcusMovieInput, decltype(&marcus_input_destroy)> input{marcus_input_create(), marcus_input_destroy};

    struct Cancellation
    {
        const std::function<bool()> &check;
        std::exception_ptr failure;
        static int Poll(void *p) noexcept
        {
            auto &cancellation = *static_cast<Cancellation *>(p);
            try { return cancellation.check && cancellation.check(); }
            catch (...) { cancellation.failure = std::current_exception(); return 1; }
        }
    };

    void Result(bool ok, const Cancellation &cancellation) const
    {
        if (cancellation.failure) std::rethrow_exception(cancellation.failure);
        if (!ok) throw std::runtime_error(marcus_input_error(input.get()));
    }

  public:
    void Open(const std::string &path, const std::function<bool()> &cancelled = {})
    {
        Cancellation context{cancelled, {}};
        Result(marcus_input_open_cancelled(input.get(), path.c_str(), &context, Cancellation::Poll), context);
    }
    int Count() const { return marcus_input_count(input.get()); }
    MarcusMovieEntry Entry(int index) const
    {
        MarcusMovieEntry entry{};
        CHECK(marcus_input_entry(input.get(), index, &entry));
        return entry;
    }
    MarcusFileRef Materialize(int index, const std::function<bool()> &cancelled = {})
    {
        Cancellation context{cancelled, {}};
        MarcusFileRef file(marcus_input_materialize(input.get(), index, &context, Cancellation::Poll), marcus_file_lease_release);
        Result(bool(file), context);
        return file;
    }
    void KeepPrepared(const MarcusFileRef &file) { marcus_input_keep_prepared(input.get(), file.get()); }
};

fs::path MoviePath(const MarcusFileRef &file) { return fs::u8path(marcus_file_lease_path(file.get())); }

std::string Read(const fs::path &path)
{
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    CHECK(bool(input) && input.tellg() >= 0);
    std::string bytes(static_cast<std::size_t>(input.tellg()), '\0');
    input.seekg(0);
    if (!bytes.empty())
        input.read(&bytes[0], static_cast<std::streamsize>(bytes.size()));
    CHECK(bool(input));
    return bytes;
}
void Write(const fs::path &path, const std::string &bytes)
{
    std::ofstream output(path, std::ios::binary);
    output.write(bytes.data(), bytes.size());
    CHECK(bool(output));
}
void Zip(const fs::path &path, const std::vector<std::pair<std::string, std::string>> &members, int level = 6)
{
    mz_zip_archive zip = {};
    CHECK(mz_zip_writer_init_heap(&zip, 0, 0));
    for (const auto &member : members)
        CHECK(mz_zip_writer_add_mem(&zip, member.first.c_str(), member.second.data(), member.second.size(), level));
    void *bytes = nullptr;
    std::size_t length = 0;
    CHECK(mz_zip_writer_finalize_heap_archive(&zip, &bytes, &length));
    Write(path, std::string(static_cast<char *>(bytes), length));
    mz_free(bytes);
    mz_zip_writer_end(&zip);
}
std::set<fs::path> TemporaryMovies()
{
    std::set<fs::path> result;
    for (const auto &entry : fs::directory_iterator(fs::temp_directory_path()))
        if (entry.path().filename().u8string().find("marcus-movie-") == 0)
            result.insert(entry.path());
    return result;
}
void Rejected(const fs::path &path)
{
    const auto before = Read(path);
    const auto directories = TemporaryMovies();
    bool rejected = false;
    try
    {
        MovieInput input;
        input.Open(path.u8string());
        input.Materialize(0);
    }
    catch (const std::exception &)
    {
        rejected = true;
    }
    if (!rejected || Read(path) != before || TemporaryMovies() != directories)
        std::cerr << "Rejected ZIP invariant failed: " << path.u8string() << ", rejected=" << rejected << '\n';
    CHECK(rejected && Read(path) == before && TemporaryMovies() == directories);
}
void Environment(const char *name, const std::string &value)
{
#ifdef _WIN32
    CHECK(_wputenv_s(fs::u8path(name).c_str(), fs::u8path(value).c_str()) == 0);
#else
    CHECK(setenv(name, value.c_str(), 1) == 0);
#endif
}

void BrowserJobs(const fs::path &archive)
{
    std::unique_ptr<MarcusBrowserWorker, decltype(&marcus_browser_worker_destroy)> worker(
        marcus_browser_worker_create(), marcus_browser_worker_destroy);
    CHECK(bool(worker));
    const auto poll = [](const auto &take) {
        int status;
        const auto deadline = SDL_GetTicks() + 5000;
        while (!(status = take()) && SDL_GetTicks() < deadline) SDL_Delay(1);
        return status;
    };
    const auto path = archive.u8string();
    auto recentPath = path;
    std::string member = "sub folder/Movie.3MM";
    const MarcusBrowserRecent recent{recentPath.data(), member.data()};
    CHECK(marcus_browser_worker_list(worker.get(), path.c_str(), nullptr, 0));
    CHECK(marcus_browser_worker_list(worker.get(), "", &recent, 1));
    recentPath[0] = member[0] = '!';

    MarcusBrowserFile missing{};
    missing.path = path.c_str();
    missing.member = "missing.3mm";
    CHECK(marcus_browser_worker_prepare(worker.get(), &missing, 1, MARCUS_BROWSER_OPEN, "", ""));
    marcus_browser_worker_cancel(worker.get(), 0);
    MarcusBrowserListing *listing = nullptr;
    CHECK(poll([&] { return marcus_browser_worker_take_listing(worker.get(), &listing); }) == 1);
    std::unique_ptr<MarcusBrowserListing, decltype(&marcus_browser_listing_destroy)> owner(listing,
                                                                                           marcus_browser_listing_destroy);
    CHECK(!*marcus_browser_listing_path(listing) && marcus_browser_listing_count(listing) == 1);
    MarcusBrowserFile file{};
    marcus_browser_listing_file(listing, 0, &file);
    CHECK(path == file.path && std::string(file.member) == "sub folder/Movie.3MM" && file.entry == -1);
    CHECK(std::string(file.name) == "sub folder/Movie.3MM  |  one.zip" && std::string(file.basename) == "one.zip");
    CHECK(file.bytes == fs::file_size(archive) && file.modified_high == 0x80000000UL && !file.modified_low);
    MarcusBrowserResult *result = nullptr;
    CHECK(!marcus_browser_worker_take_result(worker.get(), &result) && !result);

    CHECK(marcus_browser_worker_prepare(worker.get(), &missing, 4, MARCUS_BROWSER_OPEN, "", ""));
    file.entry = 8;
    CHECK(marcus_browser_worker_prepare(worker.get(), &file, 7, MARCUS_BROWSER_OPEN, "", ""));
    owner.reset();
    CHECK(poll([&] { return marcus_browser_worker_take_result(worker.get(), &result); }) == 1);
    std::unique_ptr<MarcusBrowserResult, decltype(&marcus_browser_result_destroy)> mediaOwner(result,
                                                                                            marcus_browser_result_destroy);
    MarcusBrowserMedia media{};
    marcus_browser_result_media(result, &media);
    CHECK(path == media.path && media.row == 7 && media.entry == 0 && media.operation == MARCUS_BROWSER_OPEN && !*media.error);
    std::unique_ptr<MarcusMovieInput, decltype(&marcus_input_destroy)> input(marcus_browser_result_take_input(result),
                                                                           marcus_input_destroy);
    const auto prepared = TemporaryMovies();
    CHECK(bool(input));
    MarcusFileRef selected(marcus_input_materialize(input.get(), media.entry, nullptr, nullptr), marcus_file_lease_release);
    CHECK(bool(selected) && prepared.count(MoviePath(selected).parent_path()) && Read(MoviePath(selected)) == "CHN2one");
    CHECK(!marcus_browser_worker_take_result(worker.get(), &result) && !result);

    CHECK(marcus_browser_worker_prepare(worker.get(), &missing, 12, MARCUS_BROWSER_OPEN, "", ""));
    CHECK(poll([&] { return marcus_browser_worker_take_result(worker.get(), &result); }) == 1);
    mediaOwner.reset(result);
    marcus_browser_result_media(result, &media);
    CHECK(path == media.path && media.row == 12 && std::string(media.error) == "This movie is no longer in the ZIP.");
    CHECK(!marcus_browser_result_take_input(result));
}

void BrowserPaths()
{
    using Path = std::unique_ptr<char, decltype(&SDL_free)>;
    const std::vector<std::string> paths{"", "/", "//", "///", ".", "..", "movie.3mm", "folder/", "folder//movie.3mm",
        "folder/./movie.3mm", "../folder/movie.3mm", "/a/../", u8"r\u00e9pertoire/\u6f22.3mm",
        "C:", "C:movie.3mm", "C:/folder", "c:other", "D:movie.3mm", "\\movie.3mm", "C:\\folder\\",
        "\\\\server", "\\\\server\\share", "\\\\?\\C:\\folder\\movie.3mm"};
    for (const auto &text : paths)
    {
        const auto expected = fs::u8path(text);
        const Path parent(marcus_browser_path_parent(text.c_str()), SDL_free);
        const Path name(marcus_browser_path_basename(text.c_str()), SDL_free);
        CHECK(parent && expected.parent_path().u8string() == parent.get());
        CHECK(name && expected.filename().u8string() == name.get());
        for (const auto &base : paths)
        {
            const Path joined(marcus_browser_path_join(base.c_str(), text.c_str()), SDL_free);
            CHECK(joined && (fs::u8path(base) / expected).u8string() == joined.get());
        }
    }
    for (const auto *text : {".", "../folder/movie.3mm", "folder//discard/../movie.3mm", u8"r\u00e9pertoire/\u6f22.3mm"})
    {
        const auto absolute = fs::absolute(fs::u8path(text));
        const Path unresolved(marcus_browser_path_absolute(text, 0), SDL_free);
        const Path normalized(marcus_browser_path_absolute(text, 1), SDL_free);
        CHECK(unresolved && absolute.u8string() == unresolved.get());
        CHECK(normalized && absolute.lexically_normal().u8string() == normalized.get());
    }
    const Path current(marcus_browser_current_directory(), SDL_free);
    CHECK(current && fs::current_path().u8string() == current.get());
#ifdef _WIN32
    CHECK(!Path(marcus_browser_path_basename("folder/\xff.3mm"), SDL_free));
#endif
}

void BrowserListings(const fs::path &root)
{
    const auto folder = root / fs::u8path(u8"browser-listings-\u6f22");
    const char *clip = u8"Clip-\u6f22.VMM";
    fs::create_directories(folder / "Assets.zzz");
    fs::create_directories(folder / "directory.zip");
    Zip(folder / "single.ZIP", {{"nested/Movie.3MM", "one"}, {"ignore.txt", "ignored"}});
    Zip(folder / "two.zip", {{"nested/One.3MM", "first"}, {"nested/Two.VMM", "second"}});
    Write(folder / "broken.zip", "not an archive");
    Write(folder / fs::u8path(clip), "v3dmm");
    Write(folder / "empty.3mm", "");
    Write(folder / "ignore.txt", "ignored");
    Write(folder / ".zip", "ignored");
    const auto stamp = std::chrono::time_point_cast<std::chrono::seconds>(fs::last_write_time(folder / "broken.zip"));
    fs::last_write_time(folder / "broken.zip", stamp + std::chrono::milliseconds(100));
    fs::last_write_time(folder / fs::u8path(clip), stamp + std::chrono::milliseconds(600));
    std::unique_ptr<MarcusBrowserWorker, decltype(&marcus_browser_worker_destroy)> worker(
        marcus_browser_worker_create(), marcus_browser_worker_destroy);
    CHECK(bool(worker));
    using Listing = std::unique_ptr<MarcusBrowserListing, decltype(&marcus_browser_listing_destroy)>;
    const auto list = [&](const fs::path &path) {
        const auto utf8 = path.u8string();
        CHECK(marcus_browser_worker_list(worker.get(), utf8.c_str(), nullptr, 0));
        MarcusBrowserListing *listing = nullptr;
        int status;
        const auto deadline = SDL_GetTicks() + 5000;
        while (!(status = marcus_browser_worker_take_listing(worker.get(), &listing)) && SDL_GetTicks() < deadline)
            SDL_Delay(1);
        CHECK(status == 1 && listing && utf8 == marcus_browser_listing_path(listing));
        return Listing(listing, marcus_browser_listing_destroy);
    };
    auto listing = list(folder);
    CHECK(folder.u8string() == marcus_browser_listing_folder(listing.get()) && !*marcus_browser_listing_error(listing.get()));
    CHECK(marcus_browser_listing_count(listing.get()) == 7);
    std::set<std::string> names;
    MarcusBrowserFile newer{}, older{};
    for (int i = 0; i < marcus_browser_listing_count(listing.get()); ++i)
    {
        MarcusBrowserFile row{};
        marcus_browser_listing_file(listing.get(), i, &row);
        names.insert(row.basename);
        const std::string name(row.basename);
        CHECK((folder / fs::u8path(name)).u8string() == row.path);
        if (name == clip) newer = row;
        if (name == "broken.zip") older = row;
        if (name == "single.ZIP")
            CHECK(std::string(row.name) == "Movie.3MM" && std::string(row.member) == "nested/Movie.3MM" &&
                  row.entry == 0 && row.bytes == 3 && !row.directory);
        else
        {
            CHECK(name == row.name && !*row.member && row.entry == -1);
            CHECK(bool(row.directory) == (name == "Assets.zzz" || name == "directory.zip"));
            if (!row.directory) CHECK(row.bytes == fs::file_size(folder / fs::u8path(name)));
        }
    }
    const std::set<std::string> expected{"Assets.zzz", clip, "broken.zip", "directory.zip", "single.ZIP", "two.zip", "empty.3mm"};
    CHECK(names == expected);
    CHECK(std::tie(newer.modified_high, newer.modified_low, newer.modified_fraction) >
          std::tie(older.modified_high, older.modified_low, older.modified_fraction));
    listing = list(folder / "two.zip");
    CHECK(marcus_browser_listing_count(listing.get()) == 2 && !*marcus_browser_listing_error(listing.get()) &&
          folder.u8string() == marcus_browser_listing_folder(listing.get()));
    MarcusBrowserFile first{}, second{};
    marcus_browser_listing_file(listing.get(), 0, &first);
    marcus_browser_listing_file(listing.get(), 1, &second);
    CHECK(std::string(first.name) == "nested/One.3MM" && std::string(second.name) == "nested/Two.VMM");
    CHECK(first.entry == 0 && second.entry == 1 && first.bytes == 5 && second.bytes == 6);
    listing = list(folder / "broken.zip");
    CHECK(marcus_browser_listing_count(listing.get()) == 0 && *marcus_browser_listing_error(listing.get()) &&
          folder.u8string() == marcus_browser_listing_folder(listing.get()));
    listing = list(folder / "directory.zip");
    CHECK(marcus_browser_listing_count(listing.get()) == 0 && !*marcus_browser_listing_error(listing.get()) &&
          (folder / "directory.zip").u8string() == marcus_browser_listing_folder(listing.get()));
}

void BrowserPosterStaging(const fs::path &root)
{
    const auto plain = root / "poster.3mm", bundle = root / "poster.vmm", truncated = root / "poster-truncated.vmm";
    const auto movie = std::string("CHN2") + std::string(2 * 65536 + 37, 'P');
    Write(plain, movie);
    V::WriteBundle(V::WholeFile(plain), {{"External poster library", {}}}, bundle);
    Write(truncated, "v3dmm\1");
    const auto before = TemporaryMovies();
    const auto neverCancel = [](void *) -> int { return 0; };
    const auto cancel = [](void *) -> int { return 1; };
    MarcusFileLease *stage = nullptr;
    CHECK(marcus_browser_stage_preview_bundle(plain.u8string().c_str(), nullptr, neverCancel, &stage) && !stage);
    CHECK(!marcus_browser_stage_preview_bundle(truncated.u8string().c_str(), nullptr, neverCancel, &stage) && !stage);
    CHECK(std::string(SDL_GetError()) == "Truncated v3dmm data");
    CHECK(!marcus_browser_stage_preview_bundle(bundle.u8string().c_str(), nullptr, cancel, &stage) && !stage);
    CHECK(std::string(SDL_GetError()) == "Movie preparation cancelled." && TemporaryMovies() == before);
    CHECK(marcus_browser_stage_preview_bundle(bundle.u8string().c_str(), nullptr, neverCancel, &stage) && stage);
    const MarcusFileRef lease(stage, marcus_file_lease_release);
    const auto inner = MoviePath(lease);
    CHECK(inner.filename() == "movie.3mm" && Read(inner) == movie);
}

void BundledFontFiles(const fs::path &root, const fs::path &font)
{
    const auto path = root / fs::u8path(u8"private-\u03a9");
    fs::create_directories(path / "nested.ttf");
    const auto name = fs::u8path(u8"font-\u03a9.TTF");
    Write(path / name, Read(font));
    Write(path / "unrelated.txt", "ignored");
    Write(path / "nested.ttf" / "ignored.ttf", "ignored");
    std::error_code linkError;
    fs::create_symlink(path / "unrelated.txt", path / "linked.ttf", linkError);

    const std::unique_ptr<MarcusMovieInput, decltype(&marcus_input_destroy)> input(marcus_input_create(), marcus_input_destroy);
    CHECK(bool(input));
    const auto movie = MarcusFileFromPath({});
    const auto configure = [&](const fs::path &fonts) {
        const auto directory = fonts.u8string();
        return MarcusFileRef(marcus_input_bind_context(input.get(), movie.get(), nullptr, directory.c_str()),
                             marcus_file_lease_release);
    };
    const auto previous = fs::current_path();
    fs::current_path(root);
    const auto configured = configure(path.filename());
    fs::current_path(previous);
    CHECK(bool(configured));
    const auto *fonts = marcus_file_lease_fonts(configured.get());
    const auto *vfs = marcus_bundled_fonts_mounts(fonts);
    size_t cursor = 0;
    MMVfsMount entry{};
    CHECK(vfs && mm_vfs_next(vfs, "movie-fonts", &cursor, &entry));
    CHECK(name.u8string() == entry.name && !mm_vfs_next(vfs, "movie-fonts", &cursor, &entry));
    const auto *sources = marcus_bundled_fonts_sources(fonts);
    CHECK(sources && sources->count);
    const auto &representative = sources->faces[0].info.face;
    const std::string family(representative.family, representative.family_length);
    CHECK(!family.empty());
    KauaiFonts::FreeTypeOptions options;
    options.legacyCellMetrics = true;
    auto face = KauaiFonts::OpenFreeTypeSource(&sources->faces[0], options);
    CHECK(bool(face));
    const unsigned short sample[] = {'F', 'o', 'n', 't'};
    KauaiFonts::Metrics expected;
    CHECK(KauaiFonts::Measure(*face, {sample, 4, KauaiFonts::Encoding::utf16}, expected));

    MMCaptionFonts services{};
    const std::unique_ptr<MarcusMovieFonts, decltype(&marcus_movie_fonts_close)> helper(
        marcus_movie_fonts_open(path.u8string().c_str(), &services), marcus_movie_fonts_close);
    CHECK(bool(helper));
    const MMCaptionStyle style{{family.data(), family.size()}, options.pixels, 0, 0, 0, 0};
    MMCaptionMetrics actual{};
    CHECK(services.face(services.context, &style) && services.measure(services.context, sample, 4, &actual));
    CHECK(actual.advance == expected.advance && actual.ascent == expected.ascent && actual.cell_height == expected.cellHeight);

    const auto invalid = root / "invalid-font-size";
    fs::create_directory(invalid);
    Write(invalid / "large.ttf", "");
    fs::resize_file(invalid / "large.ttf", 16 * 1024 * 1024 + 1);
    CHECK(!configure(invalid) && std::string(marcus_input_error(input.get())) == "Invalid bundled font size: large.ttf");
    CHECK(!marcus_movie_fonts_open(invalid.u8string().c_str(), &services));

    const auto corrupt = root / "corrupt-font";
    fs::create_directory(corrupt);
    fs::copy_file(font, corrupt / "a-valid.ttf");
    Write(corrupt / "b-corrupt.ttf", "invalid font");
    CHECK(!configure(corrupt) && std::string(marcus_input_error(input.get())) == "Cannot decode bundled font: b-corrupt.ttf");
    CHECK(fs::u8path(marcus_file_lease_movie_paths(configured.get())->font_directory) == path &&
          marcus_bundled_fonts_sources(marcus_file_lease_fonts(configured.get())) == sources);
}

void Tests(const fs::path &root, const fs::path &font)
{
    const auto originalDirectories = TemporaryMovies();
    {
        const auto staging = root / "copy-stage";
        fs::create_directory(staging);
        const auto parent = staging.u8string();
        const auto missing = (staging / "missing.3mm").u8string();
        MarcusWorkingFile output{nullptr, "unchanged"};
        CHECK(marcus_stage_open(MARCUS_WORKING_MOVIE, parent.c_str(), nullptr, missing.c_str(), &output) ==
              MM_VMM_OPEN_FAILED);
        CHECK(!output.work && std::string(output.path) == "unchanged" && fs::is_empty(staging));

        const auto source = staging / fs::u8path(u8"source-\u6f22.3mm");
        Write(source, "original movie");
        fs::permissions(source, fs::perms::owner_read, fs::perm_options::replace);
        const auto copy = MarcusCreateWorkingFile(MARCUS_WORKING_MOVIE, source);
        CHECK(MoviePath(copy) != source && Read(MoviePath(copy)) == Read(source));
        Write(MoviePath(copy), "working movie");
        CHECK(Read(MoviePath(copy)) == "working movie" && Read(source) == "original movie");
        const auto previous = fs::current_path();
        fs::current_path(root);
        MarcusFileLease *relativeCopy = nullptr;
        const auto relativeSource = (staging.filename() / source.filename()).u8string();
        const auto result = marcus_stage_lease(MARCUS_WORKING_MOVIE, "copy-stage", u8"copy-\u6f22.3mm",
                                               relativeSource.c_str(), &relativeCopy);
        fs::current_path(previous);
        MarcusFileRef relative(relativeCopy, marcus_file_lease_release);
        CHECK(result == MM_VMM_OK && relative && MoviePath(relative).parent_path().parent_path() == staging &&
              Read(MoviePath(relative)) == Read(source));
        const auto relativeWorkspace = MoviePath(relative).parent_path();
        relative.reset();
        CHECK(!fs::exists(relativeWorkspace));
        fs::permissions(source, fs::perms::owner_write, fs::perm_options::add);

        MarcusFileLease *firstLease = nullptr;
        const auto sourcePath = source.u8string();
        CHECK(marcus_stage_lease(MARCUS_WORKING_MOVIE, parent.c_str(), nullptr, sourcePath.c_str(), &firstLease) ==
              MM_VMM_OK);
        MarcusFileRef firstFile(firstLease, marcus_file_lease_release);
        const auto first = MoviePath(firstFile);
        CHECK(Read(first) == "original movie");
        MarcusFileLease *nextLease = firstLease;
        CHECK(marcus_stage_lease(MARCUS_WORKING_MOVIE, parent.c_str(), nullptr, missing.c_str(), &nextLease) ==
              MM_VMM_OPEN_FAILED && nextLease == firstLease && fs::exists(first));
        CHECK(marcus_stage_lease(MARCUS_WORKING_MOVIE, parent.c_str(), nullptr, marcus_file_lease_path(firstLease),
                                  &nextLease) == MM_VMM_OK);
        MarcusFileRef last(nextLease, marcus_file_lease_release);
        const auto next = MoviePath(last);
        CHECK(Read(next) == "original movie" && fs::exists(first));
        firstFile.reset();
        CHECK(!fs::exists(first.parent_path()) && fs::exists(next));
        last.reset();
        CHECK(!fs::exists(next.parent_path()));
    }
    Zip(root / "one.zip",
        {{"readme.txt", "leave this alone"}, {"sub folder/Movie.3MM", "CHN2one"}, {"pack.vxp", "not extracted"}});
    {
        MovieInput input;
        const auto previous = fs::current_path();
        fs::current_path(root);
        input.Open("one.zip");
        fs::current_path(previous);
        CHECK(Read(MoviePath(input.Materialize(0))) == "CHN2one");
    }
    BrowserJobs(root / "one.zip");
    BrowserPaths();
    BrowserListings(root);
    BrowserPosterStaging(root);
    CHECK(TemporaryMovies() == originalDirectories);
    const auto original = Read(root / "one.zip");
    fs::path directory;
    MarcusFileRef held(nullptr, marcus_file_lease_release);
    {
        MovieInput input;
        const auto listed = root / "archive-without-zip-suffix.3mm", moved = root / "renamed-after-listing.zip";
        Write(listed, original);
        input.Open(listed.u8string());
        CHECK(input.Count() == 1 && std::string(input.Entry(0).name) == "sub folder/Movie.3MM");
        CHECK(TemporaryMovies() == originalDirectories); // Listing extracts nothing.
        fs::rename(listed, moved);
        Zip(listed, {{"replacement.3mm", "CHN2replacement"}});
        MovieInput replacement;
        replacement.Open(listed.u8string());
        CHECK(std::string(replacement.Entry(0).name) == "replacement.3mm" && Read(moved) == original);
        held = input.Materialize(0);
        directory = MoviePath(held).parent_path();
        CHECK(Read(MoviePath(held)) == "CHN2one" && held == input.Materialize(0));
        CHECK(std::distance(fs::directory_iterator(directory), fs::directory_iterator()) == 1);
    }
    CHECK(fs::exists(MoviePath(held))); // The selected lease survives the catalogue.
    held.reset();
    CHECK(!fs::exists(directory) && Read(root / "one.zip") == original);
    Zip(root / "bad-font.zip", {{"movie.3mm", "CHN2"}, {"fonts/broken.ttf", "not a font"}});
    Rejected(root / "bad-font.zip");
    Zip(root / "unsafe-font.zip", {{"movie.3mm", "CHN2"}, {"../font.ttf", "not a font"}});
    Rejected(root / "unsafe-font.zip");
    Zip(root / "large-font.zip", {{"movie.3mm", "CHN2"}, {"font.ttf", std::string(16 * 1024 * 1024 + 1, 'x')}});
    Rejected(root / "large-font.zip");
    const auto lateFont = root / "late-font-error.zip";
    Zip(lateFont, {{"movie.3mm", "CHN2"}, {"fonts/first.ttf", "first-font"}, {"fonts/last.ttf", "last-font"}}, 0);
    auto lateFontBytes = Read(lateFont);
    const auto lastFontData = lateFontBytes.find("last-font");
    CHECK(lastFontData != std::string::npos);
    lateFontBytes[lastFontData] ^= 1;
    Write(lateFont, lateFontBytes);
    {
        MovieInput input;
        input.Open(lateFont.u8string());
        std::string diagnostic;
        try { input.Materialize(0); }
        catch (const std::exception &error) { diagnostic = error.what(); }
        CHECK(diagnostic == "Cannot extract bundled font (data or CRC error): fonts/last.ttf");
        CHECK(TemporaryMovies() == originalDirectories);
    }
    if (!font.empty())
    {
        BundledFontFiles(root, font);
        const auto fontBytes = Read(font);
        Zip(root / "fonts.zip", {{"nested/movie.3mm", "CHN2"}, {"fonts/unrelated-filename.TTF", fontBytes}});
        const auto before = Read(root / "fonts.zip");
        {
            MovieInput input;
            input.Open((root / "fonts.zip").u8string());
            held = input.Materialize(0);
            directory = MoviePath(held).parent_path();
            const auto *fonts = marcus_file_lease_fonts(held.get());
            const auto *sources = marcus_bundled_fonts_sources(fonts);
            CHECK(sources && sources->count);
            CHECK(mm_vfs_mounted(marcus_bundled_fonts_mounts(fonts), "movie-fonts"));
            KauaiFonts::FreeTypeOptions options;
            CHECK(bool(KauaiFonts::OpenFreeTypeSource(&sources->faces[0], options)));
            const auto fontDirectory = fs::u8path(marcus_file_lease_movie_paths(held.get())->font_directory);
            CHECK(fontDirectory == directory / "fonts");
            CHECK(Read(fontDirectory / "font-1.ttf") == fontBytes);
        }
        const auto selected = marcus_file_lease_movie_paths(held.get());
        CHECK(fs::exists(fs::u8path(selected->font_directory)));
        const auto temporary = fs::temp_directory_path().u8string();
        MarcusWorkingFile edited{};
        CHECK(marcus_stage_open(MARCUS_WORKING_MOVIE, temporary.c_str(), nullptr, selected->path, &edited) == MM_VMM_OK);
        const auto editedPath = fs::u8path(edited.path);
        const MarcusMoviePaths copy{edited.path, selected->path, selected->font_directory};
        MarcusFileRef lease(marcus_file_lease_take_input(edited.work, &copy, nullptr, held.get()), marcus_file_lease_release);
        CHECK(bool(lease));
        const auto &paths = *marcus_file_lease_movie_paths(lease.get());
        CHECK(fs::u8path(paths.path) == editedPath && fs::u8path(paths.content_origin) == MoviePath(held) &&
              std::string(paths.font_directory) == selected->font_directory &&
              marcus_file_lease_fonts(lease.get()) == marcus_file_lease_fonts(held.get()));
        held.reset();
        CHECK(Read(fs::u8path(paths.path)) == "CHN2" && Read(fs::u8path(paths.content_origin)) == "CHN2" &&
              Read(fs::u8path(paths.font_directory) / "font-1.ttf") == fontBytes &&
              marcus_bundled_fonts_sources(marcus_file_lease_fonts(lease.get()))->count);
        lease.reset();
        CHECK(!fs::exists(directory) && !fs::exists(editedPath.parent_path()) && Read(root / "fonts.zip") == before);
    }
    // Background preparation can be cancelled partway through decompression.
    // Partial files disappear, the source stays intact, and retry still works.
    Zip(root / "cancel.zip", {{"large.3mm", std::string(2 * 1024 * 1024, 'x')}});
    {
        MovieInput input;
        input.Open((root / "cancel.zip").u8string());
        const auto before = TemporaryMovies();
        int polls = 0;
        std::string cancellation;
        try { input.Materialize(0, [&] { return ++polls > 2; }); }
        catch (const std::exception &error) { cancellation = error.what(); }
        CHECK(cancellation == "Movie preparation cancelled." && polls > 2 && TemporaryMovies() == before);
        polls = 0;
        try { input.Materialize(0, [&] {
            if (++polls > 2) throw std::runtime_error("Cancellation provider failed.");
            return false;
        }); }
        catch (const std::exception &error) { cancellation = error.what(); }
        CHECK(cancellation == "Cancellation provider failed." && polls > 2 && TemporaryMovies() == before);
        auto prepared = input.Materialize(0);
        const auto extracted = MoviePath(prepared);
        CHECK(Read(extracted).size() == 2 * 1024 * 1024);
        input.KeepPrepared(prepared);
        prepared.reset();
        CHECK(MoviePath(input.Materialize(0, [] { return false; })) == extracted);
        // Opening a different input releases the pinned preparation.
        input.Open((root / "one.zip").u8string());
        CHECK(!fs::exists(extracted));
        bool listingCancelled = false;
        try { input.Open((root / "cancel.zip").u8string(), [] { return true; }); }
        catch (const std::exception &) { listingCancelled = true; }
        CHECK(listingCancelled && input.Count() == 1 && std::string(input.Entry(0).name) == "sub folder/Movie.3MM");
    }
    Zip(root / "multi.zip", {{"nested/one.3mm", "first"}, {"nested/two.VMM", "second"}, {"nested/one.3mm", "third"}});
    {
        MovieInput input;
        input.Open((root / "multi.zip").u8string());
        CHECK(input.Count() == 3);
        const auto before = TemporaryMovies();
        for (int i = 0; i < 3; ++i)
        {
            const auto file = input.Materialize(i);
            CHECK(Read(MoviePath(file)) == (i == 0 ? "first" : i == 1 ? "second" : "third"));
        }
        CHECK(TemporaryMovies() == before); // The catalogue holds weak references.
    }
    // Legacy extraction selects by name, so identical names must be rejected
    // before invoking the external decoder. Modern entries still use slots.
    const auto legacy = root / "legacy-duplicate.zip";
    Zip(legacy, {{"duplicate.3mm", "first"}, {"duplicate.3mm", "second"}}, 0);
    auto legacyBytes = Read(legacy);
    for (const auto &signature : {std::string("PK\3\4", 4), std::string("PK\1\2", 4)})
    {
        const auto methodOffset = signature[2] == 3 ? 8 : 10;
        std::size_t changed = 0;
        for (auto offset = legacyBytes.find(signature); offset != std::string::npos;
             offset = legacyBytes.find(signature, offset + 4))
        {
            legacyBytes.at(offset + methodOffset) = 1; // Shrink.
            ++changed;
        }
        CHECK(changed == 2);
    }
    Write(legacy, legacyBytes);
    {
        MovieInput input;
        input.Open(legacy.u8string());
        CHECK(input.Count() == 2);
        std::string diagnostic;
        try { input.Materialize(0); }
        catch (const std::exception &error) { diagnostic = error.what(); }
        CHECK(diagnostic == "Legacy-compressed duplicate movie names cannot be selected unambiguously.");
        CHECK(Read(legacy) == legacyBytes && TemporaryMovies() == originalDirectories);
    }
    MarcusMovieInput *list = marcus_input_create();
    CHECK(list && marcus_input_open(list, (root / "multi.zip").u8string().c_str()));
    MarcusMovieEntry entry;
    CHECK(marcus_input_count(list) == 3 && marcus_input_entry(list, 1, &entry));
    CHECK(std::string(entry.name) == "nested/two.VMM" && entry.zipped && entry.bytes == 6);
    CHECK(!marcus_input_entry(list, -1, &entry) && !marcus_input_entry(list, 3, &entry));
    CHECK(!marcus_input_open(list, (root / "absent.zip").u8string().c_str()));
    CHECK(marcus_input_count(list) == 3); // Failed listing retains the previous valid list.
    marcus_input_destroy(list);
    Write(root / "plain.3mm", "CHN2raw");
    {
        MovieInput input;
        input.Open((root / "plain.3mm").u8string());
        auto file = input.Materialize(0);
        CHECK(input.Count() == 1 && !input.Entry(0).zipped && MoviePath(file) == root / "plain.3mm");
    }
    CHECK(Read(root / "plain.3mm") == "CHN2raw");
    // The resolved VMM archive keeps both workspaces alive for a worker.
    Zip(root / "pack.vxp", {{"zip.cfg", "Name=ZIP fixture\nAuthor=3DMMForever\nType=Portable\n"},
                            {"zip.3cn", "CHN2content"},
                            {"zip.3th", "CHN2thumbnail"}});
    V::WriteBundle(V::WholeFile(root / "plain.3mm"), {{"ZIP fixture", V::WholeFile(root / "pack.vxp")}},
                   root / "bundle.vmm");
    const auto bundle = Read(root / "bundle.vmm");
    Zip(root / "bundle.zip", {{"nested/bundle.VMM", bundle}});
    Environment("KAUAI_TEST_SETTINGS_RUN", "marcus-zip-" + root.filename().u8string());
    Environment("THREEDMM_PACK_DIR", (root / "packs").u8string());
    fs::path inner;
    MarcusFileRef worker(nullptr, marcus_file_lease_release);
    {
        auto input = std::make_unique<MovieInput>();
        input->Open((root / "bundle.zip").u8string());
        auto file = input->Materialize(0);
        directory = MoviePath(file).parent_path();
        CHECK(MoviePath(file).filename() == "movie.vmm");
        char *diagnostic;
        const std::unique_ptr<MarcusContent, decltype(&marcus_content_close)>
            content(marcus_content_open(file.get(), "", &diagnostic), marcus_content_close);
        const std::unique_ptr<char, decltype(&std::free)> error(diagnostic, std::free);
        if (!content)
            throw std::runtime_error(error ? error.get() : "Cannot allocate Marcus content");
        file.reset();
        input.reset();
        CHECK(marcus_content_is_bundled(content.get()));
        worker.reset(static_cast<MarcusFileLease *>(marcus_file_lease_pin(marcus_content_archive(content.get()))));
        inner = fs::u8path(marcus_file_lease_path(worker.get()));
    }
    CHECK(Read(inner) == "CHN2raw" && fs::exists(directory));
    worker.reset();
    CHECK(!fs::exists(directory) && !fs::exists(inner.parent_path()) && Read(root / "bundle.vmm") == bundle);
    Zip(root / "none.zip", {{"readme.txt", "no movies"}});
    Rejected(root / "none.zip");
    Write(root / "invalid.zip", "PK invalid");
    Rejected(root / "invalid.zip");
    Zip(root / "unsafe.zip", {{"../movie.3mm", "CHN2"}});
    Rejected(root / "unsafe.zip");
    Zip(root / "crc.zip", {{"movie.3mm", "CHN2CRC"}}, 0);
    auto corrupt = Read(root / "crc.zip");
    const auto data = corrupt.find("CHN2CRC");
    CHECK(data != std::string::npos);
    corrupt[data] ^= 1;
    Write(root / "crc.zip", corrupt);
    Rejected(root / "crc.zip");
    Zip(root / "oversized.zip", {{"movie.3mm", "CHN2"}}, 0);
    auto oversized = Read(root / "oversized.zip");
    const auto central = oversized.find(std::string("PK\1\2", 4));
    CHECK(central != std::string::npos);
    for (int byte = 0; byte < 4; ++byte)
    {
        oversized[central + 24 + byte] = static_cast<char>((512u * 1024 * 1024 + 1) >> (byte * 8));
        oversized[22 + byte] = oversized[central + 24 + byte];
    }
    Write(root / "oversized.zip", oversized);
    Rejected(root / "oversized.zip");
    CHECK(TemporaryMovies() == originalDirectories);
    std::cout << "ZIP input: nested and duplicate entries, explicit selection, CRC/size errors, temporary leases, "
                 "VMM loading and unchanged inputs passed.\n";
}
int main(int argc, char **argv)
{
    try
    {
        if (argc == 3 && std::string(argv[1]) == "--catalog")
        {
            int archives = 0, movies = 0, otherArchives = 0;
            const auto directories = TemporaryMovies();
            for (const auto &entry : fs::directory_iterator(fs::u8path(argv[2])))
            {
                if (V::Extension(entry.path().filename().u8string()) != ".zip")
                    continue;
                const auto before = Read(entry.path());
                MovieInput input;
                try
                {
                    input.Open(entry.path().u8string());
                }
                catch (const std::exception &error)
                {
                    if (std::string(error.what()) == "This ZIP contains no .3MM or .VMM movies.")
                    {
                        ++otherArchives;
                        continue;
                    }
                    throw std::runtime_error(entry.path().u8string() + ": " + error.what());
                }
                for (int index = 0; index < input.Count(); ++index)
                {
                    auto file = input.Materialize(index);
                    CHECK(fs::file_size(MoviePath(file)) == static_cast<std::uint64_t>(input.Entry(index).bytes));
                    ++movies;
                }
                CHECK(Read(entry.path()) == before);
                ++archives;
            }
            CHECK(TemporaryMovies() == directories);
            std::cout << "ZIP catalog: " << archives << " archives, " << movies
                      << " selected movies extracted with size/CRC checks; " << otherArchives
                      << " ZIPs without native movies skipped; sources unchanged and temporary files removed.\n";
            return 0;
        }
        const auto root = fs::absolute(argc > 1 ? fs::u8path(argv[1]) : fs::path("tmp/marcus-zip")) /
                          ("run-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(root);
        // The browser may be preparing previews concurrently in the system
        // temp folder. Check this test's leases in a private temp namespace.
        const auto temporary = root / fs::u8path(u8"temp-\u6f22");
        fs::create_directories(temporary);
#ifdef _WIN32
        Environment("TMP", temporary.u8string());
        Environment("TEMP", temporary.u8string());
#else
        Environment("TMPDIR", temporary.u8string());
#endif
        Tests(root, argc > 2 ? fs::u8path(argv[2]) : fs::path{});
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
