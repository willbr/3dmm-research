#ifndef MARCUS_VIEW_CAMERA_H
#define MARCUS_VIEW_CAMERA_H

#include "player.h"
#include "mm/types.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

struct MMPreviewSession;
struct MMPreviewView;

typedef struct MarcusInspectionLens
{
    int matched;
    float roll, vertical_fov;
} MarcusInspectionLens;

typedef struct MarcusOrbitView
{
    MMU32 width, height;
    float yaw, pitch, zoom;
} MarcusOrbitView;

enum { MARCUS_MATCH_UNAVAILABLE, MARCUS_MATCH_OK, MARCUS_MATCH_INVALID = -1 };

/* A failed match leaves the inspection lens and destination camera untouched. */
int marcus_view_match_camera(struct MMPreviewSession *, int width, int height, MarcusInspectionLens *, MarcusCamera *);
void marcus_view_reset(struct MMPreviewSession *, MarcusInspectionLens *);
/* Return -1 for an invalid object, 0 for the current target, and 1 after
 * changing the target and resetting the inspection camera. */
int marcus_view_set_orbit_target(struct MMPreviewSession *, MarcusInspectionLens *, size_t object_count,
                                 int target, int *current);
void marcus_view_movie_or_orbit(struct MMPreviewView *, const MarcusOrbitView *, int authored, int object,
                               const MarcusInspectionLens *);
void marcus_view_fly(struct MMPreviewView *, MMU32 width, MMU32 height, const MarcusCamera *,
                     const MarcusInspectionLens *);
/* Pan returns an MM_PREVIEW_CAMERA status. */
int marcus_view_pan_orbit(struct MMPreviewSession *, const MarcusOrbitView *, int orthographic,
                          const MarcusInspectionLens *, float right, float up);

#ifdef __cplusplus
}
#endif
#endif
