#ifndef MM_BRENDER_BACKGROUND_RENDERER_H
#define MM_BRENDER_BACKGROUND_RENDERER_H

#include "mm/background_resource.h"
#include "mm/world_buffers.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMBRenderWorld;

typedef struct MMBRenderBackgroundHost
{
    MMBackgroundOwnerHost owner;
    MMBlockTransform decode;
    MMI32 cache_bytes;
    void (*invalidate)(void **object, MMI32 *bytes);
    void (*validate)(MMBackgroundOwner *);
} MMBRenderBackgroundHost;

typedef struct MMBRenderBackgroundWorld
{
    struct MMBRenderWorld *world;
    MMWorldBufferServices buffers;
    void (*validate_camera)(const MMBackgroundCameraData *);
    void (*diagnostic)(void *, int issue);
} MMBRenderBackgroundWorld;

const MMBRenderBackgroundHost *mm_kauai_background_host(void);
void mm_kauai_background_validate(MMBackgroundOwner *);
void mm_kauai_background_mark(MMBackgroundOwner *);
void mm_kauai_background_camera_diagnostic(void *, int issue);
void mm_brender_background_light_services(MMBackgroundServices *);
int mm_brender_background_read_bound(MMResourceCache *, MMU32 type, MMU32 number, MMOwnedBlock *, void **, MMI32 *,
                                     const MMBRenderBackgroundHost *);
int mm_brender_background_read(MMResourceCache *, MMU32 type, MMU32 number, MMOwnedBlock *, void **, MMI32 *);
MMBackgroundOwner *mm_brender_background_fetch(MMResourceCache *, MMU32 type, MMU32 number);
void mm_brender_background_lights_on(MMBackgroundOwner *, const MMBRenderBackgroundWorld *);
int mm_brender_background_select(MMBackgroundOwner *, MMU32 slot, const MMBRenderBackgroundWorld *);

#ifdef __cplusplus
}
#endif
#endif
