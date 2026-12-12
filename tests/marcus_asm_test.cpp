#include "asm_renderer.h"
#include "asm_wire.h"
#include "player.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
#define CHECK(value)                                                                                                   \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(value))                                                                                                  \
        {                                                                                                              \
            std::fprintf(stderr, "ASM check failed at %d: %s\n", __LINE__, marcus_error(player.get()));                \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)

static int FakeWorker()
{
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    const char *mode = SDL_getenv("MARCUS_TEST_ASM_REPLY");
    if (!mode)
        return 2;
    MMU32 hello[] = {MARCUS_ASM_MAGIC, 32};
    if (!std::strcmp(mode, "hello"))
        hello[1] = 64;
    if (std::fwrite(hello, sizeof(hello), 1, stdout) != 1 || std::fflush(stdout) || hello[1] != 32)
        return 0;
    MarcusASMRequest request;
    if (std::fread(&request, sizeof(request), 1, stdin) != 1)
        return 2;
    std::size_t remaining = std::size_t(request.placement_count) * sizeof(MMMovieActorPlacement) + request.snapshot_bytes;
    char buffer[512];
    while (remaining)
    {
        const auto bytes = std::min(remaining, sizeof(buffer));
        if (std::fread(buffer, 1, bytes, stdin) != bytes)
            return 2;
        remaining -= bytes;
    }
    MarcusASMReply reply{};
    reply.magic = MARCUS_ASM_MAGIC;
    const char message[] = "Synthetic ASM worker diagnostic.";
    if (!std::strcmp(mode, "error"))
        reply.error_bytes = sizeof(message) - 1;
    else
    {
        reply.width = request.width;
        reply.height = request.height;
    }
    if (std::fwrite(&reply, sizeof(reply), 1, stdout) != 1)
        return 2;
    if (reply.error_bytes)
        return std::fwrite(message, 1, reply.error_bytes, stdout) == reply.error_bytes ? 0 : 2;
    return std::fwrite("partial", 1, 7, stdout) == 7 ? 0 : 2;
}

static bool CheckWorkerFailure(MarcusPlayer *player, const char *helper, const char *mode, const char *message)
{
    SDL_Environment *environment = SDL_GetEnvironment();
    const char *worker = SDL_getenv("MARCUS_ASM_WORKER");
    const bool haveWorker = worker != nullptr;
    const std::string original = haveWorker ? worker : "";
    if (!SDL_SetEnvironmentVariable(environment, "MARCUS_TEST_ASM_REPLY", mode, true))
        return false;
    MarcusImage output{};
    const bool failed = SDL_SetEnvironmentVariable(environment, "MARCUS_ASM_WORKER", helper, true) &&
        !marcus_render(player, 320, 180, 1, 0, 0, 1, &output) && !output.width && !output.rgba &&
        std::strstr(marcus_error(player), message);
    const bool restored = haveWorker ? SDL_SetEnvironmentVariable(environment, "MARCUS_ASM_WORKER", original.c_str(), true) :
        SDL_UnsetEnvironmentVariable(environment, "MARCUS_ASM_WORKER");
    SDL_UnsetEnvironmentVariable(environment, "MARCUS_TEST_ASM_REPLY");
    return failed && restored;
}

int main(int argc, char **argv)
{
    if (argc == 5 && !std::strcmp(argv[3], "--scene-snapshot"))
        return FakeWorker();
    if (argc != 4 || !std::filesystem::exists(argv[1]) || !std::filesystem::exists(argv[2]) ||
        marcus_asm_renderer_unavailable())
        return 77;
    std::unique_ptr<MarcusPlayer, decltype(&marcus_destroy)> player(marcus_create(), marcus_destroy);
    CHECK(player && marcus_add_scene(player.get(), 11, argv[2], argv[3]));
    MarcusImage inserted = {};
    CHECK(marcus_set_renderer(player.get(), MARCUS_RENDERER_BRENDER_ASM));
    CHECK(CheckWorkerFailure(player.get(), argv[0], "hello", "outdated or incompatible"));
    CHECK(CheckWorkerFailure(player.get(), argv[0], "error", "Synthetic ASM worker diagnostic."));
    CHECK(CheckWorkerFailure(player.get(), argv[0], "partial", "exited or timed out"));
    CHECK(marcus_render(player.get(), 320, 180, 1, 0, 0, 1, &inserted));
    const std::vector<unsigned char> empty(inserted.rgba, inserted.rgba + inserted.pitch * inserted.height);
    // Fresh black scene followed by Alexander: test authoring through the
    // separate 32-bit helper, not only the in-process CPU renderer.
    CHECK(marcus_add_actor(player.get(), 0x2010) == 0);
    CHECK(marcus_render(player.get(), 320, 180, 1, 0, 0, 1, &inserted));
    CHECK(std::memcmp(empty.data(), inserted.rgba, empty.size()) != 0);
    CHECK(marcus_add_actor(player.get(), 0x2010) == 1);
    CHECK(marcus_render(player.get(), 320, 180, 0, 15, 10, 1, &inserted));
    CHECK(marcus_undo(player.get()) && marcus_undo(player.get()));
    CHECK(marcus_render(player.get(), 320, 180, 1, 0, 0, 1, &inserted));
    CHECK(std::memcmp(empty.data(), inserted.rgba, empty.size()) == 0);

    CHECK(marcus_add_actor(player.get(), 0x2010) == 0 && marcus_set_orbit_target(player.get(), -1));
    const auto renderOrbit = [&] { return marcus_render(player.get(), 320, 180, 0, 15, 10, 1, &inserted); };
    const auto pixels = [&] { return std::vector<unsigned char>(inserted.rgba, inserted.rgba + inserted.pitch * inserted.height); };
    CHECK(renderOrbit());
    const auto original = pixels();
    const auto orbit = inserted.projection;
    CHECK(marcus_tweak_object_path(player.get(), 0, 4, 0, 0));
    CHECK(renderOrbit());
    CHECK(pixels() != original);
    const auto routed = pixels();
    CHECK(!std::memcmp(orbit.transform, inserted.projection.transform, sizeof(orbit.transform)));
    MarcusObject actor{};
    CHECK(marcus_object(player.get(), 0, &actor));
    CHECK(marcus_preview_object_position(player.get(), 0, actor.x + 3, actor.y, actor.z) &&
          renderOrbit() && pixels() != routed);
    CHECK(!std::memcmp(orbit.transform, inserted.projection.transform, sizeof(orbit.transform)));
    CHECK(marcus_seek(player.get(), inserted.frame) && renderOrbit() && pixels() == routed);
    CHECK(marcus_undo(player.get()) && renderOrbit() && pixels() == original);
    CHECK(marcus_tweak_object_path(player.get(), 0, 4, 0, 0) && renderOrbit());
    marcus_reset_framing(player.get());
    CHECK(renderOrbit() && std::memcmp(orbit.transform, inserted.projection.transform, sizeof(orbit.transform)));

    CHECK(marcus_open(player.get(), argv[1], argv[2], argv[3]));
    marcus_set_muted(player.get(), 1);
    MarcusInfo info = {};
    MarcusScene scene = {};
    MarcusImage image = {};
    CHECK(marcus_info(player.get(), &info));
    for (int selected = 0; selected < info.scene_count && selected < 3; ++selected)
    {
        CHECK(marcus_scene(player.get(), selected, &scene) && marcus_select_scene(player.get(), selected));
        for (long frame : {scene.first_frame, scene.last_frame})
        {
            CHECK(marcus_seek(player.get(), frame));
            CHECK(marcus_set_renderer(player.get(), MARCUS_RENDERER_BRENDER));
            CHECK(marcus_render(player.get(), 544, 306, 1, 0, 0, 1, &image));
            const std::vector<unsigned char> cpu(image.rgba, image.rgba + image.pitch * image.height);
            CHECK(marcus_set_renderer(player.get(), MARCUS_RENDERER_BRENDER_ASM));
            CHECK(marcus_render(player.get(), 544, 306, 1, 0, 0, 1, &image));
            CHECK(image.width == 544 && image.height == 306 && image.scene == selected && image.frame == frame);
            const std::vector<unsigned char> assembly(image.rgba, image.rgba + image.pitch * image.height);
            CHECK(marcus_render(player.get(), 544, 306, 1, 0, 0, 1, &image));
            CHECK(!std::memcmp(assembly.data(), image.rgba, assembly.size()));
            CHECK(marcus_render(player.get(), 320, 240, 0, 15, 10, 1, &image));
            CHECK(image.width == 320 && image.height == 240 && image.projection.valid);
            CHECK(marcus_set_renderer(player.get(), MARCUS_RENDERER_BRENDER));
            CHECK(marcus_render(player.get(), 544, 306, 1, 0, 0, 1, &image));
            CHECK(!std::memcmp(cpu.data(), image.rgba, cpu.size()));
        }
    }
    CHECK(marcus_open(player.get(), argv[1], argv[2], argv[3]));
    CHECK(marcus_set_renderer(player.get(), MARCUS_RENDERER_BRENDER_ASM));
    CHECK(marcus_render(player.get(), 544, 306, 1, 0, 0, 1, &image));
    std::puts("x86 ASM worker recovery, scene/frame switching, deterministic pixels, work camera, CPU restoration and reload passed");
}
