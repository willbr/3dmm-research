#include "render_plan.h"
#include "camera_guide.h"
#include "caption_catalog.h"
#include "caption_playback.h"
#include "mm/preview_frame.h"
#include "mm/preview_pick.h"
#include "mm/preview_session.h"
#include <string.h>

MarcusProjection marcus_render_projection(const MMPreviewProjection *source)
{
    MarcusProjection result = {0};
    result.valid = source->valid;
    memcpy(result.transform, source->transform, sizeof(result.transform));
    result.vertical_fov = source->vertical_fov;
    result.aspect = source->aspect;
    result.near_clip = source->near_clip;
    result.far_clip = source->far_clip;
    result.display_depth = source->display_depth;
    result.orthographic = source->orthographic;
    result.ortho_height = source->ortho_height;
    return result;
}

int marcus_render_frame(const MarcusFrameRender *render, const MMPreviewView *input, MarcusImage *image,
                        const MarcusFrameRenderHost *host, int *caption_status)
{
    MMPreviewSessionPlayback *playback = &render->session->playback;
    MMPreviewOwnedFrame *frame = render->frame;
    MMPreviewImage *rendered = &frame->image;
    MMPreviewView view = *input;
    MarcusRenderRequest request;
    MarcusRenderPlan plan;
    const MMU32 *hidden;
    int editing;

    *caption_status = 0;
    request.width = view.width;
    request.height = view.height;
    request.renderer = render->renderer;
    request.authored = view.authored;
    request.free_camera = view.free_camera;
    request.palette_animating = mm_graphics_movie_frames_has_palette(&playback->presentation.frames);
    request.transitioning = playback->presentation.clock.transition != 0;
    if (!marcus_render_plan(&request, render->options, &plan))
        return MARCUS_FRAME_SIZE;

    view.output_resolution = 1;
    view.fit_depth = 1;
    view.width = plan.width;
    view.height = plan.height;
    view.display = render->options->display_mode;
    view.orthographic = plan.orthographic;
    view.axis = plan.axis;
    view.depth = plan.depth;
    if (view.axis)
    {
        view.roll = 0;
        view.vertical_fov = 45;
    }
    if (host->configure(host->context) <= 0 || !image || playback->selected < 0)
        return MARCUS_FRAME_FAILED;
    if ((plan.use_worker ? host->worker(host->context, &view, frame)
                         : host->raster(host->context, &view, plan.palette, frame)) <= 0)
        return MARCUS_FRAME_FAILED;
    hidden = marcus_caption_target_resolve(render->caption, render->document, playback->selected, &editing);
    *caption_status = marcus_caption_paint_frame(render->session, rendered, plan.movie, hidden, editing,
                                               host->caption_fonts);
    if (*caption_status)
        return MARCUS_FRAME_FAILED;
    if (plan.scale > 1 && !mm_preview_owned_frame_reduce(frame, plan.width, plan.height, plan.scale))
        return MARCUS_FRAME_REDUCTION;
    if (plan.movie && mm_preview_frame_present_movie(render->session, rendered, frame->indices) != MM_PREVIEW_OK)
        return MARCUS_FRAME_MEMORY;

    image->width = (int)rendered->width;
    image->height = (int)rendered->height;
    image->pitch = image->width * 4;
    image->rgba = rendered->rgba;
    memset(image->content_rect, 0, sizeof(image->content_rect));
    image->camera.x = rendered->position[0];
    image->camera.y = rendered->position[1];
    image->camera.z = rendered->position[2];
    image->camera.yaw = rendered->yaw;
    image->camera.pitch = rendered->pitch;
    image->camera.move_speed = rendered->move_speed;
    image->projection = marcus_render_projection(&rendered->projection);
    image->scene_camera = marcus_render_projection(&rendered->scene_camera);
    image->scene = playback->selected;
    image->frame = mm_preview_frame_asset_status(render->session)->frame;
    image->authored_camera = plan.movie;
    image->document = render->document;
    if (plan.grid && rendered->depth)
        camera_blend_ground_grid(image, rendered->rgba, rendered->depth);
    return MARCUS_FRAME_OK;
}

int marcus_render_object_bounds(const MMPreviewSession *session, int object, MarcusBounds *bounds)
{
    MMPreviewFrameBounds native;
    if (!bounds || !mm_preview_frame_actor_bounds(session, object, &native))
        return 0;
    bounds->valid = native.valid;
    memcpy(bounds->corners, native.corners, sizeof(bounds->corners));
    bounds->colour = native.colour;
    return 1;
}

typedef struct CameraThumbnailPaint
{
    const MarcusCameraThumbnail *thumbnail;
    MarcusCameraThumbnailStatus *status;
} CameraThumbnailPaint;

static void paint_camera_thumbnail(void *context)
{
    const CameraThumbnailPaint *paint = context;
    const MarcusCameraThumbnail *request = paint->thumbnail;
    MMPreviewFrameHost host = {0};
    MMPreviewView view = {0};
    if (request->diagnostics)
    {
        host.begin = request->diagnostics->begin;
        host.healthy = request->diagnostics->healthy;
    }
    host.defer_presentation = 1;
    view.width = 160;
    view.height = 120;
    view.zoom = 1;
    view.vertical_fov = 45;
    view.authored = 1;
    view.output_resolution = 1;
    view.object = -1;
    paint->status->render = mm_preview_frame_render_owned(request->session, &view, request->frame, 0, &host);
    if (paint->status->render == MM_PREVIEW_OK)
        paint->status->caption = marcus_caption_paint_frame(request->session, &request->frame->image, 1,
                                                           NULL, 0, request->fonts);
}

int marcus_render_camera_thumbnail(const MarcusCameraThumbnail *request, unsigned long camera, MarcusImage *image,
                                   MarcusCameraThumbnailStatus *status)
{
    const MarcusCameraThumbnailStatus initial = {0};
    MMPreviewSession *session = request->session;
    const MMPreviewLiveStatus *live = mm_preview_frame_asset_status(session);
    const MMPreviewImage *frame = &request->frame->image;
    CameraThumbnailPaint paint;
    *status = initial;
    if (!image || session->playback.selected < 0 || camera >= live->camera_count)
        return 0;
    if (request->diagnostics && request->diagnostics->begin)
        request->diagnostics->begin(NULL);
    paint.thumbnail = request;
    paint.status = status;
    status->camera = mm_preview_frame_with_camera(session, (MMU32)camera, &paint, paint_camera_thumbnail);
    if (status->camera != MM_PREVIEW_CAMERA_OK || status->render != MM_PREVIEW_OK || status->caption)
        return 0;
    image->width = (int)frame->width;
    image->height = (int)frame->height;
    image->pitch = image->width * 4;
    image->rgba = frame->rgba;
    image->scene_camera = marcus_render_projection(&frame->scene_camera);
    image->scene = session->playback.selected;
    image->frame = live->frame;
    return 1;
}

int marcus_frame_pick_geometry(void *context, const MMPreviewProjection *projection, int authored,
                               MMU32 width, MMU32 height, int x, int y, MMI32 *object, float *distance)
{
    const MarcusFramePickGeometry *geometry = context;
    const MMPreviewFrameActorDiagnostics *diagnostics = geometry->diagnostics;
    if (diagnostics && diagnostics->begin)
        diagnostics->begin(NULL);
    return mm_preview_frame_pick(geometry->session, projection, authored, 1, width, height, x, y,
                                 object, distance, NULL, diagnostics ? diagnostics->healthy : NULL);
}

static MMPreviewProjection pick_projection(const MarcusProjection *source)
{
    MMPreviewProjection result = {0};
    result.valid = source->valid != 0;
    result.orthographic = source->orthographic != 0;
    memcpy(result.transform, source->transform, sizeof(result.transform));
    result.vertical_fov = source->vertical_fov;
    result.aspect = source->aspect;
    result.near_clip = source->near_clip;
    result.far_clip = source->far_clip;
    result.display_depth = source->display_depth;
    result.ortho_height = source->ortho_height;
    return result;
}

int marcus_pick_frame(MMPreviewSession *session, MMI32 frame, unsigned long document, const MarcusImage *image,
                      int x, int y, int *object, const MarcusFramePickHost *host, MarcusFramePickStatus *status)
{
    const MMPreviewSessionPlayback *playback = &session->playback;
    MMPreviewOwnedFrame canvas = {0};
    MMPreviewImage *captions = &canvas.image;
    MMPreviewProjection projection;
    MMI32 selected;
    float distance;
    size_t pixel;
    int authored;

    status->geometry = MM_PREVIEW_PICK_OK;
    status->caption = 0;
    if (object)
        *object = -1;
    if (!image || !object || playback->selected < 0 || image->scene != playback->selected ||
        image->frame != frame || image->document != document)
        return MARCUS_PICK_STALE;
    authored = image->authored_camera != 0;
    /* A transition can show the outgoing scene while the work view is live. */
    if (authored && playback->presentation.clock.transition)
        return MARCUS_PICK_OK;
    projection = pick_projection(&image->projection);
    status->geometry = host->geometry(host->context, &projection, authored, image->width, image->height, x, y,
                                      &selected, &distance);
    if (status->geometry != MM_PREVIEW_PICK_OK)
        return MARCUS_PICK_FAILED;
    if (selected < 0)
        return MARCUS_PICK_OK;
    *object = selected;

    /* Paint only captions over the hit. Any nonzero alpha blocks selection. */
    if (!mm_preview_owned_frame_allocate(&canvas, image->width, image->height, !authored))
        return MARCUS_PICK_MEMORY;
    captions->projection = projection;
    captions->scene_camera = pick_projection(&image->scene_camera);
    pixel = (size_t)y * image->width + x;
    if (captions->depth)
        captions->depth[pixel] = distance;
    status->caption = marcus_caption_paint_frame(session, captions, authored, NULL, 0, host->caption_fonts);
    if (status->caption != MM_CAPTION_RUNS_MEMORY && (status->caption || captions->rgba[pixel * 4 + 3]))
        *object = -1;
    mm_preview_owned_frame_clear(&canvas);
    return status->caption ? MARCUS_PICK_FAILED : MARCUS_PICK_OK;
}
