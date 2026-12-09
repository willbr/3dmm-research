#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "bren.h"
#include "mm/actor_owner.h"
#include "mm/scene_runtime.h"
#include "scene_member_fixture.h"
#include "scene_prerender_fixture.h"
#undef size
using namespace BRender;
ASSERTNAME
void FrameMain(void)
{
}
class TestApp : public ApplicationBase
{
  public:
#ifdef DEBUG
    bool FAssertProcApp(PSZS file, long line, PSZS message, void *, long) override
    {
        std::fprintf(stderr, "%s:%ld: %s\n", file, line, message);
        std::exit(1);
    }
#endif
};
#define CHECK(c)                                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(c))                                                                                                      \
        {                                                                                                              \
            std::fprintf(stderr, "world render: %d\n", __LINE__);                                                      \
            std::exit(1);                                                                                              \
        }                                                                                                              \
    } while (0)
static FILE *snapshot;
static unsigned hash = 2166136261U, recorded;
static void Record(const void *p, size_t n)
{
    auto b = static_cast<const byte *>(p);
    for (size_t i = 0; i < n; ++i)
        hash = (hash ^ b[i]) * 16777619U;
    recorded += unsigned(n);
    if (snapshot)
        CHECK(std::fwrite(p, 1, n, snapshot) == n);
}
static void Value(LegacyLong n)
{
    Record(&n, 4);
}
static br_material *solid, *textured;
static int begins, rects, rendered;
static void Materials()
{
    for (auto material : {solid, textured})
    {
        Value(material->flags);
        Value(material->colour_map != nullptr);
        Value(material->index_base);
        Value(material->index_range);
    }
}
static void Begin(PBACT a)
{
    Value(1);
    Value(a->identifier[0]);
    ++begins;
}
static void Bounds(PBACT a, RC *r)
{
    Value(2);
    Value(a->identifier[0]);
    ++rects;
    r->Set(-1, 1, 5, 4);
}
static void Rendered(PBACT a, RC *r)
{
    Value(3);
    Value(a->identifier[0]);
    ++rendered;
    Record(r, sizeof(*r));
    Materials();
}
struct Access : World
{
    static bool DepthAttached(PWorld w)
    {
        const auto &buffers = (w->*&Access::_world).buffers;
        return mm_depth_owner_binding(buffers.depth_background)->attached != 0;
    }
    static void State(PWorld w)
    {
        Value((w->*&Access::_world).render.changed);
        Value(begins);
        Value(rects);
        Value(rendered);
        const auto &buffers = (w->*&Access::_world).buffers;
        for (auto region : {&buffers.dirty_working, &buffers.dirty_screen})
        {
            const auto &bounds = region->bounds;
            RC r(bounds.left, bounds.top, bounds.right, bounds.bottom);
            Value(mm_region_empty(region) != 0);
            Record(&r, sizeof(r));
        }
        const auto rgb = mm_world_buffer_pixels(&buffers.working);
        Record(rgb.pixels, rgb.bytes);
        auto z = mm_depth_owner_bitmap(buffers.depth_working);
        Record(z->pixels, z->row_bytes * buffers.buffer_height);
        Materials();
    }
};
struct PrerenderActor
{
    MMActorOwner owner = {};
    PrerenderBody body = {};
    MMActorPath empty_route = {};
};

static MMSceneRuntimeServices SceneRenderServices(PWorld world, MMSceneOwner *scene)
{
    MMSceneRuntimeServices s = {};
    s.context = world;
    s.events.owner = scene;
    s.playing = [](void *) { return 1; };
    s.events.bind_actor_playback = [](void *p, MMActorPlaybackServices *out) {
        static const auto body = prerender_body_services();
        MMActorPlaybackServices services = {};
        services.owner = &static_cast<PrerenderActor *>(p)->owner;
        services.timeline = mm_actor_track_timeline_services();
        services.effects.renderer.body = &body;
        *out = services;
    };
    s.with_world = [](void *p, MMWorldAccess access, MMWorldApply apply, const void *request) {
        return static_cast<PWorld>(p)->WithServices(access, apply, request);
    };
    return s;
}

int main()
{
    auto app = NewObj TestApp;
    CHECK(app);
    if (auto path = std::getenv("MM_WORLD_RENDER_SNAPSHOT"))
    {
        snapshot = std::fopen(path, "wb");
        CHECK(snapshot);
    }
#ifndef KAUAI_SDL3
    vwig.hdcApp = GetDC(nullptr);
    CHECK(vwig.hdcApp);
#endif
    CHECK(vntl.FInit());
    auto palette = DynamicArray::PglNew(sizeof(Color));
    CHECK(palette);
    for (int i = 0; i < 256; ++i)
    {
        Color c = {byte(i), byte(i), byte(i), 0};
        CHECK(palette->FAdd(&c));
    }
    GraphicsPort::SetActiveColors(palette, fpalIdentity);
    ReleasePpo(&palette);
    auto initial = World::PbwldNew(32, 24);
    CHECK(initial);
    ReleasePpo(&initial);
    auto tex = BrPixelmapAllocate(BR_PMT_INDEX_8, 4, 4, nullptr, 0);
    CHECK(tex);
    std::memset(tex->pixels, 17, 16);
    BrMapAdd(tex);
    solid = BrMaterialAllocate("solid");
    textured = BrMaterialAllocate("textured");
    CHECK(solid && textured);
    for (auto m : {solid, textured})
    {
        m->flags = BR_MATF_PRELIT | BR_MATF_GOURAUD | BR_MATF_TWO_SIDED;
        m->index_base = 11;
        m->index_range = 100;
    }
    textured->colour_map = tex;
    BrMaterialAdd(solid);
    BrMaterialAdd(textured);
    auto model = BrModelAllocate("render-test", 3, 1);
    CHECK(model);
    model->vertices[0].p = BVEC3{{BR_SCALAR(-1), BR_SCALAR(-1), 0}};
    model->vertices[1].p = BVEC3{{BR_SCALAR(1), BR_SCALAR(-1), 0}};
    model->vertices[2].p = BVEC3{{0, BR_SCALAR(1), 0}};
    for (int i = 0; i < 3; ++i)
    {
        model->vertices[i].index = 30 + i * 30;
        model->faces[0].vertices[i] = i;
    }
    BrModelAdd(model);
    auto file = ChunkyFile::PcflCreateTemp();
    CHECK(file);
    auto cache = ChunkyResourceFile::PcrfNew(file, 1 << 20);
    CHECK(cache);
    byte pixels[32 * 24];
    for (int i = 0; i < 32 * 24; ++i)
        pixels[i] = byte(1 + i % 14);
    RC view(0, 0, 32, 24);
    auto bitmap = NewMaskedBitmap(pixels, 32, 24, &view, 0, 0, 0);
    CHECK(bitmap);
    ChunkNumber rgb = 0, z = 0;
    DataBlock block;
    CHECK(file->FAdd(MaskedBitmapSize(bitmap), kctgMbmp, &rgb, &block) && WriteMaskedBitmap(bitmap, &block));
    block.Free();
    ReleaseMaskedBitmap(&bitmap);
    auto depth = NewDepthBitmap(32, 24);
    CHECK(depth);
    CHECK(WriteDepthBitmap(depth, file->WriteOwnerIndex(), kctgZbmp, &z));
    mm_depth_owner_release(depth);
    for (int mode = 0; mode < 6; ++mode)
    {
        auto w = World::PbwldNew(32, 24, mode == 1 || mode == 3, mode == 2 || mode == 3);
        CHECK(w);
        if (mode > 3)
            CHECK(w->FSetRenderScale(mode == 4 ? 2 : 4));
        CHECK(w->FSetBackground(cache->CoreCache(), kctgMbmp, rgb, kctgZbmp, z));
        BMAT34 camera;
        BrMatrix34Identity(&camera);
        camera.m[3][2] = BR_SCALAR(5);
        w->SetCamera(&camera, BR_SCALAR(1), BR_SCALAR(100), BR_ANGLE_DEG(45));
        auto root = BrActorAllocate(BR_ACTOR_NONE, nullptr);
        CHECK(root);
        root->identifier = const_cast<char *>("R");
        auto sibling = BrActorAllocate(BR_ACTOR_NONE, nullptr);
        CHECK(sibling);
        sibling->identifier = const_cast<char *>("S");
        auto actor = BrActorAllocate(BR_ACTOR_MODEL, model);
        CHECK(actor);
        actor->identifier = const_cast<char *>("M");
        actor->material = textured;
        BrActorAdd(root, actor);
        w->AddActor(root);
        w->AddActor(sibling);
        w->SetBeginRenderCallback(Begin);
        w->SetGetRcCallback(Bounds);
        w->SetActorRenderedCallback(Rendered);
        begins = rects = rendered = 0;
        for (int option = 0; option < 8; ++option)
        {
            World::SetRenderWireframe(option & 1);
            World::SetFlatShading(option & 2);
            World::SetNoTexture(option & 4);
            w->MarkDirty();
            w->Render();
            Access::State(w);
            Value(actor->render_style);
            w->Render();
            Value(begins);
            Value(rects);
            Value(rendered);
        }
        MMSceneOwner scene = {};
        SceneMemberMemory scene_memory = {};
        PrerenderActor cached_actor;
        init_scene_members(&scene, &scene_memory);
        scene.data.lastFrame = 5;
        init_prerender_body(&cached_actor.body, 0);
        cached_actor.owner.runtime.body = &cached_actor.body;
        cached_actor.owner.track.route = &cached_actor.empty_route;
        cached_actor.owner.runtime.last = scene.data.lastFrame;
        CHECK(mm_scene_member_append(&scene, MM_SCENE_ACTORS, &cached_actor));
        const auto scene_render = SceneRenderServices(w, &scene);
        CHECK(Access::DepthAttached(w) == (mode == 0));
        mm_scene_prerender(1, &scene_render);
        CHECK(cached_actor.owner.runtime.prerendered && cached_actor.body.detaches == 1 &&
              cached_actor.body.state.shape.hidden == 1 && !cached_actor.body.attached);
        CHECK(!Access::DepthAttached(w));
        Access::State(w);
        mm_scene_end_prerender(&scene_render);
        CHECK(!cached_actor.owner.runtime.prerendered && cached_actor.body.attaches == 1 &&
              !cached_actor.body.state.shape.hidden && cached_actor.body.attached);
        CHECK(Access::DepthAttached(w) == (mode == 0));
        const MMSceneOwnerServices scene_owner = {};
        mm_scene_owner_dispose(&scene, &scene_owner);
        w->Render();
        Access::State(w);
        auto target = GraphicsPort::PgptNewOffscreen(&view, 8);
        CHECK(target);
        auto p = target->PrgbLockPixels();
        std::memset(p, 77, target->CbRow() * 24);
        target->Unlock();
        {
            GraphicsEnvironment env(target);
            RC clip(1, 1, 4, 4);
            w->Draw(&env, &clip, 2, -1);
        }
        GraphicsPort::Flush();
        p = target->PrgbLockPixels();
        Record(p, target->CbRow() * 24);
        target->Unlock();
        ReleasePpo(&target);
        BrActorRemove(root);
        BrActorFree(root);
        BrActorRemove(sibling);
        BrActorFree(sibling);
        ReleasePpo(&w);
    }
    ReleasePpo(&cache);
    ReleasePpo(&file);
    BrModelRemove(model);
    BrModelFree(model);
    BrMaterialRemove(solid);
    BrMaterialRemove(textured);
    BrMaterialFree(solid);
    BrMaterialFree(textured);
    BrMapRemove(tex);
    BrPixelmapFree(tex);
    World::SetRenderWireframe(false);
    World::SetFlatShading(false);
    World::SetNoTexture(false);
    World::CloseBRender();
#ifndef KAUAI_SDL3
    ReleaseDC(nullptr, vwig.hdcApp);
    vwig.hdcApp = nullptr;
#endif
    delete app;
    if (snapshot)
        CHECK(!std::fclose(snapshot));
    std::printf("World render: bytes=%u fingerprint=%08X\n", recorded, hash);
    const unsigned short one = 1;
    if (*reinterpret_cast<const byte *>(&one))
        CHECK(recorded == 528048 && hash == 0x4FC7CD7DU);
}
