#ifndef MM_BRENDER_WORLD_RENDERER_H
#define MM_BRENDER_WORLD_RENDERER_H

#include "brender.h"
#include "scene_renderer.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Studio embeds one zero-initialized world. Its actors and pixelmaps borrow
 * members of this record, which must stay at a fixed address. */
typedef struct MMBRenderWorld
{
    MMWorldBuffers buffers;
    MMWorldCamera camera;
    MMWorldRender render;
    br_actor root, camera_actor;
    br_camera camera_data;
    br_pixelmap colour, depth;
    void *owner;
} MMBRenderWorld;

/* Fill the renderer fields before supplying the host bitmap readers and
 * allocator. Services borrow the world and run synchronously. */
void mm_brender_world_buffer_services(MMBRenderWorld *, MMWorldBufferServices *);
int mm_brender_world_init(MMBRenderWorld *, void *owner, MMI32 width, MMI32 height, MMI32 scale,
                          int half_x, int half_y, const MMWorldBufferServices *);
void mm_brender_world_camera_set(MMBRenderWorld *, const MMActorMatrix *, MMI32 near_z, MMI32 far_z,
                                 unsigned short fov);
void mm_brender_world_camera_view(const MMBRenderWorld *, MMRenderCamera *);
void mm_brender_world_frame(MMBRenderWorld *, MMRenderFrame *);

#ifdef __cplusplus
}
#endif
#endif
