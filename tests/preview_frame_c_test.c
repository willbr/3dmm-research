#include "asset_resources.h"
#include "mm/actor_animation.h"
#include "mm/actor_persistence.h"
#include "mm/background_preview.h"
#include "mm/body_create.h"
#include "mm/material_resource.h"
#include "mm/model_resource.h"
#include "mm/native_diagnostics.h"
#include "mm/preview_actor.h"
#include "mm/preview_frame.h"
#include "mm/preview_diagnostic_services.h"
#include "mm/preview_issue.h"
#include "mm/preview_pick.h"
#include "mm/preview_session.h"
#include "mm/scene_data.h"
#include "mm/scene_events.h"
#include "mm/template_runtime.h"
#include "mm/text_resource.h"
#include "mm/texture_resource.h"
#include "renderer_runtime.h"
#ifdef MM_PREVIEW_TEST_SDL_AUDIO
#include "sdl_movie_audio.h"
#include <SDL3/SDL.h>
#endif
#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(test) do { \
    if (!(test)) { fprintf(stderr, "line %d: %s\n", __LINE__, #test); goto done; } \
} while (0)

typedef struct PreviewHost
{
    MMPreviewSession *session;
    MMPreviewSessionServices services;
    MMNativeArchiveInput movie;
    const void *current_shade;
    int saw_staged_shade;
} PreviewHost;

static void begin(void *context) { (void)context; }
static int healthy(void *context) { (void)context; return 1; }

static int report(void *context, int code, const MMChunkEntry *entry)
{
    (void)context;
    (void)entry;
    fprintf(stderr, "Preview session error %d\n", code);
    return 1;
}

static int issue_results(void)
{
    MMPreviewSession session = {0};
    MMPreviewIssue issue = {0};
    MMChunkEntry entry = {0};
    const MMPreviewFrameActorDiagnostics *actor = mm_preview_actor_diagnostics();
    const MMPreviewSessionPresentationHost *presentation = mm_preview_presentation_diagnostics();
    MMI32 native_error;
    int result = 0;

    session.has_missing_resource = 1;
    session.missing_resource.sid = -5;
    session.missing_resource.type = MM_TMPL;
    session.missing_resource.number = 17;
    CHECK(!mm_preview_issue_actor_membership_result(&session, 0, &issue));
    CHECK(issue.code == MM_PREVIEW_ISSUE_DECODE_FAILED &&
          !strcmp(issue.message, "Missing source -5: TMPL / 00000011. Add the content archive for this source."));

    memset(&issue, 0, sizeof(issue));
    issue.existing_error = 1;
    CHECK(!mm_preview_issue_camera_edit_result(&session, MM_PREVIEW_LIVE_CAMERA, &issue));
    CHECK(!issue.clear_error && issue.code == MM_PREVIEW_ISSUE_NONE && !issue.message);
    session.live.status.ready = 1;
    CHECK(!mm_preview_issue_frame_evaluation(&session, MM_PREVIEW_LIVE_MEMORY, &issue));
    CHECK(!session.live.status.ready && issue.code == MM_PREVIEW_ISSUE_OUT_OF_MEMORY);

    memset(&issue, 0, sizeof(issue));
    entry.type = MM_TMPL;
    entry.number = 17;
    CHECK(!mm_preview_issue_session_result(MM_PREVIEW_SESSION_BUDGET_LIMIT, &entry, 0, &issue));
    CHECK(issue.code == MM_PREVIEW_ISSUE_RESOURCE_LIMIT && issue.has_chunk &&
          issue.type == entry.type && issue.number == entry.number);

    actor->begin(&session);
    CHECK(actor->healthy(&session));
    actor->timeline(&session, MM_ACTOR_UNKNOWN_EVENT);
    mm_preview_report_missing_font();
#ifdef MM_PREVIEW_DIAGNOSTIC_ASSERTIONS
    CHECK(!actor->healthy(&session));
    CHECK(!strcmp(mm_native_diagnostics_assertion(), "Unknown event type"));
#else
    CHECK(actor->healthy(&session));
#endif
    actor->timeline(&session, MM_ACTOR_LIFETIME_INCOMPLETE);
    presentation->begin();
    presentation->bad_string(&session);
    CHECK(actor->healthy(&session));
    CHECK(mm_native_diagnostics_pop(&native_error) && native_error == MM_PREVIEW_ERROR_STRING_READ);
    CHECK(mm_native_diagnostics_pop(&native_error) && native_error == MM_PREVIEW_ERROR_ACTOR_LIFETIME);
    CHECK(!mm_native_diagnostics_pop(&native_error));
    result = 1;
done:
    return result;
}

static int prepare_movie(PreviewHost *host, const char *path)
{
    return mm_preview_archive_open(&host->services.archives, path, strlen(path), &host->movie) ==
           MM_PREVIEW_SESSION_OK;
}

static int counted_archive_path(const char *path)
{
    MMNativeArchiveInput input = {0};
    MMArchiveReader *reader;
    const size_t bytes = strlen(path);
    char *counted = malloc(bytes + 1);
    int result = 0;
    CHECK(counted);
    memcpy(counted, path, bytes);
    counted[bytes] = '!';
    CHECK(mm_preview_archive_open(NULL, counted, bytes, &input) == MM_PREVIEW_SESSION_OK);
    reader = input.reader;
    CHECK(reader);
    CHECK(mm_preview_archive_open(NULL, path, bytes + 1, &input) == MM_PREVIEW_SESSION_ARCHIVE_PATH);
    CHECK(mm_preview_archive_open(NULL, counted, bytes + 1, &input) == MM_PREVIEW_SESSION_ARCHIVE_OPEN);
    CHECK(input.reader == reader);
    result = 1;
done:
    mm_native_archive_input_close(&input);
    free(counted);
    return result;
}

static int owned_file_session(const char *movie, const char *resources, const char *backgrounds, const char *templates)
{
    MMPreviewSession *session = NULL, *other = NULL;
    char host_runtime = 0;
    MMMovieSessionScene scene;
    MMChunkAccess chunks;
    MMU32 actor;
    int result = 0;
    CHECK(mm_preview_frame_file_open(movie, "", &session) == MM_PREVIEW_SESSION_ARCHIVE_PATH && !session);
    CHECK(mm_brender_runtime_open(&host_runtime, NULL));
    CHECK(mm_preview_frame_file_open(movie, resources, &session) == MM_PREVIEW_SESSION_RUNTIME && !session);
    mm_brender_runtime_close(&host_runtime);
    CHECK(mm_preview_frame_file_open(movie, resources, &session) == MM_PREVIEW_SESSION_OK);
    CHECK(session->running && mm_preview_session_load_playback_order(session) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_file_mount(session, MM_MOVIE_RETAIL_SOURCE_ID, backgrounds) == MM_PREVIEW_SESSION_OK);
    chunks = mm_archive_reader_access(session->assets.reader);
    CHECK(mm_preview_session_scene_at(session, 0, &scene) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_chunk_link_number(&chunks, MM_SCENE_CHUNK, scene.number, 0, MM_ACTOR_CHUNK, &actor) == MM_CHUNK_OK);
    CHECK(mm_preview_frame_select_asset(session, MM_ACTOR_CHUNK, actor, 0, NULL) == MM_PREVIEW_ADMIT_ACTOR_LOAD);
    CHECK(session->has_missing_resource && session->missing_resource.type == MM_TMPL && !session->live.status.ready);
    CHECK(mm_preview_frame_file_mount(session, MM_MOVIE_RETAIL_SOURCE_ID, templates) == MM_PREVIEW_SESSION_OK);
    CHECK(mm_preview_frame_select_asset(session, MM_ACTOR_CHUNK, actor, 0, NULL) == MM_PREVIEW_ADMIT_OK);
    CHECK(session->live.status.timeline && !session->live.status.scene && session->live.actors.count == 1);
    CHECK(mm_preview_frame_evaluate(session, 8) == MM_PREVIEW_LIVE_OK && session->live.status.frame == 8);
    CHECK(mm_preview_frame_file_open("", resources, &other) == MM_PREVIEW_SESSION_RUNTIME && !other);
    CHECK(session->running && mm_brender_material_shade()->texture);
    mm_preview_frame_file_close(session);
    session = NULL;
    CHECK(mm_preview_frame_file_open("", resources, &other) == MM_PREVIEW_SESSION_OK);
    CHECK(other->running && !other->assets.reader);
    result = 1;
done:
    mm_preview_frame_file_close(other);
    mm_preview_frame_file_close(session);
    mm_brender_runtime_close(&host_runtime);
    return result;
}

static int select_sample_asset(MMPreviewSession *session, MMU32 type)
{
    const MMChunkAccess chunks = mm_archive_reader_access(session->assets.reader);
    MMChunkEntry entry;
    MMU32 index, position;
    for (index = 0; mm_chunk_type_at(&chunks, type, index, &entry, &position) == MM_CHUNK_OK; ++index)
        if (mm_preview_frame_select_asset(session, type, entry.number, 0, NULL) == MM_PREVIEW_ADMIT_OK &&
            session->live.status.triangles)
            return 1;
    return 0;
}

static int reject_staged_shade(void *context, MMPreviewSession *next)
{
    PreviewHost *host = context;
    const void *staged = mm_brender_material_shade()->texture;
    host->saw_staged_shade = next->running && staged && staged != host->current_shade;
    return 0;
}

static int owned_file_asset(const char *archive, const char *resources)
{
    MMPreviewSession *session = NULL, *previous;
    PreviewHost host = {0};
    MMPreviewOwnedFrame before = {0}, after = {0};
    MMPreviewView view = {0};
    int result = 0, status;
    view.width = 160;
    view.height = 120;
    view.vertical_fov = 45;
    view.zoom = 1;
    view.object = -1;
    CHECK(mm_preview_frame_file_open(archive, resources, &session) == MM_PREVIEW_SESSION_OK);
    CHECK(select_sample_asset(session, MM_TMPL) && session->live.actions.count);
    CHECK(mm_preview_frame_render_owned(session, &view, &before, 0, NULL) == MM_PREVIEW_OK && before.image.covered);
    host.session = session;
    host.current_shade = mm_brender_material_shade()->texture;
    CHECK(host.current_shade);
    mm_preview_frame_session_services(&host.services);
    host.services.context = &host;
    host.services.begin = begin;
    host.services.healthy = healthy;
    host.services.report = report;
    host.services.admit = reject_staged_shade;
    previous = session;
    status = mm_preview_session_open(&host.session, NULL, resources, strlen(resources), 0, 0, &host.services);
    session = host.session;
    CHECK(status == MM_PREVIEW_SESSION_EXTERNAL);
    CHECK(session == previous && session->running && host.saw_staged_shade &&
          mm_brender_material_shade()->texture == host.current_shade);
    CHECK(mm_preview_frame_render_owned(session, &view, &after, 0, NULL) == MM_PREVIEW_OK);
    CHECK(!memcmp(before.image.rgba, after.image.rgba, view.width * view.height * 4));
    previous = session;
    CHECK(mm_preview_frame_file_replace(&session, archive, "") == MM_PREVIEW_SESSION_ARCHIVE_PATH && session == previous);
    CHECK(mm_preview_frame_render_owned(session, &view, &after, 0, NULL) == MM_PREVIEW_OK);
    CHECK(!memcmp(before.image.rgba, after.image.rgba, view.width * view.height * 4));
    CHECK(select_sample_asset(session, MM_TEMPLATE_BMDL) && session->live.assets.model && !session->live.assets.body);
    CHECK(mm_preview_frame_render_owned(session, &view, &after, 0, NULL) == MM_PREVIEW_OK && after.image.covered);
    CHECK(mm_preview_frame_file_replace(&session, "", resources) == MM_PREVIEW_SESSION_OK && !session->live.status.ready);
    result = 1;
done:
    mm_preview_owned_frame_clear(&after);
    mm_preview_owned_frame_clear(&before);
    mm_preview_frame_file_close(session);
    return result;
}

static int movie_scene(void *context, MMU32 slot, const MMMovieSessionScene *scene, const MMArchiveNameView *name)
{
    (void)name;
    if (slot < 2)
        ((MMMovieSessionScene *)context)[slot] = *scene;
    return 1;
}

static int find_actor(MMPreviewSession *session, const MMPreviewImage *image, MMI32 actor, size_t *hit)
{
    MMI32 x, y, selected;
    float distance;
    for (y = (MMI32)image->height / 4; y < (MMI32)image->height * 3 / 4; y += 8)
        for (x = (MMI32)image->width / 4; x < (MMI32)image->width * 3 / 4; x += 8)
        {
            if (mm_preview_frame_pick(session, &image->projection, 0, 1, image->width, image->height,
                                      x, y, &selected, &distance, NULL, NULL) != MM_PREVIEW_PICK_OK)
                return 0;
            if (selected == actor && distance > 0 && distance < FLT_MAX)
            {
                *hit = (size_t)y * image->width + x;
                return 1;
            }
        }
    return 0;
}

static MMU32 costume_number(const MMBodyShape *shape, MMI32 set)
{
    const MMMaterialOwner *material = shape->custom_materials[set];
    return material ? mm_material_owner_binding(material)->number : (MMU32)-1;
}

static MMU32 actor_texture(const MMPreviewActor *actor)
{
    const MMBodyShape *shape = &mm_body_owner_state(actor->body)->shape;
    MMI32 i;
    for (i = 0; i < shape->part_count; ++i)
    {
        MMMaterialOwner *material = shape->bindings[i + 2].material_owner;
        const MMTextureOwner *texture = material ? mm_material_owner_texture(material) : NULL;
        if (texture)
            return texture->binding.number;
    }
    return (MMU32)-1;
}

static int whole_scene(MMPreviewSession *session, const MMMovieSessionScene *scenes)
{
    const MMTag override = {14001, NULL, MM_BACKGROUND, 0};
    const MMMovieSceneJournal *journal = &session->scene_edits.journal;
    MMMovieSceneJournal ordered;
    MMPreviewAdmission diagnostic = {0};
    MMPreviewOwnedFrame frame = {0};
    MMPreviewView view = {0};
    const MMPreviewLive *live = &session->live;
    const MMPreviewLiveStatus *status = &live->status;
    const MMPreviewActor *animated, *prop, *text;
    MMPreviewActorInfo actor_start, text_start, later;
    unsigned char *opening_pixels = NULL;
    size_t bytes;
    MMU32 texture;
    int result = 0;

    CHECK(mm_preview_frame_admit_document_scene(session, scenes[0].number, 0, journal, &override, NULL, &diagnostic) ==
          MM_PREVIEW_ADMIT_BACKGROUND);
    CHECK(!status->ready && diagnostic.type == MM_SCENE_CHUNK && diagnostic.number == scenes[0].number);
    CHECK(session->has_missing_resource && session->missing_resource.sid == override.sid &&
          session->missing_resource.type == override.type && session->missing_resource.number == override.number);
    CHECK(mm_preview_frame_select_scene(session, scenes[0].number, 0) == MM_PREVIEW_ADMIT_OK);
    ordered = *journal;
    ordered.order = *mm_preview_session_playback_order(session);
    ordered.order.ready = 1;
    CHECK(mm_preview_frame_admit_document_scene(session, (MMU32)-1, 0, &ordered, NULL, NULL, &diagnostic) ==
          MM_PREVIEW_ADMIT_SCENE_HEADER);
    CHECK(diagnostic.number == (MMU32)-1 && diagnostic.type == MM_SCENE_CHUNK && !diagnostic.mark_chunk);
    CHECK(status->ready && status->scene && status->timeline && status->background && status->reported_actors == 4);
    CHECK(status->asset_number == scenes[0].number && status->current_camera == 0 && status->camera_count > 1);
    CHECK(status->first == scenes[0].first_frame && status->last == scenes[0].last_frame && status->frame == 1);
    CHECK(live->publication.phase == MM_MOVIE_FRAME_COMMITTED && live->publication.frame == 1);
    CHECK(live->original_actors == 4 && live->cameras.count == 1 && status->parts > 0 && status->triangles > 0);
    animated = mm_preview_live_actor_view(live, 0);
    prop = mm_preview_live_actor_view(live, 2);
    text = mm_preview_live_actor_view(live, 3);
    CHECK(animated && prop && text);
    mm_preview_actor_info(animated, &actor_start);
    mm_preview_actor_info(text, &text_start);
    texture = actor_texture(prop);
    CHECK(actor_start.actor == 0 && actor_start.visible && text_start.actor == 3 && text_start.text &&
          text_start.visible && texture != (MMU32)-1);

    view.width = 192;
    view.height = 144;
    view.zoom = 1;
    view.vertical_fov = 45;
    view.object = -1;
    view.authored = view.output_resolution = 1;
    CHECK(mm_preview_frame_render_owned(session, &view, &frame, 0, NULL) == MM_PREVIEW_OK);
    bytes = (size_t)frame.image.width * frame.image.height * 4;
    opening_pixels = malloc(bytes);
    CHECK(opening_pixels);
    memcpy(opening_pixels, frame.image.rgba, bytes);

    CHECK(mm_preview_frame_seek(session, 14) == MM_PREVIEW_LIVE_OK && status->current_camera == 0);
    CHECK(mm_preview_frame_seek(session, 15) == MM_PREVIEW_LIVE_OK && status->current_camera == 1 && status->frame == 15);
    mm_preview_actor_info(animated, &later);
    CHECK(later.visible && later.position.dxr != actor_start.position.dxr);
    mm_preview_actor_info(text, &later);
    CHECK(later.visible && later.position.dxr != text_start.position.dxr);
    CHECK(actor_texture(prop) != (MMU32)-1 && actor_texture(prop) != texture);
    CHECK(mm_preview_frame_render_owned(session, &view, &frame, 0, NULL) == MM_PREVIEW_OK);
    CHECK(bytes == (size_t)frame.image.width * frame.image.height * 4 && memcmp(opening_pixels, frame.image.rgba, bytes));
    CHECK(mm_preview_frame_seek(session, status->last + 1) == MM_PREVIEW_LIVE_FRAME);
    CHECK(status->ready && status->current_camera == 1 && status->frame == 15);
    CHECK(mm_preview_frame_seek(session, 1) == MM_PREVIEW_LIVE_OK && status->current_camera == 0 && status->frame == 1);
    CHECK(actor_texture(prop) == texture);
    CHECK(mm_preview_frame_render_owned(session, &view, &frame, 0, NULL) == MM_PREVIEW_OK);
    CHECK(bytes == (size_t)frame.image.width * frame.image.height * 4 && !memcmp(opening_pixels, frame.image.rgba, bytes));

    CHECK(mm_preview_frame_select_scene(session, scenes[1].number, 0) == MM_PREVIEW_ADMIT_OK);
    CHECK(status->asset_number == scenes[1].number && status->frame == 1 && status->current_camera == 1);
    CHECK(status->reported_actors == 4 && live->cameras.count == 2);
    CHECK(mm_preview_frame_seek(session, 15) == MM_PREVIEW_LIVE_OK && status->current_camera == 0);
    CHECK(mm_preview_frame_seek(session, 1) == MM_PREVIEW_LIVE_OK && status->current_camera == 1);
    result = 1;
done:
    free(opening_pixels);
    mm_preview_owned_frame_clear(&frame);
    return result;
}

static int continuous_movie(MMPreviewSession *session, const MMMovieSessionScene *scenes)
{
    MMPolledMovieResult update = {0};
    const MMPreviewLiveStatus *status = &session->live.status;
    MMI32 scene = 0, frame = scenes[0].first_frame, next;
    int ticks;
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    CHECK(session->playback.selected == 0 && status->asset_number == scenes[0].number && status->frame == frame);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, -1, 0, &update) == MM_POLLED_MOVIE_INVALID);
    CHECK(mm_preview_frame_playback_update(session, 0, 0, 500, 0, &update) && !update.playing && status->frame == frame);
    for (ticks = 0; ticks < 1000; ++ticks)
    {
        CHECK(mm_preview_frame_playback_update(session, 1, 0, 20, 0, &update) == 1);
        next = session->playback.selected;
        CHECK(session->live.publication.phase == MM_MOVIE_FRAME_COMMITTED && session->live.publication.frame == status->frame);
        if (next != scene)
        {
            CHECK(scene == 0 && next == 1 && update.scene_changed && frame == scenes[0].last_frame);
            CHECK(status->frame == scenes[1].first_frame && status->asset_number == scenes[1].number);
            scene = next;
        }
        else
            CHECK(!update.scene_changed && (status->frame == frame || status->frame == frame + 1));
        frame = status->frame;
        CHECK(status->current_camera == (MMU32)(scene ? frame < 15 : frame >= 15));
        if (!update.playing)
            break;
    }
    CHECK(ticks < 1000 && scene == 1 && frame == scenes[1].last_frame);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 500, 0, &update) == 1);
    CHECK(!update.playing && !update.changed && status->frame == frame);
    CHECK(mm_preview_frame_playback_update(session, 1, 1, 0, 0, &update) == 1 && update.playing);
    CHECK(mm_preview_frame_playback_update(session, 1, 1, 167, 0, &update) == 1 && update.changed);
    CHECK(update.playing && !update.scene_changed && status->frame == scenes[1].first_frame &&
          status->current_camera == 1 && session->playback.selected == 1);
    return 1;
done:
    return 0;
}

static int authored_waits(MMPreviewSession *session)
{
    MMPolledMovieResult update = {0};
    const MMPreviewLiveStatus *status = &session->live.status;
    /* BatchPauses writes 6000 authored ticks at 60 ticks per second. */
    const double wait_ms = 100000;
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK && status->frame == -2);
    CHECK(mm_preview_frame_seek(session, 1) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 0, 0, &update) == 1);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 167, 0, &update) == 1);
    CHECK(status->frame == 2 && update.wait == MM_PLAYBACK_WAIT_CLICK);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 10000, 0, &update) == 1);
    CHECK(status->frame == 2 && update.wait == MM_PLAYBACK_WAIT_CLICK);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 0, 1, &update) == 1);
    CHECK(status->frame == 2 && update.wait == MM_PLAYBACK_WAIT_NONE);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 167, 0, &update) == 1);
    CHECK(status->frame == 3 && update.wait == MM_PLAYBACK_WAIT_TIME);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, wait_ms - 1, 0, &update) == 1);
    CHECK(status->frame == 3 && update.wait == MM_PLAYBACK_WAIT_TIME);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 1, 0, &update) == 1);
    CHECK(status->frame == 3 && update.wait == MM_PLAYBACK_WAIT_NONE);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 167, 0, &update) == 1);
    CHECK(status->frame == 4 && update.wait == MM_PLAYBACK_WAIT_NONE);
    return 1;
done:
    return 0;
}

static int test_face(void *context, const MMCaptionStyle *style)
{
    (void)context;
    return style->pixels > 0;
}

static int test_measure(void *context, const unsigned short *text, MMI32 length, MMCaptionMetrics *out)
{
    (void)context;
    (void)text;
    out->advance = length * 5;
    out->ascent = 12;
    out->cell_height = 16;
    out->leading = 0;
    return 1;
}

static int test_mask(void *context, const unsigned short *text, MMI32 length, MMCaptionMaskOwner *out)
{
    const MMI32 width = length * 5;
    unsigned char *ink;
    MMI32 y;
    (void)context;
    (void)text;
    if (!width)
        return 1;
    ink = calloc(16, (size_t)width);
    if (!ink)
        return 0;
    for (y = 2; y < 12; ++y)
        memset(ink + (size_t)y * width, 255, (size_t)width);
    out->raster.geometry.width = out->raster.geometry.pitch = width;
    out->raster.geometry.height = 16;
    out->raster.ink = ink;
    out->raster.density = 1;
    out->bytes = (size_t)width * 16;
    out->owner = ink;
    out->release = free;
    return 1;
}

static int scrolling_caption(MMPreviewSession *session)
{
    static const MMCaptionFonts fonts = {NULL, test_face, test_measure, test_mask};
    MMPolledMovieResult update;
    MMPreviewView view = {0};
    MMPreviewOwnedFrame scene = {0}, opening = {0}, current = {0};
    const MMStoredCaption *caption;
    size_t bytes;
    int result = 0;
    CHECK(mm_preview_frame_seek(session, -2) == MM_PREVIEW_LIVE_OK && session->captions.count == 1);
    caption = session->captions.rows;
    CHECK(!caption->source.story && caption->source.layout.font.length == 5 &&
          !memcmp(caption->source.layout.font.name, "Arial", 5) && caption->source.layout.length > 100);
    CHECK(caption->source.layout.properties == 1 && caption->properties[0].position == 2 &&
          caption->properties[0].kind == 2 && caption->properties[0].font.length == 11 &&
          !memcmp(caption->properties[0].font.name, "Courier New", 11));
    view.width = 544;
    view.height = 306;
    view.zoom = 1;
    view.vertical_fov = 45;
    view.object = -1;
    view.authored = view.output_resolution = 1;
    CHECK(mm_preview_frame_render_owned(session, &view, &scene, 0, NULL) == MM_PREVIEW_OK);
    CHECK(mm_preview_frame_caption_fonts(session, &fonts));
    CHECK(mm_preview_frame_render_owned(session, &view, &opening, 0, NULL) == MM_PREVIEW_OK);
    bytes = (size_t)opening.image.width * opening.image.height * 4;
    CHECK(bytes == (size_t)scene.image.width * scene.image.height * 4 && memcmp(scene.image.rgba, opening.image.rgba, bytes));
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 0, 0, &update) == 1 && update.scrolling);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 84, 0, &update) == 1 && update.scrolling);
    CHECK(session->live.status.frame == -2 && update.changed);
    CHECK(mm_preview_frame_render_owned(session, &view, &current, 0, NULL) == MM_PREVIEW_OK);
    CHECK(memcmp(opening.image.rgba, current.image.rgba, bytes));
    CHECK(mm_preview_frame_seek(session, -2) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_render_owned(session, &view, &current, 0, NULL) == MM_PREVIEW_OK);
    CHECK(!memcmp(opening.image.rgba, current.image.rgba, bytes));
    result = 1;
done:
    mm_preview_owned_frame_clear(&current);
    mm_preview_owned_frame_clear(&opening);
    mm_preview_owned_frame_clear(&scene);
    return result;
}

static int authored_dissolve(MMPreviewSession *session)
{
    MMPolledMovieResult update;
    MMPreviewView view = {0};
    MMPreviewOwnedFrame outgoing = {0}, incoming = {0}, frame = {0}, midpoint = {0};
    MMGraphicsMovieSnapshot palette = {0};
    MMGraphicsMoviePaletteSource source;
    MMPixelSurface surface;
    const MMPreviewLiveStatus *status = &session->live.status;
    unsigned char outgoing_palette[1024];
    MMI32 last, next;
    size_t pixels;
    int result = 0;

    view.width = MM_CAPTION_WIDTH;
    view.height = MM_CAPTION_HEIGHT;
    view.zoom = 1;
    view.vertical_fov = 45;
    view.object = -1;
    view.authored = view.output_resolution = view.fit_depth = 1;
    CHECK(mm_preview_frame_playback_select(session, 1) == MM_PREVIEW_ADMIT_OK && status->frame == 1);
    CHECK(mm_preview_frame_render_owned(session, &view, &incoming, 1, NULL) == MM_PREVIEW_OK);
    pixels = (size_t)incoming.image.width * incoming.image.height;
    CHECK(incoming.indices && pixels == (size_t)view.width * view.height);
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    CHECK(session->playback.sound.transition == MM_GRAPHICS_MOVIE_DISSOLVE);
    last = status->last;
    CHECK(mm_preview_frame_seek(session, last) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_render_owned(session, &view, &outgoing, 0, NULL) == MM_PREVIEW_OK);
    CHECK(memcmp(outgoing.image.rgba, incoming.image.rgba, pixels * 4));
    source = mm_preview_frame_movie_palette(session);
    CHECK(source.read(source.context, outgoing_palette));

    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_render_owned(session, &view, &frame, 0, NULL) == MM_PREVIEW_OK);
    CHECK(memcmp(frame.image.rgba, outgoing.image.rgba, pixels * 4));
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 0, 0, &update) == 1);
    for (next = status->first + 1; next <= last; ++next)
        CHECK(mm_preview_frame_playback_update(session, 1, 0, 167, 0, &update) == 1 && status->frame == next);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 167, 0, &update) == 1);
    CHECK(update.scene_changed && update.transition && status->frame == 1);
    surface.pixels = outgoing.image.rgba;
    surface.width = outgoing.image.width;
    surface.height = outgoing.image.height;
    surface.pitch = surface.width * 4;
    surface.depth = 32;
    CHECK(mm_graphics_movie_snapshot_prepare(&palette, MM_GRAPHICS_MOVIE_DISSOLVE, &surface,
                                             outgoing_palette, &source) == 1 && palette.indices);
    CHECK(mm_preview_frame_render_owned(session, &view, &frame, 1, NULL) == MM_PREVIEW_OK);
    CHECK(!memcmp(frame.image.rgba, outgoing.image.rgba, pixels * 4));
    CHECK(frame.indices && !memcmp(frame.indices, incoming.indices, pixels));

    CHECK(mm_preview_frame_playback_update(session, 1, 0, 2000, 0, &update) == 1);
    CHECK(update.transition && update.changed && status->frame == 1);
    CHECK(mm_preview_frame_render_owned(session, &view, &midpoint, 0, NULL) == MM_PREVIEW_OK);
    CHECK(memcmp(midpoint.image.rgba, outgoing.image.rgba, pixels * 4));
    CHECK(memcmp(midpoint.image.rgba, incoming.image.rgba, pixels * 4));
    CHECK(mm_preview_frame_playback_update(session, 0, 0, 4000, 0, &update) == 1 && update.transition);
    CHECK(mm_preview_frame_render_owned(session, &view, &frame, 1, NULL) == MM_PREVIEW_OK);
    CHECK(frame.indices && !midpoint.indices && !memcmp(frame.image.rgba, midpoint.image.rgba, pixels * 4));
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 0, 0, &update) == 1 && update.transition);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 2000, 0, &update) == 1);
    CHECK(!update.transition && status->frame == 1 && !session->playback.presentation.frames.outgoing.pixels);
    CHECK(mm_preview_frame_render_owned(session, &view, &frame, 0, NULL) == MM_PREVIEW_OK);
    CHECK(!memcmp(frame.image.rgba, incoming.image.rgba, pixels * 4));

    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_seek(session, last) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 0, 0, &update) == 1);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 167, 0, &update) == 1 && update.transition);
    CHECK(mm_preview_frame_seek(session, 1) == MM_PREVIEW_LIVE_OK && !session->playback.presentation.clock.transition);
    CHECK(!session->playback.presentation.frames.outgoing.pixels);
    CHECK(mm_preview_frame_render_owned(session, &view, &frame, 0, NULL) == MM_PREVIEW_OK);
    CHECK(!memcmp(frame.image.rgba, incoming.image.rgba, pixels * 4));
    result = 1;
done:
    mm_graphics_movie_snapshot_dispose(&palette);
    mm_preview_owned_frame_clear(&midpoint);
    mm_preview_owned_frame_clear(&frame);
    mm_preview_owned_frame_clear(&incoming);
    mm_preview_owned_frame_clear(&outgoing);
    return result;
}

typedef struct PlayedCue
{
    MMPreviewCue cue;
    MMAudioCounter offset;
    MMU32 number;
    MMI32 scene, frame;
    int midi;
} PlayedCue;

typedef struct PlaybackSound
{
    PlayedCue requests[16];
    size_t count;
    int pending, cuts, stops, measures;
} PlaybackSound;

static int record_sound(void *context, MMPreviewSession *session, const MMPreviewCue *cue, MMAudioCounter offset)
{
    PlaybackSound *sound = context;
    MMPreviewOwnedAudio media = {0};
    PlayedCue *played;
    int ok = 0;
    CHECK(sound->count < sizeof(sound->requests) / sizeof(sound->requests[0]));
    CHECK(mm_preview_session_sound_owned(session, cue, &media, NULL) == 1);
    CHECK(media.source == cue->source && !media.silent);
    CHECK(media.midi ? media.event_count == 3 : media.wave_bytes > 44 && !memcmp(media.payload.data, "RIFF", 4));
    played = &sound->requests[sound->count++];
    played->cue = *cue;
    played->offset = offset;
    played->number = media.number;
    played->midi = media.midi;
    played->scene = session->playback.selected;
    played->frame = session->live.publication.frame;
    ok = 1;
done:
    mm_preview_owned_audio_dispose(&media);
    return ok;
}

static int pending_sound(void *context) { return ((PlaybackSound *)context)->pending; }
static void cut_sound(void *context) { ++((PlaybackSound *)context)->cuts; }
static void stop_sound(void *context) { ++((PlaybackSound *)context)->stops; }

static int measure_fixture_wave(void *context, const unsigned char *data, size_t bytes, double *seconds)
{
    static const unsigned char format[] = {1, 0, 1, 0, 0x11, 0x2b, 0, 0};
    MMWaveView wave;
    if (!mm_wave_parse(data, bytes, &wave) || wave.format_bytes < sizeof(format) ||
        memcmp(wave.format, format, sizeof(format)))
        return 0;
    ++((PlaybackSound *)context)->measures;
    *seconds = wave.data_bytes / (2.0 * 11025);
    return 1;
}

static int sound_offset(const PlayedCue *cue, MMU32 samples)
{
    return !mm_audio_count_compare(cue->offset, mm_audio_counter(samples, 0));
}

static int record_caption_font(void *context, const MMCaptionStyle *style)
{
    unsigned *seen = context;
    if (style->font.length == 5 && !memcmp(style->font.name, "Arial", 5))
        *seen |= 1;
    if (style->font.length == 11 && !memcmp(style->font.name, "Courier New", 11))
        *seen |= 2;
    return test_face(NULL, style);
}

static int seek_caption_fonts(MMPreviewSession *session)
{
    unsigned seen = 0;
    MMCaptionFonts fonts = {NULL, record_caption_font, test_measure, test_mask};
    PlaybackSound sound = {0};
    MMPreviewPlaybackAudio audio = {NULL, record_sound, NULL, pending_sound, cut_sound, stop_sound,
                                    measure_fixture_wave, NULL, NULL};
    MMPolledMovieResult update;
    int result = 0;
    fonts.context = &seen;
    audio.context = &sound;
    CHECK(mm_preview_frame_caption_fonts(session, &fonts));
    mm_preview_frame_playback_audio(session, &audio);
    CHECK(mm_preview_frame_seek(session, -1) == MM_PREVIEW_LIVE_OK);
    seen = 0;
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 0, 0, &update) == 1);
    CHECK(session->playback.schedule && mm_movie_sound_schedule_size(session->playback.schedule) == 1);
    CHECK(seen == 3);
    result = 1;
done:
    mm_preview_frame_playback_audio(session, NULL);
    mm_preview_frame_caption_fonts(session, NULL);
    return result;
}

static int actor_playback_sound(MMPreviewSession *session)
{
    static const MMI32 frames[] = {2, 3, 3, 4, 20, 22};
    static const MMU32 children[] = {1, 0, 0, 1, 1, 1};
    static const MMI32 volumes[] = {65536, 65536, 32768, 24576, 32768, 24576};
    PlaybackSound sound = {0};
    MMPreviewPlaybackAudio audio = {NULL, record_sound, NULL, pending_sound, cut_sound, stop_sound, measure_fixture_wave, NULL, NULL};
    MMPolledMovieResult update;
    int result = 0;
    unsigned i, tick, rows = sizeof(frames) / sizeof(frames[0]);
    audio.context = &sound;
    mm_preview_frame_playback_audio(session, &audio);
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 0, 0, &update) == 1);
    for (tick = 0; tick < 1000 && update.playing; ++tick)
        CHECK(mm_preview_frame_playback_update(session, 1, 0, 167, 0, &update) == 1);
    CHECK(tick < 1000 && sound.count == 2 * rows && sound.cuts == 1 && sound.stops == 2 && sound.measures == 0);
    for (i = 0; i < sound.count; ++i)
    {
        const PlayedCue *played = sound.requests + i;
        unsigned row = i % rows;
        CHECK(played->scene == (MMI32)(i / rows) && played->frame == frames[row] && !played->midi);
        CHECK(played->cue.actor_sound && played->cue.child == children[row] && played->cue.volume == volumes[row]);
        CHECK(played->number == (i < rows ? children[row] : 1 - children[row]));
        CHECK(sound_offset(played, 0));
    }
    result = 1;
done:
    mm_preview_frame_playback_audio(session, NULL);
    return result;
}

static int seek_actor_audio(MMPreviewSession *session, MMPreviewCue *ordinary)
{
    PlaybackSound sound = {0};
    PlaybackSound alternate_measure = {0};
    MMPreviewPlaybackAudio audio = {NULL, record_sound, NULL, pending_sound, cut_sound, stop_sound, measure_fixture_wave, NULL, NULL};
    MMMovieAudioTiming timing;
    MMPreviewCue cue;
    MMPolledMovieResult update;
    int alias, measures, result = 0;
    audio.context = &sound;
    mm_preview_frame_playback_audio(session, &audio);
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_seek(session, 4) == MM_PREVIEW_LIVE_OK && sound.count == 0);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 0, 0, &update) == 1 && sound.count == 3);
    CHECK(sound.requests[0].cue.volume == 65536 && !sound.requests[0].cue.queue &&
          sound.requests[0].cue.actor_sound && sound.requests[0].cue.frame == 3 && sound_offset(sound.requests, 8000));
    CHECK(sound.requests[1].cue.volume == 32768 && sound.requests[1].cue.queue &&
          sound.requests[1].cue.frame == 3 && sound_offset(sound.requests + 1, 0));
    CHECK(sound.requests[2].cue.motion && sound_offset(sound.requests + 2, 0));
    measures = sound.measures;
    CHECK(measures > 0);
    CHECK(mm_preview_frame_seek(session, 7) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_playback_update(session, 0, 0, 0, 0, &update) == 1 && sound.count == 3);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 0, 0, &update) == 1 && sound.count == 4);
    CHECK(sound.requests[3].cue.volume == 32768 && !sound.requests[3].cue.queue &&
          sound_offset(sound.requests + 3, 8002) && sound.measures == measures);
    *ordinary = cue = sound.requests[0].cue;
    CHECK(mm_preview_session_sound_timing(session, &cue, &sound, measure_fixture_wave, &timing) == 1);
    CHECK(timing.kind == MM_SOUND_CLIP_SAMPLED && timing.type == MM_SOUND_WAVE && timing.source == 0 &&
          timing.number == sound.requests[0].number && timing.seconds > 0);
    CHECK(sound.measures == measures);
    cue.frame += 3;
    cue.volume /= 2;
    cue.number = 0xffffffffUL;
    CHECK(mm_preview_session_sound_timing(session, &cue, &alternate_measure, measure_fixture_wave, &timing) == 1);
    CHECK(timing.number == sound.requests[0].number && alternate_measure.measures == 1);
    CHECK(mm_preview_session_sound_timing(session, &cue, &alternate_measure, measure_fixture_wave, &timing) == 1);
    CHECK(alternate_measure.measures == 1);
    cue.scene_number = 0xffffffffUL;
    CHECK(mm_preview_session_sound_timing(session, &cue, &alternate_measure, measure_fixture_wave, &timing) == 1);
    CHECK(timing.kind == MM_SOUND_CLIP_UNAVAILABLE && alternate_measure.measures == 1);
    cue.scene_number = ordinary->scene_number;
    for (alias = 0; alias < 40; ++alias)
    {
        cue.number = 0xff000000UL + alias;
        CHECK(mm_preview_session_sound_timing(session, &cue, &alternate_measure, measure_fixture_wave, &timing) == 1);
        CHECK(timing.kind == MM_SOUND_CLIP_SAMPLED && timing.number == sound.requests[0].number);
    }
    cue.number = 0xffffffffUL;
    CHECK(mm_preview_session_sound_timing(session, &cue, &alternate_measure, measure_fixture_wave, &timing) == 1);
    CHECK(alternate_measure.measures == 41);
    cue.silent = 1;
    CHECK(mm_preview_session_sound_timing(session, &cue, &sound, measure_fixture_wave, &timing) == 1);
    CHECK(timing.kind == MM_SOUND_CLIP_SILENT && !timing.type && !timing.source && !timing.number && !timing.seconds);
    CHECK(sound.measures == measures && sound.count == 4);
    result = 1;
done:
    mm_preview_frame_playback_audio(session, NULL);
    return result;
}

static int accept_timing_edit(void *p, MMU32 scene, const MMU32 *actor, int list, const MMMovieSceneJournal *journal)
{
    (void)p;
    (void)scene;
    (void)actor;
    (void)list;
    (void)journal;
    return 1;
}

static int set_timing_test_track(MMPreviewSession *session, MMU32 scene, MMU32 actor, MMU32 sound_number)
{
    MMActorTrack track = {0};
    MMActorEvent event = {0};
    MMActorSound sound = {0};
    int result = 0;
    event.aet = MM_ACTOR_SOUND;
    event.nfrm = 3;
    sound.tag.type = MM_SOUND_TYPE;
    sound.tag.number = sound_number;
    sound.cel = -1;
    sound.volume = 32768;
    CHECK(mm_actor_track_create(&track, NULL, 0, NULL));
    CHECK(mm_actor_events_insert(track.events, 0, sizeof(sound), &sound, &event));
    result = mm_movie_scene_edits_costumes(&session->scene_edits, scene, actor, &track, NULL,
                                           0, 30, NULL, accept_timing_edit) == 1;
done:
    mm_actor_track_dispose(&track, NULL);
    return result;
}

static int timing_archive_writer(void *context, MMArchiveWriter *writer)
{
    *writer = mm_private_archive_writer(context);
    return 1;
}

static int save_timing_archive(void *context)
{
    return mm_private_archive_save(context, 0);
}

static void timing_fixture_lease(void *context) { (void)context; }

static int mounted_timing_track(PreviewHost *host, const char *path, const MMPreviewCue *ordinary)
{
    const MMMovieEditFileServices lease = {timing_fixture_lease, timing_fixture_lease};
    const MMPrivateArchiveProfile file_profile = mm_native_archive_profile(MM_TEXT_WINDOWS, 0, 0, 1);
    MMPreviewSession *session = host->session;
    MMPrivateArchive *file = NULL;
    MMActorTrackArchive draft = {NULL, timing_archive_writer, save_timing_archive};
    MMActorTrack track = {0};
    MMActorSound replacement = {0};
    MMActorEvent event = {0};
    MMMovieActorTrackJournal tracks = {0}, original = {0};
    MMMovieActorMembershipJournal members = {0};
    MMMovieActorTrackEdit row = {0};
    PlaybackSound sound = {0};
    MMPreviewPlaybackAudio audio = {NULL, record_sound, NULL, pending_sound, cut_sound, stop_sound, measure_fixture_wave, NULL, NULL};
    const MMMovieSoundSchedule *schedule;
    const MMPreviewActor *actor;
    MMU32 i, restored = 0;
    int result = 0;
    for (i = 0; i < session->live.original_actors; ++i)
    {
        actor = mm_preview_live_actor_view(&session->live, i);
        if (actor->header.actor_id == ordinary->actor)
            break;
    }
    CHECK(i < session->live.original_actors);
    row.scene = session->live.status.asset_number;
    row.actor = actor->number;
    row.source = 14003;
    row.file = &draft;
    event.aet = MM_ACTOR_SOUND;
    event.nfrm = ordinary->frame;
    replacement.child = ordinary->child;
    replacement.tag.sid = ordinary->source;
    replacement.tag.type = ordinary->type;
    replacement.tag.number = ordinary->number;
    replacement.style = ordinary->style;
    replacement.volume = 32001;
    replacement.cel = -1;
    replacement.loop = 1;
    CHECK(mm_actor_track_create(&track, NULL, 0, NULL));
    CHECK(mm_actor_events_insert(track.events, 0, sizeof(replacement), &replacement, &event));
    file = mm_native_private_archive_open_utf8(path, MM_PRIVATE_ARCHIVE_CREATE, &file_profile);
    CHECK(file);
    draft.context = file;
    CHECK(mm_actor_store_edit_tracks(&track, 0, &draft));
    mm_private_archive_close(file);
    file = NULL;
    CHECK(mm_preview_session_add(session, row.source, path, strlen(path), &host->services) == MM_PREVIEW_SESSION_OK);
    CHECK(mm_movie_track_journal_init(&tracks, NULL, &lease) && mm_movie_track_journal_init(&original, NULL, &lease) &&
          mm_movie_membership_journal_init(&members, NULL, NULL) && mm_movie_track_journal_set(&tracks, &row));
    CHECK(mm_preview_session_timing_actors(session, &members, &tracks) == 2);
    audio.context = &sound;
    mm_preview_frame_playback_audio(session, &audio);
    CHECK(mm_preview_frame_seek(session, 4) == MM_PREVIEW_LIVE_OK && mm_preview_session_restore_audio(session));
    schedule = mm_preview_session_seek_schedule(session);
    CHECK(mm_movie_sound_schedule_size(schedule) == 1);
    for (i = 0; i < sound.count && sound.requests[i].cue.volume != replacement.volume; ++i)
    {
    }
    CHECK(i < sound.count && sound.requests[i].cue.actor == ordinary->actor && sound_offset(&sound.requests[i], 8000));
    CHECK(mm_preview_session_timing_actors(session, &members, &tracks) == 1);
    ++row.source;
    CHECK(mm_movie_track_journal_set(&tracks, &row) && mm_preview_session_timing_actors(session, &members, &tracks) == 0);
    CHECK(mm_preview_session_seek_schedule(session) == schedule && mm_movie_sound_schedule_size(schedule) == 1);
    CHECK(mm_preview_session_timing_actors(session, &members, &original) == 2 && !mm_movie_sound_schedule_size(schedule));
    sound.count = 0;
    CHECK(mm_preview_session_restore_audio(session));
    for (i = 0; i < sound.count; ++i)
    {
        CHECK(sound.requests[i].cue.volume != replacement.volume);
        if (sound.requests[i].cue.actor == ordinary->actor && sound.requests[i].cue.volume == ordinary->volume &&
            sound_offset(&sound.requests[i], 8000))
            ++restored;
    }
    CHECK(restored == 1);
    result = 1;
done:
    mm_preview_frame_playback_audio(session, NULL);
    mm_movie_membership_journal_dispose(&members);
    mm_movie_track_journal_dispose(&original);
    mm_movie_track_journal_dispose(&tracks);
    mm_private_archive_close(file);
    mm_actor_track_dispose(&track, NULL);
    return result;
}

static int timing_scene_edits(MMPreviewSession *session)
{
    const MMPreviewLiveScene added = {1000, 0, 0};
    const MMU32 scene = session->live.status.asset_number;
    const MMI32 frame = session->live.publication.frame;
    MMPreviewSceneSound sound = {0};
    MMCaptionScene captions = {0};
    MMPreviewPresentation presentation;
    MMPreviewOwnedPresentationOutput sink;
    MMMovieActorMembership member = {0};
    const MMPreviewCue *cues;
    const MMPreviewActor *actor;
    MMI32 actor_id;
    MMU32 i, found = 0;
    int result = 0;
    CHECK(mm_preview_scene_sound_init(&sound, NULL) && mm_caption_scene_init(&captions));
    presentation.sound = &sound;
    presentation.captions = &captions;
    sink = mm_preview_presentation_output(&presentation);
    CHECK(mm_preview_session_presentation(session, MM_SCENE_CHUNK, scene, MM_PREVIEW_PRESENTATION_AUDIO_TIMING,
                                           NULL, &sink) == 1 && sound.cue_count);
    cues = mm_preview_scene_sound_cues(&sound);
    for (i = 0; i < sound.cue_count && !cues[i].actor_sound; ++i)
    {
    }
    CHECK(i < sound.cue_count);
    actor_id = cues[i].actor;
    for (i = 0; i < session->live.original_actors; ++i)
    {
        MMPreviewActorInfo info;
        actor = mm_preview_live_actor_view(&session->live, i);
        mm_preview_actor_info(actor, &info);
        if (info.actor == actor_id)
            break;
    }
    CHECK(i < session->live.original_actors);
    member.actor.scene = scene;
    member.actor.number = actor->number;
    member.actor.actor_id = actor_id;
    CHECK(set_timing_test_track(session, scene, actor->number, 1001));
    CHECK(mm_preview_session_presentation(session, MM_SCENE_CHUNK, scene, MM_PREVIEW_PRESENTATION_TIMING,
                                           NULL, &sink) == 1);
    cues = mm_preview_scene_sound_cues(&sound);
    for (i = 0; i < sound.cue_count; ++i)
        if (cues[i].actor_sound && cues[i].actor == actor_id)
        {
            CHECK(cues[i].number == 1001 && cues[i].volume == 32768);
            ++found;
        }
    CHECK(found == 1);
    member.membership = MM_ACTOR_MEMBERSHIP_REMOVED;
    CHECK(mm_movie_scene_edits_membership(&session->scene_edits, &member, NULL, accept_timing_edit) == 1);
    CHECK(mm_preview_session_presentation(session, MM_SCENE_CHUNK, scene, MM_PREVIEW_PRESENTATION_AUDIO_TIMING,
                                           NULL, &sink) == 1);
    cues = mm_preview_scene_sound_cues(&sound);
    for (i = 0; i < sound.cue_count; ++i)
        CHECK(!cues[i].actor_sound || cues[i].actor != actor_id);

    CHECK(mm_movie_scene_definitions_append(&session->scene_edits.journal.added_scenes, &added));
    member.actor.scene = added.number;
    member.actor.number = 1002;
    member.actor.actor_id = 120;
    member.membership = MM_ACTOR_MEMBERSHIP_ADDED;
    CHECK(mm_movie_scene_edits_membership(&session->scene_edits, &member, NULL, accept_timing_edit) == 1);
    CHECK(set_timing_test_track(session, added.number, member.actor.number, 1003));
    CHECK(mm_preview_session_presentation(session, MM_SCENE_CHUNK, added.number, MM_PREVIEW_PRESENTATION_TIMING,
                                           NULL, &sink) == 1);
    cues = mm_preview_scene_sound_cues(&sound);
    CHECK(sound.cue_count == 1 && !sound.pause_count && !captions.count);
    CHECK(cues[0].actor_sound && cues[0].actor == 120 && cues[0].number == 1003);
    CHECK(session->live.status.asset_number == scene && session->live.publication.frame == frame);
    result = 1;
done:
    mm_preview_scene_sound_clear(&sound);
    mm_caption_scene_dispose(&captions);
    return result;
}

static int scene_playback_sound(MMPreviewSession *session)
{
    PlaybackSound sound = {0};
    MMPreviewPlaybackAudio audio = {NULL, record_sound, NULL, pending_sound, cut_sound, stop_sound, measure_fixture_wave, NULL, NULL};
    MMPolledMovieResult update;
    int result = 0;
    audio.context = &sound;
    mm_preview_frame_playback_audio(session, &audio);
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK && sound.count == 0);
    sound.pending = 1;
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 0, 0, &update) == 1);
    CHECK(update.wait == MM_PLAYBACK_WAIT_SOUND && sound.count == 2);
    CHECK(sound.requests[0].midi && sound.requests[0].cue.style == MM_SCENE_EVENT_MIDI);
    CHECK(!sound.requests[1].midi && !sound.requests[1].cue.actor_sound);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 1000, 0, &update) == 1);
    CHECK(update.wait == MM_PLAYBACK_WAIT_SOUND && !update.changed && sound.count == 2);
    CHECK(mm_preview_frame_playback_update(session, 0, 0, 1000, 0, &update) == 1);
    CHECK(update.wait == MM_PLAYBACK_WAIT_SOUND && !update.playing && sound.count == 2);
    sound.pending = 0;
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 0, 0, &update) == 1);
    CHECK(update.wait == MM_PLAYBACK_WAIT_NONE && sound.count == 2 && session->live.publication.frame == 1);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 167, 0, &update) == 1);
    CHECK(session->live.publication.frame == 2 && sound.count == 2);
    CHECK(mm_preview_frame_seek(session, 2) == MM_PREVIEW_LIVE_OK && sound.count == 2 && sound.stops == 2);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 0, 0, &update) == 1);
    CHECK(sound.count == 2 && sound.measures == 2);
    result = 1;
done:
    mm_preview_frame_playback_audio(session, NULL);
    return result;
}

static int seek_carried_audio(MMPreviewSession *session)
{
    PlaybackSound sound = {0};
    MMPreviewPlaybackAudio audio = {NULL, record_sound, NULL, pending_sound, cut_sound, stop_sound, measure_fixture_wave, NULL, NULL};
    MMPolledMovieResult update;
    MMMovieAudioTiming timing;
    MMPreviewCue cue;
    MMU32 previous_scene, destination_scene;
    int result = 0;
    audio.context = &sound;
    mm_preview_frame_playback_audio(session, &audio);
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    previous_scene = session->live.status.asset_number;
    CHECK(mm_preview_frame_playback_select(session, 1) == MM_PREVIEW_ADMIT_OK && sound.count == 0);
    destination_scene = session->live.status.asset_number;
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 0, 0, &update) == 1 && sound.count == 3);
    CHECK(sound.requests[0].midi && sound.requests[0].cue.loop &&
          sound.requests[0].cue.scene_number == previous_scene && sound_offset(sound.requests, 240000));
    CHECK(!sound.requests[1].midi && sound.requests[1].number == 1 && sound.requests[1].cue.frame == 30 &&
          sound.requests[1].cue.scene_number == previous_scene && sound.requests[1].cue.child == 1 &&
          sound_offset(sound.requests + 1, 8000));
    CHECK(!sound.requests[2].midi && sound.requests[2].number == 2 && sound_offset(sound.requests + 2, 0));
    CHECK(mm_preview_frame_seek(session, 2) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 0, 0, &update) == 1 && sound.count == 6);
    CHECK(sound.requests[3].midi && sound_offset(sound.requests + 3, 248000));
    CHECK(sound.requests[4].number == 1 && sound_offset(sound.requests + 4, 16000));
    CHECK(sound.requests[5].number == 2 && sound_offset(sound.requests + 5, 8000));
    CHECK(mm_preview_frame_seek(session, 4) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 0, 0, &update) == 1 && sound.count == 7);
    CHECK(sound.requests[6].midi && sound_offset(sound.requests + 6, 264000) && sound.measures == 4);
    /* The same stored tag and slot identify different WAVE chunks in these scenes. */
    cue = sound.requests[1].cue;
    CHECK(mm_preview_session_sound_timing(session, &cue, &sound, measure_fixture_wave, &timing) == 1);
    CHECK(timing.kind == MM_SOUND_CLIP_SAMPLED && timing.number == 1 && sound.measures == 4);
    cue.scene_number = destination_scene;
    CHECK(mm_preview_session_sound_timing(session, &cue, &sound, measure_fixture_wave, &timing) == 1);
    CHECK(timing.kind == MM_SOUND_CLIP_SAMPLED && timing.number == 3 && sound.measures == 5);
    cue.scene_number = previous_scene;
    CHECK(mm_preview_session_sound_timing(session, &cue, &sound, measure_fixture_wave, &timing) == 1);
    CHECK(timing.kind == MM_SOUND_CLIP_SAMPLED && timing.number == 1 && sound.measures == 5);
    result = 1;
done:
    mm_preview_frame_playback_audio(session, NULL);
    return result;
}

#ifdef MM_PREVIEW_TEST_SDL_AUDIO
static int sdl_playback_sound(MMPreviewSession *session)
{
    MMSdlMovieAudio *audio = mm_sdl_movie_audio_create(MM_PREVIEW_TEST_MIDI_BANK);
    MMPreviewPlaybackAudio binding;
    MMSdlPreviewAudioError error;
    MMPreviewCue cue = {0};
    MMMovieAudioStats stats;
    MMPolledMovieResult update;
    unsigned poll;
    int result = 0;
    CHECK(audio);
    binding = mm_sdl_movie_audio_preview(audio);
    mm_preview_frame_playback_audio(session, &binding);
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 0, 0, &update) == 1);
    CHECK(update.wait == MM_PLAYBACK_WAIT_SOUND && mm_sdl_movie_audio_pending(audio));
    for (poll = 0; poll < 200 && update.wait == MM_PLAYBACK_WAIT_SOUND; ++poll)
    {
        SDL_Delay(15);
        CHECK(mm_preview_frame_playback_update(session, 1, 0, 15, 0, &update) == 1);
    }
    CHECK(update.wait == MM_PLAYBACK_WAIT_NONE && session->live.publication.frame == 1);
    mm_sdl_movie_audio_stats(audio, &stats);
    CHECK(stats.midi_sounds == 1 && stats.wave_sounds == 1 && stats.audible_frames > 0);
    CHECK(!mm_sdl_movie_audio_take_preview_error(audio, &error));

    cue.source = 14001;
    cue.type = MM_SOUND_TYPE;
    cue.number = 91;
    CHECK(!mm_preview_session_audition_sound(session, &cue));
    CHECK(mm_sdl_movie_audio_take_preview_error(audio, &error) &&
          error.status == MM_MOVIE_AUDIO_CACHE_SOURCE && error.read_status == MM_PREVIEW_SOUND_MISSING &&
          error.type == MM_SOUND_TYPE && error.number == 91);
    CHECK(!mm_sdl_movie_audio_take_preview_error(audio, &error));

    CHECK(session->playback.sound.cue_count >= 2);
    cue = mm_preview_scene_sound_cues(&session->playback.sound)[1];
    cue.loop = cue.queue = 1;
    CHECK(mm_preview_session_audition_sound(session, &cue));
    mm_sdl_movie_audio_stats(audio, &stats);
    CHECK(stats.wave_sounds == 2 && !mm_sdl_movie_audio_take_preview_error(audio, &error));
    for (poll = 0; poll < 200 && mm_sdl_movie_audio_auditioning(audio); ++poll)
        SDL_Delay(10);
    CHECK(!mm_sdl_movie_audio_auditioning(audio) && session->playback.selected == 0 &&
          session->live.publication.frame == 1);
    result = 1;
done:
    mm_preview_frame_playback_audio(session, NULL);
    mm_sdl_movie_audio_destroy(audio);
    return result;
}

static int sdl_seek_audio(MMPreviewSession *session)
{
    MMSdlMovieAudio *audio = mm_sdl_movie_audio_create(MM_PREVIEW_TEST_MIDI_BANK);
    MMPreviewPlaybackAudio binding;
    MMMovieAudioStats stats;
    MMPolledMovieResult update;
    unsigned poll;
    int result = 0;
    CHECK(audio);
    binding = mm_sdl_movie_audio_preview(audio);
    mm_preview_frame_playback_audio(session, &binding);
    CHECK(mm_preview_frame_playback_select(session, 1) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_seek(session, 2) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 0, 0, &update) == 1);
    for (poll = 0; poll < 80; ++poll)
    {
        mm_sdl_movie_audio_stats(audio, &stats);
        if (stats.audible_frames)
            break;
        SDL_Delay(10);
    }
    CHECK(stats.midi_sounds == 1 && stats.wave_sounds == 2 && stats.audible_frames > 0);
    result = 1;
done:
    mm_preview_frame_playback_audio(session, NULL);
    mm_sdl_movie_audio_destroy(audio);
    return result;
}
#endif

static int reopen_movie(PreviewHost *host, const char *movie, const char *const *assets)
{
    size_t i;
    if (!prepare_movie(host, movie) ||
        mm_preview_session_open(&host->session, &host->movie, assets[0], strlen(assets[0]), 1, 0, &host->services) !=
            MM_PREVIEW_SESSION_OK)
        return 0;
    for (i = 1; i < 4; ++i)
        if (mm_preview_session_add(host->session, MM_MOVIE_RETAIL_SOURCE_ID, assets[i], strlen(assets[i]),
                                   &host->services) != MM_PREVIEW_SESSION_OK)
            return 0;
    return 1;
}

static void staged_camera_at(void *context, MMU32 index, MMPreviewLiveCamera *out)
{
    *out = ((const MMPreviewLiveCamera *)context)[index];
}

typedef struct CameraRenderProbe
{
    MMPreviewSession *session;
    MMU32 camera;
    int called, render;
} CameraRenderProbe;

static void render_invalid_camera_frame(void *context)
{
    CameraRenderProbe *probe = context;
    MMPreviewOwnedFrame frame = {0};
    MMPreviewView invalid = {0};
    ++probe->called;
    probe->camera = probe->session->live.status.current_camera;
    probe->render = mm_preview_frame_render_owned(probe->session, &invalid, &frame, 0, NULL);
    mm_preview_owned_frame_clear(&frame);
}

static int camera_edit_roundtrip(PreviewHost *host, const char *source, const char *output,
                                 const char *const *resources)
{
    MMPreviewSession *session;
    MMPreviewOwnedFrame original = {0}, edited = {0}, reopened = {0};
    MMPreviewView view = {0};
    MMMovieSessionGraph graph;
    MMChunkAccess chunks;
    MMPreviewLiveCamera staged = {6, 1};
    MMPreviewLiveCameraEdits staged_edits = {NULL, 1, staged_camera_at};
    MMPreviewProjection guide;
    CameraRenderProbe probe = {0};
    const MMBackgroundCameraState *placement;
    MMI32 next_point;
    MMU32 scene, thumbnail, camera_count;
    size_t pixels;
    int result = 0;
    view.width = 544;
    view.height = 306;
    view.vertical_fov = 45;
    view.zoom = 1;
    view.object = -1;
    view.authored = view.output_resolution = view.fit_depth = 1;
    CHECK(reopen_movie(host, source, resources));
    session = host->session;
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    scene = session->live.status.asset_number;
    staged_edits.context = &staged;
    graph = mm_native_archive_input_graph(&session->assets);
    graph.access(graph.context, &chunks);
    CHECK(mm_chunk_link_number(&chunks, MM_SCENE_CHUNK, scene, 0, MM_SCENE_THUMBNAIL_CHUNK, &thumbnail) == MM_CHUNK_OK);
    CHECK(mm_preview_frame_seek(session, 6) == MM_PREVIEW_LIVE_OK && session->live.status.current_camera == 0);
    CHECK(mm_preview_frame_render_owned(session, &view, &original, 0, NULL) == MM_PREVIEW_OK);
    pixels = (size_t)original.image.width * original.image.height;
    CHECK(pixels == (size_t)view.width * view.height);

    placement = mm_background_preview_state(session->live.assets.background)->placement;
    next_point = placement->next_point;
    CHECK(mm_preview_frame_select_camera(session, 1, 1) == MM_PREVIEW_CAMERA_OK && placement->current == 0 &&
          placement->next_point == next_point && session->live.status.current_camera == 1);
    CHECK(mm_preview_frame_select_camera(session, 0, 1) == MM_PREVIEW_CAMERA_OK && placement->next_point == next_point);
    CHECK(mm_preview_frame_camera_projection(session, 1, &guide) == MM_PREVIEW_CAMERA_OK && guide.valid);
    probe.session = session;
    CHECK(mm_preview_frame_with_camera(session, 1, &probe, render_invalid_camera_frame) == MM_PREVIEW_CAMERA_OK);
    CHECK(probe.called == 1 && probe.camera == 1 && probe.render == MM_PREVIEW_INVALID &&
          session->live.status.current_camera == 0 && session->live.status.frame == 6 &&
          placement->current == 0 && placement->next_point == next_point);
    camera_count = session->live.status.camera_count;
    CHECK(mm_preview_frame_camera_projection(session, camera_count, &guide) == MM_PREVIEW_CAMERA_INVALID && !guide.valid);
    CHECK(mm_preview_frame_with_camera(session, camera_count, &probe, render_invalid_camera_frame) == MM_PREVIEW_CAMERA_INVALID &&
          probe.called == 1 && session->live.status.current_camera == 0 && placement->next_point == next_point);

    session->playback.presentation.cursor.finished = 1;
    session->playback.presentation.frames.presented_scene = 0;
    CHECK(mm_preview_frame_evaluate(session, 6) == MM_PREVIEW_LIVE_OK && session->playback.presentation.cursor.finished &&
          session->playback.presentation.frames.presented_scene == 0);
    staged.camera = camera_count;
    CHECK(mm_preview_frame_apply_camera_edits(session, &staged_edits) == MM_PREVIEW_LIVE_CAMERA_INDEX);
    CHECK(mm_preview_live_camera_add(&session->live, 7, camera_count) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_evaluate(session, 7) == MM_PREVIEW_LIVE_CAMERA_INDEX && session->live.status.frame == 6);
    /* Admit the slot at the view boundary so the background reader rejects it. */
    ++session->live.status.camera_count;
    CHECK(mm_preview_frame_apply_camera_edits(session, &staged_edits) == MM_PREVIEW_LIVE_CAMERA);
    session->live.status.camera_count = camera_count;
    CHECK(session->live.status.ready && session->live.status.frame == 6 && session->live.status.current_camera == 0 &&
          session->playback.presentation.frames.presented_scene == 0);
    CHECK(mm_preview_frame_render_owned(session, &view, &reopened, 0, NULL) == MM_PREVIEW_OK);
    CHECK(!memcmp(original.image.rgba, reopened.image.rgba, pixels * 4));
    staged.camera = 1;
    CHECK(mm_preview_frame_apply_camera_edits(session, &staged_edits) == MM_PREVIEW_LIVE_OK &&
          session->live.status.current_camera == 1 && session->playback.presentation.cursor.finished &&
          session->playback.presentation.frames.presented_scene < 0);
    staged_edits.count = 0;
    CHECK(mm_preview_frame_apply_camera_edits(session, &staged_edits) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_seek(session, 6) == MM_PREVIEW_LIVE_OK && session->live.status.current_camera == 0 &&
          !session->playback.presentation.cursor.finished);

    CHECK(mm_preview_frame_set_camera(session, 1) == 1 && session->live.status.current_camera == 1);
    CHECK(mm_preview_frame_render_owned(session, &view, &edited, 0, NULL) == MM_PREVIEW_OK);
    CHECK(memcmp(original.image.rgba, edited.image.rgba, pixels * 4));
    CHECK(mm_preview_frame_camera_history(session, 0) == 1 && session->live.status.current_camera == 0);
    CHECK(mm_preview_frame_render_owned(session, &view, &reopened, 0, NULL) == MM_PREVIEW_OK);
    CHECK(!memcmp(original.image.rgba, reopened.image.rgba, pixels * 4));
    CHECK(!mm_preview_frame_set_camera(session, session->live.status.camera_count));
    CHECK(mm_preview_frame_camera_history(session, 1) == 1 && session->live.status.current_camera == 1);
    CHECK(mm_preview_frame_playback_select(session, 1) == MM_PREVIEW_ADMIT_OK && session->live.status.current_camera == 1);
    CHECK(mm_preview_frame_camera_history(session, 0) == 1 && session->live.status.asset_number != scene);
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_seek(session, 6) == MM_PREVIEW_LIVE_OK && session->live.status.current_camera == 0);
    CHECK(mm_preview_frame_camera_history(session, 1) == 1 && session->live.status.current_camera == 1);
    CHECK(mm_preview_frame_seek(session, 1) == MM_PREVIEW_LIVE_OK && session->live.status.current_camera == 0);
    CHECK(mm_preview_frame_set_camera(session, 2) == 1 && session->live.status.current_camera == 2);
    CHECK(mm_preview_frame_save_as(session, output) == MM_NATIVE_ARCHIVE_SAVE_OK);
    CHECK(mm_preview_frame_camera_history(session, 0) == 1 && session->live.status.current_camera == 0);
    CHECK(mm_preview_frame_save_as(session, output) == MM_NATIVE_ARCHIVE_SAVE_PUBLISH);
    CHECK(mm_preview_frame_save_as(session, source) == MM_NATIVE_ARCHIVE_SAVE_PUBLISH);

    CHECK(reopen_movie(host, source, resources));
    session = host->session;
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK && session->live.status.current_camera == 0);
    CHECK(mm_preview_frame_seek(session, 6) == MM_PREVIEW_LIVE_OK && session->live.status.current_camera == 0);
    CHECK(reopen_movie(host, output, resources));
    session = host->session;
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK && session->live.status.current_camera == 2);
    CHECK(session->live.status.asset_number == scene && session->live.status.reported_actors == 4);
    CHECK(!mm_preview_frame_camera_history(session, 0));
    graph = mm_native_archive_input_graph(&session->assets);
    graph.access(graph.context, &chunks);
    CHECK(mm_chunk_link_number(&chunks, MM_SCENE_CHUNK, scene, 0, MM_SCENE_THUMBNAIL_CHUNK, &thumbnail) == MM_CHUNK_NOT_FOUND);
    CHECK(mm_preview_frame_seek(session, 5) == MM_PREVIEW_LIVE_OK && session->live.status.current_camera == 2);
    CHECK(mm_preview_frame_seek(session, 6) == MM_PREVIEW_LIVE_OK && session->live.status.current_camera == 1);
    CHECK(mm_preview_frame_render_owned(session, &view, &reopened, 0, NULL) == MM_PREVIEW_OK);
    CHECK(!memcmp(edited.image.rgba, reopened.image.rgba, pixels * 4));
    CHECK(mm_preview_frame_playback_select(session, 1) == MM_PREVIEW_ADMIT_OK && session->live.status.current_camera == 1);
    CHECK(mm_preview_frame_seek(session, 15) == MM_PREVIEW_LIVE_OK && session->live.status.current_camera == 0);
    result = 1;
done:
    mm_preview_owned_frame_clear(&reopened);
    mm_preview_owned_frame_clear(&edited);
    mm_preview_owned_frame_clear(&original);
    return result;
}

static int check_range_schedule(MMPreviewSession *session)
{
    PlaybackSound sound = {0};
    MMPreviewPlaybackAudio audio = {NULL, record_sound, NULL, pending_sound, cut_sound, stop_sound, measure_fixture_wave, NULL, NULL};
    MMMovieTimingRange timing;
    MMPolledMovieResult update;
    int result = 0;
    audio.context = &sound;
    mm_preview_frame_playback_audio(session, &audio);
    CHECK(mm_preview_frame_seek(session, 4) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 0, 0, &update) == 1);
    CHECK(mm_movie_sound_schedule_range(session->playback.schedule, 0, &timing) &&
          timing.first == -2 && timing.last == 33);
    CHECK(mm_preview_frame_set_scene_range(session, -3, 34) == 1);
    CHECK(mm_movie_sound_schedule_range(session->playback.schedule, 0, &timing) &&
          timing.first == -3 && timing.last == 34);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 0, 0, &update) == 1);
    CHECK(mm_movie_sound_schedule_range(session->playback.schedule, 0, &timing) &&
          timing.first == -3 && timing.last == 34);
    CHECK(mm_preview_frame_scene_history(session, 0) == 1);
    CHECK(mm_movie_sound_schedule_range(session->playback.schedule, 0, &timing) &&
          timing.first == -2 && timing.last == 33);
    CHECK(mm_preview_frame_scene_history(session, 1) == 1);
    CHECK(mm_movie_sound_schedule_range(session->playback.schedule, 0, &timing) &&
          timing.first == -3 && timing.last == 34);
    CHECK(mm_preview_frame_scene_history(session, 0) == 1);
    result = 1;
done:
    mm_preview_frame_playback_audio(session, NULL);
    return result;
}

static int range_movie_sequence(MMPreviewSession *session)
{
    MMPolledMovieResult update;
    MMI32 previous_scene = 0, previous_frame = -2;
    unsigned poll, frames = 1;
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    CHECK(session->live.publication.frame == -2);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 0, 0, &update) == 1);
    for (poll = 0; poll < 150 && update.playing; ++poll)
    {
        const MMI32 scene = session->playback.selected, frame = session->live.publication.frame;
        CHECK(mm_preview_frame_playback_update(session, 1, 0, 167, 0, &update) == 1);
        if (scene == session->playback.selected && frame == session->live.publication.frame)
            continue;
        if (session->playback.selected != previous_scene)
            CHECK(previous_scene == 0 && previous_frame == 33 && session->live.publication.frame == 0);
        else
            CHECK(session->live.publication.frame == previous_frame + 1);
        previous_scene = session->playback.selected;
        previous_frame = session->live.publication.frame;
        ++frames;
    }
    CHECK(!update.playing && frames == 68 && previous_scene == 1 && previous_frame == 31);
    return 1;
done:
    return 0;
}

static int range_edit_roundtrip(PreviewHost *host, const char *source, const char *output,
                                const char *const *resources)
{
    MMPreviewSession *session;
    MMPreviewOwnedFrame opening = {0}, cut = {0}, reopened = {0};
    MMPreviewView view = {0};
    const MMPreviewLiveCamera *cameras;
    MMU32 second_camera;
    size_t bytes;
    int result = 0;
    view.width = 544;
    view.height = 306;
    view.vertical_fov = 45;
    view.zoom = 1;
    view.object = -1;
    view.authored = view.output_resolution = view.fit_depth = 1;
    bytes = (size_t)view.width * view.height * 4;
    CHECK(reopen_movie(host, source, resources));
    session = host->session;
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_set_camera(session, 2) == 1);
    CHECK(mm_preview_frame_stage_range(session, 2, 33) == MM_PREVIEW_LIVE_RANGE && session->live.status.first == 1);
    CHECK(mm_preview_frame_stage_range(session, -2, 33) == MM_PREVIEW_LIVE_OK);
    CHECK(session->live.status.first == -2 && session->live.status.last == 33 && session->live.publication.frame == 1);
    CHECK(mm_preview_frame_evaluate(session, -2) == MM_PREVIEW_LIVE_OK && session->live.status.current_camera == 2);
    CHECK(mm_preview_frame_stage_range(session, 1, 30) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_evaluate(session, 1) == MM_PREVIEW_LIVE_OK && session->live.status.current_camera == 2);
    CHECK(!mm_preview_frame_set_scene_range(session, 2, 33));
    CHECK(!mm_preview_frame_set_scene_range(session, -2, 29));
    CHECK(mm_preview_frame_set_scene_range(session, -2, 33) == 1);
    CHECK(session->live.status.first == -2 && session->live.status.last == 33 && session->live.publication.frame == 1);
    CHECK(mm_preview_frame_set_camera(session, 1) == 1);
    CHECK(mm_preview_frame_seek(session, 33) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_scene_history(session, 0) == 1);
    CHECK(mm_preview_frame_scene_history(session, 0) == 1);
    CHECK(session->live.status.first == 1 && session->live.status.last == 30 && session->live.publication.frame == 30);
    CHECK(mm_preview_frame_scene_history(session, 1) == 1);
    CHECK(mm_preview_frame_scene_history(session, 1) == 1);
    CHECK(mm_preview_frame_seek(session, -1) == MM_PREVIEW_LIVE_OK && session->live.status.current_camera == 2);
    CHECK(mm_preview_frame_set_camera(session, 0) == 1);
    CHECK(!mm_preview_frame_set_scene_range(session, 0, 33) && session->live.status.first == -2);
    CHECK(mm_preview_frame_scene_history(session, 0) == 1 && session->live.status.current_camera == 2);
    CHECK(check_range_schedule(session));
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    CHECK(session->live.publication.frame == -2 && session->live.status.current_camera == 2);
    CHECK(mm_preview_frame_render_owned(session, &view, &opening, 0, NULL) == MM_PREVIEW_OK);
    CHECK(mm_preview_frame_seek(session, 1) == MM_PREVIEW_LIVE_OK && session->live.status.current_camera == 1);
    CHECK(mm_preview_frame_render_owned(session, &view, &cut, 0, NULL) == MM_PREVIEW_OK);

    CHECK(mm_preview_frame_playback_select(session, 1) == MM_PREVIEW_ADMIT_OK);
    second_camera = session->live.status.current_camera;
    CHECK(mm_preview_frame_set_scene_range(session, 0, 31) == 1);
    CHECK(mm_preview_frame_seek(session, 0) == MM_PREVIEW_LIVE_OK && session->live.status.current_camera == second_camera);
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK && session->live.status.first == -2);
    CHECK(mm_preview_frame_scene_history(session, 0) == 1 && session->live.status.first == -2);
    CHECK(mm_preview_frame_playback_select(session, 1) == MM_PREVIEW_ADMIT_OK && session->live.status.first == 1);
    CHECK(mm_preview_frame_scene_history(session, 1) == 1 && session->live.status.first == 0);
    CHECK(range_movie_sequence(session));
    CHECK(mm_preview_frame_save_as(session, output) == MM_NATIVE_ARCHIVE_SAVE_OK);
    CHECK(reopen_movie(host, output, resources));
    session = host->session;
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    CHECK(session->live.status.last == 33 && session->live.publication.frame == -2 && session->live.status.current_camera == 2);
    CHECK(mm_preview_frame_render_owned(session, &view, &reopened, 0, NULL) == MM_PREVIEW_OK);
    CHECK(!memcmp(opening.image.rgba, reopened.image.rgba, bytes));
    CHECK(mm_preview_frame_seek(session, 1) == MM_PREVIEW_LIVE_OK && session->live.status.current_camera == 1);
    CHECK(mm_preview_frame_render_owned(session, &view, &reopened, 0, NULL) == MM_PREVIEW_OK);
    CHECK(!memcmp(cut.image.rgba, reopened.image.rgba, bytes));
    CHECK(mm_preview_frame_playback_select(session, 1) == MM_PREVIEW_ADMIT_OK && session->live.status.last == 31);
    cameras = (const MMPreviewLiveCamera *)session->live.original_cameras.storage.buffers[0].data;
    CHECK(session->live.original_cameras.count == 2 && cameras[0].frame == 0 && cameras[0].camera == second_camera &&
          cameras[1].frame == 15);
    CHECK(range_movie_sequence(session));
    result = 1;
done:
    mm_preview_owned_frame_clear(&reopened);
    mm_preview_owned_frame_clear(&cut);
    mm_preview_owned_frame_clear(&opening);
    return result;
}

static int same_actor_frame(const MMPreviewActorInfo *base, const MMPreviewActorInfo *current, MMI32 dx)
{
    return base->visible && current->visible && base->actor == current->actor &&
           base->action == current->action && base->cel == current->cel &&
           current->position.dxr == base->position.dxr + dx && current->position.dyr == base->position.dyr &&
           current->position.dzr == base->position.dzr;
}

static int pose_edit_roundtrip(PreviewHost *host, const char *source, const char *output,
                               const char *const *resources)
{
    static const MMPreviewActorShape shape = {{0, 0, -1, 0, 1, 0, 1, 0, 0}, {1.5f, .75f, 1.25f}};
    static const float move[3] = {20, 0, 0}, zero[3] = {0, 0, 0};
    const MMI32 displacement = 20 * 65536L;
    MMPreviewActorShape invalid = shape;
    MMPreviewSession *session;
    const MMPreviewActor *actor;
    MMPreviewActorInfo base, later, shared, current;
    MMActorMatrix root;
    MMPreviewOwnedFrame edited = {0}, reopened = {0};
    MMPreviewView view = {0};
    size_t bytes;
    int result = 0;
    view.width = 544;
    view.height = 306;
    view.vertical_fov = 45;
    view.zoom = 1;
    view.object = -1;
    view.authored = view.output_resolution = view.fit_depth = 1;
    bytes = (size_t)view.width * view.height * 4;
    invalid.scale[0] = 0;

    CHECK(reopen_movie(host, source, resources));
    session = host->session;
    CHECK(mm_preview_frame_playback_select(session, 1) == MM_PREVIEW_ADMIT_OK);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, 0), &shared);
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    actor = mm_preview_live_actor_view(&session->live, 0);
    mm_preview_actor_info(actor, &base);
    CHECK(base.actor == 0 && base.number == shared.number);
    CHECK(mm_preview_frame_seek(session, 8) == MM_PREVIEW_LIVE_OK);
    mm_preview_actor_info(actor, &later);
    CHECK(mm_preview_frame_seek(session, 1) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_place_actor(session, 0, zero, NULL) == 1);
    CHECK(mm_preview_frame_place_actor(session, session->live.original_actors, move, &shape) == 0);
    CHECK(mm_preview_frame_place_actor(session, 0, move, &invalid) == 0);
    mm_preview_actor_info(actor, &current);
    CHECK(same_actor_frame(&base, &current, 0) && !mm_preview_frame_scene_history(session, 0));
    CHECK(mm_preview_frame_place_actor(session, 0, move, &shape) == 1);
    mm_preview_actor_info(actor, &current);
    CHECK(same_actor_frame(&base, &current, displacement));

    CHECK(mm_preview_frame_set_camera(session, 2) == 1);
    CHECK(mm_preview_frame_set_scene_range(session, 0, 31) == 1);
    CHECK(mm_preview_frame_scene_history(session, 0) == 1 && session->live.status.first == 1);
    CHECK(mm_preview_frame_scene_history(session, 0) == 1 && session->live.status.current_camera == 0);
    CHECK(mm_preview_frame_scene_history(session, 0) == 1);
    mm_preview_actor_info(actor, &current);
    CHECK(same_actor_frame(&base, &current, 0) && actor->shape.rotation[0] == 1 && actor->shape.scale[0] == 1);
    CHECK(mm_preview_frame_playback_select(session, 1) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_scene_history(session, 1) == 1);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, 0), &current);
    CHECK(current.number == shared.number && same_actor_frame(&shared, &current, 0));

    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    actor = mm_preview_live_actor_view(&session->live, 0);
    mm_preview_actor_info(actor, &current);
    CHECK(same_actor_frame(&base, &current, displacement) && actor->shape.rotation[2] == -1 && actor->shape.scale[0] == 1.5f);
    CHECK(mm_preview_frame_seek(session, 8) == MM_PREVIEW_LIVE_OK);
    mm_preview_actor_info(actor, &current);
    CHECK(same_actor_frame(&later, &current, displacement));
    root = mm_body_owner_state(actor->body)->shape.bindings[0].matrix;
    CHECK(mm_preview_frame_render_owned(session, &view, &edited, 0, NULL) == MM_PREVIEW_OK);
    CHECK(mm_preview_frame_save_as(session, output) == MM_NATIVE_ARCHIVE_SAVE_OK);

    CHECK(reopen_movie(host, output, resources));
    session = host->session;
    CHECK(mm_preview_frame_playback_select(session, 1) == MM_PREVIEW_ADMIT_OK);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, 0), &current);
    CHECK(current.number == shared.number && same_actor_frame(&shared, &current, 0));
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    actor = mm_preview_live_actor_view(&session->live, 0);
    mm_preview_actor_info(actor, &current);
    CHECK(current.number != base.number && same_actor_frame(&base, &current, displacement));
    CHECK(mm_preview_frame_seek(session, 8) == MM_PREVIEW_LIVE_OK);
    mm_preview_actor_info(actor, &current);
    CHECK(same_actor_frame(&later, &current, displacement));
    CHECK(!memcmp(&root, &mm_body_owner_state(actor->body)->shape.bindings[0].matrix, sizeof(root)));
    CHECK(mm_preview_frame_render_owned(session, &view, &reopened, 0, NULL) == MM_PREVIEW_OK);
    CHECK(!memcmp(edited.image.rgba, reopened.image.rgba, bytes));
    result = 1;
done:
    mm_preview_owned_frame_clear(&reopened);
    mm_preview_owned_frame_clear(&edited);
    return result;
}

static int audition_action(MMPreviewSession *session)
{
    MMPolledMovieResult update;
    return mm_preview_frame_seek(session, 4) == MM_PREVIEW_LIVE_OK &&
           mm_preview_frame_playback_update(session, 1, 0, 0, 0, &update) == 1;
}

static int action_edit_roundtrip(PreviewHost *host, const char *source, const char *output,
                                 const char *const *resources)
{
    static const float move[3] = {12, 0, 0};
    static const MMPreviewActorShape shape = {{0, 0, -1, 0, 1, 0, 1, 0, 0}, {1.5f, 1, 1}};
    MMPreviewSession *session;
    const MMPreviewActor *actor;
    MMPreviewActorInfo original, current, changed;
    PlaybackSound edited = {0}, reopened = {0};
    MMPreviewPlaybackAudio audio = {NULL, record_sound, NULL, pending_sound, cut_sound, stop_sound,
                                   measure_fixture_wave, NULL, NULL};
    MMActorMatrix root;
    MMI32 last;
    unsigned i;
    int measures, result = 0;
    CHECK(reopen_movie(host, source, resources));
    session = host->session;
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    audio.context = &edited;
    mm_preview_frame_playback_audio(session, &audio);
    CHECK(audition_action(session) && edited.count == 3);
    measures = edited.measures;
    edited.count = 0;
    actor = mm_preview_live_actor_view(&session->live, 0);
    mm_preview_actor_info(actor, &original);
    CHECK(original.actor == 0 && original.visible && original.action == 1);
    CHECK(mm_preview_frame_set_actor_action(session, 0, 0, -1, 1) == 0);
    CHECK(!mm_preview_frame_scene_history(session, 0));
    CHECK(mm_preview_frame_place_actor(session, 0, move, &shape) == 1);
    CHECK(mm_preview_frame_set_actor_action(session, 0, 0, 0, 1) == 1);
    actor = mm_preview_live_actor_view(&session->live, 0);
    mm_preview_actor_info(actor, &current);
    CHECK(current.action == 0 && current.cel == 0 && actor->state.frozen && actor->shape.scale[0] == 1.5f);
    last = session->live.status.last;
    CHECK(last > 30);
    CHECK(mm_preview_frame_scene_history(session, 0) == 1 && session->live.status.last == 30);
    actor = mm_preview_live_actor_view(&session->live, 0);
    mm_preview_actor_info(actor, &current);
    CHECK(same_actor_frame(&original, &current, 12 * 65536L) && actor->shape.scale[0] == 1.5f);

    CHECK(mm_preview_frame_playback_select(session, 1) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_scene_history(session, 1) == 1 && session->live.status.last == 30);
    CHECK(mm_preview_frame_seek(session, 4) == MM_PREVIEW_LIVE_OK);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, 0), &current);
    CHECK(current.number == original.number && same_actor_frame(&original, &current, 0));
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK && session->live.status.last == last);
    CHECK(audition_action(session) && edited.measures > measures);
    CHECK(edited.count == 2 && edited.requests[0].cue.frame == 3 && sound_offset(edited.requests, 8000) &&
          edited.requests[1].cue.queue && sound_offset(edited.requests + 1, 0));
    CHECK(mm_preview_frame_seek(session, 8) == MM_PREVIEW_LIVE_OK);
    actor = mm_preview_live_actor_view(&session->live, 0);
    mm_preview_actor_info(actor, &changed);
    CHECK(changed.action == 0 && changed.cel == 0 && actor->state.frozen);
    root = mm_body_owner_state(actor->body)->shape.bindings[0].matrix;
    CHECK(mm_preview_frame_set_actor_action(session, 0, 1, 0, 0) == 1);
    actor = mm_preview_live_actor_view(&session->live, 0);
    CHECK(actor->state.action == 1 && !actor->state.frozen);
    CHECK(mm_preview_frame_scene_history(session, 0) == 1 && session->live.status.last == last);
    actor = mm_preview_live_actor_view(&session->live, 0);
    CHECK(actor->state.action == 0 && actor->state.frozen);
    CHECK(mm_preview_frame_save_as(session, output) == MM_NATIVE_ARCHIVE_SAVE_OK);

    CHECK(reopen_movie(host, output, resources));
    session = host->session;
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK && session->live.status.last == last);
    audio.context = &reopened;
    mm_preview_frame_playback_audio(session, &audio);
    CHECK(audition_action(session) && reopened.count == edited.count);
    for (i = 0; i < reopened.count; ++i)
    {
        const PlayedCue *a = edited.requests + i, *b = reopened.requests + i;
        CHECK(a->number == b->number && !memcmp(&a->cue, &b->cue, sizeof(a->cue)) &&
              !mm_audio_count_compare(a->offset, b->offset));
    }
    CHECK(mm_preview_frame_seek(session, 8) == MM_PREVIEW_LIVE_OK);
    actor = mm_preview_live_actor_view(&session->live, 0);
    mm_preview_actor_info(actor, &current);
    CHECK(current.number != original.number && same_actor_frame(&changed, &current, 0) && actor->state.frozen);
    CHECK(!memcmp(&root, &mm_body_owner_state(actor->body)->shape.bindings[0].matrix, sizeof(root)));
    CHECK(mm_preview_frame_playback_select(session, 1) == MM_PREVIEW_ADMIT_OK && session->live.status.last == 30);
    CHECK(mm_preview_frame_seek(session, 4) == MM_PREVIEW_LIVE_OK);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, 0), &current);
    CHECK(current.number == original.number && same_actor_frame(&original, &current, 0));
    result = 1;
done:
    if (host->session)
        mm_preview_frame_playback_audio(host->session, NULL);
    return result;
}

static void read_route_point(const void *points, size_t index, MMActorAnimationPoint *out)
{
    *out = ((const MMActorAnimationPoint *)points)[index];
}

static int route_sound_trace(MMPreviewSession *session, PlaybackSound *sound)
{
    MMPreviewPlaybackAudio audio = {NULL, record_sound, NULL, pending_sound, cut_sound, stop_sound, measure_fixture_wave, NULL, NULL};
    MMPolledMovieResult update;
    unsigned tick;
    int result = 0;
    audio.context = sound;
    mm_preview_frame_playback_audio(session, &audio);
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    for (tick = 0; tick < 32 && session->live.publication.frame < 24; ++tick)
        CHECK(mm_preview_frame_playback_update(session, 1, 0, 167, 0, &update) == 1);
    result = session->playback.selected == 0 && session->live.publication.frame == 24;
done:
    mm_preview_frame_playback_audio(session, NULL);
    return result;
}

static int same_sound_trace(const PlaybackSound *left, const PlaybackSound *right)
{
    size_t i;
    if (left->count != right->count)
        return 0;
    for (i = 0; i < left->count; ++i)
    {
        const PlayedCue *a = left->requests + i, *b = right->requests + i;
        if (a->frame != b->frame || a->scene != b->scene || a->number != b->number ||
            memcmp(&a->cue, &b->cue, sizeof(a->cue)) || mm_audio_count_compare(a->offset, b->offset))
            return 0;
    }
    return 1;
}

static int isolated_action_output(MMPreviewSession *session, const MMPreviewActor *actor)
{
    const void *body = actor->body;
    const MMI32 action = actor->state.action;
    const MMI32 cel = actor->state.cel;
    const MMI32 frame_number = session->live.publication.frame;
    MMPreviewView view = {0};
    MMPreviewOwnedFrame image = {0};
    MMPreviewOwnedIsolatedFrame frame = {0};
    float clip[24];
    int clip_valid = 0;
    int result, restored;
    view.width = 160;
    view.height = 180;
    view.object = -1;
    view.zoom = 1;
    view.vertical_fov = 45;
    frame.frame = &image;
    frame.view = &view;
    result = mm_preview_frame_render_owned_action(session, 0, action, cel, clip, &clip_valid, &frame);
    if (result != MM_PREVIEW_ACTION_OK || !image.image.rgba || !clip_valid)
    {
        mm_preview_owned_frame_clear(&image);
        return 0;
    }
    view.rasterizer = 1;
    result = mm_preview_frame_render_owned_action(session, 0, action, cel, clip, &clip_valid, &frame);
    restored = result == MM_PREVIEW_ACTION_FAILED && frame.render_status == MM_PREVIEW_INVALID && clip_valid &&
               !image.image.rgba && !image.image.width && actor->body == body && actor->state.action == action &&
               actor->state.cel == cel && session->live.publication.frame == frame_number;
    mm_preview_owned_frame_clear(&image);
    return restored;
}

static int route_edit_roundtrip(PreviewHost *host, const char *source, const char *output,
                                const char *const *resources)
{
    static const float move[3] = {12, 0, 0};
    static const MMPreviewActorShape shape = {{0, 0, -1, 0, 1, 0, 1, 0, 0}, {1.5f, 1, 1}};
    static const MMActorAnimationPoint tweak = {0, 7, 0}, outside = {FLT_MAX, 0, 0};
    static const MMActorAnimationPoint samples[] = {{0, 0, 12}, {10, 0, 20}, {22, 0, 24}};
    MMActorAnimation edit = {MM_ACTOR_ANIMATION_TWEAK, 0, 0, 0, 0, &tweak, 1, read_route_point};
    PlaybackSound original_sounds = {0}, edited_sounds = {0}, saved_sounds = {0};
    MMPreviewSession *session;
    const MMPreviewActor *actor;
    MMPreviewActorInfo original, untouched, current, routed, second_before, second_routed;
    MMActorRoutePoint terminal, end;
    MMActorMatrix root, second_root;
    MMI32 original_points, recorded_points, second_points, last;
    int result = 0;
    CHECK(reopen_movie(host, source, resources));
    session = host->session;
    CHECK(route_sound_trace(session, &original_sounds) && original_sounds.count == 6);
    CHECK(mm_preview_frame_seek(session, 8) == MM_PREVIEW_LIVE_OK);
    actor = mm_preview_live_actor_view(&session->live, 0);
    mm_preview_actor_info(actor, &untouched);
    original_points = mm_actor_path_count(actor->route);
    CHECK(original_points > 0 && mm_actor_path_get(actor->route, (MMU32)(original_points - 1), &terminal));
    CHECK(mm_preview_frame_seek(session, 4) == MM_PREVIEW_LIVE_OK);
    mm_preview_actor_info(actor, &original);
    CHECK(isolated_action_output(session, actor));
    CHECK(!mm_preview_frame_edit_actor_animation(session, 0, NULL));
    edit.points = &outside;
    CHECK(!mm_preview_frame_edit_actor_animation(session, 0, &edit) && !mm_preview_frame_scene_history(session, 0));
    edit.points = &tweak;
    CHECK(mm_preview_frame_place_actor(session, 0, move, &shape) == 1);
    CHECK(mm_preview_frame_edit_actor_animation(session, 0, &edit) == 1);
    actor = mm_preview_live_actor_view(&session->live, 0);
    mm_preview_actor_info(actor, &current);
    CHECK(current.position.dyr == original.position.dyr + 7 * 65536L);
    CHECK(mm_preview_frame_scene_history(session, 0) == 1);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, 0), &current);
    CHECK(same_actor_frame(&original, &current, 12 * 65536L));
    CHECK(mm_preview_frame_scene_history(session, 1) == 1);

    CHECK(mm_preview_frame_seek(session, 5) == MM_PREVIEW_LIVE_OK);
    edit.kind = MM_ACTOR_ANIMATION_RECORD;
    edit.points = samples;
    edit.point_count = 0;
    CHECK(!mm_preview_frame_edit_actor_animation(session, 0, &edit));
    edit.point_count = sizeof(samples) / sizeof(samples[0]);
    CHECK(mm_preview_frame_edit_actor_animation(session, 0, &edit) == 1);
    actor = mm_preview_live_actor_view(&session->live, 0);
    recorded_points = mm_actor_path_count(actor->route);
    CHECK(recorded_points > original_points && mm_actor_path_get(actor->route, (MMU32)(recorded_points - 1), &end));
    CHECK(!memcmp(&end, &terminal, sizeof(end)) && session->live.publication.frame == 5);
    CHECK(mm_preview_frame_seek(session, 8) == MM_PREVIEW_LIVE_OK);
    mm_preview_actor_info(actor, &routed);
    CHECK(routed.visible && routed.position.dzr != untouched.position.dzr);

    edit.replace = 1;
    CHECK(mm_preview_frame_edit_actor_animation(session, 0, &edit) == 1);
    actor = mm_preview_live_actor_view(&session->live, 0);
    CHECK(mm_actor_path_get(actor->route, (MMU32)(mm_actor_path_count(actor->route) - 1), &end));
    CHECK(memcmp(&end, &terminal, sizeof(end)));
    CHECK(mm_preview_frame_playback_select(session, 1) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_scene_history(session, 0) == 1);
    CHECK(mm_preview_frame_seek(session, 8) == MM_PREVIEW_LIVE_OK);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, 0), &current);
    CHECK(current.number == original.number && same_actor_frame(&untouched, &current, 0));

    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_seek(session, 12) == MM_PREVIEW_LIVE_OK);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, 1), &second_before);
    edit.freeze = 1;
    CHECK(mm_preview_frame_edit_actor_animation(session, 1, &edit) == 1);
    CHECK(mm_preview_frame_seek(session, 20) == MM_PREVIEW_LIVE_OK);
    actor = mm_preview_live_actor_view(&session->live, 1);
    mm_preview_actor_info(actor, &second_routed);
    second_points = mm_actor_path_count(actor->route);
    second_root = mm_body_owner_state(actor->body)->shape.bindings[0].matrix;
    CHECK(second_routed.visible && second_routed.position.dzr != second_before.position.dzr && second_points > 2);

    CHECK(route_sound_trace(session, &edited_sounds) && edited_sounds.count >= 3);
    CHECK(!same_sound_trace(&original_sounds, &edited_sounds));
    CHECK(mm_preview_frame_seek(session, 8) == MM_PREVIEW_LIVE_OK);
    actor = mm_preview_live_actor_view(&session->live, 0);
    mm_preview_actor_info(actor, &current);
    CHECK(same_actor_frame(&routed, &current, 0) && actor->shape.scale[0] == 1.5f);
    root = mm_body_owner_state(actor->body)->shape.bindings[0].matrix;
    last = session->live.status.last;
    CHECK(mm_preview_frame_save_as(session, output) == MM_NATIVE_ARCHIVE_SAVE_OK);

    CHECK(reopen_movie(host, output, resources));
    session = host->session;
    CHECK(route_sound_trace(session, &saved_sounds) && same_sound_trace(&edited_sounds, &saved_sounds));
    CHECK(session->live.status.last == last && mm_preview_frame_seek(session, 8) == MM_PREVIEW_LIVE_OK);
    actor = mm_preview_live_actor_view(&session->live, 0);
    mm_preview_actor_info(actor, &current);
    CHECK(current.number != original.number && same_actor_frame(&routed, &current, 0));
    CHECK(mm_actor_path_count(actor->route) == recorded_points &&
          !memcmp(&root, &mm_body_owner_state(actor->body)->shape.bindings[0].matrix, sizeof(root)));
    CHECK(mm_preview_frame_seek(session, 4) == MM_PREVIEW_LIVE_OK);
    mm_preview_actor_info(actor, &current);
    CHECK(current.position.dyr == original.position.dyr + 7 * 65536L);
    CHECK(mm_preview_frame_seek(session, 20) == MM_PREVIEW_LIVE_OK);
    actor = mm_preview_live_actor_view(&session->live, 1);
    mm_preview_actor_info(actor, &current);
    CHECK(current.number != second_before.number && same_actor_frame(&second_routed, &current, 0));
    CHECK(mm_actor_path_count(actor->route) == second_points &&
          !memcmp(&second_root, &mm_body_owner_state(actor->body)->shape.bindings[0].matrix, sizeof(second_root)));
    CHECK(mm_preview_frame_playback_select(session, 1) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_seek(session, 8) == MM_PREVIEW_LIVE_OK);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, 0), &current);
    CHECK(current.number == original.number && same_actor_frame(&untouched, &current, 0));
    CHECK(mm_preview_frame_seek(session, 12) == MM_PREVIEW_LIVE_OK);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, 1), &current);
    CHECK(current.number == second_before.number && same_actor_frame(&second_before, &current, 0));
    result = 1;
done:
    return result;
}

typedef struct CostumeChoices
{
    MMPreviewCostumeChoice choices[2];
    unsigned found, selected, accessories;
} CostumeChoices;

static int find_costume_choices(void *context, const MMPreviewCostumeEntry *entry)
{
    CostumeChoices *choices = context;
    unsigned i;
    for (i = 0; i < 2; ++i)
        if (entry->choice.set == choices->choices[i].set && entry->choice.id == choices->choices[i].id)
        {
            choices->found |= 1U << i;
            if (entry->selected)
                choices->selected |= 1U << i;
            if (entry->accessory)
                choices->accessories |= 1U << i;
        }
    return 1;
}

static int selected_costume(const MMPreviewSession *session, MMI32 set, MMI32 id)
{
    CostumeChoices choices = {0};
    choices.choices[0].set = set;
    choices.choices[0].id = id;
    return mm_preview_frame_actor_costumes(session, 0, &choices, find_costume_choices) && (choices.selected & 1U);
}

static MMU32 accessory_model(const MMBodyShape *shape, MMI32 set)
{
    MMI32 i;
    for (i = 0; i < shape->part_count; ++i)
    {
        const MMBodyPartBinding *part = shape->bindings + i + 2;
        if (part->set == set && part->model_owner)
            return mm_model_owner_binding(part->model_owner)->number;
    }
    return (MMU32)-1;
}

static int costume_edit_roundtrip(PreviewHost *host, const char *source, const char *outfit, const char *motion,
                                  const char *const *resources)
{
    static const MMPreviewCostumeChoice defaults[] = {{1, 4}, {2, 1}};
    static const MMPreviewCostumeChoice changes[] = {{1, 8}, {2, 9}};
    static const MMPreviewCostumeChoice invalid[] = {{1, 8}, {2, 8}}, duplicate[] = {{1, 8}, {1, 4}};
    static const MMPreviewCostumeChoice extra = {3, 6};
    static const float move[3] = {26, 0, 0};
    static const MMActorAnimationPoint samples[] = {{0, 0, 12}, {10, 0, 20}, {22, 0, 24}};
    const MMActorAnimation route = {MM_ACTOR_ANIMATION_RECORD, 0, 1, 0, 0, samples,
                                    sizeof(samples) / sizeof(samples[0]), read_route_point};
    CostumeChoices choices = {{{1, 8}, {2, 9}}, 0, 0, 0};
    MMPreviewSession *session;
    MMChunkAccess chunks;
    const MMPreviewActor *actor;
    const MMBodyShape *shape;
    MMPreviewActorInfo original, routed, current;
    MMActorMatrix motion_root;
    MMPreviewOwnedFrame initial = {0}, changed = {0}, saved = {0};
    MMPreviewView view = {0};
    MMU32 original_path, original_events, path, events, original_model, changed_model, original_material;
    size_t pixels;
    int result = 0;
    view.width = 544;
    view.height = 306;
    view.vertical_fov = 45;
    view.zoom = 1;
    view.object = -1;
    view.authored = view.output_resolution = view.fit_depth = 1;
    pixels = (size_t)view.width * view.height * 4;

    CHECK(reopen_movie(host, source, resources));
    session = host->session;
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_seek(session, 5) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_actor_costumes(session, 0, &choices, find_costume_choices));
    CHECK(choices.found == 3 && choices.selected == 0 && choices.accessories == 1);
    CHECK(!mm_preview_frame_actor_costumes(session, 3, NULL, NULL));
    actor = mm_preview_live_actor_view(&session->live, 0);
    mm_preview_actor_info(actor, &original);
    shape = &mm_body_owner_state(actor->body)->shape;
    original_model = accessory_model(shape, 1);
    original_material = costume_number(shape, 2);
    CHECK(original_model != (MMU32)-1 && original_material != (MMU32)-1 && selected_costume(session, 2, 1));
    chunks = mm_archive_reader_access(session->assets.reader);
    CHECK(mm_chunk_link_number(&chunks, MM_ACTOR_CHUNK, original.number, 0, MM_ACTOR_ROUTE_CHUNK, &original_path) == MM_CHUNK_OK);
    CHECK(mm_chunk_link_number(&chunks, MM_ACTOR_CHUNK, original.number, 0, MM_ACTOR_EVENTS_CHUNK, &original_events) == MM_CHUNK_OK);
    CHECK(mm_preview_frame_edit_actor_costumes(session, 0, defaults, 2) == 1);
    CHECK(mm_preview_frame_edit_actor_costumes(session, 0, invalid, 2) == 0);
    CHECK(mm_preview_frame_edit_actor_costumes(session, 0, duplicate, 2) == 0);
    CHECK(!mm_preview_frame_scene_history(session, 0));
    /* Move the actor into the authored camera before comparing costume pixels. */
    CHECK(mm_preview_frame_place_actor(session, 0, move, NULL) == 1);
    CHECK(mm_preview_frame_render_owned(session, &view, &initial, 0, NULL) == MM_PREVIEW_OK);
    CHECK(mm_preview_frame_edit_actor_costumes(session, 0, changes, 2) == 1);
    CHECK(mm_preview_frame_edit_actor_costumes(session, 0, changes, 2) == 1);
    actor = mm_preview_live_actor_view(&session->live, 0);
    mm_preview_actor_info(actor, &current);
    shape = &mm_body_owner_state(actor->body)->shape;
    changed_model = accessory_model(shape, 1);
    CHECK(same_actor_frame(&original, &current, 26 * 65536L) && session->live.status.last == 30);
    CHECK(changed_model != (MMU32)-1 && changed_model != original_model && selected_costume(session, 2, 9));
    CHECK(costume_number(shape, 2) != original_material);
    CHECK(mm_preview_frame_render_owned(session, &view, &changed, 0, NULL) == MM_PREVIEW_OK);
    CHECK(memcmp(initial.image.rgba, changed.image.rgba, pixels));
    CHECK(mm_preview_frame_scene_history(session, 0) == 1);
    CHECK(mm_preview_frame_render_owned(session, &view, &saved, 0, NULL) == MM_PREVIEW_OK);
    CHECK(!memcmp(initial.image.rgba, saved.image.rgba, pixels));
    CHECK(mm_preview_frame_playback_select(session, 1) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_scene_history(session, 1) == 1);
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    actor = mm_preview_live_actor_view(&session->live, 0);
    shape = &mm_body_owner_state(actor->body)->shape;
    CHECK(mm_preview_frame_seek(session, 4) == MM_PREVIEW_LIVE_OK && accessory_model(shape, 1) == original_model);
    CHECK(mm_preview_frame_seek(session, 5) == MM_PREVIEW_LIVE_OK && accessory_model(shape, 1) == changed_model);
    CHECK(selected_costume(session, 2, 9));
    CHECK(mm_preview_frame_seek(session, 8) == MM_PREVIEW_LIVE_OK && selected_costume(session, 2, 5));
    CHECK(mm_preview_frame_save_as(session, outfit) == MM_NATIVE_ARCHIVE_SAVE_OK);

    CHECK(mm_preview_frame_seek(session, 6) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_edit_actor_animation(session, 0, &route) == 1);
    CHECK(mm_preview_frame_seek(session, 10) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_edit_actor_costumes(session, 0, &extra, 1) == 1);
    actor = mm_preview_live_actor_view(&session->live, 0);
    shape = &mm_body_owner_state(actor->body)->shape;
    CHECK(selected_costume(session, 3, 6) && accessory_model(shape, 1) == changed_model);
    CHECK(mm_actor_path_count(actor->route) > 2);
    mm_preview_actor_info(actor, &routed);
    motion_root = shape->bindings[0].matrix;
    CHECK(mm_preview_frame_save_as(session, motion) == MM_NATIVE_ARCHIVE_SAVE_OK);

    CHECK(reopen_movie(host, outfit, resources));
    session = host->session;
    CHECK(mm_preview_frame_playback_select(session, 1) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_seek(session, 5) == MM_PREVIEW_LIVE_OK);
    actor = mm_preview_live_actor_view(&session->live, 0);
    shape = &mm_body_owner_state(actor->body)->shape;
    CHECK(actor->number == original.number && accessory_model(shape, 1) == original_model &&
          costume_number(shape, 2) == original_material);
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_seek(session, 5) == MM_PREVIEW_LIVE_OK && session->live.status.last == 30);
    actor = mm_preview_live_actor_view(&session->live, 0);
    CHECK(actor->number != original.number);
    chunks = mm_archive_reader_access(session->assets.reader);
    CHECK(mm_chunk_link_number(&chunks, MM_ACTOR_CHUNK, actor->number, 0, MM_ACTOR_ROUTE_CHUNK, &path) == MM_CHUNK_OK);
    CHECK(mm_chunk_link_number(&chunks, MM_ACTOR_CHUNK, actor->number, 0, MM_ACTOR_EVENTS_CHUNK, &events) == MM_CHUNK_OK);
    CHECK(path == original_path && events != original_events);
    CHECK(mm_preview_frame_render_owned(session, &view, &saved, 0, NULL) == MM_PREVIEW_OK);
    CHECK(!memcmp(changed.image.rgba, saved.image.rgba, pixels));

    CHECK(reopen_movie(host, motion, resources));
    session = host->session;
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_seek(session, 10) == MM_PREVIEW_LIVE_OK);
    actor = mm_preview_live_actor_view(&session->live, 0);
    shape = &mm_body_owner_state(actor->body)->shape;
    chunks = mm_archive_reader_access(session->assets.reader);
    CHECK(mm_chunk_link_number(&chunks, MM_ACTOR_CHUNK, actor->number, 0, MM_ACTOR_ROUTE_CHUNK, &path) == MM_CHUNK_OK);
    CHECK(path != original_path && selected_costume(session, 3, 6) && accessory_model(shape, 1) == changed_model);
    mm_preview_actor_info(actor, &current);
    CHECK(same_actor_frame(&routed, &current, 0) && !memcmp(&motion_root, &shape->bindings[0].matrix, sizeof(motion_root)));
    result = 1;
done:
    mm_preview_owned_frame_clear(&saved);
    mm_preview_owned_frame_clear(&changed);
    mm_preview_owned_frame_clear(&initial);
    return result;
}

typedef struct ExpectedActorName
{
    MMI32 id, references;
    const char *name;
} ExpectedActorName;

static int edited_rollcall(MMPreviewSession *session, const ExpectedActorName *names, MMU32 count)
{
    MMArchiveReader *reader = session->assets.reader;
    MMChunkAccess chunks = mm_archive_reader_access(reader);
    const MMMovieSessionRoot *root = mm_movie_session_root(mm_archive_reader_movie(reader));
    const MMMovieStringTable *table;
    MMMovieStringPage page;
    MMReadStream stream;
    MMU32 number, position, i;
    unsigned char order;
    int result = 0;
    CHECK(root && mm_chunk_link_number(&chunks, MM_MOVIE_CHUNK, root->number, 0, 0x47535420UL, &number) == MM_CHUNK_OK);
    CHECK(mm_chunk_find(&chunks, 0x47535420UL, number, &position) == MM_CHUNK_OK);
    CHECK(mm_archive_reader_payload(reader, position, &stream) == MM_ARCHIVE_READ_OK);
    CHECK(mm_read_exact(&stream, 0, &order, 1));
    CHECK(mm_archive_reader_strings(reader, position, &table) == MM_ARCHIVE_READ_OK);
    mm_movie_string_table_page(table, 0, 0, &page);
    CHECK(page.total == count && page.extra_bytes == MM_MOVIE_ACTOR_BYTES);
    for (i = 0; i < page.total; ++i)
    {
        MMMovieStringRow row;
        MMMovieActor actor;
        MMMemoryStream extra;
        CHECK(mm_movie_string_table_row(table, i, &row));
        CHECK(mm_memory_stream_init(&extra, row.extra, page.extra_bytes));
        CHECK(mm_movie_read_actor(&extra.stream, !order, &actor, NULL) == MM_MOVIE_OK);
        CHECK(actor.actor_id == names[i].id && actor.reference_count == names[i].references);
        if (names[i].name)
        {
            char utf8[32];
            size_t bytes;
            CHECK(mm_text_write_utf8(row.text, row.units, utf8, sizeof(utf8), &bytes) == 1);
            CHECK(bytes == strlen(names[i].name) && !memcmp(utf8, names[i].name, bytes));
        }
    }
    result = 1;
done:
    return result;
}

static int reject_actor_diagnostic(void *context)
{
    (void)context;
    return 0;
}

static int mounted_membership_recovery(PreviewHost *host, const char *source, const char *const *resources)
{
    const MMPreviewFrameActorDiagnostics diagnostics = {NULL, reject_actor_diagnostic, NULL};
    MMPreviewSession *session;
    MMMovieSceneJournal candidate;
    MMMovieActorMembershipJournal members = {0};
    MMMovieActorMembership member = {0};
    const MMMovieActorMembership *installed;
    const MMPreviewActor *removed, *retained;
    MMI32 selection = 1;
    int result = 0;
    CHECK(reopen_movie(host, source, resources));
    session = host->session;
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK && session->live.original_actors == 4);
    removed = mm_preview_live_actor_view(&session->live, 0);
    retained = mm_preview_live_actor_view(&session->live, 1);
    CHECK(removed && retained);
    member.actor.scene = session->live.status.asset_number;
    member.actor.number = removed->number;
    member.membership = MM_ACTOR_MEMBERSHIP_REMOVED;
    CHECK(mm_movie_membership_journal_init(&members, NULL, NULL) && mm_movie_membership_journal_set(&members, &member));
    candidate = session->scene_edits.journal;
    candidate.members = members;
    CHECK(mm_preview_frame_apply_actor_membership(session, &candidate, &candidate.actor_tracks, &selection, NULL) == 2);
    CHECK(session->live.original_actors == 3 && selection == 0 && mm_preview_live_actor_view(&session->live, 0) == retained);

    member.membership = MM_ACTOR_MEMBERSHIP_EXISTING;
    CHECK(mm_movie_membership_journal_set(&members, &member));
    candidate = session->scene_edits.journal;
    candidate.members = members;
    CHECK(mm_preview_frame_apply_actor_membership(session, &candidate, &candidate.actor_tracks, &selection, &diagnostics) == 0);
    CHECK(session->live.original_actors == 3 && selection == 0 && mm_preview_live_actor_view(&session->live, 0) == retained);
    installed = mm_movie_scene_member(&session->scene_edits.journal, member.actor.scene, member.actor.number);
    CHECK(installed && installed->membership == MM_ACTOR_MEMBERSHIP_REMOVED);
    CHECK(mm_preview_frame_apply_actor_membership(session, &candidate, &candidate.actor_tracks, &selection, NULL) == 2);
    CHECK(session->live.original_actors == 4 && selection == 1 && mm_preview_live_actor_view(&session->live, 1) == retained);
    result = 1;
done:
    mm_movie_membership_journal_dispose(&members);
    return result;
}

static int membership_edit_roundtrip(PreviewHost *host, const char *source, const char *output,
                                     const char *const *resources)
{
    static const char name[] = "Draft actor \xc3\xa9";
    static const ExpectedActorName rollcall[] = {{0, 1, NULL}, {1, 2, NULL}, {3, 2, NULL}, {4, 1, name}};
    static const char suffix[] = ".bounds.3mm";
    static const MMPreviewCostumeChoice costume = {1, 8};
    MMPreviewSession *session;
    const MMPreviewActor *actor;
    MMPreviewActorInfo original, added, current;
    MMPreviewOwnedFrame edited = {0}, saved = {0};
    MMPreviewView view = {0};
    PlaybackSound sound = {0};
    MMPreviewPlaybackAudio audio = {NULL, record_sound, NULL, pending_sound, cut_sound, stop_sound,
                                   measure_fixture_wave, NULL, NULL};
    const size_t output_bytes = strlen(output);
    MMU32 index;
    float point[3];
    char *bounds_output = NULL;
    int result = 0;

    CHECK(reopen_movie(host, source, resources));
    session = host->session;
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    CHECK(session->live.original_actors == 4);
    audio.context = &sound;
    mm_preview_frame_playback_audio(session, &audio);
    CHECK(audition_action(session) && sound.count == 3);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, 0), &original);
    CHECK(original.actor == 0 && original.visible);

    CHECK(mm_preview_frame_seek(session, 6) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_placement(session, point));
    point[0] += 16;
    CHECK(mm_preview_frame_add_actor(session, 0x2010, name, point, &index) == 1 && index == 4);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, index), &added);
    CHECK(added.actor == 4 && added.visible);
    CHECK(mm_preview_frame_scene_history(session, 0) == 1 && session->live.original_actors == 4);
    CHECK(mm_preview_frame_scene_history(session, 1) == 1 && session->live.original_actors == 5);
    CHECK(mm_preview_frame_seek(session, 5) == MM_PREVIEW_LIVE_OK);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, index), &current);
    CHECK(current.number == added.number && !current.visible);
    CHECK(mm_preview_frame_seek(session, 6) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_edit_actor_costumes(session, index, &costume, 1) == 1);
    CHECK(mm_preview_frame_add_actor(session, 0x1010, "Temporary", point, &index) == 1 && index == 5);
    CHECK(mm_preview_frame_remove_actor(session, index) == 1 && session->live.original_actors == 5);

    CHECK(mm_preview_frame_remove_actor(session, 0) == 1 && session->live.original_actors == 4);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, 0), &current);
    CHECK(current.actor == 1);
    sound.count = 0;
    CHECK(audition_action(session) && sound.count == 0);
    CHECK(mm_preview_frame_scene_history(session, 0) == 1 && session->live.original_actors == 5);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, 0), &current);
    CHECK(current.number == original.number && current.actor == original.actor);
    CHECK(mm_preview_frame_playback_select(session, 1) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_scene_history(session, 1) == 1 && session->live.original_actors == 4);
    sound.count = 0;
    CHECK(audition_action(session) && sound.count == 3);
    CHECK(mm_preview_frame_remove_actor(session, 2) == 1 && session->live.original_actors == 3);

    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK && session->live.original_actors == 4);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, 1), &current);
    CHECK(current.actor == 2 && mm_preview_frame_remove_actor(session, 1) == 1 && session->live.original_actors == 3);
    CHECK(mm_preview_frame_seek(session, 8) == MM_PREVIEW_LIVE_OK);
    actor = mm_preview_live_actor_view(&session->live, 2);
    mm_preview_actor_info(actor, &added);
    CHECK(added.actor == 4 && added.visible);
    view.width = 192;
    view.height = 144;
    view.zoom = 1;
    view.vertical_fov = 45;
    view.zoom = 1;
    view.object = -1;
    view.authored = view.output_resolution = view.fit_depth = 1;
    CHECK(mm_preview_frame_render_owned(session, &view, &edited, 0, NULL) == MM_PREVIEW_OK);
    CHECK(mm_preview_frame_remove_actor(session, 2) == 1 && session->live.original_actors == 2);
    CHECK(mm_preview_frame_render_owned(session, &view, &saved, 0, NULL) == MM_PREVIEW_OK);
    CHECK(memcmp(edited.image.rgba, saved.image.rgba, (size_t)view.width * view.height * 4));
    CHECK(mm_preview_frame_scene_history(session, 0) == 1 && session->live.original_actors == 3);
    CHECK(mm_preview_frame_save_as(session, output) == MM_NATIVE_ARCHIVE_SAVE_OK);

    mm_preview_frame_playback_audio(session, NULL);
    CHECK(reopen_movie(host, output, resources));
    session = host->session;
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK && session->live.original_actors == 3);
    CHECK(edited_rollcall(session, rollcall, sizeof(rollcall) / sizeof(*rollcall)));
    mm_preview_frame_playback_audio(session, &audio);
    sound.count = 0;
    CHECK(audition_action(session) && sound.count == 0);
    CHECK(mm_preview_frame_seek(session, 5) == MM_PREVIEW_LIVE_OK);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, 2), &current);
    CHECK(current.actor == added.actor && !current.visible);
    CHECK(mm_preview_frame_seek(session, 6) == MM_PREVIEW_LIVE_OK);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, 2), &current);
    CHECK(current.actor == added.actor && current.visible);
    CHECK(mm_preview_frame_seek(session, 8) == MM_PREVIEW_LIVE_OK);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, 2), &current);
    CHECK(same_actor_frame(&added, &current, 0));
    CHECK(mm_preview_frame_render_owned(session, &view, &saved, 0, NULL) == MM_PREVIEW_OK);
    CHECK(!memcmp(edited.image.rgba, saved.image.rgba, (size_t)view.width * view.height * 4));
    CHECK(mm_preview_frame_playback_select(session, 1) == MM_PREVIEW_ADMIT_OK && session->live.original_actors == 3);
    sound.count = 0;
    CHECK(audition_action(session) && sound.count == 3);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, 0), &current);
    CHECK(current.number == original.number && same_actor_frame(&original, &current, 0));

    bounds_output = malloc(output_bytes + sizeof(suffix));
    CHECK(bounds_output);
    memcpy(bounds_output, output, output_bytes);
    memcpy(bounds_output + output_bytes, suffix, sizeof(suffix));
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_set_scene_range(session, 1, 33) == 1);
    CHECK(mm_preview_frame_seek(session, 32) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_add_actor(session, 0x1010, "Late actor", point, &index) == 1 && index == 3);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, index), &added);
    CHECK(added.actor == 5 && added.visible);
    CHECK(mm_preview_frame_set_scene_range(session, 1, 30) == 1);
    CHECK(mm_preview_frame_save_as(session, bounds_output) == MM_NATIVE_ARCHIVE_SAVE_OK);
    mm_preview_frame_playback_audio(session, NULL);
    CHECK(reopen_movie(host, bounds_output, resources));
    session = host->session;
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    CHECK(session->live.original_actors == 4 && session->live.status.last == 30);
    CHECK(mm_preview_frame_seek(session, 30) == MM_PREVIEW_LIVE_OK);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, index), &current);
    CHECK(current.actor == added.actor && !current.visible);
    CHECK(mm_preview_frame_set_scene_range(session, 1, 33) == 1);
    CHECK(mm_preview_frame_seek(session, 32) == MM_PREVIEW_LIVE_OK);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, index), &current);
    CHECK(same_actor_frame(&added, &current, 0));
    result = 1;
done:
    free(bounds_output);
    mm_preview_frame_playback_audio(host->session, NULL);
    mm_preview_owned_frame_clear(&saved);
    mm_preview_owned_frame_clear(&edited);
    return result;
}

static int actor_words(const MMPreviewSession *session, MMU32 index, const char *name, MMI32 shape, MMU32 font,
                        const MMMaterialAppearance *appearance)
{
    const MMPreviewActor *actor = mm_preview_live_actor_view(&session->live, index);
    const MMBodyShape *body;
    MMPreviewActorText text;
    MMMaterialAppearance current;
    int result = 0;
    CHECK(actor && mm_preview_actor_text(actor, &text) && text.name.unit == 1);
    CHECK(mm_string_value_equal(&text.name, name, (MMI32)strlen(name)));
    CHECK(text.shape == shape && text.font_number == font);
    CHECK(actor->body && actor->state.onStage);
    body = &mm_body_owner_state(actor->body)->shape;
    CHECK(body->part_count == (MMI32)strlen(name));
    if (appearance)
    {
        CHECK(body->bindings[2].material_owner);
        mm_material_owner_read_view(body->bindings[2].material_owner, &current);
        CHECK(current.textured == appearance->textured && mm_material_appearance_equal(&current, appearance));
    }
    result = 1;
done:
    return result;
}

static int text_actor_roundtrip(PreviewHost *host, const char *source, const char *output,
                                const char *const *resources)
{
    static const MMTag font = {MM_MOVIE_RETAIL_SOURCE_ID, NULL, MM_FONT_TYPE, 0};
    static const MMTag other_font = {MM_MOVIE_RETAIL_SOURCE_ID, NULL, MM_FONT_TYPE, 1};
    static const MMTag missing = {MM_MOVIE_RETAIL_SOURCE_ID, NULL, MM_FONT_TYPE, 0xffffffffUL};
    static const MMTag texture = {0, NULL, MM_MATERIAL_CHUNK, 0};
    static const MMMaterialAppearance paint = {0xe0a020, 96, 15, .6f, .5f, .125f, 8, {1, 0, 0, 1, 0, 0}, 0};
    static const MMMaterialAppearance mapped = {0xe0a020, 0, 15, .6f, .5f, .125f, 8, {1, 0, 0, 1, .125f, .25f}, 1};
    static const ExpectedActorName rollcall[] = {
        {0, 2, NULL}, {1, 2, NULL}, {2, 2, NULL}, {3, 2, "New 3D"}, {4, 1, "GO!"}
    };
    static const float move[3] = {12, 0, 0};
    MMPreviewSession *session;
    MMPreviewTextActorEdit insert = {"GO", MM_TEXT_NORMAL, &font, NULL, &paint};
    MMPreviewTextActorEdit change = {"New 3D", MM_TEXT_ARCH_POSITIVE, &other_font, &texture, &mapped};
    MMPreviewTextActorEdit revise = {"GO!", MM_TEXT_LARGE_MIDDLE, NULL, NULL, NULL};
    MMPreviewOwnedFrame edited = {0}, reopened = {0};
    MMPreviewView view = {0};
    MMPreviewActorInfo original, added, after;
    float point[3];
    MMU32 index;
    int result = 0;

    CHECK(reopen_movie(host, source, resources));
    session = host->session;
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_seek(session, 6) == MM_PREVIEW_LIVE_OK);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, 3), &original);
    CHECK(original.visible && original.actor == 3 && actor_words(session, 3, "3D", MM_TEXT_NORMAL, 0, NULL));
    CHECK(mm_preview_frame_placement(session, point));
    point[0] += 16;
    insert.font = &missing;
    CHECK(mm_preview_frame_add_text_actor(session, &insert, point, NULL) == 0);
    CHECK(!mm_preview_frame_scene_history(session, 0));
    insert.font = &font;
    CHECK(mm_preview_frame_add_text_actor(session, &insert, point, &index) == 1 && index == 4);
    CHECK(actor_words(session, index, "GO", MM_TEXT_NORMAL, 0, &paint));
    CHECK(mm_preview_frame_scene_history(session, 0) == 1 && session->live.original_actors == 4);
    CHECK(mm_preview_frame_scene_history(session, 1) == 1 && session->live.original_actors == 5);
    CHECK(actor_words(session, index, "GO", MM_TEXT_NORMAL, 0, &paint));
    CHECK(mm_preview_frame_replace_actor_text(session, 0, &change) == 0);
    CHECK(mm_preview_frame_replace_actor_text(session, 3, &change) == 1);
    CHECK(actor_words(session, 3, "New 3D", MM_TEXT_ARCH_POSITIVE, 1, &mapped));
    CHECK(mm_preview_frame_scene_history(session, 0) == 1);
    CHECK(actor_words(session, 3, "3D", MM_TEXT_NORMAL, 0, NULL));
    CHECK(mm_preview_frame_playback_select(session, 1) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_scene_history(session, 1) == 1 && session->live.original_actors == 4);
    CHECK(mm_preview_frame_seek(session, 6) == MM_PREVIEW_LIVE_OK);
    CHECK(actor_words(session, 3, "3D", MM_TEXT_NORMAL, 0, NULL));
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_seek(session, 8) == MM_PREVIEW_LIVE_OK);

    CHECK(mm_preview_frame_replace_actor_text(session, index, &revise) == 1);
    CHECK(mm_preview_frame_place_actor(session, index, move, NULL) == 1);
    CHECK(mm_preview_frame_set_actor_action(session, index, MM_TEXT_WAVE, 0, 1) == 1);
    CHECK(actor_words(session, index, "GO!", MM_TEXT_LARGE_MIDDLE, 0, &paint));
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, index), &added);
    CHECK(added.actor == 4 && added.action == MM_TEXT_WAVE && added.cel == 0);
    view.width = 544;
    view.height = 306;
    view.vertical_fov = 45;
    view.zoom = 1;
    view.object = -1;
    view.authored = view.output_resolution = view.fit_depth = 1;
    CHECK(mm_preview_frame_render_owned(session, &view, &edited, 0, NULL) == MM_PREVIEW_OK);
    CHECK(mm_preview_frame_save_as(session, output) == MM_NATIVE_ARCHIVE_SAVE_OK);

    CHECK(reopen_movie(host, output, resources));
    session = host->session;
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK && session->live.original_actors == 5);
    CHECK(edited_rollcall(session, rollcall, sizeof(rollcall) / sizeof(*rollcall)));
    CHECK(mm_preview_frame_seek(session, 5) == MM_PREVIEW_LIVE_OK);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, index), &after);
    CHECK(after.actor == added.actor && !after.visible);
    CHECK(mm_preview_frame_seek(session, 8) == MM_PREVIEW_LIVE_OK);
    CHECK(actor_words(session, 3, "New 3D", MM_TEXT_ARCH_POSITIVE, 1, &mapped));
    CHECK(actor_words(session, index, "GO!", MM_TEXT_LARGE_MIDDLE, 0, &paint));
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, index), &after);
    CHECK(same_actor_frame(&added, &after, 0));
    CHECK(mm_preview_frame_render_owned(session, &view, &reopened, 0, NULL) == MM_PREVIEW_OK);
    CHECK(!memcmp(edited.image.rgba, reopened.image.rgba, (size_t)view.width * view.height * 4));
    CHECK(mm_preview_frame_playback_select(session, 1) == MM_PREVIEW_ADMIT_OK && session->live.original_actors == 4);
    CHECK(mm_preview_frame_seek(session, 6) == MM_PREVIEW_LIVE_OK);
    CHECK(actor_words(session, 3, "3D", MM_TEXT_NORMAL, 0, NULL));
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, 3), &after);
    CHECK(after.number == original.number && same_actor_frame(&original, &after, 0));
    result = 1;
done:
    mm_preview_owned_frame_clear(&reopened);
    mm_preview_owned_frame_clear(&edited);
    return result;
}

static int scene_at(MMPreviewSession *session, MMU32 index, MMU32 number)
{
    MMMovieSessionScene scene;
    return mm_preview_frame_scene_at(session, index, &scene) == MM_PREVIEW_ADMIT_OK && scene.number == number;
}

static int scene_order_roundtrip(PreviewHost *host, const char *source, const char *output,
                                 const char *const *resources)
{
    static const char suffix[] = ".empty.3mm";
    static const MMTag background = {MM_MOVIE_RETAIL_SOURCE_ID, NULL, MM_BACKGROUND, 0};
    static const MMTag missing = {MM_MOVIE_RETAIL_SOURCE_ID, NULL, MM_BACKGROUND, 0xffffffffUL};
    static const ExpectedActorName rollcall[] = {
        {0, 1, NULL}, {1, 1, NULL}, {2, 1, NULL}, {3, 1, NULL}, {4, 1, "New scene actor"}
    };
    MMPreviewSession *session;
    MMMovieSessionScene first, second, bounds;
    MMPreviewOwnedFrame live = {0}, saved = {0};
    MMPreviewView view = {0};
    MMPreviewActorInfo actor, reopened;
    MMPolledMovieResult update;
    PlaybackSound sound = {0};
    MMPreviewPlaybackAudio audio = {NULL, record_sound, NULL, pending_sound, cut_sound, stop_sound,
                                   measure_fixture_wave, NULL, NULL};
    MMChunkAccess chunks;
    MMU32 count, added, index, position;
    float point[3];
    const size_t output_bytes = strlen(output);
    char *empty = NULL;
    int result = 0;

    CHECK(reopen_movie(host, source, resources));
    session = host->session;
    CHECK(mm_preview_frame_scene_count(session, &count) == MM_PREVIEW_ADMIT_OK && count == 2);
    CHECK(mm_preview_frame_scene_at(session, 0, &first) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_scene_at(session, 1, &second) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK);
    CHECK(mm_preview_frame_seek(session, 7) == MM_PREVIEW_LIVE_OK);
    CHECK(!mm_preview_frame_insert_scene(session, 1, &missing, NULL));
    CHECK(!mm_preview_frame_move_scene(session, 0, 3) && !mm_preview_frame_remove_scene(session, 2));
    CHECK(!mm_preview_frame_scene_history(session, 0) && session->live.status.frame == 7);
    CHECK(mm_preview_frame_set_scene_range(session, 1, 32) == 1);
    CHECK(mm_preview_frame_set_camera(session, 1) == 1);
    CHECK(mm_preview_frame_insert_scene(session, 1, &background, &added) == 1);
    CHECK(mm_preview_frame_scene_count(session, &count) == MM_PREVIEW_ADMIT_OK && count == 3);
    CHECK(scene_at(session, 0, first.number) && scene_at(session, 1, added) && scene_at(session, 2, second.number));
    CHECK(session->playback.selected == 0 && session->live.status.frame == 7);
    CHECK(mm_preview_frame_move_scene(session, 2, 0) == 1);
    CHECK(scene_at(session, 0, second.number) && session->playback.selected == 1 && session->live.status.frame == 7);
    CHECK(mm_preview_frame_scene_history(session, 0) == 1 && scene_at(session, 0, first.number));
    CHECK(session->playback.selected == 0 && session->live.status.frame == 7);
    CHECK(mm_preview_frame_scene_history(session, 1) == 1 && scene_at(session, 0, second.number));
    CHECK(session->playback.selected == 1 && session->live.status.frame == 7);
    CHECK(mm_preview_frame_playback_select(session, 2) == MM_PREVIEW_ADMIT_OK);
    CHECK(session->live.status.asset_number == added && session->live.status.frame == 1 && session->live.original_actors == 0);
    CHECK(mm_preview_frame_set_scene_range(session, 1, 5) == 1);
    CHECK(mm_preview_frame_set_camera(session, 1) == 1);
    CHECK(mm_preview_frame_placement(session, point));
    point[0] += 16;
    CHECK(mm_preview_frame_add_actor(session, 0x2010, "New scene actor", point, &index) == 1 && index == 0);
    CHECK(mm_preview_frame_seek(session, 4) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_remove_scene(session, 1) == 1);
    CHECK(mm_preview_frame_scene_count(session, &count) == MM_PREVIEW_ADMIT_OK && count == 2);
    CHECK(session->playback.selected == 1 && session->live.status.frame == 4 && scene_at(session, 1, added));
    CHECK(mm_preview_frame_scene_history(session, 0) == 1 && session->playback.selected == 2);
    CHECK(scene_at(session, 1, first.number) && session->live.status.frame == 4);
    CHECK(mm_preview_frame_scene_history(session, 1) == 1 && session->playback.selected == 1);
    CHECK(mm_preview_frame_remove_scene(session, 1) == 1);
    CHECK(session->live.status.asset_number == second.number && session->playback.selected == 0);
    CHECK(mm_preview_frame_scene_history(session, 0) == 1);
    CHECK(mm_preview_frame_playback_select(session, 1) == MM_PREVIEW_ADMIT_OK && session->live.original_actors == 1);
    CHECK(mm_preview_frame_scene_at(session, 1, &bounds) == MM_PREVIEW_ADMIT_OK && bounds.last_frame == 5);
    CHECK(session->live.status.current_camera == 1 && session->live.status.last == 5);
    audio.context = &sound;
    mm_preview_frame_playback_audio(session, &audio);
    CHECK(audition_action(session) && sound.count == 0);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, 0), &actor);
    CHECK(actor.visible && actor.actor == 4);
    view.width = 544;
    view.height = 306;
    view.vertical_fov = 45;
    view.zoom = 1;
    view.object = -1;
    view.authored = view.output_resolution = view.fit_depth = 1;
    CHECK(mm_preview_frame_render_owned(session, &view, &live, 0, NULL) == MM_PREVIEW_OK);
    CHECK(mm_preview_frame_save_as(session, output) == MM_NATIVE_ARCHIVE_SAVE_OK);

    mm_preview_frame_playback_audio(session, NULL);
    CHECK(reopen_movie(host, output, resources));
    session = host->session;
    CHECK(mm_preview_frame_scene_count(session, &count) == MM_PREVIEW_ADMIT_OK && count == 2);
    CHECK(scene_at(session, 0, second.number) && scene_at(session, 1, added));
    CHECK(edited_rollcall(session, rollcall, sizeof(rollcall) / sizeof(*rollcall)));
    chunks = mm_archive_reader_access(session->assets.reader);
    CHECK(mm_chunk_find(&chunks, MM_SCENE_CHUNK, first.number, &position) == MM_CHUNK_NOT_FOUND);
    CHECK(mm_preview_frame_playback_select(session, 1) == MM_PREVIEW_ADMIT_OK &&
          session->live.status.current_camera == 1 && session->live.status.last == 5);
    CHECK(mm_preview_frame_seek(session, 4) == MM_PREVIEW_LIVE_OK);
    mm_preview_actor_info(mm_preview_live_actor_view(&session->live, 0), &reopened);
    CHECK(reopened.number == actor.number && same_actor_frame(&actor, &reopened, 0));
    CHECK(mm_preview_frame_render_owned(session, &view, &saved, 0, NULL) == MM_PREVIEW_OK);
    CHECK(!memcmp(live.image.rgba, saved.image.rgba, (size_t)view.width * view.height * 4));
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_OK && session->live.original_actors == 4);
    mm_preview_frame_playback_audio(session, &audio);
    CHECK(audition_action(session) && sound.count == 3);
    CHECK(mm_preview_frame_seek(session, session->live.status.last) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 0, 0, &update) == 1);
    CHECK(mm_preview_frame_playback_update(session, 1, 0, 167, 0, &update) == 1 && session->playback.selected == 1);

    empty = malloc(output_bytes + sizeof(suffix));
    CHECK(empty);
    memcpy(empty, output, output_bytes);
    memcpy(empty + output_bytes, suffix, sizeof(suffix));
    CHECK(mm_preview_frame_remove_scene(session, 1) == 1 && session->live.status.asset_number == second.number);
    CHECK(mm_preview_frame_remove_scene(session, 0) == 1 && session->playback.selected == -1);
    CHECK(mm_preview_frame_scene_count(session, &count) == MM_PREVIEW_ADMIT_OK && !count);
    CHECK(mm_preview_frame_save_as(session, empty) == MM_NATIVE_ARCHIVE_SAVE_OK);
    mm_preview_frame_playback_audio(session, NULL);
    CHECK(reopen_movie(host, empty, resources));
    session = host->session;
    CHECK(mm_preview_frame_scene_count(session, &count) == MM_PREVIEW_ADMIT_OK && !count);
    CHECK(edited_rollcall(session, NULL, 0));
    CHECK(mm_preview_frame_insert_scene(session, 0, &background, &added) == 1 && session->playback.selected == 0);
    CHECK(session->live.status.asset_number == added && session->live.status.ready);
    CHECK(mm_preview_frame_add_actor(session, 0x2010, "First actor", point, NULL) == 1);
    CHECK(mm_preview_frame_scene_history(session, 0) == 1 && session->live.original_actors == 0);
    CHECK(mm_preview_frame_scene_history(session, 0) == 1 && session->playback.selected == -1);
    result = 1;
done:
    mm_preview_frame_playback_audio(host->session, NULL);
    free(empty);
    mm_preview_owned_frame_clear(&saved);
    mm_preview_owned_frame_clear(&live);
    return result;
}

int main(int argc, char **argv)
{
    PreviewHost host = {0};
    MMPreviewSessionServices *services = &host.services;
    MMMovieSessionScene scenes[2] = {{0}};
    const MMMovieSessionScene *scene = scenes;
    MMArchiveDirectorySink directory = {NULL, NULL, movie_scene, NULL, NULL, NULL};
    MMArchiveDirectoryError movie_error;
    MMChunkAccess chunks;
    const MMPreviewActor *actor;
    const MMBodyShape *shape;
    MMPreviewActorText text;
    MMPreviewActorInfo first, later;
    MMPreviewSession *session;
    MMPreviewOwnedFrame frame = {0};
    MMPreviewView view = {0};
    MMTag background_tag = {MM_MOVIE_RETAIL_SOURCE_ID, NULL, MM_BACKGROUND, 0};
    MMI32 selected;
    MMI32 set, changed_costumes = 0;
    MMU32 number, texture, index = 17, mount;
    MMU32 *costumes = NULL;
    float distance, saved_depth;
    unsigned char saved_rgba[4];
    const unsigned char *color;
    size_t center, hit;
    int result = 1;

    if (argc < 6 || argc > 23 || argc == 16 || argc == 18)
        return 2;
    CHECK(issue_results());
    CHECK(counted_archive_path(argv[5]));
    CHECK(owned_file_session(argv[5], argv[1], argv[2], argv[3]));
    CHECK(owned_file_asset(argv[3], argv[1]));
    mm_preview_frame_session_services(services);
    services->context = &host;
    services->begin = begin;
    services->healthy = healthy;
    services->report = report;
    CHECK(prepare_movie(&host, argv[5]));
    CHECK(mm_preview_session_open(&host.session, &host.movie, argv[1], strlen(argv[1]), 1, 0, services) ==
          MM_PREVIEW_SESSION_OK);
    session = host.session;
    CHECK(session->running && mm_brender_material_shade()->texture);
    CHECK(mm_preview_session_add(session, MM_MOVIE_RETAIL_SOURCE_ID, argv[2], strlen(argv[2]),
                                 services) == MM_PREVIEW_SESSION_OK);
    CHECK(mm_preview_session_add(session, MM_MOVIE_RETAIL_SOURCE_ID, argv[3], strlen(argv[3]),
                                 services) == MM_PREVIEW_SESSION_OK);

    view.width = 192;
    view.height = 144;
    view.zoom = 1;
    view.vertical_fov = 45;
    view.object = -1;
    view.authored = view.output_resolution = view.depth = 1;
    CHECK(mm_preview_frame_render_owned(session, &view, &frame, 1, NULL) == MM_PREVIEW_NOT_READY);
    CHECK(!frame.image.rgba && !frame.image.depth && !frame.indices);
    CHECK(mm_preview_frame_playback_select(session, 0) == MM_PREVIEW_ADMIT_ACTOR_LOAD);
    CHECK(session->has_missing_resource && session->missing_resource.type == MM_FONT_TYPE);
    CHECK(!session->live.status.ready && !session->live.actors.count && !session->live.assets.background);
    directory.context = scenes;
    CHECK(mm_archive_reader_directory(session->assets.reader, &directory, &movie_error) == MM_ARCHIVE_DIRECTORY_OK);
    CHECK(scene->first_frame == 1 && scene->last_frame >= 15);
    CHECK(scenes[1].first_frame == 1 && scenes[1].last_frame >= 15 && scenes[1].number != scene->number);
    session->live.status.ready = session->live.status.scene = 1;
    chunks = mm_archive_reader_access(session->assets.reader);
    CHECK(mm_preview_frame_background(session, &background_tag, 0) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_render_owned(session, &view, &frame, 1, NULL) == MM_PREVIEW_OK);
    center = (view.height / 2) * view.width + view.width / 2;
    CHECK(frame.image.projection.valid && frame.image.scene_camera.valid && frame.indices && frame.image.depth);
    color = mm_background_preview_palette(session->live.assets.background) + 4 * frame.indices[center];
    CHECK(frame.image.rgba[4 * center] == color[2] && frame.image.rgba[4 * center + 1] == color[1] &&
          frame.image.rgba[4 * center + 2] == color[0] && frame.image.rgba[4 * center + 3] == 255);
    CHECK(mm_preview_frame_pick(session, &frame.image.projection, 1, 1, view.width, view.height,
                                view.width / 2, view.height / 2, &selected, &distance, NULL, NULL) == MM_PREVIEW_PICK_OK);
    CHECK(selected == -1);

    CHECK(mm_preview_frame_load_actor(session, (MMU32)-1, &index) == 0 && index == 17);
    CHECK(mm_chunk_link_number(&chunks, MM_SCENE_CHUNK, scene->number, 0, MM_ACTOR_CHUNK, &number) == MM_CHUNK_OK);
    CHECK(mm_preview_frame_load_actor(session, number, &index) == 1 && index == 0);
    actor = mm_preview_live_actor_view(&session->live, index);
    CHECK(actor && actor->body);
    CHECK(mm_preview_frame_seek_actor(session, index, scene->first_frame) == 1);
    mm_preview_actor_info(actor, &first);
    shape = &mm_body_owner_state(actor->body)->shape;
    CHECK(first.actor == 0 && first.visible && first.template_number == 0x2010 && shape->part_count > 1 &&
          session->live.status.triangles > 0);
    CHECK(shape->set_count > 0);
    costumes = malloc((size_t)shape->set_count * sizeof(*costumes));
    CHECK(costumes);
    for (set = 0; set < shape->set_count; ++set)
        costumes[set] = costume_number(shape, set);

    view.authored = 0;
    view.stable_orbit = 1;
    view.object = index;
    CHECK(mm_preview_frame_render_owned(session, &view, &frame, 0, NULL) == MM_PREVIEW_OK);
    CHECK(find_actor(session, &frame.image, index, &hit));
    saved_depth = frame.image.depth[hit];
    memcpy(saved_rgba, frame.image.rgba + 4 * hit, sizeof(saved_rgba));
    CHECK(mm_preview_frame_pick(session, &frame.image.projection, 0, 1, view.width, view.height,
                                -1, 0, &selected, &distance, NULL, NULL) == MM_PREVIEW_PICK_OK && selected == -1);
    CHECK(mm_preview_frame_render_owned(session, &view, &frame, 0, NULL) == MM_PREVIEW_OK);
    CHECK(frame.image.depth[hit] == saved_depth && !memcmp(frame.image.rgba + hit * 4, saved_rgba, 4));
    CHECK(session->orbit.framed && session->orbit.object == 0 && session->orbit.radius > 0);
    CHECK(mm_preview_frame_seek_actor(session, index, 8) == 1);
    mm_preview_actor_info(actor, &later);
    CHECK(later.visible && later.position.dxr != first.position.dxr);
    for (set = 0; set < shape->set_count; ++set)
        if (costume_number(shape, set) != costumes[set])
            ++changed_costumes;
    CHECK(changed_costumes == 1);
    CHECK(mm_preview_frame_seek_actor(session, index, scene->first_frame) == 1);
    mm_preview_actor_info(actor, &later);
    CHECK(later.position.dxr == first.position.dxr && later.action == first.action && later.cel == first.cel);
    for (set = 0; set < shape->set_count; ++set)
        CHECK(costume_number(shape, set) == costumes[set]);

    CHECK(mm_chunk_link_number(&chunks, MM_SCENE_CHUNK, scene->number, 2, MM_ACTOR_CHUNK, &number) == MM_CHUNK_OK);
    CHECK(mm_preview_frame_load_actor(session, number, &index) == 1 && index == 1);
    actor = mm_preview_live_actor_view(&session->live, index);
    CHECK(actor && actor->body && mm_preview_frame_seek_actor(session, index, scene->first_frame) == 1);
    texture = actor_texture(actor);
    CHECK(texture != (MMU32)-1);
    CHECK(mm_preview_frame_seek_actor(session, index, 12) == 1);
    CHECK(actor_texture(actor) != (MMU32)-1 && actor_texture(actor) != texture);
    CHECK(mm_chunk_link_number(&chunks, MM_SCENE_CHUNK, scene->number, 3, MM_ACTOR_CHUNK, &number) == MM_CHUNK_OK);
    CHECK(mm_preview_frame_load_actor(session, number, &index) == 0 && index == 1 && session->live.actors.count == 2);
    CHECK(session->has_missing_resource && session->missing_resource.sid == MM_MOVIE_RETAIL_SOURCE_ID &&
          session->missing_resource.type == MM_FONT_TYPE && session->missing_resource.number == 0);
    CHECK(mm_preview_session_add(session, MM_MOVIE_RETAIL_SOURCE_ID, argv[4], strlen(argv[4]),
                                 services) == MM_PREVIEW_SESSION_OK);
    CHECK(mm_preview_frame_load_actor(session, number, &index) == 1 && index == 2);
    actor = mm_preview_live_actor_view(&session->live, index);
    CHECK(actor && actor->body && mm_preview_actor_text(actor, &text));
    shape = &mm_body_owner_state(actor->body)->shape;
    CHECK(text.name.unit == 1 && !memcmp(text.name.buffer, "\0023D", 3) && shape->part_count == 2);
    CHECK(mm_preview_frame_seek_actor(session, index, scene->first_frame) == 1);
    mm_preview_actor_info(actor, &first);
    CHECK(first.actor == 3 && first.text && first.visible && shape->bindings[2].model_owner &&
          shape->bindings[3].model_owner);
    CHECK(shape->bindings[2].model_owner != shape->bindings[3].model_owner);
    view.object = index;
    CHECK(mm_preview_frame_render_owned(session, &view, &frame, 0, NULL) == MM_PREVIEW_OK);
    CHECK(find_actor(session, &frame.image, index, &hit));
    saved_depth = frame.image.depth[hit];
    memcpy(saved_rgba, frame.image.rgba + 4 * hit, sizeof(saved_rgba));
    CHECK(mm_preview_frame_seek_actor(session, index, 8) == 1);
    mm_preview_actor_info(actor, &later);
    CHECK(later.visible && later.position.dxr != first.position.dxr);
    CHECK(mm_preview_frame_seek_actor(session, index, scene->first_frame) == 1);
    CHECK(mm_preview_frame_render_owned(session, &view, &frame, 0, NULL) == MM_PREVIEW_OK);
    CHECK(frame.image.depth[hit] == saved_depth && !memcmp(frame.image.rgba + 4 * hit, saved_rgba, 4));
    CHECK(whole_scene(session, scenes));
    CHECK(continuous_movie(session, scenes));
    CHECK(actor_playback_sound(session));
    {
        MMPreviewCue ordinary;
        CHECK(seek_actor_audio(session, &ordinary));
        if (argc >= 23)
            CHECK(mounted_timing_track(&host, argv[22], &ordinary));
    }
    CHECK(timing_scene_edits(session));
    if (argc >= 7)
    {
        CHECK(prepare_movie(&host, argv[6]));
        CHECK(mm_preview_session_open(&host.session, &host.movie, argv[1], strlen(argv[1]), 1, 0, services) ==
              MM_PREVIEW_SESSION_OK);
        session = host.session;
        for (mount = 2; mount <= 4; ++mount)
            CHECK(mm_preview_session_add(session, MM_MOVIE_RETAIL_SOURCE_ID, argv[mount], strlen(argv[mount]),
                                         services) == MM_PREVIEW_SESSION_OK);
        CHECK(authored_waits(session));
        CHECK(scrolling_caption(session));
        CHECK(seek_caption_fonts(session));
    }
    if (argc >= 8)
    {
        CHECK(mm_preview_frame_caption_fonts(session, NULL));
        CHECK(prepare_movie(&host, argv[7]));
        CHECK(mm_preview_session_open(&host.session, &host.movie, argv[1], strlen(argv[1]), 1, 0, services) ==
              MM_PREVIEW_SESSION_OK);
        session = host.session;
        for (mount = 2; mount <= 4; ++mount)
            CHECK(mm_preview_session_add(session, MM_MOVIE_RETAIL_SOURCE_ID, argv[mount], strlen(argv[mount]),
                                         services) == MM_PREVIEW_SESSION_OK);
        CHECK(authored_dissolve(session));
    }
    if (argc >= 9)
    {
        CHECK(prepare_movie(&host, argv[8]));
        CHECK(mm_preview_session_open(&host.session, &host.movie, argv[1], strlen(argv[1]), 1, 0, services) ==
              MM_PREVIEW_SESSION_OK);
        session = host.session;
        for (mount = 2; mount <= 4; ++mount)
            CHECK(mm_preview_session_add(session, MM_MOVIE_RETAIL_SOURCE_ID, argv[mount], strlen(argv[mount]),
                                         services) == MM_PREVIEW_SESSION_OK);
        CHECK(scene_playback_sound(session));
#ifdef MM_PREVIEW_TEST_SDL_AUDIO
        CHECK(sdl_playback_sound(session));
#endif
    }
    if (argc >= 10)
    {
        CHECK(prepare_movie(&host, argv[9]));
        CHECK(mm_preview_session_open(&host.session, &host.movie, argv[1], strlen(argv[1]), 1, 0, services) ==
              MM_PREVIEW_SESSION_OK);
        session = host.session;
        for (mount = 2; mount <= 4; ++mount)
            CHECK(mm_preview_session_add(session, MM_MOVIE_RETAIL_SOURCE_ID, argv[mount], strlen(argv[mount]),
                                         services) == MM_PREVIEW_SESSION_OK);
        CHECK(seek_carried_audio(session));
#ifdef MM_PREVIEW_TEST_SDL_AUDIO
        CHECK(sdl_seek_audio(session));
#endif
    }
    if (argc >= 11)
    {
        const char *resources[4];
        for (mount = 0; mount < 4; ++mount)
            resources[mount] = argv[mount + 1];
        CHECK(camera_edit_roundtrip(&host, argv[5], argv[10], resources));
        if (argc >= 12)
            CHECK(range_edit_roundtrip(&host, argv[5], argv[11], resources));
        if (argc >= 13)
            CHECK(pose_edit_roundtrip(&host, argv[5], argv[12], resources));
        if (argc >= 14)
            CHECK(action_edit_roundtrip(&host, argv[5], argv[13], resources));
        if (argc >= 15)
            CHECK(route_edit_roundtrip(&host, argv[5], argv[14], resources));
        if (argc >= 17)
            CHECK(route_edit_roundtrip(&host, argv[15], argv[16], resources));
        if (argc >= 19)
            CHECK(costume_edit_roundtrip(&host, argv[5], argv[17], argv[18], resources));
        if (argc >= 20)
        {
            CHECK(mounted_membership_recovery(&host, argv[5], resources));
            CHECK(membership_edit_roundtrip(&host, argv[5], argv[19], resources));
        }
        if (argc >= 21)
            CHECK(text_actor_roundtrip(&host, argv[5], argv[20], resources));
        if (argc >= 22)
            CHECK(scene_order_roundtrip(&host, argv[5], argv[21], resources));
    }
    result = 0;
done:
    free(costumes);
    mm_preview_owned_frame_clear(&frame);
    mm_preview_session_destroy(host.session, services);
    mm_native_archive_input_close(&host.movie);
    if (!result && mm_brender_material_shade()->texture)
        return 1;
    if (!result)
        puts("C89 Preview loaded, sought and played saved scenes.");
    return result;
}
