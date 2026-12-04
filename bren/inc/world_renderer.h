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
    const MMBodyGeometryServices *body_geometry;
    int body_attached;
    void (*begin_actor)(struct MMBRenderWorld *, br_actor *);
    void (*read_actor_bounds)(struct MMBRenderWorld *, br_actor *, MMBodyRect *);
    void (*record_actor_bounds)(struct MMBRenderWorld *, br_actor *, const MMBodyRect *);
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
void mm_brender_world_services(MMBRenderWorld *, MMWorldRenderServices *);
void mm_brender_world_actor_bounds(br_actor *, const br_int_32 bounds[4]);
/* All bodies in a world share the geometry provider. The provider and world
 * outlive the hidden body being bound and any duplicates of it. */
void mm_brender_world_bind_body(MMBRenderWorld *, MMBodyOwner *, const MMBodyGeometryServices *);

#ifdef __cplusplus
}
#endif
#endif
