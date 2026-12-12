#include "asm_renderer.h"
#include "asm_wire.h"
#include "preview_process.h"
#include "scene_render_snapshot.h"
#include "mm/file_diagnostics.h"
#include "mm/native_path.h"
#include "mm/preview_frame.h"
#include <stdlib.h>
#include <string.h>

struct MarcusASMRenderer
{
    MarcusSceneRenderSnapshot *snapshot;
    SDL_Process *process;
    SDL_IOStream *input, *output;
};

static const char unavailable[] =
    "BRender CPU ASM requires the 32-bit marcus-asm-worker.exe. Build build/marcus-x86 or place it beside Marcus.";
static const char transfer_failed[] = "The x86 ASM renderer exited or timed out.";

#ifdef _WIN32
static int regular_file(const char *path)
{
    int error;
    return mm_native_path_is_regular_utf8(path, &error) == 1;
}

static char *worker_path(void)
{
    const char *override = SDL_getenv("MARCUS_ASM_WORKER");
    const char *base;
    char *sibling;
    if (override)
        return SDL_strdup(override);
    base = SDL_GetBasePath();
    if (SDL_asprintf(&sibling, "%smarcus-asm-worker.exe", base ? base : "") < 0)
        return NULL;
#ifdef MARCUS_ASM_WORKER_PATH
    if (!regular_file(sibling))
    {
        SDL_free(sibling);
        return SDL_strdup(MARCUS_ASM_WORKER_PATH);
    }
#endif
    return sibling;
}
#endif

const char *marcus_asm_renderer_unavailable(void)
{
#ifdef _WIN32
    char *path = worker_path();
    int ready;
    if (!path)
        return mm_diagnostic_memory_error();
    ready = regular_file(path);
    SDL_free(path);
    if (ready)
        return NULL;
#endif
    return unavailable;
}

void marcus_asm_renderer_close(MarcusASMRenderer *renderer)
{
    if (renderer)
    {
        if (renderer->process && renderer->input)
        {
            const Uint64 deadline = SDL_GetTicks() + 100;
            int status;
            SDL_CloseIO(renderer->input);
            while (!SDL_WaitProcess(renderer->process, 0, &status) && SDL_GetTicks() < deadline)
                SDL_Delay(1);
        }
        marcus_preview_process_close(renderer->process);
        marcus_scene_render_snapshot_release(renderer->snapshot);
        free(renderer);
    }
}

static int exchange(SDL_IOStream *stream, const void *send, void *receive, size_t bytes)
{
    return marcus_preview_process_transfer(stream, send, receive, bytes, 90000) == MARCUS_PREVIEW_TRANSFER_OK;
}

MarcusASMRenderer *marcus_asm_renderer_open(MarcusSceneRenderSnapshot *snapshot, const char *resources, MarcusASMError *error)
{
    error->message = unavailable;
    error->owned = NULL;
#ifdef _WIN32
    {
        MarcusASMRenderer *renderer;
        char *path = worker_path();
        const char *args[6];
        MMU32 hello[2];
        if (!path)
        {
            error->message = mm_diagnostic_memory_error();
            return NULL;
        }
        if (!regular_file(path))
        {
            SDL_free(path);
            return NULL;
        }
        renderer = calloc(1, sizeof(*renderer));
        if (!renderer)
        {
            SDL_free(path);
            error->message = mm_diagnostic_memory_error();
            return NULL;
        }
        renderer->snapshot = marcus_scene_render_snapshot_pin(snapshot);
        args[0] = path;
        args[1] = marcus_scene_render_base(snapshot);
        args[2] = resources;
        args[3] = "--scene-snapshot";
        args[4] = marcus_scene_render_fonts(snapshot);
        args[5] = NULL;
        renderer->process = marcus_preview_process_start(args, 1, 1);
        SDL_free(path);
        if (!renderer->process)
        {
            const char *parts[2];
            parts[0] = "Cannot start x86 ASM renderer: ";
            parts[1] = SDL_GetError();
            error->owned = mm_diagnostic_join(parts, 2);
            error->message = error->owned ? error->owned : mm_diagnostic_memory_error();
        }
        else
        {
            renderer->input = SDL_GetProcessInput(renderer->process);
            renderer->output = SDL_GetProcessOutput(renderer->process);
            if (!renderer->input || !renderer->output)
                error->message = "Cannot open x86 ASM renderer streams.";
            else if (!exchange(renderer->output, NULL, hello, sizeof(hello)))
                error->message = "The x86 ASM renderer exited or timed out. Rebuild marcus-asm-worker and Marcus together.";
            else if (hello[0] != MARCUS_ASM_MAGIC || hello[1] != 32)
                error->message = "The x86 ASM renderer helper is outdated or incompatible. Rebuild marcus-asm-worker and Marcus together.";
            else
            {
                error->message = NULL;
                return renderer;
            }
        }
        marcus_asm_renderer_close(renderer);
    }
#else
    (void)snapshot;
    (void)resources;
#endif
    return NULL;
}

static const char *read_error(SDL_IOStream *stream, size_t bytes, char **owned)
{
    char *message = malloc(bytes + 1);
    if (!message)
        return mm_diagnostic_memory_error();
    if (!exchange(stream, NULL, message, bytes))
    {
        free(message);
        return transfer_failed;
    }
    message[bytes] = '\0';
    *owned = message;
    return message;
}

static const char *receive_frame(SDL_IOStream *stream, const MarcusASMReply *reply, MMPreviewOwnedFrame *output)
{
    const size_t pixels = (size_t)reply->width * reply->height;
    MMPreviewOwnedFrame received = {0};
    MMPreviewImage *image = &received.image;
    if (!mm_preview_owned_frame_allocate(&received, reply->width, reply->height, reply->depth))
        return mm_diagnostic_memory_error();
    if (!exchange(stream, NULL, image->rgba, pixels * 4) ||
        (image->depth && !exchange(stream, NULL, image->depth, pixels * sizeof(float))))
    {
        mm_preview_owned_frame_clear(&received);
        return transfer_failed;
    }
    image->covered = reply->covered;
    image->position[0] = reply->camera.x;
    image->position[1] = reply->camera.y;
    image->position[2] = reply->camera.z;
    image->yaw = reply->camera.yaw;
    image->pitch = reply->camera.pitch;
    image->roll = reply->camera.roll;
    image->move_speed = reply->camera.move_speed;
    image->vertical_fov = reply->camera.vertical_fov;
    marcus_asm_read_projection(&reply->projection, &image->projection);
    marcus_asm_read_projection(&reply->scene_camera, &image->scene_camera);
    mm_preview_owned_frame_clear(output);
    *output = received;
    return NULL;
}

static const char *draw_frame(MarcusASMRenderer *renderer, const MarcusASMFrame *frame,
                              MMPreviewOwnedFrame *output, char **owned)
{
    const char *path = frame->snapshot ? marcus_scene_render_request(frame->snapshot) : "";
    const size_t length = strlen(path);
    const MMPreviewView *view = frame->view;
    MarcusASMRequest request;
    MarcusASMReply reply;
    if (length > MARCUS_ASM_SNAPSHOT_PATH_LIMIT)
        return "The ASM scene snapshot path is too long.";
    if (frame->placement_count > MARCUS_ASM_PLACEMENT_LIMIT || (frame->placement_count && !frame->placements))
        return "Invalid ASM object placement.";
    marcus_asm_write_view(&request, frame->scene, frame->frame, view);
    if (frame->reset_orbit)
        request.flags |= MARCUS_ASM_RESET_ORBIT;
    request.placement_count = frame->placement_count;
    request.snapshot_bytes = (MMU32)length;
    if (!exchange(renderer->input, &request, NULL, sizeof(request)) ||
        !exchange(renderer->input, frame->placements, NULL, (size_t)frame->placement_count * sizeof(*frame->placements)) ||
        !exchange(renderer->input, path, NULL, length) || !SDL_FlushIO(renderer->input) ||
        !exchange(renderer->output, NULL, &reply, sizeof(reply)))
        return transfer_failed;
    if (reply.magic != MARCUS_ASM_MAGIC || reply.error_bytes > MARCUS_ASM_ERROR_LIMIT || reply.depth > 1 ||
        reply.width > 4096 || reply.height > 4096)
        return "Invalid x86 ASM renderer response.";
    if (reply.error_bytes)
        return read_error(renderer->output, reply.error_bytes, owned);
    if (reply.width != view->width || reply.height != view->height)
        return "ASM renderer returned unexpected dimensions.";
    return receive_frame(renderer->output, &reply, output);
}

int marcus_asm_renderer_draw(MarcusASMRenderer *renderer, const MarcusASMFrame *frame,
                            MMPreviewOwnedFrame *output, MarcusASMError *error)
{
    error->owned = NULL;
    error->message = draw_frame(renderer, frame, output, &error->owned);
    if (error->message)
        return 0;
    if (frame->snapshot && renderer->snapshot != frame->snapshot)
    {
        MarcusSceneRenderSnapshot *next = marcus_scene_render_snapshot_pin(frame->snapshot);
        marcus_scene_render_snapshot_release(renderer->snapshot);
        renderer->snapshot = next;
    }
    return 1;
}
