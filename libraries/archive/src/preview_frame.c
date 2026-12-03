#include "preview_frame.h"
#include "body_renderer.h"
#include "brender.h"
#include "mm/background_preview.h"
#include "mm/preview_pick.h"
#include "mm/preview_session.h"
#include "scene_pick.h"
#include "scene_renderer.h"
#include "zb_capture.h"
#include <math.h>

/* Match the float overloads previously used by the C++ adapter. */
#ifdef _MSC_VER
#define PREVIEW_FLOAT_MATH(name) name##f
#else
#define PREVIEW_FLOAT_MATH(name) __builtin_##name##f
#endif
static float preview_sin(float x) { return PREVIEW_FLOAT_MATH(sin)(x); }
static float preview_cos(float x) { return PREVIEW_FLOAT_MATH(cos)(x); }
static float preview_tan(float x) { return PREVIEW_FLOAT_MATH(tan)(x); }
static float preview_sqrt(float x) { return PREVIEW_FLOAT_MATH(sqrt)(x); }
static float preview_asin(float x) { return PREVIEW_FLOAT_MATH(asin)(x); }
static float preview_atan(float x) { return PREVIEW_FLOAT_MATH(atan)(x); }
static float preview_atan2(float y, float x) { return PREVIEW_FLOAT_MATH(atan2)(y, x); }
static float preview_fmod(float x, float y) { return PREVIEW_FLOAT_MATH(fmod)(x, y); }
static float scalar_float(MMI32 value) { return BrScalarToFloat(value); }
static MMI32 scalar(float value) { return BrFloatToScalar(value); }
static MMI32 scalar_double(double value) { return BrFloatToScalar(value); }
static unsigned short angle(float value) { return BR_ANGLE_DEG(value); }

static const MMPreviewMath preview_math = {
    preview_sin, preview_cos, preview_tan, preview_sqrt, preview_asin, preview_atan2, preview_fmod,
    scalar_float, scalar, scalar_double, angle
};

typedef struct PreviewFrame
{
    const MMPreviewFrameOutput *output;
    br_camera camera;
} PreviewFrame;

static void *attach_camera(void *context, void *world, const MMPreviewCamera *source)
{
    PreviewFrame *frame = (PreviewFrame *)context;
    return mm_brender_preview_camera(world, &frame->camera, source);
}

static void submit_triangle(void *context, const BrRasterTriangle *triangle)
{
    const MMPreviewFrameOutput *output = ((PreviewFrame *)context)->output;
    output->triangle(output->context, triangle);
}

static int raster_begin(void *context, const MMPreviewProjection *projection, const unsigned char *palette,
                        int opaque, MMU32 width, MMU32 height)
{
    const MMPreviewFrameOutput *output = ((PreviewFrame *)context)->output;
    if (!output->raster_begin(output->context, projection, palette, opaque, width, height))
        return 0;
    BrZbSetTriangleSink(submit_triangle, context);
    return 1;
}

static void sink_off(void *context)
{
    (void)context;
    BrZbSetTriangleSink(NULL, NULL);
}

static int healthy(void *context)
{
    const MMPreviewFrameOutput *output = ((PreviewFrame *)context)->output;
    return !output || !output->healthy || output->healthy(output->context);
}

static int raster_end(void *context, const MMPreviewBuffer *buffers)
{
    const MMPreviewFrameOutput *output = ((PreviewFrame *)context)->output;
    return output->raster_end(output->context, buffers);
}

static const unsigned char *raster_rgba(void *context)
{
    const MMPreviewFrameOutput *output = ((PreviewFrame *)context)->output;
    return output->raster_rgba(output->context);
}

static int pixels(void *context, MMU32 width, MMU32 height, int depth, unsigned char **rgba, float **distances)
{
    const MMPreviewFrameOutput *output = ((PreviewFrame *)context)->output;
    return output->pixels(output->context, width, height, depth, rgba, distances);
}

static unsigned char *indices(void *context, MMU32 width, MMU32 height)
{
    const MMPreviewFrameOutput *output = ((PreviewFrame *)context)->output;
    return output->indices(output->context, width, height);
}

static void bind_frame(MMPreviewRenderServices *services, PreviewFrame *frame, const MMPreviewSession *session)
{
    mm_brender_preview_services(services);
    services->context = frame;
    services->movie = mm_archive_reader_movie(session->assets.reader);
    services->live = &session->live;
    services->body_geometry = &mm_kauai_body_renderer()->geometry;
    services->base_palette = session->palette;
    services->only_object = -1;
    services->math = preview_math;
    services->camera = attach_camera;
    services->sink_off = sink_off;
    services->renderer_ok = healthy;
}

int mm_preview_frame_render(MMPreviewSession *session, const MMPreviewView *view, const MMPreviewFrameOptions *options,
                            MMPreviewImage *image, const MMPreviewFrameOutput *output)
{
    PreviewFrame frame = {0};
    MMPreviewRenderServices services = {0};
    MMBackgroundLightRig rig;
    int result;
    frame.output = output;
    bind_frame(&services, &frame, session);
    services.only_object = options->only_object;
    services.object_corners = options->object_corners;
    services.object_corners_valid = options->object_corners_valid;
    services.output = pixels;
    if (output->indices)
        services.palette_indices = indices;
    if (view->rasterizer)
    {
        services.raster_begin = raster_begin;
        services.raster_end = raster_end;
        services.raster_rgba = raster_rgba;
    }
    if (options->lights)
    {
        result = mm_preview_prepare_lights(options->lights->values, options->lights->count,
                                          session->live.assets.background != NULL, &rig, &services);
        if (result != MM_PREVIEW_OK)
            return result;
        services.light_override = &rig;
    }
    output->begin(output->context);
    if (options->isolated_bounds)
        return mm_preview_render_isolated(view, &session->orbit, options->isolated_object, options->isolated_bounds,
                                          options->crop, options->content_rect, image, &services);
    return mm_preview_render(view, &session->orbit, image, &services);
}

int mm_preview_frame_pick(const MMPreviewSession *session, const MMPreviewProjection *projection, int authored,
                          int output_resolution, MMU32 width, MMU32 height, MMI32 x, MMI32 y, MMI32 *object,
                          float *distance, void *context, int (*renderer_healthy)(void *))
{
    MMPreviewFrameOutput output = {0};
    PreviewFrame frame = {0};
    MMPreviewRenderServices render = {0};
    MMPreviewPickServices pick = {0};
    output.context = context;
    output.healthy = renderer_healthy;
    frame.output = &output;
    bind_frame(&render, &frame, session);
    pick.render = &render;
    mm_brender_preview_pick_services(&pick);
    return mm_preview_pick(projection, authored, output_resolution, width, height, x, y, object, distance, &pick);
}

int mm_preview_frame_match_camera(MMPreviewSession *session, float aspect, MMPreviewCameraPose *pose)
{
    PreviewFrame frame = {0};
    MMPreviewRenderServices services = {0};
    bind_frame(&services, &frame, session);
    return mm_preview_camera_match(aspect, &session->orbit, pose, &services, preview_atan);
}

int mm_preview_frame_pan(MMPreviewSession *session, const MMPreviewView *view, float right, float up)
{
    return mm_preview_orbit_pan(view, right, up, &session->orbit, session->live.status.ready, &preview_math);
}

int mm_preview_frame_placement(const MMPreviewSession *session, float point[3])
{
    const MMBackgroundPreviewOwner *background = session->live.assets.background;
    const MMActorPoint *placement;
    MMI32 place[3];
    if (!background)
        return 0;
    placement = &mm_background_preview_state(background)->camera.data.place;
    place[0] = placement->dxr;
    place[1] = placement->dyr;
    place[2] = placement->dzr;
    return mm_preview_camera_placement(session->live.status.ready, place, point, &preview_math);
}
