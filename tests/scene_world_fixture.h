#ifndef SCENE_WORLD_FIXTURE_H
#define SCENE_WORLD_FIXTURE_H

#include "engine_world_background_fixture.h"
#include "mm/world_render.h"

enum { SCENE_WORLD_ORIGINAL = 0x31, SCENE_WORLD_RENDERED = 0x62 };

typedef struct SceneWorldFixture
{
    MMWorldBuffers buffers;
    MMWorldBufferServices services;
    WorldTestAssets assets;
    int reads, fail_read;
    void *context;
    void (*rendered)(void *, const MMRenderFrame *);
    void (*restored)(void *);
} SceneWorldFixture;

static void scene_world_noop(void *p)
{
    (void)p;
}

static void scene_world_restored(void *p)
{
    SceneWorldFixture *world = p;
    if (world->restored)
        world->restored(world->context);
}

static void init_scene_world(SceneWorldFixture *world, void *context, void (*rendered)(void *, const MMRenderFrame *),
                             void (*restored)(void *))
{
    memset(world, 0, sizeof(*world));
    world->assets.width = world->assets.colour_height = world->assets.depth_height = 1;
    world->assets.colour[0] = world->assets.depth[0] = SCENE_WORLD_ORIGINAL;
    world_test_cache_init(&world->assets, 0, &world->reads, &world->fail_read);
    world->services.context = world;
    world->services.rgb_type = 8;
    world->services.depth_type = 16;
    world->services.read_colour = world_test_read_colour;
    world->services.read_depth = world_test_read_depth;
    world->services.setup_scene = scene_world_noop;
    world->services.changed = scene_world_restored;
    CHECK(mm_world_buffers_init(&world->buffers, 1, 1, 1, 0, 0, &world->services));
    CHECK(mm_world_buffers_background(&world->buffers, world->assets.cache,
                                      WORLD_TEST_COLOUR_TYPE, WORLD_TEST_COLOUR_NUMBER,
                                      WORLD_TEST_DEPTH_TYPE, WORLD_TEST_DEPTH_NUMBER, &world->services));
    world->context = context;
    world->rendered = rendered;
    world->restored = restored;
}

static void dispose_scene_world(SceneWorldFixture *world)
{
    mm_world_buffers_dispose(&world->buffers);
    mm_resource_cache_release(world->assets.cache);
}

static void *scene_world_no_child(void *context, void *actor)
{
    (void)context;
    (void)actor;
    return NULL;
}

static int scene_world_no_callbacks(void *context, int callback)
{
    (void)context;
    (void)callback;
    return 0;
}

static void scene_world_options(void *context, int *wire, int *flat, int *no_texture)
{
    (void)context;
    *wire = *flat = *no_texture = 0;
}

static void scene_world_render(void *p, const MMRenderFrame *frame)
{
    SceneWorldFixture *world = p;
    if (world->rendered)
        world->rendered(world->context, frame);
    mm_world_buffer_pixels(&world->buffers.working).pixels[0] = SCENE_WORLD_RENDERED;
    ((unsigned char *)world->buffers.z.pixels)[0] = SCENE_WORLD_RENDERED;
}

static int with_scene_world(SceneWorldFixture *fixture, MMWorldAccess access, MMWorldApply apply, const void *request)
{
    MMWorldBinding world = {0};
    MMWorldRender render = {1};
    MMWorldRenderServices services = {0};
    int result, expected;
    const MMDepthBitmap *depth;
    world.buffers = &fixture->buffers;
    if (access == MM_WORLD_BIND_RENDER)
    {
        services.context = fixture;
        services.child = scene_world_no_child;
        services.has = scene_world_no_callbacks;
        services.options = scene_world_options;
        services.render = scene_world_render;
        services.flush = scene_world_noop;
        world.render = &render;
        world.render_services = &services;
        expected = SCENE_WORLD_RENDERED;
    }
    else
    {
        CHECK(access == MM_WORLD_BIND_BACKGROUND);
        world.buffer_services = &fixture->services;
        expected = SCENE_WORLD_ORIGINAL;
    }
    result = apply(request, &world);
    depth = mm_depth_owner_bitmap(fixture->buffers.depth_background);
    CHECK(mm_world_buffer_pixels(&fixture->buffers.background).pixels[0] == expected);
    CHECK(((const unsigned char *)depth->pixels)[0] == expected);
    CHECK((mm_depth_owner_binding(fixture->buffers.depth_background)->attached != 0) ==
          (access == MM_WORLD_BIND_BACKGROUND));
    return result;
}
#endif
