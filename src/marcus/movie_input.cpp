#include "movie_input.h"
#include "archive_file.h"
#include "movie_zip.h"
#include <exception>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>
#include <stdexcept>

namespace fs = std::filesystem;
namespace
{
void Require(bool value, const std::string &message)
{
    if (!value)
        throw std::runtime_error(message);
}
std::uint64_t ZipSize(MMZipSize size)
{
    return (std::uint64_t(size.high) << 32) | size.low;
}
void RequireZip(const char *error)
{
    if (error)
        throw std::runtime_error(error);
}
struct Cancellation
{
    const std::function<bool()> &check;
    std::exception_ptr error;
    static int Check(void *context)
    {
        auto &operation = *static_cast<Cancellation *>(context);
        try { return operation.check && operation.check(); }
        catch (...) { operation.error = std::current_exception(); return 1; }
    }
};
struct WorkingFiles
{
    MarcusMovieFile &file;
    const fs::path &source;
    std::exception_ptr error;

    static MMMovieStageResult Reserve(void *context, const char *directory, const char *leaf) noexcept
    {
        auto &files = *static_cast<WorkingFiles *>(context);
        try
        {
            auto path = fs::temp_directory_path() / directory;
            auto candidate = path / leaf;
            if (!fs::create_directory(path)) return MM_MOVIE_STAGE_COLLISION;
            files.file.directory = std::move(path);
            files.file.path = std::move(candidate);
            return MM_MOVIE_STAGE_OK;
        }
        catch (...) { files.error = std::current_exception(); return MM_MOVIE_STAGE_ERROR; }
    }

    static int CopyWritable(void *context) noexcept
    {
        auto &files = *static_cast<WorkingFiles *>(context);
        try
        {
            fs::copy_file(files.source, files.file.path);
            fs::permissions(files.file.path, fs::perms::owner_write, fs::perm_options::add);
            return 1;
        }
        catch (...) { files.error = std::current_exception(); return 0; }
    }
};
void Extract(MarcusZipFile &source, const fs::path &archive, const MarcusZipList &list, const MarcusZipEntry &entry,
             const fs::path &target, const std::function<bool()> &cancelled, bool font)
{
    Cancellation cancellation{cancelled, {}};
    const auto result = marcus_zip_extract_file(&source, archive.u8string().c_str(), &list, &entry,
        target.u8string().c_str(), Cancellation::Check, &cancellation);
    if (cancellation.error) std::rethrow_exception(cancellation.error);
    switch (result)
    {
    case MARCUS_ZIP_EXTRACT_OK:
        return;
    case MARCUS_ZIP_EXTRACT_CREATE:
        throw std::runtime_error("Cannot create the private movie file.");
    case MARCUS_ZIP_EXTRACT_DATA:
        throw std::runtime_error(font ? std::string("Cannot extract bundled font (data or CRC error): ") + entry.name
                                      : "Cannot extract the selected ZIP movie (data or CRC error).");
    case MARCUS_ZIP_EXTRACT_SIZE_CRC:
        throw std::runtime_error(font ? std::string("Bundled font does not match its ZIP size or CRC: ") + entry.name
                                      : "The extracted movie does not match its ZIP size or CRC.");
    case MARCUS_ZIP_EXTRACT_CANCELLED:
        throw std::runtime_error("Movie preparation cancelled.");
    case MARCUS_ZIP_EXTRACT_AMBIGUOUS:
        throw std::runtime_error(font ? "Legacy-compressed duplicate font names cannot be selected unambiguously."
                                      : "Legacy-compressed duplicate movie names cannot be selected unambiguously.");
    case MARCUS_ZIP_EXTRACT_LEGACY_UNAVAILABLE:
        throw std::runtime_error("This ZIP uses legacy compression. Install 7-Zip to open this movie.");
    case MARCUS_ZIP_EXTRACT_LEGACY_OUTPUT:
        throw std::runtime_error("Cannot read 7-Zip's movie output.");
    case MARCUS_ZIP_EXTRACT_LEGACY_FAILED:
        throw std::runtime_error("7-Zip could not extract this movie, or its size exceeded the ZIP declaration.");
    }
    throw std::runtime_error("Cannot extract ZIP content.");
}
} // namespace

struct MarcusMovieInput::Impl
{
    fs::path path;
    MarcusZipFile source{};
    std::vector<std::weak_ptr<MarcusMovieFile>> extracted;
    ~Impl()
    {
        marcus_zip_close_file(&source);
    }
};
MarcusMovieFile::~MarcusMovieFile()
{
    mm_movie_generated_sources_clear(&actorSources);
    if (!directory.empty())
    {
        std::error_code ignored;
        fonts.reset();
        for (const auto &font : ownedFonts)
            fs::remove(font, ignored);
        if (!fontDirectory.empty() && fontDirectory.parent_path() == directory) fs::remove(fontDirectory, ignored);
        fs::remove(path, ignored);
        fs::remove(directory, ignored);
    }
}
std::shared_ptr<MarcusMovieFile> MarcusCreateWorkingFile(int kind, const fs::path &source)
{
    auto file = std::make_shared<MarcusMovieFile>(fs::path{});
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    WorkingFiles state{*file, source, {}};
    const MarcusWorkingFiles services{&state, WorkingFiles::Reserve, WorkingFiles::CopyWritable};
    const bool staged = marcus_archive_stage_working_file(kind, stamp.c_str(), !source.empty(), &services);
    if (state.error) std::rethrow_exception(state.error);
    if (!staged)
        throw std::runtime_error(kind == MARCUS_WORKING_BOARD ? "Cannot create storyboard working directory."
                                                            : "Cannot reserve a new movie working file.");
    return file;
}

MarcusMovieInput::MarcusMovieInput() : impl(new Impl)
{
}
MarcusMovieInput::~MarcusMovieInput() = default;
void MarcusMovieInput::Open(const std::string &path, const std::function<bool()> &cancelled)
{
    auto opened = std::make_unique<Impl>();
    opened->path = fs::absolute(fs::u8path(path));
    Cancellation cancellation{cancelled, {}};
    const auto error = marcus_zip_open_file(&opened->source, opened->path.u8string().c_str(), Cancellation::Check,
                                            &cancellation);
    if (cancellation.error) std::rethrow_exception(cancellation.error);
    RequireZip(error);
    opened->extracted.resize(opened->source.zip ? opened->source.catalog.movies.count : 1);
    impl = std::move(opened);
    prepared.reset();
}
int MarcusMovieInput::Count() const
{
    return static_cast<int>(impl->extracted.size());
}
MarcusMovieEntry MarcusMovieInput::Entry(int index) const
{
    Require(index >= 0 && index < Count(), "Movie entry is outside the ZIP list.");
    MarcusMovieEntry result = {};
    if (impl->source.zip)
    {
        const auto &entry = impl->source.catalog.movies.items[index];
        std::memcpy(result.name, entry.name, std::strlen(entry.name) + 1);
        result.bytes = static_cast<double>(ZipSize(entry.member.bytes));
        result.zipped = 1;
    }
    else
    {
        const auto name = impl->path.filename().u8string();
        std::memcpy(result.name, name.data(), std::min(name.size(), sizeof(result.name) - 1));
        const auto length = impl->source.input.length;
        result.bytes = static_cast<double>(ZipSize({length.low, static_cast<MMU32>(length.high)}));
    }
    return result;
}
std::shared_ptr<MarcusMovieFile> MarcusMovieInput::Materialize(int index, const std::function<bool()> &cancelled)
{
    Require(!cancelled || !cancelled(), "Movie preparation cancelled.");
    Require(index >= 0 && index < Count(), "Select a movie from this ZIP before opening it.");
    auto &cached = impl->extracted[index];
    if (auto existing = cached.lock())
        return existing;
    auto selected = std::make_shared<MarcusMovieFile>(impl->source.zip ? fs::path{} : impl->path);
    if (impl->source.zip)
    {
        const auto &movies = impl->source.catalog.movies;
        const auto &movie = movies.items[index];
        RequireZip(marcus_zip_check_movie(&movie));
        for (int attempt = 0; attempt < 16 && selected->directory.empty(); ++attempt)
        {
            const auto candidate =
                fs::temp_directory_path() / ("marcus-movie-" + std::to_string(std::random_device{}()));
            if (fs::create_directory(candidate))
                selected->directory = candidate;
        }
        Require(!selected->directory.empty(), "Cannot create a private ZIP movie directory.");
        selected->path = selected->directory / (std::string("movie") + movie.extension);
        Extract(impl->source, impl->path, movies, movie, selected->path, cancelled, false);
        const auto &fonts = impl->source.catalog.fonts;
        Require(marcus_zip_check_fonts(&fonts),
            "Bundled fonts must be unencrypted, at most 16 MiB each and 64 MiB in total.");
        if (fonts.count)
        {
            selected->fontDirectory = selected->directory / "fonts";
            Require(fs::create_directory(selected->fontDirectory), "Cannot create the private font cache.");
            for (MMU32 i = 0; i < fonts.count; ++i)
            {
                const auto &font = fonts.items[i];
                const auto target = selected->fontDirectory / ("font-" + std::to_string(font.slot) + font.extension);
                selected->ownedFonts.push_back(target);
                Extract(impl->source, impl->path, fonts, font, target, cancelled, true);
            }
            selected->LoadFonts(selected->fontDirectory);
        }
    }
    cached = selected;
    return selected;
}
extern "C"
{
    MarcusMovieInput *marcus_input_create(void)
    {
        try
        {
            return new MarcusMovieInput;
        }
        catch (...)
        {
            return nullptr;
        }
    }
    void marcus_input_destroy(MarcusMovieInput *input)
    {
        delete input;
    }
    const char *marcus_input_error(const MarcusMovieInput *input)
    {
        return input ? input->error : "Movie input is unavailable.";
    }
    int marcus_input_open(MarcusMovieInput *input, const char *path)
    {
        if (!input)
            return 0;
        input->error[0] = 0;
        try
        {
            Require(path && *path, "Choose a movie or ZIP file.");
            input->Open(path);
            return 1;
        }
        catch (const std::exception &error)
        {
            std::snprintf(input->error, sizeof(input->error), "%s", error.what());
        }
        catch (...)
        {
            std::snprintf(input->error, sizeof(input->error), "Unexpected error reading movie input.");
        }
        return 0;
    }
    int marcus_input_count(const MarcusMovieInput *input)
    {
        return input ? input->Count() : 0;
    }
    int marcus_input_entry(const MarcusMovieInput *input, int index, MarcusMovieEntry *entry)
    {
        if (!input || !entry || index < 0 || index >= input->Count())
            return 0;
        try
        {
            *entry = input->Entry(index);
            return 1;
        }
        catch (...)
        {
            return 0;
        }
    }
}
