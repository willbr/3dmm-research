#include "mm/preview_frame.h"
#include "asset_resources.h"
#include "body_renderer.h"
#include "brender.h"
#include "mm/actor_archive.h"
#include "mm/background_preview.h"
#include "mm/graphics_transition.h"
#include "mm/material_resource.h"
#include "mm/native_text.h"
#include "mm/preview_media.h"
#include "mm/preview_pick.h"
#include "mm/preview_session.h"
#include "mm/private_archive_cache.h"
#include "mm/scene_data.h"
#include "mm/scene_edit.h"
#include "mm/scene_runtime.h"
#include "mm/scene_events.h"
#include "mm/text_resource.h"
#include "model_renderer.h"
#include "preview_actor_renderer.h"
#include "scene_pick.h"
#include "scene_renderer.h"
#include "zb_capture.h"
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static int runtime_begin(void *context)
{
    (void)context;
    BrBegin();
    return 1;
}

static int depth_begin(void *context)
{
    (void)context;
    BrZbBegin(BR_PMT_INDEX_8, BR_PMT_DEPTH_16);
    return 1;
}

static void highlight_end(void *context)
{
    (void)context;
    mm_brender_body_release_highlight();
}

static void shade_end(void *context)
{
    (void)context;
    mm_brender_material_shade_clear();
}

static void depth_end(void *context)
{
    (void)context;
    BrZbEnd();
}

static void runtime_end(void *context)
{
    (void)context;
    BrEnd();
}

void mm_preview_frame_session_services(MMPreviewSessionServices *services)
{
    services->runtime_begin = runtime_begin;
    services->depth_begin = depth_begin;
    services->shade_load = mm_brender_preview_file_shade;
    services->actor_release = mm_brender_preview_actor_release;
    services->shared_material_release = highlight_end;
    services->shade_release = shade_end;
    services->depth_end = depth_end;
    services->runtime_end = runtime_end;
}

int mm_preview_frame_caption_fonts(MMPreviewSession *session, const MMCaptionFonts *fonts)
{
    size_t i;
    if (fonts && (!fonts->face || !fonts->measure || !fonts->mask))
        return 0;
    for (i = 0; i < session->captions.count; ++i)
        mm_caption_runs_clear(&session->captions.rows[i].runs);
    mm_caption_raster_clear(&session->caption_rasters);
    mm_caption_presentation_rewind(&session->captions.presentation);
    mm_scroll_reset(&session->playback.clock.scroll);
    mm_graphics_movie_frames_invalidate(&session->playback.frames);
    if (session->playback.schedule)
        mm_movie_sound_schedule_clear(session->playback.schedule);
    if (fonts)
        session->caption_fonts = *fonts;
    else
        memset(&session->caption_fonts, 0, sizeof(session->caption_fonts));
    return 1;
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
        mm_graphics_movie_frames_invalidate(&session->playback.frames);
    return result;
}

static MMBRenderPreviewActor file_actor_binding(MMPreviewSession *session, const MMMovieSessionGraph *graph)
{
    MMBRenderPreviewActor binding = {0};
    binding.graph = graph;
    binding.context = session;
    binding.resolve = mm_preview_session_resolve_cache;
    binding.resources = mm_brender_preview_file_resources();
    return binding;
}

static MMFontOwner *file_actor_font(void *context, const MMTag *tag)
{
    MMResourceCache *cache = mm_preview_session_resolve_cache(context, tag->sid, tag->type, tag->number);
    return cache ? mm_brender_preview_file_font(cache, tag->type, tag->number) : NULL;
}

static const MMPreviewActor *file_actor_view(const void *actor) { return actor; }

static int file_actor_open(MMPreviewSession *session, MMU32 number, MMPreviewActor **actor)
{
    const MMMovieSessionGraph graph = mm_native_archive_input_graph(&session->assets);
    MMBRenderPreviewActor binding = file_actor_binding(session, &graph);
    MMTemplateFontProvider fonts;
    fonts.context = session;
    fonts.fetch = file_actor_font;
    binding.fonts = &fonts;
    return mm_brender_preview_actor_open(actor, number, &session->live.draw_clock, &binding);
}

static void file_actor_rendering(MMPreviewLive *live)
{
    live->actor_view = file_actor_view;
    live->model_faces = mm_brender_model_faces;
}

static int file_actor_seek(void *context, void *actor, MMI32 frame)
{
    const MMBRenderPreviewActor binding = file_actor_binding(context, NULL);
    return mm_brender_preview_actor_seek(actor, frame, &binding);
}

static int file_actor_pose(MMPreviewSession *session, MMPreviewActor *actor, const MMMovieActorPoseEdit *pose,
                           MMPreviewOrbit *orbit, MMI32 object)
{
    static const float zero[3] = {0, 0, 0};
    static const MMPreviewActorShape identity = {{1, 0, 0, 0, 1, 0, 0, 0, 1}, {1, 1, 1}};
    MMBRenderPreviewActor binding = file_actor_binding(session, NULL);
    MMPreviewActorServices services;
    MMBodyGeometryServices geometry;
    int result;
    binding.actor = actor;
    mm_brender_preview_actor_services(&binding, &services);
    result = mm_preview_actor_offset(actor, pose ? pose->offset : zero, orbit, object, &services);
    if (result <= 0)
        return result;
    mm_brender_body_geometry_services(&geometry);
    result = mm_preview_actor_set_shape(actor, pose ? &pose->shape : &identity, orbit, object, &geometry, &services);
    return result < 0 ? result : result == MM_PREVIEW_SHAPE_OK;
}

static int file_actor_open_edited(MMPreviewSession *session, MMU32 scene, MMU32 number,
                                  const MMMovieSceneJournal *journal, MMPreviewActor **out)
{
    const MMMovieSessionGraph graph = mm_native_archive_input_graph(&session->assets);
    const MMMovieActorPoseEdit *pose = mm_movie_pose_journal_find(&journal->poses, scene, number);
    const MMMovieActorMembership *member = mm_movie_scene_member(journal, scene, number);
    const MMMovieActorTextEdit *text = mm_movie_text_journal_find(&journal->texts, scene, number);
    MMBRenderPreviewActor binding = file_actor_binding(session, &graph);
    MMTemplateFontProvider provider;
    MMI32 last;
    const MMActorTrack *track = mm_movie_scene_actor_track(journal, scene, number, &last);
    int result;
    provider.context = session;
    provider.fetch = file_actor_font;
    binding.fonts = &provider;
    if (text)
    {
        binding.text_draft = mm_private_archive_cache_create(text->file, 0, NULL, NULL, NULL);
        if (!binding.text_draft)
            return -1;
    }
    if (member && (member->membership & MM_ACTOR_MEMBERSHIP_ADDED))
    {
        const MMChunkHeader *header = mm_chunk_index_header(session->assets.stored.index);
        *out = mm_brender_preview_actor_new();
        result = *out ? mm_brender_preview_prop_create(*out, &member->actor, 1, header->system,
                                                      &session->live.draw_clock, &binding) : -1;
    }
    else
        result = mm_brender_preview_actor_open(out, number, &session->live.draw_clock, &binding);
    if (result > 0 && (track || (text && text->custom_material)))
    {
        MMPreviewActorServices services;
        binding.actor = *out;
        mm_brender_preview_actor_services(&binding, &services);
        if (track)
            result = mm_preview_actor_load_edited_track(*out, track, last, &services);
        if (result > 0 && text && text->custom_material)
            result = mm_preview_actor_set_material(*out, 0, 0, &services);
    }
    if (binding.text_draft)
        mm_resource_cache_release(binding.text_draft);
    if (result > 0 && pose)
        result = file_actor_pose(session, *out, pose, NULL, 0);
    return result;
}

int mm_preview_frame_load_actor(MMPreviewSession *session, MMU32 number, MMU32 *index)
{
    MMPreviewActor *actor = NULL;
    int result;
    if (!session->running || !session->assets.reader || !session->live.status.scene ||
        !mm_brender_material_shade()->texture ||
        (session->live.actors.count && session->live.actor_view != file_actor_view))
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
    mm_graphics_movie_frames_invalidate(&session->playback.frames);
    *index = session->live.actors.count - 1;
    return 1;
}

int mm_preview_frame_seek_actor(MMPreviewSession *session, MMU32 index, MMI32 frame)
{
    MMPreviewActor *actor;
    int result;
    if (session->live.actor_view != file_actor_view)
        return 0;
    actor = mm_preview_live_actor(&session->live, index);
    if (!actor)
        return 0;
    result = file_actor_seek(session, actor, frame);
    if (result > 0)
    {
        mm_preview_live_refresh_geometry(&session->live);
        mm_graphics_movie_frames_invalidate(&session->playback.frames);
    }
    return result;
}

static int file_scene_camera(void *context, MMU32 camera)
{
    MMPreviewSession *session = context;
    const int result = mm_preview_live_select_camera(&session->live, camera, 0, NULL, NULL);
    return result == MM_PREVIEW_CAMERA_MEMORY ? -1 : result == MM_PREVIEW_CAMERA_OK;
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

static int file_seek(MMPreviewSession *session, MMI32 frame)
{
    MMPreviewLiveServices services;
    int result;
    if (!session->live.status.scene || session->live.actor_view != file_actor_view)
        return MM_PREVIEW_LIVE_FRAME;
    services = file_seek_services(session);
    result = mm_preview_live_seek(&session->live, frame, &services);
    if (result == MM_PREVIEW_LIVE_OK)
        mm_caption_presentation_observe(&session->captions.presentation, frame);
    return result;
}

static void reset_file_playback(MMPreviewSession *session);
static void file_scene_clear(void *context, int preserve);
static int read_playback_directory(MMPreviewSession *session);
static int file_select_scene(MMPreviewSession *, MMU32 number, int preserve, const MMMovieSceneJournal *);

static const MMMovieSceneOrder *file_scene_order(const MMPreviewSession *session, const MMMovieSceneJournal *journal)
{
    return mm_movie_scene_order_view(&journal->order, &session->playback.directory);
}

static const MMMovieSceneOrder *playback_order(const MMPreviewSession *session)
{
    return file_scene_order(session, &session->scene_edits.journal);
}

static int apply_file_order(MMPreviewSession *session, const MMMovieSceneJournal *journal)
{
    const MMMovieSceneJournal *current = &session->scene_edits.journal;
    const MMMovieSceneOrder *before = playback_order(session), *after = file_scene_order(session, journal);
    const MMMovieSceneSlot *old_rows = mm_movie_scene_order_data(before), *rows = mm_movie_scene_order_data(after);
    const MMPreviewLiveStatus *view = &session->live.status;
    MMPreviewSessionPlayback *playback = &session->playback;
    MMU32 old = before->count, next = after->count;
    if (view->ready && view->scene && session->live.actor_view == file_actor_view)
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
            status = file_select_scene(session, rows[next].scene.number, 0, journal);
            if (status != MM_PREVIEW_ADMIT_OK)
            {
                if (old < before->count &&
                    file_select_scene(session, old_rows[old].scene.number, 0, current) == MM_PREVIEW_ADMIT_OK &&
                    file_seek(session, frame) == MM_PREVIEW_LIVE_OK)
                    playback->selected = (MMI32)old;
                return status == MM_PREVIEW_ADMIT_MEMORY ? -1 : 0;
            }
        }
        else if (old < before->count)
            file_scene_clear(session, 0);
    }
    playback->selected = next < after->count ? (MMI32)next : -1;
    reset_file_playback(session);
    if (playback->schedule)
        mm_movie_sound_schedule_clear(playback->schedule);
    return 1;
}

static int apply_file_scene(MMPreviewSession *session, MMU32 scene, const MMMovieSceneJournal *journal, int opening)
{
    MMPreviewLive *live = &session->live;
    const MMMovieSceneRange *range = mm_movie_range_journal_find(&journal->ranges, scene);
    const MMI32 first = range ? range->first : live->original_first;
    const MMI32 last = range ? range->last : live->original_last;
    const int moved_bounds = first != live->status.first || last != live->status.last;
    MMPreviewLiveCameraEdits cameras;
    MMPreviewLiveServices services;
    int status;
    if (!live->status.ready || !live->status.scene || live->actor_view != file_actor_view ||
        live->status.asset_number != scene)
        return 1;
    cameras = mm_movie_camera_journal_preview(&journal->cameras, scene);
    services = file_seek_services(session);
    status = mm_preview_live_scene_edits(live, first, last, opening ? first : live->status.frame,
                                         &cameras, &services, &services);
    if (status != MM_PREVIEW_LIVE_OK)
        return status == MM_PREVIEW_LIVE_MEMORY || status == MM_PREVIEW_LIVE_SEEK_MEMORY ? -1 : 0;
    mm_caption_presentation_observe(&session->captions.presentation, live->publication.frame);
    mm_graphics_movie_frames_invalidate(&session->playback.frames);
    if (moved_bounds && !opening)
        reset_file_playback(session);
    return 1;
}

static int apply_file_actor_track(MMPreviewSession *session, MMU32 scene, MMU32 i, MMU32 number,
                                  const MMMovieSceneJournal *journal)
{
    MMPreviewLive *live = &session->live;
    const MMMovieSceneRange *range = mm_movie_range_journal_find(&journal->ranges, scene);
    const MMI32 first = range ? range->first : live->original_first;
    const MMI32 last = range ? range->last : live->original_last;
    const int bounds_changed = first != live->status.first || last != live->status.last;
    const MMWide old_clock = live->draw_clock;
    MMI32 frame = live->status.frame;
    MMPreviewActor *replacement = NULL;
    MMPreviewActor *previous;
    int result = file_actor_open_edited(session, scene, number, journal, &replacement);
    if (frame < first)
        frame = first;
    if (frame > last)
        frame = last;
    if (result > 0)
        result = file_actor_seek(session, replacement, frame);
    if (result > 0)
    {
        previous = mm_preview_live_exchange_actor(live, i, replacement);
        if (frame == live->status.frame && previous->state.onStage && replacement->state.onStage)
        {
            replacement->draw_order = previous->draw_order;
            live->draw_clock = old_clock;
        }
        if (bounds_changed)
            result = apply_file_scene(session, scene, journal, 0);
        else
            reset_file_playback(session);
        if (result <= 0)
            mm_preview_live_exchange_actor(live, i, previous);
        else
            replacement = previous;
        mm_preview_live_refresh_geometry(live);
    }
    if (result <= 0)
        live->draw_clock = old_clock;
    if (replacement)
        mm_brender_preview_actor_release(NULL, replacement);
    return result;
}

static MMU32 file_actor_index(const MMPreviewLive *live, MMU32 number)
{
    MMU32 i;
    for (i = 0; i < live->original_actors; ++i)
        if (((const MMPreviewActor *)mm_preview_live_actor(live, i))->number == number)
            break;
    return i;
}

static int file_actor_in_scene(void *context, MMU32 scene, MMU32 actor)
{
    const MMPreviewSession *session = context;
    const MMMovieActorMembership *member = mm_movie_scene_member(&session->scene_edits.journal, scene, actor);
    return !member || !(member->membership & MM_ACTOR_MEMBERSHIP_REMOVED);
}

static int apply_file_membership(MMPreviewSession *session, MMU32 scene, const MMMovieActorMembership *member,
                                 int present, const MMMovieSceneJournal *journal)
{
    MMPreviewLive *live = &session->live;
    if (live->status.ready && live->status.scene && live->actor_view == file_actor_view &&
        live->status.asset_number == scene)
    {
        const MMU32 number = member->actor.number;
        MMU32 i;
        if (present)
        {
            const MMWide clock = live->draw_clock;
            MMPreviewActor *actor = NULL;
            int result = file_actor_open_edited(session, scene, number, journal, &actor);
            i = member->index;
            if (result > 0)
                result = file_actor_seek(session, actor, live->status.frame);
            if (result > 0 && !mm_preview_live_insert_document_actor(live, i, actor))
                result = -1;
            if (result <= 0)
            {
                if (actor)
                    mm_brender_preview_actor_release(NULL, actor);
                live->draw_clock = clock;
                return result;
            }
            if (session->orbit.object >= (MMI32)i)
                ++session->orbit.object;
        }
        else
        {
            void *actor;
            i = file_actor_index(live, number);
            actor = mm_preview_live_take_document_actor(live, i);
            if (!actor)
                return 0;
            mm_brender_preview_actor_release(NULL, actor);
            if (session->orbit.object == (MMI32)i)
                mm_preview_orbit_reset(&session->orbit);
            else if (session->orbit.object > (MMI32)i)
                --session->orbit.object;
        }
        mm_preview_live_refresh_geometry(live);
        reset_file_playback(session);
    }
    if (session->playback.schedule)
        mm_movie_sound_schedule_clear(session->playback.schedule);
    return 1;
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
    int result = 1;
    MMU32 i;
    if (membership != MM_ACTOR_MEMBERSHIP_KEEP)
    {
        const int insert = membership == MM_ACTOR_MEMBERSHIP_INSERT;
        const MMMovieActorMembership *change = insert && old ? old : next;
        return apply_file_membership(session, scene, change ? change : old, insert, journal);
    }
    if (live->status.ready && live->status.scene && live->actor_view == file_actor_view &&
        live->status.asset_number == scene)
    {
        i = file_actor_index(live, number);
        if (i == live->original_actors)
            return 0;
        if (track_changed || text_changed)
            result = apply_file_actor_track(session, scene, i, number, journal);
        else
        {
            MMPreviewActor *actor = mm_preview_live_actor(live, i);
            const MMMovieActorPoseEdit *after = mm_movie_pose_journal_find(&journal->poses, scene, number);
            const MMPreviewOrbit orbit = session->orbit;
            result = file_actor_pose(session, actor, after, &session->orbit, (MMI32)i);
            if (result <= 0)
            {
                const MMMovieActorPoseEdit *previous = mm_movie_pose_journal_find(&before->poses, scene, number);
                session->orbit = orbit;
                if (file_actor_pose(session, actor, previous, NULL, (MMI32)i) <= 0)
                    file_scene_clear(session, 1);
            }
            mm_graphics_movie_frames_invalidate(&session->playback.frames);
        }
    }
    if (track_changed && result > 0 && session->playback.schedule)
        mm_movie_sound_schedule_clear(session->playback.schedule);
    return result;
}

static int apply_file_scene_edit(void *context, MMU32 scene, const MMU32 *actor, int scene_list,
                                  const MMMovieSceneJournal *journal)
{
    MMPreviewSession *session = context;
    const MMMovieSceneRange *before = mm_movie_range_journal_find(&session->scene_edits.journal.ranges, scene);
    const MMMovieSceneRange *after = mm_movie_range_journal_find(&journal->ranges, scene);
    int result;
    if (scene_list)
        return apply_file_order(session, journal);
    if (actor)
        return apply_file_actor_edit(session, scene, *actor, journal);
    result = apply_file_scene(session, scene, journal, 0);
    if (result > 0 && session->playback.schedule && (before || after) &&
        (!before || !after || before->first != after->first || before->last != after->last))
        mm_movie_sound_schedule_clear(session->playback.schedule);
    return result;
}

static int editable_file_scene(const MMPreviewSession *session)
{
    const MMPreviewLiveStatus *live = &session->live.status;
    return live->ready && live->scene && session->live.actor_view == file_actor_view && session->assets.stored.index;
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

static int animation_sound_graph(void *context, const MMTag *tag, MMMovieSessionGraph *graph)
{
    FileActorDraft *draft = context;
    return mm_preview_session_resolve_graph(draft->session, tag->sid, tag->type, tag->number, graph);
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
    draft->binding = file_actor_binding(session, NULL);
    draft->binding.actor = actor;
    mm_brender_preview_actor_services(&draft->binding, &draft->playback);
    draft->session = session;
    draft->edit.context = draft;
    draft->edit.playback = &draft->playback;
    draft->edit.write = capture_actor_track;
    draft->edit.sound_graph = animation_sound_graph;
    mm_brender_preview_actor_edit_services(&draft->edit, draft->binding.resources);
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

int mm_preview_frame_set_actor_action(MMPreviewSession *session, MMU32 index, MMI32 action, MMI32 cel, int freeze)
{
    MMActorAnimation request = {0};
    request.kind = MM_ACTOR_ANIMATION_ACTION;
    request.freeze = freeze != 0;
    request.action = action;
    request.cel = cel;
    return mm_preview_frame_edit_actor_animation(session, index, &request);
}

int mm_preview_frame_actor_costumes(const MMPreviewSession *session, MMU32 index, void *context,
                                    MMPreviewCostumeVisit *visit)
{
    const MMPreviewLive *live = &session->live;
    if (live->actor_view == file_actor_view)
    {
        const MMPreviewActor *actor = mm_preview_live_actor_view(live, index);
        if (actor)
        {
            const MMPreviewCostumeCatalog catalog = mm_brender_preview_actor_costumes(mm_brender_preview_file_resources());
            return mm_preview_actor_costumes(actor, &catalog, context, visit);
        }
    }
    return 0;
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
    result = read_playback_directory(session);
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
    const MMPreviewLiveStatus *live = &session->live.status;
    MMMovieCameraEdit edit;
    if (!editable_file_scene(session) || camera >= live->camera_count)
        return 0;
    edit.scene = live->asset_number;
    edit.frame = mm_scene_camera_key(live->first, live->frame);
    edit.camera = camera;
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

static void stop_playback_audio(MMPreviewSession *session)
{
    const MMPreviewPlaybackAudio *audio = &session->playback.audio;
    if (audio->stop)
        audio->stop(audio->context);
}

void mm_preview_frame_playback_audio(MMPreviewSession *session, const MMPreviewPlaybackAudio *audio)
{
    stop_playback_audio(session);
    if (session->playback.schedule)
        mm_movie_sound_schedule_clear(session->playback.schedule);
    if (audio)
        session->playback.audio = *audio;
    else
        memset(&session->playback.audio, 0, sizeof(session->playback.audio));
}

static void reset_file_playback(MMPreviewSession *session)
{
    MMPreviewSessionPlayback *playback = &session->playback;
    stop_playback_audio(session);
    mm_caption_presentation_rewind(&session->captions.presentation);
    mm_graphics_movie_frames_clear(&playback->frames);
    mm_graphics_movie_frames_invalidate(&playback->frames);
    mm_polled_playback_reset(&playback->clock, playback->clock.pacer.fps, 0);
    mm_polled_movie_reset(&playback->cursor, 0);
}

int mm_preview_frame_seek(MMPreviewSession *session, MMI32 frame)
{
    const int result = file_seek(session, frame);
    if (result == MM_PREVIEW_LIVE_OK)
        reset_file_playback(session);
    return result;
}

static void file_scene_clear(void *context, int preserve)
{
    MMPreviewSession *session = context;
    MMPreviewLiveServices services = {0};
    const int missing = session->has_missing_resource;
    services.actor_release = mm_brender_preview_actor_release;
    mm_preview_session_clear(session, preserve, &services);
    session->has_missing_resource = missing;
}

typedef struct FileSceneLoad
{
    MMPreviewSession *session;
    const MMMovieSceneJournal *journal;
} FileSceneLoad;

static void clear_file_scene_load(void *context, int preserve)
{
    file_scene_clear(((FileSceneLoad *)context)->session, preserve);
}

static int file_scene_background(void *context, const MMPreviewAdmissionTag *background, int virtual_scene)
{
    MMTag tag;
    int result;
    tag.sid = background->source;
    tag.cache = NULL;
    tag.type = virtual_scene ? MM_BACKGROUND : background->type;
    tag.number = background->number;
    result = mm_preview_frame_background(((FileSceneLoad *)context)->session, &tag, 0);
    return result == MM_PREVIEW_LIVE_MEMORY ? -1 : result == MM_PREVIEW_LIVE_OK;
}

static int file_scene_actor(void *context, MMU32 number, void **out)
{
    const FileSceneLoad *load = context;
    MMPreviewSession *session = load->session;
    MMPreviewActor *actor = NULL;
    const int result = file_actor_open_edited(session, session->live.status.asset_number, number,
                                              load->journal, &actor);
    *out = actor;
    return result;
}

static int file_scene_added_actors(void *context)
{
    const FileSceneLoad *load = context;
    MMPreviewSession *session = load->session;
    const MMMovieSceneJournal *journal = load->journal;
    const MMMovieActorMembership *members = mm_movie_membership_journal_data(&journal->members);
    MMPreviewLive *live = &session->live;
    MMU32 i;
    for (i = 0; i < journal->members.count; ++i)
        if (members[i].membership == MM_ACTOR_MEMBERSHIP_ADDED && members[i].actor.scene == live->status.asset_number)
        {
            MMPreviewActor *actor = NULL;
            int result = file_actor_open_edited(session, live->status.asset_number, members[i].actor.number, journal, &actor);
            if (result > 0 && !mm_preview_live_insert_document_actor(live, live->original_actors, actor))
                result = -1;
            if (result <= 0)
            {
                if (actor)
                    mm_brender_preview_actor_release(NULL, actor);
                return result;
            }
        }
    return 1;
}

static int file_scene_includes_actor(void *context, MMU32 scene, MMU32 actor)
{
    const FileSceneLoad *load = context;
    const MMMovieActorMembership *member = mm_movie_scene_member(load->journal, scene, actor);
    return !member || !(member->membership & MM_ACTOR_MEMBERSHIP_REMOVED);
}

static MMMovieGraphBytes file_stored_payload(const MMPreviewSession *session)
{
    return mm_archive_reader_wire_index(session->assets.reader) ?
           mm_archive_reader_stored_payload : mm_movie_owner_stored;
}

static int file_scene_caption(void *context, MMU32 number)
{
    MMPreviewSession *session = ((FileSceneLoad *)context)->session;
    const MMMovieSessionGraph graph = mm_native_archive_input_graph(&session->assets);
    MMPreviewCaptionText text = {0};
    const MMPreviewCaptionCodec codec = mm_preview_caption_text_codec(&text, 1, MM_TEXT_WINDOWS, 0, mm_native_text_host());
    MMPreviewOwnedCaption caption = {0};
    int result = mm_preview_caption_graph_owned(&graph, file_stored_payload(session), number, &codec, &caption);
    if (result > 0)
        result = mm_caption_scene_take(&session->captions, &caption);
    mm_preview_owned_caption_dispose(&caption);
    return result;
}

static int file_scene_first_frame(void *context, MMI32 frame)
{
    const int result = file_seek(((FileSceneLoad *)context)->session, frame);
    return result == MM_PREVIEW_LIVE_SEEK_MEMORY ? -1 : result == MM_PREVIEW_LIVE_OK;
}

static int file_scene_cue(void *context, const MMPreviewCue *cue)
{
    return mm_preview_scene_sound_cue(context, cue);
}

static int file_scene_presentation(void *context, const MMMovieSceneEvent *event)
{
    MMPreviewSession *session = ((FileSceneLoad *)context)->session;
    MMPreviewSceneSound *sound = &session->playback.sound;
    MMI32 kind, milliseconds;
    if (event->kind == MM_SCENE_PLAY_SOUND)
        return mm_preview_scene_sound_event(event, sound, file_scene_cue);
    if (event->kind == MM_SCENE_PAUSE)
        return mm_movie_scene_event_pause(event, &kind, &milliseconds) ?
               mm_preview_scene_sound_pause(sound, event->frame, kind, milliseconds) : 0;
    return 1;
}

static int file_select_scene(MMPreviewSession *session, MMU32 number, int preserve_framing,
                              const MMMovieSceneJournal *journal)
{
    MMPreviewAdmission admission = {0};
    MMPreviewAdmissionServices services = {0};
    MMMovieSceneSource source;
    FileSceneLoad load;
    MMU32 edits;
    int result;
    if (!session->running || !session->assets.reader || !session->cache || !mm_brender_material_shade()->texture)
        return MM_PREVIEW_ADMIT_CACHE;
    if (session->live.actors.count && session->live.actor_view != file_actor_view)
        return MM_PREVIEW_ADMIT_UNSUPPORTED;
    if (!mm_movie_scene_order_has(&journal->order, number))
        return MM_PREVIEW_ADMIT_SCENE_HEADER;
    admission.live = &session->live;
    admission.type = MM_SCENE_CHUNK;
    admission.number = number;
    admission.cache = 1;
    source.movie = mm_archive_reader_movie(session->assets.reader);
    source.graph = mm_native_archive_input_graph(&session->assets);
    load.session = session;
    load.journal = journal;
    services.context = &load;
    services.allocator = &session->live.actors.storage.allocator;
    services.clear = clear_file_scene_load;
    services.background = file_scene_background;
    services.scene = mm_movie_scene_reader(&source);
    services.caption = file_scene_caption;
    services.presentation = file_scene_presentation;
    services.actor_load = file_scene_actor;
    services.actor_release = mm_brender_preview_actor_release;
    services.actor_in_scene = file_scene_includes_actor;
    services.definition = mm_movie_scene_added(journal, number);
    services.sync = file_scene_added_actors;
    services.seek = file_scene_first_frame;
    session->has_missing_resource = 0;
    file_actor_rendering(&session->live);
    result = mm_preview_admit(&admission, preserve_framing, &services);
    if (result == MM_PREVIEW_ADMIT_OK &&
        (mm_movie_range_journal_find(&journal->ranges, number) ||
         mm_movie_camera_journal_find(&journal->cameras, number, &edits)))
    {
        const int applied = apply_file_scene(session, number, journal, 1);
        if (applied != 1)
            result = applied < 0 ? MM_PREVIEW_ADMIT_MEMORY : MM_PREVIEW_ADMIT_FRAME_READ;
    }
    if (result == MM_PREVIEW_ADMIT_OK && mm_caption_scene_publish(&session->captions, session->live.status.frame))
        result = MM_PREVIEW_ADMIT_MEMORY;
    if (result != MM_PREVIEW_ADMIT_OK)
        file_scene_clear(session, 0);
    return result;
}

int mm_preview_frame_select_scene(MMPreviewSession *session, MMU32 number, int preserve_framing)
{
    stop_playback_audio(session);
    return file_select_scene(session, number, preserve_framing, &session->scene_edits.journal);
}

typedef struct PlaybackDirectory
{
    MMMovieSceneOrder *order;
    int memory;
} PlaybackDirectory;

static int playback_root(void *context, MMU32 root) { (void)context; (void)root; return 1; }
static int playback_source(void *context, const MMMovieSourceName *source) { (void)context; (void)source; return 1; }

static int playback_scene(void *context, MMU32 slot, const MMMovieSessionScene *scene)
{
    PlaybackDirectory *directory = context;
    MMMovieSceneSlot row;
    row.scene = *scene;
    row.slot = slot;
    directory->memory = !mm_movie_scene_order_append(directory->order, &row);
    return !directory->memory;
}

static int read_playback_directory(MMPreviewSession *session)
{
    PlaybackDirectory directory = {0};
    MMArchiveDirectorySink sink = {NULL, playback_root, playback_scene, playback_source};
    MMArchiveDirectoryError error;
    int status;
    if (!session->running || !session->assets.reader)
        return MM_PREVIEW_ADMIT_CACHE;
    if (session->playback.directory.ready)
        return MM_PREVIEW_ADMIT_OK;
    directory.order = &session->playback.directory;
    directory.order->count = 0;
    sink.context = &directory;
    status = mm_archive_reader_directory(session->assets.reader, &sink, &error);
    if (directory.memory || status == MM_ARCHIVE_DIRECTORY_MEMORY)
        return MM_PREVIEW_ADMIT_MEMORY;
    if (status != MM_ARCHIVE_DIRECTORY_OK || !mm_archive_reader_movie(session->assets.reader))
        return MM_PREVIEW_ADMIT_SCENE_HEADER;
    directory.order->ready = 1;
    return MM_PREVIEW_ADMIT_OK;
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
    const int result = read_playback_directory(session);
    if (result == MM_PREVIEW_ADMIT_OK)
        *count = playback_order(session)->count;
    return result;
}

int mm_preview_frame_scene_at(MMPreviewSession *session, MMU32 index, MMMovieSessionScene *scene)
{
    const MMMovieSceneRange *range;
    MMU32 count;
    const int result = mm_preview_frame_scene_count(session, &count);
    if (result != MM_PREVIEW_ADMIT_OK)
        return result;
    if (index >= count)
        return MM_PREVIEW_ADMIT_SCENE_HEADER;
    *scene = mm_movie_scene_order_data(playback_order(session))[index].scene;
    range = mm_movie_range_journal_find(&session->scene_edits.journal.ranges, scene->number);
    if (range)
    {
        scene->first_frame = range->first;
        scene->last_frame = range->last;
    }
    return MM_PREVIEW_ADMIT_OK;
}

static int editable_file_order(MMPreviewSession *session)
{
    int result;
    if (!session->assets.stored.index || !session->cache ||
        (session->live.actors.count && session->live.actor_view != file_actor_view))
        return 0;
    result = read_playback_directory(session);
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
        before > playback_order(session)->count)
        return 0;
    result = read_edit_ids(session);
    if (result <= 0)
        return result;
    if (ids->scene_exhausted || ids->next_scene == 0xffffffffUL ||
        !mm_preview_session_resolve_graph(session, background->sid, background->type, background->number, &graph))
        return 0;
    mm_brender_preview_background_services(&renderer);
    result = mm_background_preview_open(&owner, &graph, background->number, session->palette, &renderer,
                                         &session->live.actors.storage.allocator);
    if (result <= 0)
        return result;
    mm_background_preview_close(owner);
    definition.number = ids->next_scene;
    definition.source = background->sid;
    definition.background = background->number;
    edit.before = before;
    edit.definition = &definition;
    result = edit_file_order(session, &edit);
    if (result > 0)
    {
        ++ids->next_scene;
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
    result = read_playback_directory(session);
    if (result != MM_PREVIEW_ADMIT_OK)
        return result == MM_PREVIEW_ADMIT_MEMORY ? -1 : 0;
    result = read_edit_ids(session);
    if (result <= 0)
        return result;
    if (ids->actor_chunk_exhausted || ids->next_actor_chunk == 0xffffffffUL || ids->next_actor_id > 2147483647UL)
        return 0;
    member->actor.scene = live->status.asset_number;
    member->actor.number = ids->next_actor_chunk;
    member->actor.actor_id = (MMI32)ids->next_actor_id;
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
        ++session->edit_ids.next_actor_chunk;
        ++session->edit_ids.next_actor_id;
        if (index)
            *index = member->index;
    }
    return result;
}

int mm_preview_frame_add_actor(MMPreviewSession *session, MMU32 template_number, const char *name,
                                const float point[3], MMU32 *index)
{
    MMMovieActorMembership member = {0};
    MMResourceCache *cache;
    MMTemplateOwner *tmpl;
    const MMTemplateState *state;
    int result = prepare_new_actor(session, point, &member);
    if (result <= 0)
        return result;
    if (!file_actor_name(session, name, &member))
        return 0;
    cache = mm_preview_session_resolve_cache(session, MM_MOVIE_RETAIL_SOURCE_ID, MM_TMPL, template_number);
    if (!cache)
        return 0;
    tmpl = mm_brender_preview_file_resources()->fetch_template(cache, MM_TMPL, template_number, NULL);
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
    {
        const MMTag *tag = request->material;
        MMResourceCache *cache = mm_preview_session_resolve_cache(session, tag->sid, tag->type, tag->number);
        material = cache ? resources->fetch_material(cache, tag->type, tag->number) : NULL;
    }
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

static const MMMovieSessionScene *playback_scene_at(const MMPreviewSession *session, size_t index)
{
    return &mm_movie_scene_order_data(playback_order(session))[index].scene;
}

static int select_playback_scene(MMPreviewSession *session, MMI32 scene, int continuing)
{
    MMPreviewSessionPlayback *playback = &session->playback;
    const MMPreviewPlaybackAudio *audio = &playback->audio;
    int result;
    if (scene < 0 || (MMU32)scene >= playback_order(session)->count)
        return MM_PREVIEW_ADMIT_SCENE_HEADER;
    if (continuing)
    {
        if (audio->cut)
            audio->cut(audio->context);
    }
    else
        stop_playback_audio(session);
    result = file_select_scene(session, playback_scene_at(session, (MMU32)scene)->number,
                                continuing, &session->scene_edits.journal);
    if (result == MM_PREVIEW_ADMIT_OK)
    {
        playback->selected = scene;
        mm_polled_playback_reset(&playback->clock, playback->clock.pacer.fps, continuing);
        mm_polled_movie_reset(&playback->cursor, continuing);
    }
    return result;
}

int mm_preview_frame_playback_select(MMPreviewSession *session, MMI32 scene)
{
    const int result = read_playback_directory(session);
    return result == MM_PREVIEW_ADMIT_OK ? select_playback_scene(session, scene, 0) : result;
}

static int collect_playback_actor_cues(void *context, void *output, MMPreviewCueSink *cue)
{
    const MMPreviewSession *session = context;
    return mm_preview_live_visit_cues(&session->live, output, cue);
}

static int play_frame_cue(void *context, const MMPreviewCue *cue, MMAudioCounter offset)
{
    MMPreviewSession *session = context;
    const MMPreviewPlaybackAudio *audio = &session->playback.audio;
    return audio->play(audio->context, session, cue, offset);
}

typedef struct FileSoundAnalysis
{
    MMPreviewSession *session;
    MMPreviewPresentation presentation;
} FileSoundAnalysis;

static const MMActorEventTable *file_edited_events(void *context, MMU32 scene, MMU32 actor)
{
    const MMPreviewSession *session = context;
    const MMActorTrack *track = mm_movie_scene_actor_track(&session->scene_edits.journal, scene, actor, NULL);
    return track ? track->events : NULL;
}

static int read_seek_scene(void *context, size_t index, MMMovieTimingRange *range, MMMovieTimingHolds *holds,
                           size_t *count)
{
    FileSoundAnalysis *analysis = context;
    MMPreviewSession *session = analysis->session;
    const MMMovieSessionScene *scene = playback_scene_at(session, index);
    const MMMovieSceneRange *edited = mm_movie_range_journal_find(&session->scene_edits.journal.ranges, scene->number);
    const MMMovieSessionGraph graph = mm_native_archive_input_graph(&session->assets);
    MMPreviewActorEventEdits actor_events = {NULL, file_edited_events, file_actor_in_scene};
    const MMMovieSceneJournal *journal = &session->scene_edits.journal;
    const MMMovieActorMembership *members = mm_movie_membership_journal_data(&journal->members);
    MMU32 i;
    MMPreviewCaptionText text = {0};
    const MMPreviewCaptionCodec codec = mm_preview_caption_text_codec(&text, 1, MM_TEXT_WINDOWS, 0, mm_native_text_host());
    MMPreviewOwnedPresentationOutput output = mm_preview_presentation_output(&analysis->presentation);
    actor_events.context = session;
    output.actor_events = &actor_events;
    if (mm_movie_scene_added(journal, scene->number))
        output.reset(output.context);
    else if (mm_preview_presentation_owned(&graph, file_stored_payload(session), scene->number, 1,
                                           session->caption_fonts.face != NULL, &codec, &output) <= 0)
        return 0;
    if (mm_preview_presentation_timing(&analysis->presentation, &session->caption_fonts, holds))
        return 0;
    for (i = 0; i < journal->members.count; ++i)
        if (members[i].membership == MM_ACTOR_MEMBERSHIP_ADDED && members[i].actor.scene == scene->number)
        {
            const MMActorEventTable *events = file_edited_events(session, scene->number, members[i].actor.number);
            if (events && mm_preview_actor_track_cues(events, members[i].actor.actor_id, output.context, output.cue) <= 0)
                return 0;
        }
    mm_preview_scene_sound_order_cues(analysis->presentation.sound, MM_SCENE_CHUNK, scene->number);
    range->chunk = scene->number;
    range->first = edited ? edited->first : scene->first_frame;
    range->last = edited ? edited->last : scene->last_frame;
    *count = analysis->presentation.sound->cue_count;
    return 1;
}

static int read_seek_cue(void *context, size_t row, MMMovieTimingCue *out)
{
    const FileSoundAnalysis *analysis = context;
    MMPreviewSession *session = analysis->session;
    const MMPreviewPlaybackAudio *audio = &session->playback.audio;
    const MMPreviewCue *cue = mm_preview_scene_sound_cues(analysis->presentation.sound) + row;
    MMPreviewOwnedAudio media = {0};
    int status;
    mm_preview_timing_cue(out, cue);
    status = mm_preview_session_sound_owned(session, cue, &media);
    if (status > 0 && !media.silent)
    {
        out->resolved_type = media.type;
        out->resolved_chunk = media.number;
        out->resolved_source = media.source;
        if (media.midi)
        {
            const MMMovieAudioEvent *events = (const MMMovieAudioEvent *)media.payload.data;
            out->audio_kind = MM_SOUND_CLIP_MIDI;
            out->seconds = media.event_count ? events[media.event_count - 1].milliseconds / 1000.0 : 0;
        }
        else if (audio->measure_wave(audio->context, media.payload.data, media.wave_bytes, &out->seconds) > 0)
            out->audio_kind = MM_SOUND_CLIP_SAMPLED;
    }
    mm_preview_owned_audio_dispose(&media);
    return status != -1 && status != -2;
}

static int resume_cue(void *context, const MMPreviewCue *cue, double seconds)
{
    return play_frame_cue(context, cue, mm_frame_sound_resume_samples(seconds));
}

static int restore_playback_audio(MMPreviewSession *session)
{
    MMPreviewSessionPlayback *playback = &session->playback;
    const MMI32 frame = session->live.publication.frame;
    const size_t through = (size_t)playback->selected + 1;
    const double fps = playback->clock.pacer.fps;
    if (!playback->audio.play || !playback->audio.measure_wave)
        return 1;
    if (!playback->selected && frame == session->live.status.first)
        return 1;
    if (!playback->schedule)
        playback->schedule = mm_movie_sound_schedule_create(fps > 0 ? 1.0 / fps : 1.0 / 6);
    if (!playback->schedule)
        return 0;
    if (mm_movie_sound_schedule_size(playback->schedule) < through)
    {
        const MMTag missing = session->missing_resource;
        const int had_missing = session->has_missing_resource;
        MMPreviewSceneSound sound = {0};
        MMCaptionScene captions = {0};
        FileSoundAnalysis analysis;
        MMMovieSoundAnalysis input = {NULL, read_seek_scene, read_seek_cue};
        int status;
        analysis.session = session;
        analysis.presentation.sound = &sound;
        analysis.presentation.captions = &captions;
        input.context = &analysis;
        mm_preview_scene_sound_init(&sound, NULL);
        if (!mm_caption_scene_init(&captions))
            return 0;
        status = mm_movie_sound_schedule_extend(playback->schedule, through, &input);
        mm_preview_scene_sound_clear(&sound);
        mm_caption_scene_dispose(&captions);
        session->missing_resource = missing;
        session->has_missing_resource = had_missing;
        if (status != MM_SOUND_COLLECT_OK)
            return 0;
    }
    playback->clock.restore_music = 0;
    return mm_preview_sound_resume(playback->schedule, (size_t)playback->selected, frame, session, resume_cue) == 1;
}

static int enter_playback_frame(void *context, int restore_music, double fps, MMPolledFrameWait *wait)
{
    MMPreviewSession *session = context;
    MMPreviewSceneSoundServices services = {0};
    services.context = session;
    if (session->playback.audio.play)
    {
        services.actors = collect_playback_actor_cues;
        services.play = play_frame_cue;
    }
    return mm_preview_scene_sound_enter(&session->playback.sound, session->live.publication.frame,
                                        restore_music, fps, &services, wait);
}

static int playback_sound_pending(void *context, int *active)
{
    const MMPreviewSession *session = context;
    const MMPreviewPlaybackAudio *audio = &session->playback.audio;
    *active = audio->pending && audio->pending(audio->context);
    return 1;
}

static void playback_transition_ended(void *context)
{
    MMPreviewSession *session = context;
    mm_graphics_movie_frames_clear(&session->playback.frames);
}

static int playback_measure_captions(void *context, int *scroll)
{
    MMPreviewSession *session = context;
    *scroll = 0;
    return !session->caption_fonts.face || mm_caption_scene_measure_scroll(&session->captions,
        session->live.publication.frame, &session->caption_fonts, scroll) == 0;
}

typedef struct FilePlaybackUpdate
{
    MMPreviewSession *session;
    MMGraphicsMovieCapture outgoing;
} FilePlaybackUpdate;

static int poll_playback(void *context, int playing, double elapsed, int click, int *advance)
{
    MMPreviewSession *session = ((FilePlaybackUpdate *)context)->session;
    const MMPreviewPlaybackAudio *audio = &session->playback.audio;
    MMPolledPlaybackServices services = {NULL, enter_playback_frame, playback_measure_captions,
                                         playback_sound_pending, playback_transition_ended};
    MMPolledPlaybackUpdate update;
    int result;
    if (audio->update)
        audio->update(audio->context, playing);
    services.context = session;
    result = mm_polled_playback_update(&session->playback.clock, playing, elapsed, click, &services, &update);
    if (result && update.scroll_step)
    {
        mm_caption_presentation_scroll(&session->captions.presentation, session->live.publication.frame);
        mm_graphics_movie_frames_invalidate(&session->playback.frames);
    }
    *advance = update.advance;
    return result;
}

static void playback_position(void *context, MMPlaybackPosition *position, MMI32 *first)
{
    const MMPreviewSession *session = ((const FilePlaybackUpdate *)context)->session;
    const MMPreviewSessionPlayback *playback = &session->playback;
    position->scene = playback->selected;
    position->sceneCount = (MMI32)playback_order(session)->count;
    position->frame = session->live.publication.frame;
    position->lastFrame = session->live.status.last;
    position->transition = playback_scene_at(session, (MMU32)playback->selected)->transition;
    *first = session->live.status.first;
}

static int capture_outgoing(FilePlaybackUpdate *update, MMI32 scene)
{
    MMPreviewSession *session = update->session;
    MMPreviewSessionPlayback *playback = &session->playback;
    const MMGraphicsMoviePaletteSource palette = mm_preview_frame_movie_palette(session);
    if (!mm_graphics_movie_transition(playback_scene_at(session, (MMU32)scene)->transition).duration_ms)
        return 1;
    if (playback->frames.presented_scene != scene || playback->presented_frame != session->live.publication.frame)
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
        status = mm_preview_frame_render_owned(session, &view, &frame, 0, NULL);
        mm_preview_owned_frame_clear(&frame);
        if (status != MM_PREVIEW_OK)
            return 0;
    }
    mm_graphics_movie_frames_capture(&playback->frames, scene, &update->outgoing, &palette);
    return update->outgoing.surface.pixels != NULL;
}

static int playback_effect(void *context, MMPolledMovieEffect effect, MMI32 value)
{
    FilePlaybackUpdate *update = context;
    MMPreviewSession *session = update->session;
    MMPreviewSessionPlayback *playback = &session->playback;
    switch (effect)
    {
    case MM_POLLED_MOVIE_RESTORE_AUDIO:
        return restore_playback_audio(session);
    case MM_POLLED_MOVIE_SET_FRAME:
        return file_seek(session, value) == MM_PREVIEW_LIVE_OK;
    case MM_POLLED_MOVIE_REWIND:
        if (file_seek(session, value) != MM_PREVIEW_LIVE_OK)
            return 0;
        stop_playback_audio(session);
        mm_caption_presentation_rewind(&session->captions.presentation);
        mm_graphics_movie_frames_invalidate(&playback->frames);
        mm_polled_playback_reset(&playback->clock, playback->clock.pacer.fps, 1);
        mm_polled_movie_reset(&playback->cursor, 0);
        break;
    case MM_POLLED_MOVIE_CAPTURE_OUTGOING:
        return capture_outgoing(update, value);
    case MM_POLLED_MOVIE_SELECT_SCENE:
        return select_playback_scene(session, value, 1) == MM_PREVIEW_ADMIT_OK;
    case MM_POLLED_MOVIE_START_TRANSITION:
        if (update->outgoing.surface.pixels)
        {
            const MMGraphicsMoviePaletteSource palette = mm_preview_frame_movie_palette(session);
            return mm_graphics_movie_frames_begin(&playback->frames, &playback->clock, value,
                                                  &update->outgoing, &palette, NULL) == 1;
        }
        break;
    case MM_POLLED_MOVIE_STOP:
        stop_playback_audio(session);
        mm_graphics_movie_frames_clear(&playback->frames);
        mm_polled_playback_reset(&playback->clock, playback->clock.pacer.fps, 0);
        break;
    default:
        break;
    }
    return 1;
}

int mm_preview_frame_playback_update(MMPreviewSession *session, int playing, int loop_scene, double elapsed,
                                     int click, MMPolledMovieResult *result)
{
    MMPreviewSessionPlayback *playback = &session->playback;
    FilePlaybackUpdate update = {0};
    MMPolledMovieServices services = {NULL, poll_playback, playback_position, playback_effect};
    MMU32 index;
    int status;
    if (!result)
        return MM_POLLED_MOVIE_INVALID;
    memset(result, 0, sizeof(*result));
    if (!session->live.status.ready || session->live.actor_view != file_actor_view ||
        session->live.publication.phase != MM_MOVIE_FRAME_COMMITTED || !(elapsed >= 0 && elapsed <= DBL_MAX))
        return MM_POLLED_MOVIE_INVALID;
    if (playback->selected < 0)
    {
        if (read_playback_directory(session) != MM_PREVIEW_ADMIT_OK)
            return 0;
        for (index = 0; index < playback_order(session)->count; ++index)
            if (playback_scene_at(session, index)->number == session->live.status.asset_number)
            {
                playback->selected = (MMI32)index;
                break;
            }
    }
    if (playback->selected < 0)
        return MM_POLLED_MOVIE_INVALID;
    update.session = session;
    services.context = &update;
    status = mm_polled_movie_update(&playback->cursor, &playback->clock, playback->selected,
                                    playing && !playback->cursor.finished, loop_scene, elapsed, click, &services, result);
    mm_graphics_movie_capture_dispose(&update.outgoing);
    return status;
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

static int paint_captions(MMPreviewSession *session, const MMPreviewView *view, MMPreviewImage *image)
{
    MMCaptionOutput output = {0};
    MMCaptionScenePaint paint;
    size_t pixels = (size_t)image->width * image->height;
    int status;
    output.rgba = image->rgba;
    output.rgba_bytes = pixels * 4;
    output.width = image->width;
    output.height = image->height;
    output.camera = &image->scene_camera;
    output.view = &image->projection;
    output.depth = image->depth;
    output.depth_count = image->depth ? pixels : 0;
    output.covered = &image->covered;
    output.authored = view->authored;
    paint.fonts = &session->caption_fonts;
    paint.rasters = &session->caption_rasters;
    paint.palette = session;
    paint.colour = caption_colour;
    status = mm_caption_scene_paint(&session->captions, session->live.status.frame, NULL, 0, &output, &paint);
    return !status ? MM_PREVIEW_OK : status == MM_CAPTION_RUNS_MEMORY ? MM_PREVIEW_MEMORY : MM_PREVIEW_HOST;
}

static int movie_view(const MMPreviewSession *session, const MMPreviewView *view, const MMPreviewFrameOptions *options)
{
    const MMPreviewSessionPlayback *playback = &session->playback;
    return view->authored && !view->free_camera && !view->display && !options->isolated_bounds &&
           options->only_object < 0 && playback->selected >= 0 &&
           session->live.publication.phase == MM_MOVIE_FRAME_COMMITTED &&
           (playback->clock.transition ||
            mm_graphics_movie_transition(playback_scene_at(session, (MMU32)playback->selected)->transition).duration_ms > 0);
}

static int present_movie_frame(MMPreviewSession *session, MMPreviewImage *image, const unsigned char *indices)
{
    MMPreviewSessionPlayback *playback = &session->playback;
    MMPixelSurface surface;
    surface.pixels = image->rgba;
    surface.width = (MMI32)image->width;
    surface.height = (MMI32)image->height;
    surface.pitch = surface.width * 4;
    surface.depth = 32;
    if (!mm_graphics_movie_frames_present(&playback->frames, &playback->clock, playback->selected, &surface,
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
    const int movie = movie_view(session, view, options);
    int result;
    frame.output = output;
    bind_frame(&services, &frame, session);
    services.only_object = options->only_object;
    services.object_corners = options->object_corners;
    services.object_corners_valid = options->object_corners_valid;
    services.output = pixels;
    if (output->indices || (movie && mm_graphics_movie_frames_has_palette(&session->playback.frames)))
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
    if (result == MM_PREVIEW_OK && options->only_object < 0 && session->captions.count && session->caption_fonts.face)
        result = paint_captions(session, view, image);
    if (result == MM_PREVIEW_OK && movie)
        result = present_movie_frame(session, image, frame.index_plane);
    if (!output->indices)
        free(frame.index_plane);
    return result;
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

int mm_preview_frame_render_owned(MMPreviewSession *session, const MMPreviewView *view, MMPreviewOwnedFrame *frame,
                                  int include_indices, const MMPreviewFrameHost *host)
{
    MMPreviewFrameOptions options = {0};
    MMPreviewFrameOutput output = {0};
    MMPreviewImage image = {0};
    int status;
    mm_preview_owned_frame_clear(frame);
    options.only_object = -1;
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
