#ifndef MM_PREVIEW_FRAME_H
#define MM_PREVIEW_FRAME_H

#include "mm/preview_camera.h"
#include "mm/preview_render.h"

#ifdef __cplusplus
extern "C" {
#endif

struct BrRasterTriangle;
struct MMPreviewSession;

/* The host owns the image and may provide a rasterizer. Callbacks are
 * synchronous and must report failures without unwinding. */
typedef struct MMPreviewFrameOutput
{
    void *context;
    void (*begin)(void *);
    int (*healthy)(void *);
    int (*pixels)(void *, MMU32 width, MMU32 height, int depth, unsigned char **rgba, float **distances);
    unsigned char *(*indices)(void *, MMU32 width, MMU32 height);
    int (*raster_begin)(void *, const MMPreviewProjection *, const unsigned char *, int opaque, MMU32, MMU32);
    void (*triangle)(void *, const struct BrRasterTriangle *);
    int (*raster_end)(void *, const MMPreviewBuffer *);
    const unsigned char *(*raster_rgba)(void *);
} MMPreviewFrameOutput;

typedef struct MMPreviewFrameLights
{
    const MMPreviewLightValues *values;
    size_t count;
} MMPreviewFrameLights;

typedef struct MMPreviewFrameOptions
{
    MMI32 only_object;
    const float *object_corners;
    int object_corners_valid;
    MMI32 isolated_object;
    const float *isolated_bounds;
    int crop;
    int *content_rect;
    const MMPreviewFrameLights *lights;
} MMPreviewFrameOptions;

int mm_preview_frame_render(struct MMPreviewSession *, const MMPreviewView *, const MMPreviewFrameOptions *,
                            MMPreviewImage *, const MMPreviewFrameOutput *);
int mm_preview_frame_pick(const struct MMPreviewSession *, const MMPreviewProjection *, int authored,
                          int output_resolution, MMU32 width, MMU32 height, MMI32 x, MMI32 y, MMI32 *object,
                          float *distance, void *context, int (*healthy)(void *));
int mm_preview_frame_match_camera(struct MMPreviewSession *, float aspect, MMPreviewCameraPose *);
int mm_preview_frame_pan(struct MMPreviewSession *, const MMPreviewView *, float right, float up);
int mm_preview_frame_placement(const struct MMPreviewSession *, float point[3]);

#ifdef __cplusplus
}
#endif
#endif
