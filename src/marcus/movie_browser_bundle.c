#include "movie_browser_host.h"
#include "movie_stage.h"
#include "mm/native_files.h"
#include "mm/native_input.h"
#include "mm/vmm_wire.h"
#include <SDL3/SDL.h>

enum { POSTER_MAX_DEPENDENCIES = 10000 };
#define POSTER_MAX_MOVIE_BYTES (512UL * 1024 * 1024)

typedef struct PosterSource
{
    MMNativeInputRange range;
    void *context;
    MarcusBrowserCancelled *cancelled;
    int interrupted;
} PosterSource;

typedef struct PosterCopy
{
    PosterSource *source;
    void *output;
} PosterCopy;

static int cancelled(PosterSource *source)
{
    if (source->cancelled(source->context))
        source->interrupted = 1;
    return source->interrupted;
}

static int read_at(void *p, MMWide offset, void *bytes, size_t count)
{
    PosterSource *source = p;
    return mm_native_input_read_at(&source->range, offset, bytes, count);
}

static int read_directory_at(void *p, MMWide offset, void *bytes, size_t count)
{
    PosterSource *source = p;
    return !cancelled(source) && read_at(p, offset, bytes, count);
}

static int write_movie(void *p, const void *bytes, size_t count)
{
    PosterCopy *copy = p;
    return mm_native_file_write_exact(copy->output, bytes, count);
}

static int cancel_copy(void *p)
{
    PosterCopy *copy = p;
    return cancelled(copy->source);
}

static const char *copy_movie(const MMVmmReader *reader, void *output, MMWide offset, MMWide length)
{
    MMVmmReader input = *reader;
    PosterCopy copy;
    MMVmmTransfer transfer = {NULL, write_movie, cancel_copy};
    copy.source = reader->context;
    copy.output = output;
    transfer.context = &copy;
    input.read_at = read_at;
    switch (mm_vmm_transfer(&input, offset, length, &transfer))
    {
    case MM_VMM_OK: return NULL;
    case MM_VMM_CANCELLED: return "Movie preparation cancelled.";
    case MM_VMM_WRITE_FAILED: return "Cannot write the bundled movie preview.";
    default: return "Cannot read the bundled movie preview.";
    }
}

static int stage_movie(const MMVmmReader *reader, MMWide offset, MMWide length, MarcusFileLease **file)
{
    PosterSource *source = reader->context;
    MarcusWorkingFile staged;
    MarcusFileLease *lease;
    MMVmmResult status;
    char *temporary;
    void *output;
    const char *failure;
    if (length.high != 0 || length.low > POSTER_MAX_MOVIE_BYTES)
        return SDL_SetError("The bundled movie exceeds the preview size limit.");
    if (cancelled(source))
        return SDL_SetError("Movie preparation cancelled.");
    temporary = marcus_movie_temporary_directory();
    if (!temporary)
        return 0;
    status = marcus_stage_open(MARCUS_WORKING_POSTER, temporary, NULL, NULL, &staged);
    SDL_free(temporary);
    if (status != MM_VMM_OK)
        return SDL_SetError("Cannot reserve a bundled movie preview.");
    output = mm_native_file_create_output(staged.path);
    if (!output)
        failure = "Cannot open the bundled movie preview for writing.";
    else
    {
        failure = copy_movie(reader, output, offset, length);
        if (!mm_native_file_close_checked(output) && !failure)
            failure = "Cannot finish the bundled movie preview.";
    }
    if (!failure && cancelled(source))
        failure = "Movie preparation cancelled.";
    if (failure)
    {
        mm_vmm_work_close(staged.work);
        return SDL_SetError("%s", failure);
    }
    lease = marcus_file_lease_take_work(staged.work, staged.path);
    if (!lease)
        return SDL_SetError("Cannot retain the bundled movie preview.");
    *file = lease;
    return 1;
}

int marcus_browser_stage_preview_bundle(const char *path, void *context, MarcusBrowserCancelled *cancellation,
                                        MarcusFileLease **file)
{
    PosterSource source;
    MMNativeInput input = {0};
    MMWide start = {0, 0};
    MMVmmReader reader;
    MMVmmDirectory directory = {0};
    MMVmmResult status;
    int ok = 1;
    char failure[1024];
    if (!mm_native_input_open(&input, path))
        return 1; /* Let the poster helper report a missing ordinary input. */
    source.context = context;
    source.cancelled = cancellation;
    source.interrupted = 0;
    if (!mm_native_input_range(&input, start, input.length, &source.range))
    {
        mm_native_input_close(&input);
        return SDL_SetError("Cannot read the bundled movie preview.");
    }
    reader.context = &source;
    reader.length = source.range.length;
    reader.read_at = read_directory_at;
    status = mm_vmm_read_input(&reader, POSTER_MAX_DEPENDENCIES, &directory);
    if (status == MM_VMM_OK)
        ok = stage_movie(&reader, directory.movie_offset, directory.movie_length, file);
    else if (status != MM_VMM_NOT_BUNDLE)
        ok = SDL_SetError("%s", source.interrupted ? "Movie preparation cancelled." : mm_vmm_error(status));
    if (!ok)
        SDL_strlcpy(failure, SDL_GetError(), sizeof(failure));
    mm_vmm_dispose(&directory);
    mm_native_input_close(&input);
    if (!ok)
        SDL_SetError("%s", failure);
    return ok;
}
