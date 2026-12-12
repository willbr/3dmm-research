#include "gpu_device.h"
#include "mm/preview_rasterizer.h"
#include "asm_renderer.h"
#include "asm_wire.h"
#include "player.h"
#include "render_plan.h"
#include "settings.h"
#include "mm/preview.h"
#include "mm/preview_pick.h"
#include "mm/preview_session.h"
#include "zb_capture.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <vector>

#define CHECK(value)                                                                                                   \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(value))                                                                                                  \
        {                                                                                                              \
            std::fprintf(stderr, "line %d: %s (%s)\n", __LINE__, #value, error.message.c_str());                       \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)

static int CheckFramePicking()
{
    MM::Error error;
    MMPreviewSession session{};
    session.playback.selected = 2;
    MarcusImage image{};
    image.scene = 2;
    image.frame = 9;
    image.document = 11;
    image.width = image.height = 64;
    image.projection.valid = 1;
    image.projection.orthographic = 1;
    image.projection.ortho_height = 20;
    struct Probe
    {
        int geometry = 0;
        bool authored = false;
        bool valid = true;
    } probe;
    const MarcusFramePickHost host{&probe,
        [](void *context, const MMPreviewProjection *projection, int authored, MMU32 width, MMU32 height,
           int x, int y, MMI32 *object, float *distance) {
            auto &p = *static_cast<Probe *>(context);
            ++p.geometry;
            p.valid &= (authored != 0) == p.authored && width == 64 && height == 64 && x == 2 && y == 20 && projection->valid &&
                       projection->orthographic && projection->ortho_height == 20;
            *object = 7;
            *distance = 12;
            return int(MM_PREVIEW_PICK_OK);
        }, nullptr};
    int object = 5;
    MarcusFramePickStatus status;
    const auto pick = [&](MMI32 frame, unsigned long document) {
        return marcus_pick_frame(&session, frame, document, &image, 2, 20, &object, &host, &status);
    };
    CHECK(pick(8, 11) == MARCUS_PICK_STALE && object == -1 && !status.caption);
    CHECK(pick(9, 12) == MARCUS_PICK_STALE && object == -1 && !status.caption);
    image.scene = 1;
    CHECK(pick(9, 11) == MARCUS_PICK_STALE && object == -1);
    image.scene = 2;
    session.playback.presentation.clock.transition = 1;
    image.authored_camera = 1;
    CHECK(pick(9, 11) == MARCUS_PICK_OK && object == -1);
    CHECK(!probe.geometry);
    image.authored_camera = 0;
    CHECK(pick(9, 11) == MARCUS_PICK_OK && object == 7);

    // A laid-out, empty caption with opaque paper blocks an authored pick.
    image.authored_camera = 1;
    probe.authored = true;
    session.playback.presentation.clock.transition = 0;
    session.live.status.frame = image.frame;
    MMCaptionSource caption{};
    caption.layout.box = {0, 0, 120, 160};
    caption.first = 1;
    caption.end = 20;
    caption.background = 0x01ff0000U;
    CHECK(mm_caption_scene_init(&session.captions));
    CHECK(!mm_caption_scene_load(&session.captions, 1, &caption,
        [](const void *context, size_t, MMCaptionSource *out) {
            *out = *static_cast<const MMCaptionSource *>(context);
            return 1;
        }));
    session.captions.rows[0].runs.ready = 1;
    const int occluded = pick(9, 11);
    mm_caption_scene_dispose(&session.captions);
    CHECK(occluded == MARCUS_PICK_OK && object == -1 && !status.caption);
    CHECK(probe.geometry == 2 && probe.valid);
    return 0;
}

int main(int argc, char **argv)
{
    MM::Error error;
    if (CheckFramePicking()) return 1;
    // Pure settings/API checks also run on machines with no GPU.
    CHECK(marcus_renderer_from_id("brender") == MARCUS_RENDERER_BRENDER);
    CHECK(marcus_renderer_from_id("brender-compute") == MARCUS_RENDERER_BRENDER_COMPUTE);
    CHECK(marcus_renderer_from_id("sdl-gpu") == MARCUS_RENDERER_SDL_GPU);
    CHECK(marcus_renderer_from_id("brender-asm") == MARCUS_RENDERER_BRENDER_ASM);
    CHECK(!marcus_renderer_is_gpu(MARCUS_RENDERER_BRENDER_ASM));
    {
        MMPreviewView view{};
        view.width=544; view.height=306; view.free_camera=true;
        view.position[0]=17; view.yaw=31; view.depth=true; view.object=2;
        MarcusASMRequest packet;
        marcus_asm_write_view(&packet, 3, -5, &view);
        MMPreviewView decoded;
        marcus_asm_read_view(&packet, &decoded);
        CHECK(packet.scene==3 && packet.frame==-5 && decoded.width==544 && decoded.height==306);
        CHECK(decoded.free_camera && !decoded.authored && decoded.depth && decoded.object==2);
        CHECK(decoded.position[0]==17 && decoded.yaw==31 && !decoded.rasterizer);
    }
    CHECK(marcus_renderer_from_id("invalid") == -1 && marcus_renderer_from_id(nullptr) == -1);
    auto player = marcus_create();
    CHECK(player && marcus_get_renderer(player) == MARCUS_RENDERER_BRENDER);
    CHECK(!marcus_set_renderer(player, -1) && !marcus_set_renderer(player, MARCUS_RENDERER_COUNT));
    CHECK(marcus_get_renderer(player) == MARCUS_RENDERER_BRENDER);
    marcus_destroy(player);

    MarcusShortcuts shortcuts = {}, loaded = {};
    shortcuts_defaults(&shortcuts);
    CHECK(shortcuts_reserved(SDLK_Z, MARCUS_MOD_CTRL));
    CHECK(shortcuts_reserved(SDLK_Z, MARCUS_MOD_GUI));
    CHECK(!shortcuts_reserved(SDLK_Z, 0));
    CHECK(!shortcuts.debug_overlay);
    CHECK(!shortcuts.playback_rate && !shortcuts.playback_modifier);
    CHECK(!shortcuts.movie_debug_overlay && !shortcuts.work_debug_overlay);
    CHECK(shortcuts.show_cameras);
    CHECK(shortcuts.renderer == MARCUS_RENDERER_BRENDER);
    CHECK(shortcuts.render_resolution == MARCUS_DEFAULT_RESOLUTION);
    CHECK(shortcuts.work_renderer == MARCUS_RENDERER_BRENDER);
    CHECK(shortcuts.work_render_resolution == MARCUS_DEFAULT_RESOLUTION);
    MarcusRenderOptions invalidOptions = {};
    CHECK(marcus_render_options_valid(&invalidOptions));
    invalidOptions.antialias = 3;
    CHECK(!marcus_render_options_valid(&invalidOptions));
    MarcusRenderOptions renderOptions = {};
    renderOptions.antialias = 2;
    renderOptions.orthographic = renderOptions.ground_grid = 1;
    renderOptions.axis_view = 3;
    MarcusRenderRequest request{1024, 183, MARCUS_RENDERER_SDL_GPU, 1, 0, 1, 1};
    MarcusRenderPlan plan;
    CHECK(marcus_render_options_supported(request.renderer, &renderOptions));
    CHECK(marcus_render_plan(&request, &renderOptions, &plan));
    CHECK(plan.width == 4096 && plan.height == 732 && plan.scale == 4);
    CHECK(plan.movie && plan.depth && plan.palette && !plan.axis && !plan.orthographic && !plan.grid);
    request.width++;
    CHECK(!marcus_render_plan(&request, &renderOptions, &plan) && plan.width == 4096);
    request.renderer = MARCUS_RENDERER_BRENDER_ASM;
    request.free_camera = 1;
    CHECK(!marcus_render_options_supported(request.renderer, &renderOptions));
    CHECK(marcus_render_plan(&request, &renderOptions, &plan));
    CHECK(plan.width == 1025 && plan.scale == 1 && plan.use_worker);
    CHECK(!plan.movie && plan.depth && !plan.palette && !plan.axis && !plan.orthographic && plan.grid);
    request.authored = 0;
    CHECK(marcus_render_plan(&request, &renderOptions, &plan));
    CHECK(plan.axis == 3 && plan.orthographic && plan.use_worker);
    CHECK(marcus_render_resolution(MARCUS_DEFAULT_RESOLUTION)->width == 544 &&
          marcus_render_resolution(MARCUS_DEFAULT_RESOLUTION)->height == 306);
    CHECK(!marcus_render_resolution(-1) && !marcus_render_resolution(MARCUS_RESOLUTION_COUNT));
    const auto path =
        std::filesystem::temp_directory_path() / ("marcus-renderer-" + std::to_string(SDL_GetTicksNS()) + ".cfg");
    struct RemoveSettings
    {
        std::filesystem::path path;
        ~RemoveSettings()
        {
            std::error_code ignored;
            std::filesystem::remove(path, ignored);
        }
    } removeSettings{path};
    char message[256] = {};
    shortcuts.renderer = MARCUS_RENDERER_SDL_GPU;
    shortcuts.work_renderer = MARCUS_RENDERER_BRENDER_COMPUTE;
    shortcuts.debug_overlay = 1;
    shortcuts.movie_debug_overlay = 1;
    shortcuts.show_cameras = 0;
    CHECK(shortcuts_save(path.u8string().c_str(), &shortcuts, message, sizeof(message)));
    shortcuts_defaults(&loaded);
    CHECK(shortcuts_load(path.u8string().c_str(), &loaded, message, sizeof(message)));
    CHECK(loaded.renderer == MARCUS_RENDERER_SDL_GPU);
    CHECK(loaded.work_renderer == MARCUS_RENDERER_BRENDER_COMPUTE);
    CHECK(loaded.debug_overlay);
    CHECK(loaded.movie_debug_overlay && !loaded.work_debug_overlay);
    CHECK(!loaded.show_cameras);
    shortcuts.debug_overlay = 0;
    shortcuts.movie_debug_overlay = 0;
    shortcuts.work_debug_overlay = 1;
    shortcuts.show_cameras = 1;
    shortcuts.movie_view = {MARCUS_DISPLAY_FLAT, 1, 1, 1, 0, 0};
    shortcuts.work_view = {MARCUS_DISPLAY_NORMALS, 0, 2, 1, 1, 3};
    CHECK(shortcuts_save(path.u8string().c_str(), &shortcuts, message, sizeof(message)));
    CHECK(shortcuts_load(path.u8string().c_str(), &loaded, message, sizeof(message)));
    CHECK(!loaded.debug_overlay);
    CHECK(!loaded.movie_debug_overlay && loaded.work_debug_overlay);
    CHECK(loaded.show_cameras);
    CHECK(!std::memcmp(&loaded.movie_view, &shortcuts.movie_view, sizeof(MarcusRenderOptions)));
    CHECK(!std::memcmp(&loaded.work_view, &shortcuts.work_view, sizeof(MarcusRenderOptions)));
    constexpr int nativeSizes[][2] = {{272, 153}, {544, 306}, {1088, 612}, {1632, 918}, {2176, 1224}};
    for (int index = 0; index < MARCUS_RESOLUTION_COUNT; ++index)
    {
        const auto *resolution = marcus_render_resolution(index);
        CHECK(resolution && resolution->width <= MM::PreviewMaxDimension &&
              resolution->height <= MM::PreviewMaxDimension && resolution->width * 9 == resolution->height * 16);
        if (index < 5)
            CHECK(resolution->width == nativeSizes[index][0] && resolution->height == nativeSizes[index][1]);
        shortcuts.render_resolution = index;
        shortcuts.work_render_resolution = MARCUS_RESOLUTION_COUNT - 1 - index;
        CHECK(shortcuts_save(path.u8string().c_str(), &shortcuts, message, sizeof(message)));
        shortcuts_defaults(&loaded);
        CHECK(shortcuts_load(path.u8string().c_str(), &loaded, message, sizeof(message)));
        CHECK(loaded.render_resolution == index && loaded.renderer == MARCUS_RENDERER_SDL_GPU);
        CHECK(loaded.work_render_resolution == MARCUS_RESOLUTION_COUNT - 1 - index &&
              loaded.work_renderer == MARCUS_RENDERER_BRENDER_COMPUTE);
    }
    for (int rate = 0; rate < 5; ++rate)
        for (int modifier = 0; modifier < 3; ++modifier)
        {
            shortcuts.playback_rate = rate;
            shortcuts.playback_modifier = modifier;
            CHECK(shortcuts_save(path.u8string().c_str(), &shortcuts, message, sizeof(message)));
            shortcuts_defaults(&loaded);
            CHECK(shortcuts_load(path.u8string().c_str(), &loaded, message, sizeof(message)));
            CHECK(loaded.playback_rate == (rate == 1 ? 0 : rate) && loaded.playback_modifier == modifier);
        }
    const char oldSixFps[] = "marcus-shortcuts 1\nplayback_rate 1\nplayback_modifier 2\n";
    CHECK(SDL_SaveFile(path.u8string().c_str(), oldSixFps, sizeof(oldSixFps) - 1));
    shortcuts_defaults(&loaded);
    CHECK(shortcuts_load(path.u8string().c_str(), &loaded, message, sizeof(message)));
    CHECK(loaded.playback_rate == 0 && loaded.playback_modifier == 2);
    shortcuts.playback_rate = 5;
    CHECK(!shortcuts_save(path.u8string().c_str(), &shortcuts, message, sizeof(message)));
    shortcuts.playback_rate = 0;
    shortcuts.playback_modifier = -1;
    CHECK(!shortcuts_save(path.u8string().c_str(), &shortcuts, message, sizeof(message)));
    shortcuts.playback_modifier = 0;
    shortcuts.render_resolution = -1;
    CHECK(!shortcuts_save(path.u8string().c_str(), &shortcuts, message, sizeof(message)));
    shortcuts.render_resolution = MARCUS_DEFAULT_RESOLUTION;
    shortcuts.work_render_resolution = -1;
    CHECK(!shortcuts_save(path.u8string().c_str(), &shortcuts, message, sizeof(message)));
    for (const char *legacy : {
         "marcus-shortcuts 1\nrenderer brender-compute\nrender_resolution 1920x1440\n",
         "marcus-shortcuts 1\nrender_resolution 1920x1440\nrenderer brender-compute\n"})
    {
        CHECK(SDL_SaveFile(path.u8string().c_str(), legacy, std::strlen(legacy)));
        shortcuts_defaults(&loaded);
        CHECK(shortcuts_load(path.u8string().c_str(), &loaded, message, sizeof(message)));
        CHECK(loaded.renderer == MARCUS_RENDERER_BRENDER_COMPUTE && loaded.work_renderer == loaded.renderer);
        CHECK(!std::strcmp(marcus_render_resolution(loaded.render_resolution)->name, "1920x1080") &&
              loaded.work_render_resolution == loaded.render_resolution);
    }
    const char independent[] = "marcus-shortcuts 1\nwork_renderer sdl-gpu\nwork_render_resolution 320x240\n"
                               "renderer brender-compute\nrender_resolution 1920x1440\n";
    CHECK(SDL_SaveFile(path.u8string().c_str(), independent, sizeof(independent) - 1));
    shortcuts_defaults(&loaded);
    CHECK(shortcuts_load(path.u8string().c_str(), &loaded, message, sizeof(message)));
    CHECK(loaded.renderer == MARCUS_RENDERER_BRENDER_COMPUTE && loaded.work_renderer == MARCUS_RENDERER_SDL_GPU);
    CHECK(!std::strcmp(marcus_render_resolution(loaded.render_resolution)->name, "1920x1080") &&
          !std::strcmp(marcus_render_resolution(loaded.work_render_resolution)->name, "320x180"));
    const char *legacyResolutions[] = {"320x240", "640x480", "960x720", "1024x768", "1600x1200",
                                       "1920x1440", "2560x1920", "2880x2160", "3840x2880", "4096x3072"};
    const char *migratedResolutions[] = {"320x180", "640x360", "960x540", "1024x576", "1600x900",
                                         "1920x1080", "2560x1440", "2880x1620", "3840x2160", "4096x2304"};
    for (int index = 0; index < 10; ++index)
    {
        char legacy[256];
        SDL_snprintf(legacy, sizeof(legacy), "marcus-shortcuts 1\nrender_resolution %s\nwork_render_resolution %s\n",
                     legacyResolutions[index], legacyResolutions[9 - index]);
        CHECK(SDL_SaveFile(path.u8string().c_str(), legacy, std::strlen(legacy)));
        shortcuts_defaults(&loaded);
        CHECK(shortcuts_load(path.u8string().c_str(), &loaded, message, sizeof(message)));
        CHECK(!std::strcmp(marcus_render_resolution(loaded.render_resolution)->name, migratedResolutions[index]) &&
              !std::strcmp(marcus_render_resolution(loaded.work_render_resolution)->name, migratedResolutions[9 - index]));
        CHECK(shortcuts_save(path.u8string().c_str(), &loaded, message, sizeof(message)));
        auto saved = static_cast<char *>(SDL_LoadFile(path.u8string().c_str(), nullptr));
        CHECK(saved && std::strstr(saved, marcus_render_resolution(loaded.render_resolution)->name) &&
              std::strstr(saved, marcus_render_resolution(loaded.work_render_resolution)->name));
        SDL_free(saved);
    }
    const char oldSettings[] = "marcus-shortcuts 1\npause_on_focus_loss 1\n";
    CHECK(SDL_SaveFile(path.u8string().c_str(), oldSettings, sizeof(oldSettings) - 1));
    shortcuts_defaults(&loaded);
    CHECK(shortcuts_load(path.u8string().c_str(), &loaded, message, sizeof(message)));
    CHECK(loaded.renderer == MARCUS_RENDERER_BRENDER && loaded.pause_on_focus_loss);
    CHECK(loaded.show_cameras);
    CHECK(!loaded.playback_rate && !loaded.playback_modifier);
    CHECK(!loaded.debug_overlay);
    CHECK(!loaded.movie_debug_overlay && !loaded.work_debug_overlay);
    CHECK(loaded.render_resolution == MARCUS_DEFAULT_RESOLUTION);
    CHECK(loaded.work_renderer == MARCUS_RENDERER_BRENDER && loaded.work_render_resolution == MARCUS_DEFAULT_RESOLUTION);
    for (const char *invalid :
         {"marcus-shortcuts 1\nshow_cameras 2\n", "marcus-shortcuts 1\nshow_cameras -1\n",
          "marcus-shortcuts 1\nshow_cameras 0\nshow_cameras 1\n", "marcus-shortcuts 1\nshow_cameras 1 extra\n",
          "marcus-shortcuts 1\nplayback_rate -1\n", "marcus-shortcuts 1\nplayback_rate 5\n",
          "marcus-shortcuts 1\nplayback_modifier 3\n", "marcus-shortcuts 1\nplayback_modifier -1\n",
          "marcus-shortcuts 1\nplayback_rate 2 extra\n", "marcus-shortcuts 1\nplayback_modifier\n",
          "marcus-shortcuts 1\nplayback_rate 1\nplayback_rate 2\n",
          "marcus-shortcuts 1\nplayback_modifier 0\nplayback_modifier 1\n",
          "marcus-shortcuts 1\nrenderer unknown\n", "marcus-shortcuts 1\nrenderer sdl-gpu\nrenderer brender\n",
          "marcus-shortcuts 1\ndebug_overlay 2\n", "marcus-shortcuts 1\ndebug_overlay -1\n",
          "marcus-shortcuts 1\ndebug_overlay 1 extra\n", "marcus-shortcuts 1\ndebug_overlay\n",
          "marcus-shortcuts 1\ndebug_overlay 1\ndebug_overlay 0\n",
          "marcus-shortcuts 1\ndebug_overlay 1\nrenderer unknown\n",
          "marcus-shortcuts 1\nmovie_debug_overlay 2\n",
          "marcus-shortcuts 1\nwork_debug_overlay -1\n",
          "marcus-shortcuts 1\nmovie_debug_overlay 1 extra\n",
          "marcus-shortcuts 1\nwork_debug_overlay\n",
          "marcus-shortcuts 1\nmovie_debug_overlay 1\nmovie_debug_overlay 0\n",
          "marcus-shortcuts 1\nwork_debug_overlay 0\nwork_debug_overlay 1\n",
          "marcus-shortcuts 1\nmovie_debug_overlay 1\nwork_debug_overlay 1\nrenderer unknown\n",
          "marcus-shortcuts 1\nrender_resolution 1920x1081\n",
          "marcus-shortcuts 1\nrender_resolution 320x240\nrender_resolution 640x480\n",
          "marcus-shortcuts 1\nrender_resolution 640x480 extra\n",
          "marcus-shortcuts 1\nwork_renderer unknown\n",
          "marcus-shortcuts 1\nwork_renderer sdl-gpu\nwork_renderer brender\n",
          "marcus-shortcuts 1\nwork_render_resolution 1920x1081\n",
          "marcus-shortcuts 1\nwork_render_resolution 320x240\nwork_render_resolution 640x480\n",
          "marcus-shortcuts 1\nwork_render_resolution 640x480 extra\n",
          "marcus-shortcuts 1\nmovie_view 0 0 0 0 1 0\n",
          "marcus-shortcuts 1\nwork_view 0 0 3 0 0 0\n",
          "marcus-shortcuts 1\nwork_view 0 0 0 0 0 4\n",
          "marcus-shortcuts 1\nwork_view 0 0 0 0 0 0 extra\n",
          "marcus-shortcuts 1\nwork_view 0 0 0 0 0 0\nwork_view 0 0 0 0 0 0\n"})
    {
        CHECK(SDL_SaveFile(path.u8string().c_str(), invalid, std::strlen(invalid)));
        CHECK(!shortcuts_load(path.u8string().c_str(), &loaded, message, sizeof(message)));
        CHECK(loaded.renderer == MARCUS_RENDERER_BRENDER && loaded.pause_on_focus_loss);
        CHECK(!loaded.debug_overlay);
        CHECK(!loaded.movie_debug_overlay && !loaded.work_debug_overlay);
        CHECK(loaded.render_resolution == MARCUS_DEFAULT_RESOLUTION);
        CHECK(loaded.work_renderer == MARCUS_RENDERER_BRENDER && loaded.work_render_resolution == MARCUS_DEFAULT_RESOLUTION);
    }

    constexpr int size = 64, stride = 72;
    std::vector<unsigned char> colour(stride * size), depth(stride * size * 2);
    const MMPreviewBuffer buffer{colour.data(), depth.data(), stride, stride * 2};
    const auto reset = [&] {
        std::fill(colour.begin(), colour.end(), 9);
        std::fill(depth.begin(), depth.end(), 255);
        const Uint16 front = 500;
        std::memcpy(depth.data() + (20 * stride + 21) * 2, &front, 2);
    };
    const auto zAt = [&](int x, int y) {
        Uint16 value;
        std::memcpy(&value, depth.data() + (y * stride + x) * 2, 2);
        return value;
    };
    BrRasterTriangle triangle = {};
    triangle.vertices[0] = {10, 10, 10000, 1, 0, 0, 37};
    triangle.vertices[1] = {54, 10, 10000, 1, 0, 0, 37};
    triangle.vertices[2] = {10, 54, 10000, 1, 0, 0, 37};
    int unavailable = 0;
    std::vector<unsigned char> reference;
    for (bool compute : {true, false})
    {
        MarcusGPUError gpuError{};
        const std::unique_ptr<MarcusGPUDevice, decltype(&marcus_gpu_destroy)> renderer(
            marcus_gpu_create(compute, &gpuError), marcus_gpu_destroy);
        if (!renderer)
        {
            std::fprintf(stderr, "%s unavailable: %s\n", compute ? "Compute" : "Graphics", gpuError.message);
            ++unavailable;
            continue;
        }
        reset();
        CHECK(marcus_gpu_begin(renderer.get(), size, size, &gpuError));
        marcus_gpu_triangle(renderer.get(), &triangle);
        CHECK(marcus_gpu_end(renderer.get(), &buffer, &gpuError));
        CHECK(colour[20 * stride + 20] == 37 && zAt(20, 20) == 10000);
        CHECK(colour[20 * stride + 21] == 9 && zAt(21, 20) == 500);
        CHECK(colour[2 * stride + 2] == 9 && zAt(2, 2) == 65535);
        CHECK(colour[64] == 9); // Do not overwrite row padding.
        if (compute)
            reference = colour;
        else if (!reference.empty())
        {
            int differences = 0;
            for (int y = 0; y < size; ++y)
                for (int x = 0; x < size; ++x)
                    if (reference[y * stride + x] != colour[y * stride + x] && differences++ < 8)
                        std::fprintf(stderr, "edge difference at %d,%d: compute %u graphics %u\n", x, y,
                                     reference[y * stride + x], colour[y * stride + x]);
            CHECK(reference == colour);
        }
        // Ordered equal-depth overdraw, zero-key transparency, then opaque zero.
        unsigned char texels[] = {0, 65, 91, 123};
        auto textured = triangle;
        textured.texture = {texels, 2, 2, 2};
        CHECK(marcus_gpu_begin(renderer.get(), size, size, &gpuError));
        marcus_gpu_triangle(renderer.get(), &textured);
        reset();
        CHECK(marcus_gpu_end(renderer.get(), &buffer, &gpuError));
        CHECK(colour[20 * stride + 20] == 9 && zAt(20, 20) == 65535);
        // GPU-only enhancements preserve indexed depth while resolving actual
        // palette colours; interpolation must not blend palette indices.
        unsigned char palette[1024] = {};
        for (unsigned i = 0; i < 256; ++i)
        {
            palette[i*4] = palette[i*4+1] = palette[i*4+2] = static_cast<unsigned char>(i);
            palette[i*4+3] = 255;
        }
        palette[8] = 255; palette[9] = palette[10] = 0; // Index 2 red.
        palette[12] = palette[13] = 0; palette[14] = 255; // Index 3 blue.
        MMPreviewProjection projection{};
        projection.near_clip = 1; projection.far_clip = 100;
        projection.aspect = 1; projection.vertical_fov = 45;
        marcus_gpu_frame(renderer.get(), &projection, palette, 0);
        MarcusRenderOptions options = {};
        unsigned char checker[] = {2, 3, 3, 2};
        auto filtered = triangle;
        filtered.texture = {checker, 2, 2, 2}; filtered.flags = 0x10000;
        filtered.vertices[1].u = 2; filtered.vertices[2].v = 2;
        reset();
        marcus_gpu_configure(renderer.get(), &options);
        CHECK(marcus_gpu_begin(renderer.get(), size, size, &gpuError)); marcus_gpu_triangle(renderer.get(), &filtered);
        CHECK(marcus_gpu_end(renderer.get(), &buffer, &gpuError));
        const auto sample = (20 * size + 20) * 4;
        CHECK(marcus_gpu_rgba(renderer.get())[sample] == 255 && marcus_gpu_rgba(renderer.get())[sample+2] == 0);
        options.texture_filter = 1;
        reset(); marcus_gpu_configure(renderer.get(), &options);
        CHECK(marcus_gpu_begin(renderer.get(), size, size, &gpuError)); marcus_gpu_triangle(renderer.get(), &filtered);
        CHECK(marcus_gpu_end(renderer.get(), &buffer, &gpuError));
        CHECK(marcus_gpu_rgba(renderer.get())[sample] > 0 && marcus_gpu_rgba(renderer.get())[sample+2] > 0 && marcus_gpu_rgba(renderer.get())[sample+1] == 0);
        options = {}; options.display_mode = MARCUS_DISPLAY_WIREFRAME;
        reset(); marcus_gpu_configure(renderer.get(), &options);
        CHECK(marcus_gpu_begin(renderer.get(), size, size, &gpuError)); marcus_gpu_triangle(renderer.get(), &triangle);
        CHECK(marcus_gpu_end(renderer.get(), &buffer, &gpuError));
        CHECK(colour[20 * stride + 20] == 9 && zAt(20,20) == 65535);
        CHECK(marcus_gpu_rgba(renderer.get())[(20 * size + 10)*4+1] > 180);
        options = {}; options.display_mode = MARCUS_DISPLAY_NORMALS;
        reset(); marcus_gpu_configure(renderer.get(), &options);
        CHECK(marcus_gpu_begin(renderer.get(), size, size, &gpuError)); marcus_gpu_triangle(renderer.get(), &triangle);
        CHECK(marcus_gpu_end(renderer.get(), &buffer, &gpuError));
        CHECK(marcus_gpu_rgba(renderer.get())[sample+2] > 250 && marcus_gpu_rgba(renderer.get())[sample] > 120 && marcus_gpu_rgba(renderer.get())[sample] < 135);
        textured.flags = 0x10000 | 0x20;
        CHECK(marcus_gpu_begin(renderer.get(), size, size, &gpuError));
        marcus_gpu_triangle(renderer.get(), &textured);
        CHECK(marcus_gpu_end(renderer.get(), &buffer, &gpuError));
        CHECK(colour[20 * stride + 20] == 0 && zAt(20, 20) == 10000);
        // A pitched map, negative wrapping coordinates, and a shade lookup.
        unsigned char pitched[] = {2, 1, 255, 1, 2, 255};
        unsigned char shades[] = {10, 11, 12, 20, 21, 22};
        textured.texture = {pitched, 2, 2, 3};
        textured.shade = {shades, 3, 2, 3};
        textured.flags = 1;
        for (auto &v : textured.vertices)
        {
            v.u = -2;
            v.v = 0;
            v.intensity = 1;
        }
        reset();
        CHECK(marcus_gpu_begin(renderer.get(), size, size, &gpuError));
        marcus_gpu_triangle(renderer.get(), &textured);
        auto near = triangle;
        for (auto &v : near.vertices)
        {
            v.z = 9000;
            v.intensity = 42;
        }
        marcus_gpu_triangle(renderer.get(), &near);
        marcus_gpu_triangle(renderer.get(), &textured);
        CHECK(marcus_gpu_end(renderer.get(), &buffer, &gpuError));
        CHECK(colour[20 * stride + 20] == 42 && zAt(20, 20) == 9000);
        reset();
        CHECK(marcus_gpu_begin(renderer.get(), size, size, &gpuError));
        marcus_gpu_triangle(renderer.get(), &textured);
        CHECK(marcus_gpu_end(renderer.get(), &buffer, &gpuError));
        CHECK(colour[20 * stride + 20] == 22);
        // Untextured BRender faces reject equal depth; the first face wins.
        reset();
        CHECK(marcus_gpu_begin(renderer.get(), size, size, &gpuError));
        marcus_gpu_triangle(renderer.get(), &triangle);
        auto equal = triangle;
        for (auto &v : equal.vertices)
            v.intensity = 73;
        marcus_gpu_triangle(renderer.get(), &equal);
        CHECK(marcus_gpu_end(renderer.get(), &buffer, &gpuError));
        CHECK(colour[20 * stride + 20] == 37 && zAt(20, 20) == 10000);
        // Analytic perspective UV: at this sample affine U=1.43 (texel 1)
        // while interpolating U/W and 1/W gives U=2.35 (wrapped texel 0).
        textured = triangle;
        textured.texture = {pitched, 2, 2, 3};
        textured.flags = 0x10000 | 0x20;
        textured.vertices[0].w = 4;
        textured.vertices[1].u = 6;
        reset();
        CHECK(marcus_gpu_begin(renderer.get(), size, size, &gpuError));
        marcus_gpu_triangle(renderer.get(), &textured);
        CHECK(marcus_gpu_end(renderer.get(), &buffer, &gpuError));
        CHECK(colour[20 * stride + 20] == 2);
        // A rejected map leaves the input planes intact and the renderer reusable.
        reset();
        CHECK(marcus_gpu_begin(renderer.get(), size, size, &gpuError));
        auto oversized = textured;
        oversized.texture = {pitched, 4097, 4096, 4097};
        marcus_gpu_triangle(renderer.get(), &oversized);
        CHECK(!marcus_gpu_end(renderer.get(), &buffer, &gpuError) && gpuError.code == MARCUS_GPU_GEOMETRY);
        CHECK(!marcus_gpu_rgba(renderer.get()));
        CHECK(colour[20 * stride + 20] == 9 && zAt(20, 20) == 65535);
        // An empty frame must discard the previous frame's geometry.
        reset();
        CHECK(marcus_gpu_begin(renderer.get(), size, size, &gpuError));
        CHECK(marcus_gpu_end(renderer.get(), &buffer, &gpuError));
        CHECK(colour[20 * stride + 20] == 9 && zAt(20, 20) == 65535);
    }
    if (unavailable)
        return unavailable == 2 ? 77 : 1;

    // Optional content integration, without a window or UI input.
    if (argc == 4)
    {
        // Compare BRender's lit actor vertices before rasterization/occlusion.
        // The work camera must keep authored lighting when it leaves the
        // bitmap-backed movie view, in both Fly and Orbit modes.
        {
            struct LightingProbe final : MM::PreviewRasterizer
            {
                std::vector<float> samples;
                bool Begin(unsigned, unsigned, MM::Error &) override
                {
                    samples.clear();
                    samples.reserve(1000000);
                    return true;
                }
                void Triangle(const BrRasterTriangle &triangle) noexcept override
                {
                    if (!(triangle.flags & 1)) return; // BR_MATF_LIGHT; scenery is already shaded.
                    for (const auto &vertex : triangle.vertices)
                        if (samples.size() < samples.capacity()) samples.push_back(vertex.intensity);
                }
                bool End(unsigned char *, int, unsigned char *, int, MM::Error &) override { return true; }
            } probe;
            MM::Preview preview;
            CHECK(preview.Open(argv[1], argv[2], error));
            for (const char *file : {"tmpls.3cn", "bkgds.3cn", "tdfs.3cn", "mtrls.3cn"})
                CHECK(preview.AddContent(2, (std::filesystem::u8path(argv[3]) / file).u8string(), error));
            CHECK(preview.Select({0x5343454e, 0}, error));
            for (bool freeCamera : {true, false})
            {
                CHECK(preview.SetFrame(10, error));
                MM::PreviewView view;
                view.width = 544; view.height = 306;
                view.renderAtOutputResolution = true;
                view.rasterizer = &probe;
                MM::PreviewImage image;
                CHECK(preview.Render(view, image, error));
                CHECK(!probe.samples.empty());
                auto authored = probe.samples;
                std::sort(authored.begin(), authored.end());
                MM::PreviewCamera camera;
                CHECK(preview.MatchSceneCamera(544.f / 306, camera, error));
                view.authoredCamera = false;
                view.freeCamera = freeCamera;
                view.stableOrbit = view.frameSceneCamera = true;
                view.nearClip = .1f;
                view.cameraX = camera.x; view.cameraY = camera.y; view.cameraZ = camera.z;
                view.yaw = camera.yaw; view.pitch = camera.pitch; view.roll = camera.roll;
                view.verticalFov = camera.verticalFov;
                CHECK(preview.Render(view, image, error));
                std::sort(probe.samples.begin(), probe.samples.end());
                CHECK(authored.size() == probe.samples.size());
                for (std::size_t i = 0; i < authored.size(); ++i)
                    CHECK(std::abs(authored[i] - probe.samples[i]) < .1f);
                // Depth fitting must retain the same visible actor triangles
                // and lighting, and expose its clip planes for picking/captions.
                const auto original = probe.samples;
                view.fitSceneDepth = true;
                CHECK(preview.Render(view, image, error));
                CHECK(image.projection.nearClip >= .099f && image.projection.farClip <= 30000);
                CHECK(image.projection.nearClip > .101f || image.projection.farClip < 29999);
                std::sort(probe.samples.begin(), probe.samples.end());
                CHECK(original.size() == probe.samples.size());
                for (std::size_t i = 0; i < original.size(); ++i)
                    CHECK(std::abs(original[i] - probe.samples[i]) < .1f);
            }
        }
        unsigned sourceWidth = 0, sourceHeight = 0;
        {
            // Inspect the actual raster size and seeded background/depth,
            // independently of the size of the returned RGBA image.
            struct ResolutionProbe final : MM::PreviewRasterizer
            {
                unsigned width = 0, height = 0;
                bool Begin(unsigned w, unsigned h, MM::Error &) override
                {
                    width = w; height = h;
                    return true;
                }
                void Triangle(const BrRasterTriangle &) noexcept override {}
                bool End(unsigned char *, int, unsigned char *, int, MM::Error &) override { return true; }
            } probe;
            MM::Preview preview;
            const auto backgrounds = std::filesystem::u8path(argv[3]) / "bkgds.3cn";
            CHECK(preview.Open(backgrounds.u8string(), argv[2], error));
            CHECK(preview.Select({0x424b4744, 0}, error));
            MM::PreviewView view;
            view.includeDepth = true;
            view.rasterizer = &probe;
            MM::PreviewImage native, high;
            CHECK(preview.Render(view, native, error));
            sourceWidth = probe.width; sourceHeight = probe.height;
            for (unsigned padding : {0u, 24u})
            {
                view.width = sourceWidth * 2;
                view.height = sourceHeight * 2 + padding;
                view.renderAtOutputResolution = false;
                CHECK(preview.Render(view, native, error));
                CHECK(probe.width == sourceWidth && probe.height == sourceHeight);
                view.renderAtOutputResolution = true;
                CHECK(preview.Render(view, high, error));
                CHECK(probe.width == sourceWidth * 2 && probe.height == sourceHeight * 2);
                CHECK(high.rgba == native.rgba && high.depth == native.depth);
            }
        }
        player = marcus_create();
        CHECK(marcus_open(player, argv[1], argv[2], argv[3]));
        MarcusImage image = {};
        MarcusInfo before = {}, after = {};
        CHECK(marcus_seek(player, 10) && marcus_info(player, &before));
        CHECK(marcus_render(player, sourceWidth, sourceHeight, 1, 0, 0, 1, &image));
        const std::vector<unsigned char> native(image.rgba, image.rgba + image.pitch * image.height);
        CHECK(marcus_render(player, sourceWidth * 2, sourceHeight * 2, 1, 0, 0, 1, &image));
        unsigned detailed = 0;
        for (unsigned y = 0; y < sourceHeight * 2; ++y)
            for (unsigned x = 0; x < sourceWidth * 2; ++x)
                detailed += std::memcmp(image.rgba + y * image.pitch + x * 4,
                                        native.data() + ((y / 2) * sourceWidth + x / 2) * 4, 4) != 0;
        CHECK(detailed > 0); // Actors must be rerasterized, not enlarged with the background.
        CHECK(marcus_render(player, 320, 240, 1, 0, 0, 1, &image));
        const std::vector<unsigned char> cpu(image.rgba, image.rgba + image.pitch * image.height);
        if (!marcus_asm_renderer_unavailable())
        {
            CHECK(marcus_set_renderer(player, MARCUS_RENDERER_BRENDER_ASM));
            CHECK(marcus_render(player, 320, 240, 1, 0, 0, 1, &image));
            CHECK(image.width==320 && image.height==240 && image.rgba);
            const std::vector<unsigned char> assembly(image.rgba, image.rgba+image.pitch*image.height);
            CHECK(marcus_render(player, 320, 240, 1, 0, 0, 1, &image));
            CHECK(!std::memcmp(assembly.data(), image.rgba, assembly.size()));
            CHECK(marcus_render(player, 320, 240, 0, 15, 10, 1, &image));
            CHECK(image.projection.valid);
            CHECK(marcus_info(player, &after) && before.scene==after.scene && before.frame==after.frame);
            CHECK(marcus_set_renderer(player, MARCUS_RENDERER_BRENDER));
            CHECK(marcus_render(player, 320, 240, 1, 0, 0, 1, &image));
            CHECK(!std::memcmp(cpu.data(), image.rgba, cpu.size()));
        }
        for (int backend : {MARCUS_RENDERER_BRENDER_COMPUTE, MARCUS_RENDERER_SDL_GPU, MARCUS_RENDERER_BRENDER})
        {
            CHECK(marcus_set_renderer(player, backend));
            MarcusRenderOptions settings = {};
            for (int mode = 0; mode < (backend == MARCUS_RENDERER_BRENDER ? MARCUS_DISPLAY_DEPTH : MARCUS_DISPLAY_COUNT); ++mode)
            {
                settings.display_mode = mode;
                CHECK(marcus_set_render_options(player, &settings));
                CHECK(marcus_render(player, 320, 180, 1, 0, 0, 1, &image));
                CHECK(image.rgba && image.width == 320 && image.height == 180);
                CHECK(marcus_render(player, 320, 180, 0, 25, 10, 1, &image));
                CHECK(image.rgba);
            }
            settings = {};
            if (backend != MARCUS_RENDERER_BRENDER)
            {
                settings.texture_filter = settings.wire_overlay = 1;
                CHECK(marcus_set_render_options(player, &settings));
                CHECK(marcus_render(player, 320, 180, 1, 0, 0, 1, &image));
                const std::vector<unsigned char> aliased(image.rgba, image.rgba + image.pitch * image.height);
                for (int aa : {1, 2})
                {
                    settings.antialias = aa;
                    CHECK(marcus_set_render_options(player, &settings));
                    CHECK(marcus_render(player, 320, 180, 1, 0, 0, 1, &image));
                    CHECK(image.width == 320 && image.height == 180 && image.pitch == 1280);
                    CHECK(std::memcmp(aliased.data(), image.rgba, aliased.size()));
                }
                CHECK(!marcus_render(player, 4096, 2304, 1, 0, 0, 1, &image));
            }
            settings = {};
            MarcusCamera matched;
            CHECK(marcus_match_camera(player, 320, 180, &matched));
            for (int axis : {1, 2, 3})
            {
                settings.orthographic = 1; settings.axis_view = axis;
                CHECK(marcus_set_render_options(player, &settings));
                CHECK(marcus_render(player, 320, 180, 0, 25, 10, 1, &image));
                CHECK(image.projection.orthographic && image.projection.ortho_height > 0);
                CHECK(std::abs(image.camera.pitch - (axis == 3 ? 90.f : 0.f)) < .01f);
                int picked = -1;
                CHECK(marcus_pick(player, &image, 160, 90, &picked));
                bool hit = false;
                for (int object = 0; object < 4 && !hit; ++object)
                {
                    MarcusBounds bounds;
                    CHECK(marcus_object_bounds(player, object, &bounds));
                    if (!bounds.valid) continue;
                    float center[3] = {};
                    for (unsigned corner = 0; corner < 8; ++corner)
                        for (unsigned component = 0; component < 3; ++component)
                            center[component] += bounds.corners[corner*3+component] / 8;
                    float x = 0, y = 0;
                    for (unsigned component = 0; component < 3; ++component)
                    {
                        const auto delta = center[component] - image.projection.transform[9+component];
                        x += delta * image.projection.transform[component];
                        y += delta * image.projection.transform[3+component];
                    }
                    const int px = int((.5f + x / (image.projection.ortho_height * image.projection.aspect)) * image.width);
                    const int py = int((.5f - y / image.projection.ortho_height) * image.height);
                    for (int dy = -2; dy <= 2 && !hit; ++dy)
                        for (int dx = -2; dx <= 2 && !hit; ++dx)
                            if (px+dx >= 0 && px+dx < image.width && py+dy >= 0 && py+dy < image.height)
                            {
                                CHECK(marcus_pick(player, &image, px+dx, py+dy, &picked));
                                hit = picked >= 0;
                            }
                }
                CHECK(hit);
            }
            settings = {};
            CHECK(marcus_set_render_options(player, &settings));
            CHECK(marcus_render(player, 320, 240, 1, 0, 0, 1, &image));
            if (backend == MARCUS_RENDERER_BRENDER) CHECK(!std::memcmp(cpu.data(), image.rgba, cpu.size()));
            CHECK(marcus_get_renderer(player) == backend && marcus_info(player, &after));
            CHECK(before.scene == after.scene && before.frame == after.frame && before.camera == after.camera);
            CHECK(!marcus_set_renderer(player, -1) && marcus_get_renderer(player) == backend);
            for (int index = 0; index < MARCUS_RESOLUTION_COUNT; ++index)
            {
                const auto *resolution = marcus_render_resolution(index);
                for (int authored : {1, 0})
                {
                    CHECK(marcus_render(player, resolution->width, resolution->height, authored, -18, 12, 1, &image));
                    CHECK(image.width == resolution->width && image.height == resolution->height);
                    MarcusCamera camera = image.camera;
                    CHECK(marcus_render_fly(player, resolution->width, resolution->height, &camera, &image));
                    CHECK(image.width == resolution->width && image.height == resolution->height);
                    CHECK(marcus_match_camera(player, resolution->width, resolution->height, &camera));
                }
            }
            // The shared limit must also work for a square render, picking and
            // camera matching, while larger requests fail before allocation.
            const int maximum = MM::PreviewMaxDimension;
            CHECK(marcus_render(player, maximum, maximum, 0, -18, 12, 1, &image));
            CHECK(image.width == maximum && image.height == maximum);
            int picked = -1;
            CHECK(marcus_pick(player, &image, maximum / 2, maximum / 2, &picked));
            MarcusCamera camera;
            CHECK(marcus_match_camera(player, maximum, maximum, &camera));
            CHECK(!marcus_match_camera(player, maximum + 1, maximum, &camera));
            CHECK(!marcus_render(player, maximum + 1, maximum, 0, 0, 0, 1, &image) && !image.rgba);
            CHECK(!marcus_render(player, maximum, maximum + 1, 1, 0, 0, 1, &image) && !image.rgba);
        }
        CHECK(marcus_render(player, 320, 240, 1, 0, 0, 1, &image));
        CHECK(!std::memcmp(cpu.data(), image.rgba, cpu.size()));
        // Two camera profiles alternate backends/sizes without recreating GPU
        // devices. Even an unavailable driver hint cannot break cached devices.
        SDL_SetHintWithPriority(SDL_HINT_GPU_DRIVER, "marcus-unavailable-driver", SDL_HINT_OVERRIDE);
        for (int repeat = 0; repeat < 3; ++repeat)
            for (int backend : {MARCUS_RENDERER_BRENDER_COMPUTE, MARCUS_RENDERER_SDL_GPU})
            {
                CHECK(marcus_set_renderer(player, backend));
                CHECK(marcus_render(player, 640, 480, 1, 0, 0, 1, &image)); // Matched work camera.
                CHECK(image.width == 640 && image.height == 480);
                MarcusCamera camera = image.camera;
                CHECK(marcus_render_fly(player, 640, 480, &camera, &image));
                CHECK(image.width == 640 && image.height == 480);
                CHECK(marcus_set_renderer(player, MARCUS_RENDERER_BRENDER));
                CHECK(marcus_render(player, 320, 240, 1, 0, 0, 1, &image)); // Movie camera.
                CHECK(!std::memcmp(cpu.data(), image.rgba, cpu.size()));
                CHECK(marcus_info(player, &after) && before.scene == after.scene && before.frame == after.frame &&
                      before.camera == after.camera);
            }
        marcus_destroy(player);
        // A new device's initialization failure retains the live renderer/movie.
        player = marcus_create();
        CHECK(marcus_open(player, argv[1], argv[2], argv[3]) && marcus_seek(player, 10));
        CHECK(!marcus_set_renderer(player, MARCUS_RENDERER_SDL_GPU));
        SDL_ResetHint(SDL_HINT_GPU_DRIVER);
        CHECK(marcus_get_renderer(player) == MARCUS_RENDERER_BRENDER);
        CHECK(marcus_render(player, 320, 240, 1, 0, 0, 1, &image));
        CHECK(!std::memcmp(cpu.data(), image.rgba, cpu.size()));
        marcus_destroy(player);
    }
    std::puts("Renderer checks passed (compute and graphics).");
    return 0;
}
