#include "render_plan.h"
#include "camera_guide.h"
#include "caption_catalog.h"
#include "mm/preview_frame.h"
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
                        const MarcusFrameRenderHost *host)
{
    MMPreviewSessionPlayback *playback = &render->session->playback;
    MMPreviewOwnedFrame *frame = render->frame;
    MMPreviewImage *rendered = &frame->image;
    MMPreviewView view = *input;
    MarcusRenderRequest request;
    MarcusRenderPlan plan;
    const MMU32 *hidden;
    int editing;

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
    if (!host->configure(host->context) || !image || playback->selected < 0)
        return MARCUS_FRAME_FAILED;
    if (!(plan.use_worker ? host->worker(host->context, &view, frame)
                         : host->raster(host->context, &view, plan.palette, frame)))
        return MARCUS_FRAME_FAILED;
    hidden = marcus_caption_target_resolve(render->caption, render->document, playback->selected, &editing);
    if (!host->captions(host->context, plan.movie, rendered, hidden, editing))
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
    image->frame = *render->frame_number;
    image->authored_camera = plan.movie;
    image->document = render->document;
    if (plan.grid && rendered->depth)
        camera_blend_ground_grid(image, rendered->rgba, rendered->depth);
    return MARCUS_FRAME_OK;
}
