#include "view_camera.h"
#include "mm/preview_camera.h"
#include "mm/preview_frame.h"
#include "mm/preview_session.h"
#include <string.h>

int marcus_view_match_camera(MMPreviewSession *session, int width, int height, MarcusInspectionLens *lens,
                             MarcusCamera *camera)
{
    MMPreviewCameraPose pose;
    if (!camera || width < 64 || height < 64 || width > MM_PREVIEW_MAX_DIMENSION || height > MM_PREVIEW_MAX_DIMENSION)
        return MARCUS_MATCH_INVALID;
    if (mm_preview_frame_match_camera(session, (float)width / height, &pose) != MM_PREVIEW_CAMERA_OK)
        return MARCUS_MATCH_UNAVAILABLE;
    camera->x = pose.position[0];
    camera->y = pose.position[1];
    camera->z = pose.position[2];
    camera->yaw = pose.yaw;
    camera->pitch = pose.pitch;
    camera->move_speed = pose.move_speed;
    lens->roll = pose.roll;
    lens->vertical_fov = pose.vertical_fov;
    lens->matched = 1;
    return MARCUS_MATCH_OK;
}

void marcus_view_reset(MMPreviewSession *session, MarcusInspectionLens *lens)
{
    mm_preview_orbit_reset(&session->orbit);
    lens->matched = 0;
}

int marcus_view_set_orbit_target(MMPreviewSession *session, MarcusInspectionLens *lens, size_t object_count,
                                 int target, int *current)
{
    if (target < -1 || (target >= 0 && (size_t)target >= object_count))
        return -1;
    if (target == *current)
        return 0;
    *current = target;
    marcus_view_reset(session, lens);
    return 1;
}

static void prepare_view(MMPreviewView *view, MMU32 width, MMU32 height)
{
    memset(view, 0, sizeof(*view));
    view->width = width;
    view->height = height;
    view->zoom = 1;
    view->vertical_fov = 45;
    view->object = -1;
}

static void prepare_orbit(MMPreviewView *view, const MarcusOrbitView *orbit)
{
    prepare_view(view, orbit->width, orbit->height);
    view->yaw = orbit->yaw;
    view->pitch = orbit->pitch;
    view->zoom = orbit->zoom;
}

static void apply_lens(MMPreviewView *view, const MarcusInspectionLens *lens)
{
    if (lens->matched)
    {
        view->roll = lens->roll;
        view->vertical_fov = lens->vertical_fov;
        view->near_clip = .1f;
    }
}

void marcus_view_movie_or_orbit(MMPreviewView *view, const MarcusOrbitView *orbit, int authored, int object,
                               const MarcusInspectionLens *lens)
{
    prepare_orbit(view, orbit);
    view->object = object;
    view->authored = authored != 0;
    view->frame_camera = view->stable_orbit = !view->authored;
    if (!view->authored)
        apply_lens(view, lens);
}

void marcus_view_fly(MMPreviewView *view, MMU32 width, MMU32 height, const MarcusCamera *camera,
                     const MarcusInspectionLens *lens)
{
    prepare_view(view, width, height);
    view->free_camera = view->frame_camera = view->stable_orbit = 1;
    view->position[0] = camera->x;
    view->position[1] = camera->y;
    view->position[2] = camera->z;
    view->yaw = camera->yaw;
    view->pitch = camera->pitch;
    apply_lens(view, lens);
}

int marcus_view_pan_orbit(MMPreviewSession *session, const MarcusOrbitView *orbit, int orthographic,
                          const MarcusInspectionLens *lens, float right, float up)
{
    MMPreviewView view;
    prepare_orbit(&view, orbit);
    view.orthographic = orthographic != 0;
    apply_lens(&view, lens);
    return mm_preview_frame_pan(session, &view, right, up);
}
