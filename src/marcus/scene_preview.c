#include "scene_preview.h"
#include "movie_fonts.h"
#include "timing_request.h"
#include "mm/background_resource.h"
#include "mm/preview_frame.h"
#include "mm/preview_session.h"
#include <SDL3/SDL_stdinc.h>
#include <stdlib.h>

struct MarcusScenePreview
{
    MMPreviewSession *session;
    MarcusMovieFonts *fonts;
    MarcusTimingSceneSnapshot snapshot;
    int selected, loaded;
    char error[MARCUS_PREVIEW_MAX_TEXT + 2];
};

static int fail(MarcusScenePreview *preview, const char *message)
{
    SDL_strlcpy(preview->error, message, sizeof(preview->error));
    return 0;
}

static int admission_failure(MarcusScenePreview *preview)
{
    const MMPreviewSession *session = preview->session;
    const MMTag *tag = &session->missing_resource;
    if (!session->has_missing_resource)
        return fail(preview, "Cannot load the requested preview scene.");
    SDL_snprintf(preview->error, sizeof(preview->error),
                 "Missing source %ld: %c%c%c%c / %08lx. Add the content archive for this source.",
                 (long)tag->sid, (int)(tag->type >> 24) & 255, (int)(tag->type >> 16) & 255,
                 (int)(tag->type >> 8) & 255, (int)tag->type & 255, (unsigned long)tag->number);
    return 0;
}

MarcusScenePreview *marcus_scene_preview_open(const char *movie, const char *resources, const char *fonts,
                                              const char **failure)
{
    MarcusScenePreview *preview = calloc(1, sizeof(*preview));
    MMCaptionFonts services;
    if (!preview)
    {
        *failure = "Cannot initialize frame thumbnails.";
        return NULL;
    }
    preview->selected = -1;
    if (mm_preview_frame_file_open(movie, resources, &preview->session) != MM_PREVIEW_SESSION_OK)
        *failure = "Cannot open the movie or common Preview resources.";
    else
    {
        preview->fonts = marcus_movie_fonts_open(fonts, &services);
        if (preview->fonts && mm_preview_frame_caption_fonts(preview->session, &services))
            return preview;
        *failure = "Cannot load the movie's preview fonts.";
    }
    marcus_scene_preview_close(preview);
    return NULL;
}

void marcus_scene_preview_close(MarcusScenePreview *preview)
{
    if (preview)
    {
        mm_preview_frame_file_close(preview->session);
        marcus_movie_fonts_close(preview->fonts);
        marcus_timing_request_dispose(&preview->snapshot);
        free(preview);
    }
}

static int mount_source(void *context, MMI32 source, const char *path)
{
    MarcusScenePreview *preview = context;
    if (mm_preview_frame_file_mount(preview->session, source, path) == MM_PREVIEW_SESSION_OK)
        return 1;
    SDL_snprintf(preview->error, sizeof(preview->error), "Cannot mount preview source %ld.", (long)source);
    return 0;
}

static const MMMovieSessionScene *scene_at(const MarcusTimingSceneSnapshot *snapshot, int index)
{
    return index >= 0 && (MMU32)index < snapshot->order.count ?
           &mm_movie_scene_order_data(&snapshot->order)[index].scene : NULL;
}

static int select_scene(MarcusScenePreview *preview, int index, int keep_framing)
{
    const MarcusTimingSceneSnapshot *snapshot = &preview->snapshot;
    MMPreviewSession *session = preview->session;
    const MMMovieSessionScene *scene = scene_at(snapshot, index);
    MMMovieSceneJournal journal;
    const MMPreviewLiveScene *override;
    MMTag background;
    if (!preview->loaded || !scene)
        return fail(preview, "The render scene is outside the snapshot.");

    journal = session->scene_edits.journal;
    journal.order = snapshot->order;
    journal.ranges = snapshot->ranges;
    journal.cameras = snapshot->cameras;
    journal.poses = snapshot->poses;
    journal.texts = snapshot->texts;
    journal.added_scenes = snapshot->added;
    journal.members = snapshot->members;
    override = mm_movie_scene_definitions_find(&snapshot->backgrounds, scene->number);
    if (override)
    {
        background.sid = override->source;
        background.cache = NULL;
        background.type = MM_BACKGROUND;
        background.number = override->background;
    }
    preview->selected = -1;
    if (mm_preview_frame_admit_scene(session, scene->number, keep_framing, &journal, override ? &background : NULL,
                                     NULL, NULL) != MM_PREVIEW_ADMIT_OK)
        return admission_failure(preview);
    mm_preview_session_select_playback_view(session, 0);
    preview->selected = index;
    return 1;
}

int marcus_scene_preview_apply(MarcusScenePreview *preview, const char *request, int index)
{
    MarcusTimingSceneSnapshot snapshot = {0};
    const MMMovieSessionScene *before, *after;
    MMPreviewSession *session = preview->session;
    int keep_framing;
    preview->error[0] = 0;
    if (!marcus_preview_scene_request_read(request, &snapshot, preview, mount_source))
    {
        if (!preview->error[0]) fail(preview, "Cannot read the scene snapshot for rendering.");
        return 0;
    }
    before = scene_at(&preview->snapshot, preview->selected);
    after = scene_at(&snapshot, index);
    if (index >= 0 && !after)
    {
        fail(preview, "The render scene is outside the snapshot.");
        goto done;
    }
    keep_framing = before && after && before->number == after->number;
    preview->loaded = 0;
    preview->selected = -1;
    if (mm_preview_session_timing_actors(session, &snapshot.members, &snapshot.tracks) <= 0 ||
        mm_preview_session_scene_sounds(session, &snapshot.sounds) <= 0 ||
        mm_preview_session_scene_captions(session, &snapshot.captions) <= 0)
    {
        fail(preview, "Cannot apply the preview's actor, sound or caption edits.");
        goto done;
    }
    marcus_timing_request_dispose(&preview->snapshot);
    preview->snapshot = snapshot;
    preview->loaded = 1;
    return index < 0 || select_scene(preview, index, keep_framing);
done:
    marcus_timing_request_dispose(&snapshot);
    return 0;
}

int marcus_scene_preview_select(MarcusScenePreview *preview, int scene)
{
    preview->error[0] = 0;
    return select_scene(preview, scene, 0);
}

int marcus_scene_preview_seek(MarcusScenePreview *preview, long frame)
{
    preview->error[0] = 0;
    if (preview->selected < 0 || frame < (-2147483647L - 1) || frame > 2147483647L ||
        mm_preview_frame_evaluate(preview->session, (MMI32)frame) != MM_PREVIEW_LIVE_OK)
        return fail(preview, "Invalid preview frame.");
    mm_preview_session_seek_playback(preview->session);
    return 1;
}

const char *marcus_scene_preview_error(const MarcusScenePreview *preview) { return preview->error; }
MMPreviewSession *marcus_scene_preview_session(MarcusScenePreview *preview) { return preview->session; }
int marcus_scene_preview_selected(const MarcusScenePreview *preview) { return preview->selected; }

typedef struct ThumbnailHost
{
    MarcusScenePreview *preview;
    MMPreviewOwnedFrame frame;
} ThumbnailHost;

static int thumbnail_select(void *context, int scene)
{
    return marcus_scene_preview_select(((ThumbnailHost *)context)->preview, scene);
}

static int thumbnail_seek(void *context, long frame)
{
    return marcus_scene_preview_seek(((ThumbnailHost *)context)->preview, frame);
}

static const char *thumbnail_error(void *context)
{
    return marcus_scene_preview_error(((ThumbnailHost *)context)->preview);
}

static int thumbnail_render(void *context, int cameras, int camera, MarcusImage *out)
{
    ThumbnailHost *host = context;
    MarcusScenePreview *preview = host->preview;
    MMPreviewSession *session = preview->session;
    const MMU32 previous = session->live.status.current_camera;
    const MMPreviewImage *image = &host->frame.image;
    MMPreviewView view = {0};
    int status;
    if (cameras && (camera < 0 || (MMU32)camera >= session->live.status.camera_count ||
        mm_preview_frame_select_camera(session, (MMU32)camera, 1) != MM_PREVIEW_CAMERA_OK))
        return fail(preview, "Invalid preview camera.");

    view.width = 160;
    view.height = 120;
    view.zoom = 1;
    view.vertical_fov = 45;
    view.authored = 1;
    view.output_resolution = 1;
    view.fit_depth = !cameras;
    view.object = -1;
    status = mm_preview_frame_render_owned(session, &view, &host->frame, 0, NULL);
    if (cameras)
        mm_preview_frame_select_camera(session, previous, 1);
    if (status != MM_PREVIEW_OK)
        return fail(preview, "Cannot render the preview frame.");
    out->width = (int)image->width;
    out->height = (int)image->height;
    out->pitch = out->width * 4;
    out->rgba = image->rgba;
    out->scene_camera.valid = image->scene_camera.valid;
    out->scene_camera.aspect = image->scene_camera.aspect;
    return 1;
}

int marcus_scene_preview_run(FILE *output, const char *movie, const char *resources, const char *fonts,
                             const char *request, int scene, int cameras, void *input, MarcusPreviewPositionRead read)
{
    ThumbnailHost host = {0};
    MarcusPreviewFrameServices services = {NULL, thumbnail_select, thumbnail_seek, thumbnail_render, thumbnail_error};
    const char *failure = NULL;
    int status = 1;
    host.preview = marcus_scene_preview_open(movie, resources, fonts, &failure);
    if (host.preview && !marcus_scene_preview_apply(host.preview, request, -1))
        failure = marcus_scene_preview_error(host.preview);
    if (failure)
    {
        MarcusPreviewPacket packet;
        marcus_preview_packet_error(&packet, failure);
        marcus_preview_wire_write_file(&packet, 1, output);
    }
    else
    {
        services.context = &host;
        status = marcus_preview_run_frames(output, scene, cameras, input, read, &services);
    }
    mm_preview_owned_frame_clear(&host.frame);
    marcus_scene_preview_close(host.preview);
    return status;
}
