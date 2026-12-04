#include "movie_browser_host.h"
#include "preview_process.h"
#include <string.h>

struct MarcusBrowserResult
{
    char *path, *title, *details, *error;
    int row, operation, entry;
    MarcusMovieInput *input;
    MarcusPreviewReply preview;
};

void marcus_browser_result_destroy(MarcusBrowserResult *result)
{
    if (result)
    {
        marcus_input_destroy(result->input);
        marcus_preview_reply_dispose(&result->preview);
        SDL_free(result->path);
        SDL_free(result->title);
        SDL_free(result->details);
        SDL_free(result->error);
        SDL_free(result);
    }
}

void marcus_browser_result_media(const MarcusBrowserResult *result, MarcusBrowserMedia *media)
{
    const MarcusPreviewPacket *preview = &result->preview.packet;
    media->path = result->path;
    media->title = result->title ? result->title : "";
    media->detail = result->details ? result->details : "";
    media->error = result->error ? result->error : "";
    media->rgba = preview->rgba.size ? preview->rgba.data : NULL;
    media->operation = result->operation;
    media->row = result->row;
    media->entry = result->entry;
    media->width = (int)preview->width;
    media->height = (int)preview->height;
}

MarcusMovieInput *marcus_browser_result_take_input(MarcusBrowserResult *result)
{
    MarcusMovieInput *input = result->input;
    result->input = NULL;
    return input;
}

static void release_file(MarcusBrowserMovieFile *file)
{
    if (file->release)
        file->release(file->lease);
}

static int select_entry(const MarcusBrowserMediaRequest *request, MarcusMovieInput *input, void *context,
                         MarcusBrowserCancelled *cancelled, int *entry)
{
    const int count = marcus_input_count(input);
    int i;
    if (!*request->member)
    {
        *entry = request->entry < 0 ? 0 : request->entry;
        return 1;
    }
    /* A refreshed ZIP or recent entry can carry an obsolete ordinal. */
    for (i = 0; i < count; ++i)
    {
        MarcusMovieEntry movie;
        if (cancelled(context))
            return SDL_SetError("Movie preparation cancelled.");
        if (!marcus_input_entry(input, i, &movie))
            return SDL_SetError("Cannot read the ZIP movie entry.");
        if (!strcmp(request->member, movie.name))
        {
            *entry = i;
            return 1;
        }
    }
    return SDL_SetError("This movie is no longer in the ZIP.");
}

static int capture_media(const MarcusBrowserMediaRequest *request, const char *path, const char *fonts,
                           void *context, MarcusBrowserCancelled *cancelled, MarcusPreviewReply *preview)
{
    const int duration = request->operation == MARCUS_BROWSER_DURATION;
    char *executable = marcus_preview_executable();
    const char *args[7];
    int status;
    if (!executable)
        return SDL_SetError("Cannot locate the preview helper.");
    args[0] = executable;
    args[1] = path;
    args[2] = request->resources;
    args[3] = duration ? "--duration" : NULL;
    args[4] = request->content;
    args[5] = fonts;
    args[6] = NULL;
    status = marcus_preview_process_capture(args, duration, context, cancelled, preview);
    SDL_free(executable);
    if (status != MARCUS_PREVIEW_TRANSFER_OK)
        return SDL_SetError("%s", marcus_preview_transfer_error(status, MARCUS_PREVIEW_BROWSER));
    return 1;
}

static int copy_text(char **text, const MarcusPreviewBytes *span)
{
    if (!span->size)
        return 1;
    *text = SDL_strndup(span->data, span->size);
    return *text != NULL;
}

static int prepare_media(MarcusBrowserResult *result, const MarcusBrowserMediaRequest *request,
                          void *context, MarcusBrowserCancelled *cancelled)
{
    MarcusBrowserMovieFile movie = {0}, inner = {0};
    MarcusMovieInput *input = marcus_input_create();
    int ok = 0;
    if (!input)
    {
        SDL_SetError("Cannot allocate movie input.");
        goto finished;
    }
    if (!marcus_browser_host_open_input(input, request->path, context, cancelled) ||
        !select_entry(request, input, context, cancelled, &result->entry) ||
        !marcus_browser_host_materialize(input, result->entry, context, cancelled, &movie))
        goto finished;
    if (request->operation == MARCUS_BROWSER_OPEN)
    {
        marcus_browser_host_keep_prepared(input, &movie);
        result->input = input;
        input = NULL;
        ok = 1;
    }
    else if (!cancelled(context))
    {
        if (request->operation == MARCUS_BROWSER_PREVIEW &&
            !marcus_browser_stage_preview_bundle(movie.path, context, cancelled, &inner))
            goto finished;
        ok = capture_media(request, inner.path ? inner.path : movie.path, movie.fonts,
                           context, cancelled, &result->preview);
    }
    else
        SDL_SetError("Movie preparation cancelled.");
finished:
    if (!ok)
        result->error = SDL_strdup(SDL_GetError());
    release_file(&inner);
    release_file(&movie);
    marcus_input_destroy(input);
    return ok || result->error != NULL;
}

MarcusBrowserResult *marcus_browser_prepare_media(const MarcusBrowserMediaRequest *request,
                                                   void *context, MarcusBrowserCancelled *cancelled)
{
    MarcusBrowserResult *result = SDL_calloc(1, sizeof(*result));
    if (result)
    {
        const MarcusPreviewPacket *preview = &result->preview.packet;
        result->path = SDL_strdup(request->path);
        result->row = request->row;
        result->operation = request->operation;
        if (result->path && prepare_media(result, request, context, cancelled) &&
            copy_text(&result->title, &preview->title) && copy_text(&result->details, &preview->details) &&
            (result->error || copy_text(&result->error, &preview->error)))
            return result;
        marcus_browser_result_destroy(result);
    }
    return NULL;
}
