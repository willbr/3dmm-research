#include "text_preview_host.h"
#include "journal_owner.h"
#include "preview_commands.h"
#include "preview_process.h"
#include <stdlib.h>
#include <string.h>

typedef struct MarcusTextPreviewSource
{
    SDL_AtomicInt references;
    MarcusFileLease *file;
    char *resources;
} MarcusTextPreviewSource;

typedef struct MarcusTextPreviewRequest
{
    MarcusTextPreviewSource *source;
    MarcusThumbnailView view;
} MarcusTextPreviewRequest;

typedef struct MarcusTextPreviewSession
{
    SDL_Process *process;
    MarcusTextPreviewSource *loaded;
} MarcusTextPreviewSession;

struct MarcusTextPreview
{
    SDL_Mutex *mutex;
    SDL_Condition *wake;
    SDL_Thread *thread;
    SDL_AtomicInt interrupted;
    int closing, requested, available;
    MarcusTextPreviewRequest desired;
    MarcusPreviewReply ready, output;
    const char *failure;
    char error[MARCUS_PREVIEW_MAX_TEXT + 1];
};

static void release_source(MarcusTextPreviewSource *source)
{
    if (source && SDL_AtomicDecRef(&source->references))
    {
        marcus_file_lease_release(source->file);
        SDL_free(source->resources);
        free(source);
    }
}

static void set_loaded(MarcusTextPreviewSession *session, MarcusTextPreviewSource *source)
{
    if (source == session->loaded)
        return;
    if (source)
        SDL_AtomicIncRef(&source->references);
    release_source(session->loaded);
    session->loaded = source;
}

static void close_session(MarcusTextPreviewSession *session)
{
    marcus_preview_process_close(session->process);
    session->process = NULL;
    set_loaded(session, NULL);
}

static const char *open_session(MarcusTextPreviewSession *session, MarcusTextPreviewSource *source)
{
    char *executable = marcus_preview_executable();
    const char *args[5];
    if (!executable)
        return "Cannot locate the text preview helper.";
    args[0] = executable;
    args[1] = marcus_file_lease_path(source->file);
    args[2] = source->resources;
    args[3] = "--text-live";
    args[4] = NULL;
    session->process = marcus_preview_process_start(args, 1, 1);
    SDL_free(executable);
    if (!session->process)
        return "Cannot launch the text preview helper.";
    set_loaded(session, source);
    return NULL;
}

/* Match the worker's quoted UTF-8 path grammar. Backslash escapes both
 * a literal backslash and a quote within the path. */
static char *quote_path(const char *path)
{
    const size_t length = strlen(path);
    char *quoted, *out;
    if (length > ((size_t)-1 - 3) / 2)
        return NULL;
    quoted = SDL_malloc(2 * length + 3);
    if (!quoted)
        return NULL;
    out = quoted;
    *out++ = '"';
    while (*path)
    {
        if (*path == '\\' || *path == '"')
            *out++ = '\\';
        *out++ = *path++;
    }
    *out++ = '"';
    *out = '\0';
    return quoted;
}

static char *format_request(const MarcusTextPreviewRequest *request, int load)
{
    const MarcusThumbnailView *view = &request->view;
    char *command = NULL, *path = NULL;
    int status;
    if (load && !(path = quote_path(marcus_file_lease_path(request->source->file))))
        return NULL;
    status = SDL_asprintf(&command, "%s%s%s%.6g %.6g %.6g %lu %lu\n", load ? "load " : "view ",
                          path ? path : "", load ? " " : "", (double)view->yaw, (double)view->pitch,
                          (double)view->zoom, (unsigned long)view->width, (unsigned long)view->height);
    SDL_free(path);
    return status >= 0 ? command : NULL;
}

static int interrupted(void *p)
{
    MarcusTextPreview *preview = p;
    return SDL_GetAtomicInt(&preview->interrupted);
}

static const char *render_request(MarcusTextPreview *preview, MarcusTextPreviewSession *session,
                                  const MarcusTextPreviewRequest *request, MarcusPreviewReply *reply)
{
    MarcusTextPreviewSource *source = request->source;
    char *command;
    int load, status;
    if (interrupted(preview))
        return NULL;
    if (!session->process || strcmp(session->loaded->resources, source->resources))
    {
        const char *failure;
        close_session(session);
        failure = open_session(session, source);
        if (failure)
            return failure;
    }
    load = session->loaded != source;
    command = format_request(request, load);
    if (!command)
        return "Cannot prepare the text preview request.";
    status = marcus_preview_process_request(session->process, command, strlen(command), 1, preview, interrupted, reply);
    SDL_free(command);
    if (status != MARCUS_PREVIEW_TRANSFER_OK)
        return marcus_preview_transfer_error(status, MARCUS_PREVIEW_TEXT);
    if (reply->packet.error.size)
    {
        /* A rejected load-and-view can have adopted the draft before the
         * camera failed. Retire the helper while both files are leased. */
        if (load) close_session(session);
        return NULL;
    }
    if (reply->packet.width != request->view.width || reply->packet.height != request->view.height)
        return "Invalid text preview dimensions.";
    set_loaded(session, source);
    return NULL;
}

static int SDLCALL preview_thread(void *p)
{
    MarcusTextPreview *preview = p;
    MarcusTextPreviewSession session = {0};
    for (;;)
    {
        MarcusTextPreviewRequest request;
        MarcusPreviewReply reply = {0};
        const char *failure;
        SDL_LockMutex(preview->mutex);
        while (!preview->closing && !preview->requested && !(session.process && interrupted(preview)))
            SDL_WaitCondition(preview->wake, preview->mutex);
        if (preview->closing)
        {
            SDL_UnlockMutex(preview->mutex);
            break;
        }
        if (!preview->requested)
        {
            SDL_UnlockMutex(preview->mutex);
            close_session(&session);
            continue;
        }
        request = preview->desired;
        SDL_AtomicIncRef(&request.source->references);
        preview->requested = 0;
        SDL_SetAtomicInt(&preview->interrupted, 0);
        SDL_UnlockMutex(preview->mutex);

        failure = render_request(preview, &session, &request, &reply);
        if (failure)
            close_session(&session);
        SDL_LockMutex(preview->mutex);
        if (!interrupted(preview))
        {
            marcus_preview_reply_dispose(&preview->ready);
            preview->ready = reply;
            preview->failure = failure;
            preview->available = 1;
            memset(&reply, 0, sizeof(reply));
        }
        SDL_UnlockMutex(preview->mutex);
        marcus_preview_reply_dispose(&reply);
        release_source(request.source);
    }
    close_session(&session);
    return 0;
}

MarcusTextPreview *text_preview_create(void)
{
    MarcusTextPreview *preview = calloc(1, sizeof(*preview));
    if (!preview)
        return NULL;
    preview->mutex = SDL_CreateMutex();
    preview->wake = SDL_CreateCondition();
    if (preview->mutex && preview->wake)
        preview->thread = SDL_CreateThread(preview_thread, "marcus-text-preview", preview);
    if (!preview->thread)
    {
        text_preview_destroy(preview);
        return NULL;
    }
    return preview;
}

void text_preview_destroy(MarcusTextPreview *preview)
{
    if (!preview)
        return;
    if (preview->thread)
    {
        SDL_LockMutex(preview->mutex);
        preview->closing = 1;
        SDL_SetAtomicInt(&preview->interrupted, 1);
        SDL_SignalCondition(preview->wake);
        SDL_UnlockMutex(preview->mutex);
        SDL_WaitThread(preview->thread, NULL);
    }
    release_source(preview->desired.source);
    marcus_preview_reply_dispose(&preview->ready);
    marcus_preview_reply_dispose(&preview->output);
    if (preview->wake) SDL_DestroyCondition(preview->wake);
    if (preview->mutex) SDL_DestroyMutex(preview->mutex);
    free(preview);
}

/* Interrupt the in-flight template while holding the publication lock. The
 * worker clears the flag only when it takes the next template or view. */
static void replace_request(MarcusTextPreview *preview, const MarcusTextPreviewRequest *request)
{
    MarcusTextPreviewSource *previous;
    SDL_LockMutex(preview->mutex);
    SDL_SetAtomicInt(&preview->interrupted, 1);
    previous = preview->desired.source;
    preview->desired = *request;
    preview->requested = request->source != NULL;
    preview->available = 0;
    preview->error[0] = '\0';
    marcus_preview_reply_dispose(&preview->ready);
    marcus_preview_reply_dispose(&preview->output);
    SDL_SignalCondition(preview->wake);
    SDL_UnlockMutex(preview->mutex);
    release_source(previous);
}

void text_preview_stop(MarcusTextPreview *preview)
{
    const MarcusTextPreviewRequest empty = {0};
    if (preview)
        replace_request(preview, &empty);
}

int text_preview_start_sized(MarcusTextPreview *preview, MarcusPlayer *player, int object, const MarcusText *text,
                             const char *resources, float yaw, float pitch, float zoom, int width, int height)
{
    MarcusTextPreviewRequest request;
    MarcusTextPreviewSource *source;
    int status;
    char error[sizeof(preview->error)];
    if (!preview || !text || !resources || width < 1 || height < 1 || width > 1024 || height > 1024)
        return 0;
    source = calloc(1, sizeof(*source));
    if (!source || !(source->resources = SDL_strdup(resources)))
    {
        free(source);
        SDL_strlcpy(preview->error, "Cannot allocate the text preview request.", sizeof(preview->error));
        return 0;
    }
    status = marcus_text_preview_prepare(player, object, text, &source->file, error, sizeof(error));
    if (status <= 0)
    {
        SDL_free(source->resources);
        free(source);
        if (!status) text_preview_stop(preview);
        SDL_strlcpy(preview->error, error, sizeof(preview->error));
        return 0;
    }
    SDL_SetAtomicInt(&source->references, 1);
    request.source = source;
    request.view.yaw = yaw;
    request.view.pitch = pitch;
    request.view.zoom = zoom;
    request.view.width = (MMU32)width;
    request.view.height = (MMU32)height;
    replace_request(preview, &request);
    return 1;
}

int text_preview_start(MarcusTextPreview *preview, MarcusPlayer *player, int object, const MarcusText *text,
                       const char *resources, float yaw, float pitch, float zoom)
{
    return text_preview_start_sized(preview, player, object, text, resources, yaw, pitch, zoom, 480, 360);
}

int text_preview_view(MarcusTextPreview *preview, float yaw, float pitch, float zoom)
{
    int loaded;
    if (!preview)
        return 0;
    SDL_LockMutex(preview->mutex);
    loaded = preview->desired.source != NULL;
    if (loaded)
    {
        MarcusThumbnailView *view = &preview->desired.view;
        if (view->yaw != yaw || view->pitch != pitch || view->zoom != zoom)
        {
            view->yaw = yaw;
            view->pitch = pitch;
            view->zoom = zoom;
            preview->requested = 1;
            SDL_SignalCondition(preview->wake);
        }
    }
    SDL_UnlockMutex(preview->mutex);
    return loaded;
}

int text_preview_poll(MarcusTextPreview *preview, MarcusImage *image)
{
    const MarcusPreviewPacket *packet;
    const char *failure;
    if (!preview || !image)
        return 0;
    SDL_LockMutex(preview->mutex);
    if (!preview->available)
    {
        SDL_UnlockMutex(preview->mutex);
        return 0;
    }
    preview->available = 0;
    marcus_preview_reply_dispose(&preview->output);
    preview->output = preview->ready;
    memset(&preview->ready, 0, sizeof(preview->ready));
    failure = preview->failure;
    SDL_UnlockMutex(preview->mutex);

    packet = &preview->output.packet;
    if (failure)
        SDL_strlcpy(preview->error, failure, sizeof(preview->error));
    else
    {
        if (packet->error.size)
            memcpy(preview->error, packet->error.data, packet->error.size);
        preview->error[packet->error.size] = '\0';
    }
    if (failure || packet->error.size)
        return -1;
    memset(image, 0, sizeof(*image));
    image->width = (int)packet->width;
    image->height = (int)packet->height;
    image->pitch = (int)packet->pitch;
    image->rgba = packet->rgba.data;
    return 1;
}

const char *text_preview_error(const MarcusTextPreview *preview)
{
    return preview ? preview->error : "Cannot allocate the preview worker.";
}
