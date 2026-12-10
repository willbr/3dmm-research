#include "movie_input.h"
#include <SDL3/SDL.h>
#include <exception>
#include <stdexcept>

namespace fs = std::filesystem;

extern "C" char *marcus_movie_absolute_path(const char *path)
try
{
    return SDL_strdup(fs::absolute(fs::u8path(path)).u8string().c_str());
}
catch (const std::exception &error) { SDL_SetError("%s", error.what()); return nullptr; }
catch (...) { SDL_SetError("Cannot resolve the movie path."); return nullptr; }

extern "C" char *marcus_movie_temporary_directory(void)
try
{
    return SDL_strdup(fs::absolute(fs::temp_directory_path()).u8string().c_str());
}
catch (const std::exception &error) { SDL_SetError("%s", error.what()); return nullptr; }
catch (...) { SDL_SetError("Cannot resolve the temporary movie directory."); return nullptr; }

MarcusFileRef MarcusFileFromPath(const fs::path &path)
{
    const auto name = path.u8string();
    MarcusFileRef file(marcus_file_lease_create_path(nullptr, nullptr, name.c_str()), marcus_file_lease_release);
    if (!file) throw std::bad_alloc();
    return file;
}

MarcusFileRef MarcusCreateWorkingFile(int kind, const fs::path &source, const char *leaf)
{
    const auto parent = fs::temp_directory_path().u8string();
    const auto input = source.u8string();
    MarcusWorkingFile staged;
    const auto status = marcus_stage_open(kind, parent.c_str(), leaf, input.empty() ? nullptr : input.c_str(), &staged);
    if (status == MM_VMM_NO_MEMORY) throw std::bad_alloc();
    if (status == MM_VMM_OPEN_FAILED) throw std::runtime_error("Cannot open the source movie for a working copy.");
    if (status != MM_VMM_OK) throw std::runtime_error("Cannot prepare a new movie working file.");
    MarcusFileRef file(marcus_file_lease_take_work(staged.work, staged.path), marcus_file_lease_release);
    if (!file) throw std::bad_alloc();
    return file;
}
