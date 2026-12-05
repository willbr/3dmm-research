#include "movie_input.h"
#include "movie_fonts.h"
#include "archive_file.h"
#include <exception>
#include <algorithm>
#include <cstdio>
#include <cstring>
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
    if (zipStage.directory)
    {
        fonts.reset();
        marcus_zip_stage_close(&zipStage);
    }
    else if (!directory.empty())
    {
        std::error_code ignored;
        fonts.reset();
        if (!fontDirectory.empty() && fontDirectory.parent_path() == directory) fs::remove(fontDirectory, ignored);
        fs::remove(path, ignored);
        fs::remove(directory, ignored);
    }
}

void MarcusMovieFile::LoadFonts(const fs::path &directory)
{
    struct Diagnostic
    {
        MarcusBundledFontError error{};
        ~Diagnostic() { marcus_bundled_font_error_clear(&error); }
    } failure;
    const auto path = fs::absolute(directory).u8string();
    std::unique_ptr<MarcusBundledFonts, decltype(&marcus_bundled_fonts_close)> loaded{
        marcus_bundled_fonts_open(path.c_str(), &failure.error), marcus_bundled_fonts_close};
    if (!loaded)
    {
        if (failure.error.memory)
            throw std::bad_alloc();
        throw std::runtime_error(std::string(failure.error.message) + (failure.error.member ? failure.error.member : ""));
    }
    std::shared_ptr<MarcusBundledFonts> retained(std::move(loaded));
    fontDirectory = directory;
    fonts = std::move(retained);
}
std::shared_ptr<MarcusMovieFile> MarcusCreateWorkingFile(int kind, const fs::path &source)
{
    auto file = std::make_shared<MarcusMovieFile>(fs::path{});
    WorkingFiles state{*file, source, {}};
    const MarcusWorkingFiles services{&state, WorkingFiles::Reserve, WorkingFiles::CopyWritable};
    const bool staged = marcus_archive_stage_working_file(kind, nullptr, !source.empty(), &services);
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
        Cancellation cancellation{cancelled, {}};
        const char *failedMember = nullptr;
        const auto temporary = fs::absolute(fs::temp_directory_path()).u8string();
        auto &stage = selected->zipStage;
        const auto error = marcus_zip_stage_movie(&impl->source, impl->path.u8string().c_str(), static_cast<MMU32>(index),
            temporary.c_str(), Cancellation::Check, &cancellation, &stage, &failedMember);
        if (cancellation.error) std::rethrow_exception(cancellation.error);
        if (error) throw std::runtime_error(std::string(error) + (failedMember ? failedMember : ""));
        selected->directory = fs::u8path(stage.directory);
        selected->path = fs::u8path(stage.movie);
        if (stage.font_directory)
            selected->LoadFonts(fs::u8path(stage.font_directory));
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
