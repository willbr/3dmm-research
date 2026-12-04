#include "movie_browser_host.h"
#include "archive_file.h"
#include "movie_input.h"
#include <SDL3/SDL.h>
#include <exception>

namespace fs = std::filesystem;
namespace
{
struct BrowserFileLease
{
    std::shared_ptr<MarcusMovieFile> file;
    std::string path, fonts;
};

void PublishFile(std::shared_ptr<MarcusMovieFile> file, MarcusBrowserMovieFile &view)
{
    auto lease = std::make_unique<BrowserFileLease>();
    lease->path = file->path.u8string();
    lease->fonts = file->fontDirectory.u8string();
    lease->file = std::move(file);
    view = {lease->path.c_str(), lease->fonts.c_str(), lease.get(), [](void *p) { delete static_cast<BrowserFileLease *>(p); }};
    lease.release();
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

int marcus_browser_host_open_input(MarcusMovieInput *input, const char *path, void *context,
                                    MarcusBrowserCancelled *cancelled)
try
{
    input->Open(path, [&] { return cancelled(context) != 0; });
    return 1;
}
catch (const std::exception &e) { return SDL_SetError("%s", e.what()); }
catch (...) { return SDL_SetError("Cannot read the movie input."); }

int marcus_browser_host_materialize(MarcusMovieInput *input, int entry, void *context, MarcusBrowserCancelled *cancelled,
                                     MarcusBrowserMovieFile *view)
try
{
    PublishFile(input->Materialize(entry, [&] { return cancelled(context) != 0; }), *view);
    return 1;
}
catch (const std::exception &e) { return SDL_SetError("%s", e.what()); }
catch (...) { return SDL_SetError("Cannot prepare the selected movie file."); }

int marcus_browser_host_reserve_poster(MarcusBrowserMovieFile *view)
try
{
    PublishFile(MarcusCreateWorkingFile(MARCUS_WORKING_POSTER), *view);
    return 1;
}
catch (const std::exception &e) { return SDL_SetError("%s", e.what()); }
catch (...) { return SDL_SetError("Cannot reserve a bundled movie preview."); }

void marcus_browser_host_keep_prepared(MarcusMovieInput *input, const MarcusBrowserMovieFile *file)
{
    input->prepared = static_cast<const BrowserFileLease *>(file->lease)->file;
}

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
