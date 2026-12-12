#include "player.h"
#include "actor_track_edit.h"
#include "animation_timeline.h"
#include "archive_file.h"
#include "caption_sample.h"
#include "camera_guide.h"
#include "journal_owner.h"
#include "live_document.h"
#include "movie_open.h"
#include "sound_sheet.h"
#include "storyboard.h"
#include "mm/caption_runs.h"
#include "mm/caption_raster.h"
#include "mm/caption_faces.h"
#include "mm/caption_scene.h"
#include "mm/file_font_host.h"
#include "mm/movie_scene.h"
#include "mm/movie_undo.h"
#include "mm/native_path.h"
#include "mm/native_stage.h"
#include "mm/preview_frame.h"
#include "mm/preview_objects.h"
#include "mm/preview_session.h"
#include "caption_catalog.h"
#include "playback_scene.h"
#include "mm/scene_events.h"
#include "mm/text.h"
#include <SDL3/SDL_thread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define CHECK(value)                                                                                                   \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(value))                                                                                                  \
        {                                                                                                              \
            fprintf(stderr, "line %d: %s: %s\n", __LINE__, #value, marcus_error(player));                              \
            goto failed;                                                                                               \
        }                                                                                                              \
    } while (0)

static int orbit_centred(const MarcusProjection *projection, const MarcusBounds *bounds)
{
    double center[3], offset;
    int axis, corner, row;
    for (axis = 0; axis < 3; ++axis)
    {
        center[axis] = 0;
        for (corner = 0; corner < 8; ++corner)
            center[axis] += bounds->corners[corner * 3 + axis] / 8.0;
    }
    for (row = 0; row < 2; ++row)
    {
        offset = 0;
        for (axis = 0; axis < 3; ++axis)
            offset += (center[axis] - projection->transform[9 + axis]) * projection->transform[row * 3 + axis];
        if (fabs(offset) > 0.1)
            return 0;
    }
    return bounds->valid;
}
/* Camera math only: projection used by world-space controls must agree with
 * the renderer for rotated cameras and both perspective/orthographic lenses. */
static int matrices_match(const MarcusProjection *projection)
{
    float view[16], clip[16];
    double local[4], world[4], camera[4], screen[4], depth, span;
    int sample, row, axis;
    if (!camera_projection_matrices(projection, view, clip)) return 0;
    for (sample = 0; sample < 3; ++sample)
    {
        depth = sample == 0 ? projection->near_clip : sample == 1 ? projection->far_clip :
            (projection->near_clip + projection->far_clip) / 2;
        span = projection->orthographic ? projection->ortho_height / 2 :
            depth * tan(projection->vertical_fov * .008726646259971648);
        local[0] = span * projection->aspect / 2;
        local[1] = span / 4;
        local[2] = -depth;
        local[3] = world[3] = 1;
        for (axis = 0; axis < 3; ++axis)
        {
            world[axis] = projection->transform[9 + axis];
            for (row = 0; row < 3; ++row) world[axis] += projection->transform[row * 3 + axis] * local[row];
        }
        for (row = 0; row < 4; ++row)
        {
            camera[row] = 0;
            for (axis = 0; axis < 4; ++axis) camera[row] += view[axis * 4 + row] * world[axis];
            if (fabs(camera[row] - local[row]) > .002 * (1 + fabs(local[row]))) return 0;
        }
        for (row = 0; row < 4; ++row)
        {
            screen[row] = 0;
            for (axis = 0; axis < 4; ++axis) screen[row] += clip[axis * 4 + row] * camera[axis];
        }
        if (fabs(screen[0] / screen[3] - .5) > .002 || fabs(screen[1] / screen[3] - .25) > .002) return 0;
        if (sample < 2 && fabs(screen[2] / screen[3] - (sample ? 1 : -1)) > .002) return 0;
    }
    return 1;
}
typedef struct LiveDocumentProbe
{
    char effects[24];
    size_t count;
    MMI32 reject_source;
    int reject_allocations;
    MarcusLiveDocumentInstallStatus installed;
    int reject_sound_sheet;
    MMI32 reloaded_scene;
} LiveDocumentProbe;

static int live_effect(void *context, char effect)
{
    LiveDocumentProbe *probe = (LiveDocumentProbe *)context;
    if (probe->count >= sizeof(probe->effects) - 1) return 0;
    probe->effects[probe->count++] = effect;
    probe->effects[probe->count] = 0;
    return 1;
}

static int live_resources(void *p) { return live_effect(p, 'R'); }
static int live_retail(void *p) { return live_effect(p, 'L'); }
static int live_mount(void *p, MMI32 source, void *file)
{
    const LiveDocumentProbe *probe = (const LiveDocumentProbe *)p;
    return file && source >= 30 && source <= 33 && live_effect(p, (char)('0' + source - 30)) &&
           source != probe->reject_source;
}
static int live_install(void *p, const MarcusLiveDocument *document, MarcusLiveDocumentInstallStatus *installed)
{
    (void)document;
    *installed = ((LiveDocumentProbe *)p)->installed;
    return live_effect(p, 'I');
}
static void live_reset_timing(void *p) { live_effect(p, 'T'); }
static int live_reload_sound_sheet(void *p, MMI32 scene)
{
    LiveDocumentProbe *probe = p;
    probe->reloaded_scene = scene;
    return live_effect(p, 'S') && !probe->reject_sound_sheet;
}
static int name_is(const MarcusActorNames *names, MMI32 actor, const char *expected)
{
    const char *name = marcus_actor_names_get(names, actor, NULL);
    return name && !strcmp(name, expected);
}
static const MMPreviewActor *live_actor_view(const void *actor) { return actor; }
static void live_actor_release(void *context, void *actor)
{
    (void)context;
    (void)actor;
}
static void live_hold(void *p) { ++*(int *)p; }
static void live_release(void *p) { --*(int *)p; }
static void *live_resize(void *p, void *previous, MMU32 old_bytes, MMU32 count, int priority)
{
    (void)old_bytes;
    (void)priority;
    return ((LiveDocumentProbe *)p)->reject_allocations ? NULL : realloc(previous, count);
}
static void live_dispose(void *p, void *block, MMU32 count)
{
    (void)p;
    (void)count;
    free(block);
}

/* Live metadata and playback effects without a renderer or UI input. */
static int check_live_document(MarcusPlayer *player)
{
    static const unsigned char paint[MARCUS_BOARD_PIXELS] = {0};
    const MMMovieEditFileServices files = {live_hold, live_release};
    const MarcusScene authored = {"Authored", 40, -4, 80, MARCUS_TRANSITION_DISSOLVE};
    const MMMovieSceneSlot archive_scene = {{40, -4, 80, MARCUS_TRANSITION_DISSOLVE}, 6};
    const MMMovieSceneRange range = {40, -6, 83}, inserted_range = {7, 1, 5};
    const MMMovieTimingScene cached_first = {{40, -4, 80}}, cached_second = {{3, 1, 2}};
    MMPreviewLiveScene definition = {7, 1, 2};
    MMPreviewLiveProp prop = {7, 41, 42, 2, 9, 1, 5, {0, 0, 0}};
    MMMovieActorTextEdit text = {0};
    MMMovieActorTrackEdit track = {7, 41, 33, NULL, 0, 0};
    MarcusLiveDocument doc = {0};
    MMMovieSceneDefinitions definitions = {0};
    MMMovieSceneOrder order = {0}, original = {0};
    MMMovieRangeJournal ranges = {0};
    MMMovieActorMembershipJournal props = {0};
    MMMovieTextJournal texts = {0};
    MMMovieActorTrackJournal tracks = {0};
    MarcusBoardStore boards = {0};
    MarcusBoardWire board = {0};
    MarcusSceneRows base = {0}, current = {0};
    MarcusActorNames base_names = {0}, names = {0};
    MMPreviewSession session = {0};
    MMPreviewSessionServices session_services = {0};
    MMPreviewActor actor = {0};
    MarcusScene *rows;
    LiveDocumentProbe probe = {0};
    MMStorageAllocator allocator = {NULL, live_resize, live_dispose};
    MarcusLiveDocumentServices s = {NULL, live_resources, live_retail, live_mount, live_install,
                                    live_reset_timing, live_reload_sound_sheet};
    const char counted[] = {'A', 0, 'B', 0};
    const char *name;
    char label[16];
    size_t bytes;
    int file = 1, ok = 0;
    allocator.context = s.context = &probe;
    session_services.actor_release = live_actor_release;
    CHECK(mm_preview_session_init(&session, NULL));
    session.live.status.ready = 1;
    session.live.status.asset_number = 7;
    actor.number = 42;
    actor.header.actor_id = 10;
    CHECK(mm_preview_live_adopt(&session.live, &actor) == MM_PREVIEW_LIVE_OK);
    CHECK(marcus_scene_rows_init(&base, NULL) && marcus_scene_rows_init(&current, &allocator));
    CHECK(marcus_actor_names_init(&base_names, NULL) && marcus_actor_names_init(&names, NULL));
    CHECK(marcus_actor_names_set(&base_names, 9, "Original", 8));
    CHECK(marcus_actor_names_set(&base_names, -9, counted, 3));
    CHECK(marcus_actor_names_set(&base_names, -10, "", 0));
    CHECK(marcus_actor_names_set(&base_names, -11, "A\xe2\x82\xac", 4));
    CHECK(marcus_actor_names_set(&names, 50, "Previous", 8));
    CHECK(mm_movie_scene_definitions_init(&definitions, NULL) && mm_movie_scene_order_init(&order, NULL) &&
          mm_movie_scene_order_init(&original, NULL) && mm_movie_scene_order_append(&original, &archive_scene) &&
          mm_movie_range_journal_init(&ranges, NULL) &&
          mm_movie_membership_journal_init(&props, NULL, &files) && mm_movie_text_journal_init(&texts, NULL, &files) &&
          mm_movie_track_journal_init(&tracks, NULL, &files) && marcus_board_store_init(&boards, NULL, &files));
    CHECK(marcus_scene_rows_resize(&base, 1) && marcus_scene_rows_resize(&current, 1));
    original.ready = 1;
    *(MarcusScene *)base.storage.buffers[0].data = authored;
    *(MarcusScene *)current.storage.buffers[0].data = authored;
    CHECK(marcus_scene_order_append(&order, &definitions, &original, &definition) == 1);
    definition.number = 3;
    definition.source = 30;
    CHECK(marcus_scene_order_append(&order, &definitions, &original, &definition) == 1);
    CHECK(mm_movie_range_journal_set(&ranges, &range) && mm_movie_range_journal_set(&ranges, &inserted_range));
    CHECK(mm_movie_membership_journal_add_source(&props, &prop, "Retail", NULL));
    prop.number = 42;
    prop.source = 31;
    prop.actor_id = 10;
    CHECK(mm_movie_membership_journal_add_source(&props, &prop, "Generated", &file));
    text.scene = 7;
    text.actor = 42;
    text.source = 32;
    text.file = track.file = &file;
    CHECK(mm_text_author_prepare_name("Edited", &text.name) == MM_TEXT_NAME_OK &&
          mm_movie_text_journal_set(&texts, &text) && mm_movie_track_journal_set(&tracks, &track));
    board.values.angle_count = 1;
    board.values.colour_count = MARCUS_BOARD_SWATCH_COUNT;
    memcpy(board.values.colours, marcus_board_swatches, sizeof(marcus_board_swatches));
    board.values.angles[0].fov = 45;
    board.values.angles[0].near_clip = 1;
    board.values.angles[0].far_clip = 100;
    board.pixels[0] = paint;
    CHECK(marcus_board_store_set(&boards, 3, 30, 1, &file, &board));
    CHECK(marcus_board_store_set(&boards, 7, 0, 1, &file, &board));
    doc.retail_source = 2;
    doc.definitions.scenes = &definitions;
    doc.definitions.members = &props;
    doc.order = &order;
    doc.boards = &boards;
    doc.texts = &texts;
    doc.tracks = &tracks;
    doc.ranges = &ranges;

    CHECK(marcus_live_document_mount_boards(&boards, &s) && !strcmp(probe.effects, "0"));
    probe.count = 0;
    probe.reject_source = 33;
    CHECK(marcus_live_document_apply(&doc, &s, &session, &current, &base, &original, &names, &base_names) ==
          MARCUS_LIVE_DOCUMENT_FAILED);
    CHECK(!strcmp(probe.effects, "RL0123") && current.count == 1 && name_is(&names, 50, "Previous"));
    probe.count = 0;
    probe.reject_source = 0;
    CHECK(marcus_live_document_apply(&doc, &s, &session, &current, &base, &original, &names, &base_names) ==
          MARCUS_LIVE_DOCUMENT_FAILED);
    CHECK(!strcmp(probe.effects, "RL0123I") && current.count == 1 && name_is(&names, 50, "Previous"));
    probe.count = 0;
    session.live.actor_view = live_actor_view;
    probe.reject_allocations = 1;
    CHECK(marcus_live_document_apply(&doc, &s, &session, &current, &base, &original, &names, &base_names) ==
          MARCUS_LIVE_DOCUMENT_MEMORY);
    rows = (MarcusScene *)current.storage.buffers[0].data;
    CHECK(current.count == 1 && rows[0].first_frame == -4 && !strcmp(rows[0].name, "Authored"));
    CHECK(name_is(&names, 50, "Previous") && !marcus_actor_names_get(&names, 10, NULL));
    probe.count = 0;
    probe.reject_allocations = 0;
    CHECK(marcus_live_document_apply(&doc, &s, &session, &current, &base, &original, &names, &base_names) ==
          MARCUS_LIVE_DOCUMENT_OK);
    CHECK(!strcmp(probe.effects, "RL0123I") && current.count == 3);
    CHECK(name_is(&names, 9, "Retail") && name_is(&names, 10, "Edited") && name_is(&base_names, 9, "Original"));
    CHECK(name_is(&names, -10, "") && !marcus_actor_names_get(&names, 50, NULL));
    name = marcus_actor_names_get(&names, -9, &bytes);
    CHECK(name && bytes == 3 && !memcmp(name, counted, sizeof(counted)));
    marcus_actor_display_name(&names, -11, 0, 0, label, 4);
    CHECK(!strcmp(label, "A"));
    marcus_actor_display_name(&names, 50, 0, 1, label, sizeof(label));
    CHECK(!strcmp(label, "Prop 50"));
    rows = (MarcusScene *)current.storage.buffers[0].data;
    CHECK(rows[0].chunk == 40 && rows[0].first_frame == -6 && rows[0].last_frame == 83 &&
          rows[0].transition == MARCUS_TRANSITION_DISSOLVE && !strcmp(rows[0].name, "Authored"));
    CHECK(rows[1].chunk == 7 && rows[1].last_frame == 5 && !strcmp(rows[1].name, "Scene 2"));
    CHECK(rows[2].chunk == 3 && rows[2].first_frame == 1 && rows[2].last_frame == 1 && !strcmp(rows[2].name, "Scene 3"));
    CHECK(mm_movie_scene_order_data(&order)[0].slot == 6);

    probe.count = 0;
    probe.installed.actors = 2;
    session.playback.selected = 1;
    CHECK(marcus_live_document_apply(&doc, &s, &session, &current, &base, &original, &names, &base_names) ==
          MARCUS_LIVE_DOCUMENT_OK);
    CHECK(!strcmp(probe.effects, "RL0123IT"));

    probe.count = 0;
    probe.installed.actors = 1;
    probe.installed.sounds = 2;
    CHECK(marcus_live_document_apply(&doc, &s, &session, &current, &base, &original, &names, &base_names) ==
          MARCUS_LIVE_DOCUMENT_OK);
    CHECK(!strcmp(probe.effects, "RL0123ITS") && probe.reloaded_scene == 1);

    probe.count = 0;
    probe.installed.sounds = 1;
    probe.installed.captions = 2;
    session.playback.selected = 2;
    CHECK(marcus_live_document_apply(&doc, &s, &session, &current, &base, &original, &names, &base_names) ==
          MARCUS_LIVE_DOCUMENT_OK);
    CHECK(!strcmp(probe.effects, "RL0123IT"));

    probe.count = 0;
    session.playback.selected = 1;
    probe.reject_sound_sheet = 1;
    CHECK(marcus_live_document_apply(&doc, &s, &session, &current, &base, &original, &names, &base_names) ==
          MARCUS_LIVE_DOCUMENT_FAILED);
    CHECK(!strcmp(probe.effects, "RL0123ITS") && current.count == 3 && name_is(&names, 10, "Edited"));

    probe.count = 0;
    probe.installed.captions = 1;
    probe.reject_sound_sheet = 0;
    session.playback.schedule = mm_movie_sound_schedule_create(.125);
    CHECK(session.playback.schedule && mm_movie_sound_schedule_append(session.playback.schedule, &cached_first) &&
          mm_movie_sound_schedule_append(session.playback.schedule, &cached_second));
    CHECK(marcus_live_document_apply(&doc, &s, &session, &current, &base, &original, &names, &base_names) ==
          MARCUS_LIVE_DOCUMENT_OK);
    CHECK(!strcmp(probe.effects, "RL0123IS") && probe.reloaded_scene == 1 &&
          mm_movie_sound_schedule_size(mm_preview_session_seek_schedule(&session)) == 1);

    probe.count = 0;
    session.playback.selected = 0;
    session.live.status.asset_number = 40;
    probe.installed.captions = 2;
    CHECK(marcus_live_document_apply(&doc, &s, &session, &current, &base, &original, &names, &base_names) ==
          MARCUS_LIVE_DOCUMENT_OK);
    CHECK(!strcmp(probe.effects, "RL0123IT"));
    ok = 1;
failed:
    mm_preview_session_dispose(&session, &session_services);
    marcus_actor_names_dispose(&names);
    marcus_actor_names_dispose(&base_names);
    marcus_scene_rows_dispose(&current);
    marcus_scene_rows_dispose(&base);
    marcus_board_store_dispose(&boards);
    mm_movie_track_journal_dispose(&tracks);
    mm_movie_text_journal_dispose(&texts);
    mm_movie_membership_journal_dispose(&props);
    mm_movie_range_journal_dispose(&ranges);
    mm_movie_scene_order_dispose(&order);
    mm_movie_scene_order_dispose(&original);
    mm_movie_scene_definitions_dispose(&definitions);
    return ok && file == 1;
}

typedef struct RangePublicationProbe
{
    const MarcusMovieState *movie;
    const MMPreviewSession *session;
    const MMMovieRangeJournal *current, *replacement;
    int installed_before_invalidation, released_after_invalidation;
} RangePublicationProbe;

static void install_range_probe(void *p)
{
    RangePublicationProbe *probe = p;
    probe->installed_before_invalidation = probe->movie->document == 3 &&
        probe->session->playback.presentation.frames.presented_scene == 1;
    probe->current = probe->replacement;
}

static void release_range_probe(void *p)
{
    RangePublicationProbe *probe = (RangePublicationProbe *)p;
    if (probe->movie)
        probe->released_after_invalidation = probe->current == probe->replacement && probe->movie->document == 4 &&
            probe->session->playback.presentation.frames.presented_scene == -1 && !probe->movie->modified;
}

static int range_cached_animation(void *p, int object, struct MMPreviewFrameTimeline **timeline,
                                  MarcusAnimationError *error)
{
    (void)p;
    (void)object;
    (void)timeline;
    (void)error;
    return 0;
}

static int check_journal_owners(MarcusPlayer *player)
{
    MarcusRangeJournalOwner *range = NULL, *range_draft = NULL, *saved_range = NULL;
    MarcusPoseJournalOwner *pose = NULL, *pose_draft = NULL, *saved_pose = NULL;
    const MMMovieSceneRange original = {40, 1, 7}, changed = {40, -2, 9};
    const float original_offset[3] = {1, 2, 3}, delta[3] = {2, 0, 0};
    const MMMovieSceneRange *range_row;
    const MMMovieActorPoseEdit *pose_row;
    float offset[3];
    int ok = 0;

    range = marcus_range_owner_create(NULL);
    pose = marcus_pose_owner_create(NULL);
    CHECK(range && pose && mm_movie_range_journal_set(marcus_range_owner_draft(range), &original) &&
          mm_movie_pose_journal_move(marcus_pose_owner_draft(pose), 40, 73, original_offset, offset));
    marcus_range_owner_retain(range);
    marcus_pose_owner_retain(pose);
    saved_range = range;
    saved_pose = pose;
    CHECK(!marcus_range_owner_draft(range) && !marcus_pose_owner_draft(pose));

    range_draft = marcus_range_owner_create(marcus_range_owner_read(range));
    pose_draft = marcus_pose_owner_create(marcus_pose_owner_read(pose));
    CHECK(range_draft && pose_draft && marcus_range_owner_read(range_draft) != marcus_range_owner_read(saved_range) &&
          marcus_pose_owner_read(pose_draft) != marcus_pose_owner_read(saved_pose));
    CHECK(mm_movie_range_journal_set(marcus_range_owner_draft(range_draft), &changed) &&
          mm_movie_pose_journal_move(marcus_pose_owner_draft(pose_draft), 40, 73, delta, offset));
    marcus_range_owner_release(range);
    marcus_pose_owner_release(pose);
    range = NULL;
    pose = NULL;
    range_row = mm_movie_range_journal_find(marcus_range_owner_read(saved_range), 40);
    pose_row = mm_movie_pose_journal_find(marcus_pose_owner_read(saved_pose), 40, 73);
    CHECK(range_row && range_row->first == 1 && range_row->last == 7 && pose_row && pose_row->offset[0] == 1);
    range_row = mm_movie_range_journal_find(marcus_range_owner_read(range_draft), 40);
    pose_row = mm_movie_pose_journal_find(marcus_pose_owner_read(pose_draft), 40, 73);
    CHECK(range_row && range_row->first == -2 && range_row->last == 9 && pose_row && pose_row->offset[0] == 3);
    ok = 1;
failed:
    marcus_range_owner_release(range);
    marcus_range_owner_release(range_draft);
    marcus_range_owner_release(saved_range);
    marcus_pose_owner_release(pose);
    marcus_pose_owner_release(pose_draft);
    marcus_pose_owner_release(saved_pose);
    return ok;
}

static int check_scene_journal_owner(MarcusPlayer *player)
{
    const MMMovieSceneSlot original = {{17, 1, 5, 0}, 0};
    const MMPreviewLiveScene first = {40, 12, 0}, second = {63, 18, 0};
    MMMovieSceneOrder base = {0};
    MarcusSceneJournalOwner *owner = NULL, *saved = NULL, *copy = NULL;
    MarcusSceneJournal *draft;
    const MarcusSceneJournal *view;
    int ok = 0;

    CHECK(mm_movie_scene_order_init(&base, NULL) && mm_movie_scene_order_append(&base, &original));
    owner = marcus_scene_owner_create(NULL);
    draft = marcus_scene_owner_draft(owner);
    CHECK(draft && marcus_scene_order_append(&draft->order, &draft->definitions, &base, &first) == 1);
    marcus_scene_owner_retain(owner);
    saved = owner;
    CHECK(!marcus_scene_owner_draft(saved));
    copy = marcus_scene_owner_create(marcus_scene_owner_read(saved));
    draft = marcus_scene_owner_draft(copy);
    CHECK(draft && marcus_scene_order_append(&draft->order, &draft->definitions, &base, &second) == 1);
    marcus_scene_owner_release(owner);
    owner = NULL;

    view = marcus_scene_owner_read(saved);
    CHECK(view->order.ready && view->order.count == 2 && view->definitions.count == 1);
    CHECK(mm_movie_scene_order_data(&view->order)[1].scene.number == 40 &&
          mm_movie_scene_definitions_find(&view->definitions, 40));
    view = marcus_scene_owner_read(copy);
    CHECK(view->order.ready && view->order.count == 3 && view->definitions.count == 2 && base.count == 1);
    CHECK(mm_movie_scene_order_data(&view->order)[2].scene.number == 63 &&
          mm_movie_scene_definitions_find(&view->definitions, 63));
    ok = 1;
failed:
    marcus_scene_owner_release(owner);
    marcus_scene_owner_release(saved);
    marcus_scene_owner_release(copy);
    mm_movie_scene_order_dispose(&base);
    return ok;
}

static void count_edit_file_release(void *payload)
{
    int *released = payload;
    ++*released;
}

static int check_membership_owner(MarcusPlayer *player)
{
    int released = 0, ok = 0;
    MarcusFileLease *file = marcus_file_lease_create(&released, count_edit_file_release);
    void *preview = NULL;
    MarcusMembershipJournalOwner *live = marcus_membership_owner_create(NULL), *copy = NULL;
    MMPreviewLiveProp actor = {0};
    MMMovieActorMembershipJournal *draft;
    const MMMovieActorMembershipJournal *view;
    const MMMovieActorMembership *inserted, *pasted;

    CHECK(file && live);
    actor.scene = 40;
    actor.number = 73;
    draft = marcus_membership_owner_draft(live);
    CHECK(draft && mm_movie_membership_journal_add_source(draft, &actor, "Inserted", file));
    actor.number = 74;
    CHECK(mm_movie_membership_journal_add_paste(draft, &actor, "Pasted", 0, file));
    preview = marcus_file_lease_pin(file);
    marcus_file_lease_release(file);
    file = NULL;

    copy = marcus_membership_owner_create(marcus_membership_owner_read(live));
    CHECK(copy && !released);
    marcus_membership_owner_release(live);
    live = NULL;
    view = marcus_membership_owner_read(copy);
    inserted = mm_movie_membership_journal_find(view, 40, 73);
    pasted = mm_movie_membership_journal_find(view, 40, 74);
    CHECK(!released && view->additions == 2 && inserted && pasted &&
          inserted->kind == MM_MOVIE_ACTOR_SOURCE && pasted->kind == MM_MOVIE_ACTOR_PASTED);
    CHECK(marcus_file_lease_payload(inserted->draft.source.file) == &released &&
          marcus_file_lease_payload(pasted->draft.source.file) == &released);
    marcus_membership_owner_release(copy);
    copy = NULL;
    CHECK(!released && marcus_file_lease_payload(preview) == &released);
    marcus_file_lease_release(preview);
    preview = NULL;
    CHECK(released == 1);
    ok = 1;
failed:
    marcus_membership_owner_release(live);
    marcus_membership_owner_release(copy);
    marcus_file_lease_release(preview);
    marcus_file_lease_release(file);
    return ok;
}

static int check_track_owner(MarcusPlayer *player)
{
    int previous_released = 0, edited_released = 0, ok = 0;
    MarcusFileLease *previous = marcus_file_lease_create(&previous_released, count_edit_file_release);
    MarcusFileLease *edited = marcus_file_lease_create(&edited_released, count_edit_file_release);
    MarcusTrackJournalOwner *live = marcus_track_owner_create(NULL), *copy = NULL, *undo = NULL;
    MMMovieActorTrackEdit track = {40, 73, 41, NULL, 1, 9};
    const MMMovieActorTrackEdit *saved;
    void *preview = NULL;

    CHECK(previous && edited && live);
    track.file = previous;
    CHECK(mm_movie_track_journal_set(marcus_track_owner_draft(live), &track));
    marcus_file_lease_release(previous);
    previous = NULL;
    copy = marcus_track_owner_create(marcus_track_owner_read(live));
    CHECK(copy);
    marcus_track_owner_retain(live);
    undo = live;
    CHECK(!marcus_track_owner_draft(live));
    marcus_track_owner_release(live);
    live = NULL;

    track.file = edited;
    track.source = 42;
    track.last = 11;
    CHECK(mm_movie_track_journal_set(marcus_track_owner_draft(copy), &track));
    marcus_file_lease_release(edited);
    edited = NULL;
    saved = mm_movie_track_journal_find(marcus_track_owner_read(undo), 40, 73);
    CHECK(saved && saved->source == 41 && saved->last == 9 &&
          marcus_file_lease_payload(saved->file) == &previous_released && !previous_released);
    marcus_track_owner_release(undo);
    undo = NULL;
    CHECK(previous_released == 1 && !edited_released);

    saved = mm_movie_track_journal_find(marcus_track_owner_read(copy), 40, 73);
    CHECK(saved && saved->source == 42 && saved->last == 11);
    preview = marcus_file_lease_pin(saved->file);
    marcus_track_owner_release(copy);
    copy = NULL;
    CHECK(!edited_released && marcus_file_lease_payload(preview) == &edited_released);
    marcus_file_lease_release(preview);
    preview = NULL;
    CHECK(edited_released == 1);
    ok = 1;
failed:
    marcus_track_owner_release(live);
    marcus_track_owner_release(copy);
    marcus_track_owner_release(undo);
    marcus_file_lease_release(previous);
    marcus_file_lease_release(edited);
    marcus_file_lease_release(preview);
    return ok;
}

static int check_text_snapshot_lease(MarcusPlayer *player)
{
    int previous_released = 0, edited_released = 0, ok = 0;
    MarcusFileLease *previous = marcus_file_lease_create(&previous_released, count_edit_file_release);
    MarcusFileLease *edited = marcus_file_lease_create(&edited_released, count_edit_file_release);
    MarcusTextJournalOwner *live = marcus_text_owner_create(NULL), *copy = NULL;
    MarcusMovieState movie = {0};
    MMPreviewSession session = {0};
    MarcusSnapshotSource source = {0};
    MarcusSnapshotRecord *snapshot = NULL;
    MMMovieActorTextEdit text = {0};
    const MMMovieActorTextEdit *row;
    void *preview = NULL;

    CHECK(previous && edited && live);
    text.scene = 40;
    text.actor = 73;
    text.source = 41;
    text.file = previous;
    CHECK(mm_text_author_prepare_name("Pasted", &text.name) == MM_TEXT_NAME_OK &&
          mm_movie_text_journal_set(marcus_text_owner_draft(live), &text));
    marcus_file_lease_release(previous);
    previous = NULL;
    source.texts = live;
    session.playback.selected = -1;
    snapshot = marcus_snapshot_capture(&movie, &session, NULL, &source);
    CHECK(snapshot && !marcus_text_owner_draft(live));
    copy = marcus_text_owner_create(marcus_text_owner_read(live));
    CHECK(copy);
    marcus_text_owner_release(live);
    live = NULL;

    text.source = 42;
    text.file = edited;
    text.custom_material = 1;
    CHECK(mm_text_author_prepare_name("Restyled", &text.name) == MM_TEXT_NAME_OK &&
          mm_movie_text_journal_set(marcus_text_owner_draft(copy), &text));
    marcus_file_lease_release(edited);
    edited = NULL;
    row = mm_movie_text_journal_find(marcus_text_owner_read(snapshot->source.texts), 40, 73);
    CHECK(row && row->source == 41 && !strcmp(row->name.utf8, "Pasted") &&
          marcus_file_lease_payload(row->file) == &previous_released && !previous_released);
    marcus_snapshot_release(snapshot);
    snapshot = NULL;
    CHECK(previous_released == 1 && !edited_released);

    row = mm_movie_text_journal_find(marcus_text_owner_read(copy), 40, 73);
    CHECK(row && row->source == 42 && row->custom_material && !strcmp(row->name.utf8, "Restyled"));
    preview = marcus_file_lease_pin(row->file);
    marcus_text_owner_release(copy);
    copy = NULL;
    CHECK(!edited_released && marcus_file_lease_payload(preview) == &edited_released);
    marcus_file_lease_release(preview);
    preview = NULL;
    CHECK(edited_released == 1);
    ok = 1;
failed:
    marcus_snapshot_release(snapshot);
    marcus_text_owner_release(live);
    marcus_text_owner_release(copy);
    marcus_file_lease_release(previous);
    marcus_file_lease_release(edited);
    marcus_file_lease_release(preview);
    return ok;
}

static int check_scene_archive_snapshot_leases(MarcusPlayer *player)
{
    int sound_released = 0, caption_released = 0, ok = 0;
    MarcusFileLease *sound_file = marcus_file_lease_create(&sound_released, count_edit_file_release);
    MarcusFileLease *caption_file = marcus_file_lease_create(&caption_released, count_edit_file_release);
    MarcusSceneArchiveOwner *sounds = marcus_scene_archive_owner_create(NULL);
    MarcusSceneArchiveOwner *captions = marcus_scene_archive_owner_create(NULL), *copy = NULL;
    MarcusMovieState movie = {0};
    MMPreviewSession session = {0};
    MarcusSnapshotSource source = {0};
    MarcusSnapshotRecord *snapshot = NULL;
    MMMovieSceneArchiveEdit sound = {40, 17, 41, NULL};
    MMMovieSceneArchiveEdit caption = {40, 23, 42, NULL};
    const MMMovieSceneArchiveEdit *saved_sound, *saved_caption;
    void *preview = NULL;

    CHECK(sound_file && caption_file && sounds && captions);
    sound.file = sound_file;
    caption.file = caption_file;
    CHECK(mm_movie_scene_archive_journal_set(marcus_scene_archive_owner_draft(sounds), &sound));
    CHECK(mm_movie_scene_archive_journal_set(marcus_scene_archive_owner_draft(captions), &caption));
    marcus_file_lease_release(sound_file);
    marcus_file_lease_release(caption_file);
    sound_file = caption_file = NULL;
    source.sounds = sounds;
    source.captions = captions;
    session.playback.selected = -1;
    snapshot = marcus_snapshot_capture(&movie, &session, NULL, &source);
    CHECK(snapshot && !marcus_scene_archive_owner_draft(sounds) && !marcus_scene_archive_owner_draft(captions));
    copy = marcus_scene_archive_owner_create(marcus_scene_archive_owner_read(sounds));
    CHECK(copy);
    marcus_scene_archive_owner_release(sounds);
    marcus_scene_archive_owner_release(captions);
    sounds = captions = NULL;
    saved_sound = mm_movie_scene_archive_journal_find(marcus_scene_archive_owner_read(snapshot->source.sounds), 40);
    saved_caption = mm_movie_scene_archive_journal_find(marcus_scene_archive_owner_read(snapshot->source.captions), 40);
    CHECK(saved_sound && saved_sound->chunk == 17 && saved_sound->source == 41 &&
          marcus_file_lease_payload(saved_sound->file) == &sound_released && !sound_released);
    CHECK(saved_caption && saved_caption->chunk == 23 && saved_caption->source == 42 &&
          marcus_file_lease_payload(saved_caption->file) == &caption_released && !caption_released);
    preview = marcus_file_lease_pin(saved_caption->file);
    marcus_snapshot_release(snapshot);
    snapshot = NULL;
    CHECK(!sound_released && !caption_released);
    marcus_scene_archive_owner_release(copy);
    copy = NULL;
    CHECK(sound_released == 1 && !caption_released && marcus_file_lease_payload(preview) == &caption_released);
    marcus_file_lease_release(preview);
    preview = NULL;
    CHECK(caption_released == 1);
    ok = 1;
failed:
    marcus_snapshot_release(snapshot);
    marcus_scene_archive_owner_release(sounds);
    marcus_scene_archive_owner_release(captions);
    marcus_scene_archive_owner_release(copy);
    marcus_file_lease_release(sound_file);
    marcus_file_lease_release(caption_file);
    marcus_file_lease_release(preview);
    return ok;
}

static int SDLCALL release_storyboard_worker(void *owner)
{
    marcus_storyboard_owner_release(owner);
    return 0;
}

static int check_storyboard_snapshot_lease(MarcusPlayer *player)
{
    static const unsigned char paint[MARCUS_BOARD_PIXELS] = {4};
    int released = 0, ok = 0;
    MarcusFileLease *file = marcus_file_lease_create(&released, count_edit_file_release);
    MarcusStoryboardOwner *live = marcus_storyboard_owner_create(NULL), *copy = NULL;
    MarcusMovieState movie = {0};
    MMPreviewSession session = {0};
    MarcusSnapshotSource source = {0};
    MarcusSnapshotRecord *snapshot = NULL;
    MarcusBoardWire board = {0};
    const MarcusStoredBoard *saved, *shared;
    SDL_Thread *worker;
    void *preview = NULL;

    CHECK(file && live);
    board.values.angle_count = 1;
    board.values.colour_count = MARCUS_BOARD_SWATCH_COUNT;
    memcpy(board.values.colours, marcus_board_swatches, sizeof(marcus_board_swatches));
    board.values.angles[0].fov = 45;
    board.values.angles[0].near_clip = 1;
    board.values.angles[0].far_clip = 100;
    board.pixels[0] = paint;
    CHECK(marcus_board_store_set(marcus_storyboard_owner_draft(live), 40, 41, 17, file, &board));
    marcus_file_lease_release(file);
    file = NULL;

    source.boards = live;
    session.playback.selected = -1;
    snapshot = marcus_snapshot_capture(&movie, &session, NULL, &source);
    CHECK(snapshot && !marcus_storyboard_owner_draft(live));
    copy = marcus_storyboard_owner_create(marcus_storyboard_owner_read(live));
    CHECK(copy);
    marcus_storyboard_owner_release(live);
    live = NULL;
    saved = marcus_board_store_find(marcus_storyboard_owner_read(snapshot->source.boards), 40);
    shared = marcus_board_store_find(marcus_storyboard_owner_read(copy), 40);
    CHECK(saved && shared && saved->source == 41 && saved->background == 17 &&
          marcus_stored_board_view(saved) == marcus_stored_board_view(shared) &&
          marcus_stored_board_view(saved)->pixels[0][0] == 4 && !released);
    preview = marcus_file_lease_pin(marcus_stored_board_file(saved));
    worker = SDL_CreateThread(release_storyboard_worker, "release-board-test", copy);
    CHECK(worker);
    copy = NULL;
    marcus_snapshot_release(snapshot);
    snapshot = NULL;
    SDL_WaitThread(worker, NULL);
    CHECK(!released && marcus_file_lease_payload(preview) == &released);
    marcus_file_lease_release(preview);
    preview = NULL;
    CHECK(released == 1);
    ok = 1;
failed:
    marcus_snapshot_release(snapshot);
    marcus_storyboard_owner_release(live);
    marcus_storyboard_owner_release(copy);
    marcus_file_lease_release(file);
    marcus_file_lease_release(preview);
    return ok;
}

static int check_scene_range_draft(MarcusPlayer *player)
{
    static const MarcusScene live_rows[] = {{"First", 7, 1, 3, 0}, {"Second", 40, 4, 10, 0}};
    static const MMMovieSceneSlot slots[] = {{{7, 1, 3, 0}, 0}, {{40, 4, 10, 0}, 1}};
    static const MMMovieTimingScene timing[] = {
        {{7, 1, 3}, 0, 0, 0, 0, NULL, NULL, NULL}, {{40, 4, 10}, 0, 0, 0, 0, NULL, NULL, NULL}};
    static const MMMovieSceneRange prior = {40, 4, 10};
    static const MMMovieRangeEdit edit = {3, 10, 3}, invalid = {11, 10, 11};
    MMPreviewSession session = {0};
    const MMPreviewSessionServices services = {0};
    MMMovieSceneOrder order = {0};
    MMMovieRangeJournal ranges = {0}, staged_ranges = {0};
    MarcusSceneRows rows = {0}, staged_rows = {0};
    MarcusSceneRangeDraft draft = {0};
    LiveDocumentProbe probe = {0};
    MMStorageAllocator allocator = {NULL, live_resize, live_dispose};
    MarcusMovieState movie = {0};
    MarcusSoundSheet old_sheet = {0}, new_sheet = {0};
    MMPreviewObjectRows old_objects = {0}, new_objects = {0};
    MarcusAnimationCache animations = {0};
    MMMovieSnapshotStack undo = {0};
    RangePublicationProbe publication_probe = {0}, next_record = {0};
    MarcusSnapshotRecord *next_snapshot;
    MarcusSnapshotSource source = {0};
    MarcusSceneRangeView live = {0}, replacement = {0};
    MarcusSceneRangePublication publication = {0};
    const struct MMPreviewFrameTimeline *timeline;
    const char *animation_message;
    const void *object_rows;
    unsigned i;
    const MMMovieSceneRange *range;
    const MarcusScene *staged;
    MMMovieTimingRange scheduled;
    int ok = 0;

    draft.ranges = &staged_ranges;
    draft.scenes = &staged_rows;
    allocator.context = &probe;
    CHECK(mm_preview_session_init(&session, NULL));
    CHECK(mm_movie_scene_order_init(&order, NULL) && mm_movie_scene_order_append(&order, slots) &&
          mm_movie_scene_order_append(&order, slots + 1));
    CHECK(mm_movie_range_journal_init(&ranges, NULL) && mm_movie_range_journal_set(&ranges, &prior) &&
          mm_movie_range_journal_init(&staged_ranges, NULL));
    CHECK(marcus_scene_rows_init(&rows, NULL) && marcus_scene_rows_resize(&rows, 2) &&
          marcus_scene_rows_init(&staged_rows, &allocator));
    memcpy(rows.storage.buffers[0].data, live_rows, sizeof(live_rows));
    session.playback.schedule = mm_movie_sound_schedule_create(.125);
    CHECK(session.playback.schedule && mm_movie_sound_schedule_append(session.playback.schedule, timing) &&
          mm_movie_sound_schedule_append(session.playback.schedule, timing + 1));

    CHECK(marcus_scene_range_stage(&session, &order, &ranges, &rows, &edit, &draft) == MM_SOUND_REFRAME_MISMATCH);
    session.playback.selected = 1;
    CHECK(marcus_scene_range_stage(&session, &order, &ranges, &rows, &invalid, &draft) == MM_SOUND_REFRAME_MISMATCH);
    CHECK(!draft.schedule && !staged_rows.count);
    probe.reject_allocations = 1;
    CHECK(marcus_scene_range_stage(&session, &order, &ranges, &rows, &edit, &draft) == MM_SOUND_REFRAME_MEMORY);
    CHECK(!draft.schedule && !staged_rows.count && mm_movie_range_journal_find(&ranges, 40)->first == 4);

    probe.reject_allocations = 0;
    CHECK(marcus_scene_range_stage(&session, &order, &ranges, &rows, &edit, &draft) == MM_SOUND_REFRAME_OK);
    range = mm_movie_range_journal_find(&staged_ranges, 40);
    CHECK(staged_ranges.count == 1 && range && range->first == 3 && range->last == 10);
    staged = (const MarcusScene *)staged_rows.storage.buffers[0].data;
    CHECK(staged_rows.count == 2 && !memcmp(staged, live_rows, sizeof(*staged)));
    CHECK(staged[1].chunk == 40 && staged[1].first_frame == 3 && staged[1].last_frame == 10 &&
          !strcmp(staged[1].name, "Second"));
    CHECK(!memcmp(rows.storage.buffers[0].data, live_rows, sizeof(live_rows)) &&
          mm_movie_range_journal_find(&ranges, 40)->first == 4);
    CHECK(mm_movie_sound_schedule_size(draft.schedule) == 2 &&
          mm_movie_sound_schedule_range(draft.schedule, 1, &scheduled) && scheduled.chunk == 40 &&
          scheduled.first == 3 && scheduled.last == 10);
    CHECK(mm_movie_sound_schedule_range(session.playback.schedule, 1, &scheduled) && scheduled.first == 4);

    CHECK(mm_preview_object_rows_init(&old_objects, NULL) && mm_preview_object_rows_init(&new_objects, NULL));
    CHECK(mm_storage_ensure(&old_objects.storage, sizeof(MMPreviewActorInfo), 0, 0) == MM_STORAGE_OK &&
          mm_storage_ensure(&new_objects.storage, 2 * sizeof(MMPreviewActorInfo), 0, 0) == MM_STORAGE_OK);
    object_rows = new_objects.storage.buffers[0].data;
    old_objects.count = 1;
    new_objects.count = 2;
    old_sheet.model.cues = calloc(1, sizeof(*old_sheet.model.cues));
    new_sheet.model.cues = calloc(1, sizeof(*new_sheet.model.cues));
    CHECK(old_sheet.model.cues && new_sheet.model.cues);
    old_sheet.model.cue_count = new_sheet.model.cue_count = 1;
    old_sheet.model.cues->frame = 4;
    new_sheet.model.cues->frame = 3;
    marcus_animation_cache_init(&animations);
    CHECK(marcus_animation_cache_get(&animations, 1, NULL, range_cached_animation, &timeline, &animation_message) == 0 &&
          animations.count == 1);
    movie.document = 3;
    session.playback.presentation.frames.presented_scene = 1;
    publication_probe.movie = &movie;
    publication_probe.session = &session;
    publication_probe.current = &ranges;
    publication_probe.replacement = &staged_ranges;
    for (i = 0; i < MM_MOVIE_SNAPSHOT_LIMIT; ++i)
    {
        MarcusSnapshotRecord *record;
        source.file = marcus_file_lease_create(&publication_probe, release_range_probe);
        CHECK(source.file);
        record = marcus_snapshot_capture(&movie, &session, NULL, &source);
        marcus_file_lease_release(source.file);
        source.file = NULL;
        CHECK(record);
        marcus_snapshot_commit(&undo, &movie, record);
    }
    movie.modified = 0;
    live.scenes = &rows;
    live.sound_sheet = &old_sheet;
    live.objects = &old_objects;
    replacement.scenes = &staged_rows;
    replacement.sound_sheet = &new_sheet;
    replacement.objects = &new_objects;
    publication.context = &publication_probe;
    publication.publish_ranges = install_range_probe;
    publication.movie = &movie;
    publication.session = &session;
    publication.animations = &animations;
    publication.undo = &undo;
    source.file = marcus_file_lease_create(&next_record, release_range_probe);
    CHECK(source.file);
    next_snapshot = marcus_snapshot_capture(&movie, &session, NULL, &source);
    marcus_file_lease_release(source.file);
    source.file = NULL;
    CHECK(next_snapshot);
    publication.undo_record = next_snapshot;
    marcus_scene_range_publish(&live, &replacement, draft.schedule, &publication);
    draft.schedule = NULL;

    CHECK(publication_probe.installed_before_invalidation && publication_probe.released_after_invalidation);
    CHECK(movie.document == 4 && movie.modified && !animations.count && undo.first == 1 &&
          undo.entries[0] == next_snapshot && undo.count == MM_MOVIE_SNAPSHOT_LIMIT);
    CHECK(rows.storage.buffers[0].data == (const void *)staged &&
          !memcmp(staged_rows.storage.buffers[0].data, live_rows, sizeof(live_rows)));
    CHECK(mm_movie_sound_schedule_range(session.playback.schedule, 1, &scheduled) && scheduled.first == 3);
    CHECK(old_sheet.model.cues->frame == 3 && new_sheet.model.cues->frame == 4 &&
          old_objects.count == 2 && new_objects.count == 1 && old_objects.storage.buffers[0].data == object_rows);
    ok = 1;
failed:
    marcus_snapshot_clear(&undo);
    marcus_animation_cache_dispose(&animations);
    marcus_sound_sheet_clear(&old_sheet);
    marcus_sound_sheet_clear(&new_sheet);
    mm_preview_object_rows_dispose(&old_objects);
    mm_preview_object_rows_dispose(&new_objects);
    mm_movie_sound_schedule_destroy(draft.schedule);
    marcus_scene_rows_dispose(&staged_rows);
    marcus_scene_rows_dispose(&rows);
    mm_movie_range_journal_dispose(&staged_ranges);
    mm_movie_range_journal_dispose(&ranges);
    mm_movie_scene_order_dispose(&order);
    mm_preview_session_dispose(&session, &services);
    return ok;
}

typedef struct RangePlaybackProbe
{
    const MMPreviewSession *session;
    const MMPreviewObjectRows *objects;
    const MarcusAnimationCache *animations;
    const MarcusSoundSheet *sheet;
    unsigned clears, stops, expected_animations;
    int captured_on_clear, dismissed_on_stop;
} RangePlaybackProbe;

static void range_clear_audio(void *p)
{
    RangePlaybackProbe *probe = p;
    ++probe->clears;
    probe->captured_on_clear = probe->objects->count == 1 && mm_preview_object_rows_data(probe->objects)->actor == 73;
}

static void range_stop_audio(void *p)
{
    RangePlaybackProbe *probe = p;
    ++probe->stops;
    probe->dismissed_on_stop = !probe->session->live.status.ready && probe->session->playback.selected == -1 &&
        !probe->objects->count && probe->animations->count == probe->expected_animations && !probe->sheet->model.cue_count;
}

static int check_scene_range_playback(MarcusPlayer *player)
{
    static const MMMovieSceneSlot original = {{17, 1, 5, 0}, 0};
    static const MMMovieTimingScene cached = {{17, 1, 5}, 0, 0, 0, 0, NULL, NULL, NULL};
    static const MMMovieSceneRange restored = {17, 2, 5};
    MMPreviewSession session = {0};
    MMPreviewSessionServices disposal = {0};
    MMPreviewLiveServices release = {0};
    MMPreviewObjectRows objects = {0};
    MMPreviewActor actor = {0};
    MarcusAnimationCache animations = {0};
    MarcusSoundSheet sheet = {0};
    MMMovieSceneOrder order = {0};
    MMMovieSceneOrder edited = {0};
    MMMovieRangeJournal ranges = {0};
    MMMovieTimingRange timing;
    MarcusSnapshotEffectState live = {0};
    MarcusSnapshotEffectServices effects = {0};
    RangePlaybackProbe probe = {0};
    LiveDocumentProbe storage = {0};
    MMStorageAllocator allocator = {NULL, live_resize, live_dispose};
    const struct MMPreviewFrameTimeline *timeline;
    const char *message;
    int ok = 0;

    release.actor_release = disposal.actor_release = live_actor_release;
    allocator.context = &storage;
    CHECK(mm_preview_session_init(&session, NULL) && mm_preview_object_rows_init(&objects, &allocator));
    session.live.status.ready = 1;
    session.live.status.asset_number = 17;
    actor.header.actor_id = 73;
    CHECK(mm_preview_live_adopt(&session.live, &actor) == MM_PREVIEW_LIVE_OK);
    session.playback.selected = 0;
    session.playback.presentation.cursor.finished = 1;
    session.playback.presentation.frames.presented_scene = 0;
    session.playback.audio.context = &probe;
    session.playback.audio.clear = range_clear_audio;
    session.playback.audio.stop = range_stop_audio;
    probe.session = &session;
    probe.objects = &objects;
    probe.animations = &animations;
    probe.sheet = &sheet;
    live.session = &session;
    live.base_order = &order;
    live.edited_order = &edited;
    live.ranges = &ranges;
    live.objects = &objects;
    live.sound_sheet = &sheet;
    live.animations = &animations;

    CHECK(mm_preview_object_rows_capture(&objects, &session.live) == MM_STORAGE_ARGUMENT);
    session.live.actor_view = live_actor_view;
    storage.reject_allocations = 1;
    CHECK(mm_preview_object_rows_capture(&objects, &session.live) == MM_STORAGE_MEMORY);
    CHECK(!probe.clears && !probe.stops && !objects.count && session.playback.presentation.frames.presented_scene == 0);
    storage.reject_allocations = 0;
    CHECK(mm_preview_object_rows_capture(&objects, &session.live) == MM_STORAGE_OK);
    mm_preview_session_seek_playback(&session);
    CHECK(probe.clears == 1 && !probe.stops && probe.captured_on_clear &&
          session.playback.presentation.frames.presented_scene == -1 && session.playback.presentation.cursor.finished);

    mm_preview_live_clear(&session.live, &release);
    session.live.status.ready = 1;
    session.playback.presentation.frames.presented_scene = 0;
    sheet.model.cues = calloc(1, sizeof(*sheet.model.cues));
    CHECK(sheet.model.cues);
    sheet.model.cue_count = 1;
    marcus_animation_cache_init(&animations);
    CHECK(marcus_animation_cache_get(&animations, 1, NULL, range_cached_animation, &timeline, &message) == 0 &&
          animations.count == 1);
    marcus_live_document_dismiss_scene(&session, &objects, &sheet, &animations);
    CHECK(probe.clears == 1 && probe.stops == 1 && probe.dismissed_on_stop && !sheet.model.cues &&
          session.playback.presentation.frames.presented_scene == -1 && !session.playback.presentation.cursor.finished);

    session.live.status.ready = 1;
    session.playback.selected = 0;
    session.playback.presentation.frames.presented_scene = 0;
    objects.count = 1;
    sheet.model.cues = calloc(1, sizeof(*sheet.model.cues));
    CHECK(sheet.model.cues);
    sheet.model.cue_count = 1;
    CHECK(marcus_animation_cache_get(&animations, 1, NULL, range_cached_animation, &timeline, &message) == 0 &&
          animations.count == 1);
    probe.expected_animations = 1;
    CHECK(marcus_snapshot_effect(MM_MOVIE_SNAPSHOT_CLEAR_SCENE, &live, NULL, &effects) == MARCUS_SNAPSHOT_EFFECT_OK);
    CHECK(probe.clears == 1 && probe.stops == 2 && probe.dismissed_on_stop && !sheet.model.cues &&
          animations.count == 1 && session.playback.presentation.frames.presented_scene == -1);

    CHECK(mm_movie_scene_order_init(&order, NULL) && mm_movie_scene_order_append(&order, &original) &&
          mm_movie_range_journal_init(&ranges, NULL) && mm_movie_range_journal_set(&ranges, &restored));
    session.playback.schedule = mm_movie_sound_schedule_create(.125);
    CHECK(session.playback.schedule && mm_movie_sound_schedule_append(session.playback.schedule, &cached));
    CHECK(marcus_snapshot_effect(MM_MOVIE_SNAPSHOT_TIMING, &live, NULL, &effects) == MARCUS_SNAPSHOT_EFFECT_OK);
    CHECK(mm_movie_sound_schedule_range(session.playback.schedule, 0, &timing) && timing.chunk == 17 &&
          timing.first == 2 && timing.last == 5 && !animations.count && probe.stops == 2);
    ok = 1;
failed:
    memset(&session.playback.audio, 0, sizeof(session.playback.audio));
    mm_preview_session_dispose(&session, &disposal);
    mm_movie_range_journal_dispose(&ranges);
    mm_movie_scene_order_dispose(&order);
    mm_preview_object_rows_dispose(&objects);
    marcus_animation_cache_dispose(&animations);
    marcus_sound_sheet_clear(&sheet);
    return ok;
}

typedef struct SnapshotViewProbe
{
    MMMovieSceneRange range;
    const MMMovieCameraJournal *cameras;
    MMU32 scene, actor;
    int restores, replays, restore_ok, replay_ok, whole_scene, replace;
    MMI32 admitted_scene, frame;
    int keep_framing, seeks, seek_ok;
} SnapshotViewProbe;

static int snapshot_restore_scene(void *p, const MMMovieSceneRange *range, const MMMovieCameraJournal *cameras)
{
    SnapshotViewProbe *probe = p;
    ++probe->restores;
    probe->range = *range;
    probe->cameras = cameras;
    return probe->restore_ok;
}

static int snapshot_actor(void *p, MMU32 scene, const MMU32 *actor, int replace)
{
    SnapshotViewProbe *probe = p;
    ++probe->replays;
    probe->scene = scene;
    probe->actor = actor ? *actor : 0;
    probe->whole_scene = actor == NULL;
    probe->replace = replace;
    return probe->replay_ok;
}

static int snapshot_select(void *p, MMI32 scene, int keep_framing)
{
    SnapshotViewProbe *probe = p;
    probe->admitted_scene = scene;
    probe->keep_framing = keep_framing;
    return 1;
}

static int snapshot_seek(void *p, MMI32 frame)
{
    SnapshotViewProbe *probe = p;
    probe->frame = frame;
    ++probe->seeks;
    return probe->seek_ok;
}

static int check_snapshot_view(MarcusPlayer *player)
{
    static const MarcusScene rows[] = {{"One", 17, 1, 3, 0}, {"Two", 40, -2, 10, 0}};
    MMPreviewSession session = {0};
    MarcusSceneRows scenes = {0};
    SnapshotViewProbe probe = {0};
    MarcusSnapshotViewServices services = {NULL, snapshot_restore_scene, snapshot_actor};
    MarcusSnapshotEffectState live = {0};
    MarcusSnapshotEffectServices effects = {0};
    MarcusSnapshotRecord target = {0};
    MarcusSnapshotActorEdit edit = {73, MARCUS_SNAPSHOT_ACTOR_APPEARANCE, 40, 1};
    int ok = 0;

    services.context = &probe;
    effects.context = &probe;
    effects.view = services;
    effects.select = snapshot_select;
    effects.seek = snapshot_seek;
    live.session = &session;
    live.scenes = &scenes;
    target.position.scene = 1;
    target.position.frame = -2;
    target.source.cameras = marcus_camera_owner_create(NULL);
    CHECK(target.source.cameras);
    CHECK(marcus_scene_rows_init(&scenes, NULL) && marcus_scene_rows_resize(&scenes, 2));
    memcpy(scenes.storage.buffers[0].data, rows, sizeof(rows));
    CHECK(marcus_snapshot_effect(MM_MOVIE_SNAPSHOT_SELECT, &live, &target, &effects) == MARCUS_SNAPSHOT_EFFECT_OK);
    CHECK(probe.admitted_scene == 1 && probe.keep_framing && !probe.seeks);
    CHECK(marcus_snapshot_effect(MM_MOVIE_SNAPSHOT_SELECT_RESET_FRAMING, &live, &target, &effects) == MARCUS_SNAPSHOT_EFFECT_OK);
    CHECK(probe.admitted_scene == 1 && !probe.keep_framing && !probe.seeks);
    CHECK(marcus_snapshot_effect(MM_MOVIE_SNAPSHOT_SEEK, &live, &target, &effects) == MARCUS_SNAPSHOT_EFFECT_FAILED);
    CHECK(probe.frame == -2 && probe.seeks == 1);
    probe.seek_ok = 1;
    CHECK(marcus_snapshot_effect(MM_MOVIE_SNAPSHOT_SEEK, &live, &target, &effects) == MARCUS_SNAPSHOT_EFFECT_OK);
    CHECK(probe.frame == -2 && probe.seeks == 2);

    CHECK(marcus_snapshot_effect(MM_MOVIE_SNAPSHOT_APPLY_VIEW, &live, &target, &effects) == MARCUS_SNAPSHOT_EFFECT_FAILED);
    CHECK(probe.restores == 1 && !probe.replays &&
          probe.range.scene == 40 && probe.range.first == -2 && probe.range.last == 10);
    CHECK(probe.cameras == marcus_camera_owner_read(target.source.cameras));
    probe.restore_ok = 1;
    CHECK(marcus_snapshot_effect(MM_MOVIE_SNAPSHOT_APPLY_VIEW, &live, &target, &effects) == MARCUS_SNAPSHOT_EFFECT_OK);
    CHECK(probe.restores == 2 && !probe.replays);

    target.has_actor_edit = 1;
    target.actor_edit = edit;
    CHECK(marcus_snapshot_effect(MM_MOVIE_SNAPSHOT_APPLY_VIEW, &live, &target, &effects) == MARCUS_SNAPSHOT_EFFECT_OK);
    CHECK(!probe.replays);
    session.playback.selected = 1;
    CHECK(marcus_snapshot_effect(MM_MOVIE_SNAPSHOT_APPLY_VIEW, &live, &target, &effects) == MARCUS_SNAPSHOT_EFFECT_FAILED);
    CHECK(probe.replays == 1 && probe.scene == 40 && probe.actor == 73 && !probe.whole_scene && probe.replace);
    probe.replay_ok = 1;
    edit.kind = MARCUS_SNAPSHOT_ACTOR_MEMBERSHIP;
    target.actor_edit = edit;
    CHECK(marcus_snapshot_effect(MM_MOVIE_SNAPSHOT_APPLY_VIEW, &live, &target, &effects) == MARCUS_SNAPSHOT_EFFECT_OK);
    CHECK(marcus_snapshot_replay_actor(&scenes, 1, &edit, &services) && probe.replays == 1);
    CHECK(marcus_snapshot_replay_actor(&scenes, 1, NULL, &services) && probe.replays == 1);

    edit.kind = MARCUS_SNAPSHOT_ACTOR_POSE;
    edit.scene_scoped = 0;
    CHECK(marcus_snapshot_replay_actor(&scenes, 0, &edit, &services));
    CHECK(probe.replays == 2 && probe.scene == 17 && probe.actor == 73 && !probe.whole_scene && !probe.replace);
    edit.kind = MARCUS_SNAPSHOT_ACTOR_SCENE_TRACKS;
    target.actor_edit = edit;
    session.playback.selected = 0;
    CHECK(marcus_snapshot_effect(MM_MOVIE_SNAPSHOT_APPLY_VIEW, &live, &target, &effects) == MARCUS_SNAPSHOT_EFFECT_OK);
    CHECK(probe.replays == 3 && probe.scene == 17 && probe.whole_scene && !probe.replace);
    CHECK(probe.restores == 2);
    ok = 1;
failed:
    marcus_camera_owner_release(target.source.cameras);
    marcus_scene_rows_dispose(&scenes);
    return ok;
}

static int check_snapshot_position(MarcusPlayer *player)
{
    MarcusMovieState movie = {0};
    MMPreviewSession session = {0};
    MarcusSceneRows scenes = {0};
    MMGraphicsMovieFrames *frames = &session.playback.presentation.frames;
    MarcusSnapshotPosition position;
    MarcusScene *rows;
    int ok = 0;

    CHECK(marcus_scene_rows_init(&scenes, NULL) && marcus_scene_rows_resize(&scenes, 2));
    rows = (MarcusScene *)scenes.storage.buffers[0].data;
    rows[0].chunk = rows[1].chunk = 19;
    session.playback.selected = -1;
    session.live.status.frame = -3;
    movie.modified = 1;
    position = marcus_snapshot_position(&movie, &session);
    CHECK(position.scene == -1 && position.frame == 0 && position.modified);
    CHECK(!marcus_snapshot_matches_scene(&session, &scenes, -1));

    session.playback.selected = 1;
    session.live.status.asset_number = 19;
    CHECK(!marcus_snapshot_matches_scene(&session, &scenes, 1));
    session.live.status.scene = 1;
    CHECK(marcus_snapshot_matches_scene(&session, &scenes, 1));
    CHECK(!marcus_snapshot_matches_scene(&session, &scenes, 0));
    session.live.status.asset_number = 20;
    CHECK(!marcus_snapshot_matches_scene(&session, &scenes, 1));
    session.playback.selected = 2;
    CHECK(!marcus_snapshot_matches_scene(&session, &scenes, 2));

    session.playback.selected = 1;
    movie.modified = 0;
    position = marcus_snapshot_position(&movie, &session);
    CHECK(position.scene == 1 && position.frame == -3 && !position.modified);
    movie.modified = 1;
    movie.document = 40;
    frames->presented_scene = 1;
    frames->capacity = 128;
    marcus_snapshot_publish(&movie, &session, &position);
    CHECK(movie.document == 41 && !movie.modified && frames->presented_scene == -1 && frames->capacity == 128);
    frames->presented_scene = 0;
    marcus_snapshot_publish(&movie, &session, NULL);
    CHECK(movie.document == 42 && movie.modified && frames->presented_scene == -1 && frames->capacity == 128);
    ok = 1;
failed:
    marcus_scene_rows_dispose(&scenes);
    return ok;
}

typedef struct SnapshotLifetimeProbe
{
    MarcusSnapshotLive live;
    int reject_verify, reject_timing, verified, recovered;
    const void *expected_recovery;
    unsigned effects[MM_MOVIE_SNAPSHOT_SELECT_RESET_FRAMING + 1];
} SnapshotLifetimeProbe;

static void read_snapshot_lifetime(void *p, MarcusSnapshotLive *out)
{
    const SnapshotLifetimeProbe *probe = p;
    *out = probe->live;
}

static void release_snapshot_inputs(const MarcusSnapshotSource *source)
{
    marcus_range_owner_release(source->ranges);
    marcus_pose_owner_release(source->poses);
    marcus_camera_owner_release(source->cameras);
    marcus_scene_owner_release(source->scenes);
    marcus_track_owner_release(source->tracks);
    marcus_file_lease_release(source->file);
}

static int apply_snapshot_lifetime(void *context, MMMovieSnapshotEffect effect, const MarcusSnapshotRecord *snapshot,
                                   int recovering)
{
    SnapshotLifetimeProbe *probe = context;
    ++probe->effects[effect];
    if (effect == MM_MOVIE_SNAPSHOT_VERIFY)
    {
        probe->verified += snapshot->position.modified && snapshot->has_actor_edit && snapshot->actor_edit.number == 73;
        return !probe->reject_verify;
    }
    if (effect == MM_MOVIE_SNAPSHOT_INSTALL)
    {
        const void *file = marcus_file_lease_payload(snapshot->source.file);
        if (recovering && file && file == probe->expected_recovery)
            probe->recovered += !*(const int *)file;
        marcus_range_owner_retain(snapshot->source.ranges);
        marcus_pose_owner_retain(snapshot->source.poses);
        marcus_camera_owner_retain(snapshot->source.cameras);
        marcus_scene_owner_retain(snapshot->source.scenes);
        marcus_file_lease_pin(snapshot->source.file);
        release_snapshot_inputs(&probe->live.source);
        probe->live.source = snapshot->source;
    }
    if (effect == MM_MOVIE_SNAPSHOT_TIMING && !recovering)
        return !probe->reject_timing;
    return 1;
}

static int check_snapshot_lifetime(MarcusPlayer *player)
{
    MarcusMovieState movie = {0};
    MMPreviewSession session = {0};
    MMMovieSnapshotStack history = {0};
    SnapshotLifetimeProbe probe = {0};
    MarcusSnapshotServices services = {NULL, read_snapshot_lifetime, apply_snapshot_lifetime};
    MarcusSnapshotSource source = {0}, staged = {0};
    const MarcusSnapshotActorEdit edit = {73, MARCUS_SNAPSHOT_ACTOR_APPEARANCE, 0, 0};
    const MMMovieSceneRange first = {40, 1, 5}, extended = {40, 1, 8};
    const float first_pose[3] = {1, 2, 3}, moved_pose[3] = {4, 5, 6};
    const MMMovieCameraEdit first_camera = {40, 3, 1}, moved_camera = {40, 3, 2};
    const MMMovieSceneRange *range;
    const MMMovieActorPoseEdit *pose;
    const MMMovieCameraEdit *camera;
    MMU32 cameras;
    float offset[3];
    int saved = 0, replacement = 0;
    MarcusSnapshotRecord *record;
    int ok = 0;

    services.context = &probe;
    probe.live.movie = &movie;
    probe.live.session = &session;
    session.playback.selected = -1;
    probe.reject_verify = 1;
    probe.expected_recovery = &saved;
    source.file = marcus_file_lease_create_path(&saved, count_edit_file_release, "saved.3mm");
    staged.file = marcus_file_lease_create_path(&replacement, count_edit_file_release, "replacement.3mm");
    source.ranges = marcus_range_owner_create(NULL);
    source.poses = marcus_pose_owner_create(NULL);
    staged.ranges = marcus_range_owner_create(NULL);
    staged.poses = marcus_pose_owner_create(NULL);
    source.cameras = marcus_camera_owner_stage(NULL, &first_camera);
    staged.cameras = marcus_camera_owner_stage(marcus_camera_owner_read(source.cameras), &moved_camera);
    CHECK(source.file && staged.file && source.ranges && source.poses && staged.ranges && staged.poses &&
          source.cameras && staged.cameras);
    CHECK(mm_movie_range_journal_set(marcus_range_owner_draft(source.ranges), &first) &&
          mm_movie_range_journal_set(marcus_range_owner_draft(staged.ranges), &extended) &&
          mm_movie_pose_journal_move(marcus_pose_owner_draft(source.poses), 40, 73, first_pose, offset) &&
          mm_movie_pose_journal_move(marcus_pose_owner_draft(staged.poses), 40, 73, moved_pose, offset));
    record = marcus_snapshot_capture(&movie, &session, &edit, &source);
    CHECK(record && !marcus_range_owner_draft(source.ranges) && !marcus_pose_owner_draft(source.poses) &&
          !marcus_camera_owner_draft(source.cameras));
    CHECK(record && !marcus_snapshot_edit(&history, record, &staged, NULL, &services));
    CHECK(!history.count && !saved && !replacement && probe.recovered == 1 && probe.verified == 1 && !movie.document);

    probe.reject_verify = 0;
    record = marcus_snapshot_capture(&movie, &session, &edit, &source);
    CHECK(record && marcus_snapshot_edit(&history, record, &staged, NULL, &services));
    CHECK(history.count == 1 && !saved && probe.verified == 2 && movie.document == 1 && movie.modified);
    release_snapshot_inputs(&source);
    memset(&source, 0, sizeof(source));
    release_snapshot_inputs(&staged);
    memset(&staged, 0, sizeof(staged));

    probe.reject_timing = 1;
    probe.expected_recovery = &replacement;
    CHECK(!marcus_snapshot_undo(&history, &services));
    CHECK(history.count == 1 && !saved && !replacement && probe.recovered == 2 && movie.document == 2 && movie.modified);
    range = mm_movie_range_journal_find(marcus_range_owner_read(probe.live.source.ranges), 40);
    pose = mm_movie_pose_journal_find(marcus_pose_owner_read(probe.live.source.poses), 40, 73);
    CHECK(range && range->last == 8 && pose && pose->offset[0] == 4);
    camera = mm_movie_camera_journal_find(marcus_camera_owner_read(probe.live.source.cameras), 40, &cameras);
    CHECK(cameras == 1 && camera->frame == 3 && camera->camera == 2);
    CHECK(marcus_range_owner_draft(probe.live.source.ranges) && marcus_pose_owner_draft(probe.live.source.poses) &&
          marcus_camera_owner_draft(probe.live.source.cameras));

    probe.reject_timing = 0;
    CHECK(marcus_snapshot_undo(&history, &services));
    CHECK(!history.count && !saved && replacement == 1 && movie.document == 3 && !movie.modified);
    CHECK(marcus_file_lease_payload(probe.live.source.file) == &saved);
    range = mm_movie_range_journal_find(marcus_range_owner_read(probe.live.source.ranges), 40);
    pose = mm_movie_pose_journal_find(marcus_pose_owner_read(probe.live.source.poses), 40, 73);
    CHECK(range && range->last == 5 && pose && pose->offset[0] == 1);
    camera = mm_movie_camera_journal_find(marcus_camera_owner_read(probe.live.source.cameras), 40, &cameras);
    CHECK(cameras == 1 && camera->frame == 3 && camera->camera == 1);
    CHECK(marcus_range_owner_draft(probe.live.source.ranges) && marcus_pose_owner_draft(probe.live.source.poses) &&
          marcus_camera_owner_draft(probe.live.source.cameras));
    release_snapshot_inputs(&probe.live.source);
    memset(&probe.live.source, 0, sizeof(probe.live.source));
    CHECK(saved == 1);
    ok = 1;
failed:
    marcus_snapshot_clear(&history);
    release_snapshot_inputs(&probe.live.source);
    release_snapshot_inputs(&staged);
    release_snapshot_inputs(&source);
    return ok;
}

static void keep_snapshot_file(void *file)
{
    (void)file;
}

static int check_snapshot_identity(MarcusPlayer *player)
{
    char first_file[] = "movies/movie.3mm", same_file[] = "movies//movie.3mm", other_file[] = "movies/./movie.3mm";
    char origin[] = "bundle.vmm", fonts[] = "movie-fonts";
    MarcusMoviePaths paths;
    MarcusMovieState movie = {0};
    MMPreviewSession session = {0};
    MarcusSceneRows scenes = {0};
    MMMovieSnapshotStack history = {0};
    SnapshotLifetimeProbe probe = {0};
    MarcusSnapshotServices services = {NULL, read_snapshot_lifetime, apply_snapshot_lifetime};
    MarcusSnapshotSource saved = {0};
    const MarcusSnapshotActorEdit edit = {73, MARCUS_SNAPSHOT_ACTOR_APPEARANCE, 0, 0};
    MarcusSnapshotRecord *record;
    int ok = 0;

    services.context = &probe;
    probe.live.movie = &movie;
    probe.live.session = &session;
    probe.live.scenes = &scenes;
    CHECK(marcus_scene_rows_init(&scenes, NULL) && marcus_scene_rows_resize(&scenes, 1));
    ((MarcusScene *)scenes.storage.buffers[0].data)->chunk = 17;
    session.playback.selected = 0;
    session.live.status.scene = 1;
    session.live.status.asset_number = 17;

    paths.path = first_file;
    paths.content_origin = origin;
    paths.font_directory = fonts;
    saved.file = marcus_file_lease_create_movie(first_file, keep_snapshot_file, &paths, NULL);
    CHECK(saved.file);
    first_file[0] = origin[0] = fonts[0] = '?';
    CHECK(!strcmp(marcus_file_lease_path(saved.file), "movies/movie.3mm") &&
          !strcmp(marcus_file_lease_movie_paths(saved.file)->content_origin, "bundle.vmm") &&
          !strcmp(marcus_file_lease_movie_paths(saved.file)->font_directory, "movie-fonts"));
    record = marcus_snapshot_capture(&movie, &session, NULL, &saved);
    CHECK(record);
    marcus_snapshot_commit(&history, &movie, record);
    probe.live.source.file = marcus_file_lease_create_path(same_file, keep_snapshot_file, same_file);
    probe.live.source.ranges = marcus_range_owner_create(NULL);
    CHECK(probe.live.source.file && probe.live.source.ranges);
    CHECK(marcus_snapshot_undo(&history, &services));
    CHECK(!probe.effects[MM_MOVIE_SNAPSHOT_OPEN] && !probe.effects[MM_MOVIE_SNAPSHOT_SELECT] &&
          !probe.effects[MM_MOVIE_SNAPSHOT_DEFINITIONS] && probe.effects[MM_MOVIE_SNAPSHOT_RANGES] == 1 &&
          probe.effects[MM_MOVIE_SNAPSHOT_TIMING] == 1 && probe.effects[MM_MOVIE_SNAPSHOT_APPLY_VIEW] == 1);

    memset(probe.effects, 0, sizeof(probe.effects));
    record = marcus_snapshot_capture(&movie, &session, &edit, &saved);
    CHECK(record);
    marcus_snapshot_commit(&history, &movie, record);
    probe.live.source.tracks = marcus_track_owner_create(NULL);
    CHECK(probe.live.source.tracks);
    CHECK(marcus_snapshot_undo(&history, &services));
    CHECK(!probe.effects[MM_MOVIE_SNAPSHOT_OPEN] && !probe.effects[MM_MOVIE_SNAPSHOT_SELECT] &&
          probe.effects[MM_MOVIE_SNAPSHOT_DEFINITIONS] == 1 && probe.effects[MM_MOVIE_SNAPSHOT_TIMING] == 1 &&
          probe.effects[MM_MOVIE_SNAPSHOT_APPLY_VIEW] == 1);

    memset(probe.effects, 0, sizeof(probe.effects));
    record = marcus_snapshot_capture(&movie, &session, NULL, &saved);
    CHECK(record);
    marcus_snapshot_commit(&history, &movie, record);
    marcus_file_lease_release(probe.live.source.file);
    probe.live.source.file = marcus_file_lease_create_path(other_file, keep_snapshot_file, other_file);
    CHECK(probe.live.source.file);
    CHECK(marcus_snapshot_undo(&history, &services));
    CHECK(probe.effects[MM_MOVIE_SNAPSHOT_OPEN] == 1 && probe.effects[MM_MOVIE_SNAPSHOT_SELECT] == 1 &&
          probe.effects[MM_MOVIE_SNAPSHOT_DEFINITIONS] == 1 && !probe.effects[MM_MOVIE_SNAPSHOT_APPLY_VIEW]);
    ok = 1;
failed:
    marcus_snapshot_clear(&history);
    release_snapshot_inputs(&probe.live.source);
    release_snapshot_inputs(&saved);
    marcus_scene_rows_dispose(&scenes);
    return ok;
}

static int check_snapshot_object_match(MarcusPlayer *player)
{
    MMPreviewSession session = {0};
    MMPreviewSessionServices disposal = {0};
    MMPreviewActor first = {0}, last = {0};
    MMPreviewObjectRows objects = {0};
    MarcusSceneRows scenes = {0};
    SnapshotViewProbe probe = {0};
    MarcusSnapshotEffectServices effects = {NULL, {NULL, NULL, snapshot_actor}};
    MarcusSnapshotEffectState live = {0};
    const MarcusSnapshotActorEdit edit = {91, MARCUS_SNAPSHOT_ACTOR_POSE, 0, 0};
    MarcusSnapshotObjectMatch match = {73, 5, MM_STORAGE_IO};
    MarcusSnapshotRecord target = {0};
    int ok = 0;

    disposal.actor_release = live_actor_release;
    effects.view.context = &probe;
    live.session = &session;
    live.scenes = &scenes;
    live.objects = &objects;
    live.match = &match;
    target.actor_edit = edit;
    target.has_actor_edit = 1;
    CHECK(mm_preview_session_init(&session, NULL) && mm_preview_object_rows_init(&objects, NULL));
    session.live.status.ready = 1;
    first.number = 90;
    last.number = 91;
    first.header.actor_id = last.header.actor_id = 73;
    CHECK(mm_preview_live_adopt(&session.live, &first) == MM_PREVIEW_LIVE_OK &&
          mm_preview_live_adopt(&session.live, &last) == MM_PREVIEW_LIVE_OK);

    CHECK(marcus_snapshot_effect(MM_MOVIE_SNAPSHOT_VERIFY, &live, &target, &effects) == MARCUS_SNAPSHOT_EFFECT_FAILED);
    CHECK(probe.replays == 1 && !objects.count && match.row == 5 && match.capture_status == MM_STORAGE_IO);
    target.has_actor_edit = 0;
    live.match = NULL;
    CHECK(marcus_snapshot_effect(MM_MOVIE_SNAPSHOT_VERIFY, &live, &target, &effects) == MARCUS_SNAPSHOT_EFFECT_OK &&
          !objects.count);
    live.match = &match;
    CHECK(marcus_snapshot_effect(MM_MOVIE_SNAPSHOT_VERIFY, &live, &target, &effects) == MARCUS_SNAPSHOT_EFFECT_CAPTURE_FAILED);
    CHECK(!objects.count && match.row == 5 && match.capture_status == MM_STORAGE_ARGUMENT);

    session.live.actor_view = live_actor_view;
    CHECK(marcus_snapshot_effect(MM_MOVIE_SNAPSHOT_VERIFY, &live, &target, &effects) == MARCUS_SNAPSHOT_EFFECT_OK);
    CHECK(objects.count == 2 && match.row == 1 && match.capture_status == MM_STORAGE_OK &&
          mm_preview_object_rows_data(&objects)[match.row].number == 91);
    match.actor = 42;
    CHECK(marcus_snapshot_effect(MM_MOVIE_SNAPSHOT_VERIFY, &live, &target, &effects) == MARCUS_SNAPSHOT_EFFECT_MISSING_OBJECT);
    CHECK(objects.count == 2 && match.row == -1 && match.capture_status == MM_STORAGE_OK);
    ok = 1;
failed:
    mm_preview_object_rows_dispose(&objects);
    mm_preview_session_dispose(&session, &disposal);
    return ok;
}

typedef struct SoundSheetProbe
{
    char actor[194];
    int reads, reject;
} SoundSheetProbe;

static const char *sheet_actor(void *context, MMI32 actor)
{
    return actor == 4 ? ((SoundSheetProbe *)context)->actor : NULL;
}

static int sheet_sound(void *context, const MMPreviewCue *cue, const char **name)
{
    SoundSheetProbe *probe = (SoundSheetProbe *)context;
    ++probe->reads;
    *name = cue->number == 7 && cue->source == 32 && cue->scene_number == 12 && cue->child == 5
        ? "Authored sound" : NULL;
    return !probe->reject;
}

static int check_sound_sheet(MarcusPlayer *player)
{
    MMMovieSoundSchedule *schedule = mm_movie_sound_schedule_create(.125);
    MMMovieTimingCue cues[3] = {{0}};
    MMMovieTimingScene scene = {0};
    MarcusSoundSheet sheet = {0};
    SoundSheetProbe probe = {{0}, 0, 0};
    MarcusSoundSheetNames names = {NULL, sheet_actor, sheet_sound};
    MarcusSoundTrack track;
    MarcusSound sound;
    int ok = 0;
    CHECK(schedule);
    names.context = &probe;
    memset(probe.actor, 'A', 190);
    memcpy(probe.actor + 190, "\xe2\x82\xac", 3);
    scene.range.first = -2;
    scene.range.last = 4;
    scene.cues = cues;
    scene.cue_count = 3;
    cues[0].frame = -1;
    cues[0].actor = 4;
    cues[0].style = MARCUS_SOUND_EFFECT;
    cues[0].flags = MM_TIMING_ACTOR_SOUND | MM_TIMING_MOTION;
    cues[0].motion_cel = 2;
    cues[0].sound_number = 7;
    cues[0].source = 32;
    cues[0].scene_number = 12;
    cues[0].child = 5;
    cues[1].frame = -1;
    cues[1].style = MARCUS_SOUND_EFFECT;
    cues[1].sound_number = 8;
    cues[2].frame = 0;
    cues[2].style = MARCUS_SOUND_EFFECT;
    cues[2].flags = MM_TIMING_SILENT;
    CHECK(mm_movie_sound_schedule_append(schedule, &scene));
    CHECK(marcus_sound_sheet_build(&sheet, schedule, 0, &names) == MARCUS_SOUND_SHEET_OK);
    CHECK(probe.reads == 2 && sheet.model.cue_count == 3 && sheet.model.track_count == 2);
    CHECK(marcus_sound_sheet_track(&sheet, 1, &track) && track.actor_sound &&
          track.actor_id == 4 && strlen(track.name) == 190);
    CHECK(marcus_sound_sheet_sound(&sheet, 0, &sound) && sound.motion && sound.motion_cel == 2 &&
          sound.actor_id == 4 && sound.source_id == 32 && strlen(sound.owner) == 190 &&
          !strcmp(sound.name, "Authored sound"));
    CHECK(marcus_sound_sheet_last(&sheet, -1, MARCUS_SOUND_EFFECT) == 1);
    CHECK(marcus_sound_sheet_sound(&sheet, 1, &sound) && !strcmp(sound.name, "Sound 8") &&
          !strcmp(sound.owner, "Scene"));
    CHECK(marcus_sound_sheet_sound(&sheet, 2, &sound) && sound.silent && !strcmp(sound.name, "Stop / silence"));
    probe.reject = 1;
    CHECK(marcus_sound_sheet_build(&sheet, schedule, 0, &names) == MARCUS_SOUND_SHEET_FAILED);
    mm_movie_sound_schedule_destroy(schedule);
    schedule = NULL;
    CHECK(marcus_sound_sheet_cue(&sheet, 0)->source.sound_number == 7);
    CHECK(marcus_sound_sheet_sound(&sheet, 0, &sound) && !strcmp(sound.name, "Authored sound"));
    ok = 1;
failed:
    marcus_sound_sheet_clear(&sheet);
    mm_movie_sound_schedule_destroy(schedule);
    return ok;
}

typedef struct CaptionRunProbe
{
    unsigned char coverage;
    int calls, available, released, fail_at;
} CaptionRunProbe;

static int caption_run_face(void *p, const MMCaptionStyle *style)
{
    (void)p;
    return style->pixels == 12;
}

static int caption_run_measure(void *p, const unsigned short *text, MMI32 count, MMCaptionMetrics *out)
{
    (void)p;
    (void)text;
    out->advance = count * 6;
    out->ascent = 9;
    out->cell_height = 12;
    out->leading = 1;
    return 1;
}

static void caption_run_release(void *p)
{
    ++((CaptionRunProbe *)p)->released;
}

static int caption_run_mask(void *p, const unsigned short *text, MMI32 count, MMCaptionMaskOwner *out)
{
    CaptionRunProbe *probe = p;
    (void)text;
    (void)count;
    if (++probe->calls == probe->fail_at)
        return 0;
    ++probe->available;
    out->raster.geometry.width = out->raster.geometry.height = out->raster.geometry.pitch = 1;
    out->raster.ink = &probe->coverage;
    out->raster.density = 1.f;
    out->bytes = 1;
    out->owner = probe;
    out->release = caption_run_release;
    return 1;
}

static int check_caption_runs(MarcusPlayer *player)
{
    unsigned short text[] = {'A', '\r', '\n', 'B'};
    MMCaptionInput input = {{2, 4, 200, 36}, NULL, 4, 12, {"Test", 4}, 0, NULL, NULL};
    CaptionRunProbe probe = {255, 0, 0, 0, 0};
    MMCaptionFonts fonts = {NULL, caption_run_face, caption_run_measure, caption_run_mask};
    MMCaptionRuns first = {0}, second = {0};
    const MMCaptionRun *runs;
    const MMCaptionCaretStop *stops;
    size_t scene_bytes = 0, first_bytes;
    int ok = 0;
    input.text = text;
    fonts.context = &probe;
    CHECK(mm_caption_runs_layout(&first, &input, &fonts, &scene_bytes, 32, 1) == 0);
    CHECK(first.count == 2 && first.height > 12 && scene_bytes == 2 && first.stop_count > 2);
    runs = (const MMCaptionRun *)first.storage.buffers[0].data;
    stops = mm_caption_runs_stops(&first);
    text[0] = 'Z';
    CHECK(runs[0].text[0] == 'A' && !strcmp(runs[0].style.font.name, "Test"));
    CHECK(stops[0].offset == 0 && stops[first.stop_count - 1].offset == 3);
    first_bytes = scene_bytes;
    probe.fail_at = probe.calls + 2;
    CHECK(mm_caption_runs_layout(&second, &input, &fonts, &scene_bytes, 32, 0) == MM_CAPTION_RUNS_RASTER);
    CHECK(!second.ready && scene_bytes == first_bytes && probe.released == 1);
    CHECK(mm_caption_runs_layout(&second, &input, &fonts, &scene_bytes, first_bytes, 0) == MM_CAPTION_RUNS_BUDGET);
    CHECK(!second.ready && scene_bytes == first_bytes && probe.released == 2);
    CHECK(mm_caption_runs_layout(&second, &input, &fonts, &scene_bytes, 32, 0) == 0);
    CHECK(second.count == 2 && !second.stop_count && scene_bytes == 4);
    ok = 1;
failed:
    mm_caption_runs_clear(&second);
    mm_caption_runs_clear(&first);
    return ok && scene_bytes == 0 && probe.available == probe.released;
}

typedef struct CaptionRasterProbe
{
    MMI32 height, advance;
    int calls, released, fail;
} CaptionRasterProbe;

static int caption_raster_face(void *p, const MMCaptionStyle *style)
{
    (void)p;
    return style->pixels == 48;
}

static int caption_raster_measure(void *p, const unsigned short *text, MMI32 count, MMCaptionMetrics *out)
{
    const CaptionRasterProbe *probe = p;
    (void)text;
    (void)count;
    out->advance = probe->advance;
    out->ascent = 21;
    out->cell_height = probe->height;
    out->leading = 0;
    return 1;
}

static void caption_raster_release(void *p)
{
    ++((CaptionRasterProbe *)p)->released;
}

static int caption_raster_mask(void *p, const unsigned short *text, MMI32 count, MMCaptionMaskOwner *out)
{
    static const unsigned char coverage[] = {0, 2, 8, 10, 2, 4, 10, 12, 20, 22, 28, 30, 22, 24, 30, 32};
    CaptionRasterProbe *probe = p;
    (void)text;
    (void)count;
    ++probe->calls;
    if (probe->fail)
        return 0;
    out->raster.geometry.width = out->raster.geometry.height = out->raster.geometry.pitch = 4;
    out->raster.ink = coverage;
    out->bytes = sizeof(coverage);
    out->owner = p;
    out->release = caption_raster_release;
    return 1;
}

static int check_caption_rasters(MarcusPlayer *player)
{
    unsigned char ink[] = {10, 20, 99}, paper[] = {100, 150, 23};
    unsigned short text[] = {'A'};
    const unsigned char smoothed[] = {2, 10, 22, 30}, expanded[] = {10, 10, 20, 20, 10, 10, 20, 20};
    const MMCaptionMask native = {-1, -2, 2, 1, 3};
    CaptionRasterProbe probe = {26, 8, 0, 0, 0};
    MMCaptionFonts fonts = {NULL, caption_raster_face, caption_raster_measure, caption_raster_mask};
    MMCaptionRasterCache cache = {0};
    MMCaptionRun run = {0};
    MMCaptionRaster raster;
    const unsigned char *previous;
    int ok = 0;
    fonts.context = &probe;
    run.style.pixels = 12;
    run.style.font.name = "Probe";
    run.style.font.length = 5;
    run.text = text;
    run.length = 1;
    run.ascent = 9;
    run.height = 13;
    run.mask.raster.geometry = native;
    run.mask.raster.ink = ink;
    run.mask.raster.paper = paper;
    CHECK(mm_caption_raster_get(&cache, &run, 2, 32768, &fonts, &raster) == MM_CAPTION_RASTER_OK);
    CHECK(raster.density == 2.f && raster.ascent == 21 && raster.geometry.width == 2 && raster.geometry.height == 2);
    CHECK(!raster.paper && !memcmp(raster.ink, smoothed, sizeof(smoothed)) && probe.calls == 1 && probe.released == 1);
    text[0] = 'B';
    probe.height = 12;
    CHECK(mm_caption_raster_get(&cache, &run, 2, 32768, &fonts, &raster) == MM_CAPTION_RASTER_OK);
    CHECK(raster.density == 2.f && raster.ascent == 36 && raster.geometry.left == -2 && raster.geometry.top == -4);
    CHECK(!memcmp(raster.ink, expanded, sizeof(expanded)) && raster.paper[7] == 150 && probe.released == 2);
    text[0] = 'A';
    probe.fail = 1;
    CHECK(mm_caption_raster_get(&cache, &run, 2, 32768, &fonts, &raster) == MM_CAPTION_RASTER_OK);
    CHECK(!memcmp(raster.ink, smoothed, sizeof(smoothed)) && probe.calls == 2);
    previous = raster.ink;
    text[0] = 'C';
    CHECK(mm_caption_raster_get(&cache, &run, 2, 32768, &fonts, &raster) == MM_CAPTION_RASTER_SOURCE);
    CHECK(raster.ink == previous && cache.count == 2 && probe.released == 2);
    mm_caption_raster_clear(&cache);
    CHECK(mm_caption_raster_get(&cache, &run, 2, 8, &fonts, &raster) == MM_CAPTION_RASTER_OK);
    CHECK(raster.density == 1.f && raster.ascent == 18 && raster.geometry.pitch == 3 && probe.calls == 3);
    ink[0] = 0;
    CHECK(raster.ink[0] == 10 && raster.ink[2] == 99);
    text[0] = 'D';
    CHECK(mm_caption_raster_get(&cache, &run, 2, 8, &fonts, &raster) == MM_CAPTION_RASTER_OK);
    CHECK(!raster.ink[0] && cache.count == 1 && cache.bytes == 6);
    ok = 1;
failed:
    mm_caption_raster_clear(&cache);
    return ok;
}

static int caption_sample_mask(void *p, const MMCaptionStyle *style, const char *text, size_t length,
                               MarcusCaptionSampleMask *out)
{
    static const unsigned char coverage[] = {1, 127, 0, 201, 255, 0};
    if (style->pixels != 20 || style->flags || style->font.length != 4 || memcmp(style->font.name, "Test", 4) ||
        length != 9 || memcmp(text, "Aa Bb 123", 9))
        return 0;
    out->coverage = coverage;
    out->bytes = *(const size_t *)p;
    out->width = out->height = 2;
    out->pitch = 3;
    return 1;
}

static int check_caption_sample(MarcusPlayer *player)
{
    static const unsigned char rgba[] = {255, 255, 255, 1, 255, 255, 255, 127,
                                         255, 255, 255, 201, 255, 255, 255, 255};
    MarcusCaptionSample sample = {0};
    MarcusImage image = {0};
    const unsigned char *pixels;
    size_t bytes = 6;
    int ok = 0;
    CHECK(marcus_caption_sample(&sample, "Test", &bytes, caption_sample_mask, &image) == MM_CAPTION_RASTER_OK);
    CHECK(image.width == 2 && image.height == 2 && image.pitch == 8 && !memcmp(image.rgba, rgba, sizeof(rgba)));
    pixels = image.rgba;
    --bytes;
    CHECK(marcus_caption_sample(&sample, "Test", &bytes, caption_sample_mask, &image) == MM_CAPTION_RASTER_SOURCE);
    CHECK(sample.rgba == pixels && image.rgba == pixels && !memcmp(image.rgba, rgba, sizeof(rgba)));
    ok = 1;
failed:
    marcus_caption_sample_clear(&sample);
    return ok;
}

typedef struct CaptionFaceProbe
{
    int bundled, installed, system, released;
    int bundle_result, system_result;
    int saw_arial, saw_unicode;
} CaptionFaceProbe;

static int caption_face_bundled(void *p, const MMCaptionFont *name, const MMCaptionFaceOptions *options, void **out)
{
    CaptionFaceProbe *probe = p;
    (void)options;
    ++probe->bundled;
    if (name->length == 5 && !memcmp(name->name, "Arial", 5))
        probe->saw_arial = 1;
    if (probe->bundle_result == MM_CAPTION_FACE_READY)
        *out = probe;
    return probe->bundle_result;
}

static int caption_face_installed(void *p, const void *name, size_t units, int utf16,
                                  const MMCaptionFaceOptions *options, void **out)
{
    const unsigned short non_ascii[] = {'A', 0xe9, 0xd83d, 0xdcbe};
    CaptionFaceProbe *probe = p;
    if (utf16)
    {
        ++probe->installed;
        if (units == 4 && !memcmp(name, non_ascii, sizeof(non_ascii)) &&
            options->bold && options->italic && options->underline)
            probe->saw_unicode = 1;
        return MM_CAPTION_FACE_MISSING;
    }
    if (units != 6 || memcmp(name, "System", 6))
        return MM_CAPTION_FACE_FAILED;
    ++probe->system;
    if (probe->system_result == MM_CAPTION_FACE_READY)
        *out = probe;
    return probe->system_result;
}

static void caption_face_release(void *p)
{
    ++((CaptionFaceProbe *)p)->released;
}

static int check_caption_faces(MarcusPlayer *player)
{
    const char unicode[] = "A\xc3\xa9\xf0\x9f\x92\xbe";
    CaptionFaceProbe probe = {0};
    MMCaptionFaces cache = {0};
    MMCaptionFaceServices services = {NULL, caption_face_bundled, caption_face_installed, caption_face_release};
    MMCaptionStyle style = {{NULL, 0}, 12, 7, 0, 0, 0};
    void *face = NULL;
    int ok = 0, i;
    services.context = &probe;

    probe.bundle_result = MM_CAPTION_FACE_FAILED;
    CHECK(mm_caption_face_get(&cache, &style, &services, &face) == MM_CAPTION_FACE_FAILED);
    CHECK(probe.saw_arial && !probe.installed && !probe.system && !face && !cache.count);
    probe.bundle_result = MM_CAPTION_FACE_READY;
    CHECK(mm_caption_face_get(&cache, &style, &services, &face) == MM_CAPTION_FACE_READY);
    CHECK(face == &probe && cache.count == 1 && probe.bundled == 2);
    probe.bundle_result = MM_CAPTION_FACE_MISSING;
    CHECK(mm_caption_face_get(&cache, &style, &services, &face) == MM_CAPTION_FACE_READY);
    CHECK(probe.bundled == 2);

    style.font.name = unicode;
    style.font.length = sizeof(unicode) - 1;
    probe.system_result = MM_CAPTION_FACE_READY;
    CHECK(mm_caption_face_get(&cache, &style, &services, &face) == MM_CAPTION_FACE_READY);
    CHECK(face == &probe && probe.saw_unicode && probe.installed == 1 && probe.system == 1);
    style.font.name = "Missing";
    style.font.length = 7;
    probe.system_result = MM_CAPTION_FACE_MISSING;
    face = NULL;
    CHECK(mm_caption_face_get(&cache, &style, &services, &face) == MM_CAPTION_FACE_MISSING);
    CHECK(!face && cache.count == 3 && probe.installed == 2 && probe.system == 2);
    CHECK(mm_caption_face_get(&cache, &style, &services, &face) == MM_CAPTION_FACE_MISSING);
    CHECK(!face && probe.installed == 2 && probe.system == 2);
    mm_caption_faces_clear(&cache);
    CHECK(probe.released == 2);

    probe.bundle_result = MM_CAPTION_FACE_READY;
    for (i = 1; i <= MM_CAPTION_FACE_LIMIT; ++i)
    {
        style.pixels = i;
        CHECK(mm_caption_face_get(&cache, &style, &services, &face) == MM_CAPTION_FACE_READY);
    }
    CHECK(cache.count == MM_CAPTION_FACE_LIMIT);
    ++style.pixels;
    probe.bundle_result = MM_CAPTION_FACE_FAILED;
    CHECK(mm_caption_face_get(&cache, &style, &services, &face) == MM_CAPTION_FACE_FAILED);
    CHECK(cache.count == MM_CAPTION_FACE_LIMIT && probe.released == 2);
    probe.bundle_result = MM_CAPTION_FACE_READY;
    CHECK(mm_caption_face_get(&cache, &style, &services, &face) == MM_CAPTION_FACE_READY);
    CHECK(cache.count == 1 && probe.released == 2 + MM_CAPTION_FACE_LIMIT);
    ok = 1;
failed:
    mm_caption_faces_clear(&cache);
    return ok && probe.released == 3 + MM_CAPTION_FACE_LIMIT;
}

static int caption_scene_source(const void *p, size_t row, MMCaptionSource *out)
{
    if (row)
        return 0;
    *out = *(const MMCaptionSource *)p;
    return 1;
}

static void caption_scene_property(const void *p, size_t index, MMCaptionProperty *out)
{
    *out = ((const MMCaptionProperty *)p)[index];
}

static int check_caption_scene(MarcusPlayer *player)
{
    unsigned short text[] = {'A', '\r', '\n', 'B'};
    char font[] = "Default", property_font[] = "Selected";
    MMCaptionProperty property = {0, 2, 0, {NULL, 8}};
    MMCaptionSource source = {{{0, 0, 180, 40}, NULL, 4, 12, {NULL, 7}, 1, NULL, caption_scene_property},
                                      1, 10, 42, 0xffffffffUL, 1};
    CaptionRunProbe probe = {255, 0, 0, 0, 0};
    MMCaptionFonts fonts = {NULL, caption_run_face, caption_run_measure, caption_run_mask};
    MMCaptionScene scene = {0};
    MMPreviewOwnedCaption decoded = {0};
    const MMStoredCaption *original;
    unsigned short *owned_text;
    MMU32 chunk;
    MMI32 height;
    int ok = 0;
    property.font.name = property_font;
    source.layout.text = text;
    source.layout.font.name = font;
    source.layout.property_context = &property;
    fonts.context = &probe;
    CHECK(mm_caption_scene_init(&scene));
    CHECK(mm_caption_scene_load(&scene, 1, &source, caption_scene_source) == 0);
    original = mm_caption_scene_row(&scene, 1);
    text[0] = 'Z';
    font[0] = property_font[0] = 'X';
    CHECK(original->source.layout.text[0] == 'A' && !memcmp(original->source.layout.font.name, "Default", 7));
    CHECK(!memcmp(original->properties[0].font.name, "Selected", 8));
    CHECK(mm_caption_scene_load(&scene, 2, &source, caption_scene_source) == MM_CAPTION_LAYOUT_FAILED);
    CHECK(scene.count == 1 && mm_caption_scene_row(&scene, 1) == original);
    mm_caption_presentation_observe(&scene.presentation, 1);
    CHECK(mm_caption_presentation_hit(&scene.presentation, 10, 10, NULL, &chunk) && chunk == 42);
    CHECK(mm_caption_scene_measure(&source, &fonts, &height) == 0 && height > 12 && !scene.mask_bytes);
    CHECK(mm_caption_scene_layout(&scene, scene.rows, &fonts) == 0 && scene.mask_bytes == 2);
    CHECK(mm_caption_scene_draft(&scene, &source, &fonts) == 0);
    CHECK(scene.draft->runs.stop_count > 2 && scene.mask_bytes == 4);
    CHECK(mm_caption_scene_draft(&scene, &scene.draft->source, &fonts) == 0 && scene.mask_bytes == 4);
    probe.fail_at = probe.calls + 1;
    CHECK(mm_caption_scene_draft(&scene, &source, &fonts) == MM_CAPTION_RUNS_RASTER);
    CHECK(!scene.draft && scene.count == 1 && scene.rows == original && scene.mask_bytes == 2);
    mm_caption_scene_clear(&scene);
    decoded.text = malloc(sizeof(text));
    CHECK(decoded.text);
    owned_text = decoded.text;
    memcpy(decoded.text, text, sizeof(text));
    decoded.length = 4;
    decoded.chunk = 123;
    decoded.data.first = 1;
    decoded.data.end = 10;
    decoded.data.right = 180;
    decoded.data.bottom = 40;
    decoded.data.story = 1;
    CHECK(mm_caption_scene_take(&scene, &decoded) == 1 && !decoded.text);
    CHECK(scene.rows[0].source.layout.text == owned_text && scene.rows[0].source.layout.text[0] == 'Z');
    CHECK(mm_caption_scene_publish(&scene, 1) == 0);
    CHECK(mm_caption_presentation_hit(&scene.presentation, 10, 10, NULL, &chunk) && chunk == 123);
    ok = 1;
failed:
    mm_preview_owned_caption_dispose(&decoded);
    mm_caption_scene_dispose(&scene);
    return ok && !scene.mask_bytes && probe.available == probe.released;
}

static MMU32 caption_identity_colour(const void *p, MMU32 colour)
{
    (void)p;
    return colour;
}

static int check_caption_paint(MarcusPlayer *player)
{
    static const unsigned short text[] = {'A', '\r', 'B'};
    const MMCaptionSource source = {{{0, 0, 180, 20}, text, 3, 12, {"Test", 4}, 0, NULL, NULL},
                                        1, 10, 42, 0x01010203UL, 0};
    CaptionRunProbe probe = {255, 0, 0, 0, 0};
    MMCaptionFonts fonts = {NULL, caption_run_face, caption_run_measure, caption_run_mask};
    MMCaptionScene scene = {0};
    MMCaptionRasterCache rasters = {0};
    MMCaptionScenePaint paint = {NULL, NULL, NULL, caption_identity_colour};
    MMCaptionOutput image = {0};
    const MMU32 hidden = source.chunk;
    const size_t pixel = (8 * MM_CAPTION_WIDTH + 8) * 4;
    int needs_scroll, stops, scroll, ok = 0;
    fonts.context = &probe;
    paint.fonts = &fonts;
    paint.rasters = &rasters;
    image.width = MM_CAPTION_WIDTH;
    image.height = MM_CAPTION_HEIGHT;
    image.rgba_bytes = (size_t)image.width * image.height * 4;
    image.rgba = calloc(4, image.rgba_bytes);
    image.authored = 1;
    CHECK(image.rgba && mm_caption_scene_init(&scene));
    CHECK(mm_caption_scene_load(&scene, 1, &source, caption_scene_source) == 0);
    CHECK(mm_caption_scene_measure_scroll(&scene, 0, &fonts, &needs_scroll) == 0 && !needs_scroll && !probe.calls);
    CHECK(mm_caption_scene_paint(&scene, 1, &hidden, 1, &image, &paint) == 0 && !probe.calls);
    probe.fail_at = 1;
    CHECK(mm_caption_scene_measure_scroll(&scene, 1, &fonts, &needs_scroll) == MM_CAPTION_RUNS_RASTER);
    CHECK(!scene.rows[0].runs.ready);
    CHECK(mm_caption_scene_measure_scroll(&scene, 1, &fonts, &needs_scroll) == 0 && needs_scroll);
    CHECK(mm_caption_scene_paint(&scene, 1, NULL, 0, &image, &paint) == 0);
    CHECK(image.rgba[pixel] == 1 && image.rgba[pixel + 1] == 2 && image.rgba[pixel + 2] == 3 &&
          image.rgba[pixel + 3] == 255 && !rasters.count);
    CHECK(!mm_caption_scene_stops(&scene, &stops, &scroll) && !stops && !scroll);
    CHECK(mm_caption_scene_draft(&scene, &source, &fonts) == 0);
    CHECK(mm_caption_scene_stops(&scene, &stops, &scroll) && stops > 1 && !scroll);
    CHECK(mm_caption_scene_caret(&scene, 3));
    CHECK(mm_caption_scene_stops(&scene, &stops, &scroll) && scroll > 0);
    image.width *= 2;
    image.height *= 2;
    image.rgba_bytes *= 4;
    CHECK(mm_caption_scene_paint(&scene, 1, &hidden, 1, &image, &paint) == MM_CAPTION_SCENE_RASTER_METRICS);
    CHECK(!rasters.count);
    ok = 1;
failed:
    free(image.rgba);
    mm_caption_raster_clear(&rasters);
    mm_caption_scene_dispose(&scene);
    return ok && probe.available == probe.released;
}

static int cancel_caption_list(void *context)
{
    int *calls = context;
    ++*calls;
    return 0;
}

static int check_caption_list_admission(MarcusPlayer *player)
{
    MarcusSceneRows scenes = {0};
    MarcusCaptionLive live = {0};
    MMPreviewSession session = {0};
    MarcusCaptionList *list = NULL;
    int calls = 0, detail;
    MarcusCaptionLiveHost host = {0};

    host.context = &calls;
    host.cancel_previews = cancel_caption_list;
    live.scenes = &scenes;
    CHECK(marcus_caption_live_catalog(&live, &session, &host, &list, &detail) ==
          MARCUS_CAPTION_CATALOG_NO_SCENE && !list && !calls);
    scenes.count = 1;
    session.live.status.first = -1;
    session.live.status.last = INT_MAX - 1;
    CHECK(marcus_caption_live_catalog(&live, &session, &host, &list, &detail) ==
          MARCUS_CAPTION_CATALOG_RANGE && !list && !calls);
    --session.live.status.last;
    CHECK(marcus_caption_live_catalog(&live, &session, &host, &list, &detail) ==
          MARCUS_CAPTION_CATALOG_CANCELLED && !list && calls == 1);
    return 1;
failed:
    marcus_captions_destroy(list);
    return 0;
}

static int check_caption_catalog(MarcusPlayer *player)
{
    static MMFontSource installed_rows[] = {
        {{{"Zulu", 4, 0, 0, 0}, 0, 0}, NULL, NULL},
        {{{"ARIAL", 5, 0, 0, 0}, 0, 0}, NULL, NULL},
        {{{"Installed Bitmap", 16, 12, 0, 0}, 0, 0}, NULL, NULL}};
    static MMFontSource bundled_rows[] = {
        {{{"", 0, 0, 0, 0}, 0, 0}, NULL, NULL},
        {{{"Arial Black", 11, 0, 0, 0}, 0, 0}, NULL, NULL},
        {{{"\xc0\xaf", 2, 0, 0, 0}, 0, 0}, NULL, NULL},
        {{{"Arial", 5, 12, 0, 0}, 0, 0}, NULL, NULL}};
    MMFileFontHost installed = {{installed_rows, 3, 3, NULL}, {0}, {"ARIAL", 5}, 0};
    MMFontSources bundled = {bundled_rows, 4, 4, NULL};
    MarcusCaptionList *list = marcus_caption_catalog_create(1, 2, -4, 7, -2);
    MarcusCaptionOptions defaults;
    MarcusCaptionList active = {0};
    MarcusCaptionEntry entry = {0};
    MarcusSceneArchiveFiles files = {"", ""};
    MarcusSceneArchiveSource source = {0};
    MMMovieSceneArchiveEdit mounted = {0};
    int released = 0;
    MMU32 draft = 77;
    MarcusFileLease *draft_file = NULL;
    char text[] = "Original";
    int detail, ok = 0;
    CHECK(list && marcus_caption_count(list) == 0);
    CHECK(marcus_caption(list, -1, &defaults) && defaults.first_frame == 3 && defaults.last_frame == 12);
    CHECK(marcus_caption_catalog_fonts(list, &installed, &bundled, NULL, 2));
    CHECK(list->font_count == 4 && !marcus_caption_font_name(list, 4));
    CHECK(!strcmp(marcus_caption_font_name(list, 0), "Arial"));
    CHECK(!strcmp(marcus_caption_font_name(list, 1), "Arial Black"));
    CHECK(!strcmp(marcus_caption_font_name(list, 2), "System"));
    CHECK(!strcmp(marcus_caption_font_name(list, 3), "Zulu"));
    bundled.count = (size_t)-1;
    CHECK(!marcus_caption_catalog_fonts(list, &installed, &bundled, NULL, 2));
    CHECK(list->font_count == 4 && !strcmp(marcus_caption_font_name(list, 0), "Arial"));
    bundled.count = 4;
    installed.system_family.name = NULL;
    CHECK(marcus_caption_catalog_fonts(list, &installed, &bundled, NULL, 2));
    CHECK(list->font_count == 2 && !strcmp(marcus_caption_font_name(list, 0), "Arial"));
    CHECK(marcus_caption_catalog_fonts(list, NULL, NULL, NULL, 2));
    CHECK(list->font_count == 0 && !marcus_caption_font_name(list, 0));
    entry.options = defaults;
    entry.text = text;
    active.entries = &entry;
    active.count = 1;
    CHECK(marcus_caption_catalog_save(&active, 0, &defaults, text, &source, &files, &draft, &draft_file, &detail) ==
          MARCUS_CAPTION_CATALOG_NO_CHANGE);
    CHECK(marcus_caption_catalog_save(&active, -1, &defaults, "", &source, &files, &draft, &draft_file, &detail) ==
          MARCUS_CAPTION_CATALOG_EDIT);
    CHECK(detail == MM_CAPTION_EDIT_TEXT_LIMIT && !draft_file);
    CHECK(marcus_caption_catalog_save(&active, -1, NULL, NULL, &source, &files, &draft, &draft_file, &detail) ==
          MARCUS_CAPTION_CATALOG_INPUT);
    memset(defaults.font, 'x', sizeof(defaults.font));
    CHECK(marcus_caption_catalog_save(&active, 0, &defaults, text, &source, &files, &draft, &draft_file, &detail) ==
          MARCUS_CAPTION_CATALOG_INPUT);
    CHECK(!draft_file && !marcus_caption_catalog_valid_edit(&active, 0, NULL, NULL, 0));
    CHECK(marcus_caption_catalog_save(&active, 0, NULL, NULL, &source, &files, &draft, &draft_file, &detail) ==
          MARCUS_CAPTION_CATALOG_OPEN && draft == 77 && !draft_file);
    mounted.file = marcus_file_lease_create_path(&released, count_edit_file_release, "staged-caption.3mm");
    CHECK(mounted.file);
    source.mounted = &mounted;
    CHECK(!strcmp(marcus_scene_archive_path(&source, &files), "staged-caption.3mm"));
    CHECK(marcus_caption_catalog_save(&active, 0, NULL, NULL, &source, &files, &draft, &draft_file, &detail) ==
          MARCUS_CAPTION_CATALOG_OPEN && !released && draft == 77 && !draft_file);
    ok = 1;
failed:
    marcus_file_lease_release(draft_file);
    marcus_file_lease_release(mounted.file);
    marcus_captions_destroy(list);
    return ok;
}

typedef struct CaptionPublication
{
    MarcusSceneArchiveOwner *journal;
    int accept, refreshed;
} CaptionPublication;

static int publish_caption_archive(void *context, MarcusSceneArchiveOwner *draft)
{
    CaptionPublication *publication = context;
    if (!publication->accept)
        return 0;
    marcus_scene_archive_owner_retain(draft);
    publication->journal = draft;
    return 1;
}

static int refresh_caption_archive(void *context)
{
    CaptionPublication *publication = context;
    ++publication->refreshed;
    return 1;
}

static int check_caption_archive_lifetime(MarcusPlayer *player)
{
    int status, detail, error, scanning, ok = 0;
    MMNativeStage *workspace = mm_native_stage_open(NULL, "caption-lease-test-", NULL, &status);
    MarcusCaptionList *list = marcus_caption_catalog_create(1, 42, 1, 5, 1);
    MarcusCaptionList stale;
    MarcusCaptionEntry missing = {0};
    MarcusSceneArchiveSource source = {0};
    MarcusSceneArchiveFiles files = {0};
    MarcusFileLease *candidate = NULL;
    MMMovieSceneArchiveEdit edit = {0};
    CaptionPublication publication = {0};
    MarcusSceneArchiveHost host = {NULL, publish_caption_archive, refresh_caption_archive};
    const MMMovieSceneArchiveEdit *published;
    CHECK(workspace && status == MM_NATIVE_STAGE_OK && list);
    files.temporary_parent = mm_native_stage_directory(workspace);
    stale = *list;
    stale.entries = &missing;
    stale.count = 1;
    edit.chunk = 77;
    CHECK(marcus_caption_catalog_save(&stale, 0, NULL, NULL, &source, &files, &edit.chunk, &candidate, &detail) ==
          MARCUS_CAPTION_CATALOG_ARCHIVE && detail == MM_SCENE_ARCHIVE_TEXT_CHANGED && edit.chunk == 77 && !candidate);
    CHECK(mm_native_directory_is_empty_utf8(files.temporary_parent, &error, &scanning) == 1);
    CHECK(marcus_caption_catalog_save(list, -1, &list->defaults, "Lease", &source, &files,
                                     &edit.chunk, &candidate, &detail) == MARCUS_CAPTION_CATALOG_OK && candidate);
    edit.file = candidate;
    edit.scene = list->scene;
    edit.source = 42;
    host.context = &publication;
    CHECK(marcus_publish_scene_archive(NULL, &edit, &host) == MARCUS_SCENE_EDIT_FAILED &&
          !publication.journal && !publication.refreshed);
    publication.accept = 1;
    CHECK(marcus_publish_scene_archive(NULL, &edit, &host) == MARCUS_SCENE_EDIT_OK && publication.refreshed == 1);
    published = mm_movie_scene_archive_journal_find(marcus_scene_archive_owner_read(publication.journal), edit.scene);
    CHECK(published && published->file == candidate && published->chunk == edit.chunk);
    marcus_file_lease_release(candidate);
    candidate = NULL;
    CHECK(mm_native_path_is_regular_utf8(marcus_file_lease_path(published->file), &error) == 1);
    marcus_scene_archive_owner_release(publication.journal);
    publication.journal = NULL;
    CHECK(mm_native_directory_is_empty_utf8(files.temporary_parent, &error, &scanning) == 1);
    ok = 1;
failed:
    marcus_file_lease_release(candidate);
    marcus_scene_archive_owner_release(publication.journal);
    marcus_captions_destroy(list);
    mm_native_stage_close(workspace);
    return ok;
}

typedef struct ActorTrackPublication
{
    MarcusTrackJournalOwner *tracks;
    MarcusRangeJournalOwner *ranges;
    int calls, accept;
} ActorTrackPublication;

static int install_actor_track(void *context, MMU32 scene, MMU32 actor,
                               MarcusTrackJournalOwner *tracks, MarcusRangeJournalOwner *ranges)
{
    ActorTrackPublication *publication = context;
    ++publication->calls;
    if (!publication->accept || scene != 42 || actor != 73)
        return 0;
    marcus_track_owner_retain(tracks);
    marcus_range_owner_retain(ranges);
    publication->tracks = tracks;
    publication->ranges = ranges;
    return 1;
}

static int check_actor_track_lifetime(MarcusPlayer *player)
{
    int status, error, scanning, ok = 0;
    const MMPrivateArchiveProfile profile = marcus_archive_profile();
    MMNativeStage *workspace = mm_native_stage_open(NULL, "track-lease-test-", NULL, &status);
    MMPreviewTrackDraftArchive archive = {0};
    MarcusFileLease *candidate = NULL;
    MMPrivateArchive *file = NULL;
    MMMovieSourceIds sources = {0};
    const MMMovieSceneRange original_range = {42, 1, 5}, extended_range = {42, 1, 9};
    MarcusTrackJournalOwner *tracks = marcus_track_owner_create(NULL);
    MarcusRangeJournalOwner *ranges = marcus_range_owner_create(NULL);
    MMMovieActorTrackEdit edit = {0};
    ActorTrackPublication publication = {0};
    MarcusActorTrackHost host = {0};
    const MMMovieActorTrackEdit *installed;
    const MMMovieSceneRange *range;
    const char *directory;
    CHECK(workspace && status == MM_NATIVE_STAGE_OK && tracks && ranges && mm_movie_source_ids_init(&sources, NULL));
    CHECK(mm_movie_range_journal_set(marcus_range_owner_draft(ranges), &original_range));
    directory = mm_native_stage_directory(workspace);
    candidate = marcus_stage_actor_track("", &profile, &archive);
    CHECK(!candidate && !archive.path);
    candidate = marcus_stage_actor_track(directory, &profile, &archive);
    CHECK(candidate && archive.profile == &profile);
    file = mm_native_private_archive_open_utf8(archive.path, MM_PRIVATE_ARCHIVE_CREATE, archive.profile);
    CHECK(file && mm_private_archive_save(file, archive.creator));
    mm_private_archive_close(file);
    file = NULL;
    edit.scene = 42;
    edit.actor = 73;
    edit.file = candidate;
    edit.last = extended_range.last;
    host.context = &publication;
    host.commit = install_actor_track;
    host.tracks = marcus_track_owner_read(tracks);
    host.ranges = marcus_range_owner_read(ranges);
    CHECK(marcus_publish_actor_track(&sources, 1, &edit, &extended_range, &host) == MARCUS_TRACK_FAILED);
    CHECK(publication.calls == 1 && !publication.tracks && !publication.ranges);
    publication.accept = 1;
    CHECK(marcus_publish_actor_track(&sources, 1, &edit, &extended_range, &host) == MARCUS_TRACK_OK);
    CHECK(publication.calls == 2 && publication.tracks && publication.ranges);
    CHECK(!mm_movie_track_journal_find(host.tracks, edit.scene, edit.actor));
    range = mm_movie_range_journal_find(host.ranges, edit.scene);
    CHECK(range && range->last == original_range.last);
    range = mm_movie_range_journal_find(marcus_range_owner_read(publication.ranges), edit.scene);
    CHECK(range && range->last == extended_range.last);
    installed = mm_movie_track_journal_find(marcus_track_owner_read(publication.tracks), edit.scene, edit.actor);
    CHECK(installed && installed->file == candidate && installed->last == edit.last);
    marcus_file_lease_release(candidate);
    candidate = NULL;
    CHECK(mm_native_path_is_regular_utf8(marcus_file_lease_path(installed->file), &error) == 1);
    marcus_track_owner_release(publication.tracks);
    publication.tracks = NULL;
    CHECK(mm_native_directory_is_empty_utf8(directory, &error, &scanning) == 1);
    ok = 1;
failed:
    mm_private_archive_close(file);
    marcus_file_lease_release(candidate);
    marcus_track_owner_release(publication.tracks);
    marcus_range_owner_release(publication.ranges);
    marcus_track_owner_release(tracks);
    marcus_range_owner_release(ranges);
    mm_movie_source_ids_clear(&sources, NULL);
    mm_native_stage_close(workspace);
    return ok;
}

static int check_caption_target(MarcusPlayer *player)
{
    MarcusScene movies[2] = {{0}};
    MarcusSceneRows scenes = {0};
    MarcusCaptionList list = {0};
    MarcusCaptionEntry entry = {0};
    MarcusCaptionTarget target = {0};
    const MMU32 *hidden;
    int editing;
    movies[0].chunk = 13;
    movies[1].chunk = 29;
    scenes.storage.buffers[0].data = (unsigned char *)movies;
    scenes.count = 2;
    list.document = 5;
    list.scene = 13;
    list.entries = &entry;
    list.count = 1;
    CHECK(marcus_caption_catalog_current(&list, 5, &scenes, 0));
    CHECK(!marcus_caption_catalog_current(&list, 5, &scenes, 2));
    CHECK(!marcus_caption_catalog_current(&list, 5, &scenes, 1));
    CHECK(!marcus_caption_target_resolve(&target, 5, 0, &editing) && !editing);
    marcus_caption_target_set(&target, &list, 0, 5, &scenes, 0, 0);
    hidden = marcus_caption_target_resolve(&target, 5, 0, &editing);
    CHECK(hidden && *hidden == 0 && editing);
    CHECK(!marcus_caption_target_resolve(&target, 6, 0, &editing) && !editing);
    CHECK(!marcus_caption_target_resolve(&target, 5, 1, &editing) && !editing);
    marcus_caption_target_set(&target, &list, -1, 5, &scenes, 0, 1);
    CHECK(!marcus_caption_target_resolve(&target, 5, 0, &editing) && editing);
    marcus_caption_target_set(&target, &list, -1, 5, &scenes, 0, 0);
    CHECK(!marcus_caption_target_resolve(&target, 5, 0, &editing) && !editing);
    marcus_caption_target_set(&target, &list, 0, 5, &scenes, 0, 1);
    marcus_caption_target_set(&target, &list, 0, 6, &scenes, 0, 0);
    CHECK(!marcus_caption_target_resolve(&target, 5, 0, NULL));
    return 1;
failed:
    return 0;
}

typedef struct PlaybackSceneProbe
{
    MMPreviewCue actors[3], played[5];
    MMAudioCounter offsets[5];
    unsigned actor_count, played_count;
    int abort_actors;
} PlaybackSceneProbe;

static int playback_scene_actors(void *p, void *output, MMPreviewCueSink *append)
{
    PlaybackSceneProbe *probe = p;
    unsigned i;
    for (i = 0; i < probe->actor_count; ++i)
        if (append(output, probe->actors + i) <= 0 || probe->abort_actors)
            return 0;
    return 1;
}

static int playback_scene_play(void *p, const MMPreviewCue *cue, MMAudioCounter offset)
{
    PlaybackSceneProbe *probe = p;
    if (probe->played_count == sizeof(probe->played) / sizeof(*probe->played))
        return 0;
    probe->played[probe->played_count] = *cue;
    probe->offsets[probe->played_count++] = offset;
    return 1;
}

static int check_playback_scene(MarcusPlayer *player)
{
    MMPreviewSceneSound scene;
    PlaybackSceneProbe probe = {0};
    MMPreviewSceneSoundServices services;
    MMPolledFrameWait wait = {0};
    MMPreviewCue cue = {0};
    int ok = 0;
    services.context = &probe;
    services.actors = playback_scene_actors;
    services.play = playback_scene_play;
    mm_preview_scene_sound_init(&scene, NULL);
    cue.frame = 2;
    cue.style = MM_SCENE_EVENT_MIDI;
    cue.number = 10;
    cue.scene_type = 0x5343454eUL;
    cue.scene_number = 13;
    cue.child = 9;
    CHECK(mm_preview_scene_sound_cue(&scene, &cue) == 1);
    cue.number = 11;
    cue.queue = 1;
    CHECK(mm_preview_scene_sound_cue(&scene, &cue) == 1);
    cue.number = 12;
    cue.frame = 4;
    cue.style = 0;
    cue.queue = 0;
    CHECK(mm_preview_scene_sound_cue(&scene, &cue) == 1);
    CHECK(mm_preview_scene_sound_pause(&scene, 4, MM_PLAYBACK_WAIT_CLICK, 0) == 1);
    CHECK(mm_preview_scene_sound_pause(&scene, 4, MM_PLAYBACK_WAIT_TIME, 250) == 1);
    cue.actor_sound = 1;
    cue.actor = 22;
    cue.motion = 1;
    cue.number = 20;
    probe.actors[0] = cue;
    cue.motion = 0;
    cue.number = 21;
    probe.actors[1] = cue;
    cue.actor = 23;
    cue.motion = 1;
    cue.number = 22;
    probe.actors[2] = cue;
    probe.actor_count = 3;
    CHECK(mm_preview_scene_sound_enter(&scene, 4, 1, 6, &services, &wait));
    CHECK(probe.played_count == 5 && probe.played[0].number == 10 && probe.played[1].number == 11 &&
          probe.played[2].number == 12 && probe.played[3].number == 21 && probe.played[4].number == 22);
    CHECK(probe.offsets[0].low == 16000 && !probe.offsets[1].low && probe.played[1].queue &&
          probe.played[0].scene_number == 13 && probe.played[0].child == 9);
    CHECK(wait.kind == MM_PLAYBACK_WAIT_TIME && fabs(wait.milliseconds - 250000.0 / 60.0) < 1e-9);
    probe.played_count = 0;
    probe.abort_actors = 1;
    wait.kind = MM_PLAYBACK_WAIT_NONE;
    CHECK(!mm_preview_scene_sound_enter(&scene, 4, 0, 6, &services, &wait));
    CHECK(probe.played_count == 1 && probe.played[0].number == 12 && wait.kind == MM_PLAYBACK_WAIT_NONE);
    probe.played_count = probe.actor_count = 0;
    probe.abort_actors = 0;
    CHECK(mm_preview_scene_sound_enter(&scene, 4, 0, 6, &services, &wait));
    CHECK(probe.played_count == 1 && probe.played[0].number == 12 && wait.kind == MM_PLAYBACK_WAIT_TIME);
    mm_preview_scene_sound_clear(&scene);
    probe.played_count = 0;
    wait.kind = MM_PLAYBACK_WAIT_NONE;
    CHECK(mm_preview_scene_sound_enter(&scene, 4, 1, 6, &services, &wait));
    CHECK(!probe.played_count && wait.kind == MM_PLAYBACK_WAIT_NONE);
    ok = 1;
failed:
    mm_preview_scene_sound_clear(&scene);
    return ok;
}

static int check_saved_cameras(MarcusPlayer *player, const char *movie, const char *resources, const char *content)
{
    static const char suffix[] = ".camera.3mm";
    const size_t length = strlen(movie);
    char *path = malloc(length + sizeof(suffix));
    MarcusInfo info;
    int ok = 0;
    CHECK(path);
    memcpy(path, movie, length);
    memcpy(path + length, suffix, sizeof(suffix));
    CHECK(marcus_save_copy(player, path));
    CHECK(marcus_open(player, path, resources, content));
    CHECK(marcus_seek(player, 9) && marcus_info(player, &info) && info.camera == 1);
    CHECK(marcus_seek(player, 10) && marcus_info(player, &info) && info.camera == 0);
    CHECK(marcus_seek(player, 15) && marcus_info(player, &info) && info.camera == 1);
    ok = 1;
failed:
    free(path);
    return ok;
}

static int check_saved_scene_order(MarcusPlayer *player, const char *movie, const char *resources, const char *content,
                                   unsigned long background)
{
    static const char suffix[] = ".scene-edit.3mm";
    const size_t length = strlen(movie);
    char *path = malloc(length + sizeof(suffix));
    MarcusInfo original, staged, reopened;
    int ok = 0;
    CHECK(path);
    memcpy(path, movie, length);
    memcpy(path + length, suffix, sizeof(suffix));
    CHECK(marcus_info(player, &original) && marcus_add_scene(player, background, resources, content));
    CHECK(marcus_info(player, &staged) && staged.scene_count == original.scene_count + 1 &&
          staged.scene == original.scene_count && staged.first_frame == staged.last_frame);
    CHECK(marcus_save_copy(player, path) && marcus_undo(player));
    CHECK(marcus_info(player, &reopened) && reopened.scene_count == original.scene_count);
    CHECK(marcus_open(player, path, resources, content) && marcus_select_scene(player, staged.scene));
    CHECK(marcus_info(player, &reopened) && reopened.scene_count == staged.scene_count &&
          reopened.first_frame == staged.first_frame && reopened.last_frame == staged.last_frame);
    ok = 1;
failed:
    free(path);
    return ok;
}

int main(int argc, char **argv)
{
    MarcusPlayer *player, *other;
    MarcusMovieInput *input;
    MarcusInfo info;
    MarcusMovieTime movie_time;
    MarcusScene scene;
    MarcusBackground background;
    MarcusProp prop_asset;
    MarcusObject added_prop, second_prop;
    MarcusObject move_before, move_first, move_later, move_other;
    unsigned long move_document;
    MarcusObject first, later, prop, inactive;
    MarcusBounds first_bounds, bounds;
    MarcusAnimationInfo animation;
    MarcusActionSpan action_span;
    MarcusAnimationEvent animation_event;
    MarcusImage image, pick_image, thumbnail;
    MarcusCamera camera, moved;
    MarcusProjection authored, orbit, manual, flight, panned;
    MarcusProjection guide_projection;
    float guide_depth[2];
    const long frames[] = {1, 5, 10, 16, 25, 30, 1};
    unsigned char *pixels;
    size_t bytes;
    int index, scene_count, picked, pick_x, pick_y, x, y, hits, renderer, expected_pick, span_index, event_index,
        active, prop_count, object_count, added_index, second_index;
    if (argc != 9)
        return 2;
    player = marcus_create();
    other = NULL;
    input = NULL;
    pixels = NULL;
    CHECK(player);
    CHECK(check_live_document(player));
    CHECK(check_journal_owners(player));
    CHECK(check_scene_journal_owner(player));
    CHECK(check_membership_owner(player));
    CHECK(check_track_owner(player));
    CHECK(check_text_snapshot_lease(player));
    CHECK(check_scene_archive_snapshot_leases(player));
    CHECK(check_storyboard_snapshot_lease(player));
    CHECK(check_scene_range_draft(player));
    CHECK(check_scene_range_playback(player));
    CHECK(check_snapshot_view(player));
    CHECK(check_snapshot_position(player));
    CHECK(check_snapshot_lifetime(player));
    CHECK(check_snapshot_identity(player));
    CHECK(check_snapshot_object_match(player));
    CHECK(check_sound_sheet(player));
    CHECK(check_caption_runs(player));
    CHECK(check_caption_rasters(player));
    CHECK(check_caption_sample(player));
    CHECK(check_caption_faces(player));
    CHECK(check_caption_scene(player));
    CHECK(check_caption_paint(player));
    {
        const MMPrivateArchiveProfile profile = marcus_archive_profile();
#ifdef MAC
        CHECK(profile.swapped_unicode_encoding == MM_TEXT_UTF16_LE);
#else
        CHECK(profile.swapped_unicode_encoding == MM_TEXT_UTF16_BE);
#endif
    }
    CHECK(check_caption_list_admission(player));
    CHECK(check_caption_catalog(player));
    CHECK(check_caption_archive_lifetime(player));
    CHECK(check_actor_track_lifetime(player));
    CHECK(check_caption_target(player));
    CHECK(check_playback_scene(player));
    CHECK(!marcus_info(player, &info));
    CHECK(!marcus_movie_time(player, &movie_time) && movie_time.position_seconds == 0 &&
          movie_time.duration_seconds == 0);
    CHECK(!marcus_seek_time(player, 0));
    CHECK(!marcus_seek(player, 1));
    CHECK(!marcus_scene(player, -1, &scene));
    CHECK(!marcus_object_bounds(player, 0, &bounds) && !bounds.valid);
    CHECK(marcus_open(player, argv[1], argv[2], argv[3]));
    CHECK(marcus_info(player, &info));
    scene_count = info.scene_count;
    CHECK(info.scene_count == 2 && info.object_count == 4 && info.first_frame == 1 && info.last_frame == 30);
    CHECK(info.sound_count == 0 && info.sound_track_count == 0);
    CHECK(marcus_movie_time(player, &movie_time) && movie_time.position_seconds == 0 &&
          fabs(movie_time.duration_seconds - 10) < 1e-6);
    CHECK(marcus_scene(player, 0, &scene) && scene.first_frame == 1 && scene.last_frame == 30);
    CHECK(scene.transition == MARCUS_TRANSITION_CUT);
    CHECK(marcus_scene(player, 1, &scene) && scene.transition == MARCUS_TRANSITION_CUT);
    CHECK(!marcus_scene_thumbnail(player, -1, &thumbnail) && !thumbnail.rgba && !thumbnail.width);
    CHECK(marcus_scene_thumbnail(player, 0, &thumbnail));
    CHECK(thumbnail.rgba && thumbnail.width == 8 && thumbnail.height == 6 && thumbnail.pitch == 32);
    CHECK(thumbnail.rgba[3] == 255);
    CHECK(marcus_scene_thumbnail(player, 1, &thumbnail) && !thumbnail.rgba && !thumbnail.width);
    CHECK(marcus_info(player, &info) && info.scene == 0 && info.frame == 1);
    CHECK(marcus_object(player, 0, &first));
    CHECK(!strcmp(first.name, "Animated actor") && first.visible && !first.prop && first.has_lifetime);
    CHECK(marcus_object(player, 1, &prop) && prop.prop);
    CHECK(!marcus_object(player, -1, &later));
    CHECK(!marcus_object(player, 4, &later));
    CHECK(marcus_object_bounds(player, 0, &first_bounds) && first_bounds.valid);
    CHECK(marcus_object_bounds(player, 1, &bounds) && bounds.valid); /* Prop. */
    CHECK(marcus_object_bounds(player, 3, &bounds) && bounds.valid); /* 3D text. */
    CHECK(!marcus_object_bounds(player, -1, &bounds) && !bounds.valid);
    CHECK(!marcus_object_bounds(player, info.object_count, &bounds) && !bounds.valid);
    CHECK(!marcus_object_bounds(player, 0, NULL));
    for (index = 0; index < 24; ++index)
        CHECK(fabs(first_bounds.corners[index]) < 32767);
    CHECK(memcmp(first_bounds.corners, first_bounds.corners + 21, 3 * sizeof(float)));
    CHECK(marcus_render(player, 480, 360, 1, 0, 0, 1, &image));
    CHECK(image.width == 480 && image.height == 360 && image.pitch == 480 * 4 && image.rgba);
    CHECK(image.projection.valid && image.scene_camera.valid && image.scene_camera.vertical_fov > 0);
    CHECK(image.scene_camera.far_clip > image.scene_camera.near_clip && image.scene_camera.display_depth > 0);
    CHECK(matrices_match(&image.projection));
    authored = image.scene_camera;
    guide_depth[0] = authored.display_depth;
    bytes = (size_t)image.pitch * image.height;
    pixels = (unsigned char *)malloc(bytes);
    CHECK(pixels);
    memcpy(pixels, image.rgba, bytes);
    CHECK(marcus_animation_info(player, 0, &animation) && animation.span_count >= 1 && animation.event_count >= 5);
    CHECK(marcus_action_span(player, 0, 0, &action_span) && action_span.first_frame == 1 && action_span.name[0]);
    CHECK(action_span.action == first.action);
    hits = 0;
    for (index = 0; index < animation.event_count; ++index)
    {
        CHECK(marcus_animation_event(player, 0, index, &animation_event));
        if (animation_event.kind == MARCUS_ANIMATION_COSTUME)
        {
            CHECK(animation_event.frame == 8 || animation_event.frame == 20);
            ++hits;
        }
    }
    CHECK(hits == 2 && !memcmp(pixels, image.rgba, bytes));
    CHECK(marcus_info(player, &info) && info.frame == 1 && info.camera == 0);
    CHECK(!marcus_animation_info(player, -1, &animation));
    CHECK(!marcus_action_span(player, 0, -1, &action_span));
    CHECK(!marcus_animation_event(player, 0, -1, &animation_event));
    /* Picking uses visible faces in the rendered camera, retains object-list
     * identities, and does not invalidate pixels or alter the evaluated frame. */
    pick_image = image;
    pick_image.rgba = NULL;
    CHECK(marcus_pick(player, &pick_image, -1, 0, &picked) && picked == -1);
    CHECK(marcus_pick(player, &pick_image, image.width, 0, &picked) && picked == -1);
    hits = 0;
    pick_x = pick_y = -1;
    expected_pick = -1;
    for (y = 6; y < image.height; y += 18)
        for (x = 6; x < image.width; x += 18)
        {
            CHECK(marcus_pick(player, &pick_image, x, y, &picked));
            if (picked >= 0)
            {
                CHECK(marcus_object(player, picked, &later) && later.visible);
                CHECK(later.actor_id == picked); /* Fixture IDs follow object-list order. */
                ++hits;
                pick_x = x;
                pick_y = y;
                expected_pick = picked;
            }
        }
    CHECK(hits > 0 && pick_x >= 0);
    CHECK(!memcmp(pixels, image.rgba, bytes));
    CHECK(marcus_info(player, &info) && info.frame == 1 && info.camera == 0);
    for (renderer = MARCUS_RENDERER_BRENDER_COMPUTE; renderer < MARCUS_RENDERER_COUNT; ++renderer)
    {
        if (!marcus_set_renderer(player, renderer))
        {
            fprintf(stderr, "Skipping %s picking: %s\n", marcus_renderer_name(renderer), marcus_error(player));
            continue;
        }
        CHECK(marcus_render(player, 480, 360, 1, 0, 0, 1, &image));
        CHECK(marcus_pick(player, &image, pick_x, pick_y, &picked) && picked == expected_pick);
    }
    CHECK(marcus_set_renderer(player, MARCUS_RENDERER_BRENDER));
    CHECK(marcus_render(player, 480, 360, 0, 25, 12, 1, &image));
    CHECK(marcus_pick(player, &pick_image, pick_x, pick_y, &picked) && picked == expected_pick);
    CHECK(!marcus_pick(player, NULL, 0, 0, &picked) && picked == -1);
    CHECK(!marcus_pick(player, &pick_image, 0, 0, NULL));
    CHECK(marcus_seek(player, 10));
    CHECK(!marcus_pick(player, &pick_image, pick_x, pick_y, &picked) && picked == -1);
    CHECK(marcus_seek(player, 10) && marcus_object(player, 0, &later));
    CHECK(later.x != first.x || later.y != first.y || later.z != first.z || later.cel != first.cel);
    CHECK(marcus_object_bounds(player, 0, &bounds) && bounds.valid);
    CHECK(memcmp(first_bounds.corners, bounds.corners, sizeof(bounds.corners)));
    CHECK(marcus_render(player, 480, 360, 1, 0, 0, 1, &image));
    CHECK(image.scene_camera.display_depth == guide_depth[0]);
    CHECK(memcmp(pixels, image.rgba, bytes));
    CHECK(marcus_seek(player, 1));
    CHECK(marcus_object_bounds(player, 0, &bounds) && bounds.valid);
    CHECK(!memcmp(first_bounds.corners, bounds.corners, sizeof(bounds.corners)));
    CHECK(marcus_render(player, 480, 360, 1, 0, 0, 1, &image));
    CHECK(!memcmp(pixels, image.rgba, bytes));
    CHECK(!memcmp(authored.transform, image.scene_camera.transform, sizeof(authored.transform)));
    CHECK(marcus_seek(player, 16) && marcus_info(player, &info) && info.camera == 1);
    CHECK(marcus_movie_time(player, &movie_time) && fabs(movie_time.position_seconds - 2.5) < 1e-6);
    CHECK(marcus_render(player, 480, 360, 1, 0, 0, 1, &image));
    CHECK(image.scene_camera.valid &&
          (memcmp(authored.transform, image.scene_camera.transform, sizeof(authored.transform)) ||
           authored.vertical_fov != image.scene_camera.vertical_fov));
    guide_depth[1] = image.scene_camera.display_depth;
    CHECK(marcus_seek(player, 1));
    CHECK(marcus_render(player, 480, 360, 0, 25, 12, 1, &image));
    orbit = image.projection;
    for (index = 0; index < (int)(sizeof(frames) / sizeof(frames[0])); ++index)
    {
        CHECK(marcus_seek(player, frames[index]));
        CHECK(marcus_render(player, 480, 360, 0, 25, 12, 1, &image));
        CHECK(!memcmp(orbit.transform, image.projection.transform, sizeof(orbit.transform)));
        CHECK(image.projection.near_clip > 0 && image.projection.far_clip > image.projection.near_clip &&
              image.projection.far_clip <= 30000);
        CHECK(marcus_info(player, &info));
        CHECK(image.scene_camera.display_depth == guide_depth[info.camera]);
    }
    /* Rewinding restores the fitted interval as well as the camera pose. */
    CHECK(orbit.near_clip == image.projection.near_clip && orbit.far_clip == image.projection.far_clip);
    CHECK(marcus_render(player, 480, 360, 0, 65, 5, 1.5f, &image));
    manual = image.projection;
    CHECK(memcmp(orbit.transform, manual.transform, sizeof(orbit.transform)));
    CHECK(marcus_seek(player, 10) && marcus_render(player, 480, 360, 0, 65, 5, 1.5f, &image));
    CHECK(!memcmp(manual.transform, image.projection.transform, sizeof(manual.transform)));
    CHECK(marcus_pan_orbit(player, -0.1f, 0.15f, 65, 5, 1.5f));
    CHECK(marcus_render(player, 480, 360, 0, 65, 5, 1.5f, &image));
    panned = image.projection;
    CHECK(!memcmp(manual.transform, panned.transform, 9 * sizeof(float)));
    CHECK(memcmp(manual.transform + 9, panned.transform + 9, 3 * sizeof(float)));
    CHECK(panned.near_clip > 0 && panned.far_clip > panned.near_clip && panned.far_clip <= 30000);
    CHECK(marcus_seek(player, 25) && marcus_render(player, 480, 360, 0, 65, 5, 1.5f, &image));
    CHECK(!memcmp(panned.transform, image.projection.transform, sizeof(panned.transform)));
    CHECK(marcus_seek(player, 1));
    marcus_reset_framing(player);
    CHECK(!marcus_pan_orbit(player, 0.1f, 0, 25, 12, 1));
    CHECK(marcus_render(player, 480, 360, 0, 25, 12, 1, &image));
    CHECK(!memcmp(orbit.transform, image.projection.transform, sizeof(orbit.transform)));
    /* Selection orbit follows posed bounds while retaining orientation. */
    CHECK(!marcus_set_orbit_target(player, -2));
    CHECK(!marcus_set_orbit_target(player, info.object_count));
    CHECK(marcus_set_orbit_target(player, 0));
    CHECK(marcus_render(player, 480, 360, 0, 25, 12, 1, &image));
    CHECK(marcus_object_bounds(player, 0, &bounds) && orbit_centred(&image.projection, &bounds));
    CHECK(memcmp(orbit.transform + 9, image.projection.transform + 9, 3 * sizeof(float)));
    manual = image.projection;
    CHECK(marcus_seek(player, 10) && marcus_render(player, 480, 360, 0, 25, 12, 1, &image));
    CHECK(marcus_object_bounds(player, 0, &bounds) && orbit_centred(&image.projection, &bounds));
    CHECK(!memcmp(manual.transform, image.projection.transform, 9 * sizeof(float)));
    CHECK(memcmp(manual.transform + 9, image.projection.transform + 9, 3 * sizeof(float)));
    CHECK(marcus_set_orbit_target(player, 1));
    CHECK(marcus_render(player, 480, 360, 0, 65, 5, 1, &image));
    CHECK(marcus_object_bounds(player, 1, &bounds) && orbit_centred(&image.projection, &bounds));
    CHECK(marcus_seek(player, 1) && marcus_set_orbit_target(player, -1));
    CHECK(marcus_render(player, 480, 360, 0, 25, 12, 1, &image));
    CHECK(!memcmp(orbit.transform, image.projection.transform, sizeof(orbit.transform)));
    CHECK(marcus_seek(player, 1) && marcus_render(player, 480, 360, 0, 25, 12, 1, &image));
    camera = image.camera;
    CHECK(camera.move_speed > 0);
    CHECK(marcus_render_fly(player, 480, 360, &camera, &image));
    CHECK(fabs(image.camera.x - camera.x) < 0.001 && fabs(image.camera.z - camera.z) < 0.001);
    flight = image.projection;
    memcpy(pixels, image.rgba, bytes);
    moved = camera;
    moved.x += camera.move_speed * 0.5f;
    CHECK(marcus_render_fly(player, 480, 360, &moved, &image));
    CHECK(memcmp(pixels, image.rgba, bytes));
    moved = camera;
    moved.yaw += 20;
    CHECK(marcus_render_fly(player, 480, 360, &moved, &image));
    CHECK(memcmp(pixels, image.rgba, bytes));
    CHECK(marcus_render_fly(player, 480, 360, &camera, &image));
    CHECK(!memcmp(pixels, image.rgba, bytes));
    CHECK(marcus_render_fly(player, 480, 360, &image.camera, &image));
    CHECK(!memcmp(pixels, image.rgba, bytes));
    CHECK(marcus_seek(player, 10));
    CHECK(marcus_render_fly(player, 480, 360, &camera, &image));
    CHECK(fabs(image.camera.x - camera.x) < 0.001 && fabs(image.camera.z - camera.z) < 0.001);
    CHECK(image.projection.near_clip > 0 && image.projection.far_clip > image.projection.near_clip &&
          image.projection.far_clip <= 30000);
    CHECK(image.scene_camera.display_depth == guide_depth[0]);
    CHECK(marcus_seek(player, 20) && marcus_render_fly(player, 480, 360, &camera, &image));
    CHECK(image.projection.near_clip > 0 && image.projection.far_clip > image.projection.near_clip &&
          image.projection.far_clip <= 30000);
    CHECK(image.scene_camera.display_depth == guide_depth[1]);
    CHECK(marcus_seek(player, 1));
    CHECK(marcus_render_fly(player, 480, 360, &camera, &image));
    CHECK(flight.near_clip == image.projection.near_clip && flight.far_clip == image.projection.far_clip);
    /* Both views share a frame, but moving the work camera must not alter the
     * movie camera, its pixels, or the authored camera selection. */
    CHECK(marcus_render(player, 480, 360, 1, 0, 0, 1, &image));
    memcpy(pixels, image.rgba, bytes);
    authored = image.scene_camera;
    moved = camera;
    moved.x += camera.move_speed;
    moved.yaw += 25;
    CHECK(marcus_render_fly(player, 480, 360, &moved, &image));
    CHECK(marcus_info(player, &info) && info.frame == 1 && info.camera == 0);
    CHECK(marcus_render(player, 480, 360, 1, 0, 0, 1, &image));
    CHECK(!memcmp(pixels, image.rgba, bytes));
    CHECK(!memcmp(authored.transform, image.scene_camera.transform, sizeof(authored.transform)));
    /* Reset inspection to the shot, preserving its pose and lens instead of
     * fitting all actor bounds. Orbit and Fly must start at that same pose. */
    CHECK(marcus_match_camera(player, 480, 360, &camera));
    CHECK(fabs(camera.x - authored.transform[9]) < .001);
    CHECK(fabs(camera.y - authored.transform[10]) < .001);
    CHECK(fabs(camera.z - authored.transform[11]) < .001);
    CHECK(marcus_render(player, 480, 360, 0, camera.yaw, camera.pitch, 1, &image));
    manual = image.projection;
    for (index = 0; index < 12; ++index)
        CHECK(fabs(manual.transform[index] - authored.transform[index]) < .02);
    CHECK(manual.near_clip > 0 && manual.far_clip > manual.near_clip && manual.far_clip <= 30000);
    CHECK(fabs(manual.vertical_fov - 2 * atan(tan(authored.vertical_fov * .00872664626) *
               (authored.aspect > 4.0 / 3 ? authored.aspect / (4.0 / 3) : 1)) * 57.2957795) < .02);
    CHECK(marcus_render_fly(player, 480, 360, &camera, &image));
    for (index = 0; index < 12; ++index)
        CHECK(fabs(manual.transform[index] - image.projection.transform[index]) < .02);
    CHECK(fabs(manual.vertical_fov - image.projection.vertical_fov) < .001);
    hits = 0;
    for (y = 12; y < image.height; y += 24)
        for (x = 12; x < image.width; x += 24)
        {
            CHECK(marcus_pick(player, &image, x, y, &picked));
            if (picked >= 0)
            {
                CHECK(marcus_object(player, picked, &later) && later.visible);
                ++hits;
            }
        }
    CHECK(hits > 0); /* Fly uses its rendered pose rather than the movie's projection. */
    moved = camera;
    moved.x += 5;
    CHECK(marcus_render_fly(player, 480, 360, &moved, &image));
    CHECK(marcus_info(player, &info) && info.frame == 1 && info.camera == 0);
    CHECK(marcus_match_camera(player, 480, 360, &camera));
    CHECK(fabs(camera.x - authored.transform[9]) < .001);
    CHECK(!marcus_match_camera(player, 1, 1, &camera));
    CHECK(!marcus_match_camera(player, 480, 360, NULL));
    CHECK(marcus_seek(player, 20) && marcus_render(player, 480, 360, 1, 0, 0, 1, &image));
    authored = image.scene_camera;
    CHECK(marcus_match_camera(player, 480, 360, &camera));
    CHECK(marcus_render_fly(player, 480, 360, &camera, &image));
    for (index = 0; index < 12; ++index)
        CHECK(fabs(image.projection.transform[index] - authored.transform[index]) < .02);
    CHECK(marcus_render(player, 480, 360, 0, camera.yaw, camera.pitch, 1, &image));
    manual = image.projection;
    CHECK(marcus_pan_orbit(player, .1f, .1f, camera.yaw, camera.pitch, 1));
    CHECK(marcus_render(player, 480, 360, 0, camera.yaw, camera.pitch, 1, &image));
    CHECK(!memcmp(manual.transform, image.projection.transform, 9 * sizeof(float)));
    CHECK(memcmp(manual.transform + 9, image.projection.transform + 9, 3 * sizeof(float)));
    CHECK(marcus_seek(player, 1));
    marcus_reset_framing(player);
    moved = camera;
    moved.x = 40000;
    CHECK(!marcus_render_fly(player, 480, 360, &moved, &image) && !image.rgba);
    CHECK(!marcus_render_fly(player, 480, 360, NULL, &image) && !image.rgba);
    CHECK(!marcus_seek(player, 31) && marcus_info(player, &info) && info.frame == 1);
    CHECK(!marcus_select_scene(player, -1) && marcus_info(player, &info));
    CHECK(!marcus_select_scene(player, scene_count) && marcus_info(player, &info));
    CHECK(!marcus_open(player, "nonexistent-marcus-movie.3mm", argv[2], argv[3]));
    CHECK(marcus_info(player, &info) && info.scene_count == 2 && info.frame == 1);
    other = marcus_create();
    CHECK(other && !marcus_open(other, argv[1], argv[2], argv[3]));
    marcus_destroy(other);
    other = NULL;
    for (index = 0; index < scene_count; ++index)
    {
        CHECK(marcus_select_scene(player, index));
        CHECK(marcus_info(player, &info) && info.scene == index);
        CHECK(marcus_seek(player, info.last_frame));
        CHECK(marcus_render(player, 480, 360, 0, 25, 12, 1, &image));
    }
    CHECK(!marcus_render(player, 1, 1, 0, 0, 0, 1, &image) && !image.rgba);
    CHECK(marcus_open(player, argv[8], argv[2], argv[3]));
    CHECK(marcus_scene(player, 0, &scene) && scene.transition == MARCUS_TRANSITION_DISSOLVE);
    CHECK(marcus_scene(player, 1, &scene) && scene.transition == MARCUS_TRANSITION_CUT);
    CHECK(marcus_info(player, &info) && info.scene == 0 && info.frame == 1);
    marcus_destroy(player);
    player = marcus_create();
    CHECK(marcus_open(player, argv[1], argv[2], argv[3]));
    CHECK(marcus_render(player, 480, 360, 1, 0, 0, 1, &pick_image));
    CHECK(marcus_open(player, argv[5], argv[2], argv[3]));
    CHECK(!marcus_pick(player, &pick_image, 240, 180, &picked) && picked == -1);
    CHECK(marcus_info(player, &info) && info.scene_count == 2 && info.object_count == 4);
    CHECK(marcus_render(player, 480, 360, 1, 0, 0, 1, &image));
    input = marcus_input_create();
    CHECK(input && marcus_input_open(input, argv[6]) && marcus_input_count(input) == 2);
    CHECK(!marcus_open(player, argv[6], argv[2], argv[3]));
    CHECK(marcus_info(player, &info) && info.object_count == 4);
    CHECK(marcus_open_input(player, input, 1, argv[2], argv[3]));
    marcus_input_destroy(input);
    input = NULL;
    CHECK(marcus_render(player, 480, 360, 1, 0, 0, 1, &image));
    CHECK(marcus_info(player, &info) && info.object_count == 5);
    CHECK(marcus_open(player, argv[4], argv[2], argv[3]));
    CHECK(marcus_movie_time(player, &movie_time) && movie_time.position_seconds == 0 &&
          fabs(movie_time.duration_seconds - 20.0 / 6) < 1e-6);
    CHECK(marcus_object(player, 4, &inactive) && !inactive.visible && !inactive.has_lifetime);
    CHECK(marcus_object_bounds(player, 4, &bounds) && !bounds.valid);
    CHECK(marcus_animation_info(player, 4, &animation) && !animation.span_count && !animation.event_count);
    {
        MarcusObject dormant;
        CHECK(marcus_match_camera(player, 480, 360, &camera));
        camera.x += 1.0f;
        CHECK(marcus_render_fly(player, 480, 360, &camera, &image) && marcus_copy_to_camera(player, &image));
        CHECK(marcus_object(player, 4, &dormant) && dormant.chunk == inactive.chunk &&
              dormant.actor_id == inactive.actor_id && !dormant.visible && !dormant.has_lifetime);
        CHECK(marcus_undo(player));
    }
    CHECK(marcus_object(player, 1, &prop) && prop.last_frame > 10);
    CHECK(marcus_render(player, 480, 960, 1, 0, 0, 1, &image));
    CHECK(marcus_pick(player, &image, 240, 0, &picked) && picked == -1); /* Letterbox. */
    CHECK(marcus_select_scene(player, 1));
    CHECK(marcus_render(player, 480, 360, 1, 0, 0, 1, &image));
    CHECK(marcus_pick(player, &image, 240, 180, &picked) && picked == -1);
    CHECK(marcus_match_camera(player, 480, 360, &camera));
    CHECK(marcus_render_fly(player, 480, 360, &camera, &image));
    CHECK(marcus_pick(player, &image, 240, 180, &picked) && picked == -1); /* Scenery is not an actor. */
    CHECK(marcus_open(player, argv[7], argv[2], argv[3]));
    CHECK(marcus_animation_info(player, 1, &animation) && animation.event_count == 17);
    CHECK(marcus_animation_event(player, 1, 3, &animation_event) && animation_event.kind == MARCUS_ANIMATION_FREEZE &&
          animation_event.frame == 4);
    CHECK(marcus_animation_event(player, 1, 7, &animation_event) && animation_event.kind == MARCUS_ANIMATION_STEP &&
          animation_event.frame == 11);
    CHECK(marcus_animation_event(player, 1, 8, &animation_event) && animation_event.kind == MARCUS_ANIMATION_ROTATION &&
          animation_event.frame == 12);
    CHECK(marcus_animation_event(player, 1, 9, &animation_event) && animation_event.kind == MARCUS_ANIMATION_STEP &&
          animation_event.frame == 13);
    CHECK(marcus_animation_event(player, 1, 16, &animation_event) && animation_event.kind == MARCUS_ANIMATION_COSTUME &&
          animation_event.frame == 23);
    for (index = 1; index <= 30; ++index)
    {
        CHECK(marcus_seek(player, index) && marcus_object(player, 1, &prop));
        active = 0;
        for (span_index = 0; span_index < animation.span_count; ++span_index)
        {
            CHECK(marcus_action_span(player, 1, span_index, &action_span));
            if (index >= action_span.first_frame && index < action_span.end_frame)
            {
                ++active;
                CHECK(prop.visible && prop.action == action_span.action);
                CHECK(action_span.frozen == (index >= 4 && index < 6));
            }
        }
        CHECK(active == (prop.visible ? 1 : 0));
        CHECK(prop.visible == (index < 17 || index >= 22));
    }
    CHECK(marcus_seek(player, 1) && marcus_object(player, 1, &first));
    CHECK(marcus_animation_info(player, 1, &animation) && animation.event_count == 17);
    event_index = animation.event_count;
    CHECK(marcus_select_scene(player, 1));
    CHECK(marcus_animation_info(player, 1, &animation) && animation.event_count == event_index);
    /* Scene creation uses a private copy, retains existing scenes and supports
     * both reload and a fresh empty movie. No application UI is involved. */
    CHECK(marcus_background_count(player, argv[3]) > 0);
    CHECK(marcus_background(player, 0, &background));
    CHECK(!marcus_background(player, -1, &background));
    CHECK(marcus_info(player, &info));
    scene_count = info.scene_count;
    CHECK(!marcus_add_scene(player, 0xffffffffUL, argv[2], argv[3]));
    CHECK(marcus_info(player, &info) && info.scene_count == scene_count);
    CHECK(marcus_add_scene(player, background.chunk, argv[2], argv[3]));
    CHECK(marcus_info(player, &info) && info.scene_count == scene_count + 1 && info.scene == scene_count &&
          info.first_frame == 1 && info.last_frame == 1 && info.object_count == 0 && info.sound_count == 0);
    CHECK(marcus_render(player, 480, 270, 1, 0, 0, 1, &image) && image.rgba);
    CHECK(marcus_reload(player, argv[2], argv[3]));
    CHECK(marcus_info(player, &info) && info.scene_count == scene_count + 1 && info.scene == scene_count);
    CHECK(marcus_select_scene(player, 0) && marcus_object(player, 1, &first));
    CHECK(marcus_add_scene(player, background.chunk, argv[2], argv[3]));
    CHECK(marcus_info(player, &info) && info.scene_count == scene_count + 2 && info.scene == scene_count + 1);
    CHECK(marcus_open(player, argv[7], argv[2], argv[3]));
    CHECK(marcus_info(player, &info) && info.scene_count == scene_count);
    CHECK(marcus_open(player, argv[5], argv[2], argv[3]));
    CHECK(marcus_add_scene(player, background.chunk, argv[2], argv[3]));
    CHECK(marcus_info(player, &info) && info.scene_count == scene_count + 1);
    CHECK(marcus_open(player, argv[5], argv[2], argv[3]));
    CHECK(marcus_info(player, &info) && info.scene_count == scene_count);
    CHECK(marcus_open(player, argv[4], argv[2], argv[3]));
    CHECK(marcus_add_scene(player, background.chunk, argv[2], argv[3]));
    CHECK(marcus_info(player, &info) && info.scene_count == scene_count + 1);
    CHECK(marcus_select_scene(player, 0) && marcus_render(player, 480, 270, 1, 0, 0, 1, &image));
    marcus_destroy(player);
    player = marcus_create();
    CHECK(player && marcus_add_scene(player, background.chunk, argv[2], argv[3]));
    CHECK(marcus_info(player, &info) && info.scene_count == 1 && info.frame == 1 && info.object_count == 0);
    CHECK(marcus_render(player, 480, 270, 1, 0, 0, 1, &image) && image.rgba);
    CHECK(marcus_movie_time(player, &movie_time) && fabs(movie_time.duration_seconds - 1.0 / 6) < 1e-6);
    /* Whole-track prop translation, transient cancellation, bounds, persistence,
     * view retention and copy-on-write isolation of a shared ACTR between scenes. */
    CHECK(marcus_open(player, argv[1], argv[2], argv[3]) && marcus_seek(player, 1));
    CHECK(marcus_object(player, 1, &move_first));
    CHECK(marcus_seek(player, 20) && marcus_object(player, 1, &move_later));
    CHECK(marcus_select_scene(player, 1) && marcus_seek(player, 10) && marcus_object(player, 1, &move_other));
    CHECK(marcus_select_scene(player, 0) && marcus_seek(player, 10) && marcus_object(player, 1, &move_before));
    move_document = marcus_document(player);
    CHECK(!marcus_preview_prop_position(player, 0, 0, 0, 0)); /* Actors. */
    CHECK(!marcus_preview_prop_position(player, 3, 0, 0, 0)); /* 3D text. */
    CHECK(!marcus_move_prop(player, -1, 0, 0, 0));
    CHECK(!marcus_move_prop(player, 1, 1e30f, 0, 0));
    CHECK(!marcus_preview_prop_position(player, 1, (float)HUGE_VAL, 0, 0));
    CHECK(marcus_object_bounds(player, 1, &first_bounds));
    CHECK(marcus_preview_prop_position(player, 1, move_before.x + 3.5f, move_before.y - 2.25f, move_before.z + 5.125f));
    CHECK(marcus_object(player, 1, &later) && fabs(later.x - move_before.x - 3.5) < .0001 &&
          fabs(later.y - move_before.y + 2.25) < .0001 && fabs(later.z - move_before.z - 5.125) < .0001);
    CHECK(marcus_document(player) == move_document && marcus_object_bounds(player, 1, &bounds));
    for (index = 0; index < 8; ++index)
        CHECK(fabs(bounds.corners[index * 3] - first_bounds.corners[index * 3] - 3.5) < .001 &&
              fabs(bounds.corners[index * 3 + 1] - first_bounds.corners[index * 3 + 1] + 2.25) < .001 &&
              fabs(bounds.corners[index * 3 + 2] - first_bounds.corners[index * 3 + 2] - 5.125) < .001);
    CHECK(marcus_preview_prop_position(player, 1, move_before.x, move_before.y, move_before.z));
    CHECK(marcus_object(player, 1, &later) && fabs(later.x - move_before.x) < .0001);
    CHECK(marcus_preview_prop_position(player, 1, move_before.x + 7, move_before.y, move_before.z));
    CHECK(marcus_seek(player, 10) && marcus_object(player, 1, &later) && fabs(later.x - move_before.x) < .0001);
    CHECK(marcus_match_camera(player, 480, 270, &camera));
    CHECK(marcus_render(player, 480, 270, 0, 25, -10, 1.2f, &image));
    CHECK(marcus_pan_orbit(player, .1f, -.2f, 25, -10, 1.2f));
    CHECK(marcus_render(player, 480, 270, 0, 25, -10, 1.2f, &image));
    panned = image.projection;
    CHECK(matrices_match(&panned));
    manual = panned;
    manual.orthographic = 1;
    manual.ortho_height = 25;
    CHECK(matrices_match(&manual));
    manual.transform[0] = manual.transform[1] = manual.transform[2] = 0;
    CHECK(!matrices_match(&manual));
    CHECK(marcus_move_prop(player, 1, move_before.x + 3.5f, move_before.y - 2.25f, move_before.z + 5.125f));
    CHECK(marcus_document(player) != move_document && marcus_info(player, &info) && info.scene == 0 && info.frame == 10);
    CHECK(marcus_object(player, 1, &later) && later.actor_id == move_before.actor_id && later.chunk == move_before.chunk &&
          later.action == move_before.action && later.cel == move_before.cel && later.first_frame == move_before.first_frame &&
          later.last_frame == move_before.last_frame);
    CHECK(marcus_render(player, 480, 270, 0, 25, -10, 1.2f, &image));
    for (index = 0; index < 12; ++index) CHECK(fabs(image.projection.transform[index] - panned.transform[index]) < .001);
    CHECK(image.projection.vertical_fov == panned.vertical_fov);
    CHECK(marcus_scene_thumbnail(player, 0, &thumbnail) && !thumbnail.rgba);
    CHECK(marcus_seek(player, 1) && marcus_object(player, 1, &later) &&
          fabs(later.x - move_first.x - 3.5) < .0001 && fabs(later.y - move_first.y + 2.25) < .0001 &&
          fabs(later.z - move_first.z - 5.125) < .0001 && later.action == move_first.action && later.cel == move_first.cel);
    CHECK(marcus_seek(player, 20) && marcus_object(player, 1, &later) &&
          fabs(later.x - move_later.x - 3.5) < .0001 && fabs(later.y - move_later.y + 2.25) < .0001 &&
          fabs(later.z - move_later.z - 5.125) < .0001 && later.action == move_later.action && later.cel == move_later.cel);
    CHECK(marcus_select_scene(player, 1) && marcus_seek(player, 10) && marcus_object(player, 1, &later) &&
          later.chunk == move_other.chunk && later.x == move_other.x && later.y == move_other.y && later.z == move_other.z);
    CHECK(marcus_select_scene(player, 0) && marcus_reload(player, argv[2], argv[3]) && marcus_seek(player, 10));
    CHECK(marcus_object(player, 1, &later) && fabs(later.x - move_before.x - 3.5) < .0001);
    /* Camera thumbnails are isolated from the live render. Authored camera
     * changes replace same-frame choices and preserve later cuts. */
    CHECK(marcus_open(player, argv[1], argv[2], argv[3]) && marcus_seek(player, 10));
    CHECK(marcus_info(player, &info) && info.camera == 0 && info.camera_count >= 2);
    CHECK(marcus_render(player, 160, 120, 1, 0, 0, 1, &image));
    free(pixels);
    bytes = (size_t)image.pitch * image.height;
    pixels = (unsigned char *)malloc(bytes);
    CHECK(pixels);
    memcpy(pixels, image.rgba, bytes);
    CHECK(marcus_camera_thumbnail(player, 1, &thumbnail) && thumbnail.width == 160 && thumbnail.rgba);
    for (index = 0; index < (int)info.camera_count; ++index)
    {
        CHECK(marcus_camera_projection(player, (unsigned long)index, &guide_projection) && guide_projection.valid);
        CHECK(marcus_camera_thumbnail(player, (unsigned long)index, &thumbnail));
        CHECK(!memcmp(guide_projection.transform, thumbnail.scene_camera.transform, sizeof(guide_projection.transform)));
        CHECK(guide_projection.vertical_fov == thumbnail.scene_camera.vertical_fov &&
              guide_projection.aspect == thumbnail.scene_camera.aspect &&
              guide_projection.near_clip == thumbnail.scene_camera.near_clip &&
              guide_projection.far_clip == thumbnail.scene_camera.far_clip && guide_projection.display_depth == 10);
    }
    CHECK(!marcus_camera_projection(player, info.camera_count, &guide_projection) && !guide_projection.valid);
    CHECK(marcus_info(player, &info) && info.frame == 10 && info.camera == 0);
    CHECK(!memcmp(pixels, image.rgba, bytes));
    CHECK(!marcus_set_scene_camera(player, info.camera_count));
    CHECK(marcus_info(player, &info) && info.frame == 10 && info.camera == 0);
    CHECK(marcus_set_scene_camera(player, 1));
    CHECK(marcus_info(player, &info) && info.scene == 0 && info.frame == 10 && info.camera == 1);
    CHECK(marcus_scene_thumbnail(player, 0, &thumbnail) && thumbnail.rgba); /* First frame is unchanged. */
    CHECK(marcus_reload(player, argv[2], argv[3]) && marcus_seek(player, 10));
    CHECK(marcus_info(player, &info) && info.camera == 1);
    CHECK(marcus_seek(player, 9) && marcus_info(player, &info) && info.camera == 0);
    CHECK(marcus_seek(player, 10) && marcus_set_scene_camera(player, 0));
    CHECK(marcus_seek(player, 14) && marcus_info(player, &info) && info.camera == 0);
    CHECK(marcus_seek(player, 15) && marcus_info(player, &info) && info.camera == 1);
    CHECK(marcus_seek(player, 1) && marcus_set_scene_camera(player, 1));
    CHECK(marcus_scene_thumbnail(player, 0, &thumbnail) && !thumbnail.rgba); /* Stale saved preview removed. */
    CHECK(marcus_select_scene(player, 1) && marcus_select_scene(player, 0));
    CHECK(marcus_info(player, &info) && info.camera == 1);
    CHECK(check_saved_cameras(player, argv[1], argv[2], argv[3]));
    CHECK(marcus_open(player, argv[1], argv[2], argv[3]) && marcus_seek(player, 10));
    CHECK(marcus_info(player, &info) && info.camera == 0);
    prop_count = marcus_prop_count(player, argv[3]);
    CHECK(prop_count > 0 && marcus_prop(player, 0, &prop_asset));
    CHECK(!marcus_prop(player, -1, &prop_asset));
    for (index = 0; index < prop_count; ++index)
    {
        CHECK(marcus_prop(player, index, &prop_asset));
        if (prop_asset.chunk == 0x1020) break;
    }
    CHECK(index < prop_count);
    CHECK(marcus_info(player, &info));
    object_count = info.object_count;
    CHECK(marcus_add_prop(player, 0xffffffffUL) < 0);
    CHECK(marcus_info(player, &info) && info.object_count == object_count && info.frame == 10);
    added_index = marcus_add_prop(player, prop_asset.chunk);
    CHECK(added_index >= 0 && marcus_info(player, &info) && info.object_count == object_count + 1 && info.frame == 10);
    CHECK(marcus_object(player, added_index, &added_prop) && added_prop.prop && !added_prop.text && added_prop.visible &&
          added_prop.first_frame == 10 && added_prop.last_frame == 30 && !strcmp(added_prop.name, prop_asset.name));
    CHECK(marcus_object_bounds(player, added_index, &bounds) && bounds.valid);
    CHECK(marcus_seek(player, 9) && marcus_object(player, added_index, &later) && !later.visible);
    CHECK(!marcus_move_prop(player, added_index, 0, 0, 0));
    CHECK(marcus_seek(player, 20) && marcus_object(player, added_index, &later) && later.visible &&
          fabs(later.x - added_prop.x) < 1e-4 && fabs(later.y - added_prop.y) < 1e-4 && fabs(later.z - added_prop.z) < 1e-4);
    second_index = marcus_add_prop(player, prop_asset.chunk);
    CHECK(second_index >= 0 && marcus_object(player, second_index, &second_prop) && second_prop.actor_id != added_prop.actor_id &&
          second_prop.first_frame == 20 && second_prop.visible);
    CHECK(marcus_render(player, 480, 270, 1, 0, 0, 1, &image));
    CHECK(marcus_reload(player, argv[2], argv[3]) && marcus_seek(player, 20));
    CHECK(marcus_object(player, added_index, &later) && later.actor_id == added_prop.actor_id && later.visible);
    CHECK(marcus_select_scene(player, 1) && marcus_info(player, &info) && info.object_count == object_count);
    CHECK(marcus_open(player, argv[5], argv[2], argv[3]) && marcus_seek(player, 10));
    CHECK(marcus_add_prop(player, prop_asset.chunk) >= 0 && marcus_render(player, 480, 270, 1, 0, 0, 1, &image));
    CHECK(marcus_open(player, argv[5], argv[2], argv[3]) && marcus_info(player, &info) && info.object_count == object_count);
    marcus_destroy(player);
    player = marcus_create();
    CHECK(player && marcus_add_scene(player, background.chunk, argv[2], argv[3]));
    added_index = marcus_add_prop(player, prop_asset.chunk);
    CHECK(added_index == 0 && marcus_object(player, added_index, &later) && later.prop && later.visible);
    CHECK(marcus_render(player, 480, 270, 1, 0, 0, 1, &image));
    /* Undo retains private leases, including ZIP members, and records completed
     * edits only. Each call restores the scene/frame where the edit began. */
    CHECK(marcus_can_undo(player) && marcus_modified(player));
    CHECK(marcus_undo(player) && marcus_info(player, &info) && info.object_count == 0 && info.scene_count == 1);
    CHECK(marcus_undo(player) && !marcus_info(player, &info) && !marcus_can_undo(player) && !marcus_modified(player));
    CHECK(!marcus_undo(player));
    CHECK(marcus_add_scene(player, background.chunk, argv[2], argv[3]) && marcus_undo(player));
    CHECK(!marcus_info(player, &info) && !marcus_can_undo(player));
    CHECK(marcus_add_scene(player, background.chunk, argv[2], argv[3]));
    CHECK(marcus_add_scene(player, background.chunk, argv[2], argv[3]));
    CHECK(marcus_add_frame(player, -1) && marcus_set_scene_camera(player, 1));
    CHECK(marcus_add_prop(player, prop_asset.chunk) == 0);
    CHECK(marcus_select_scene(player, 0) && marcus_info(player, &info) && info.object_count == 0);
    CHECK(marcus_select_scene(player, 1) && marcus_info(player, &info) && info.object_count == 1 &&
          info.first_frame == 0 && info.frame == 0 && info.camera == 1);
    CHECK(marcus_object(player, 0, &later) && later.prop && later.visible);
    CHECK(marcus_open(player, argv[1], argv[2], argv[3]) && marcus_seek(player, 10));
    CHECK(!marcus_can_undo(player) && !marcus_modified(player));
    CHECK(marcus_object(player, 1, &move_before));
    CHECK(marcus_render(player, 160, 90, 1, 0, 0, 1, &image));
    free(pixels);
    bytes = (size_t)image.pitch * image.height;
    pixels = (unsigned char *)malloc(bytes);
    CHECK(pixels);
    memcpy(pixels, image.rgba, bytes);
    CHECK(marcus_preview_prop_position(player, 1, move_before.x + 2, move_before.y, move_before.z));
    CHECK(!marcus_can_undo(player) && !marcus_modified(player));
    CHECK(marcus_preview_prop_position(player, 1, move_before.x, move_before.y, move_before.z));
    CHECK(marcus_move_prop(player, 1, move_before.x, move_before.y, move_before.z));
    CHECK(marcus_add_prop(player, 0xffffffffUL) < 0 && !marcus_can_undo(player));
    CHECK(marcus_match_camera(player, 480, 270, &camera));
    CHECK(marcus_render(player, 480, 270, 0, 25, -10, 1.2f, &image));
    panned = image.projection;
    CHECK(marcus_move_prop(player, 1, move_before.x + 3, move_before.y, move_before.z));
    CHECK(marcus_move_prop(player, 1, move_before.x + 8, move_before.y, move_before.z));
    CHECK(marcus_can_undo(player) && marcus_modified(player));
    CHECK(marcus_undo(player) && marcus_info(player, &info) && info.frame == 10 && info.scene == 0);
    CHECK(marcus_object(player, 1, &later) && fabs(later.x - move_before.x - 3) < .0001);
    CHECK(marcus_render(player, 480, 270, 0, 25, -10, 1.2f, &image));
    for (index = 0; index < 12; ++index) CHECK(fabs(image.projection.transform[index] - panned.transform[index]) < .001);
    CHECK(marcus_modified(player) && marcus_can_undo(player));
    {
        const char *missing_content = "nonexistent-marcus-open-content";
        const unsigned long document = marcus_document(player);
        unsigned char prior[160 * 90 * 4];
        CHECK(marcus_render(player, 160, 90, 0, 25, -10, 1.2f, &image) && image.pitch == 160 * 4);
        memcpy(prior, image.rgba, sizeof(prior));
        /* Both attempts reach admission with valid resource and movie archives. */
        CHECK(!marcus_open(player, argv[1], argv[2], missing_content));
        CHECK(!marcus_reload(player, argv[2], missing_content));
        CHECK(marcus_document(player) == document && marcus_modified(player) && marcus_can_undo(player));
        CHECK(marcus_info(player, &info) && info.scene == 0 && info.frame == 10);
        CHECK(marcus_object(player, 1, &later) && fabs(later.x - move_before.x - 3) < .0001);
        CHECK(marcus_render(player, 160, 90, 0, 25, -10, 1.2f, &image) && !memcmp(prior, image.rgba, sizeof(prior)));
    }
    CHECK(marcus_reload(player, argv[2], argv[3]) && marcus_can_undo(player) && marcus_modified(player));
    CHECK(marcus_undo(player) && !marcus_can_undo(player) && !marcus_modified(player));
    CHECK(marcus_object(player, 1, &later) && later.chunk == move_before.chunk && later.x == move_before.x &&
          later.y == move_before.y && later.z == move_before.z);
    CHECK(marcus_render(player, 160, 90, 1, 0, 0, 1, &image) && !memcmp(pixels, image.rgba, bytes));
    added_index = marcus_add_prop(player, prop_asset.chunk);
    CHECK(added_index >= 0 && marcus_set_scene_camera(player, 1));
    CHECK(marcus_add_scene(player, background.chunk, argv[2], argv[3]));
    CHECK(marcus_undo(player) && marcus_info(player, &info) && info.scene_count == 2 && info.scene == 0 &&
          info.frame == 10 && info.object_count == 5 && info.camera == 1);
    CHECK(marcus_select_scene(player, 1) && marcus_seek(player, 20)); /* Navigation is not an undo step. */
    CHECK(!marcus_set_scene_camera(player, 0xffffffffUL)); /* Failed edits do not consume an undo step. */
    CHECK(marcus_undo(player) && marcus_info(player, &info) && info.scene == 0 && info.frame == 10 && info.camera == 0);
    CHECK(marcus_object(player, added_index, &later) && later.visible && marcus_modified(player));
    CHECK(marcus_undo(player) && marcus_info(player, &info) && info.object_count == 4);
    CHECK(!marcus_can_undo(player) && !marcus_modified(player));
    CHECK(marcus_render(player, 160, 90, 1, 0, 0, 1, &image) && !memcmp(pixels, image.rgba, bytes));
    CHECK(marcus_add_prop(player, prop_asset.chunk) >= 0);
    CHECK(marcus_open(player, argv[1], argv[2], argv[3]) && !marcus_can_undo(player) && !marcus_modified(player));
    CHECK(marcus_open(player, argv[5], argv[2], argv[3]) && marcus_seek(player, 10));
    CHECK(marcus_add_prop(player, prop_asset.chunk) >= 0 && marcus_reload(player, argv[2], argv[3]));
    CHECK(marcus_undo(player) && marcus_info(player, &info) && info.object_count == 4 && info.frame == 10);
    CHECK(marcus_render(player, 160, 90, 1, 0, 0, 1, &image) && !memcmp(pixels, image.rgba, bytes));
    CHECK(!marcus_can_undo(player) && !marcus_modified(player));
    /* Edge extension uses the retail rule: no retiming, and the opening
     * camera moves with a prepended boundary. Each click is one undo step. */
    {
        MarcusInfo original_range, extended;
        MarcusScene other_scene, unchanged_scene;
        MarcusObject original_actor, placed_actor;
        MarcusMovieTime original_time, extended_time;
        unsigned long opening_camera;
        CHECK(marcus_open(player, argv[1], argv[2], argv[3]) && marcus_seek(player, 10));
        CHECK(!marcus_add_frame(player, -1) && !marcus_add_frame(player, 1));
        CHECK(!marcus_add_frame(player, 0) && !marcus_add_frame(player, 2));
        CHECK(!marcus_can_undo(player) && !marcus_modified(player));
        CHECK(marcus_select_scene(player, 1) && marcus_seek(player, 1) && marcus_info(player, &original_range));
        CHECK(marcus_scene(player, 0, &other_scene) && marcus_movie_time(player, &original_time));
        opening_camera = original_range.camera;
        CHECK(marcus_object(player, 0, &original_actor) && original_actor.visible);
        CHECK(marcus_move_object(player, 0, original_actor.x + 2, original_actor.y, original_actor.z));
        CHECK(marcus_add_frame(player, -1) && marcus_info(player, &extended));
        CHECK(extended.first_frame == original_range.first_frame - 1 &&
              extended.last_frame == original_range.last_frame && extended.frame == extended.first_frame &&
              extended.camera == opening_camera && marcus_modified(player));
        CHECK(marcus_object(player, 0, &placed_actor) && !placed_actor.visible);
        CHECK(marcus_add_frame(player, -1) && marcus_info(player, &extended) && extended.first_frame == -1 &&
              extended.frame == -1 && extended.camera == opening_camera);
        CHECK(marcus_undo(player) && marcus_info(player, &extended) && extended.first_frame == 0 && extended.frame == 0);
        CHECK(marcus_seek(player, 1) && marcus_object(player, 0, &placed_actor));
        CHECK(placed_actor.visible && fabs(placed_actor.x - original_actor.x - 2) < .001 &&
              placed_actor.y == original_actor.y && placed_actor.z == original_actor.z &&
              placed_actor.first_frame == original_actor.first_frame && placed_actor.action == original_actor.action &&
              placed_actor.cel == original_actor.cel);
        CHECK(marcus_seek(player, 14) && marcus_info(player, &extended) && extended.camera == opening_camera);
        CHECK(marcus_seek(player, 15) && marcus_info(player, &extended) && extended.camera == 0);
        CHECK(marcus_seek(player, original_range.last_frame) && marcus_add_frame(player, 1));
        CHECK(marcus_info(player, &extended) && extended.last_frame == original_range.last_frame + 1 &&
              extended.frame == extended.last_frame && extended.first_frame == original_range.first_frame - 1);
        CHECK(marcus_add_frame(player, 1) && marcus_info(player, &extended) &&
              extended.last_frame == original_range.last_frame + 2 && extended.frame == extended.last_frame);
        CHECK(marcus_scene(player, 0, &unchanged_scene) && unchanged_scene.first_frame == other_scene.first_frame &&
              unchanged_scene.last_frame == other_scene.last_frame);
        CHECK(marcus_movie_time(player, &extended_time) && extended_time.duration_seconds > original_time.duration_seconds);
        CHECK(marcus_reload(player, argv[2], argv[3]) && marcus_info(player, &extended) &&
              extended.first_frame == original_range.first_frame - 1 && extended.last_frame == original_range.last_frame + 2);
        CHECK(marcus_undo(player) && marcus_info(player, &extended) &&
              extended.last_frame == original_range.last_frame + 1 && extended.frame == original_range.last_frame + 1);
        CHECK(marcus_undo(player) && marcus_info(player, &extended) &&
              extended.first_frame == original_range.first_frame - 1 && extended.last_frame == original_range.last_frame &&
              extended.frame == original_range.last_frame);
        CHECK(marcus_undo(player) && marcus_info(player, &extended) && extended.first_frame == original_range.first_frame &&
              extended.last_frame == original_range.last_frame && extended.frame == original_range.first_frame);
        CHECK(marcus_object(player, 0, &placed_actor) && fabs(placed_actor.x - original_actor.x - 2) < .001);
        CHECK(marcus_undo(player) && marcus_object(player, 0, &placed_actor) && placed_actor.x == original_actor.x &&
              !marcus_can_undo(player) && !marcus_modified(player));
        /* A new one-frame scene supports either edge independently. */
        CHECK(marcus_add_scene(player, background.chunk, argv[2], argv[3]) && marcus_info(player, &extended) &&
              extended.first_frame == extended.last_frame);
        CHECK(marcus_add_frame(player, 1) && marcus_info(player, &extended) && extended.first_frame == 1 && extended.last_frame == 2);
        CHECK(marcus_undo(player) && marcus_add_frame(player, -1) && marcus_info(player, &extended) &&
              extended.first_frame == 0 && extended.last_frame == 1 && extended.frame == 0);
        CHECK(marcus_undo(player) && marcus_undo(player) && !marcus_modified(player));
    }
    CHECK(check_saved_scene_order(player, argv[1], argv[2], argv[3], background.chunk));
    marcus_destroy(player);
    free(pixels);
    puts("Marcus C API: scenes, actor/prop metadata, viewport picking, evaluated motion, image rewind, invalid input "
         "and renderer "
         "lifecycle passed.");
    return 0;
failed:
    marcus_input_destroy(input);
    free(pixels);
    marcus_destroy(other);
    marcus_destroy(player);
    return 1;
}
