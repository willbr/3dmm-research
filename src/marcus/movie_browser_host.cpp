#include "movie_browser_host.h"
#include "movie_input.h"
#include "preview_worker.h"
#include "mm/v3dmm.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <random>
#include <stdexcept>

namespace fs = std::filesystem;
struct MarcusBrowserResult
{
    std::string path, error;
    int row, operation, entry = 0;
    BrowserPreview preview;
    std::unique_ptr<MarcusMovieInput> input;
};

namespace
{
std::shared_ptr<MarcusMovieFile> UnpackPreview(const MarcusMovieFile &file, const std::function<bool()> &cancelled)
{
    std::ifstream header(file.path, std::ios::binary);
    char signature[6] = {};
    header.read(signature, sizeof(signature));
    if (header.gcount() != 6 || std::string(signature, 6) != std::string("v3dmm\1", 6)) return {};

    // Stage the bundled movie bytes for the isolated reader. Pack installation
    // and live archive validation belong to the actual Open command.
    const auto range = MM::V3dmm::ReadBundle(file.path).movie;
    if (range.length > 512ull * 1024 * 1024)
        throw std::runtime_error("The bundled movie exceeds the preview size limit.");
    auto inner = std::make_shared<MarcusMovieFile>(fs::path{});
    for (int attempt = 0; attempt < 16 && inner->directory.empty(); ++attempt)
    {
        const auto directory = fs::temp_directory_path() / ("marcus-movie-" + std::to_string(std::random_device{}()));
        if (fs::create_directory(directory)) inner->directory = directory;
    }
    if (inner->directory.empty()) throw std::runtime_error("Cannot create a preview directory.");
    inner->path = inner->directory / "movie.3mm";
    std::ifstream source(range.file, std::ios::binary);
    std::ofstream output(inner->path, std::ios::binary);
    source.seekg(static_cast<std::streamoff>(range.offset));
    std::array<char, 65536> bytes;
    for (auto remaining = range.length; remaining;)
    {
        if (cancelled()) throw std::runtime_error("Movie preparation cancelled.");
        const auto count = static_cast<std::streamsize>(std::min<std::uint64_t>(remaining, bytes.size()));
        source.read(bytes.data(), count);
        output.write(bytes.data(), count);
        if (!source || !output) throw std::runtime_error("Cannot read the bundled movie preview.");
        remaining -= count;
    }
    output.close();
    if (!output) throw std::runtime_error("Cannot finish the bundled movie preview.");
    return inner;
}

std::unique_ptr<MarcusBrowserResult> PrepareMedia(const MarcusBrowserMediaRequest &job,
                                                  const std::function<bool()> &cancelled)
{
    auto result = std::make_unique<MarcusBrowserResult>();
    result->path = job.path;
    result->row = job.row;
    result->operation = job.operation;
    try
    {
        auto input = std::make_unique<MarcusMovieInput>();
        input->Open(job.path, cancelled);
        int entry = std::max(0, job.entry);
        if (*job.member)
        {
            for (entry = 0; entry < input->Count(); ++entry)
                if (!std::strcmp(job.member, input->Entry(entry).name)) break;
            if (entry == input->Count()) throw std::runtime_error("This movie is no longer in the ZIP.");
        }
        result->entry = entry;
        const auto file = input->Materialize(entry, cancelled);
        if (job.operation == MARCUS_BROWSER_OPEN)
        {
            input->prepared = file;
            result->input = std::move(input);
        }
        else if (!cancelled())
        {
            const auto inner = job.operation == MARCUS_BROWSER_PREVIEW ? UnpackPreview(*file, cancelled) : nullptr;
            result->preview = RunPreviewWorker((inner ? inner->path : file->path).u8string(), job.resources,
                cancelled, job.content, job.operation == MARCUS_BROWSER_DURATION, file->fontDirectory.u8string());
        }
    }
    catch (const std::exception &e) { result->error = e.what(); }
    return result;
}
}

extern "C"
{
int marcus_browser_host_directory(const char *path, void *context, MarcusBrowserDirectoryVisit *visit)
try
{
    for (const auto &entry : fs::directory_iterator(fs::u8path(path), fs::directory_options::skip_permission_denied))
    {
        std::error_code ec;
        const auto fullPath = entry.path().u8string();
        const auto basename = entry.path().filename().u8string();
        const MarcusBrowserDirectoryEntry row{fullPath.c_str(), basename.c_str(), &entry, entry.is_directory(ec)};
        if (!visit(context, &row)) break;
    }
    return 1;
}
catch (const std::exception &e) { return SDL_SetError("%s", e.what()); }
catch (...) { return SDL_SetError("Cannot enumerate the movie folder."); }

void marcus_browser_host_metadata(const MarcusBrowserDirectoryEntry *entry, MarcusBrowserFile *row)
{
    const auto &native = *static_cast<const fs::directory_entry *>(entry->native);
    std::error_code ec;
    if (!entry->directory)
    {
        const auto bytes = native.file_size(ec);
        if (!ec) row->bytes = static_cast<double>(bytes);
    }
    const auto stamp = static_cast<std::uint64_t>(native.last_write_time(ec).time_since_epoch().count()) ^ (1ull << 63);
    row->modified_high = static_cast<unsigned long>(stamp >> 32);
    row->modified_low = static_cast<unsigned long>(stamp & 0xffffffff);
}

int marcus_browser_host_is_directory(const char *path)
try { return fs::is_directory(fs::u8path(path)); }
catch (const std::exception &e) { SDL_SetError("%s", e.what()); return -1; }
catch (...) { SDL_SetError("Cannot inspect the movie folder."); return -1; }

double marcus_browser_host_file_size(const char *path)
try
{
    std::error_code ec;
    const auto bytes = fs::file_size(fs::u8path(path), ec);
    return ec ? 0.0 : static_cast<double>(bytes);
}
catch (...) { return 0.0; }

int marcus_browser_host_open_listing(MarcusMovieInput *input, const char *path, void *context,
                                      MarcusBrowserCancelled *cancelled)
try
{
    input->Open(path, [&] { return cancelled(context) != 0; });
    return 1;
}
catch (const std::exception &e) { return SDL_SetError("%s", e.what()); }
catch (...) { return SDL_SetError("Cannot read the ZIP movie listing."); }

MarcusBrowserResult *marcus_browser_host_prepare(const MarcusBrowserMediaRequest *request, void *context,
                                                  MarcusBrowserCancelled *cancelled)
try { return PrepareMedia(*request, [&] { return cancelled(context) != 0; }).release(); }
catch (...) { return nullptr; }

void marcus_browser_result_destroy(MarcusBrowserResult *result) { delete result; }
void marcus_browser_result_media(const MarcusBrowserResult *result, MarcusBrowserMedia *media)
{
    const auto &preview = result->preview;
    const auto &error = result->error.empty() ? preview.error : result->error;
    *media = {result->path.c_str(), preview.title.c_str(), preview.details.c_str(), error.c_str(),
              preview.rgba.empty() ? nullptr : preview.rgba.data(), result->operation, result->row,
              result->entry, preview.width, preview.height};
}
MarcusMovieInput *marcus_browser_result_take_input(MarcusBrowserResult *result) { return result->input.release(); }

char *marcus_browser_path_absolute(const char *path, int normalize)
try
{
    auto absolute = fs::absolute(fs::u8path(path));
    if (normalize) absolute = absolute.lexically_normal();
    return SDL_strdup(absolute.u8string().c_str());
}
catch (const std::exception &e) { SDL_SetError("%s", e.what()); return nullptr; }

char *marcus_browser_path_parent(const char *path)
try { return SDL_strdup(fs::u8path(path).parent_path().u8string().c_str()); }
catch (const std::exception &e) { SDL_SetError("%s", e.what()); return nullptr; }

char *marcus_browser_path_basename(const char *path)
try { return SDL_strdup(fs::u8path(path).filename().u8string().c_str()); }
catch (const std::exception &e) { SDL_SetError("%s", e.what()); return nullptr; }

char *marcus_browser_path_join(const char *directory, const char *path)
try { return SDL_strdup((fs::u8path(directory) / fs::u8path(path)).u8string().c_str()); }
catch (const std::exception &e) { SDL_SetError("%s", e.what()); return nullptr; }

char *marcus_browser_current_directory(void)
try { return SDL_strdup(fs::current_path().u8string().c_str()); }
catch (const std::exception &e) { SDL_SetError("%s", e.what()); return nullptr; }

char *marcus_browser_movie_folder(void)
try
{
    if (const auto documents = SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS))
    {
        const auto directory = fs::u8path(documents) / "3DMMForever";
        std::error_code ec;
        fs::create_directories(directory, ec);
        if (!ec && fs::is_directory(directory, ec)) return SDL_strdup(directory.u8string().c_str());
    }
    return marcus_browser_current_directory();
}
catch (const std::exception &e) { SDL_SetError("%s", e.what()); return nullptr; }
}
