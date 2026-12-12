#include "asset_preview.h"
#include "browser_poster.h"
#include "movie_input.h"
#include "preview_input.h"
#include "scene_preview.h"
#include "timing_analysis.h"
#include "timing_snapshot.h"
#include "mm/file_diagnostics.h"
#include "mm/native_path.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

enum PreviewMode
{
    PREVIEW_INVALID, PREVIEW_POSTER, PREVIEW_DURATION, PREVIEW_TIMING, PREVIEW_TIMING_SNAPSHOT,
    PREVIEW_FRAMES, PREVIEW_CAMERAS, PREVIEW_SCENE_FRAMES, PREVIEW_SCENE_CAMERAS, PREVIEW_BACKGROUND,
    PREVIEW_PROP, PREVIEW_MODELS, PREVIEW_TEXT, PREVIEW_TEXT_LIVE
};

static int select_mode(int argc, char **argv)
{
    static const struct { const char *name; unsigned counts; int mode; } modes[] = {
        {"--duration", (1U << 5) | (1U << 6), PREVIEW_DURATION},
        {"--timing", (1U << 6) | (1U << 8) | (1U << 9) | (1U << 10), PREVIEW_TIMING},
        {"--timing-snapshot", 1U << 9, PREVIEW_TIMING_SNAPSHOT},
        {"--frames", (1U << 6) | (1U << 7) | (1U << 8), PREVIEW_FRAMES},
        {"--cameras", (1U << 6) | (1U << 7) | (1U << 8), PREVIEW_CAMERAS},
        {"--scene-frames", 1U << 8, PREVIEW_SCENE_FRAMES},
        {"--scene-cameras", 1U << 8, PREVIEW_SCENE_CAMERAS},
        {"--background", 1U << 5, PREVIEW_BACKGROUND},
        {"--prop", 1U << 5, PREVIEW_PROP},
        {"--models", 1U << 8, PREVIEW_MODELS},
        {"--text", 1U << 5, PREVIEW_TEXT},
        {"--text-live", 1U << 4, PREVIEW_TEXT_LIVE}
    };
    size_t i;
    if (argc == 3)
        return PREVIEW_POSTER;
    if (argc < 4 || argc > 10)
        return PREVIEW_INVALID;
    for (i = 0; i < sizeof(modes) / sizeof(*modes); ++i)
        if ((modes[i].counts & (1U << argc)) && !strcmp(argv[3], modes[i].name))
            return modes[i].mode;
    return PREVIEW_INVALID;
}

static int write_response(const MarcusPreviewPacket *packet)
{
    return marcus_preview_wire_write_file(packet, 0, stdout) ? 0 : 1;
}

static int write_error(const char *message, int framed)
{
    MarcusPreviewPacket packet;
    marcus_preview_packet_error(&packet, message);
    return !marcus_preview_wire_write_file(&packet, framed, stdout) || framed;
}

static const char *parse_int(const char *text, int *value, char **end)
{
    long parsed;
    errno = 0;
    parsed = strtol(text, end, 10);
    if (*end == text)
        return "invalid stoi argument";
    if (errno == ERANGE || parsed < INT_MIN || parsed > INT_MAX)
        return "stoi argument out of range";
    *value = (int)parsed;
    return NULL;
}

static const char *parse_chunk(const char *text, unsigned long *value, char **end)
{
    errno = 0;
    *value = strtoul(text, end, 10);
    if (*end == text)
        return "invalid stoul argument";
    return errno == ERANGE ? "stoul argument out of range" : NULL;
}

static int open_player(MarcusPlayer *player, char **argv, const char *fonts, const char *origin, char *error, size_t capacity)
{
    MarcusMovieInput *input = marcus_input_create();
    MarcusFileLease *file = NULL, *configured = NULL;
    const char *message = NULL;
    int ok;
    if (input && marcus_input_open(input, argv[1]))
    {
        file = marcus_input_materialize(input, 0, NULL, NULL);
        if (file)
            configured = marcus_input_bind_context(input, file, origin, fonts);
    }
    if (!input)
        message = mm_diagnostic_memory_error();
    else if (!configured)
        message = marcus_input_error(input);
    else if (!marcus_open_movie_file(player, configured, argv[2], argv[4]))
        message = marcus_error(player);
    ok = message == NULL;
    if (!ok)
        SDL_strlcpy(error, message, capacity);
    marcus_file_lease_release(configured);
    marcus_file_lease_release(file);
    marcus_input_destroy(input);
    return ok;
}

static int select_frame_scene(void *player, int scene) { return marcus_select_scene(player, scene); }
static int seek_frame(void *player, long frame) { return marcus_seek(player, frame); }
static const char *frame_error(void *player) { return marcus_error(player); }

static int render_frame(void *player, int cameras, int camera, MarcusImage *image)
{
    if (cameras)
        return camera >= 0 && marcus_camera_thumbnail(player, camera, image);
    return marcus_render(player, 160, 120, 1, 0, 0, 1, image);
}

static int run_frames(char **argv, const char *fonts, const char *argument, int mode)
{
    const int cameras = mode == PREVIEW_CAMERAS || mode == PREVIEW_SCENE_CAMERAS;
    MarcusPreviewInput input = {0};
    MarcusPreviewFrameServices services;
    MarcusPlayer *player;
    char *end, error[1024];
    int scene, result;
    const char *message = parse_int(argv[5], &scene, &end);
    if (message)
        return write_error(message, 1);
    if (*end || scene < 0)
        return write_error("Invalid frame thumbnail scene.", 1);
    input.stream = stdin;
    if (mode == PREVIEW_SCENE_FRAMES || mode == PREVIEW_SCENE_CAMERAS)
        return marcus_scene_preview_run(stdout, argv[1], argv[2], fonts, argument, scene, cameras,
                                        &input, marcus_preview_read_position);
    player = marcus_create();
    if (!player)
        return write_error("Cannot initialize frame thumbnails.", 1);
    marcus_set_muted(player, 1);
    if (open_player(player, argv, fonts, argument, error, sizeof(error)))
    {
        services.context = player;
        services.select = select_frame_scene;
        services.seek = seek_frame;
        services.render = render_frame;
        services.error = frame_error;
        result = marcus_preview_run_frames(stdout, scene, cameras, &input, marcus_preview_read_position, &services);
    }
    else
        result = write_error(error, 1);
    marcus_destroy(player);
    return result;
}

typedef struct AssetCommands
{
    MarcusAssetPreview *renderer;
    MarcusPreviewInput input;
} AssetCommands;

static const char *asset_error(void *context)
{
    const AssetCommands *commands = context;
    return commands->renderer ? marcus_asset_preview_error(commands->renderer) : "Cannot initialize the preview renderer.";
}

static int read_model(void *context, MMU32 *chunk, int *fits)
{
    AssetCommands *commands = context;
    return marcus_preview_read_model(&commands->input, chunk, fits);
}

static int render_model(void *context, MMU32 chunk, const MarcusThumbnailView *view, MarcusPreviewPacket *packet)
{
    AssetCommands *commands = context;
    return marcus_asset_preview_model(commands->renderer, chunk, view, packet);
}

static int read_text(void *context, MarcusPreviewTextRequest *request)
{
    AssetCommands *commands = context;
    return marcus_preview_read_text(&commands->input, request);
}

static int load_text(void *context, const char *path)
{
    AssetCommands *commands = context;
    return marcus_asset_preview_open(commands->renderer, path, 1);
}

static int render_text(void *context, const MarcusThumbnailView *view, MarcusPreviewPacket *packet)
{
    AssetCommands *commands = context;
    return marcus_asset_preview_render(commands->renderer, view, packet);
}

static int run_asset_stream(char **argv, int text)
{
    AssetCommands commands = {0};
    int result;
    commands.renderer = marcus_asset_preview_create(argv[2]);
    commands.input.stream = stdin;
    if (!commands.renderer || !marcus_asset_preview_open(commands.renderer, argv[1], text))
        result = write_error(asset_error(&commands), 1);
    else if (text)
    {
        MarcusPreviewTextServices services;
        services.context = &commands;
        services.read = read_text;
        services.load = load_text;
        services.render = render_text;
        services.error = asset_error;
        result = marcus_preview_run_text(stdout, &services);
        if (commands.input.memory)
            result = write_error(mm_diagnostic_memory_error(), 1);
    }
    else
    {
        MarcusPreviewModelServices services;
        services.context = &commands;
        services.read = read_model;
        services.render = render_model;
        services.error = asset_error;
        result = marcus_preview_run_models(stdout, &services);
    }
    marcus_preview_input_dispose(&commands.input);
    marcus_asset_preview_destroy(commands.renderer);
    return result;
}

static int asset_thumbnail(const char *archive, const char *resources, MMU32 chunk, const MarcusThumbnailView *view, int text)
{
    MarcusPreviewPacket packet = {0};
    MarcusAssetPreview *renderer = marcus_asset_preview_create(resources);
    int result;
    if (!renderer)
        return write_error("Cannot initialize the preview renderer.", 0);
    if (!marcus_asset_preview_open(renderer, archive, text) ||
        !(text ? marcus_asset_preview_render(renderer, view, &packet) :
          marcus_asset_preview_model(renderer, chunk, view, &packet)))
        result = write_error(marcus_asset_preview_error(renderer), 0);
    else
        result = write_response(&packet);
    marcus_asset_preview_destroy(renderer);
    return result;
}

static int text_thumbnail(char **argv)
{
    MarcusThumbnailView view = {0, 0, 1, 480, 360};
    MarcusPreviewInput input = {0};
    int ok, memory;
    input.text = argv[4];
    ok = marcus_preview_read_view(&input, &view);
    memory = input.memory;
    marcus_preview_input_dispose(&input);
    if (!ok)
        return write_error(memory ? mm_diagnostic_memory_error() : "Cannot preview this text.", 0);
    return asset_thumbnail(argv[1], argv[2], 0, &view, 1);
}

static int prop_thumbnail(char **argv)
{
    static const MarcusThumbnailView view = {25, -10, 1, 480, 270};
    unsigned long chunk;
    char *end, *archive;
    int result;
    const char *message = parse_chunk(argv[1], &chunk, &end);
    if (message)
        return write_error(message, 0);
    if (*end || chunk > 0xffffffffUL)
        return write_error("Cannot preview the selected object.", 0);
    archive = mm_native_child_path_utf8(argv[4], "tmpls.3cn");
    if (!archive)
        return write_error(mm_diagnostic_memory_error(), 0);
    result = asset_thumbnail(archive, argv[2], (MMU32)chunk, &view, 0);
    free(archive);
    return result;
}

static int background_thumbnail(char **argv)
{
    MarcusPreviewPacket packet = {0};
    MarcusImage image = {0};
    MarcusPlayer *player;
    unsigned long chunk;
    char *end;
    int result;
    const char *message = parse_chunk(argv[1], &chunk, &end);
    if (message)
        return write_error(message, 0);
    player = marcus_create();
    if (!player || *end || !marcus_add_scene(player, chunk, argv[2], argv[4]) ||
        !marcus_render(player, 480, 270, 1, 0, 0, 1, &image))
        result = write_error(marcus_error(player), 0);
    else
    {
        packet.width = (MMU32)image.width;
        packet.height = (MMU32)image.height;
        packet.pitch = (size_t)image.pitch;
        packet.rgba.size = (size_t)image.width * image.height * 4;
        packet.rgba.data = image.rgba;
        result = write_response(&packet);
    }
    marcus_destroy(player);
    return result;
}

static int write_duration(const MarcusMovieTime *timing, Uint64 started)
{
    const Uint64 frequency = SDL_GetPerformanceFrequency();
    const double elapsed = frequency ? (double)(SDL_GetPerformanceCounter() - started) / frequency : 0.0;
    const double rounded = floor(timing->duration_seconds + 0.5);
    Sint64 seconds;
    char clock[64], detail[192];
    MarcusPreviewPacket packet = {0};
    if (!(rounded >= 0.0 && rounded < 9223372036854775808.0))
        return write_error("Invalid movie duration.", 0);
    seconds = (Sint64)rounded;
    if (seconds >= 3600)
        SDL_snprintf(clock, sizeof(clock), "%" SDL_PRIs64 ":%02d:%02d", seconds / 3600,
                     (int)(seconds / 60 % 60), (int)(seconds % 60));
    else
        SDL_snprintf(clock, sizeof(clock), "%d:%02d", (int)(seconds / 60), (int)(seconds % 60));
    SDL_snprintf(detail, sizeof(detail), "Calculated %s\nAnalysis %.1fs; click waits excluded", clock, elapsed);
    packet.details.data = detail;
    packet.details.size = strlen(detail);
    return write_response(&packet);
}

static int run_timing(int argc, char **argv, int timeline)
{
    const Uint64 started = SDL_GetPerformanceCounter();
    const char *fonts = timeline ? (argc >= 9 ? argv[8] : NULL) : (argc == 6 ? argv[5] : NULL);
    const char *origin = timeline && argc == 10 ? argv[9] : NULL;
    MarcusPlayer *player = marcus_create();
    MarcusMovieTime timing = {0};
    char error[1024];
    int result = 1;
    if (!player)
        return timeline ? 1 : write_error("Cannot initialize duration analysis.", 0);
    marcus_set_muted(player, 1);
    if (timeline && argc >= 8)
    {
        char *rate_end, *modifier_end;
        int rate, modifier;
        if (parse_int(argv[6], &rate, &rate_end) || parse_int(argv[7], &modifier, &modifier_end))
            goto done;
        if (*rate_end || *modifier_end || !marcus_set_playback_rate(player, rate, modifier))
        {
            result = 2;
            goto done;
        }
    }
    if (!open_player(player, argv, fonts, origin, error, sizeof(error)))
    {
        if (!timeline)
            result = write_error(error, 0);
    }
    else if (!marcus_movie_time(player, &timing))
    {
        if (!timeline)
            result = write_error(marcus_error(player), 0);
    }
    else if (timeline)
        result = marcus_movie_timing_write(player, argv[5]) ? 0 : 1;
    else
        result = write_duration(&timing, started);
done:
    marcus_destroy(player);
    return result;
}

typedef struct PosterImage
{
    MarcusPreviewPacket *packet;
    unsigned char *pixels;
} PosterImage;

static unsigned char *allocate_poster(void *context, MMU32 width, MMU32 height)
{
    PosterImage *image = context;
    MarcusPreviewPacket *packet = image->packet;
    size_t pitch, size;
    if (!width || !height || width > 1024 || height > 1024)
        return NULL;
    pitch = (size_t)width * 4;
    size = pitch * height;
    image->pixels = malloc(size);
    if (image->pixels)
    {
        packet->width = width;
        packet->height = height;
        packet->pitch = pitch;
        packet->rgba.data = image->pixels;
        packet->rgba.size = size;
    }
    return image->pixels;
}

static int run_poster(char **argv)
{
    MarcusPreviewPacket packet = {0};
    MarcusBrowserPoster poster;
    PosterImage image;
    int result;
    image.packet = &packet;
    image.pixels = NULL;
    marcus_browser_poster(argv[1], argv[2], &poster, &image, allocate_poster);
    packet.title.data = poster.title;
    packet.title.size = strlen(poster.title);
    packet.details.data = poster.details;
    packet.details.size = strlen(poster.details);
    if (poster.error)
    {
        packet.error.data = poster.error;
        packet.error.size = strlen(poster.error);
    }
    result = write_response(&packet);
    free(image.pixels);
    return result;
}

int main(int argc, char **argv)
{
    const int mode = select_mode(argc, argv);
    const int frames = mode == PREVIEW_FRAMES || mode == PREVIEW_CAMERAS ||
        mode == PREVIEW_SCENE_FRAMES || mode == PREVIEW_SCENE_CAMERAS;
    if (mode == PREVIEW_INVALID)
        return 2;
    if (mode == PREVIEW_TIMING_SNAPSHOT)
        return marcus_timing_snapshot_write(argv[1], argv[2], argv[4], argv[5], argv[6], argv[7], argv[8]) ? 0 : 1;
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
    if (frames || mode == PREVIEW_MODELS || mode == PREVIEW_TEXT_LIVE)
        _setmode(_fileno(stdin), _O_BINARY);
#endif
    if (frames)
        return run_frames(argv, argc >= 7 ? argv[6] : NULL, argc == 8 ? argv[7] : NULL, mode);
    switch (mode)
    {
    case PREVIEW_MODELS: return run_asset_stream(argv, 0);
    case PREVIEW_TEXT_LIVE: return run_asset_stream(argv, 1);
    case PREVIEW_TEXT: return text_thumbnail(argv);
    case PREVIEW_PROP: return prop_thumbnail(argv);
    case PREVIEW_BACKGROUND: return background_thumbnail(argv);
    case PREVIEW_DURATION:
    case PREVIEW_TIMING: return run_timing(argc, argv, mode == PREVIEW_TIMING);
    default: return run_poster(argv);
    }
}
