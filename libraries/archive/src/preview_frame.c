#include "mm/preview_frame.h"
#include "asset_resources.h"
#include "body_renderer.h"
#include "brender.h"
#include "mm/actor_archive.h"
#include "mm/actor_create.h"
#include "mm/background_preview.h"
#include "mm/chunk_copy.h"
#include "mm/graphics_transition.h"
#include "mm/material_resource.h"
#include "mm/native_text.h"
#include "mm/preview_diagnostic_services.h"
#include "mm/preview_draft.h"
#include "mm/preview_media.h"
#include "mm/preview_metadata.h"
#include "mm/preview_pick.h"
#include "mm/preview_session.h"
#include "mm/private_archive_cache.h"
#include "mm/scene_data.h"
#include "mm/scene_edit.h"
#include "mm/scene_reframe.h"
#include "mm/scene_runtime.h"
#include "mm/scene_events.h"
#include "mm/text_resource.h"
#include "model_renderer.h"
#include "preview_actor_renderer.h"
#include "renderer_runtime.h"
#include "scene_pick.h"
#include "scene_renderer.h"
#include "template_binding.h"
#include "zb_capture.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The lease follows successful Preview replacements, regardless of the
 * per-open service context used to stage them. */
static char preview_runtime_owner;

static void file_actor_rendering(MMPreviewLive *live);

static int prepare_candidate(void *context, MMPreviewSession *session)
{
    (void)context;
    file_actor_rendering(&session->live);
    return 1;
}

static int runtime_begin(void *context)
{
    (void)context;
    return mm_brender_runtime_open(&preview_runtime_owner, NULL);
}

static void runtime_end(void *context)
{
    (void)context;
    mm_brender_runtime_close(&preview_runtime_owner);
}

void mm_preview_frame_session_services(MMPreviewSessionServices *services)
{
    services->prepare_candidate = prepare_candidate;
    services->runtime_begin = runtime_begin;
    services->shade_stage = mm_brender_preview_shade_stage;
    services->shade_finish = mm_brender_preview_shade_finish;
    services->actor_release = mm_brender_preview_actor_release;
    services->runtime_end = runtime_end;
}

static int file_report(void *context, int status, const MMChunkEntry *failed)
{
    (void)context;
    (void)status;
    (void)failed;
    return 1;
}

static void file_services(MMPreviewSessionServices *services)
{
    const MMPreviewFrameActorDiagnostics *diagnostics = mm_preview_actor_diagnostics();
    mm_preview_frame_session_services(services);
    services->begin = diagnostics->begin;
    services->healthy = diagnostics->healthy;
    services->report = file_report;
}

int mm_preview_frame_file_replace(MMPreviewSession **slot, const char *movie, const char *resources)
{
    MMPreviewSessionServices services = {0};
    file_services(&services);
    return mm_preview_session_open_file(slot, *movie ? movie : NULL, strlen(movie), resources, strlen(resources), 0,
                                        &services);
}

int mm_preview_frame_file_open(const char *movie, const char *resources, MMPreviewSession **out)
{
    MMPreviewSession *session = NULL;
    const int status = mm_preview_frame_file_replace(&session, movie, resources);
    if (status == MM_PREVIEW_SESSION_OK)
        *out = session;
    return status;
}

int mm_preview_frame_file_mount(MMPreviewSession *session, MMI32 source, const char *path)
{
    MMPreviewSessionServices services = {0};
    file_services(&services);
    return mm_preview_session_add(session, source, path, strlen(path), &services);
}

void mm_preview_frame_file_close(MMPreviewSession *session)
{
    MMPreviewSessionServices services = {0};
    file_services(&services);
    mm_preview_session_destroy(session, &services);
}

int mm_preview_frame_caption_fonts(MMPreviewSession *session, const MMCaptionFonts *fonts)
{
    return mm_preview_session_caption_fonts(session, fonts);
}

static const unsigned char *presentation_palette(const MMPreviewSession *session)
{
    const MMBackgroundPreviewOwner *background = session->live.assets.background;
    return background ? mm_background_preview_palette(background) : session->palette;
}

MMU32 mm_preview_frame_presentation_colour(const MMPreviewSession *session, MMU32 colour)
{
    if ((colour >> 24) != 0xfe)
        return colour;
    return 0x01000000UL | mm_pixel_rgb(presentation_palette(session) + (colour & 255) * 4);
}

static int read_movie_palette(const void *context, unsigned char colours[1024])
{
    const MMPreviewSession *session = context;
    if (!colours || !session->live.status.ready)
        return 0;
    memcpy(colours, presentation_palette(session), sizeof(session->palette));
    return 1;
}

static void overlay_movie_palette(const void *context, unsigned char colours[1024])
{
    const MMPreviewSession *session = context;
    if (colours && session->live.assets.background)
        mm_background_preview_overlay_palette(session->live.assets.background, colours);
}

MMGraphicsMoviePaletteSource mm_preview_frame_movie_palette(const MMPreviewSession *session)
{
    MMGraphicsMoviePaletteSource source = {NULL, read_movie_palette, overlay_movie_palette};
    source.context = session;
    return source;
}

int mm_preview_frame_background(MMPreviewSession *session, const MMTag *tag, int replace)
{
    MMBackgroundPreviewServices renderer = {0};
    int result;
    mm_brender_preview_background_services(&renderer);
    result = mm_preview_session_background(session, tag, replace, &renderer);
    if (result == MM_PREVIEW_LIVE_OK)
        mm_graphics_movie_frames_invalidate(&session->playback.presentation.frames);
    return result;
}

static MMBRenderPreviewActor file_actor_binding(MMPreviewSession *session, const MMMovieSessionGraph *graph)
{
    MMBRenderPreviewActor binding = {0};
    binding.graph = graph;
    binding.context = session;
    binding.tags = mm_preview_session_tag_services(session);
    binding.resources = mm_brender_preview_file_resources();
    return binding;
}

static MMFontOwner *file_actor_font(void *context, const MMTag *tag)
{
    return mm_preview_session_fetch_resource(context, tag, mm_brender_preview_file_resources()->read_font,
                                             mm_font_owner_services());
}

const MMPreviewActor *mm_preview_frame_file_actor_view(const void *actor) { return actor; }

static const MMPreviewActor *file_actor_view(const MMPreviewSession *session, MMU32 index)
{
    const MMPreviewLive *live = &session->live;
    return live->actor_view == mm_preview_frame_file_actor_view ? mm_preview_live_actor_view(live, index) : NULL;
}

static MMPreviewActor *file_live_actor(const MMPreviewSession *session, MMU32 index)
{
    const MMPreviewLive *live = &session->live;
    return live->status.ready && live->actor_view == mm_preview_frame_file_actor_view ?
        mm_preview_live_actor(live, index) : NULL;
}

static void bind_actor_services(MMPreviewSession *session, const MMPreviewActor *actor,
                                void (*diagnostic)(void *, int), MMBRenderPreviewActor *binding,
                                MMPreviewActorServices *services)
{
    *binding = file_actor_binding(session, NULL);
    binding->actor = actor;
    binding->diagnostic = diagnostic;
    mm_brender_preview_actor_services(binding, services);
}

int mm_preview_frame_move_actor(MMPreviewSession *session, MMI32 object, const float value[3], int absolute,
                                void (*diagnostic)(void *, int))
{
    MMPreviewActor *actor = object < 0 ? NULL : file_live_actor(session, (MMU32)object);
    MMBRenderPreviewActor binding;
    MMPreviewActorServices services;
    if (!actor || !session->live.status.scene || !value)
        return 0;
    bind_actor_services(session, actor, diagnostic, &binding, &services);
    if (absolute)
        return mm_preview_actor_apply_pose(actor, value, NULL, &session->orbit, object, NULL, &services);
    return mm_preview_actor_translate(actor, value, &session->orbit, object, &services);
}

int mm_preview_frame_set_actor_shape(MMPreviewSession *session, MMI32 object, const MMPreviewActorShape *shape,
                                     void (*diagnostic)(void *, int))
{
    MMPreviewActor *actor = object < 0 ? NULL : file_live_actor(session, (MMU32)object);
    MMBRenderPreviewActor binding;
    MMPreviewActorServices services;
    if (!actor || !actor->body)
        return MM_PREVIEW_FRAME_SHAPE_NO_OBJECT;
    if (!shape)
        return MM_PREVIEW_SHAPE_FAILED;
    bind_actor_services(session, actor, diagnostic, &binding, &services);
    return mm_preview_actor_apply_pose(actor, NULL, shape, &session->orbit, object,
                                       &binding.resources->body->geometry, &services);
}

int mm_preview_frame_actor_shape(MMPreviewSession *session, MMI32 object, MMPreviewActorShape *shape, float left[9],
                                 float right[9], void (*diagnostic)(void *, int))
{
    const MMPreviewActor *actor = object < 0 ? NULL : file_live_actor(session, (MMU32)object);
    MMBRenderPreviewActor binding;
    MMPreviewActorServices services;
    if (!actor || !actor->body || !shape)
        return 0;
    bind_actor_services(session, actor, diagnostic, &binding, &services);
    mm_preview_actor_shape(actor, shape, left, right, &services);
    return 1;
}

int mm_preview_frame_actor_track_pose(MMPreviewSession *session, MMI32 object, MMPreviewTrackPose *pose,
                                      void (*diagnostic)(void *, int))
{
    const MMPreviewActor *actor = object < 0 ? NULL : file_actor_view(session, (MMU32)object);
    MMBRenderPreviewActor binding;
    MMPreviewActorServices services;
    if (!actor || !pose)
        return 0;
    bind_actor_services(session, actor, diagnostic, &binding, &services);
    return mm_preview_actor_track_pose(actor, pose, &services);
}

static int file_placement_offset(void *context, MMI32 index, const float value[3])
{
    return mm_preview_frame_move_actor(context, index, value, 1, NULL) > 0;
}

static int file_placement_shape(void *context, MMI32 index, const MMPreviewActorShape *shape)
{
    return mm_preview_frame_set_actor_shape(context, index, shape, NULL) == MM_PREVIEW_SHAPE_OK;
}

int mm_preview_frame_replay_placements(MMPreviewSession *session, const MMMovieActorPlacement *placements, size_t count)
{
    MMMovieActorReplayServices services = {NULL, NULL, NULL, NULL, NULL, file_placement_offset, file_placement_shape};
    if (!session->live.status.ready || session->live.actor_view != mm_preview_frame_file_actor_view)
        return MM_MOVIE_REPLAY_FAILED;
    services.context = session;
    return mm_movie_actor_replay_placements(&session->live, placements, count, &services);
}

static int file_actor_open(MMPreviewSession *session, MMU32 number, MMPreviewActor **actor)
{
    const MMMovieSessionGraph graph = mm_movie_cache_graph(session->cache);
    MMBRenderPreviewActor binding = file_actor_binding(session, &graph);
    MMTemplateFontProvider fonts;
    fonts.context = session;
    fonts.fetch = file_actor_font;
    binding.fonts = &fonts;
    return mm_brender_preview_actor_open(actor, number, &session->live.draw_clock, &binding);
}

static void file_actor_rendering(MMPreviewLive *live)
{
    live->actor_view = mm_preview_frame_file_actor_view;
    live->model_faces = mm_brender_model_faces;
}

static int seek_file_actor(MMPreviewSession *session, void *actor, MMI32 frame, void (*diagnostic)(void *, int))
{
    MMBRenderPreviewActor binding = file_actor_binding(session, NULL);
    binding.diagnostic = diagnostic;
    return mm_brender_preview_actor_seek(actor, frame, &binding);
}

static int file_actor_seek(void *context, void *actor, MMI32 frame)
{
    return seek_file_actor(context, actor, frame, mm_preview_report_timeline);
}

int mm_preview_frame_open_scene_actor(MMPreviewSession *session, MMU32 scene, MMU32 number,
                                       const MMMovieSceneJournal *journal, MMPreviewActor **out)
{
    const MMMovieSessionGraph graph = mm_movie_cache_graph(session->cache);
    const int system = session->assets.stored.index ? mm_chunk_index_header(session->assets.stored.index)->system :
                                                     MM_TEXT_WINDOWS;
    MMBRenderPreviewActor binding = file_actor_binding(session, &graph);
    MMTemplateFontProvider provider;
    provider.context = session;
    provider.fetch = file_actor_font;
    binding.fonts = &provider;
    return mm_brender_preview_scene_actor_open(out, scene, number, journal, system, &session->live.draw_clock, &binding);
}

int mm_preview_frame_load_actor(MMPreviewSession *session, MMU32 number, MMU32 *index)
{
    MMPreviewActor *actor = NULL;
    int result;
    if (!session->running || !session->assets.reader || !session->live.status.scene ||
        !mm_brender_material_shade()->texture ||
        (session->live.actors.count && session->live.actor_view != mm_preview_frame_file_actor_view))
        return 0;
    result = file_actor_open(session, number, &actor);
    if (result <= 0)
    {
        if (actor)
            mm_brender_preview_actor_release(NULL, actor);
        return result;
    }
    if (mm_preview_live_adopt(&session->live, actor) != MM_PREVIEW_LIVE_OK)
    {
        mm_brender_preview_actor_release(NULL, actor);
        return -1;
    }
    session->live.status.reported_actors = session->live.actors.count;
    file_actor_rendering(&session->live);
    mm_graphics_movie_frames_invalidate(&session->playback.presentation.frames);
    *index = session->live.actors.count - 1;
    return 1;
}

int mm_preview_frame_seek_actor(MMPreviewSession *session, MMU32 index, MMI32 frame)
{
    MMPreviewActor *actor;
    int result;
    if (session->live.actor_view != mm_preview_frame_file_actor_view)
        return 0;
    actor = mm_preview_live_actor(&session->live, index);
    if (!actor)
        return 0;
    result = file_actor_seek(session, actor, frame);
    if (result > 0)
    {
        mm_preview_live_refresh_geometry(&session->live);
        mm_graphics_movie_frames_invalidate(&session->playback.presentation.frames);
    }
    return result;
}

int mm_preview_frame_select_camera(MMPreviewSession *session, MMU32 camera, int temporary)
{
    return mm_preview_live_select_camera(&session->live, camera, temporary, NULL, NULL);
}

int mm_preview_frame_with_camera(MMPreviewSession *session, MMU32 camera, void *context, void (*visit)(void *))
{
    const MMU32 previous = session->live.status.current_camera;
    const int result = mm_preview_frame_select_camera(session, camera, 1);
    if (result == MM_PREVIEW_CAMERA_OK)
    {
        visit(context);
        mm_preview_frame_select_camera(session, previous, 1);
    }
    return result;
}

int mm_preview_frame_camera_projection(const MMPreviewSession *session, MMU32 camera, MMPreviewProjection *out)
{
    const MMPreviewLiveStatus *status = &session->live.status;
    if (!out)
        return MM_PREVIEW_CAMERA_INVALID;
    if (!mm_preview_camera_admit(status->ready, status->background, status->camera_count, camera))
    {
        memset(out, 0, sizeof(*out));
        return MM_PREVIEW_CAMERA_INVALID;
    }
    return mm_background_preview_projection(session->live.assets.background, camera, out);
}

static int camera_effect(int result)
{
    if (result == MM_PREVIEW_CAMERA_INVALID)
        return MM_PREVIEW_CAMERA_EFFECT_INVALID;
    return result == MM_PREVIEW_CAMERA_MEMORY ? -1 : result == MM_PREVIEW_CAMERA_OK;
}

static int file_scene_camera(void *context, MMU32 camera)
{
    return camera_effect(mm_preview_frame_select_camera(context, camera, 0));
}

static MMPreviewLiveServices file_seek_services(MMPreviewSession *session)
{
    MMPreviewLiveServices services = {0};
    services.context = session;
    services.movie = mm_archive_reader_movie(session->assets.reader);
    services.actor_seek = file_actor_seek;
    services.camera = file_scene_camera;
    return services;
}

int mm_preview_frame_evaluate(MMPreviewSession *session, MMI32 frame)
{
    MMPreviewLiveServices services;
    if (!session->live.status.timeline || session->live.actor_view != mm_preview_frame_file_actor_view)
        return MM_PREVIEW_LIVE_FRAME;
    services = file_seek_services(session);
    return mm_preview_session_seek_frame(session, frame, &services);
}

int mm_preview_frame_stage_range(MMPreviewSession *session, MMI32 first, MMI32 last)
{
    return mm_preview_live_range(&session->live, first, last);
}

static void begin_navigation_seek(void *context)
{
    (void)context;
    mm_preview_actor_diagnostics()->begin(NULL);
}

int mm_preview_frame_seek_cursor(MMPreviewSession *session, long frame, const MMPreviewCursorSeek *cursor, int *detail)
{
    MMPreviewLiveServices services = file_seek_services(session);
    services.begin_seek = begin_navigation_seek;
    return mm_preview_session_seek_cursor(session, frame,
        session->live.actor_view == mm_preview_frame_file_actor_view ? &services : NULL, cursor, detail);
}

int mm_preview_frame_extend_range(MMPreviewSession *session, int direction, const MMPreviewRangeExtension *edit)
{
    MMPreviewLiveServices services = file_seek_services(session);
    services.begin_seek = begin_navigation_seek;
    return mm_preview_session_extend_range(session, direction,
        session->live.actor_view == mm_preview_frame_file_actor_view ? &services : NULL, edit);
}

static void file_scene_clear(MMPreviewSession *session, int preserve);

static int apply_file_order(MMPreviewSession *session, const MMMovieSceneJournal *journal)
{
    const MMMovieSceneJournal *current = &session->scene_edits.journal;
    const MMMovieSceneOrder *before = mm_preview_session_playback_order(session);
    const MMMovieSceneOrder *after = mm_movie_scene_order_view(&journal->order, &session->playback.directory);
    const MMMovieSceneSlot *old_rows = mm_movie_scene_order_data(before), *rows = mm_movie_scene_order_data(after);
    const MMPreviewLiveStatus *view = &session->live.status;
    MMPreviewSessionPlayback *playback = &session->playback;
    MMU32 old = before->count, next = after->count;
    if (view->ready && view->scene && session->live.actor_view == mm_preview_frame_file_actor_view)
    {
        const MMI32 index = playback->selected;
        if (index >= 0 && (MMU32)index < before->count && old_rows[index].scene.number == view->asset_number)
            old = (MMU32)index;
        else
            for (old = 0; old < before->count && old_rows[old].scene.number != view->asset_number; ++old)
                ;
    }
    if (old < before->count)
        next = mm_movie_scene_order_index(after, old_rows + old);
    if (next == after->count && (old < before->count || !before->count))
    {
        if (after->count)
        {
            const MMI32 frame = view->frame;
            int status;
            next = old < after->count ? old : after->count - 1;
            status = mm_preview_frame_admit_scene(session, rows[next].scene.number, 0, journal, NULL, NULL, NULL);
            if (status != MM_PREVIEW_ADMIT_OK)
            {
                if (old < before->count &&
                    mm_preview_frame_admit_scene(session, old_rows[old].scene.number, 0, current, NULL, NULL, NULL) == MM_PREVIEW_ADMIT_OK &&
                    mm_preview_frame_evaluate(session, frame) == MM_PREVIEW_LIVE_OK)
                    playback->selected = (MMI32)old;
                return status == MM_PREVIEW_ADMIT_MEMORY ? -1 : 0;
            }
        }
        else if (old < before->count)
            file_scene_clear(session, 0);
    }
    playback->selected = next < after->count ? (MMI32)next : -1;
    mm_preview_session_reset_playback(session);
    return 1;
}

static int apply_file_scene(MMPreviewSession *session, MMU32 scene, const MMMovieSceneJournal *journal)
{
    const MMPreviewLiveServices services = file_seek_services(session);
    return session->live.actor_view != mm_preview_frame_file_actor_view ? 1 :
        mm_preview_session_apply_scene_edits(session, scene, journal, 0, &services);
}

void mm_preview_frame_clear_asset(MMPreviewSession *session, int preserve)
{
    MMPreviewLiveServices services = {0};
    services.actor_release = mm_brender_preview_actor_release;
    mm_preview_session_clear(session, preserve, &services);
}

static void clear_file_asset(void *context, int preserve)
{
    mm_preview_frame_clear_asset(context, preserve);
}

typedef struct FileSceneActors
{
    MMPreviewSession *session;
    const MMPreviewFrameActorDiagnostics *diagnostics;
    MMPreviewLiveServices live;
    MMPreviewSceneHost host;
    int camera, cleared;
} FileSceneActors;

static int load_scene_actor(void *context, MMU32 scene, MMU32 number, const MMMovieSceneJournal *journal, void **out)
{
    const FileSceneActors *edit = context;
    MMPreviewActor *actor = NULL;
    const int status = journal ? mm_preview_frame_open_scene_actor(edit->session, scene, number, journal, &actor) :
                                 file_actor_open(edit->session, number, &actor);
    *out = actor;
    return status;
}

static void *new_file_scene_prop(void *context)
{
    (void)context;
    return mm_brender_preview_actor_new();
}

static int create_file_scene_prop(void *context, void *actor, const MMPreviewLiveProp *prop)
{
    const FileSceneActors *edit = context;
    MMPreviewSession *session = edit->session;
    MMBRenderPreviewActor binding = file_actor_binding(session, NULL);
    MMTemplateFontProvider fonts;
    fonts.context = session;
    fonts.fetch = file_actor_font;
    binding.fonts = &fonts;
    if (edit->diagnostics)
        binding.diagnostic = edit->diagnostics->timeline;
    return mm_brender_preview_prop_create(actor, prop, 1, MM_TEXT_WINDOWS, &session->live.draw_clock, &binding);
}

static MMU32 file_scene_actor_number(void *context, void *actor)
{
    (void)context;
    return ((const MMPreviewActor *)actor)->number;
}

static void clear_removed_scene(void *context)
{
    FileSceneActors *edit = context;
    clear_file_asset(edit->session, 0);
    edit->cleared = 1;
}

static int seek_edit_actor(void *context, void *actor, MMI32 frame)
{
    const FileSceneActors *edit = context;
    return seek_file_actor(edit->session, actor, frame, edit->diagnostics ? edit->diagnostics->timeline : NULL);
}

static int pose_edit_actor(void *context, void *actor, const MMMovieActorPoseEdit *pose,
                           MMPreviewOrbit *orbit, MMI32 object)
{
    const FileSceneActors *edit = context;
    MMBRenderPreviewActor binding = file_actor_binding(edit->session, NULL);
    if (edit->diagnostics)
        binding.diagnostic = edit->diagnostics->timeline;
    return mm_brender_preview_actor_pose_edit(actor, pose, orbit, object, &binding);
}

static void begin_edit_seek(void *context)
{
    const FileSceneActors *edit = context;
    if (edit->diagnostics && edit->diagnostics->begin)
        edit->diagnostics->begin(edit->session);
}

static int edit_seek_healthy(void *context)
{
    const FileSceneActors *edit = context;
    return !edit->diagnostics->healthy || edit->diagnostics->healthy(edit->session);
}

static int seek_edit_camera(void *context, MMU32 camera)
{
    FileSceneActors *edit = context;
    begin_edit_seek(context);
    edit->camera = mm_preview_frame_select_camera(edit->session, camera, 0);
    return camera_effect(edit->camera);
}

static void bind_file_scene_actors(FileSceneActors *edit, MMPreviewSession *session,
                                   const MMPreviewFrameActorDiagnostics *diagnostics)
{
    memset(edit, 0, sizeof(*edit));
    edit->session = session;
    edit->diagnostics = diagnostics;
    edit->camera = MM_PREVIEW_CAMERA_OK;
    edit->live.context = edit;
    edit->live.movie = mm_archive_reader_movie(session->assets.reader);
    edit->live.actor_new = new_file_scene_prop;
    edit->live.actor_create = create_file_scene_prop;
    edit->live.actor_seek = seek_edit_actor;
    edit->live.actor_number = file_scene_actor_number;
    edit->live.actor_release = mm_brender_preview_actor_release;
    edit->live.camera = seek_edit_camera;
    edit->live.clear_asset = clear_removed_scene;
    if (diagnostics)
    {
        edit->live.begin_seek = begin_edit_seek;
        edit->live.healthy = edit_seek_healthy;
    }
    edit->host.live = &edit->live;
    edit->host.actor_view = mm_preview_frame_file_actor_view;
    edit->host.model_faces = mm_brender_model_faces;
    edit->host.load_actor = load_scene_actor;
    edit->host.pose_actor = pose_edit_actor;
}

int mm_preview_frame_set_definitions(MMPreviewSession *session, const MMPreviewLiveDefinitions *definitions,
                                     const MMPreviewFrameActorDiagnostics *diagnostics, int *cleared)
{
    FileSceneActors edit;
    int result;
    bind_file_scene_actors(&edit, session, diagnostics);
    result = mm_preview_live_definitions(&session->live, definitions, &edit.live);
    if (cleared)
        *cleared = edit.cleared;
    return result;
}

int mm_preview_frame_apply_actor_membership(MMPreviewSession *session, const MMMovieSceneJournal *journal,
                                            const MMMovieActorTrackJournal *tracks, MMI32 *selection,
                                            const MMPreviewFrameActorDiagnostics *diagnostics)
{
    FileSceneActors edit;
    bind_file_scene_actors(&edit, session, diagnostics);
    session->has_missing_resource = 0;
    return mm_preview_session_apply_actor_membership(session, journal, tracks, selection, &edit.host);
}

int mm_preview_frame_edit_movie_actors(MMPreviewSession *session, MMU32 scene, const MMU32 *actor,
                                       const MMMovieSceneJournal *journal, int replace,
                                       const MMPreviewFrameActorDiagnostics *diagnostics, int *camera)
{
    MMMovieSceneJournal selection = *journal;
    FileSceneActors edit;
    int result;
    bind_file_scene_actors(&edit, session, diagnostics);
    session->has_missing_resource = 0;
    selection.actor_tracks = session->scene_edits.journal.actor_tracks;
    result = actor ? mm_preview_session_edit_actor(session, scene, *actor, &selection, replace, &edit.host) :
                     mm_preview_session_replace_scene_actors(session, scene, &selection, &edit.host);
    if (camera)
        *camera = edit.camera;
    return result;
}

static int apply_file_actor_edit(MMPreviewSession *session, MMU32 scene, MMU32 number,
                                 const MMMovieSceneJournal *journal)
{
    MMPreviewLive *live = &session->live;
    const MMMovieSceneJournal *before = &session->scene_edits.journal;
    const MMMovieActorMembership *old = mm_movie_scene_member(before, scene, number);
    const MMMovieActorMembership *next = mm_movie_scene_member(journal, scene, number);
    const MMMovieActorTextEdit *old_text = mm_movie_text_journal_find(&before->texts, scene, number);
    const MMMovieActorTextEdit *next_text = mm_movie_text_journal_find(&journal->texts, scene, number);
    const MMActorMembershipChange membership = mm_actor_membership_change(old ? &old->membership : NULL,
                                                                           next ? &next->membership : NULL);
    const int track_changed = mm_movie_scene_actor_track(before, scene, number, NULL) !=
                              mm_movie_scene_actor_track(journal, scene, number, NULL);
    const int text_changed = (old_text ? old_text->file : NULL) != (next_text ? next_text->file : NULL);
    if (live->status.ready && live->status.scene && live->actor_view == mm_preview_frame_file_actor_view &&
        live->status.asset_number == scene)
    {
        FileSceneActors edit;
        bind_file_scene_actors(&edit, session, NULL);
        if (membership != MM_ACTOR_MEMBERSHIP_KEEP)
        {
            const int result = mm_preview_session_sync_actor_membership(session, journal, NULL, &edit.host);
            return result > 0 ? 1 : result;
        }
        return mm_preview_session_edit_actor(session, scene, number, journal, track_changed || text_changed, &edit.host);
    }
    return 1;
}

static int apply_file_scene_edit(void *context, MMU32 scene, const MMU32 *actor, int scene_list,
                                  const MMMovieSceneJournal *journal)
{
    MMPreviewSession *session = context;
    int result;
    if (scene_list)
        result = apply_file_order(session, journal);
    else if (actor)
        result = apply_file_actor_edit(session, scene, *actor, journal);
    else
        result = apply_file_scene(session, scene, journal);
    if (result > 0)
        mm_preview_session_scene_edit_applied(session, scene, actor, scene_list, journal);
    return result;
}

static int editable_file_scene(const MMPreviewSession *session)
{
    const MMPreviewLiveStatus *live = &session->live.status;
    return live->ready && live->scene && session->live.actor_view == mm_preview_frame_file_actor_view && session->assets.stored.index;
}

int mm_preview_frame_place_actor(MMPreviewSession *session, MMU32 index, const float delta[3],
                                 const MMPreviewActorShape *shape)
{
    const MMPreviewLive *live = &session->live;
    const MMPreviewActor *actor;
    if (!editable_file_scene(session) || index >= live->original_actors || !delta)
        return 0;
    actor = mm_preview_live_actor_view(live, index);
    if (!actor || actor->inactive)
        return 0;
    return mm_movie_scene_edits_place(&session->scene_edits, live->status.asset_number, actor->number, delta, shape,
                                      session, apply_file_scene_edit);
}

typedef struct FileActorDraft
{
    MMPreviewSession *session;
    MMActorTrack track;
    const MMPreviewTrackDraftArchive *archive;
    int keep_route;
    MMBRenderPreviewActor binding;
    MMPreviewActorServices playback;
    MMPreviewActorEditServices edit;
} FileActorDraft;

static int capture_actor_track(void *context, const MMActorTrack *track, int with_route)
{
    FileActorDraft *draft = context;
    (void)with_route;
    return mm_actor_track_clone(&draft->track, track, draft->playback.tags) ? 1 : -1;
}

static int store_actor_track(void *context, const MMActorTrack *track, int with_route)
{
    const FileActorDraft *draft = context;
    const MMPreviewTrackDraftArchive *archive = draft->archive;
    return mm_preview_store_actor_tracks(archive->path, archive->profile, archive->creator, track,
                                         with_route || draft->keep_route);
}

static int animation_sound_graph(void *context, const MMTag *tag, MMMovieSessionGraph *graph)
{
    FileActorDraft *draft = context;
    return mm_preview_session_resolve_graph(draft->session, tag->sid, tag->type, tag->number, graph);
}

static void bind_actor_draft(MMPreviewSession *session, MMPreviewActor *actor, FileActorDraft *draft,
                             void (*diagnostic)(void *, int))
{
    bind_actor_services(session, actor, diagnostic, &draft->binding, &draft->playback);
    draft->session = session;
    draft->edit.context = draft;
    draft->edit.playback = &draft->playback;
    draft->edit.write = draft->archive ? store_actor_track : capture_actor_track;
    draft->edit.sound_graph = animation_sound_graph;
    mm_brender_preview_actor_edit_services(&draft->edit);
}

static MMPreviewActor *file_actor_draft(MMPreviewSession *session, MMU32 index, FileActorDraft *draft)
{
    MMPreviewLive *live = &session->live;
    MMPreviewActor *actor;
    if (!editable_file_scene(session) || index >= live->original_actors)
        return NULL;
    actor = mm_preview_live_actor(live, index);
    if (!actor || actor->state.frame != live->publication.frame)
        return NULL;
    bind_actor_draft(session, actor, draft, NULL);
    return actor;
}

int mm_preview_frame_edit_actor_animation(MMPreviewSession *session, MMU32 index, const MMActorAnimation *request)
{
    const MMPreviewLive *live = &session->live;
    FileActorDraft draft = {0};
    MMPreviewActor *actor;
    MMActorAnimationRange range;
    MMMovieSceneRange bounds;
    int result;
    if (!request)
        return 0;
    actor = file_actor_draft(session, index, &draft);
    if (!actor)
        return 0;
    result = mm_preview_actor_write_animation(actor, request, &range, &draft.edit);
    if (result <= 0)
        return result;
    bounds.scene = live->status.asset_number;
    bounds.first = live->status.first;
    bounds.last = live->status.last;
    return mm_movie_scene_edits_animate(&session->scene_edits, &bounds, actor->number, &draft.track, draft.playback.tags,
                                        actor->header.first_frame, actor->header.last_frame, &range,
                                        session, apply_file_scene_edit);
}

int mm_preview_frame_write_actor_animation(MMPreviewSession *session, MMU32 index, const MMActorAnimation *request,
                                           const MMPreviewTrackDraftArchive *archive, MMActorAnimationRange *range,
                                           void (*diagnostic)(void *, int))
{
    FileActorDraft draft = {0};
    MMPreviewActor *actor = file_live_actor(session, index);
    if (!actor || !request || !archive || !range)
        return 0;
    draft.archive = archive;
    bind_actor_draft(session, actor, &draft, diagnostic);
    return mm_preview_actor_write_animation(actor, request, range, &draft.edit);
}

int mm_preview_frame_write_actor_costumes(MMPreviewSession *session, MMU32 index, const MMPreviewCostumeEdits *edits,
                                          const MMPreviewTrackDraftArchive *archive, int with_route,
                                          void (*diagnostic)(void *, int))
{
    FileActorDraft draft = {0};
    MMPreviewActor *actor = file_live_actor(session, index);
    MMPreviewCostumeCatalog catalog;
    if (!actor || !edits || !archive)
        return 0;
    draft.archive = archive;
    draft.keep_route = with_route;
    bind_actor_draft(session, actor, &draft, diagnostic);
    catalog = mm_brender_preview_actor_costumes(draft.binding.resources);
    return mm_preview_actor_write_costumes(actor, edits, &catalog, &draft.edit);
}

int mm_preview_frame_write_reframed_actor(MMPreviewSession *session, MMU32 index, const MMSceneReframeTransform *change,
                                          const MMPreviewTrackDraftArchive *archive, void (*diagnostic)(void *, int))
{
    const MMPreviewLive *live = &session->live;
    FileActorDraft draft = {0};
    MMPreviewActor *actor = file_live_actor(session, index);
    if (!actor || !live->status.scene || index >= live->original_actors || !change)
        return MM_SCENE_REFRAME_ACTOR;
    if (!archive)
        return MM_SCENE_REFRAME_WRITE;
    session->has_missing_resource = 0;
    draft.archive = archive;
    bind_actor_draft(session, actor, &draft, diagnostic);
    return mm_preview_actor_write_reframed(actor, live->status.frame, change, &draft.edit);
}

int mm_preview_frame_set_actor_action(MMPreviewSession *session, MMU32 index, MMI32 action, MMI32 cel, int freeze)
{
    MMActorAnimation request = {0};
    request.kind = MM_ACTOR_ANIMATION_ACTION;
    request.freeze = freeze != 0;
    request.action = action;
    request.cel = cel;
    return mm_preview_frame_edit_actor_animation(session, index, &request);
}

static int file_actor_action_name(const MMPreviewActor *actor, MMI32 action, unsigned unit,
                                  char name[MM_STRING_UTF8_MAX], size_t *bytes)
{
    unsigned short buffer[MM_STRING_MAX + 2];
    MMStringValue value = {NULL, 0, NULL, NULL};
    MMTemplateOwner *tmpl = actor->tmpl;
    int named, status;
    if (action >= 0 && action < mm_preview_actor_action_count(actor))
    {
        value.buffer = buffer;
        value.unit = unit;
        named = mm_template_owner_is_text(tmpl) ? mm_brender_text_action_lookup(action, &value, NULL) :
                mm_brender_template_action_name(tmpl, action, &value);
        if (named)
        {
            status = mm_string_text_utf8(mm_native_text_host(), (const unsigned char *)buffer + unit,
                                         (size_t)mm_string_value_count(&value), unit, name, MM_STRING_UTF8_MAX, bytes);
            if (status < 0 || (status > 0 && *bytes))
                return status;
        }
    }
    *bytes = (size_t)sprintf(name, "Action %ld", (long)action);
    return 1;
}

static const MMPreviewActor *ready_actor_view(const MMPreviewSession *session, MMI32 object)
{
    return object >= 0 && session->live.status.ready ? file_actor_view(session, (MMU32)object) : NULL;
}

MMI32 mm_preview_frame_actor_action_count(const MMPreviewSession *session, MMI32 object)
{
    const MMPreviewActor *actor = ready_actor_view(session, object);
    return actor && actor->tmpl ? mm_preview_actor_action_count(actor) : -1;
}

int mm_preview_frame_actor_actions(const MMPreviewSession *session, MMI32 object, unsigned unit, void *context,
                                   MMPreviewFrameActionVisit *visit)
{
    const MMPreviewActor *actor = ready_actor_view(session, object);
    MMI32 action, count, cels;
    char name[MM_STRING_UTF8_MAX];
    size_t bytes;
    int result;
    if (!actor || !actor->tmpl || !visit || (unit != 1 && unit != 2))
        return 0;
    count = mm_preview_actor_action_count(actor);
    for (action = 0; action < count; ++action)
    {
        result = file_actor_action_name(actor, action, unit, name, &bytes);
        if (result < 0)
            return result;
        cels = mm_preview_actor_action_cels(actor, action, mm_brender_preview_file_resources()->renderer.cel_count);
        if (!visit(context, name, bytes, cels))
            return 0;
    }
    return 1;
}

int mm_preview_frame_actor_action_name(const MMPreviewSession *session, MMI32 object, MMI32 action,
                                        unsigned unit, char name[MM_STRING_UTF8_MAX], size_t *bytes)
{
    const MMPreviewActor *actor = ready_actor_view(session, object);
    if (!actor || !name || !bytes || (unit != 1 && unit != 2))
        return 0;
    return file_actor_action_name(actor, action, unit, name, bytes);
}

int mm_preview_frame_actor_text(const MMPreviewSession *session, MMI32 object, MMPreviewActorText *text)
{
    const MMPreviewActor *actor = ready_actor_view(session, object);
    return actor && text && mm_preview_actor_text(actor, text);
}

int mm_preview_frame_actor_text_utf8(const MMPreviewSession *session, MMI32 object, char *utf8, size_t capacity,
                                     MMMovieTextDescription *out)
{
    MMPreviewActorText text;
    size_t written;
    int status;
    if (!out || !utf8 || !mm_preview_frame_actor_text(session, object, &text))
        return 0;
    status = mm_string_text_utf8(mm_native_text_host(), (const unsigned char *)text.name.buffer + text.name.unit,
                                 mm_string_value_count(&text.name), text.name.unit, utf8, capacity, &written);
    if (status > 0)
    {
        out->utf8 = utf8;
        out->bytes = written;
        out->font_source = text.font_source;
        out->shape = text.shape;
        out->font = text.font_number;
    }
    return status;
}

int mm_preview_frame_actor_event_track(MMPreviewSession *session, MMI32 object, MMI32 source,
                                       void (*diagnostic)(void *, int))
{
    MMPreviewActor *actor = object < 0 ? NULL : file_live_actor(session, (MMU32)object);
    MMBRenderPreviewActor binding;
    MMPreviewActorServices services;
    if (!actor)
        return 0;
    bind_actor_services(session, actor, diagnostic, &binding, &services);
    return mm_brender_preview_actor_replace_events(actor, source, NULL, &services);
}

int mm_preview_frame_actor_text_template(MMPreviewSession *session, MMI32 object, MMI32 source, MMU32 number,
                                         void (*diagnostic)(void *, int))
{
    MMPreviewActor *actor = object < 0 ? NULL : file_live_actor(session, (MMU32)object);
    MMTemplateFontProvider fonts = {NULL, file_actor_font};
    MMBRenderPreviewActor binding;
    MMPreviewActorServices services;
    if (!actor)
        return 0;
    bind_actor_services(session, actor, diagnostic, &binding, &services);
    fonts.context = session;
    binding.fonts = &fonts;
    return mm_preview_actor_replace_template(actor, source, number, &services);
}

int mm_preview_frame_actor_text_material(MMPreviewSession *session, MMI32 object, MMI32 source, MMU32 number,
                                         void (*diagnostic)(void *, int))
{
    const MMPreviewLive *live = &session->live;
    MMPreviewActor *actor = object >= 0 && live->actor_view == mm_preview_frame_file_actor_view ?
                           mm_preview_live_actor(live, (MMU32)object) : NULL;
    MMBRenderPreviewActor binding;
    MMPreviewActorServices services;
    if (!actor)
        return 0;
    bind_actor_services(session, actor, diagnostic, &binding, &services);
    return mm_preview_actor_set_material(actor, source, number, &services);
}

int mm_preview_frame_actor_timeline(MMPreviewSession *session, MMI32 object, const MMPreviewFrameTimelineOutput *out,
                                    void (*diagnostic)(void *, int))
{
    const MMPreviewLiveStatus *view = &session->live.status;
    const MMPreviewActor *actor;
    MMPreviewTimelineServices services = {0};
    MMActorEffectRenderer renderer;
    MMBRenderPreviewActor binding;
    MMActorTrack track;
    if (!view->ready || !view->scene || object < 0)
        return MM_PREVIEW_FRAME_TIMELINE_NO_OBJECT;
    actor = file_actor_view(session, (MMU32)object);
    if (!actor)
        return MM_PREVIEW_FRAME_TIMELINE_NO_OBJECT;
    if (!out || !out->reset || !out->marker || !out->span || !out->extend || !out->fault)
        return 0;
    binding = file_actor_binding(session, NULL);
    binding.actor = actor;
    binding.diagnostic = diagnostic;
    services.context = out->context;
    services.reset = out->reset;
    services.marker = out->marker;
    services.span = out->span;
    services.extend = out->extend;
    services.fault = out->fault;
    mm_brender_preview_timeline_services(&binding, &renderer, &services);
    track = mm_preview_actor_track(actor);
    return mm_preview_actor_timeline(actor, &track, view->first, view->last, &services);
}

int mm_preview_frame_actor_costumes(const MMPreviewSession *session, MMU32 index, void *context,
                                    MMPreviewCostumeVisit *visit)
{
    const MMPreviewActor *actor = file_actor_view(session, index);
    MMPreviewCostumeCatalog catalog;
    if (!actor)
        return 0;
    catalog = mm_brender_preview_actor_costumes(mm_brender_preview_file_resources());
    return mm_preview_actor_costumes(actor, &catalog, context, visit);
}

int mm_preview_frame_prepare_actor_costumes(const MMPreviewSession *session, MMU32 index,
                                           const MMPreviewCostumeChoice *choices, size_t count,
                                           MMPreviewCostumeChoice *changes, size_t *changed)
{
    const MMPreviewActor *actor = file_actor_view(session, index);
    MMPreviewCostumeCatalog catalog;
    if (!actor || !changed || (count && (!choices || !changes)))
        return 0;
    catalog = mm_brender_preview_actor_costumes(mm_brender_preview_file_resources());
    return mm_preview_actor_prepare_costumes(actor, &catalog, choices, count, changes, changed);
}

static void read_costume_choice(const void *choices, size_t i, MMPreviewCostumeChoice *out)
{
    *out = ((const MMPreviewCostumeChoice *)choices)[i];
}

int mm_preview_frame_edit_actor_costumes(MMPreviewSession *session, MMU32 index,
                                         const MMPreviewCostumeChoice *choices, size_t count)
{
    FileActorDraft draft = {0};
    MMPreviewActor *actor = file_actor_draft(session, index, &draft);
    MMPreviewCostumeEdits edits = {NULL, 0, read_costume_choice};
    MMPreviewCostumeChoice *changes = NULL;
    MMPreviewCostumeCatalog catalog;
    int result;
    if (!actor || !actor->state.onStage || !actor->body || (count && !choices) ||
        count > (size_t)mm_body_owner_state(actor->body)->shape.set_count)
        return 0;
    if (count)
    {
        changes = malloc(count * sizeof(*changes));
        if (!changes)
            return -1;
    }
    catalog = mm_brender_preview_actor_costumes(draft.binding.resources);
    result = mm_preview_actor_prepare_costumes(actor, &catalog, choices, count, changes, &edits.count);
    if (result > 0 && edits.count)
    {
        edits.context = changes;
        result = mm_preview_actor_write_costumes(actor, &edits, &catalog, &draft.edit);
    }
    free(changes);
    if (result <= 0 || !edits.count)
        return result;
    return mm_movie_scene_edits_costumes(&session->scene_edits, session->live.status.asset_number, actor->number,
                                         &draft.track, draft.playback.tags, actor->header.first_frame, actor->header.last_frame,
                                         session, apply_file_scene_edit);
}

int mm_preview_frame_remove_actor(MMPreviewSession *session, MMU32 index)
{
    const MMPreviewLive *live = &session->live;
    const MMPreviewActor *actor;
    const MMMovieActorMembership *previous;
    MMMovieActorMembership member = {0};
    int result;
    if (!editable_file_scene(session) || index >= live->original_actors)
        return 0;
    result = mm_preview_session_load_playback_order(session);
    if (result != MM_PREVIEW_ADMIT_OK)
        return result == MM_PREVIEW_ADMIT_MEMORY ? -1 : 0;
    actor = mm_preview_live_actor_view(live, index);
    if (!actor)
        return 0;
    previous = mm_movie_scene_member(&session->scene_edits.journal, live->status.asset_number, actor->number);
    if (previous)
        member = *previous;
    member.actor.scene = live->status.asset_number;
    member.actor.number = actor->number;
    member.index = index;
    member.membership = previous && previous->membership == MM_ACTOR_MEMBERSHIP_ADDED ?
                            MM_ACTOR_MEMBERSHIP_DISCARDED : MM_ACTOR_MEMBERSHIP_REMOVED;
    return mm_movie_scene_edits_membership(&session->scene_edits, &member, session, apply_file_scene_edit);
}

int mm_preview_frame_set_camera(MMPreviewSession *session, MMU32 camera)
{
    MMMovieCameraEdit edit;
    if (!editable_file_scene(session) ||
        !mm_preview_session_prepare_camera_edit(session, session->live.status.asset_number, camera, &edit))
        return 0;
    return mm_movie_scene_edits_camera(&session->scene_edits, &edit, session, apply_file_scene_edit);
}

int mm_preview_frame_set_scene_range(MMPreviewSession *session, MMI32 first, MMI32 last)
{
    const MMPreviewLive *live = &session->live;
    const MMMovieCameraEdit *camera;
    MMMovieSceneRange range;
    MMU32 count, i;
    if (!editable_file_scene(session) || !mm_scene_range_contains(live->original_first, live->original_last, first, last))
        return 0;
    if (first == live->status.first && last == live->status.last)
        return 1;
    range.scene = live->status.asset_number;
    range.first = first;
    range.last = last;
    camera = mm_movie_camera_journal_find(&session->scene_edits.journal.cameras, range.scene, &count);
    for (i = 0; i < count; ++i)
        if (camera[i].frame != MM_SCENE_OPENING_CAMERA_FRAME && (camera[i].frame < first || camera[i].frame > last))
            return 0;
    return mm_movie_scene_edits_range(&session->scene_edits, &range, session, apply_file_scene_edit);
}

int mm_preview_frame_scene_history(MMPreviewSession *session, int redo)
{
    return mm_movie_scene_edits_replay(&session->scene_edits, redo, session, apply_file_scene_edit);
}

int mm_preview_frame_camera_history(MMPreviewSession *session, int redo)
{
    return mm_preview_frame_scene_history(session, redo);
}

static int save_scene_text(void *context, const MMMovieActorTextEdit *text, MMU32 actor, int inserted)
{
    return mm_movie_scene_text_store(context, mm_native_text_host(), text, actor, inserted);
}

static int save_scene_journal(void *context, MMPrivateArchive *archive)
{
    const MMPreviewSession *session = context;
    const MMMovieSceneJournal *journal = &session->scene_edits.journal;
    const MMMovieArchiveEditor editor = mm_private_archive_editor(archive);
    int detail;
    return mm_movie_scene_order_store(&journal->order, &journal->added_scenes, archive, mm_native_text_host(),
                                       MM_MOVIE_RETAIL_SOURCE_ID, &detail) == MM_MOVIE_SCENES_STORED &&
           (!journal->order.ready || mm_movie_archive_ensure_empty_rollcall(&editor)) &&
           mm_movie_scene_ranges_store(journal, &editor) == MM_SCENE_ARCHIVE_EDIT_OK &&
           mm_movie_scene_members_store(journal, archive, mm_native_text_host()) &&
           mm_movie_scene_actor_edits_store(journal, &editor, archive, save_scene_text) &&
           mm_movie_scene_cameras_store(journal, &editor) == MM_SCENE_ARCHIVE_EDIT_OK;
}

int mm_preview_frame_save_as(const MMPreviewSession *session, const char *destination)
{
    const MMMovieSceneJournal *journal = &session->scene_edits.journal;
    return mm_native_archive_save_copy_utf8(&session->assets, destination, (void *)session,
                                           journal->order.ready || journal->ranges.count ||
                                           journal->cameras.count || journal->poses.count ||
                                           journal->actor_tracks.count || journal->texts.count || journal->members.count ?
                                           save_scene_journal : NULL);
}

void mm_preview_frame_playback_audio(MMPreviewSession *session, const MMPreviewPlaybackAudio *audio)
{
    mm_preview_session_playback_audio(session, audio);
}

int mm_preview_frame_seek(MMPreviewSession *session, MMI32 frame)
{
    const int result = mm_preview_frame_evaluate(session, frame);
    if (result == MM_PREVIEW_LIVE_OK)
        mm_preview_session_reset_playback(session);
    return result;
}

int mm_preview_frame_apply_camera_edits(MMPreviewSession *session, const MMPreviewLiveCameraEdits *edits)
{
    MMPreviewLiveServices services;
    if (session->live.actor_view != mm_preview_frame_file_actor_view)
        return MM_PREVIEW_LIVE_SCENE;
    services = file_seek_services(session);
    return mm_preview_session_apply_camera_edits(session, edits, &services, &services);
}

int mm_preview_frame_restore_scene_view(MMPreviewSession *session, const MMMovieSceneRange *range,
                                        const MMMovieCameraJournal *cameras)
{
    MMPreviewLiveServices services;
    if (session->live.actor_view != mm_preview_frame_file_actor_view)
        return MM_PREVIEW_LIVE_SCENE;
    mm_preview_actor_diagnostics()->begin(NULL);
    services = file_seek_services(session);
    return mm_preview_session_restore_scene_view(session, range, cameras, &services);
}

static void file_scene_clear(MMPreviewSession *session, int preserve)
{
    MMPreviewLiveServices services = {0};
    services.actor_release = mm_brender_preview_actor_release;
    mm_preview_session_clear_scene(session, preserve, &services);
}

static int fetch_file_template(void *context, MMU32 type, MMU32 number, MMTemplateOwner **out)
{
    MMPreviewSession *session = context;
    *out = mm_brender_template_fetch_cached(session->cache, type, number,
                                            mm_brender_preview_file_resources()->read_template, NULL);
    return *out != NULL;
}

static int bind_file_template(void *context, void *tmpl)
{
    MMTemplateFontProvider fonts = {NULL, file_actor_font};
    fonts.context = context;
    mm_template_owner_bind_font(tmpl, &fonts, 1);
    return 1;
}

static int create_file_body(void *context, MMTemplateOwner *tmpl, MMBodyOwner **out)
{
    (void)context;
    *out = mm_brender_template_body(tmpl);
    return *out != NULL;
}

static int file_template_is_prop(void *context, void *tmpl)
{
    (void)context;
    return mm_template_owner_has_flag(tmpl, MM_TEMPLATE_PROP);
}

static MMI32 file_template_actions(void *context, void *tmpl)
{
    (void)context;
    return mm_template_owner_state(tmpl)->action_count;
}

static int file_template_cels(void *context, void *tmpl, MMU32 action, MMI32 *out)
{
    (void)context;
    return mm_brender_preview_file_resources()->renderer.cel_count(tmpl, (MMI32)action, out);
}

static int pose_file_template(void *context, void *tmpl, void *body, MMU32 action, MMU32 cel)
{
    (void)context;
    return mm_brender_preview_file_resources()->renderer.pose(tmpl, body, (MMI32)action, (MMI32)cel, NULL);
}

static void rest_file_template(void *context, MMTemplateOwner *tmpl, MMBodyOwner *body)
{
    (void)context;
    mm_brender_template_rest_pose(tmpl, body);
}

static int fetch_file_model(void *context, MMU32 type, MMU32 number, MMModelOwner **out)
{
    MMPreviewSession *session = context;
    *out = mm_brender_preview_file_model(session->cache, type, number);
    return *out != NULL;
}

static int admit_file_scene_asset(MMPreviewSession *, MMU32 type, MMU32 number, int preserve,
                                  const MMMovieSceneJournal *, const MMTag *background_override,
                                  const MMPreviewSessionPresentationHost *, MMPreviewAdmission *);

int mm_preview_frame_select_asset(MMPreviewSession *session, MMU32 type, MMU32 number, int preserve,
                                  MMPreviewAdmission *diagnostic)
{
    MMPreviewAdmission asset = {0};
    MMPreviewAdmissionServices services = {0};
    int result;
    if (type == MM_SCENE_CHUNK || type == MM_ACTOR_CHUNK || type == MM_BACKGROUND)
        return admit_file_scene_asset(session, type, number, preserve, NULL, NULL, NULL, diagnostic);
    file_actor_rendering(&session->live);
    asset.live = &session->live;
    asset.type = type;
    asset.number = number;
    asset.cache = session->running && session->assets.reader && session->cache && mm_brender_material_shade()->texture;
    services.context = session;
    services.clear = clear_file_asset;
    services.template_fetch = fetch_file_template;
    services.template_bind = bind_file_template;
    services.body_create = create_file_body;
    services.prop = file_template_is_prop;
    services.actions = file_template_actions;
    services.cels = file_template_cels;
    services.pose = pose_file_template;
    services.rest_pose = rest_file_template;
    services.model_fetch = fetch_file_model;
    if (asset.cache)
        services.action_chunks = mm_archive_reader_access(session->assets.reader);
    result = mm_preview_admit(&asset, preserve, &services);
    if (diagnostic)
        *diagnostic = asset;
    return result;
}

int mm_preview_frame_pose_asset(MMPreviewSession *session, MMU32 action, MMU32 cel)
{
    MMPreviewAdmission asset = {0};
    MMPreviewAdmissionServices services = {0};
    asset.live = &session->live;
    asset.type = session->live.status.asset_type;
    asset.number = session->live.status.asset_number;
    services.context = session;
    services.pose = pose_file_template;
    return mm_preview_admission_pose(&asset, action, cel, &services);
}

const MMPreviewLiveStatus *mm_preview_frame_asset_status(const MMPreviewSession *session)
{
    return &session->live.status;
}

int mm_preview_frame_asset_actions(const MMPreviewSession *session, const MMArchiveNameProfile *names,
                                   void *context, MMPreviewFrameActionVisit *visit)
{
    const MMResourceCopyServices *codec = session->cache ? session->cache->services.copy : NULL;
    MMArchiveReader *reader = session->assets.reader;
    MMArchiveNameProfile native = {0};
    MMChunkAccess chunks = {0};
    MMArchiveName name;
    MMU32 index, position;
    size_t bytes;
    char label[MM_STRING_UTF8_MAX + 16];
    if (!visit)
        return 0;
    if (!session->live.actions.count)
        return 1;
    if (!names && codec)
    {
        native.titles = &codec->titles;
        native.text = mm_native_text_host();
        native.unit = codec->text_unit;
        names = &native;
    }
    if (reader)
        chunks = mm_archive_reader_access(reader);
    for (index = 0; index < session->live.actions.count; ++index)
    {
        const MMPreviewLiveAction *entry = mm_preview_live_action(&session->live, index);
        name.utf8_bytes = 0;
        if (entry->has_chunk && reader && names &&
            mm_chunk_find(&chunks, MM_ACTN, entry->chunk_number, &position) == MM_CHUNK_OK)
        {
            if (!mm_archive_reader_display_name(reader, position, names, &name))
                return -1;
        }
        if (name.utf8_bytes)
        {
            bytes = (size_t)sprintf(label, "%lu: ", (unsigned long)index);
            memcpy(label + bytes, name.utf8, name.utf8_bytes);
            bytes += name.utf8_bytes;
        }
        else
            bytes = (size_t)sprintf(label, "Action %lu", (unsigned long)index);
        if (!visit(context, label, bytes, (MMI32)entry->cels))
            return 0;
    }
    return 1;
}

int mm_preview_frame_text_preview_material(MMPreviewSession *session)
{
    const MMBRenderPreviewActorResources *resources = mm_brender_preview_file_resources();
    const MMPreviewAssets *assets = &session->live.assets;
    MMMaterialOwner *material;
    if (!assets->body || !mm_template_owner_is_text(assets->tmpl))
        return 0;
    material = mm_resource_cache_fetch_owned_chunk(session->cache, MM_MATERIAL_CHUNK, 0, resources->read_material,
                                                   mm_material_owner_services());
    if (!material)
        return -1;
    mm_body_set_generic(assets->body, 0, material, resources->renderer.body);
    mm_material_owner_release(material);
    return 1;
}

static int admit_file_scene_asset(MMPreviewSession *session, MMU32 type, MMU32 number, int preserve,
                                  const MMMovieSceneJournal *journal, const MMTag *background_override,
                                  const MMPreviewSessionPresentationHost *presentation, MMPreviewAdmission *diagnostic)
{
    FileSceneActors actors;
    MMBackgroundPreviewServices background = {0};
    MMPreviewAdmissionTag replacement;
    if (journal && !mm_brender_material_shade()->texture)
        return MM_PREVIEW_ADMIT_CACHE;
    bind_file_scene_actors(&actors, session, NULL);
    mm_brender_preview_background_services(&background);
    actors.host.background = &background;
    if (background_override)
    {
        replacement.source = background_override->sid;
        replacement.type = background_override->type;
        replacement.number = background_override->number;
        actors.host.background_override = &replacement;
    }
    actors.host.presentation = presentation ? presentation : mm_preview_presentation_diagnostics();
    actors.host.diagnostic = diagnostic;
    if (journal)
        return mm_preview_session_admit_scene(session, number, preserve, journal, &actors.host);
    return mm_preview_session_inspect_asset(session, type, number, preserve, &actors.host);
}

int mm_preview_frame_admit_scene(MMPreviewSession *session, MMU32 scene, int preserve,
                                 const MMMovieSceneJournal *journal, const MMTag *background_override,
                                 const MMPreviewSessionPresentationHost *presentation, MMPreviewAdmission *diagnostic)
{
    return admit_file_scene_asset(session, MM_SCENE_CHUNK, scene, preserve, journal, background_override,
                                  presentation, diagnostic);
}

int mm_preview_frame_admit_document_scene(MMPreviewSession *session, MMU32 scene, int preserve,
                                          const MMMovieSceneJournal *journal, const MMTag *background_override,
                                          const MMPreviewSessionPresentationHost *presentation, MMPreviewAdmission *diagnostic)
{
    MMMovieSceneJournal selection = *journal;
    selection.actor_tracks = session->scene_edits.journal.actor_tracks;
    if (diagnostic)
    {
        memset(diagnostic, 0, sizeof(*diagnostic));
        diagnostic->live = &session->live;
        diagnostic->type = MM_SCENE_CHUNK;
        diagnostic->number = scene;
        diagnostic->cache = session->cache != NULL;
    }
    if (presentation && presentation->begin)
        presentation->begin();
    return mm_preview_frame_admit_scene(session, scene, preserve, &selection, background_override, presentation, diagnostic);
}

int mm_preview_frame_select_scene(MMPreviewSession *session, MMU32 number, int preserve_framing)
{
    mm_preview_session_stop_audio(session);
    return mm_preview_frame_admit_scene(session, number, preserve_framing, &session->scene_edits.journal, NULL, NULL, NULL);
}

static int read_edit_ids(MMPreviewSession *session)
{
    MMArchiveDirectoryError error;
    int result;
    if (session->edit_ids_ready)
        return 1;
    result = mm_archive_reader_movie_edit_ids(session->assets.reader, &session->edit_ids, &error);
    if (result != MM_ARCHIVE_DIRECTORY_OK)
        return result == MM_ARCHIVE_DIRECTORY_MEMORY ? -1 : 0;
    session->edit_ids_ready = 1;
    return 1;
}

int mm_preview_frame_scene_count(MMPreviewSession *session, MMU32 *count)
{
    const int result = mm_preview_session_load_playback_order(session);
    if (result == MM_PREVIEW_ADMIT_OK)
        *count = mm_preview_session_playback_order(session)->count;
    return result;
}

int mm_preview_frame_scene_at(MMPreviewSession *session, MMU32 index, MMMovieSessionScene *scene)
{
    return mm_preview_session_scene_at(session, index, scene);
}

static int editable_file_order(MMPreviewSession *session)
{
    int result;
    if (!session->assets.stored.index || !session->cache ||
        (session->live.actors.count && session->live.actor_view != mm_preview_frame_file_actor_view))
        return 0;
    result = mm_preview_session_load_playback_order(session);
    return result == MM_PREVIEW_ADMIT_OK ? 1 : result == MM_PREVIEW_ADMIT_MEMORY ? -1 : 0;
}

static int edit_file_order(MMPreviewSession *session, const MMMovieSceneOrderEdit *edit)
{
    return mm_movie_scene_edits_order(&session->scene_edits, &session->playback.directory, edit,
                                      session, apply_file_scene_edit);
}

int mm_preview_frame_insert_scene(MMPreviewSession *session, MMU32 before, const MMTag *background, MMU32 *number)
{
    MMMovieSessionGraph graph;
    MMBackgroundPreviewServices renderer;
    MMBackgroundPreviewOwner *owner = NULL;
    MMPreviewLiveScene definition;
    MMMovieSceneOrderEdit edit = {MM_MOVIE_SCENE_INSERT, 0, 0, NULL};
    MMArchiveMovieIds *ids = &session->edit_ids;
    int result = editable_file_order(session);
    if (result <= 0)
        return result;
    if (!background || background->type != MM_BACKGROUND ||
        (background->sid != 0 && background->sid != MM_MOVIE_RETAIL_SOURCE_ID) ||
        before > mm_preview_session_playback_order(session)->count)
        return 0;
    result = read_edit_ids(session);
    if (result <= 0)
        return result;
    if (ids->next_scene == 0xffffffffUL || !mm_archive_movie_ids_peek_scene(ids, &definition.number) ||
        !mm_preview_session_resolve_graph(session, background->sid, background->type, background->number, &graph))
        return 0;
    mm_brender_preview_background_services(&renderer);
    result = mm_background_preview_open(&owner, &graph, background->number, session->palette, &renderer,
                                         &session->live.actors.storage.allocator);
    if (result <= 0)
        return result;
    mm_background_preview_close(owner);
    definition.source = background->sid;
    definition.background = background->number;
    edit.before = before;
    edit.definition = &definition;
    result = edit_file_order(session, &edit);
    if (result > 0)
    {
        mm_archive_movie_ids_note_scene(ids, definition.number);
        if (number)
            *number = definition.number;
    }
    return result;
}

int mm_preview_frame_remove_scene(MMPreviewSession *session, MMU32 index)
{
    MMMovieSceneOrderEdit edit = {MM_MOVIE_SCENE_REMOVE, 0, 0, NULL};
    const int result = editable_file_order(session);
    if (result <= 0)
        return result;
    edit.index = index;
    return edit_file_order(session, &edit);
}

int mm_preview_frame_move_scene(MMPreviewSession *session, MMU32 from, MMU32 before)
{
    MMMovieSceneOrderEdit edit = {MM_MOVIE_SCENE_MOVE, 0, 0, NULL};
    const int result = editable_file_order(session);
    if (result <= 0)
        return result;
    edit.index = from;
    edit.before = before;
    return edit_file_order(session, &edit);
}

static int file_actor_name(const MMPreviewSession *session, const char *name, MMMovieActorMembership *member)
{
    const MMChunkHeader *header = mm_chunk_index_header(session->assets.stored.index);
    const MMPrivateArchiveProfile profile = mm_native_archive_profile(header->system, MM_TEXT_UTF16_LE, 0, 0);
    size_t units;
    char ansi[MM_MOVIE_ACTOR_NAME_UNITS];
    if (!name || !*name || mm_text_read_utf8(name, strlen(name), member->draft.captured.name,
                                            MM_MOVIE_ACTOR_NAME_UNITS, &units) != 1)
        return 0;
    if (profile.unit == 1 && !mm_text_ansi_from_units(mm_native_text_host(), member->draft.captured.name,
                                                      units, ansi, sizeof(ansi), 1))
        return 0;
    member->draft.captured.name_units = (MMU32)units;
    return profile.unit != 0;
}

static int prepare_new_actor(MMPreviewSession *session, const float point[3], MMMovieActorMembership *member)
{
    const MMPreviewLive *live = &session->live;
    const MMArchiveMovieIds *ids = &session->edit_ids;
    int result;
    if (!editable_file_scene(session) || !point || !mm_movie_placement_valid_position(point) ||
        (double)live->status.last - live->status.frame > 100000)
        return 0;
    result = mm_preview_session_load_playback_order(session);
    if (result != MM_PREVIEW_ADMIT_OK)
        return result == MM_PREVIEW_ADMIT_MEMORY ? -1 : 0;
    result = read_edit_ids(session);
    if (result <= 0)
        return result;
    if (ids->next_actor_chunk == 0xffffffffUL ||
        !mm_archive_movie_ids_peek_actor(ids, &member->actor.number, &member->actor.actor_id))
        return 0;
    member->actor.scene = live->status.asset_number;
    member->actor.first = live->status.frame;
    member->actor.last = live->status.last;
    memcpy(member->actor.point, point, sizeof(member->actor.point));
    member->index = live->original_actors;
    member->membership = MM_ACTOR_MEMBERSHIP_ADDED;
    return 1;
}

static int commit_new_actor(MMPreviewSession *session, const MMMovieActorMembership *member,
                             const MMMovieActorTextEdit *text, MMU32 *index)
{
    int result = text ? mm_movie_scene_edits_text(&session->scene_edits, text, member, session, apply_file_scene_edit)
                      : mm_movie_scene_edits_membership(&session->scene_edits, member, session, apply_file_scene_edit);
    if (result > 0)
    {
        mm_archive_movie_ids_note_actor(&session->edit_ids, member->actor.number, member->actor.actor_id);
        if (index)
            *index = member->index;
    }
    return result;
}

int mm_preview_frame_add_actor(MMPreviewSession *session, MMU32 template_number, const char *name,
                                const float point[3], MMU32 *index)
{
    MMMovieActorMembership member = {0};
    MMTag tag = {MM_MOVIE_RETAIL_SOURCE_ID, NULL, MM_TMPL, 0};
    MMTemplateOwner *tmpl;
    const MMTemplateState *state;
    int result = prepare_new_actor(session, point, &member);
    if (result <= 0)
        return result;
    if (!file_actor_name(session, name, &member))
        return 0;
    tag.number = template_number;
    tmpl = mm_preview_session_fetch_resource(session, &tag, mm_brender_preview_file_resources()->read_template,
                                            mm_template_owner_services());
    if (!tmpl)
        return 0;
    state = mm_template_owner_state(tmpl);
    member.draft.captured.flags = state->flags;
    member.draft.captured.angles[0] = state->x;
    member.draft.captured.angles[1] = state->y;
    member.draft.captured.angles[2] = state->z;
    mm_template_owner_release(tmpl);
    if (member.draft.captured.flags & MM_TEMPLATE_TEXT)
        return 0;
    member.actor.template_number = template_number;
    member.actor.source = MM_MOVIE_RETAIL_SOURCE_ID;
    return commit_new_actor(session, &member, NULL, index);
}

static int write_file_text_material(MMPreviewSession *session, MMPrivateArchive *archive,
                                    const MMPreviewTextActorEdit *request, const MMPreviewActor *actor,
                                    const MMMovieActorTextEdit *previous)
{
    const MMBRenderPreviewActorResources *resources = mm_brender_preview_file_resources();
    const MMArchiveWriter writer = mm_private_archive_writer(archive);
    MMMaterialOwner *material;
    MMMaterialAppearance current;
    const MMMaterialAppearance *appearance = request->appearance;
    MMU32 number;
    int result;
    if (!request->material && !request->appearance)
        return mm_private_archive_copy(previous->file, archive, MM_MATERIAL_CHUNK, 0, 0, &number) && number == 0;
    if (request->material)
        material = mm_preview_session_fetch_resource(session, request->material, resources->read_material,
                                                     mm_material_owner_services());
    else if (actor)
    {
        int custom;
        material = mm_brender_body_material(resources->body, actor->body, 0, &custom);
        if (custom)
            return 0;
        if (material)
            mm_material_owner_retain(material);
    }
    else
        material = mm_brender_preview_file_text_material();
    if (!material)
        return 0;
    if (!appearance)
    {
        mm_material_owner_read_view(material, &current);
        appearance = &current;
    }
    result = mm_material_owner_write_view(material, &writer, MM_MATERIAL_CHUNK, &number, appearance);
    mm_material_owner_release(material);
    return result && number == 0;
}

static MMPrivateArchive *file_text_draft(MMPreviewSession *session, const MMPreviewTextActorEdit *request,
                                         const MMTextDescriptor *descriptor, const MMPreviewActor *actor,
                                         const MMMovieActorTextEdit *previous, MMMovieActorTextEdit *text)
{
    const MMPrivateArchiveProfile profile = mm_native_archive_profile(MM_TEXT_WINDOWS, MM_TEXT_UTF16_LE, 0, 0);
    const unsigned char *character = (const unsigned char *)text->name.legacy;
    MMFontOwner *font = file_actor_font(session, &descriptor->font);
    MMPrivateArchive *archive;
    MMI32 glyphs;
    if (!font)
        return NULL;
    glyphs = mm_font_owner_metrics(font)->count;
    mm_font_owner_release(font);
    for (; *character; ++character)
        if (*character >= glyphs)
            return NULL;
    archive = mm_native_private_archive_temporary(&profile);
    if (!archive)
        return NULL;
    text->custom_material = request->material || request->appearance || (previous && previous->custom_material);
    if (!mm_private_archive_write_text_draft(archive, &text->name, descriptor) ||
        (text->custom_material && !write_file_text_material(session, archive, request, actor, previous)))
    {
        mm_private_archive_close(archive);
        return NULL;
    }
    return archive;
}

static int valid_file_text(const MMPreviewTextActorEdit *request, MMTextAuthorName *name)
{
    return request && request->shape >= 0 && request->shape < MM_TEXT_SHAPE_COUNT &&
           (!request->font || request->font->type == MM_FONT_TYPE) &&
           (!request->material || request->material->type == MM_MATERIAL_CHUNK) &&
           (!request->appearance || mm_material_appearance_valid(request->appearance)) &&
           mm_text_author_prepare_name(request->utf8, name) == MM_TEXT_NAME_OK;
}

int mm_preview_frame_add_text_actor(MMPreviewSession *session, const MMPreviewTextActorEdit *request,
                                    const float point[3], MMU32 *index)
{
    MMMovieActorMembership member = {0};
    MMMovieActorTextEdit text = {0};
    MMTextDescriptor descriptor;
    int result;
    if (!valid_file_text(request, &text.name) || !request->font || request->font->sid != MM_MOVIE_RETAIL_SOURCE_ID)
        return 0;
    result = prepare_new_actor(session, point, &member);
    if (result <= 0)
        return result;
    descriptor.shape = request->shape;
    descriptor.font = *request->font;
    descriptor.font.cache = NULL;
    text.scene = member.actor.scene;
    text.actor = member.actor.number;
    text.retail_font = 1;
    member.draft.captured.flags = MM_TEMPLATE_TEXT;
    text.file = file_text_draft(session, request, &descriptor, NULL, NULL, &text);
    if (!text.file)
        return 0;
    result = commit_new_actor(session, &member, &text, index);
    mm_private_archive_close(text.file);
    return result;
}

int mm_preview_frame_replace_actor_text(MMPreviewSession *session, MMU32 index, const MMPreviewTextActorEdit *request)
{
    const MMPreviewLive *live = &session->live;
    const MMPreviewActor *actor;
    const MMMovieActorTextEdit *previous;
    MMMovieActorTextEdit text = {0};
    MMPreviewActorText current;
    MMTextDescriptor descriptor = {0};
    int result;
    if (!editable_file_scene(session) || index >= live->original_actors || !valid_file_text(request, &text.name))
        return 0;
    actor = mm_preview_live_actor_view(live, index);
    if (!actor || !actor->body || !mm_preview_actor_text(actor, &current))
        return 0;
    descriptor.shape = request->shape;
    descriptor.font.type = MM_FONT_TYPE;
    descriptor.font.sid = current.font_source;
    descriptor.font.number = current.font_number;
    if (request->font && (request->font->sid != current.font_source || request->font->number != current.font_number))
    {
        if (request->font->sid != MM_MOVIE_RETAIL_SOURCE_ID)
            return 0;
        descriptor.font.sid = request->font->sid;
        descriptor.font.number = request->font->number;
    }
    if (!request->material && !request->appearance && descriptor.shape == current.shape &&
        descriptor.font.sid == current.font_source && descriptor.font.number == current.font_number &&
        mm_string_value_equal(&current.name, text.name.legacy, (MMI32)strlen(text.name.legacy)))
        return 1;
    text.scene = live->status.asset_number;
    text.actor = actor->number;
    text.retail_font = descriptor.font.sid == MM_MOVIE_RETAIL_SOURCE_ID;
    previous = mm_movie_text_journal_find(&session->scene_edits.journal.texts, text.scene, text.actor);
    text.file = file_text_draft(session, request, &descriptor, actor, previous, &text);
    if (!text.file)
        return 0;
    result = mm_movie_scene_edits_text(&session->scene_edits, &text, NULL, session, apply_file_scene_edit);
    mm_private_archive_close(text.file);
    return result;
}

static int file_playback_select(void *context, MMI32 index, MMU32 scene, int continuing)
{
    MMPreviewSession *session = context;
    (void)index;
    return mm_preview_frame_admit_scene(session, scene, continuing, &session->scene_edits.journal, NULL, NULL, NULL);
}

int mm_preview_frame_playback_select(MMPreviewSession *session, MMI32 scene)
{
    return mm_preview_session_playback_select(session, scene, session, file_playback_select);
}

static int file_playback_seek(void *context, MMI32 frame)
{
    return mm_preview_frame_evaluate(context, frame) == MM_PREVIEW_LIVE_OK;
}

static int file_playback_present_outgoing(void *context)
{
    MMPreviewView view = {0};
    MMPreviewOwnedFrame frame = {0};
    int status;
    view.width = MM_CAPTION_WIDTH;
    view.height = MM_CAPTION_HEIGHT;
    view.vertical_fov = 45;
    view.zoom = 1;
    view.object = -1;
    view.authored = view.output_resolution = view.fit_depth = 1;
    status = mm_preview_frame_render_owned(context, &view, &frame, 0, NULL);
    mm_preview_owned_frame_clear(&frame);
    return status == MM_PREVIEW_OK;
}

int mm_preview_frame_playback_update(MMPreviewSession *session, int playing, int loop_scene, double elapsed,
                                     int click, MMPolledMovieResult *result)
{
    MMPreviewPlaybackHost host = {0};
    if (session->live.actor_view != mm_preview_frame_file_actor_view)
    {
        if (result)
            memset(result, 0, sizeof(*result));
        return MM_POLLED_MOVIE_INVALID;
    }
    host.context = session;
    host.seek_frame = file_playback_seek;
    host.select_scene = file_playback_select;
    host.present_outgoing = file_playback_present_outgoing;
    host.palette = mm_preview_frame_movie_palette(session);
    return mm_preview_session_playback_update(session, playing, loop_scene, elapsed, click, &host, result);
}

/* Match the float overloads previously used by the C++ adapter. */
#ifdef _MSC_VER
#define PREVIEW_FLOAT_MATH(name) name##f
#else
#define PREVIEW_FLOAT_MATH(name) __builtin_##name##f
#endif
static float preview_sin(float x) { return PREVIEW_FLOAT_MATH(sin)(x); }
static float preview_cos(float x) { return PREVIEW_FLOAT_MATH(cos)(x); }
static float preview_tan(float x) { return PREVIEW_FLOAT_MATH(tan)(x); }
static float preview_sqrt(float x) { return PREVIEW_FLOAT_MATH(sqrt)(x); }
static float preview_asin(float x) { return PREVIEW_FLOAT_MATH(asin)(x); }
static float preview_atan(float x) { return PREVIEW_FLOAT_MATH(atan)(x); }
static float preview_atan2(float y, float x) { return PREVIEW_FLOAT_MATH(atan2)(y, x); }
static float preview_fmod(float x, float y) { return PREVIEW_FLOAT_MATH(fmod)(x, y); }
static float scalar_float(MMI32 value) { return BrScalarToFloat(value); }
static MMI32 scalar(float value) { return BrFloatToScalar(value); }
static MMI32 scalar_double(double value) { return BrFloatToScalar(value); }
static unsigned short angle(float value) { return BR_ANGLE_DEG(value); }

static const MMPreviewMath preview_math = {
    preview_sin, preview_cos, preview_tan, preview_sqrt, preview_asin, preview_atan2, preview_fmod,
    scalar_float, scalar, scalar_double, angle
};

typedef struct PreviewFrame
{
    const MMPreviewFrameOutput *output;
    unsigned char *index_plane;
    MMBodyGeometryServices geometry;
    br_camera camera;
} PreviewFrame;

static void *attach_camera(void *context, void *world, const MMPreviewCamera *source)
{
    PreviewFrame *frame = (PreviewFrame *)context;
    return mm_brender_preview_camera(world, &frame->camera, source);
}

static void submit_triangle(void *context, const BrRasterTriangle *triangle)
{
    const MMPreviewFrameHost *host = ((PreviewFrame *)context)->output->host;
    host->triangle(host->context, triangle);
}

static int raster_begin(void *context, const MMPreviewProjection *projection, const unsigned char *palette,
                        int opaque, MMU32 width, MMU32 height)
{
    const MMPreviewFrameHost *host = ((PreviewFrame *)context)->output->host;
    if (!host->raster_begin(host->context, projection, palette, opaque, width, height))
        return 0;
    BrZbSetTriangleSink(submit_triangle, context);
    return 1;
}

static void sink_off(void *context)
{
    (void)context;
    BrZbSetTriangleSink(NULL, NULL);
}

static int healthy(void *context)
{
    const MMPreviewFrameOutput *output = ((PreviewFrame *)context)->output;
    const MMPreviewFrameHost *host = output ? output->host : NULL;
    return !host || !host->healthy || host->healthy(host->context);
}

static int raster_end(void *context, const MMPreviewBuffer *buffers)
{
    const MMPreviewFrameHost *host = ((PreviewFrame *)context)->output->host;
    return host->raster_end(host->context, buffers);
}

static const unsigned char *raster_rgba(void *context)
{
    const MMPreviewFrameHost *host = ((PreviewFrame *)context)->output->host;
    return host->raster_rgba(host->context);
}

static int pixels(void *context, MMU32 width, MMU32 height, int depth, unsigned char **rgba, float **distances)
{
    const MMPreviewFrameOutput *output = ((PreviewFrame *)context)->output;
    return output->pixels(output->context, width, height, depth, rgba, distances);
}

static unsigned char *indices(void *context, MMU32 width, MMU32 height)
{
    PreviewFrame *frame = context;
    const MMPreviewFrameOutput *output = frame->output;
    frame->index_plane = output->indices ? output->indices(output->context, width, height) :
                                           (unsigned char *)malloc((size_t)width * height);
    return frame->index_plane;
}

static void bind_frame(MMPreviewRenderServices *services, PreviewFrame *frame, const MMPreviewSession *session)
{
    mm_brender_preview_services(services);
    services->context = frame;
    services->movie = mm_archive_reader_movie(session->assets.reader);
    services->live = &session->live;
    mm_brender_body_geometry_services(&frame->geometry);
    services->body_geometry = &frame->geometry;
    services->base_palette = session->palette;
    services->only_object = -1;
    services->math = preview_math;
    services->camera = attach_camera;
    services->sink_off = sink_off;
    services->renderer_ok = healthy;
}

static MMU32 caption_colour(const void *context, MMU32 colour)
{
    return mm_preview_frame_presentation_colour(context, colour);
}

int mm_preview_frame_paint_captions(MMPreviewSession *session, MMPreviewImage *image, int authored,
                                    const MMU32 *hidden, int edit_draft, const MMCaptionFonts *fonts)
{
    MMCaptionOutput output = {0};
    MMCaptionScenePaint paint;
    const size_t pixels = (size_t)image->width * image->height;
    MMU32 covered = image->covered;
    int status;
    output.rgba = image->rgba;
    output.rgba_bytes = pixels * 4;
    output.width = image->width;
    output.height = image->height;
    output.camera = &image->scene_camera;
    output.view = &image->projection;
    output.depth = image->depth;
    output.depth_count = image->depth ? pixels : 0;
    output.covered = &covered;
    output.authored = authored;
    paint.fonts = fonts ? fonts : &session->caption_fonts;
    paint.rasters = &session->caption_rasters;
    paint.palette = session;
    paint.colour = caption_colour;
    status = mm_caption_scene_paint(&session->captions, session->live.status.frame, hidden, edit_draft, &output, &paint);
    if (!authored && !status)
        image->covered = covered;
    return status;
}

static int movie_view(const MMPreviewSession *session, const MMPreviewView *view, const MMPreviewFrameOptions *options)
{
    const MMPreviewSessionPlayback *playback = &session->playback;
    const MMMovieSceneOrder *order = mm_preview_session_playback_order(session);
    const MMMovieSceneSlot *rows = mm_movie_scene_order_data(order);
    return view->authored && !view->free_camera && !view->display && !options->isolated_bounds &&
           options->only_object < 0 && playback->selected >= 0 && (MMU32)playback->selected < order->count &&
           session->live.publication.phase == MM_MOVIE_FRAME_COMMITTED &&
           (playback->presentation.clock.transition ||
            mm_graphics_movie_transition(rows[playback->selected].scene.transition).duration_ms > 0);
}

int mm_preview_frame_present_movie(MMPreviewSession *session, MMPreviewImage *image, const unsigned char *indices)
{
    MMPreviewSessionPlayback *playback = &session->playback;
    MMPixelSurface surface;
    surface.pixels = image->rgba;
    surface.width = (MMI32)image->width;
    surface.height = (MMI32)image->height;
    surface.pitch = surface.width * 4;
    surface.depth = 32;
    if (!mm_graphics_movie_frames_present(&playback->presentation.frames, &playback->presentation.clock, playback->selected, &surface,
                                           indices, indices ? (size_t)image->width * image->height : 0))
        return MM_PREVIEW_MEMORY;
    playback->presented_frame = session->live.publication.frame;
    return MM_PREVIEW_OK;
}

int mm_preview_frame_render(MMPreviewSession *session, const MMPreviewView *view, const MMPreviewFrameOptions *options,
                            MMPreviewImage *image, const MMPreviewFrameOutput *output)
{
    PreviewFrame frame = {0};
    MMPreviewRenderServices services = {0};
    MMBackgroundLightRig rig;
    const int deferred = output->host && output->host->defer_presentation;
    const int movie = !deferred && movie_view(session, view, options);
    int result;
    frame.output = output;
    bind_frame(&services, &frame, session);
    services.only_object = options->only_object;
    services.object_corners = options->object_corners;
    services.object_corners_valid = options->object_corners_valid;
    services.output = pixels;
    if (output->indices || (movie && mm_graphics_movie_frames_has_palette(&session->playback.presentation.frames)))
        services.palette_indices = indices;
    if (view->rasterizer)
    {
        const MMPreviewFrameHost *host = output->host;
        if (!host || !host->raster_begin || !host->triangle || !host->raster_end || !host->raster_rgba)
            return MM_PREVIEW_INVALID;
        services.raster_begin = raster_begin;
        services.raster_end = raster_end;
        services.raster_rgba = raster_rgba;
    }
    if (options->lights)
    {
        result = mm_preview_prepare_lights(options->lights->values, options->lights->count,
                                          session->live.assets.background != NULL, &rig, &services);
        if (result != MM_PREVIEW_OK)
            return result;
        services.light_override = &rig;
    }
    if (output->begin)
        output->begin(output->context);
    if (output->host && output->host->begin)
        output->host->begin(output->host->context);
    if (options->isolated_bounds)
        return mm_preview_render_isolated(view, &session->orbit, options->isolated_object, options->isolated_bounds,
                                          options->crop, options->content_rect, image, &services);
    result = mm_preview_render(view, &session->orbit, image, &services);
    if (result == MM_PREVIEW_OK && !deferred && options->only_object < 0 && session->captions.count &&
        session->caption_fonts.face)
    {
        const int status = mm_preview_frame_paint_captions(session, image, view->authored, NULL, 0, NULL);
        if (status)
            result = status == MM_CAPTION_RUNS_MEMORY ? MM_PREVIEW_MEMORY : MM_PREVIEW_HOST;
    }
    if (result == MM_PREVIEW_OK && movie)
        result = mm_preview_frame_present_movie(session, image, frame.index_plane);
    if (!output->indices)
        free(frame.index_plane);
    return result;
}

typedef struct FileIsolatedActor
{
    MMPreviewSession *session;
    MMI32 object;
    MMPreviewIsolatedFrame *frame;
    MMBRenderPreviewActor binding;
    MMPreviewActorServices services;
    MMPreviewIsolatedView view;
} FileIsolatedActor;

static int render_isolated_actor(void *context, const float corners[24], int crop)
{
    const FileIsolatedActor *actor = context;
    MMPreviewIsolatedFrame *frame = actor->frame;
    MMPreviewFrameOptions options = *frame->options;
    options.isolated_object = actor->object;
    options.isolated_bounds = corners;
    options.crop = crop;
    frame->render_status = mm_preview_frame_render(actor->session, frame->view, &options, frame->image, frame->output);
    return frame->render_status == MM_PREVIEW_OK;
}

static MMPreviewActor *bind_isolated_actor(FileIsolatedActor *render, MMPreviewSession *session, MMI32 object,
                                           MMPreviewIsolatedFrame *frame, void (*diagnostic)(void *, int))
{
    MMPreviewActor *actor = object < 0 ? NULL : file_live_actor(session, (MMU32)object);
    frame->render_status = MM_PREVIEW_OK;
    if (!actor || !actor->state.onStage)
        return NULL;
    render->session = session;
    render->object = object;
    render->frame = frame;
    bind_actor_services(session, actor, diagnostic, &render->binding, &render->services);
    render->view.context = render;
    render->view.geometry = &render->binding.resources->body->geometry;
    render->view.model_bounds = mm_brender_body_model_bounds;
    render->view.render = render_isolated_actor;
    return actor;
}

int mm_preview_frame_render_actor_action(MMPreviewSession *session, MMI32 object, MMI32 action, MMI32 cel,
                                         float clip[24], int *clip_valid, MMPreviewIsolatedFrame *frame,
                                         void (*diagnostic)(void *, int))
{
    FileIsolatedActor render;
    MMPreviewActor *actor = bind_isolated_actor(&render, session, object, frame, diagnostic);
    MMI32 count;
    if (!actor)
        return MM_PREVIEW_ISOLATED_NO_ACTOR;
    count = mm_preview_actor_action_cels(actor, action, render.binding.resources->renderer.cel_count);
    return mm_preview_actor_action_render(actor, action, cel, count, clip, clip_valid, &render.services, &render.view);
}

int mm_preview_frame_render_actor_costumes(MMPreviewSession *session, MMI32 object, MMI32 set,
                                           const MMPreviewCostumeEdits *edits, MMPreviewIsolatedFrame *frame,
                                           void (*diagnostic)(void *, int))
{
    FileIsolatedActor render;
    MMPreviewActor *actor = bind_isolated_actor(&render, session, object, frame, diagnostic);
    MMPreviewCostumeCatalog catalog;
    if (!actor)
        return MM_PREVIEW_ISOLATED_NO_ACTOR;
    catalog = mm_brender_preview_actor_costumes(render.binding.resources);
    return mm_preview_actor_costume_render(actor, set, edits, &catalog, &render.services, &render.view);
}

void mm_preview_owned_frame_clear(MMPreviewOwnedFrame *frame)
{
    free(frame->image.rgba);
    free(frame->image.depth);
    free(frame->indices);
    memset(frame, 0, sizeof(*frame));
}

int mm_preview_owned_frame_allocate(MMPreviewOwnedFrame *frame, MMU32 width, MMU32 height, int depth)
{
    MMPreviewOwnedFrame candidate = {0};
    size_t pixels, i;
    if (!width || !height || width > MM_PREVIEW_MAX_DIMENSION || height > MM_PREVIEW_MAX_DIMENSION)
        return 0;
    pixels = (size_t)width * height;
    candidate.image.rgba = (unsigned char *)calloc(pixels, 4);
    if (!candidate.image.rgba)
        return 0;
    if (depth)
    {
        candidate.image.depth = (float *)malloc(pixels * sizeof(float));
        if (!candidate.image.depth)
        {
            mm_preview_owned_frame_clear(&candidate);
            return 0;
        }
        for (i = 0; i < pixels; ++i)
            candidate.image.depth[i] = (float)HUGE_VAL;
    }
    candidate.image.width = width;
    candidate.image.height = height;
    mm_preview_owned_frame_clear(frame);
    *frame = candidate;
    return 1;
}

int mm_preview_owned_frame_reduce(MMPreviewOwnedFrame *frame, MMU32 width, MMU32 height, MMU32 scale)
{
    size_t pixels = (size_t)frame->image.width * frame->image.height;
    if (frame->image.width != width || frame->image.height != height ||
        !mm_preview_reduce_image(&frame->image, pixels * 4, frame->image.depth ? pixels : 0, scale, (float)HUGE_VAL))
        return 0;
    free(frame->indices);
    frame->indices = NULL;
    return 1;
}

static int owned_pixels(void *context, MMU32 width, MMU32 height, int depth, unsigned char **rgba, float **distances)
{
    MMPreviewOwnedFrame *frame = (MMPreviewOwnedFrame *)context;
    if (!mm_preview_owned_frame_allocate(frame, width, height, depth))
        return 0;
    *rgba = frame->image.rgba;
    *distances = frame->image.depth;
    return 1;
}

static unsigned char *owned_indices(void *context, MMU32 width, MMU32 height)
{
    MMPreviewOwnedFrame *frame = (MMPreviewOwnedFrame *)context;
    frame->indices = (unsigned char *)malloc((size_t)width * height);
    return frame->indices;
}

typedef struct OwnedIsolatedRender
{
    MMPreviewFrameOptions options;
    MMPreviewFrameOutput output;
    MMPreviewImage image;
    MMPreviewIsolatedFrame render;
} OwnedIsolatedRender;

static void begin_owned_isolated(OwnedIsolatedRender *owned, MMPreviewOwnedIsolatedFrame *request)
{
    mm_preview_owned_frame_clear(request->frame);
    memset(request->content_rect, 0, sizeof(request->content_rect));
    owned->options.only_object = -1;
    owned->options.content_rect = request->content_rect;
    owned->output.host = request->host;
    owned->output.context = request->frame;
    owned->output.pixels = owned_pixels;
    owned->render.view = request->view;
    owned->render.options = &owned->options;
    owned->render.image = &owned->image;
    owned->render.output = &owned->output;
}

static void finish_owned_isolated(OwnedIsolatedRender *owned, MMPreviewOwnedIsolatedFrame *request, int success)
{
    request->render_status = owned->render.render_status;
    if (success)
        request->frame->image = owned->image;
    else
        mm_preview_owned_frame_clear(request->frame);
}

int mm_preview_frame_render_owned_action(MMPreviewSession *session, MMI32 object, MMI32 action, MMI32 cel,
                                         float clip[24], int *clip_valid, MMPreviewOwnedIsolatedFrame *request)
{
    OwnedIsolatedRender owned = {0};
    int result;
    begin_owned_isolated(&owned, request);
    result = mm_preview_frame_render_actor_action(session, object, action, cel, clip, clip_valid, &owned.render,
                                                 request->diagnostic);
    finish_owned_isolated(&owned, request, result == MM_PREVIEW_ACTION_OK);
    return result;
}

int mm_preview_frame_render_owned_costumes(MMPreviewSession *session, MMI32 object, MMI32 set,
                                           const MMPreviewCostumeEdits *edits, MMPreviewOwnedIsolatedFrame *request)
{
    OwnedIsolatedRender owned = {0};
    int result;
    begin_owned_isolated(&owned, request);
    result = mm_preview_frame_render_actor_costumes(session, object, set, edits, &owned.render, request->diagnostic);
    finish_owned_isolated(&owned, request, result == MM_PREVIEW_COSTUME_OK);
    return result;
}

static int render_owned(MMPreviewSession *session, const MMPreviewView *view, MMPreviewOwnedFrame *frame,
                        int include_indices, const MMPreviewFrameLights *lights, const MMPreviewFrameHost *host)
{
    MMPreviewFrameOptions options = {0};
    MMPreviewFrameOutput output = {0};
    MMPreviewImage image = {0};
    int status;
    mm_preview_owned_frame_clear(frame);
    options.only_object = -1;
    options.lights = lights;
    output.host = host;
    output.context = frame;
    output.pixels = owned_pixels;
    if (include_indices)
        output.indices = owned_indices;
    status = mm_preview_frame_render(session, view, &options, &image, &output);
    if (status == MM_PREVIEW_OK)
        frame->image = image;
    else
        mm_preview_owned_frame_clear(frame);
    return status;
}

int mm_preview_frame_render_owned(MMPreviewSession *session, const MMPreviewView *view, MMPreviewOwnedFrame *frame,
                                  int include_indices, const MMPreviewFrameHost *host)
{
    return render_owned(session, view, frame, include_indices, NULL, host);
}

int mm_preview_frame_render_owned_lights(MMPreviewSession *session, const MMPreviewView *view, MMPreviewOwnedFrame *frame,
                                         const MMPreviewFrameLights *lights, const MMPreviewFrameHost *host)
{
    return render_owned(session, view, frame, 0, lights, host);
}

static unsigned char *thumbnail_pixels(void *context, MMU32 width, MMU32 height)
{
    MMPreviewOwnedFrame *frame = context;
    return mm_preview_owned_frame_allocate(frame, width, height, 0) ? frame->image.rgba : NULL;
}

int mm_preview_frame_scene_thumbnail(const MMPreviewSession *session, MMU32 type, MMU32 number,
                                     MMPreviewOwnedFrame *frame, void (*begin)(void))
{
    mm_preview_owned_frame_clear(frame);
    return mm_preview_session_thumbnail(session, type, number, begin, frame, thumbnail_pixels);
}

int mm_preview_frame_actor_bounds(const MMPreviewSession *session, MMI32 object, MMPreviewFrameBounds *bounds)
{
    const MMPreviewActor *actor = ready_actor_view(session, object);
    if (!bounds)
        return 0;
    memset(bounds, 0, sizeof(*bounds));
    if (!actor)
        return 0;
    bounds->valid = mm_preview_actor_bounds(actor, bounds->corners,
        &mm_brender_preview_file_resources()->body->geometry, scalar_float);
    if (bounds->valid)
        bounds->colour = mm_pixel_rgb(presentation_palette(session) + MM_ACTOR_HIGHLIGHT_NORMAL * 4);
    return 1;
}

int mm_preview_frame_pick(const MMPreviewSession *session, const MMPreviewProjection *projection, int authored,
                          int output_resolution, MMU32 width, MMU32 height, MMI32 x, MMI32 y, MMI32 *object,
                          float *distance, void *context, int (*renderer_healthy)(void *))
{
    MMPreviewFrameHost host = {0};
    MMPreviewFrameOutput output = {0};
    PreviewFrame frame = {0};
    MMPreviewRenderServices render = {0};
    MMPreviewPickServices pick = {0};
    host.context = context;
    host.healthy = renderer_healthy;
    output.host = &host;
    frame.output = &output;
    bind_frame(&render, &frame, session);
    pick.render = &render;
    mm_brender_preview_pick_services(&pick);
    return mm_preview_pick(projection, authored, output_resolution, width, height, x, y, object, distance, &pick);
}

int mm_preview_frame_match_camera(MMPreviewSession *session, float aspect, MMPreviewCameraPose *pose)
{
    PreviewFrame frame = {0};
    MMPreviewRenderServices services = {0};
    bind_frame(&services, &frame, session);
    return mm_preview_camera_match(aspect, &session->orbit, pose, &services, preview_atan);
}

int mm_preview_frame_pan(MMPreviewSession *session, const MMPreviewView *view, float right, float up)
{
    return mm_preview_orbit_pan(view, right, up, &session->orbit, session->live.status.ready, &preview_math);
}

int mm_preview_frame_placement(const MMPreviewSession *session, float point[3])
{
    const MMBackgroundPreviewOwner *background = session->live.assets.background;
    const MMActorPoint *placement;
    MMI32 place[3];
    if (!background)
        return 0;
    placement = &mm_background_preview_state(background)->camera.data.place;
    place[0] = placement->dxr;
    place[1] = placement->dyr;
    place[2] = placement->dzr;
    return mm_preview_camera_placement(session->live.status.ready, place, point, &preview_math);
}

int mm_preview_frame_next_placement(MMPreviewSession *session, float point[3])
{
    MMBackgroundPreviewOwner *background = session->live.assets.background;
    return session->live.status.ready && background && mm_background_preview_next_place(background, point);
}

void mm_preview_frame_reuse_placement(MMPreviewSession *session)
{
    MMBackgroundPreviewOwner *background = session->live.assets.background;
    if (background)
        mm_background_preview_reuse_placement(background);
}
