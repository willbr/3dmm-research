#include "asm_wire.h"
#include "scene_preview.h"
#include "mm/preview_frame.h"
#include "mm/preview_session.h"
#include <SDL3/SDL_main.h>
#include <fcntl.h>
#include <io.h>
#include <string.h>

#ifndef MARCUS_X86_ASM
#error The ASM worker must link the original 32-bit MASM implementation.
#endif

typedef struct WorkerHost
{
    const char *base, *resources, *fonts;
    MarcusScenePreview *preview;
    MMPreviewOwnedFrame frame;
    const char *failure;
} WorkerHost;

static void begin(void *context) { ((WorkerHost *)context)->failure = NULL; }

static int apply_snapshot(void *context, const char *path, MMI32 scene)
{
    WorkerHost *host = context;
    if (!host->preview)
        host->preview = marcus_scene_preview_open(host->base, host->resources, host->fonts, &host->failure);
    if (!host->preview)
        return 0;
    if (marcus_scene_preview_apply(host->preview, path, scene))
        return 1;
    host->failure = marcus_scene_preview_error(host->preview);
    return 0;
}

static int position(void *context, MMI32 scene, MMI32 frame, int reset_orbit)
{
    WorkerHost *host = context;
    MMPreviewSession *session;
    if (!host->preview)
    {
        host->failure = "A scene snapshot is required before rendering.";
        return 0;
    }
    session = marcus_scene_preview_session(host->preview);
    if ((marcus_scene_preview_selected(host->preview) != scene && !marcus_scene_preview_select(host->preview, scene)) ||
        (session->live.status.frame != frame && !marcus_scene_preview_seek(host->preview, frame)))
    {
        host->failure = marcus_scene_preview_error(host->preview);
        return 0;
    }
    if (reset_orbit)
        mm_preview_orbit_reset(&session->orbit);
    return 1;
}

static int placements(void *context, const MMMovieActorPlacement *rows, MMU32 count)
{
    WorkerHost *host = context;
    MMPreviewSession *session = marcus_scene_preview_session(host->preview);
    if (mm_preview_frame_replay_placements(session, rows, count) == MM_MOVIE_REPLAY_OK)
        return 1;
    host->failure = "Invalid ASM object placement.";
    return 0;
}

static void read_view(const MarcusASMRequest *r, MMPreviewView *view)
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
}

static void write_projection(MarcusASMProjection *out, const MMPreviewProjection *view)
{
    out->valid = view->valid != 0;
    memcpy(out->transform, view->transform, sizeof(out->transform));
    out->vertical_fov = view->vertical_fov;
    out->aspect = view->aspect;
    out->near_clip = view->near_clip;
    out->far_clip = view->far_clip;
    out->display_depth = view->display_depth;
    out->orthographic = view->orthographic != 0;
    out->ortho_height = view->ortho_height;
}

static int render(void *context, const MarcusASMRequest *request, MarcusASMOutput *out)
{
    WorkerHost *host = context;
    const MMPreviewImage *image = &host->frame.image;
    MMPreviewSession *session = marcus_scene_preview_session(host->preview);
    MMPreviewFrameHost renderer = {0};
    MMPreviewView view = {0};
    size_t pixels;
    read_view(request, &view);
    renderer.defer_presentation = 1;
    if (mm_preview_frame_render_owned(session, &view, &host->frame, 0, &renderer) != MM_PREVIEW_OK)
        return 0;
    out->reply.width = image->width;
    out->reply.height = image->height;
    out->reply.covered = image->covered;
    out->reply.depth = image->depth != NULL;
    out->reply.camera.x = image->position[0];
    out->reply.camera.y = image->position[1];
    out->reply.camera.z = image->position[2];
    out->reply.camera.yaw = image->yaw;
    out->reply.camera.pitch = image->pitch;
    out->reply.camera.move_speed = image->move_speed;
    out->reply.camera.roll = image->roll;
    out->reply.camera.vertical_fov = image->vertical_fov;
    write_projection(&out->reply.projection, &image->projection);
    write_projection(&out->reply.scene_camera, &image->scene_camera);
    pixels = (size_t)image->width * image->height;
    out->rgba = image->rgba;
    out->rgba_bytes = pixels * 4;
    out->depth = image->depth;
    out->depth_bytes = image->depth ? pixels * sizeof(float) : 0;
    return 1;
}

static const char *error_message(void *context, size_t *bytes)
{
    const WorkerHost *host = context;
    *bytes = host->failure ? strlen(host->failure) : 0;
    return host->failure;
}

int main(int argc, char **argv)
{
    WorkerHost host = {0};
    MarcusASMWorkerServices services = {NULL, begin, apply_snapshot, position, placements, render, error_message};
    int status;
    if (argc != 5 || strcmp(argv[3], "--scene-snapshot"))
        return 2;
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    host.base = argv[1];
    host.resources = argv[2];
    host.fonts = argv[4];
    services.context = &host;
    status = marcus_asm_worker_run(stdin, stdout, &services);
    mm_preview_owned_frame_clear(&host.frame);
    marcus_scene_preview_close(host.preview);
    return status;
}
