#include "movie_input.h"
#include "movie_fonts.h"
#include "movie_zip.h"
#include "mm/native_path.h"
#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

typedef struct MarcusInputCatalogue
{
    char *path;
    MarcusZipFile source;
    MarcusFileLease **selected;
    int count;
} MarcusInputCatalogue;

struct MarcusMovieInput
{
    MarcusInputCatalogue *catalogue;
    MarcusFileLease *prepared;
    char error[1024];
};

typedef struct MarcusZipMovie
{
    MarcusZipStage stage;
    MarcusBundledFonts *fonts;
} MarcusZipMovie;

static void close_catalogue(MarcusInputCatalogue *catalogue)
{
    int i;
    if (!catalogue)
        return;
    if (catalogue->selected)
        for (i = 0; i < catalogue->count; ++i)
            marcus_file_lease_unobserve(catalogue->selected[i]);
    free(catalogue->selected);
    marcus_zip_close_file(&catalogue->source);
    free(catalogue->path);
    free(catalogue);
}

static void close_zip_movie(void *payload)
{
    MarcusZipMovie *movie = payload;
    marcus_bundled_fonts_close(movie->fonts);
    marcus_zip_stage_close(&movie->stage);
    free(movie);
}

static int fail(MarcusMovieInput *input, const char *message, const char *member)
{
    SDL_snprintf(input->error, sizeof(input->error), "%s%s", message, member ? member : "");
    return 0;
}

MarcusMovieInput *marcus_input_create(void)
{
    return calloc(1, sizeof(MarcusMovieInput));
}

void marcus_input_destroy(MarcusMovieInput *input)
{
    if (!input)
        return;
    close_catalogue(input->catalogue);
    marcus_file_lease_release(input->prepared);
    free(input);
}

const char *marcus_input_error(const MarcusMovieInput *input)
{
    return input ? input->error : "Movie input is unavailable.";
}

int marcus_input_open_cancelled(MarcusMovieInput *input, const char *path, void *context, MarcusInputCancelled *cancelled)
{
    MarcusInputCatalogue *next;
    const char *error;
    if (!input)
        return 0;
    input->error[0] = 0;
    if (!path || !*path)
        return fail(input, "Choose a movie or ZIP file.", NULL);
    next = calloc(1, sizeof(*next));
    if (!next)
        return fail(input, "Cannot allocate movie input.", NULL);
    next->path = mm_native_absolute_path_utf8(path);
    error = next->path ? marcus_zip_open_file(&next->source, next->path, cancelled, context) : "Cannot resolve the movie path.";
    if (!error)
    {
        next->count = next->source.zip ? (int)next->source.catalog.movies.count : 1;
        next->selected = calloc((size_t)next->count, sizeof(*next->selected));
        if (!next->selected)
            error = "Cannot allocate movie input.";
    }
    if (error)
    {
        fail(input, error, NULL);
        close_catalogue(next);
        return 0;
    }
    close_catalogue(input->catalogue);
    marcus_file_lease_release(input->prepared);
    input->catalogue = next;
    input->prepared = NULL;
    return 1;
}

int marcus_input_open(MarcusMovieInput *input, const char *path)
{
    return marcus_input_open_cancelled(input, path, NULL, NULL);
}

int marcus_input_count(const MarcusMovieInput *input)
{
    return input && input->catalogue ? input->catalogue->count : 0;
}

int marcus_input_entry(const MarcusMovieInput *input, int index, MarcusMovieEntry *entry)
{
    const MarcusInputCatalogue *catalogue;
    const char *name;
    MMU32 high, low;
    size_t bytes;
    if (!entry || index < 0 || index >= marcus_input_count(input))
        return 0;
    catalogue = input->catalogue;
    if (catalogue->source.zip)
    {
        const MarcusZipEntry *movie = catalogue->source.catalog.movies.items + index;
        name = movie->name;
        high = movie->member.bytes.high;
        low = movie->member.bytes.low;
        entry->zipped = 1;
    }
    else
    {
        const char *slash = strrchr(catalogue->path, '/');
        name = slash ? slash + 1 : catalogue->path;
#ifdef _WIN32
        slash = strrchr(name, '\\');
        if (slash)
            name = slash + 1;
#endif
        high = (MMU32)catalogue->source.input.length.high;
        low = catalogue->source.input.length.low;
        entry->zipped = 0;
    }
    bytes = strlen(name);
    if (bytes >= sizeof(entry->name))
        bytes = sizeof(entry->name) - 1;
    memset(entry->name, 0, sizeof(entry->name));
    memcpy(entry->name, name, bytes);
    entry->bytes = (double)high * 4294967296.0 + (double)low;
    return 1;
}

int marcus_input_select(MarcusMovieInput *input, int requested, const char *member, void *context,
                        MarcusInputCancelled *cancelled, int *index)
{
    const int count = marcus_input_count(input);
    int i;
    if (!*member)
    {
        *index = requested < 0 ? 0 : requested;
        return 1;
    }
    /* A refreshed ZIP can carry an obsolete saved ordinal. */
    for (i = 0; i < count; ++i)
    {
        MarcusMovieEntry row;
        if (cancelled && cancelled(context))
            return fail(input, "Movie preparation cancelled.", NULL);
        if (!marcus_input_entry(input, i, &row))
            return fail(input, "Cannot read the ZIP movie entry.", NULL);
        if (!strcmp(member, row.name))
        {
            *index = i;
            return 1;
        }
    }
    return fail(input, "This movie is no longer in the ZIP.", NULL);
}

int marcus_input_single(MarcusMovieInput *input)
{
    return marcus_input_count(input) == 1 || fail(input, "This ZIP contains several movies. Select one from the movie list.", NULL);
}

static MarcusBundledFonts *open_fonts(MarcusMovieInput *input, const char *directory)
{
    MarcusBundledFontError error = {0};
    MarcusBundledFonts *fonts = marcus_bundled_fonts_open(directory, &error);
    if (!fonts)
        fail(input, error.memory ? "Cannot allocate bundled movie fonts." : error.message, error.member);
    marcus_bundled_font_error_clear(&error);
    return fonts;
}

static MarcusFileLease *extract_movie(MarcusMovieInput *input, int index, void *context, MarcusInputCancelled *cancelled)
{
    MarcusInputCatalogue *catalogue = input->catalogue;
    MarcusZipMovie *movie = calloc(1, sizeof(*movie));
    MarcusMoviePaths paths = {0};
    MarcusFileLease *lease = NULL;
    const char *failed_member = NULL, *error;
    if (!movie)
    {
        fail(input, "Cannot allocate movie input.", NULL);
        return NULL;
    }
    error = marcus_zip_stage_movie(&catalogue->source, catalogue->path, (MMU32)index,
                                   cancelled, context, &movie->stage, &failed_member);
    if (error)
        fail(input, error, failed_member);
    else
    {
        paths.path = movie->stage.movie;
        paths.font_directory = movie->stage.font_directory;
        if (paths.font_directory)
            movie->fonts = open_fonts(input, paths.font_directory);
        if (!paths.font_directory || movie->fonts)
        {
            lease = marcus_file_lease_create_movie(movie, close_zip_movie, &paths, movie->fonts);
            if (!lease)
                fail(input, "Cannot retain the selected movie.", NULL);
            return lease;
        }
    }
    close_zip_movie(movie);
    return NULL;
}

MarcusFileLease *marcus_input_materialize(MarcusMovieInput *input, int index, void *context, MarcusInputCancelled *cancelled)
{
    MarcusInputCatalogue *catalogue;
    MarcusFileLease *lease;
    input->error[0] = 0;
    if (cancelled && cancelled(context))
    {
        fail(input, "Movie preparation cancelled.", NULL);
        return NULL;
    }
    if (index < 0 || index >= marcus_input_count(input))
    {
        fail(input, "Select a movie from this ZIP before opening it.", NULL);
        return NULL;
    }
    catalogue = input->catalogue;
    lease = marcus_file_lease_promote(catalogue->selected[index]);
    if (lease)
        return lease;
    if (catalogue->source.zip)
        lease = extract_movie(input, index, context, cancelled);
    else
    {
        lease = marcus_file_lease_create_path(NULL, NULL, catalogue->path);
        if (!lease)
            fail(input, "Cannot retain the selected movie.", NULL);
    }
    if (lease)
    {
        marcus_file_lease_unobserve(catalogue->selected[index]);
        catalogue->selected[index] = lease;
        marcus_file_lease_observe(lease);
    }
    return lease;
}

void marcus_input_keep_prepared(MarcusMovieInput *input, const MarcusFileLease *file)
{
    MarcusFileLease *retained = marcus_file_lease_pin(file);
    marcus_file_lease_release(input->prepared);
    input->prepared = retained;
}

MarcusFileLease *marcus_input_bind_context(MarcusMovieInput *input, const MarcusFileLease *file,
                                          const char *origin, const char *font_directory)
{
    MarcusMoviePaths paths = *marcus_file_lease_movie_paths(file);
    MarcusBundledFonts *fonts = NULL;
    MarcusFileLease *lease = NULL;
    char *absolute_origin = NULL, *absolute_fonts = NULL;
    if ((!origin || !*origin) && (!font_directory || !*font_directory))
        return marcus_file_lease_pin(file);
    if (origin && *origin)
    {
        absolute_origin = mm_native_absolute_path_utf8(origin);
        if (!absolute_origin)
        {
            fail(input, "Cannot resolve the movie content origin.", NULL);
            goto done;
        }
        paths.content_origin = absolute_origin;
    }
    if (font_directory && *font_directory)
    {
        absolute_fonts = mm_native_absolute_path_utf8(font_directory);
        if (!absolute_fonts)
        {
            fail(input, "Cannot resolve the movie font directory.", NULL);
            goto done;
        }
        fonts = open_fonts(input, absolute_fonts);
        if (!fonts)
            goto done;
        paths.font_directory = absolute_fonts;
    }
    lease = marcus_file_lease_take_input(NULL, &paths, fonts, file);
    if (!lease)
        fail(input, "Cannot retain the selected movie.", NULL);
done:
    free(absolute_fonts);
    free(absolute_origin);
    return lease;
}
