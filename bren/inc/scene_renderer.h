#ifndef MM_BRENDER_SCENE_RENDERER_H
#define MM_BRENDER_SCENE_RENDERER_H

#include "mm/preview_render.h"
#include "mm/world_camera.h"
#include "mm/world_render.h"

#ifdef __cplusplus
extern "C" {
#endif

struct br_actor;
struct br_camera;
struct br_light;
struct br_pixelmap;
struct MMBackgroundMeshServices;
struct MMBackgroundPreviewServices;

void *mm_brender_world_owner(void *actor);
void mm_brender_pixelmap_bind(struct br_pixelmap *, const MMWorldPixelView *);
void mm_brender_world_raster(void *, const MMRenderFrame *, const MMWorldPixelView *, const MMWorldPixelView *);
void mm_brender_world_services(MMWorldRenderServices *);

int mm_brender_background_light(void *, MMBackgroundResource *, MMI32, const MMBackgroundLight *);
void mm_brender_background_light_enable(void *, MMBackgroundResource *, MMI32);
void mm_brender_background_light_disable(void *, MMBackgroundResource *, MMI32);
void mm_brender_background_light_remove(void *, MMBackgroundResource *, MMI32);
void mm_brender_background_light_rotation(unsigned short pitch, unsigned short yaw, MMActorMatrix *);
void mm_brender_camera_matrix(MMActorMatrix *, float x, float y, float z, unsigned short yaw,
                              unsigned short pitch, unsigned short roll);
int mm_brender_matrix_inverse(MMActorMatrix *, const MMActorMatrix *);
void mm_brender_matrix_apply_point(MMActorPoint *, const MMActorPoint *, const MMActorMatrix *);

struct br_actor *mm_brender_preview_camera(void *world, struct br_camera *, const MMRenderCamera *);
void mm_brender_preview_tree(MMPreviewTreeServices *);
void mm_brender_preview_services(MMPreviewRenderServices *);
const struct MMBackgroundMeshServices *mm_brender_background_mesh_services(void);
void mm_brender_preview_background_services(struct MMBackgroundPreviewServices *);

#ifdef __cplusplus
}
#endif
#endif
