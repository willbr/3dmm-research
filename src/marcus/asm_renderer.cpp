#include "asm_renderer.h"
#include "asm_protocol.h"
#include "preview_frame_owner.h"
#include "preview_process.h"
#include "scene_render_snapshot.h"
#include <SDL3/SDL.h>
#include <filesystem>
#include <new>
#include <stdexcept>
#include <utility>
namespace
{
std::string Worker()
{
    if (const char *overridePath = SDL_getenv("MARCUS_ASM_WORKER"))
        return overridePath;
    const auto base = SDL_GetBasePath();
    auto sibling = std::string(base ? base : "") + "marcus-asm-worker.exe";
    if (std::filesystem::is_regular_file(sibling))
        return sibling;
#ifdef MARCUS_ASM_WORKER_PATH
    return MARCUS_ASM_WORKER_PATH;
#else
    return sibling;
#endif
}
void Transfer(SDL_IOStream *stream, void *data, std::size_t bytes, bool write)
{
    auto cursor = static_cast<unsigned char *>(data);
    const auto deadline = SDL_GetTicks() + 90000;
    while (bytes)
    {
        const auto count = write ? SDL_WriteIO(stream, cursor, bytes) : SDL_ReadIO(stream, cursor, bytes);
        if (!count)
        {
            if (SDL_GetIOStatus(stream) != SDL_IO_STATUS_NOT_READY || SDL_GetTicks() >= deadline)
                throw std::runtime_error("The x86 ASM renderer exited or timed out.");
            SDL_Delay(1);
            continue;
        }
        cursor += count;
        bytes -= count;
    }
}
} // namespace
struct MarcusASMRenderer::Impl
{
    std::shared_ptr<const MarcusSceneRenderSnapshot> installed;
    SDL_Process *process = nullptr;
    SDL_IOStream *input = nullptr, *output = nullptr;
    ~Impl()
    {
        if (!process)
            return;
        SDL_CloseIO(input);
        int status;
        const auto deadline = SDL_GetTicks() + 100;
        while (!SDL_WaitProcess(process, false, &status) && SDL_GetTicks() < deadline)
            SDL_Delay(1);
        if (!SDL_WaitProcess(process, false, &status))
        {
            SDL_KillProcess(process, true);
            SDL_WaitProcess(process, true, &status);
        }
        SDL_DestroyProcess(process);
    }
};
bool MarcusASMRenderer::Available(MM::Error &error)
{
#ifdef _WIN32
    if (std::filesystem::is_regular_file(Worker()))
        return true;
#endif
    error.message =
        "BRender CPU ASM requires the 32-bit marcus-asm-worker.exe. Build build/marcus-x86 or place it beside Marcus.";
    return false;
}
MarcusASMRenderer::MarcusASMRenderer(const MarcusSceneRenderSnapshot &snapshot, const std::string &resources)
    : impl(new Impl)
{
    MM::Error error;
    if (!Available(error))
        throw std::runtime_error(error.message);
    const auto executable = Worker();
    const auto fonts = snapshot.movie ? snapshot.movie->fontDirectory.u8string() : std::string{};
    const char *args[] = {executable.c_str(), snapshot.base.c_str(), resources.c_str(), "--scene-snapshot", fonts.c_str(), nullptr};
    impl->process = marcus_preview_process_start(args, 1, 1);
    if (!impl->process)
        throw std::runtime_error(std::string("Cannot start x86 ASM renderer: ") + SDL_GetError());
    impl->input = SDL_GetProcessInput(impl->process);
    impl->output = SDL_GetProcessOutput(impl->process);
    if (!impl->input || !impl->output)
        throw std::runtime_error("Cannot open x86 ASM renderer streams.");
    std::uint32_t hello[2] = {};
    try { Transfer(impl->output, hello, sizeof(hello), false); }
    catch (const std::runtime_error &e)
    {
        throw std::runtime_error(std::string(e.what()) + " Rebuild marcus-asm-worker and Marcus together.");
    }
    if (hello[0] != MARCUS_ASM_MAGIC || hello[1] != 32)
        throw std::runtime_error("The x86 ASM renderer helper is outdated or incompatible. Rebuild marcus-asm-worker and Marcus together.");
}
MarcusASMRenderer::~MarcusASMRenderer() = default;
bool MarcusASMRenderer::Render(int scene, int frame, const MMPreviewView &view, MMPreviewOwnedFrame &output,
                               MM::Error &error, const MMMovieActorPlacement *placements, std::uint32_t count,
                               std::shared_ptr<const MarcusSceneRenderSnapshot> snapshot, bool resetOrbit)
{
    try
    {
        auto request = MarcusASM::Encode(scene, frame, view);
        if (resetOrbit) request.flags |= MARCUS_ASM_RESET_ORBIT;
        request.placement_count = count;
        auto path = snapshot ? snapshot->request->path.u8string() : std::string{};
        if (path.size() > MARCUS_ASM_SNAPSHOT_PATH_LIMIT)
            throw std::runtime_error("The ASM scene snapshot path is too long.");
        request.snapshot_bytes = static_cast<MMU32>(path.size());
        Transfer(impl->input, &request, sizeof(request), true);
        if (count) Transfer(impl->input, const_cast<MMMovieActorPlacement *>(placements), std::size_t(count) * sizeof(*placements), true);
        if (!path.empty()) Transfer(impl->input, path.data(), path.size(), true);
        SDL_FlushIO(impl->input);
        MarcusASM::Reply reply;
        Transfer(impl->output, &reply, sizeof(reply), false);
        if (reply.magic != MARCUS_ASM_MAGIC || reply.error_bytes > 65536 || reply.depth > 1 || reply.width > 4096 ||
            reply.height > 4096)
            throw std::runtime_error("Invalid x86 ASM renderer response.");
        if (reply.error_bytes)
        {
            error.message.resize(reply.error_bytes);
            Transfer(impl->output, error.message.data(), reply.error_bytes, false);
            return false;
        }
        if (reply.width != view.width || reply.height != view.height)
            throw std::runtime_error("ASM renderer returned unexpected dimensions.");
        MarcusPreviewFrame received;
        if (!mm_preview_owned_frame_allocate(&received, reply.width, reply.height, reply.depth))
            throw std::bad_alloc();
        auto &image = received.image;
        image.covered = reply.covered;
        image.position[0] = reply.camera.x;
        image.position[1] = reply.camera.y;
        image.position[2] = reply.camera.z;
        image.yaw = reply.camera.yaw;
        image.pitch = reply.camera.pitch;
        image.roll = reply.camera.roll;
        image.move_speed = reply.camera.move_speed;
        image.vertical_fov = reply.camera.vertical_fov;
        image.projection = MarcusASM::Decode(reply.projection);
        image.scene_camera = MarcusASM::Decode(reply.scene_camera);
        const auto pixels = std::size_t(reply.width) * reply.height;
        Transfer(impl->output, image.rgba, pixels * 4, false);
        if (image.depth)
            Transfer(impl->output, image.depth, pixels * sizeof(float), false);
        std::swap(output, static_cast<MMPreviewOwnedFrame &>(received));
        if (snapshot) impl->installed = std::move(snapshot);
        return true;
    }
    catch (const std::exception &e)
    {
        error.message = e.what();
        return false;
    }
}
