#include "render_plan.h"
#include "camera_guide.h"
#include "caption_catalog.h"
#include "caption_playback.h"
#include "costume_edit.h"
#include "mm/preview_frame.h"
#include "mm/preview_pick.h"
#include "mm/preview_session.h"
#include "mm/scene_thumbnail.h"
#include <float.h>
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

static void publish_pixels(MarcusImage *image, const MMPreviewImage *frame)
{
    image->width = (int)frame->width;
    image->height = (int)frame->height;
    image->pitch = image->width * 4;
    image->rgba = frame->rgba;
}

static MMPreviewFrameHost deferred_frame_host(const MMPreviewFrameActorDiagnostics *diagnostics)
{
    MMPreviewFrameHost host = {0};
    if (diagnostics)
    {
        host.begin = diagnostics->begin;
        host.healthy = diagnostics->healthy;
    }
    host.defer_presentation = 1;
    return host;
}

int marcus_render_local_frame(MMPreviewSession *session, const MMPreviewView *input, MMPreviewOwnedFrame *frame,
                              int indices, const MMPreviewFrameHost *raster)
{
    MMPreviewView view = *input;
    MMPreviewFrameHost host = {0};
    if (raster)
        host = *raster;
    host.defer_presentation = 1;
    view.rasterizer = host.raster_begin != NULL;
    return mm_preview_frame_render_owned(session, &view, frame, indices, &host);
}

int marcus_render_frame(const MarcusFrameRender *render, const MMPreviewView *input, MarcusImage *image,
                        const MarcusFrameRenderHost *host, MarcusFrameRenderStatus *status)
{
    MMPreviewSessionPlayback *playback = &render->session->playback;
    MMPreviewOwnedFrame *frame = render->frame;
    MMPreviewImage *rendered = &frame->image;
    MMPreviewView view = *input;
    MarcusRenderRequest request;
    MarcusRenderPlan plan;
    const MMU32 *hidden;
    int editing;

    status->render = MM_PREVIEW_OK;
    status->caption = 0;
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
    if (plan.use_worker)
    {
        if (host->worker(host->context, &view, frame) <= 0)
            return MARCUS_FRAME_FAILED;
    }
    else
    {
        status->render = marcus_render_local_frame(render->session, &view, frame, plan.palette, host->raster);
        if (status->render != MM_PREVIEW_OK)
            return MARCUS_FRAME_FAILED;
    }
    hidden = marcus_caption_target_resolve(render->caption, render->document, playback->selected, &editing);
    status->caption = marcus_caption_paint_frame(render->session, rendered, plan.movie, hidden, editing,
                                               host->caption_fonts);
    if (status->caption)
        return MARCUS_FRAME_FAILED;
    if (plan.scale > 1 && !mm_preview_owned_frame_reduce(frame, plan.width, plan.height, plan.scale))
        return MARCUS_FRAME_REDUCTION;
    if (plan.movie && mm_preview_frame_present_movie(render->session, rendered, frame->indices) != MM_PREVIEW_OK)
        return MARCUS_FRAME_MEMORY;

    publish_pixels(image, rendered);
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
    const MMPreviewFrameHost host = deferred_frame_host(request->diagnostics);
    MMPreviewView view = {0};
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
    publish_pixels(image, frame);
    image->scene_camera = marcus_render_projection(&frame->scene_camera);
    image->scene = session->playback.selected;
    image->frame = live->frame;
    return 1;
}

int marcus_render_scene_thumbnail(const MMPreviewSession *session, MMU32 type, MMU32 number, MMPreviewOwnedFrame *frame,
                                  MarcusImage *image, void (*begin)(void))
{
    const int status = mm_preview_frame_scene_thumbnail(session, type, number, frame, begin);
    if (status == MM_SCENE_THUMBNAIL_OK)
        publish_pixels(image, &frame->image);
    return status;
}

int marcus_board_preview_palette(const MMPreviewSession *session, unsigned palette[256])
{
    unsigned colour;
    if (session->playback.selected < 0)
        return 0;
    for (colour = 0; colour < 256; ++colour)
        palette[colour] = mm_preview_frame_presentation_colour(session, 0xfe000000UL | colour) & 0xffffffUL;
    return 1;
}

int marcus_board_preview_paint(const MMPreviewSession *session, const MarcusBoardEditValues *values,
                              MarcusBoardPaintCache *paint)
{
    unsigned palette[256];
    int i, reuse;
    if (values->colour_count <= 0 || values->colour_count > MARCUS_BOARD_COLOUR_LIMIT ||
        !marcus_board_preview_palette(session, palette))
        return 0;
    reuse = !memcmp(palette, paint->palette, sizeof(palette));
    for (i = 0; i < values->colour_count; ++i)
        if (!reuse || i >= paint->count || values->colours[i] != paint->colours[i])
            paint->inks[i] = marcus_board_match_colour(palette, values->colours[i]);
    memcpy(paint->palette, palette, sizeof(palette));
    memcpy(paint->colours, values->colours, values->colour_count * sizeof(paint->colours[0]));
    paint->count = values->colour_count;
    return 1;
}

static void composite_board(const MarcusBoardPaintCache *paint, const unsigned char *pixels,
                            float far_clip, MMPreviewImage *frame)
{
    unsigned char *rgba = frame->rgba;
    int i;
    for (i = 0; i < MARCUS_BOARD_PIXELS; ++i, rgba += 4)
    {
        const float depth = frame->depth ? frame->depth[i] : 0;
        if (!frame->depth || !(depth >= -FLT_MAX && depth <= FLT_MAX) || depth > far_clip)
        {
            const unsigned index = marcus_board_paint_index(&paint->inks[pixels[i]],
                                                          i % MARCUS_BOARD_WIDTH, i / MARCUS_BOARD_WIDTH);
            const unsigned rgb = paint->palette[index];
            rgba[0] = (unsigned char)(rgb >> 16);
            rgba[1] = (unsigned char)(rgb >> 8);
            rgba[2] = (unsigned char)rgb;
            rgba[3] = 255;
        }
    }
}

int marcus_render_storyboard(const MarcusStoryboardPreview *request, const MarcusBoardWire *board, unsigned long camera,
                             const MarcusBoardPose *inspection, MarcusImage *image, int *render_status)
{
    const MarcusBoardEditValues *values = &board->values;
    const MarcusImage initial = {0};
    const MarcusBoardPose *pose;
    MMPreviewImage *frame = &request->frame->image;
    const MMPreviewFrameHost host = deferred_frame_host(request->diagnostics);
    MMPreviewFrameLights lights;
    MMPreviewView view = {0};
    *render_status = MM_PREVIEW_OK;
    if (request->session->playback.selected < 0 || !marcus_board_wire_size(board) ||
        camera >= (unsigned long)values->angle_count || !marcus_board_preview_paint(request->session, values, request->paint))
        return 0;
    pose = inspection ? inspection : &values->angles[camera];
    lights.values = values->lights;
    lights.count = (size_t)values->light_count;
    view.width = MARCUS_BOARD_WIDTH;
    view.height = MARCUS_BOARD_HEIGHT;
    view.free_camera = view.depth = 1;
    view.object = -1;
    view.zoom = 1;
    view.position[0] = pose->camera.x;
    view.position[1] = pose->camera.y;
    view.position[2] = pose->camera.z;
    view.yaw = pose->camera.yaw;
    view.pitch = pose->camera.pitch;
    view.roll = pose->roll;
    view.vertical_fov = pose->fov;
    view.near_clip = pose->near_clip;
    *render_status = mm_preview_frame_render_owned_lights(request->session, &view, request->frame, &lights, &host);
    if (*render_status != MM_PREVIEW_OK)
        return 0;
    composite_board(request->paint, board->pixels[camera], pose->far_clip, frame);
    *image = initial;
    publish_pixels(image, frame);
    image->projection = marcus_render_projection(&frame->projection);
    return 1;
}

static int actor_preview_view(const MarcusActorPreview *request, MMPreviewView *view)
{
    if (request->width < 64 || request->height < 64 || request->width > 1024 || request->height > 1024)
        return 0;
    view->width = request->width;
    view->height = request->height;
    view->yaw = request->yaw;
    view->pitch = request->pitch;
    view->zoom = request->zoom;
    view->vertical_fov = 45;
    view->authored = 1;
    view->object = -1;
    return 1;
}

static void prepare_actor_preview(const MarcusActorPreview *request, const MMPreviewView *view,
                                  const MMPreviewFrameHost *host, MMPreviewOwnedIsolatedFrame *render)
{
    render->frame = request->frame;
    render->view = view;
    render->host = host;
    render->diagnostic = request->diagnostics ? request->diagnostics->timeline : NULL;
}

static void publish_actor_preview(const MarcusActorPreview *request, const MMPreviewOwnedIsolatedFrame *render,
                                  MarcusImage *image)
{
    publish_pixels(image, &request->frame->image);
    image->projection = marcus_render_projection(&request->frame->image.projection);
    memcpy(image->content_rect, render->content_rect, sizeof(image->content_rect));
    image->scene = request->session->playback.selected;
    image->frame = mm_preview_frame_asset_status(request->session)->frame;
    image->document = request->document;
}

static void update_action_clip(const MarcusActorPreview *request, MMI32 action, MarcusActionPreviewClip *clip)
{
    const MMI32 scene = request->session->playback.selected;
    const MMI32 frame = mm_preview_frame_asset_status(request->session)->frame;
    if (clip->document != request->document || clip->scene != scene || clip->frame != frame ||
        clip->object != request->object || clip->action != action)
    {
        clip->document = request->document;
        clip->scene = scene;
        clip->frame = frame;
        clip->object = request->object;
        clip->action = action;
        clip->valid = 0;
    }
}

int marcus_render_action_preview(const MarcusActorPreview *request, int action, int cel, MarcusActionPreviewClip *clip,
                                 MarcusImage *image, MarcusActorPreviewStatus *status)
{
    const MMPreviewFrameHost host = deferred_frame_host(request->diagnostics);
    MMPreviewOwnedIsolatedFrame render = {0};
    MMPreviewView view = {0};
    status->actor = MM_PREVIEW_ACTION_FAILED;
    status->render = MM_PREVIEW_OK;
    if (!actor_preview_view(request, &view))
        return 0;
    if (clip)
        update_action_clip(request, action, clip);
    prepare_actor_preview(request, &view, &host, &render);
    status->actor = mm_preview_frame_render_owned_action(request->session, request->object, action, cel,
                                                        clip ? clip->corners : NULL, clip ? &clip->valid : NULL, &render);
    status->render = render.render_status;
    if (status->actor != MM_PREVIEW_ACTION_OK)
        return 0;
    publish_actor_preview(request, &render, image);
    return 1;
}

int marcus_render_costume_preview(const MarcusActorPreview *request, int body_set, const MarcusCostume *choices,
                                  int count, MarcusImage *image, MarcusActorPreviewStatus *status)
{
    const MMPreviewFrameHost host = deferred_frame_host(request->diagnostics);
    MMPreviewOwnedIsolatedFrame render = {0};
    MMPreviewView view = {0};
    MMPreviewCostumeEdits edits;
    status->actor = MM_PREVIEW_COSTUME_FAILED;
    status->render = MM_PREVIEW_OK;
    if (!marcus_costume_choice_view(choices, count, &edits) || !actor_preview_view(request, &view))
        return 0;
    prepare_actor_preview(request, &view, &host, &render);
    status->actor = mm_preview_frame_render_owned_costumes(request->session, request->object, body_set, &edits, &render);
    status->render = render.render_status;
    if (status->actor != MM_PREVIEW_COSTUME_OK)
        return 0;
    publish_actor_preview(request, &render, image);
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
