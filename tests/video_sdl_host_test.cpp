/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "video_sdl.h"
#include "video_stream_host.h"
#include "avi_fixture.h"
#include <cstdio>
#include <memory>
#include "frame.h"
#undef size
ASSERTNAME
void FrameMain(void)
{
}
class TestApp : public ApplicationBase
{
  public:
    GraphicsPort *EnsureDrawingPort()
    {
        RC bounds(0, 0, 8, 8);
        return _PgptEnsure(&bounds);
    }
};
#define CHECK(v)                                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(v))                                                                                                      \
        {                                                                                                              \
            std::fprintf(stderr, "SDL video host failed at %d: %s\n", __LINE__, #v);                                   \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)
int main(int argc, char **argv)
{
    if (argc != 2)
        return 2;
    static TestApp app;
    _putenv_s("KAUAI_FONT_PROVIDER", "freetype");
    CHECK(vntl.FInit());
#ifndef WIN
    // Native ports borrow a device palette; the CPU backend requires an
    // explicit palette, just as Studio installs one from its real resources.
    auto palette = DynamicArray::PglNew(sizeof(Color), 256);
    CHECK(palette && palette->FSetIvMac(256));
    for (int i = 0; i < 256; ++i)
    {
        const auto level = static_cast<byte>(i);
        Color color{level, level, level, 0};
        palette->Put(i, &color);
    }
    GraphicsPort::SetActiveColors(palette, 0);
    ReleasePpo(&palette);
#endif
    CHECK(app.EnsureDrawingPort() && app.EnsureDrawingPort()->CbitPixel() == 8);
    const auto writeMovie = [&](const AviFixture::Bytes &bytes) {
        auto file = std::fopen(argv[1], "wb");
        if (!file)
            return false;
        const bool written = std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();
        return std::fclose(file) == 0 && written;
    };
    const auto bytes = AviFixture::Fixture(true);
    CHECK(writeMovie(bytes));
    String path;
    path.SetSzs(argv[1]);
    Filename name;
    CHECK(name.FBuildFromPath(&path));
    RC bounds(0, 0, 8, 8);
    auto port = GraphicsPort::PgptNewOffscreen(&bounds, 32);
    CHECK(port);
    std::unique_ptr<KauaiVideo::StreamHost> host(KauaiVideo::NewSDLStreamHost(true));
    const auto beforeOpen = KauaiVideo::SDLVideoStats();
    CHECK(host && host->Open(&name) && host->ControlsPlayback());
    CHECK(name.FDelete());
    CHECK(app.EnsureDrawingPort()->CbitPixel() == 32);
    CHECK(host->Info().frames == 3 && host->Info().width == 4);
    GraphicsEnvironment environment(port);
    const auto beforeDraw = KauaiVideo::SDLVideoStats();
    CHECK(beforeDraw.opened == beforeOpen.opened + 1 && beforeDraw.decoded == beforeOpen.decoded &&
          beforeDraw.presented == beforeOpen.presented);
    for (int i : {0, 0, 1, 2, 2, 0})
    {
        CHECK(host->DrawFrame(i, &environment, &bounds));
        const auto p = reinterpret_cast<const std::uint32_t *>(port->PrgbLockPixels());
        for (int pixel = 0; pixel < 64; ++pixel)
            CHECK((p[pixel] & 0xFFFFFF) == (i ? 0x0B1621u : 0x07F807u));
        port->Unlock();
    }
    const auto afterDraw = KauaiVideo::SDLVideoStats();
    CHECK(afterDraw.decoded == beforeDraw.decoded + 4 && afterDraw.presented == beforeDraw.presented + 6);
    RC empty(0, 0, 0, 0);
    CHECK(!host->DrawFrame(1, &environment, &empty));
    const auto rejected = KauaiVideo::SDLVideoStats();
    CHECK(rejected.decoded == afterDraw.decoded + 1 && rejected.presented == afterDraw.presented);
    CHECK(host->DrawFrame(1, &environment, &bounds));
    const auto redrawn = KauaiVideo::SDLVideoStats();
    CHECK(redrawn.decoded == rejected.decoded && redrawn.presented == rejected.presented + 1);
    CHECK(!port->FHasNativeContext() && !port->FHasNativeMirror());
    CHECK(!host->DrawFrame(-1, &environment, &bounds) && !host->DrawFrame(3, &environment, &bounds));
    CHECK(host->Start(0) && host->Playing());
    host->Stop();
    CHECK(!host->Playing());
    auto broken = bytes;
    const auto packet = AviFixture::Payload(broken, "00dc");
    broken[packet] = 0;
    broken[packet + 1] = 0x84; // Zero-length skip fails first-frame admission.
    CHECK(writeMovie(broken));
    CHECK(host->Start(0) && host->Playing());
    const auto beforeFailure = KauaiVideo::SDLVideoStats();
    CHECK(!host->Open(&name) && host->Info().frames == 0 && host->TimeForFrame(0) == -1);
    CHECK(!host->Playing() && !host->DrawFrame(0, &environment, &bounds));
    const auto afterFailure = KauaiVideo::SDLVideoStats();
    CHECK(afterFailure.opened == beforeFailure.opened && afterFailure.decoded == beforeFailure.decoded &&
          afterFailure.presented == beforeFailure.presented && name.FDelete());
    CHECK(app.EnsureDrawingPort()->CbitPixel() == 8);
    auto replacement = bytes;
    replacement[packet] = 8;
    CHECK(writeMovie(replacement) && host->Open(&name) && host->DrawFrame(0, &environment, &bounds));
    const auto pixels = reinterpret_cast<const std::uint32_t *>(port->PrgbLockPixels());
    CHECK((pixels[0] & 0xFFFFFF) == 0x08F708u);
    port->Unlock();
    CHECK(!host->Open(nullptr) && host->Info().frames == 0 && app.EnsureDrawingPort()->CbitPixel() == 8);
    CHECK(host->Open(&name));
    host.reset();
    CHECK(app.EnsureDrawingPort()->CbitPixel() == 8);
    vpcex = CommandExecutionManager::PcexNew(20, 20);
    auto base = NewObj GraphicsObject(CommandHandler::HidUnique());
    CHECK(vpcex && base);
    for (bool windowed : {false, true})
    {
        const auto before = KauaiVideo::SDLVideoStats();
        auto video = Video::PgvidNew(&name, base, windowed);
        CHECK(video && video->FIs(kclsVideoStream) && video->NfrMac() == 3 && video->NfrCur() == 0);
        RC source;
        video->GetRc(&source);
        CHECK(source.Dxp() == 4 && source.Dyp() == 4);
        CHECK(video->FPlay() && video->FPlaying());
        const auto playing = KauaiVideo::SDLVideoStats();
        CHECK(playing.opened == before.opened + 1 && playing.started == before.started + 1 &&
              playing.queuedAudioBytes == before.queuedAudioBytes + (windowed ? 11025 : 0));
        ReleasePpo(&video);
    }
    CHECK(name.FDelete());
    vpers->Clear();
    CHECK(!Video::PgvidNew(&name, base, false) && vpers->FIn(ercCantOpenVideo));
    CHECK(app.EnsureDrawingPort()->CbitPixel() == 8);
    ReleasePpo(&base);
    ReleasePpo(&vpcex);
    ReleasePpo(&port);
    std::puts("SDL video host: bounded file loading, cached frame seeks, actual portable GraphicsEnvironment pixels, "
              "no native mirrors, playback and released handles passed.");
}
