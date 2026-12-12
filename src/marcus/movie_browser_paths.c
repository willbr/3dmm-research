#include "movie_browser_worker.h"
#include "mm/file_diagnostics.h"
#include "mm/native_path.h"
#include "mm/text.h"
#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
static int discard_units(void *context, const unsigned short *units, size_t count)
{
    (void)context;
    (void)units;
    (void)count;
    return 1;
}

static int valid_path(const char *path)
{
    return mm_text_decode_utf8(path, strlen(path), NULL, discard_units) ||
        SDL_SetError("The path contains invalid UTF-8.");
}
#endif

static char *publish_path(char *native)
{
    char *path;
    if (!native)
    {
        SDL_OutOfMemory();
        return NULL;
    }
    path = SDL_strdup(native);
    free(native);
    return path;
}

char *marcus_browser_path_absolute(const char *path, int normalize)
{
    int error;
    char *absolute, *message;
#ifdef _WIN32
    if (!*path)
        return SDL_strdup("");
#endif
    absolute = mm_native_absolute_path_utf8_result(path, &error);
    if (!absolute)
    {
        message = mm_file_absolute_error(path, error);
        SDL_SetError("%s", message ? message : "Cannot resolve the movie path.");
        free(message);
        return NULL;
    }
    if (normalize)
        mm_native_lexical_normalize_utf8(absolute);
    return publish_path(absolute);
}

char *marcus_browser_path_parent(const char *path)
{
#ifdef _WIN32
    if (!valid_path(path))
        return NULL;
#endif
    return publish_path(mm_native_parent_path_utf8(path));
}

char *marcus_browser_path_basename(const char *path)
{
#ifdef _WIN32
    if (!valid_path(path))
        return NULL;
#endif
    return SDL_strdup(mm_native_path_basename_utf8(path));
}

char *marcus_browser_path_join(const char *directory, const char *path)
{
#ifdef _WIN32
    if (!valid_path(directory) || !valid_path(path))
        return NULL;
#endif
    return publish_path(mm_native_join_path_utf8(directory, path));
}

char *marcus_browser_current_directory(void)
{
    int error;
    char *native = mm_native_normalized_path_utf8_result(".", &error);
    if (!native)
    {
        char *message = mm_file_system_error("current_path", error);
        SDL_SetError("%s", message ? message : "Cannot read the current directory.");
        free(message);
        return NULL;
    }
    return publish_path(native);
}

char *marcus_browser_movie_folder(void)
{
    const char *documents = SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS);
    if (documents)
    {
        char *directory = mm_native_child_path_utf8(documents, "3DMMForever");
        if (!directory || mm_native_directory_ensure_utf8(directory, NULL) == 1)
            return publish_path(directory);
        free(directory);
    }
    return marcus_browser_current_directory();
}
