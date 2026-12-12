#include "background_preview.h"
#include "preview_cache.h"
#include "mm/native_path.h"
#include <stdlib.h>
#include <string.h>

struct MarcusBackgroundPreviews
{
    MarcusPreviewCache *cache;
    char *resources, *content, *executable;
    SDL_Thread *pending;
    SDL_AtomicInt cancelled, done;
    unsigned long chunk;
    int failed;
    char failure[1024];
    MarcusPreviewReply ready, output;
};

static int cancelled(void *p)
{
    MarcusBackgroundPreviews *previews = p;
    return SDL_GetAtomicInt(&previews->cancelled);
}

static int capture(MarcusBackgroundPreviews *previews)
{
    char chunk[32];
    const char *args[6];
    int status;
    if (!previews->executable)
    {
        SDL_strlcpy(previews->failure, "Cannot locate the preview helper.", sizeof(previews->failure));
        return 0;
    }
    SDL_snprintf(chunk, sizeof(chunk), "%lu", previews->chunk);
    args[0] = previews->executable;
    args[1] = chunk;
    args[2] = previews->resources;
    args[3] = "--background";
    args[4] = previews->content;
    args[5] = NULL;
    status = marcus_preview_process_capture(args, 0, previews, cancelled, &previews->ready);
    if (status == MARCUS_PREVIEW_TRANSFER_OK)
        return 1;
    SDL_strlcpy(previews->failure, marcus_preview_transfer_error(status, MARCUS_PREVIEW_BROWSER), sizeof(previews->failure));
    return 0;
}

static int SDLCALL preview_thread(void *p)
{
    MarcusBackgroundPreviews *previews = p;
    if (!marcus_preview_cache_load(previews->cache, previews->chunk, &previews->ready) && !cancelled(previews))
    {
        if (!capture(previews))
            previews->failed = 1;
        else if (!cancelled(previews))
            marcus_preview_cache_store(previews->cache, previews->chunk, &previews->ready.packet);
    }
    SDL_SetAtomicInt(&previews->done, 1);
    return 0;
}

static void join_pending(MarcusBackgroundPreviews *previews)
{
    if (previews->pending)
    {
        SDL_WaitThread(previews->pending, NULL);
        previews->pending = NULL;
    }
    SDL_free(previews->executable);
    previews->executable = NULL;
}

static void clear_configuration(MarcusBackgroundPreviews *previews)
{
    SDL_SetAtomicInt(&previews->cancelled, 1);
    join_pending(previews);
    marcus_preview_cache_destroy(previews->cache);
    SDL_free(previews->resources);
    SDL_free(previews->content);
    marcus_preview_reply_dispose(&previews->ready);
    marcus_preview_reply_dispose(&previews->output);
}

MarcusBackgroundPreviews *marcus_background_previews_create(void)
{
    return calloc(1, sizeof(MarcusBackgroundPreviews));
}

void marcus_background_previews_destroy(MarcusBackgroundPreviews *previews)
{
    if (previews)
    {
        clear_configuration(previews);
        free(previews);
    }
}

int marcus_background_previews_configure(MarcusBackgroundPreviews *previews, const char *resources, const char *content)
{
    MarcusPreviewCache *cache;
    char *archive, *next_resources, *next_content;
    if (!previews || !resources || !content)
        return MARCUS_BACKGROUND_PREVIEWS_FAILED;
    archive = mm_native_child_path_utf8(content, "bkgds.3cn");
    if (!archive)
        return MARCUS_BACKGROUND_PREVIEWS_FAILED;
    cache = marcus_preview_cache_for_content("background-previews", resources, archive, 0);
    free(archive);
    if (!cache)
        return MARCUS_BACKGROUND_PREVIEWS_FAILED;
    if (previews->cache && !strcmp(marcus_preview_cache_key(previews->cache), marcus_preview_cache_key(cache)))
    {
        marcus_preview_cache_destroy(cache);
        return MARCUS_BACKGROUND_PREVIEWS_UNCHANGED;
    }
    next_resources = SDL_strdup(resources);
    next_content = SDL_strdup(content);
    if (!next_resources || !next_content)
    {
        SDL_free(next_resources);
        SDL_free(next_content);
        marcus_preview_cache_destroy(cache);
        return MARCUS_BACKGROUND_PREVIEWS_FAILED;
    }
    clear_configuration(previews);
    previews->cache = cache;
    previews->resources = next_resources;
    previews->content = next_content;
    return MARCUS_BACKGROUND_PREVIEWS_CONFIGURED;
}

int marcus_background_previews_start(MarcusBackgroundPreviews *previews, unsigned long chunk, char *error, size_t capacity)
{
    if (!previews || !previews->resources || previews->pending)
        return 0;
    previews->chunk = chunk;
    previews->failed = 0;
    previews->failure[0] = '\0';
    SDL_SetAtomicInt(&previews->cancelled, 0);
    SDL_SetAtomicInt(&previews->done, 0);
    previews->executable = marcus_preview_executable();
    previews->pending = SDL_CreateThread(preview_thread, "marcus-background-preview", previews);
    if (previews->pending)
        return 1;
    SDL_free(previews->executable);
    previews->executable = NULL;
    if (error && capacity)
        SDL_strlcpy(error, "Cannot start the background preview worker.", capacity);
    return 0;
}

int marcus_background_previews_take(MarcusBackgroundPreviews *previews, MarcusImage *image, char *error, size_t capacity)
{
    const MarcusPreviewPacket *packet;
    if (!previews || !image || !previews->pending || !SDL_GetAtomicInt(&previews->done))
        return 0;
    join_pending(previews);
    if (previews->failed)
    {
        if (error && capacity) SDL_strlcpy(error, previews->failure, capacity);
        marcus_preview_reply_dispose(&previews->ready);
        return -1;
    }
    marcus_preview_reply_dispose(&previews->output);
    previews->output = previews->ready;
    memset(&previews->ready, 0, sizeof(previews->ready));
    packet = &previews->output.packet;
    memset(image, 0, sizeof(*image));
    image->width = (int)packet->width;
    image->height = (int)packet->height;
    image->pitch = (int)packet->pitch;
    image->rgba = packet->rgba.size ? packet->rgba.data : NULL;
    if (error && capacity)
    {
        const size_t size = packet->error.size < capacity - 1 ? packet->error.size : capacity - 1;
        if (size) memcpy(error, packet->error.data, size);
        error[size] = '\0';
    }
    return 1;
}
