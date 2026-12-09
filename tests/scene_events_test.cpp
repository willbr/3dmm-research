#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "soc.h"
#include "scene_archive_fixture.h"
#undef size
ASSERTNAME
void FrameMain(void)
{
}
class TestApp : public ApplicationBase
{
  public:
#ifdef DEBUG
    void WarnProcApp(PSZS f, long n, PSZS s) override
    {
        std::fprintf(stderr, "%s:%ld: %s\n", f, n, s);
    }
    bool FAssertProcApp(PSZS f, long n, PSZS s, void *, long) override
    {
        WarnProcApp(f, n, s);
        std::exit(1);
    }
#endif
};
#define CHECK(c)                                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(c))                                                                                                      \
        {                                                                                                              \
            std::fprintf(stderr, "scene events: %d\n", __LINE__);                                                      \
            std::exit(1);                                                                                              \
        }                                                                                                              \
    } while (0)
static FILE *snapshot;
static unsigned hash = 2166136261U, recorded;
static bool recording = true;
static void Record(const void *p, size_t n)
{
    if (!recording)
        return;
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
class Client : public MovieClientCallbacks
{
  public:
    Client() : MovieClientCallbacks(32, 24, 0)
    {
    }
    void PauseType(WaitReason reason) override
    {
        Value(100);
        Value(reason);
    }
    void SetSndFrame(bool sound) override
    {
        Value(101);
        Value(sound);
    }
};

struct Header
{
    int32_t volume, style, loop, count;
};
struct Access : Scene
{
    using Scene::_BindRuntime;

    static bool PauseWithoutFrame(PScene s)
    {
        int32_t pause[2] = {witForTime, 3};
        auto events = (s->*&Access::_EventServices)();
        return mm_scene_play_event(0, MM_SCENE_PAUSE, pause, 0, &events);
    }
    static bool Play(PScene s, int kind, long frame, void *payload, unsigned mask)
    {
        auto events = (s->*&Access::_EventServices)();
        return mm_scene_play_event(int32_t(frame), kind, payload, mask, &events);
    }
    static bool Unplay(PScene s, int kind)
    {
        auto events = (s->*&Access::_EventServices)();
        return mm_scene_unplay_event(kind, &events);
    }
    static bool Start(PScene s, bool actorsOnly)
    {
        auto events = (s->*&Access::_EventServices)();
        return mm_scene_start_events(actorsOnly, &events);
    }
    static void Populate(PScene s)
    {
        auto frames = (s->*&Access::_FrameTrack)();
        const int times[] = {1, 1, 3, 4, 4, 7};
        for (int i = 0; i < 6; ++i)
        {
            SceneEvent event = {times[i], i == 1 || i == 3 || i == 5 ? sevtPlaySnd : sevtPause};
            Header sound = {100 - i * 5, i == 5 ? stySfx : styMidi, 0, 0};
            int32_t pause[2] = {i == 2 ? witUntilClick : witForTime, i + 1};
            CHECK(SceneArchiveFixture::InsertTrackEvent(frames, frames->rows.count, event.sevt == sevtPlaySnd ? sizeof(sound) : sizeof(pause),
                                  event.sevt == sevtPlaySnd ? static_cast<void *>(&sound) : pause, event));
        }
    }
    static void State(PScene s)
    {
        auto &d = (s->*&Access::_owner).data;
        Value(d.currentFrame);
        Value(d.firstFrame);
        Value(d.lastFrame);
#ifdef MM_ENGINE_SCENE_RUNTIME_H
        auto &r = (s->*&Access::_owner).runtime;
        Value(r.next_event);
        Value(r.disabled);
        Value(r.background_frame);
#else
        Value(s->*&Access::_isevFrmLim);
        Value(s->*&Access::_grfscen);
        Value(s->*&Access::_nfrmSseBkgd);
#endif
        auto sound = static_cast<PSceneSoundEvent>((s->*&Access::_owner).owned[MM_SCENE_BACKGROUND_SOUND]);
        Value(sound != nullptr);
        if (sound)
            Record(sound, sizeof(Header));
    }
};
static bool Missing(const MissingSourceRequest &)
{
    return false;
}
int main()
{
    auto app = NewObj TestApp;
    CHECK(app);
    if (auto name = std::getenv("MM_SCENE_EVENTS_SNAPSHOT"))
    {
        snapshot = std::fopen(name, "wb");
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
    vpcex = CommandExecutionManager::PcexNew(20, 20);
    CHECK(vpcex);
    vpsndm = SoundManager::PsndmNew();
    CHECK(vpsndm);
    String path;
    path.SetSzs(PszLit("."));
    Filename root;
    CHECK(root.FBuildFromPath(&path));
    vptagm = TagManager::PtagmNew(&root, Missing, 0);
    CHECK(vptagm);
    auto client = NewObj Client;
    CHECK(client);
    auto movie = Movie::PmvieNew(false, client, nullptr, cnoNil);
    CHECK(movie);

    for (unsigned mask : {unsigned(fscenPauses), unsigned(fscenAll)})
    {
        auto scene = Scene::PscenNew(movie);
        CHECK(scene);
        Access::Populate(scene);
        scene->Disable(mask);
        for (long frame : {0, 1, 3, 5, 4, 1, -2, 7, 8, 1})
        {
            Value(frame);
            Value(scene->FGotoFrm(frame));
            Access::State(scene);
            for (unsigned flags : {0U, unsigned(fscenSounds), unsigned(fscenActrs), unsigned(fscenAll)})
            {
                MMSceneRuntimeServices runtime;
                Access::_BindRuntime(scene, &runtime);
                Value(flags);
                Value(mm_scene_replay(flags, &runtime) != 0);
                Access::State(scene);
            }
        }
        ReleasePpo(&scene);
    }
    for (unsigned mask : {0U, unsigned(fscenAll)})
    {
        auto scene = Scene::PscenNew(movie);
        CHECK(scene);
        Header sound = {91, styMidi, 0, 0};
        Value(Access::Play(scene, sevtPlaySnd, 5, &sound, mask));
        Access::State(scene);
        for (int failure = 0; failure < 3; ++failure)
        {
            sound.volume = 42 + failure;
#ifdef DEBUG
            vmutxMem.Enter();
            vdmglob.dmaglPv.cactDo = failure ? failure - 1 : 0;
            vdmglob.dmaglPv.cactFail = failure ? 1 : 0;
            vmutxMem.Leave();
#endif
            bool result = Access::Play(scene, sevtPlaySnd, 9, &sound, mask);
#ifdef DEBUG
            vmutxMem.Enter();
            vdmglob.dmaglPv.cactDo = vdmglob.dmaglPv.cactFail = 0;
            vmutxMem.Leave();
#endif
            Value(result);
            Access::State(scene);
            vpers->Clear();
        }
        sound.style = stySfx;
        Value(Access::Play(scene, sevtPlaySnd, 12, &sound, mask));
        Access::State(scene);
        for (int32_t reason : {0, 1, 2, 3})
        {
            int32_t pause[2] = {reason, -7};
            Value(Access::Play(scene, sevtPause, 12, pause, mask));
            Access::State(scene);
        }
        for (int kind : {int(sevtPlaySnd), int(sevtPause), int(sevtAddActr), int(sevtAddTbox), int(sevtSetBkgd)})
        {
            Value(Access::Unplay(scene, kind));
            Access::State(scene);
        }
        Value(Access::Start(scene, false));
        Value(Access::Start(scene, true));
        ReleasePpo(&scene);
    }
    recording = false;
    auto supplemental = Scene::PscenNew(movie);
    CHECK(supplemental && Access::PauseWithoutFrame(supplemental));
    ReleasePpo(&supplemental);
    ReleasePpo(&movie);
    ReleasePpo(&client);
    ReleasePpo(&vptagm);
    ReleasePpo(&vpsndm);
    ReleasePpo(&vpcex);
    BRender::World::CloseBRender();
#ifndef KAUAI_SDL3
    ReleaseDC(nullptr, vwig.hdcApp);
    vwig.hdcApp = nullptr;
#endif
    delete app;
    if (snapshot)
        CHECK(!std::fclose(snapshot));

    std::printf("Scene events: bytes=%u fingerprint=%08X\n", recorded, hash);
    const unsigned short one = 1;
    if (*reinterpret_cast<const byte *>(&one))
    {
        CHECK(recorded == 6928);
#ifdef DEBUG
        CHECK(hash == 0x2B9558EDU);
#else
        CHECK(hash == 0x17EBE56DU);
#endif
    }
}
