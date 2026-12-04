#include "movie_browser_host.h"
#include "mm/vmm_wire.h"
#include <SDL3/SDL.h>

enum { POSTER_MAX_DEPENDENCIES = 10000, POSTER_COPY_BYTES = 65536 };
#define POSTER_MAX_MOVIE_BYTES (512UL * 1024 * 1024)

typedef struct PosterSource
{
    SDL_IOStream *stream;
    void *context;
    MarcusBrowserCancelled *cancelled;
    int interrupted;
} PosterSource;

static int cancelled(PosterSource *source)
{
    if (source->cancelled(source->context))
        source->interrupted = 1;
    return source->interrupted;
}

static int seek_to(SDL_IOStream *stream, MMWide offset)
{
    Sint64 position;
    if (offset.high < 0)
        return 0;
    position = ((Sint64)offset.high << 32) + offset.low;
    return SDL_SeekIO(stream, position, SDL_IO_SEEK_SET) == position;
}

static int read_at(void *p, MMWide offset, void *bytes, size_t count)
{
    PosterSource *source = p;
    return !cancelled(source) && seek_to(source->stream, offset) && SDL_ReadIO(source->stream, bytes, count) == count;
}

static const char *copy_movie(PosterSource *source, SDL_IOStream *output, MMWide offset, MMU32 remaining)
{
    unsigned char bytes[POSTER_COPY_BYTES];
    if (!seek_to(source->stream, offset))
        return "Cannot read the bundled movie preview.";
    while (remaining)
    {
        const size_t count = remaining < sizeof(bytes) ? (size_t)remaining : sizeof(bytes);
        if (cancelled(source))
            return "Movie preparation cancelled.";
        if (SDL_ReadIO(source->stream, bytes, count) != count)
            return "Cannot read the bundled movie preview.";
        if (SDL_WriteIO(output, bytes, count) != count)
            return "Cannot write the bundled movie preview.";
        remaining -= (MMU32)count;
    }
    return NULL;
}

static int stage_movie(PosterSource *source, MMWide offset, MMWide length, MarcusBrowserMovieFile *file)
{
    MarcusBrowserMovieFile staged = {0};
    SDL_IOStream *output;
    const char *failure;
    if (length.high != 0 || length.low > POSTER_MAX_MOVIE_BYTES)
        return SDL_SetError("The bundled movie exceeds the preview size limit.");
    if (cancelled(source))
        return SDL_SetError("Movie preparation cancelled.");
    if (!marcus_browser_host_reserve_poster(&staged))
        return 0;
    output = SDL_IOFromFile(staged.path, "wb");
    if (!output)
        failure = "Cannot open the bundled movie preview for writing.";
    else
    {
        failure = copy_movie(source, output, offset, length.low);
        if (!SDL_CloseIO(output) && !failure)
            failure = "Cannot finish the bundled movie preview.";
    }
    if (!failure && cancelled(source))
        failure = "Movie preparation cancelled.";
    if (failure)
    {
        staged.release(staged.lease);
        return SDL_SetError("%s", failure);
    }
    *file = staged;
    return 1;
}

int marcus_browser_stage_preview_bundle(const char *path, void *context, MarcusBrowserCancelled *cancellation,
                                        MarcusBrowserMovieFile *file)
{
    PosterSource source;
    MMVmmReader reader;
    MMVmmDirectory directory = {0};
    Sint64 length;
    int ok = 1;
    char failure[1024];
    source.stream = SDL_IOFromFile(path, "rb");
    if (!source.stream)
        return 1; /* Let the poster helper report a missing ordinary input. */
    source.context = context;
    source.cancelled = cancellation;
    source.interrupted = 0;
    length = SDL_GetIOSize(source.stream);
    if (length >= MM_VMM_SIGNATURE_BYTES)
    {
        MMVmmResult status;
        reader.context = &source;
        reader.length.low = (MMU32)length;
        reader.length.high = (MMI32)(length >> 32);
        reader.read_at = read_at;
        status = mm_vmm_read(&reader, POSTER_MAX_DEPENDENCIES, &directory);
        if (status == MM_VMM_OK)
            ok = stage_movie(&source, directory.movie_offset, directory.movie_length, file);
        else if (status != MM_VMM_SIGNATURE)
            ok = SDL_SetError("%s", source.interrupted ? "Movie preparation cancelled." : mm_vmm_error(status));
    }
    if (!ok)
        SDL_strlcpy(failure, SDL_GetError(), sizeof(failure));
    mm_vmm_dispose(&directory);
    SDL_CloseIO(source.stream);
    if (!ok)
        SDL_SetError("%s", failure);
    return ok;
}
