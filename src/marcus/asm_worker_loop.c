#include "asm_wire.h"
#include "mm/preview_render.h"
#include <stdlib.h>
#include <string.h>

typedef char RequestLayout[(sizeof(MarcusASMRequest) == 80 &&
                            offsetof(MarcusASMRequest, snapshot_bytes) == 76) ? 1 : -1];
typedef char ReplyLayout[(sizeof(MarcusASMReply) == 216 && offsetof(MarcusASMReply, scene_camera) == 136 &&
                          offsetof(MarcusASMProjection, orthographic) == 72) ? 1 : -1];
typedef char PlacementLayout[(sizeof(MMMovieActorPlacement) == 64) ? 1 : -1];

void marcus_asm_read_view(const MarcusASMRequest *r, MMPreviewView *view)
{
    view->width = r->width;
    view->height = r->height;
    view->yaw = r->yaw;
    view->pitch = r->pitch;
    view->zoom = r->zoom;
    view->roll = r->roll;
    view->vertical_fov = r->fov;
    view->near_clip = r->near_clip;
    view->position[0] = r->x;
    view->position[1] = r->y;
    view->position[2] = r->z;
    view->object = r->orbit_object;
    view->display = r->display_mode;
    view->axis = r->axis_view;
    view->authored = (r->flags & MARCUS_ASM_AUTHORED) != 0;
    view->output_resolution = (r->flags & MARCUS_ASM_OUTPUT_RESOLUTION) != 0;
    view->free_camera = (r->flags & MARCUS_ASM_FREE_CAMERA) != 0;
    view->frame_camera = (r->flags & MARCUS_ASM_FRAME_CAMERA) != 0;
    view->stable_orbit = (r->flags & MARCUS_ASM_STABLE_ORBIT) != 0;
    view->depth = (r->flags & MARCUS_ASM_DEPTH) != 0;
    view->fit_depth = (r->flags & MARCUS_ASM_FIT_DEPTH) != 0;
    view->orthographic = (r->flags & MARCUS_ASM_ORTHOGRAPHIC) != 0;
    view->rasterizer = 0;
}

static int valid_request(const MarcusASMRequest *request)
{
    return request->magic == MARCUS_ASM_MAGIC && request->scene >= 0 &&
           request->width >= 64 && request->height >= 64 && request->width <= 4096 && request->height <= 4096 &&
           request->placement_count <= 100000UL && request->snapshot_bytes <= MARCUS_ASM_SNAPSHOT_PATH_LIMIT;
}

static int apply_request(const MarcusASMRequest *request, const unsigned char *payload,
                         const MarcusASMWorkerServices *s, MarcusASMOutput *frame)
{
    s->begin(s->context);
    if (request->snapshot_bytes && !s->snapshot(s->context,
        (const char *)(payload + (size_t)request->placement_count * sizeof(MMMovieActorPlacement)), request->scene))
        return 0;
    return s->position(s->context, request->scene, request->frame, (request->flags & MARCUS_ASM_RESET_ORBIT) != 0) &&
           s->placements(s->context, (const MMMovieActorPlacement *)payload, request->placement_count) &&
           s->render(s->context, request, frame);
}

static int write_frame(FILE *stream, const MarcusASMWorkerServices *s,
                       MarcusASMOutput *frame, int rendered)
{
    const char *error = NULL;
    size_t error_bytes = 0;
    if (!rendered)
    {
        error = s->error(s->context, &error_bytes);
        if (!error_bytes)
        {
            error = "ASM geometry rendering failed.";
            error_bytes = strlen(error);
        }
        memset(&frame->reply, 0, sizeof(frame->reply));
        frame->reply.error_bytes = (MMU32)error_bytes;
        frame->reply.camera.move_speed = 1;
        frame->reply.camera.vertical_fov = 45;
    }
    frame->reply.magic = MARCUS_ASM_MAGIC;
    if (fwrite(&frame->reply, sizeof(frame->reply), 1, stream) != 1)
        return 0;
    if (rendered)
    {
        if (fwrite(frame->rgba, 1, frame->rgba_bytes, stream) != frame->rgba_bytes ||
            (frame->depth_bytes && fwrite(frame->depth, 1, frame->depth_bytes, stream) != frame->depth_bytes))
            return 0;
    }
    else if (fwrite(error, 1, error_bytes, stream) != error_bytes)
        return 0;
    return fflush(stream) == 0;
}

int marcus_asm_worker_run(FILE *input, FILE *output, const MarcusASMWorkerServices *s)
{
    static const MMU32 hello[] = {MARCUS_ASM_MAGIC, 32};
    unsigned char *payload = NULL;
    size_t capacity = 0;
    int status = 1;
    MarcusASMRequest request;
    if (fwrite(hello, sizeof(hello), 1, output) != 1 || fflush(output))
        return 1;
    while (fread(&request, sizeof(request), 1, input) == 1)
    {
        MarcusASMOutput frame = {0};
        size_t bytes, needed;
        int rendered;
        if (!valid_request(&request))
        {
            status = 2;
            goto done;
        }
        bytes = (size_t)request.placement_count * sizeof(MMMovieActorPlacement) + request.snapshot_bytes;
        needed = bytes + (request.snapshot_bytes != 0);
        if (needed > capacity)
        {
            unsigned char *grown = realloc(payload, needed);
            if (!grown)
                goto done;
            payload = grown;
            capacity = needed;
        }
        if (bytes && fread(payload, 1, bytes, input) != bytes)
        {
            status = 2;
            goto done;
        }
        if (request.snapshot_bytes)
        {
            if (memchr(payload + bytes - request.snapshot_bytes, 0, request.snapshot_bytes))
            {
                status = 2;
                goto done;
            }
            payload[bytes] = 0;
        }
        rendered = apply_request(&request, payload, s, &frame);
        if (!write_frame(output, s, &frame, rendered))
            goto done;
    }
    status = feof(input) ? 0 : 1;
done:
    free(payload);
    return status;
}
