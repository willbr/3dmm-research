#ifndef MARCUS_RENDER_PLAN_H
#define MARCUS_RENDER_PLAN_H
#include "player.h"
#include "storyboard_edit_data.h"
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
struct MMCaptionFontHost;
struct MMPreviewImage;
struct MMPreviewFrameActorDiagnostics;
struct MMPreviewFrameHost;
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
    unsigned long document;
} MarcusFrameRender;

typedef struct MarcusFrameRenderHost
{
    void *context;
    int (*configure)(void *);
    int (*worker)(void *, const struct MMPreviewView *, struct MMPreviewOwnedFrame *);
    const struct MMPreviewFrameHost *raster;
    struct MMCaptionFontHost *caption_fonts;
} MarcusFrameRenderHost;

typedef struct MarcusFrameRenderStatus
{
    int render, caption;
} MarcusFrameRenderStatus;

enum
{
    MARCUS_FRAME_FAILED, MARCUS_FRAME_OK,
    MARCUS_FRAME_SIZE = -1, MARCUS_FRAME_REDUCTION = -2, MARCUS_FRAME_MEMORY = -3
};

/* The host configures the device and can render through the ASM worker.
 * Local rendering borrows the raster callbacks. The public image borrows
 * the owned frame's pixels and is filled after rendering succeeds. */
int marcus_render_frame(const MarcusFrameRender *, const struct MMPreviewView *, MarcusImage *,
                        const MarcusFrameRenderHost *, MarcusFrameRenderStatus *);
/* Render scene geometry into the owned frame with presentation deferred.
 * A raster host without raster callbacks selects software rendering. */
int marcus_render_local_frame(struct MMPreviewSession *, const struct MMPreviewView *, struct MMPreviewOwnedFrame *,
                              int indices, const struct MMPreviewFrameHost *);
MarcusProjection marcus_render_projection(const struct MMPreviewProjection *);
int marcus_render_object_bounds(const struct MMPreviewSession *, int object, MarcusBounds *);

typedef struct MarcusCameraThumbnail
{
    struct MMPreviewSession *session;
    struct MMPreviewOwnedFrame *frame;
    struct MMCaptionFontHost *fonts;
    const struct MMPreviewFrameActorDiagnostics *diagnostics;
} MarcusCameraThumbnail;

typedef struct MarcusCameraThumbnailStatus
{
    int camera, render, caption;
} MarcusCameraThumbnailStatus;

int marcus_render_camera_thumbnail(const MarcusCameraThumbnail *, unsigned long camera, MarcusImage *,
                                   MarcusCameraThumbnailStatus *);
int marcus_render_scene_thumbnail(const struct MMPreviewSession *, MMU32 type, MMU32 number,
                                  struct MMPreviewOwnedFrame *, MarcusImage *, void (*begin)(void));

typedef struct MarcusBoardPaintCache
{
    unsigned palette[256], colours[MARCUS_BOARD_COLOUR_LIMIT];
    MarcusBoardInk inks[MARCUS_BOARD_COLOUR_LIMIT];
    int count;
} MarcusBoardPaintCache;

int marcus_board_preview_palette(const struct MMPreviewSession *, unsigned palette[256]);
int marcus_board_preview_paint(const struct MMPreviewSession *, const MarcusBoardEditValues *, MarcusBoardPaintCache *);

typedef struct MarcusStoryboardPreview
{
    struct MMPreviewSession *session;
    struct MMPreviewOwnedFrame *frame;
    MarcusBoardPaintCache *paint;
    const struct MMPreviewFrameActorDiagnostics *diagnostics;
} MarcusStoryboardPreview;

/* On success image borrows RGBA from frame. Depth is in the same owned frame. */
int marcus_render_storyboard(const MarcusStoryboardPreview *, const MarcusBoardWire *, unsigned long camera,
                             const MarcusBoardPose *inspection, MarcusImage *, int *render_status);

typedef struct MarcusActorPreview
{
    struct MMPreviewSession *session;
    struct MMPreviewOwnedFrame *frame;
    const struct MMPreviewFrameActorDiagnostics *diagnostics;
    unsigned long document;
    int object, width, height;
    float yaw, pitch, zoom;
} MarcusActorPreview;

typedef struct MarcusActionPreviewClip
{
    unsigned long document;
    MMI32 scene, frame, object, action;
    int valid;
    float corners[24];
} MarcusActionPreviewClip;

typedef struct MarcusActorPreviewStatus
{
    int actor, render;
} MarcusActorPreviewStatus;

int marcus_render_action_preview(const MarcusActorPreview *, int action, int cel, MarcusActionPreviewClip *,
                                 MarcusImage *, MarcusActorPreviewStatus *);
int marcus_render_costume_preview(const MarcusActorPreview *, int body_set, const MarcusCostume *, int count,
                                  MarcusImage *, MarcusActorPreviewStatus *);

typedef struct MarcusFramePickGeometry
{
    const struct MMPreviewSession *session;
    const struct MMPreviewFrameActorDiagnostics *diagnostics;
} MarcusFramePickGeometry;

int marcus_frame_pick_geometry(void *, const struct MMPreviewProjection *, int authored, MMU32 width, MMU32 height,
                                int x, int y, MMI32 *object, float *distance);

typedef struct MarcusFramePickHost
{
    void *context;
    int (*geometry)(void *, const struct MMPreviewProjection *, int authored, MMU32 width, MMU32 height,
                    int x, int y, MMI32 *object, float *distance);
    struct MMCaptionFontHost *caption_fonts;
} MarcusFramePickHost;

enum { MARCUS_PICK_FAILED, MARCUS_PICK_OK, MARCUS_PICK_STALE = -1, MARCUS_PICK_MEMORY = -2 };
typedef struct MarcusFramePickStatus
{
    int geometry, caption;
} MarcusFramePickStatus;

/* A successful miss has object -1. Geometry runs only for the current
 * document, scene, and frame, returns an MM_PREVIEW_PICK status and reports
 * out-of-image points as misses. */
int marcus_pick_frame(struct MMPreviewSession *, MMI32 frame, unsigned long document, const MarcusImage *,
                      int x, int y, int *object, const MarcusFramePickHost *, MarcusFramePickStatus *);

#ifdef __cplusplus
}
namespace MM { struct Error; }
/* Geometry only. Presentation stays in the host. */
bool MarcusRenderLocalWorld(MarcusPlayer *, const MMPreviewView &, MMPreviewOwnedFrame &, MM::Error &);
#endif
#endif
