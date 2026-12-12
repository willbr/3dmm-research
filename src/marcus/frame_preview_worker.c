#include "frame_previews.h"
#include "background_preview.h"
#include "mm/native_path.h"
#include <stdlib.h>
#include <string.h>

typedef struct MarcusFramePreviewResult
{
    MarcusFramePosition position;
    MarcusPreviewReply reply;
} MarcusFramePreviewResult;

struct MarcusFramePreviews
{
    MarcusFramePreviewSource source;
    MarcusFileLease *movie_file;
    MarcusFramePreviewHost host;
    char *resources, *content, *executable;
    SDL_Mutex *mutex;
    SDL_Condition *wake;
    SDL_Thread *thread;
    SDL_AtomicInt cancelled;
    MarcusFramePosition pending[MARCUS_FRAME_PREVIEW_REQUEST_LIMIT], active;
    int pending_read, pending_count, busy;
    MarcusFramePreviewResult ready[MARCUS_FRAME_PREVIEW_REQUEST_LIMIT];
    int ready_head, ready_count;
    MarcusPreviewReply output, rejected;
    const char *failure;
};

static int cancelled(void *p)
{
    MarcusFramePreviews *worker = p;
    return SDL_GetAtomicInt(&worker->cancelled);
}

static int next_position(MarcusFramePreviews *worker, MarcusFramePosition *position)
{
    SDL_LockMutex(worker->mutex);
    while (!cancelled(worker) && (worker->pending_read == worker->pending_count ||
                                 worker->ready_count == MARCUS_FRAME_PREVIEW_REQUEST_LIMIT))
        SDL_WaitCondition(worker->wake, worker->mutex);
    if (cancelled(worker))
    {
        SDL_UnlockMutex(worker->mutex);
        return 0;
    }
    *position = worker->active = worker->pending[worker->pending_read++];
    worker->busy = 1;
    SDL_UnlockMutex(worker->mutex);
    return 1;
}

static const char *request_frame(MarcusFramePreviews *worker, SDL_Process **process, const char *const *args,
                                 const MarcusFramePosition *position, MarcusPreviewReply *reply)
{
    const int models = worker->source.models;
    const MMU32 chunk = (MMU32)position->frame;
    const MarcusFramePreviewHost *host = &worker->host;
    char request[64];
    int size, status;
    if (models && host->load && host->load(host->context, chunk, reply) &&
        reply->packet.width == 240 && reply->packet.height == 180)
        return NULL;
    marcus_preview_reply_dispose(reply);
    if (!*process)
    {
        if (!worker->executable)
            return "Cannot locate the frame preview helper.";
        *process = marcus_preview_process_start(args, 1, 1);
        if (!*process)
            return "Cannot launch marcus-preview for frame thumbnails.";
    }
    size = models ? SDL_snprintf(request, sizeof(request), "%d %lu\n", position->scene, (unsigned long)chunk)
                  : SDL_snprintf(request, sizeof(request), "%d %ld\n", position->scene, position->frame);
    if (size < 0 || (size_t)size >= sizeof(request))
        return "Cannot format the frame thumbnail request.";
    status = marcus_preview_process_request(*process, request, (size_t)size, 0, worker, cancelled, reply);
    if (status != MARCUS_PREVIEW_TRANSFER_OK)
        return marcus_preview_transfer_error(status, MARCUS_PREVIEW_FRAME);
    if (reply->packet.width > (models ? 240U : 160U) || reply->packet.height > (models ? 180U : 120U))
        return "Frame thumbnail dimensions exceed their limit.";
    if (!reply->packet.error.size && (!reply->packet.width || !reply->packet.height))
        return "The thumbnail is empty.";
    if (models && host->store && !reply->packet.error.size && !cancelled(worker))
        host->store(host->context, chunk, &reply->packet);
    return NULL;
}

static int SDLCALL frame_thread(void *p)
{
    MarcusFramePreviews *worker = p;
    const MarcusFramePreviewSource *source = &worker->source;
    const MarcusSceneRenderSnapshot *snapshot = source->snapshot;
    const MarcusMoviePaths *paths = marcus_file_lease_movie_paths(worker->movie_file);
    SDL_Process *process = NULL;
    MarcusFramePosition position;
    char scene[32];
    const char *args[9];
    SDL_snprintf(scene, sizeof(scene), "%d", source->scene);
    args[0] = worker->executable;
    args[1] = snapshot ? marcus_scene_render_base(snapshot) : paths->path;
    args[2] = worker->resources;
    args[3] = source->snapshot ? (source->cameras ? "--scene-cameras" : "--scene-frames") :
        (source->models ? "--models" : source->cameras ? "--cameras" : "--frames");
    args[4] = worker->content;
    args[5] = scene;
    args[6] = snapshot ? marcus_scene_render_fonts(snapshot) : paths->font_directory;
    args[7] = snapshot ? marcus_scene_render_request(snapshot) : paths->content_origin;
    args[8] = NULL;
    while (next_position(worker, &position))
    {
        MarcusPreviewReply reply = {0};
        const char *failure = request_frame(worker, &process, args, &position, &reply);
        const int rejected = !source->models && reply.packet.error.size != 0;
        SDL_LockMutex(worker->mutex);
        worker->busy = 0;
        if (cancelled(worker) || failure || rejected)
        {
            worker->failure = failure;
            worker->rejected = reply;
            SDL_UnlockMutex(worker->mutex);
            break;
        }
        else
        {
            const int tail = (worker->ready_head + worker->ready_count) % MARCUS_FRAME_PREVIEW_REQUEST_LIMIT;
            worker->ready[tail].position = position;
            worker->ready[tail].reply = reply;
            ++worker->ready_count;
        }
        SDL_UnlockMutex(worker->mutex);
    }
    marcus_preview_process_close(process);
    return 0;
}

MarcusFramePreviews *marcus_frame_preview_worker_start(const MarcusFramePreviewSource *source, const MarcusFramePreviewHost *host)
{
    MarcusFramePreviews *worker = calloc(1, sizeof(*worker));
    if (!worker)
        return NULL;
    worker->source = *source;
    worker->resources = SDL_strdup(source->resources);
    worker->content = SDL_strdup(source->content);
    if (source->snapshot)
        marcus_scene_render_snapshot_pin(source->snapshot);
    else
        worker->movie_file = marcus_file_lease_pin(source->movie_file);
    if (host)
        worker->host = *host;
    worker->executable = marcus_preview_executable();
    worker->mutex = SDL_CreateMutex();
    worker->wake = SDL_CreateCondition();
    if (worker->resources && worker->content && worker->mutex && worker->wake)
        worker->thread = SDL_CreateThread(frame_thread, "marcus-frame-previews", worker);
    if (worker->thread)
        return worker;
    worker->host.release = NULL;
    marcus_frame_previews_destroy(worker);
    return NULL;
}

static int load_model(void *cache, MMU32 chunk, MarcusPreviewReply *reply)
{
    return marcus_preview_cache_load(cache, chunk, reply);
}

static void store_model(void *cache, MMU32 chunk, const MarcusPreviewPacket *packet)
{
    marcus_preview_cache_store(cache, chunk, packet);
}

static void release_model_cache(void *cache)
{
    marcus_preview_cache_destroy(cache);
}

MarcusFramePreviews *marcus_model_preview_worker_start(const MarcusFramePreviewSource *source, MarcusPreviewCache *cache)
{
    MarcusFramePreviewHost host;
    host.context = cache;
    host.load = load_model;
    host.store = store_model;
    host.release = release_model_cache;
    return marcus_frame_preview_worker_start(source, &host);
}

MarcusFramePreviews *marcus_model_previews_create(const char *resources, const char *content,
                                                  char *error, size_t capacity)
{
    MarcusFramePreviewSource source = {0};
    char *archive = mm_native_child_path_utf8(content, "tmpls.3cn");
    MarcusPreviewCache *cache = NULL;
    MarcusFileLease *file = NULL;
    MarcusFramePreviews *worker = NULL;
    if (archive)
    {
        cache = marcus_preview_cache_for_content("model-previews", resources, archive, 256);
        file = marcus_file_lease_create_path(NULL, NULL, archive);
        free(archive);
    }
    if (cache && file)
    {
        source.resources = resources;
        source.content = content;
        source.models = 1;
        source.movie_file = file;
        worker = marcus_model_preview_worker_start(&source, cache);
    }
    marcus_file_lease_release(file);
    if (!worker)
    {
        marcus_preview_cache_destroy(cache);
        if (error && capacity)
            SDL_strlcpy(error, "Cannot prepare model previews.", capacity);
    }
    return worker;
}

void marcus_frame_previews_destroy(MarcusFramePreviews *worker)
{
    int i;
    if (!worker)
        return;
    if (worker->thread)
    {
        SDL_LockMutex(worker->mutex);
        SDL_SetAtomicInt(&worker->cancelled, 1);
        SDL_SignalCondition(worker->wake);
        SDL_UnlockMutex(worker->mutex);
        SDL_WaitThread(worker->thread, NULL);
    }
    for (i = 0; i < MARCUS_FRAME_PREVIEW_REQUEST_LIMIT; ++i)
        marcus_preview_reply_dispose(&worker->ready[i].reply);
    marcus_preview_reply_dispose(&worker->output);
    marcus_preview_reply_dispose(&worker->rejected);
    if (worker->wake) SDL_DestroyCondition(worker->wake);
    if (worker->mutex) SDL_DestroyMutex(worker->mutex);
    SDL_free(worker->executable);
    SDL_free(worker->resources);
    SDL_free(worker->content);
    if (worker->host.release) worker->host.release(worker->host.context);
    marcus_scene_render_snapshot_release(worker->source.snapshot);
    marcus_file_lease_release(worker->movie_file);
    free(worker);
}

static int same_position(const MarcusFramePosition *a, const MarcusFramePosition *b)
{
    return a->scene == b->scene && a->frame == b->frame;
}

static int contains_position(const MarcusFramePreviews *worker, const MarcusFramePosition *position)
{
    int i;
    if (worker->busy && same_position(&worker->active, position))
        return 1;
    for (i = 0; i < worker->ready_count; ++i)
    {
        const int index = (worker->ready_head + i) % MARCUS_FRAME_PREVIEW_REQUEST_LIMIT;
        if (same_position(&worker->ready[index].position, position))
            return 1;
    }
    for (i = 0; i < worker->pending_count; ++i)
        if (same_position(&worker->pending[i], position))
            return 1;
    return 0;
}

int marcus_frame_previews_request_positions(MarcusFramePreviews *worker, const MarcusFramePosition *positions, int count)
{
    int i;
    if (!worker || (!positions && count != 0) || count < 0 || count > MARCUS_FRAME_PREVIEW_REQUEST_LIMIT)
        return 0;
    SDL_LockMutex(worker->mutex);
    worker->pending_read = worker->pending_count = 0;
    for (i = 0; i < count; ++i)
        if (!contains_position(worker, positions + i))
            worker->pending[worker->pending_count++] = positions[i];
    SDL_SignalCondition(worker->wake);
    SDL_UnlockMutex(worker->mutex);
    return 1;
}

void marcus_frame_previews_request(MarcusFramePreviews *worker, const long *frames, int count)
{
    MarcusFramePosition positions[MARCUS_FRAME_PREVIEW_REQUEST_LIMIT];
    int i;
    if (!worker || !frames || count < 0 || count > MARCUS_FRAME_PREVIEW_REQUEST_LIMIT)
        return;
    for (i = 0; i < count; ++i)
    {
        positions[i].scene = worker->source.scene;
        positions[i].frame = frames[i];
    }
    marcus_frame_previews_request_positions(worker, positions, count);
}

static void copy_error(const MarcusPreviewBytes *message, char *error, int capacity)
{
    size_t size;
    if (!error || capacity <= 0)
        return;
    size = message->size < (size_t)capacity - 1 ? message->size : (size_t)capacity - 1;
    if (size)
        memcpy(error, message->data, size);
    error[size] = '\0';
}

int marcus_frame_previews_take(MarcusFramePreviews *worker, MarcusImage *image, char *error, int capacity)
{
    int status = 0;
    if (!worker || !image)
        return -1;
    memset(image, 0, sizeof(*image));
    SDL_LockMutex(worker->mutex);
    if (worker->ready_count)
    {
        MarcusFramePreviewResult *result = &worker->ready[worker->ready_head];
        const MarcusPreviewPacket *packet = &worker->output.packet;
        marcus_preview_reply_dispose(&worker->output);
        worker->output = result->reply;
        memset(&result->reply, 0, sizeof(result->reply));
        worker->ready_head = (worker->ready_head + 1) % MARCUS_FRAME_PREVIEW_REQUEST_LIMIT;
        --worker->ready_count;
        image->scene = result->position.scene;
        image->frame = result->position.frame;
        image->width = (int)packet->width;
        image->height = (int)packet->height;
        image->pitch = (int)packet->pitch;
        image->rgba = packet->rgba.size ? packet->rgba.data : NULL;
        copy_error(&packet->error, error, capacity);
        SDL_SignalCondition(worker->wake);
        status = 1;
    }
    else if (worker->failure || worker->rejected.packet.error.size)
    {
        if (worker->failure)
        {
            if (error && capacity > 0)
                SDL_strlcpy(error, worker->failure, (size_t)capacity);
        }
        else
            copy_error(&worker->rejected.packet.error, error, capacity);
        status = -1;
    }
    SDL_UnlockMutex(worker->mutex);
    return status;
}
