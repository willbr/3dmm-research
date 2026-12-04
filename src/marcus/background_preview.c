#include "background_preview.h"
#include "background_preview_host.h"
#include <stdlib.h>
#include <string.h>

struct MarcusBackgroundPreviews
{
    MarcusBackgroundPreviewCache cache;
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
    const MarcusBackgroundPreviewCache *cache = &previews->cache;
    const int cached = cache->load(cache->context, previews->chunk, &previews->ready,
                                   previews->failure, sizeof(previews->failure));
    if (cached < 0)
        previews->failed = 1;
    else if (!cached && !cancelled(previews))
    {
        if (!capture(previews))
            previews->failed = 1;
        else if (!cancelled(previews))
            previews->failed = !cache->store(cache->context, previews->chunk, &previews->ready.packet,
                                              previews->failure, sizeof(previews->failure));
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
    if (previews->cache.release)
        previews->cache.release(previews->cache.context);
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
    MarcusBackgroundPreviewCache cache = {0};
    char *next_resources, *next_content;
    if (!previews || !resources || !content || !marcus_background_preview_cache_prepare(resources, content, &cache))
        return MARCUS_BACKGROUND_PREVIEWS_FAILED;
    if (previews->cache.key && !strcmp(previews->cache.key, cache.key))
    {
        cache.release(cache.context);
        return MARCUS_BACKGROUND_PREVIEWS_UNCHANGED;
    }
    next_resources = SDL_strdup(resources);
    next_content = SDL_strdup(content);
    if (!next_resources || !next_content)
    {
        SDL_free(next_resources);
        SDL_free(next_content);
        cache.release(cache.context);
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
