#ifndef MARCUS_RENDER_PLAN_H
#define MARCUS_RENDER_PLAN_H
#include "player.h"
#include "mm/collections.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusRenderRequest
{
    MMU32 width, height;
    int renderer, authored, free_camera, palette_animating, transitioning;
} MarcusRenderRequest;

typedef struct MarcusRenderPlan
{
    MMU32 width, height, scale;
    int movie, orthographic, axis, depth, palette, grid, use_worker;
} MarcusRenderPlan;

int marcus_render_options_supported(int renderer, const MarcusRenderOptions *);
/* Requires validated settings. A frame outside the render limit leaves the plan untouched. */
int marcus_render_plan(const MarcusRenderRequest *, const MarcusRenderOptions *, MarcusRenderPlan *);

struct MarcusCaptionTarget;
struct MMPreviewImage;
struct MMPreviewOwnedFrame;
struct MMPreviewProjection;
struct MMPreviewSession;
struct MMPreviewView;

typedef struct MarcusFrameRender
{
    struct MMPreviewSession *session;
    struct MMPreviewOwnedFrame *frame;
    const MarcusRenderOptions *options;
    const struct MarcusCaptionTarget *caption;
    int renderer;
    const MMI32 *frame_number;
    unsigned long document;
} MarcusFrameRender;

typedef int (*MarcusFrameCaptions)(void *, int authored, struct MMPreviewImage *, const MMU32 *hidden, int editing);

typedef struct MarcusFrameRenderHost
{
    void *context;
    int (*configure)(void *);
    int (*raster)(void *, const struct MMPreviewView *, int palette, struct MMPreviewOwnedFrame *);
    int (*worker)(void *, const struct MMPreviewView *, struct MMPreviewOwnedFrame *);
    MarcusFrameCaptions captions;
} MarcusFrameRenderHost;

enum
{
    MARCUS_FRAME_FAILED, MARCUS_FRAME_OK,
    MARCUS_FRAME_SIZE = -1, MARCUS_FRAME_REDUCTION = -2, MARCUS_FRAME_MEMORY = -3
};

/* Host callbacks return 1 on success, 0 on failure, or -1 for a captured
 * exception. The public image borrows
 * the owned frame's pixels and is filled after rendering succeeds. */
int marcus_render_frame(const MarcusFrameRender *, const struct MMPreviewView *, MarcusImage *,
                        const MarcusFrameRenderHost *);
MarcusProjection marcus_render_projection(const struct MMPreviewProjection *);

typedef struct MarcusFramePickHost
{
    void *context;
    int (*geometry)(void *, const struct MMPreviewProjection *, int authored, MMU32 width, MMU32 height,
                    int x, int y, int *object, float *distance);
    MarcusFrameCaptions captions;
} MarcusFramePickHost;

enum { MARCUS_PICK_FAILED, MARCUS_PICK_OK, MARCUS_PICK_STALE = -1, MARCUS_PICK_MEMORY = -2 };

/* A successful miss has object -1. Geometry runs only for the current
 * document, scene, and frame, and must report out-of-image points as misses. */
int marcus_pick_frame(const struct MMPreviewSession *, MMI32 frame, unsigned long document, const MarcusImage *,
                      int x, int y, int *object, const MarcusFramePickHost *);

#ifdef __cplusplus
}
#endif
#endif
