#include "asm_renderer.h"
#include "asm_protocol.h"
#include "player.h"
#include "preview_frame_owner.h"
#include "scene_render_snapshot.h"
#include <SDL3/SDL_main.h>
#include <cstdio>
#include <cstring>
#include <exception>
#include <memory>
#include <fcntl.h>
#include <io.h>
#ifndef MARCUS_X86_ASM
#error The ASM worker must link the original 32-bit MASM implementation.
#endif

namespace
{
struct WorkerHost
{
    MarcusPlayer *player;
    const char *base, *resources, *fonts;
    bool opened = false;
    MM::Error error;
    MarcusPreviewFrame frame;
    char exceptionMessage[1024] = {};

    template <class Effect> int Run(Effect effect) noexcept
    {
        try { return effect(); }
        catch (const std::exception &e)
        {
            std::snprintf(exceptionMessage, sizeof(exceptionMessage), "%s", e.what());
        }
        catch (...)
        {
            std::snprintf(exceptionMessage, sizeof(exceptionMessage), "ASM renderer raised an unknown exception.");
        }
        return 0;
    }
};

void Begin(void *context) noexcept
{
    auto &host = *static_cast<WorkerHost *>(context);
    host.error = {};
    host.exceptionMessage[0] = '\0';
}

int ApplySnapshot(void *context, const char *path, MMI32 scene) noexcept
{
    auto &host = *static_cast<WorkerHost *>(context);
    return host.Run([&] {
        if (!host.opened)
            host.opened = MarcusOpenSceneSnapshotBase(host.player, host.base, host.resources, host.fonts);
        return host.opened && MarcusApplySceneSnapshot(host.player, path, scene);
    });
}

int ApplyPlacements(void *context, const MMMovieActorPlacement *offsets, MMU32 count) noexcept
{
    auto &host = *static_cast<WorkerHost *>(context);
    return host.Run([&] { return MarcusApplyPropOffsets(host.player, offsets, count, host.error); });
}

int Render(void *context, const MarcusASMRequest *request, MarcusASMOutput *frame) noexcept
{
    auto &host = *static_cast<WorkerHost *>(context);
    if (!host.Run([&] { return MarcusRenderLocalWorld(host.player, MarcusASM::Decode(*request), host.frame, host.error); }))
        return 0;
    const auto &image = host.frame.image;
    frame->reply.width = image.width;
    frame->reply.height = image.height;
    frame->reply.covered = image.covered;
    frame->reply.depth = image.depth != nullptr;
    frame->reply.camera = {image.position[0], image.position[1], image.position[2], image.yaw, image.pitch,
                           image.move_speed, image.roll, image.vertical_fov};
    frame->reply.projection = MarcusASM::Encode(image.projection);
    frame->reply.scene_camera = MarcusASM::Encode(image.scene_camera);
    const auto pixels = std::size_t(image.width) * image.height;
    frame->rgba = image.rgba;
    frame->rgba_bytes = pixels * 4;
    frame->depth = image.depth;
    frame->depth_bytes = image.depth ? pixels * sizeof(float) : 0;
    return 1;
}

const char *ErrorMessage(void *context, size_t *bytes) noexcept
{
    const auto &host = *static_cast<WorkerHost *>(context);
    if (host.exceptionMessage[0])
    {
        *bytes = std::strlen(host.exceptionMessage);
        return host.exceptionMessage;
    }
    *bytes = host.error.message.size();
    return host.error.message.c_str();
}
} // namespace

int main(int argc, char **argv)
{
    if (argc != 5 || std::strcmp(argv[3], "--scene-snapshot"))
        return 2;
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    std::unique_ptr<MarcusPlayer, decltype(&marcus_destroy)> player(marcus_create(), marcus_destroy);
    if (!player)
        return 1;
    marcus_set_muted(player.get(), 1);
    WorkerHost host{player.get(), argv[1], argv[2], argv[4], false, {}, {}};
    const MarcusASMWorkerServices services = {&host, Begin, ApplySnapshot, ApplyPlacements, Render, ErrorMessage};
    return marcus_asm_worker_run(player.get(), stdin, stdout, &services);
}
