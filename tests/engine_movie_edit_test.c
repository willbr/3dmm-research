/* Movie edit sequencing, placement ownership and undo failure contracts. */
#include "mm/movie_edit.h"
#include "mm/movie_save.h"
#include "mm/actor_clipboard.h"
#include "mm/actor_math.h"
#include "mm/actor_undo.h"
#include "mm/background_camera.h"
#include "mm/background_resource.h"
#include "mm/browser_thumbnail.h"
#include "mm/document_views.h"
#include "mm/frame_sound.h"
#include "mm/graphics_damage.h"
#include "mm/graphics_tree.h"
#include "mm/graphics_transition.h"
#include "mm/movie_rollcall.h"
#include "mm/movie_runtime.h"
#include "mm/movie_sound.h"
#include "mm/pixel_raster.h"
#include "mm/scene_content.h"
#include "mm/scene_selection.h"
#include "mm/sound_resource.h"
#include "mm/source.h"
#include "mm/studio_browser.h"
#include "mm/studio_actor_easel.h"
#include "mm/studio_easel.h"
#include "mm/studio_listener.h"
#include "mm/studio_movie_load.h"
#include "mm/studio_navigation.h"
#include "engine_sound_lookup_fixture.h"
#include "mm/studio_recorder.h"
#include "mm/studio_splot.h"
#include "mm/studio_text_control.h"
#include "mm/studio_text_easel.h"
#include "mm/studio_theater.h"
#include "mm/template_create.h"
#include "mm/text_generation.h"
#include "mm/text_resource.h"
#include "mm/wide.h"
#include "mm/world_render.h"
#include "actor_stage_owner_fixture.h"
#include "chunk_seed_fixture.h"
#include "movie_scene_session_fixture.h"
#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x)                                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(x))                                                                                                      \
        {                                                                                                              \
            fprintf(stderr, "line %d: %s\n", __LINE__, #x);                                                            \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)
enum
{
    FAIL_CACHE = 1,
    FAIL_NEW_ACTOR,
    FAIL_DUP,
    FAIL_STAGE,
    FAIL_APPLY,
    FAIL_COMMIT,
    FAIL_PASTE,
    FAIL_UNDO,
    FAIL_NEW_SCENE,
    FAIL_BACKGROUND,
    FAIL_NEW_UNDO,
    FAIL_SOUND,
    FAIL_RENAME
};
enum
{
    VIEW = 100,
    SELECT,
    DUP,
    RELEASE,
    PLACE,
    APPLY,
    FRAME,
    INVALIDATE,
    NUKED,
    RESTORE,
    MAKE_UNDO,
    BEGIN,
    END,
    CACHE,
    TITLE,
    NEW_SCENE,
    REMOVE_SCENE,
    BACKGROUND,
    NEW_UNDO,
    UNDO_STATE,
    UNDO_VALIDATE,
    COMMIT,
    NOTIFY,
    CLEAR,
    UNDO_RELEASE,
    SOUND_FETCH,
    SOUND_RELEASE,
    ROLL_CHANGED,
    CURSOR,
    SIZE_SOUND,
    SIZE_SOUND_ALTERNATE,
    WORLD_DIRTY,
    MARK_VIEWS
};
typedef struct Test Test;
typedef struct Actor
{
    Test *test;
    int id, refs, visible;
    MMTag tag;
    StageOwnerFixture stage;
} Actor;
typedef struct Undo
{
    Test *test;
    MMMovieUndoContext base;
    MMActorUndoState actor_state;
    MMScenePauseUndo pause;
    MMSceneBackgroundUndo background;
    MMSceneTransitionUndo transition;
    MMSceneSoundUndo sound;
    MMMovieSceneUndoRecord scene;
    int refs, bound, actor;
} Undo;
struct Test
{
    MMMovieSaveState save_state;
    MMMovieEditServices s;
    MMMovieUndoServices undo_services;
    MMMovieState data;
    MMMovieScenes scenes;
    ChunkIndexFixture archive;
    MMStorageAllocator archive_allocator;
    MMSceneOwner scene_owner;
    Actor actor, fresh, copy;
    Actor *selected;
    void *actor_member;
    MMActorTrackEdit placement;
    Undo undo;
    int view, inScene, fail, selectionCalls, frame, actorBindings, sceneBindings, sceneScopes, contentBindings;
    int actorSeeks, actorSoundFrames, actorCelReads, failActorCel;
    MMI32 actorSeekFrame;
    int sceneSoundFrames, movieSoundBindings, camera, cameraCloses;
    MMU32 sceneInputNumber;
    int invalidates, bars, nuked, error, diagnostics, entire, restore, placeCalls, undoCount;
    int lastUndoCalls, notify, commits, clears, rowChanges;
    int begin, end, cacheBackground, defaults, newScene, removeScene, removedIndex;
    int archiveSaves, backgroundAttempts, selectedFrame;
    int soundEnabled, played, flushed;
    SoundLookupFixture sound_cache;
    int switchSelection, undoOnFresh, clipboardScopes, clipboardBindings;
    int costumeApplies, failCostumeAt, nameChanges;
    char editedName;
    int events[128], eventCount;
};
static void event(Test *t, int e)
{
    t->events[t->eventCount++] = e;
}
static void scene_selection_changed(void *p)
{
    Test *t = p;
    t->selected = t->scene_owner.selected_actor;
    ++t->selectionCalls;
    event(t, SELECT);
}
static void *view(void *p)
{
    Test *t = p;
    event(t, VIEW);
    return t->view ? t : 0;
}
static void *new_actor(void *p, const MMTag *tag)
{
    Test *t = p;
    if (t->fail == FAIL_NEW_ACTOR)
        return 0;
    t->fresh.refs = 1;
    t->fresh.tag = *tag;
    return &t->fresh;
}
static int visible(void *p)
{
    return ((Actor *)p)->visible;
}
static int stage_reset_costume(void *p) { (void)p; return 1; }
static MMActorStageEditServices bind_stage(void *p)
{
    Actor *a = p;
    MMActorStageEditServices services = stage_fixture_services(&a->stage);
    a->stage.fail_entrance = a->test->fail == FAIL_STAGE;
    a->stage.owner.runtime.actor = a->id;
    services.subroute.playback.reset_costume = stage_reset_costume;
    return services;
}
static void release(void *p)
{
    Actor *a = p;
    if (!--a->refs)
        stage_fixture_dispose(&a->stage);
    event(a->test, RELEASE);
}
static Test *actor_test(void *p)
{
    Actor *a = (Actor *)((char *)p - offsetof(Actor, stage));
    return a->test;
}
static MMActorSubrouteEditServices bind_actor_edit(Actor *a)
{
    Test *t = a->test;
    ++t->actorBindings;
    event(t, APPLY);
    return stage_fixture_services(&a->stage).subroute;
}
static int fail_reserve(void *p, MMU32 entries, MMU32 bytes)
{
    (void)p;
    (void)entries;
    (void)bytes;
    return 0;
}
static int edit_scene_frame(void *p, MMI32 *out)
{
    *out = actor_test(p)->frame;
    return 1;
}
static int seek_actor_scene(void *p, MMActorState *state, MMI32 frame)
{
    Test *t = actor_test(p);
    (void)state;
    ++t->actorSeeks;
    t->actorSeekFrame = frame;
    return t->fail != FAIL_APPLY;
}
static int flag_true(void *p) { (void)p; return 1; }
static void lock_edit_events(void *p) { mm_actor_events_lock(p); }
static void unlock_edit_events(void *p) { mm_actor_events_unlock(p); }
static const void *edit_payload(void *p, MMI32 index) { return mm_actor_events_payload(p, index, NULL); }
static MMActorTransformEditServices bind_transform(void *p)
{
    Actor *actor = p;
    MMActorTransformEditServices s = {0};
    s.subroute = bind_actor_edit(actor);
    s.subroute.route.edits.scene_frame = edit_scene_frame;
    if (actor->test->fail == FAIL_APPLY)
        s.subroute.route.edits.tables.reserve_events = fail_reserve;
    s.fill.edits = s.subroute.route.edits;
    s.fill.lock_events = lock_edit_events;
    s.fill.unlock_events = unlock_edit_events;
    s.fill.payload_view = edit_payload;
    s.scene_present = flag_true;
    s.seek_scene = seek_actor_scene;
    s.scrollbars = stage_fixture_effect;
    return s;
}
static int apply_actor_resource(void *p, MMActorState *state, MMI32 index)
{
    Test *t = actor_test(p);
    (void)index;
    if (++t->costumeApplies != t->failCostumeAt && t->fail != FAIL_APPLY)
        return 1;
    state->cel = 555;
    return 0;
}
static int replay_costume_event(void *p, MMI32 index)
{
    Actor *a = p;
    return stage_fixture_apply(&a->stage, &a->stage.owner.runtime.state, index);
}
static int replay_costume_cel(void *p)
{
    ((Actor *)p)->stage.owner.runtime.state.cel = 6;
    return 1;
}
static MMActorSubrouteEditServices bind_costume_replay(void *p)
{
    Actor *a = p;
    MMActorSubrouteEditServices s = stage_fixture_services(&a->stage).subroute;
    s.playback.context = a;
    s.playback.reset_costume = stage_reset_costume;
    s.playback.apply_event = replay_costume_event;
    s.playback.position_body = stage_fixture_effect;
    s.playback.select_cel = replay_costume_cel;
    s.playback.motion_sounds = flag_true;
    return s;
}
static void *current_costume(void *p, MMI32 body_set, int *custom)
{
    (void)p;
    (void)body_set;
    *custom = 0;
    return NULL;
}
static void *fetch_costume(void *p, MMI32 costume) { (void)costume; return p; }
static MMI32 costume_set(void *p, void *resource) { (void)p; (void)resource; return 3; }
static void release_resource(void *p, void *resource) { (void)p; (void)resource; }
static MMActorCostumeEditServices bind_costume(void *p)
{
    MMActorCostumeEditServices s = {0};
    s.context = p;
    s.edits = bind_actor_edit(p).route.edits;
    s.edits.apply_event = apply_actor_resource;
    s.current = current_costume;
    s.fetch_custom = fetch_costume;
    s.body_set = costume_set;
    s.release = release_resource;
    return s;
}
static int fetch_actor_sound(void *p, const MMTag *tag) { (void)p; return tag->type == MM_SOUND_TYPE; }
static int actor_cel_count(void *p, MMI32 action, MMI32 *count)
{
    Test *t = ((Actor *)p)->test;
    (void)action;
    *count = 4;
    return ++t->actorCelReads != t->failActorCel;
}
static void actor_sound_info(void *p, MMU32 number, MMSoundState *info)
{
    (void)p;
    (void)number;
    info->resource.style = MM_SOUND_STYLE_EFFECT;
    info->resource.volume = 73;
}
static void set_actor_sound_frame(void *p) { ++((Actor *)p)->test->actorSoundFrames; }
static void actor_sound_indicator(void *p) { ++actor_test(p)->actorSoundFrames; }
static MMActorSoundEditServices bind_actor_sound(void *p)
{
    MMActorSoundEditServices s = {0};
    s.context = s.runtime.context = p;
    s.runtime.lookup = ((Actor *)p)->test->s.sound_lookup;
    s.runtime.cel_count = actor_cel_count;
    s.edits = bind_actor_edit(p).route.edits;
    s.edits.apply_event = apply_actor_resource;
    s.edits.update_sound_frame = actor_sound_indicator;
    s.edits.scene_owner = &((Actor *)p)->test->scene_owner;
    s.sounds_suppressed = flag_true;
    s.set_sound_frame = set_actor_sound_frame;
    return s;
}
static MMI32 frame(void *p)
{
    Test *t = p;
    event(t, FRAME);
    return t->frame;
}
static MMActorUndoState *last_actor_undo(void *p)
{
    Test *t = p;
    ++t->lastUndoCalls;
    return t->undoCount && t->undo.actor ? &t->undo.actor_state : NULL;
}
static void place(void *p, int entire, MMActorTrackEdit *entrance)
{
    Test *t = p;
    ++t->placeCalls;
    t->entire = entire;
    if (entrance)
    {
        t->placement = *entrance;
        mm_actor_track_init(&entrance->before.track);
    }
    event(t, PLACE);
}
static MMI32 route_paste_distance(void *p, const MMActorPoint *delta)
{
    (void)p;
    return delta->dxr;
}
static void route_paste_diagnostic(void *p, int fault)
{
    (void)p;
    (void)fault;
}
static int route_paste_flags(void *p, MMI32 action, MMU32 *flags)
{
    Actor *a = p;
    (void)action;
    *flags = 8;
    if (a->test->switchSelection)
        a->test->scene_owner.selected_actor = &a->test->fresh;
    return a->test->fail != FAIL_PASTE;
}
static int route_paste_playback_unavailable(void *p) { (void)p; return -1; }
static MMActorRoutePasteServices bind_route_paste(void *p)
{
    Actor *a = p;
    MMActorRoutePasteServices s = {0};
    s.subroute = stage_fixture_services(&a->stage).subroute;
    s.legacy_static_mode = 1;
    s.subroute.action.context = a;
    s.subroute.action.action_flags = route_paste_flags;
    s.subroute.playback.fault = route_paste_playback_unavailable;
    s.distance = route_paste_distance;
    s.diagnostic = route_paste_diagnostic;
    return s;
}
static void long_op(void *p, int begin)
{
    Test *t = p;
    if (begin)
    {
        ++t->begin;
        event(t, BEGIN);
    }
    else
    {
        ++t->end;
        event(t, END);
    }
}
static int cache(void *p, const MMTag *tag, int background)
{
    Test *t = p;
    (void)tag;
    t->cacheBackground = background;
    event(t, CACHE);
    return t->fail != FAIL_CACHE;
}
static void title(void *p)
{
    Test *t = p;
    ++t->defaults;
    t->data.title.count = 7;
    event(t, TITLE);
}
static MMSceneOwnerServices scene_owners(Test *t);
static void *create_background_scene(void *p)
{
    Test *t = p;
    ++t->newScene;
    event(t, NEW_SCENE);
    return t->fail == FAIL_NEW_SCENE ? NULL : t;
}
static void background_movie_graph(void *file, MMMovieSessionGraph *out)
{
    *out = fixture_scene_graph(&((Test *)file)->archive);
}
static void *read_background_scene(void *p, void *resources, MMU32 number, const MMMovieSession *session)
{
    Test *t = p;
    const MMSceneOwnerServices owners = scene_owners(t);
    if (p != resources || session != t->data.session || fixture_scene_slot(&t->archive, number) < 0)
        return NULL;
    mm_scene_owner_dispose(&t->scene_owner, &owners);
    if (!mm_scene_owner_init(&t->scene_owner, t, 1, NULL))
        return NULL;
    mm_scene_owner_set_movie(&t->scene_owner, t, &t->save_state);
    t->scene_owner.data.transition = 1;
    return t;
}
static void delete_background_scene(void *p, MMU32 movie, const MMChunkChild *child)
{
    Test *t = p;
    if (movie != FIXTURE_MOVIE_ROOT || child->type != MM_SCENE_CHUNK)
        abort();
    ++t->removeScene;
    t->removedIndex = child->slot;
    event(t, REMOVE_SCENE);
}
static void *new_undo(void *p)
{
    Test *t = p;
    event(t, NEW_UNDO);
    if (t->fail == FAIL_NEW_UNDO)
        return 0;
    t->undo.refs = 1;
    return &t->undo;
}
static void *new_scene_undo(void *p, MMMovieSceneUndoRecord **record)
{
    Undo *u = new_undo(p);
    if (u)
        *record = &u->scene;
    return u;
}
static void release_undo(void *p)
{
    Undo *u = p;
    --u->refs;
    event(u->test, UNDO_RELEASE);
}
static int sounds(void *p)
{
    return ((Test *)p)->soundEnabled;
}
static void play(void *p)
{
    ++((Test *)p)->played;
}
static void flush(void *p)
{
    ++((Test *)p)->flushed;
}
static int fetch_movie_sound(void *p, const MMTag *tag)
{
    Test *t = p;
    CHECK(tag->type == MM_SOUND_TYPE);
    event(t, SOUND_FETCH);
    return t->fail != FAIL_SOUND;
}
static void movie_sound_info(void *p, MMU32 number, MMSoundState *info)
{
    (void)p;
    (void)number;
    info->resource.style = MM_SOUND_STYLE_MUSIC;
    info->resource.volume = 83;
}
static void release_sound(void *p)
{
    Test *t = p;
    assert(!t->sound_cache.live);
    event(t, SOUND_RELEASE);
}
static void open_movie_sound(Test *t)
{
    t->s.sound_lookup = lookup_sound_open(&t->sound_cache, t, fetch_movie_sound, movie_sound_info);
    t->sound_cache.destroy = release_sound;
}
static void invalidate(void *p, int bars)
{
    Test *t = p;
    ++t->invalidates;
    t->bars = bars;
    event(t, INVALIDATE);
}
static void nuked(void *p)
{
    Test *t = p;
    ++t->nuked;
    event(t, NUKED);
}
static void diagnostic(void *p, int issue)
{
    Test *t = p;
    ++t->diagnostics;
    t->error = issue;
}
static MMMovieUndoContext *undo_state(void *p, void *u)
{
    event((Test *)p, UNDO_STATE);
    return &((Undo *)u)->base;
}
static void undo_validate(void *p, void *u)
{
    Undo *undo = u;
    if (undo->base.movie == p) undo->bound = 1;
    event((Test *)p, UNDO_VALIDATE);
}
static MMI32 scene_index(void *p)
{
    return ((Test *)p)->scenes.index;
}
static int commit_scene_undo(void *p, void *u)
{
    return mm_movie_undo_add(u, &((Test *)p)->undo_services);
}
static int commit(void *p, void *u)
{
    Test *t = p;
    ++t->commits;
    event(t, COMMIT);
    if (t->fail == FAIL_COMMIT)
        return 0;
    ++((Undo *)u)->refs;
    return 1;
}
static void clear(void *p)
{
    Test *t = p;
    ++t->clears;
    t->undo.refs = 0;
    event(t, CLEAR);
}
static void *scene_sound_allocate(void *p, MMI32 bytes)
{
    return ((Test *)p)->fail == FAIL_APPLY ? NULL : malloc((size_t)bytes);
}
static void scene_sound_free(void *p, void *value) { (void)p; free(value); }
static void scene_sound_release(void *p, MMSceneSound *value) { scene_sound_free(p, value); }
static void scene_sound_retain(void *p, const MMSceneSoundTag *tag) { (void)p; (void)tag; }
static void scene_sound_close(void *p, MMSceneSoundTag *tag) { (void)p; (void)tag; }
static MMSceneSoundValueServices scene_sound_values(Test *t)
{
    MMSceneSoundValueServices values = {0};
    values.context = values.packets.context = t;
    values.release = scene_sound_release;
    values.packets.allocate = scene_sound_allocate;
    values.packets.retain = scene_sound_retain;
    return values;
}
static void *scene_duplicate_sound(void *p, void *packet)
{
    const MMSceneSoundValueServices values = scene_sound_values(p);
    return mm_scene_sound_duplicate(packet, &values.packets);
}
static int scene_camera_tag(void *p, MMI32 camera, MMTag *tag)
{
    (void)p;
    tag->sid = 2;
    tag->number = camera;
    return 1;
}
static int scene_cache_camera(void *p, const MMTag *tag)
{
    (void)tag;
    return ((Test *)p)->fail != FAIL_CACHE;
}
static void scene_close_camera(void *p, MMTag *tag) { (void)tag; ++((Test *)p)->cameraCloses; }
static const MMBackgroundOwnerHost background_host = {0};
static int set_scene_camera(void *p, MMBackgroundOwner *background, MMI32 camera)
{
    Test *t = p;
    mm_background_owner_camera(background)->current = camera;
    t->camera = camera;
    return 1;
}
static MMBackgroundOwner *fetch_background(void *p, MMTag *tag)
{
    Test *t = p;
    event(t, BACKGROUND);
    ++t->backgroundAttempts;
    return t->fail == FAIL_BACKGROUND && tag->number == 5 ? NULL : mm_background_owner_create(&background_host);
}
static int scene_transition(void *p) { return ((Test *)p)->scene_owner.data.transition; }
static int cannot_notify(void *p) { (void)p; return 0; }
static void ignore_change(void *p) { (void)p; }
static MMChunkEdit scene_sound_archive(void *p)
{
    return fixture_chunk_edit(&((Test *)p)->archive);
}
static void read_scene_sound_movie(void *p, MMMovieSoundState *state)
{
    state->cache = p;
    state->movie = 10;
    state->scene = 0;
}
static MMMovieSoundServices scene_sound_movie(void *p)
{
    static const MMTagServices tags = {
        NULL, ignore_change, ignore_change, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL
    };
    Test *t = p;
    MMMovieSoundServices s = {0};
    /* Change the link after storing the packet and before previewing its input. */
    if (++t->movieSoundBindings % 2 == 0)
    {
        const MMChunkEdit edit = fixture_chunk_edit(&t->archive);
        MMChunkChild old;
        old.type = MM_SOUND_CHUNK;
        old.number = 4 + (MMU32)t->movieSoundBindings / 2;
        old.slot = old.number + 7;
        if (mm_chunk_unlink(&edit, MM_SOUND_SCENE, 20, &old) != MM_CHUNK_OK)
            abort();
        fixture_chunk_seed_link(&t->archive, MM_SOUND_SCENE, 20, old.type, old.slot, old.slot);
    }
    s.context = t;
    s.tags = &tags;
    s.read = read_scene_sound_movie;
    s.edit = scene_sound_archive;
    return s;
}
static MMU32 scene_sound_unused(void *p) { (void)p; return 29; }
static void *scene_sound_fetch(void *p, const MMTag *tag)
{
    ((Test *)p)->sceneInputNumber = tag->number;
    return NULL;
}
static void scene_sound_frame(void *p, int value) { ((Test *)p)->sceneSoundFrames += value; }
static void *new_scene_edit_undo(void *p, int kind) { (void)kind; return new_undo(p); }
static MMSceneBackgroundUndo *scene_background_undo(void *p, void *u) { (void)p; return &((Undo *)u)->background; }
static MMScenePauseUndo *scene_pause_undo(void *p, void *u) { (void)p; return &((Undo *)u)->pause; }
static MMSceneTransitionUndo *scene_transition_undo(void *p, void *u) { (void)p; return &((Undo *)u)->transition; }
static MMSceneSoundUndo *scene_sound_undo(void *p, void *u) { (void)p; return &((Undo *)u)->sound; }
static void release_scene_edit_undo(void *p, void *object)
{
    Undo *u = object;
    const MMSceneSoundValueServices values = scene_sound_values(p);
    release_undo(u);
    if (!u->refs)
        mm_scene_sound_undo_dispose(&u->sound, &values);
}
static void clear_scene_edit_undo(void *p)
{
    Test *t = p;
    const MMSceneSoundValueServices values = scene_sound_values(t);
    mm_scene_sound_undo_dispose(&t->undo.sound, &values);
    clear(t);
}
static MMSceneOwnerServices scene_owners(Test *t)
{
    MMSceneOwnerServices s = {0};
    s.context = s.sound.context = t;
    s.release = release_resource;
    s.sound.close = scene_sound_close;
    s.sound.free = scene_sound_free;
    return s;
}
static void note_scene_binding(Test *t)
{
    ++t->sceneBindings;
    event(t, APPLY);
}
static void bind_scene_edit(void *p, MMSceneEditServices *out)
{
    Test *t = p;
    MMSceneEditServices s = {0};
    note_scene_binding(t);
    s.context = s.sound.context = s.sound.events.context = t;
    s.sound.events.owner = &t->scene_owner;
    s.sound.events.owners = scene_owners(t);
    s.sound.events.set_camera = set_scene_camera;
    s.sound.events.fetch_background = fetch_background;
    s.sound.events.transition = scene_transition;
    s.sound.events.duplicate_sound = scene_duplicate_sound;
    s.sound.values = scene_sound_values(t);
    s.sound.allocate_records = scene_sound_allocate;
    s.sound.free_raw = scene_sound_free;
    s.sound.movie_sound = scene_sound_movie;
    s.sound.unused_child = scene_sound_unused;
    s.sound.fetch_input = scene_sound_fetch;
    s.sound.sound_frame = scene_sound_frame;
    s.sound.new_undo = new_undo;
    s.sound.undo_state = scene_sound_undo;
    s.sound.commit_undo = commit;
    s.sound.release_undo = release_scene_edit_undo;
    s.sound.clear_undo = clear_scene_edit_undo;
    s.new_undo = new_scene_edit_undo;
    s.background_state = scene_background_undo;
    s.pause_state = scene_pause_undo;
    s.commit_undo = commit;
    s.release_undo = release_scene_edit_undo;
    s.camera_tag = scene_camera_tag;
    s.cache_tag = scene_cache_camera;
    s.close_tag = scene_close_camera;
    s.scene_change = ignore_change;
    s.can_notify = cannot_notify;
    *out = s;
}
static void bind_scene_properties(void *p, MMScenePropertyServices *out)
{
    Test *t = p;
    MMScenePropertyServices s = {0};
    note_scene_binding(t);
    s.context = t;
    s.data = &t->scene_owner.data;
    s.new_undo = new_scene_edit_undo;
    s.transition = scene_transition_undo;
    s.commit = commit;
    s.release = release_scene_edit_undo;
    *out = s;
}
static void notify(void *p, int value)
{
    Test *t = p;
    t->notify = value;
    event(t, NOTIFY);
}
static MMActorOwner *actor_owner(void *p, void *object)
{
    (void)p;
    return &((Actor *)object)->stage.owner;
}
static void *new_actor_snapshot(void *p)
{
    Test *t = p;
    event(t, DUP);
    if (t->fail == FAIL_DUP)
        return NULL;
    mm_actor_owner_init(&t->copy.stage.owner);
    t->copy.refs = 1;
    return &t->copy;
}
static void retain_actor_snapshot(void *p, void *object)
{
    (void)p;
    if (object)
        ++((Actor *)object)->refs;
}
static void release_actor_ref(void *p, void *object)
{
    (void)p;
    release(object);
}
static void stage_route(void *p, void *object, MMActorRouteEditServices *out)
{
    Actor *actor = object;
    const MMActorStageEditServices stage = stage_fixture_services(&actor->stage);
    (void)p;
    *out = stage.subroute.route;
}
static void restored_actor_views(void *p, void *scene)
{
    Test *t = p;
    (void)scene;
    ++t->restore;
    event(t, RESTORE);
}
static MMActorUndoState *new_actor_undo(void *p, void **handle)
{
    Test *t = p;
    event(t, MAKE_UNDO);
    if (t->fail == FAIL_UNDO)
        return NULL;
    t->undo.refs = 1;
    *handle = &t->undo;
    return mm_actor_undo_init(&t->undo.actor_state, &t->undo.base, 1) ? &t->undo.actor_state : NULL;
}
static void clear_actor_undo(void *p) { ++((Test *)p)->clears; }
static void release_actor_undo(void *p, void *object)
{
    Undo *u = object;
    if (!--u->refs)
    {
        if (u->actor_state.actor)
            release_actor_ref(p, u->actor_state.actor);
        mm_actor_track_revision_dispose(&u->actor_state.track);
    }
}
static int reserve_actor_undo(void *p) { return ((Test *)p)->fail != FAIL_DUP; }
static MMActorUndoCreateServices bind_actor_undo(void *p)
{
    Actor *actor = p;
    Test *t = actor->test;
    MMActorUndoCreateServices services = {0};
    t->undoOnFresh = actor == &t->fresh;
    services.context = t;
    services.create = new_actor_undo;
    services.add = commit;
    services.clear = clear_actor_undo;
    services.release = release_actor_undo;
    services.reserve = reserve_actor_undo;
    return services;
}
static int seed_rollcall(Test *t)
{
    MMRollCallActor row;
    memset(&row, 0, sizeof(row));
    row.data.actor_id = 5;
    row.data.reference_count = 1;
    row.data.source_id = 2;
    row.data.template_type = row.data.template_number = 1;
    return mm_rollcall_table_init(&t->data.actors, sizeof(row), 1, 0x0303, 0, NULL) == MM_STORAGE_OK &&
           mm_rollcall_table_add(&t->data.actors, "Actor", 5, &row);
}
static MMI32 actor_id(void *p)
{
    return ((Actor *)p)->id;
}
static void set_id(void *p, MMI32 id)
{
    ((Actor *)p)->id = id;
}
static void actor_tag(void *p, MMTag *out)
{
    *out = ((Actor *)p)->tag;
}
static int same_tag(const MMTag *a, const MMTag *b)
{
    return a->sid == b->sid && a->cache == b->cache && a->type == b->type && a->number == b->number;
}
static void changed_row(void *p)
{
    Test *t = p;
    ++t->rowChanges;
    event(t, ROLL_CHANGED);
}
static int with_edit_scenes(void *p, MMMovieSceneOperation apply, void *request);

static void init(Test *t)
{
    MMMovieEditServices *s;
    memset(t, 0, sizeof(*t));
    mm_scene_owner_set_movie(&t->scene_owner, t, &t->save_state);
    t->actor.test = t->fresh.test = t->copy.test = t;
    t->actor.id = 5;
    t->actor.refs = 1;
    t->actor.tag.sid = 2;
    t->actor.tag.type = 1;
    t->actor.tag.number = 1;
    t->undo.test = t;
    t->undo.actor = t->undo.actor_state.sooner_later = 1;
    t->undo.base.frame = 77;
    t->selected = &t->actor;
    t->scenes.open = t;
    t->scenes.index = 2;
    t->data.sceneCount = 3;
    t->data.title.count = 4;
    t->view = t->inScene = 1;
    t->frame = 9;
    s = &t->s;
    s->context = t;
    s->rollcall.context = t;
    s->rollcall.data = &t->data;
    s->rollcall.actor_id = actor_id;
    s->rollcall.set_actor_id = set_id;
    s->rollcall.actor_tag = actor_tag;
    s->rollcall.changed = changed_row;
    t->undo_services.context = t;
    t->undo_services.movie = t;
    t->undo_services.state = undo_state;
    t->undo_services.validate = undo_validate;
    t->undo_services.scene_index = scene_index;
    t->undo_services.frame = frame;
    t->undo_services.commit = commit;
    t->undo_services.clear = clear;
    t->undo_services.notify = notify;
    t->s.undo = &t->undo_services;
    s->with_scenes = with_edit_scenes;
    s->first_view = view;
    s->new_actor = new_actor;
    s->actor_visible = visible;
    s->actors.context = t;
    s->actors.owner = actor_owner;
    s->actors.create = new_actor_snapshot;
    s->actors.retain = retain_actor_snapshot;
    s->actors.release = release_actor_ref;
    s->actors.release_template = release_actor_ref;
    s->actors.retain_template = retain_actor_snapshot;
    s->actors.route_services = stage_route;
    s->actors.invalidate_views = restored_actor_views;
    s->actor_undo = bind_actor_undo;
    s->transform = bind_transform;
    s->subroute = bind_costume_replay;
    s->costume = bind_costume;
    s->actor_sound = bind_actor_sound;
    s->sound_external_child = 42;
    s->last_actor_undo = last_actor_undo;
    s->place_actor = place;
    s->route_paste = bind_route_paste;
    s->long_op = long_op;
    s->cache_tag = cache;
    s->default_title = title;
    s->save_state = &t->save_state;
    s->invalidate = invalidate;
    s->actor_nuked = nuked;
    s->diagnostic = diagnostic;
}
static int registration(void)
{
    Test t;
    int current, fail;
    for (current = 0; current <= 1; ++current)
        for (fail = 0; fail <= 1; ++fail)
        {
            init(&t);
            if (!current)
                t.scenes.index = -1;
            if (fail)
                t.fail = FAIL_COMMIT;
            CHECK(mm_movie_undo_add(&t.undo, &t.undo_services) == !fail);
            CHECK(t.undo.bound && t.undo.base.scene == (current ? 2 : -1) && t.undo.base.frame == (current ? 9 : 77));
            CHECK(t.notify == (fail ? MM_MOVIE_UNDO_DISABLED : MM_MOVIE_UNDO_READY));
            CHECK(t.events[0] == UNDO_STATE && t.events[1] == UNDO_VALIDATE && t.events[t.eventCount - 2] == COMMIT &&
                  t.events[t.eventCount - 1] == NOTIFY);
            mm_movie_undo_clear(&t.undo_services);
            CHECK(t.clears == 1 && t.notify == MM_MOVIE_UNDO_DISABLED && !t.undo.refs &&
                  t.events[t.eventCount - 2] == CLEAR);
        }
    return 0;
}
static MMI32 scene_actor_id(void *context, void *actor)
{
    (void)context;
    return actor_id(actor);
}
static int actor_scene_view(void *p) { (void)p; return -1; }
static void actor_scene_view_changed(void *p) { (void)p; }
static void bind_actor_scene(void *p, MMSceneContentServices *out)
{
    Test *t = p;
    MMSceneContentServices content = {0};
    ++t->contentBindings;
    t->scene_owner.selected_actor = t->selected;
    t->scene_owner.data.currentFrame = t->frame;
    t->actor_member = &t->actor;
    t->scene_owner.members[MM_SCENE_ACTORS].count = t->inScene;
    t->scene_owner.members[MM_SCENE_ACTORS].storage.buffers[0].data = (unsigned char *)&t->actor_member;
    t->scene_owner.members[MM_SCENE_ACTORS].storage.buffers[0].capacity = sizeof(t->actor_member);
    content.context = t;
    content.events.owner = &t->scene_owner;
    content.actors = t->s.actors;
    content.actor_id = scene_actor_id;
    content.stage = bind_stage;
    content.selection.context = t;
    content.selection.owner = &t->scene_owner;
    content.selection.view_mode = actor_scene_view;
    content.selection.invalidate = actor_scene_view_changed;
    content.selection.action_menu = scene_selection_changed;
    *out = content;
}
static int with_edit_scenes(void *p, MMMovieSceneOperation apply, void *request)
{
    Test *t = p;
    MMMovieSceneServices scenes = {0};
    ++t->sceneScopes;
    scenes.state = &t->scenes;
    scenes.movie = &t->data;
    scenes.bind_content = bind_actor_scene;
    scenes.bind_edit = bind_scene_edit;
    scenes.bind_properties = bind_scene_properties;
    return apply(request, &scenes);
}
static MMI32 actor_command(Test *t, MMMovieActorCommand command, MMI32 id, const MMTag *tag)
{
    MMMovieActorRequest request;
    request.command = command;
    request.id = id;
    request.tag = tag;
    return mm_movie_actor_command(&request, &t->s);
}
static int choosing(void)
{
    Test t;
    MMRollCallActor row;
    int fault;
    init(&t);
    t.scenes.open = 0;
    CHECK(actor_command(&t, MM_MOVIE_ACTOR_SELECTED, 0, NULL) == -1 && t.sceneScopes == 1 && !t.contentBindings);
    init(&t);
    t.selected = 0;
    CHECK(actor_command(&t, MM_MOVIE_ACTOR_SELECTED, 0, NULL) == -1 && t.contentBindings == 1);
    init(&t);
    CHECK(actor_command(&t, MM_MOVIE_ACTOR_SELECTED, 0, NULL) == 5 && t.contentBindings == 1);
    init(&t);
    t.view = 0;
    CHECK(!actor_command(&t, MM_MOVIE_ACTOR_CHOOSE, 5, NULL) && t.eventCount == 1 && t.events[0] == VIEW);
    init(&t);
    t.actor.visible = 1;
    CHECK(actor_command(&t, MM_MOVIE_ACTOR_CHOOSE, 5, NULL) && t.selectionCalls == 1 && t.invalidates == 1 && !t.placeCalls &&
          !t.save_state.autosaveDirty);
    for (fault = 0; fault <= 2; ++fault)
    {
        init(&t);
        CHECK(seed_rollcall(&t));
        CHECK(stage_fixture_init(&t.actor.stage, t.frame));
        t.fail = fault == 1 ? FAIL_DUP : fault == 2 ? FAIL_STAGE : 0;
        CHECK(actor_command(&t, MM_MOVIE_ACTOR_CHOOSE, 5, NULL) == (fault != 2));
        CHECK(!t.save_state.autosaveDirty);
        if (fault == 2)
            CHECK(!t.selectionCalls && !t.placeCalls && !t.invalidates && t.restore == 1);
        else
        {
            CHECK(t.selectionCalls == 2 && t.placeCalls == 1 && !t.entire);
            CHECK(t.placement.frame == t.frame && t.placement.before.track.events &&
                  !mm_actor_events_count(t.placement.before.track.events));
            CHECK(mm_rollcall_table_extra(&t.data.actors, 0, &row) && row.data.reference_count == 1 &&
                  !t.rowChanges && t.invalidates == 1);
            mm_actor_track_revision_dispose(&t.placement.before);
        }
        CHECK(!t.copy.refs && t.actor.stage.entrances == 1);
        CHECK(t.actor.stage.owner.runtime.state.onStage == (fault != 2));
        CHECK(mm_actor_events_count(t.actor.stage.owner.track.events) == (fault == 2 ? 0 : 4));
        stage_fixture_dispose(&t.actor.stage);
        CHECK(mm_rollcall_table_dispose(&t.data.actors) == MM_STORAGE_OK);
    }
    init(&t);
    CHECK(seed_rollcall(&t));
    t.inScene = 0;
    CHECK(!actor_command(&t, MM_MOVIE_ACTOR_CHOOSE, 6, NULL) && !t.fresh.refs && !t.placeCalls);
    t.fail = FAIL_NEW_ACTOR;
    CHECK(!actor_command(&t, MM_MOVIE_ACTOR_CHOOSE, 5, NULL) && !t.fresh.refs && !t.placeCalls);
    CHECK(mm_rollcall_table_dispose(&t.data.actors) == MM_STORAGE_OK);
    return 0;
}
static int seed_edit_track(Test *t)
{
    MMActorOwner *owner = &t->actor.stage.owner;
    MMActorRoutePoint point = {{0, 0, 0}, 0};
    MMActorEntrance entrance = {0};
    MMActorEvent event = {0};
    if (!stage_fixture_init(&t->actor.stage, t->frame))
        return 0;
    owner->runtime.actor = t->actor.id;
    owner->runtime.first = owner->runtime.last = t->frame;
    owner->runtime.state.cel = 6;
    owner->runtime.state.onStage = 1;
    owner->runtime.state.addEvent = 0;
    owner->runtime.state.firstEventInFrame = owner->runtime.state.nextEvent = 1;
    event.aet = MM_ACTOR_ADD;
    event.nfrm = t->frame;
    return mm_actor_path_insert(owner->track.route, 0, &point) &&
           mm_actor_events_insert(owner->track.events, 0, sizeof(entrance), &entrance, &event);
}

static int listener_actor_edits(void)
{
    const MMSoundLevelEdit edits[] = {{2, 16384, 0, 0}, {3, -1, 1, 1}};
    static const MMTagServices tags = {0};
    MMMovieSoundTarget target = {0};
    MMMovieSoundLevelRequest request = {0};
    Test t, active;
    MMActorOwner *owner = &t.actor.stage.owner;
    int failure;
    init(&t);
    target.scene = &t;
    target.actor = &t.actor;
    request.target = &target;
    CHECK(mm_movie_edit_listener(&request, &t.s));
    CHECK(t.clears == 1 && !t.sceneScopes && !t.save_state.autosaveDirty);
    request.changes = edits;
    request.count = 2;
    for (failure = 0; failure <= 1; ++failure)
    {
        MMActorSound regular = {0}, motion = {0}, changed;
        MMActorEvent event = {MM_ACTOR_SOUND, 0, {0, 0, 0}};
        MMActorTrack original;
        MMActorMotionSound cached;
        MMSoundQuery result = {0};
        MMMovieSoundQueryRequest query;
        init(&t);
        init(&active);
        t.scenes.open = &active;
        t.selected = &t.fresh;
        CHECK(seed_edit_track(&t));
        original = owner->track;
        owner->runtime.state.actionEvent = 0;
        owner->runtime.state.nextEvent = 3;
        event.nfrm = t.frame;
        regular.style = 2;
        regular.cel = -1;
        regular.tag = t.actor.tag;
        regular.volume = motion.volume = 65536L;
        motion.style = 3;
        motion.cel = 2;
        CHECK(mm_actor_events_insert(owner->track.events, 1, sizeof(regular), &regular, &event));
        CHECK(mm_actor_events_insert(owner->track.events, 2, sizeof(motion), &motion, &event));
        CHECK(mm_actor_sounds_insert(&owner->sounds, &event, &motion));
        query.target = &target;
        query.style = regular.style;
        query.motion_match = 0;
        query.output = &result;
        CHECK(mm_sound_tags_init(&result.tags, NULL, &tags));
        CHECK(mm_movie_edit_query_sound(&query, &t.s));
        CHECK(result.tags.count == 1 && result.volume == regular.volume &&
              mm_sound_tags_at(&result.tags, 0)->number == regular.tag.number);
        mm_sound_tags_dispose(&result.tags);
        t.failActorCel = failure ? 3 : 0;
        CHECK(mm_movie_edit_listener(&request, &t.s) == !failure);
        CHECK(t.actorBindings == 2 && !t.sceneBindings && t.clears == !failure && !t.commits);
        CHECK(t.sceneScopes == 2 && t.contentBindings == 2 && !active.contentBindings && !active.actorBindings);
        CHECK(t.save_state.autosaveDirty == !failure && t.actorSoundFrames == !failure && !t.invalidates);
        CHECK(owner->track.route == original.route && (owner->track.events == original.events) == failure);
        CHECK(owner->runtime.state.nextEvent == 2 + failure && mm_actor_events_count(owner->track.events) == 2 + failure);
        CHECK(mm_actor_events_get_payload(owner->track.events, 1, &changed));
        CHECK(changed.volume == (failure ? regular.volume : 16384));
        CHECK(owner->sounds.count == (MMU32)failure);
        if (failure)
            CHECK(mm_actor_sounds_get(&owner->sounds, 0, &cached) && cached.sound.volume == motion.volume);
        stage_fixture_dispose(&t.actor.stage);
    }
    return 0;
}

static int read_costume_fixture(void *p, MMI32 index, MMActorCostumeChange *change)
{
    Test *t = p;
    if (index == 1)
        return 0;
    change->tag = t->actor.tag;
    change->tag.number += index;
    change->body_set = index;
    change->costume = change->custom = 0;
    return 1;
}

static int rename_costume_fixture(void *p, const void *text, MMU32 count)
{
    Test *t = p;
    if (t->fail == FAIL_RENAME || count != 1)
        return 0;
    t->editedName = *(const char *)text;
    ++t->nameChanges;
    return 1;
}

static int costume_batch(void)
{
    static const int failures[] = {0, FAIL_COMMIT, FAIL_UNDO, FAIL_RENAME};
    Test t;
    MMActorCostumeBatch batch = {NULL, 3, read_costume_fixture};
    MMActorCostumeRename name = {NULL, "A", "B", 1, 1, rename_costume_fixture};
    int mode;
    batch.context = name.context = &t;
    for (mode = 0; mode < 5; ++mode)
    {
        MMActorOwner *owner = &t.actor.stage.owner;
        MMActorTrack original;
        MMActorTransactionServices transaction;
        MMActorCostumeEditServices edit;
        MMActorSubrouteEditServices replay;
        init(&t);
        CHECK(seed_edit_track(&t));
        original = owner->track;
        t.editedName = 'A';
        if (mode == 4)
            t.failCostumeAt = 2;
        else
            t.fail = failures[mode];
        transaction.actors = t.s.actors;
        transaction.undo = t.s.actor_undo(&t.actor);
        edit = t.s.costume(&t.actor);
        replay = t.s.subroute(&t.actor);
        CHECK(mm_actor_transaction_costume_batch(&t.actor, &batch, &name, &edit, &replay, &transaction) == !mode);
        CHECK(owner->track.route == original.route && !t.clears && !t.copy.refs);
        CHECK(t.editedName == (mode ? 'A' : 'B') && t.nameChanges == (mode == 0 ? 1 : mode == 1 ? 2 : 0));
        CHECK(t.costumeApplies == (mode == 2 ? 0 : 2));
        CHECK(t.restore == (mode != 0 && mode != 2) && t.commits == (mode < 2));
        if (mode)
            CHECK(owner->track.events == original.events && mm_actor_events_count(owner->track.events) == 1);
        else
        {
            const MMActorUndoState *record = &t.undo.actor_state;
            CHECK(!record->actor && !record->track.track.route && record->track.track.events == original.events);
            CHECK(record->name.count == 1 && *(const char *)mm_movie_title_text(&record->name) == 'A');
            CHECK(mm_actor_events_count(owner->track.events) == 3);
            release_actor_undo(&t, &t.undo);
        }
        CHECK(!t.undo.refs);
        stage_fixture_dispose(&t.actor.stage);
    }
    return 0;
}
static int actor_edits(void)
{
    Test t;
    MMMovieEditRequest q;
    MMMovieSoundPlacement sound = {0};
    int kind, fail, type;
    memset(&q, 0, sizeof(q));
    q.factor = 49152;
    q.frame = 17;
    q.costume = 12;
    q.custom = 2;
    sound.actor = 1;
    sound.loop = sound.queue = sound.cel = 2;
    sound.volume = MM_MOVIE_SOUND_DEFAULT_VOLUME;
    sound.style = MM_MOVIE_SOUND_DEFAULT_STYLE;
    for (kind = MM_MOVIE_EDIT_ROTATE; kind <= MM_MOVIE_EDIT_ACTOR_SOUND; ++kind)
        for (fail = 0; fail <= 1; ++fail)
        {
            MMActorEvent event;
            MMActorOwner *owner = &t.actor.stage.owner;
            MMActorTrack original;
            const int has_undo = kind == MM_MOVIE_EDIT_COSTUME || kind == MM_MOVIE_EDIT_ACTOR_SOUND;
            init(&t);
            CHECK(seed_edit_track(&t));
            original = owner->track;
            if (kind == MM_MOVIE_EDIT_ACTOR_SOUND)
            {
                t.actor.tag.type = MM_SOUND_TYPE;
                sound.tag = &t.actor.tag;
                t.s.sound_lookup = lookup_sound_open(&t.sound_cache, &t, fetch_actor_sound, actor_sound_info);
            }
            q.tag = &t.actor.tag;
            if (fail)
                t.fail = FAIL_APPLY;
            if (kind == MM_MOVIE_EDIT_ACTOR_SOUND)
                CHECK(mm_movie_edit_place_sound(&sound, &t.s) == !fail);
            else
                CHECK(mm_movie_edit_actor(kind, &q, &t.s) == !fail);
            CHECK(t.sceneScopes == 1 && t.contentBindings == 1);
            CHECK(t.save_state.autosaveDirty == !fail);
            CHECK(t.invalidates == (!fail && kind != MM_MOVIE_EDIT_ACTOR_SOUND) && !t.nuked);
            if (t.invalidates)
                CHECK(t.bars == (kind == MM_MOVIE_EDIT_SCALE));
            CHECK(t.restore == (has_undo && fail) && t.commits == (has_undo && !fail));
            CHECK(owner->runtime.state.cel == 6);
            if (kind == MM_MOVIE_EDIT_TIME)
            {
                CHECK(t.events[0] == APPLY && t.lastUndoCalls == !fail);
                CHECK(t.actorSeeks == 1 && t.actorSeekFrame == 17 && owner->runtime.state.frame == 17);
                CHECK(mm_actor_events_get_fixed(owner->track.events, 0, &event) && event.nfrm == 17);
            }
            else if (fail)
                CHECK(mm_actor_events_count(owner->track.events) == 1);
            else
            {
                CHECK(mm_actor_events_count(owner->track.events) == 2 &&
                      mm_actor_events_get_fixed(owner->track.events, 1, &event));
                if (kind == MM_MOVIE_EDIT_ROTATE)
                    CHECK(event.aet == MM_ACTOR_ROTATE_HERE);
                if (kind == MM_MOVIE_EDIT_SQUASH)
                {
                    MMActorStretch stretch;
                    CHECK(event.aet == MM_ACTOR_STRETCH &&
                          mm_actor_events_get_payload(owner->track.events, 1, &stretch));
                    CHECK(stretch.rScaleX == 49152 && stretch.rScaleY == 87381 && stretch.rScaleZ == 49152);
                }
                if (kind == MM_MOVIE_EDIT_SCALE)
                    CHECK(event.aet == MM_ACTOR_SIZE && owner->runtime.state.transform.rScaleStep == 49152);
                if (kind == MM_MOVIE_EDIT_COSTUME)
                {
                    MMActorCostume costume;
                    CHECK(event.aet == MM_ACTOR_COSTUME &&
                          mm_actor_events_get_payload(owner->track.events, 1, &costume));
                    CHECK(costume.custom == 2 && costume.costume == 12 && costume.body_set == 3);
                }
                if (kind == MM_MOVIE_EDIT_ACTOR_SOUND)
                {
                    MMActorSound sound;
                    CHECK(event.aet == MM_ACTOR_SOUND &&
                          mm_actor_events_get_payload(owner->track.events, 1, &sound));
                    CHECK(sound.loop == 2 && sound.queue == 2 && sound.cel == 2 && sound.child == 42);
                    CHECK(sound.volume == 73 && sound.style == 2 && t.actorSoundFrames == 1);
                }
            }
            if (has_undo && !fail)
            {
                const MMActorUndoState *record = &t.undo.actor_state;
                CHECK(record->actor_id == t.actor.id && record->sound == (kind == MM_MOVIE_EDIT_ACTOR_SOUND));
                CHECK(!record->actor && !record->track.track.route && record->track.track.events == original.events);
                CHECK(record->base->frame == t.frame && owner->track.route == original.route);
                release_actor_undo(&t, &t.undo);
            }
            if (has_undo && fail)
                CHECK(owner->track.events == original.events && owner->track.route == original.route);
            CHECK(!t.undo.refs && !t.copy.refs);
            if (kind == MM_MOVIE_EDIT_ACTOR_SOUND)
                lookup_sound_close(&t.sound_cache);
            stage_fixture_dispose(&t.actor.stage);
        }
    init(&t);
    q.factor = 0;
    CHECK(mm_movie_edit_actor(MM_MOVIE_EDIT_SQUASH, &q, &t.s) && !t.actorBindings && !t.save_state.autosaveDirty &&
          t.contentBindings == 1);
    for (type = 0; type < 8; ++type)
    {
        init(&t);
        t.undoCount = (type & 4) != 0;
        t.undo.actor = type & 1;
        t.undo.actor_state.sooner_later = (type & 2) != 0;
        CHECK(seed_edit_track(&t));
        CHECK(mm_movie_edit_actor(MM_MOVIE_EDIT_TIME, &q, &t.s));
        CHECK(t.lastUndoCalls == 1 && t.undo.actor_state.last_frame == (type == 7 ? 17 : 0));
        stage_fixture_dispose(&t.actor.stage);
    }
    init(&t);
    t.frame = 2147483647;
    q.frame = (-2147483647 - 1);
    CHECK(seed_edit_track(&t));
    CHECK(mm_movie_edit_actor(MM_MOVIE_EDIT_TIME, &q, &t.s) && t.actorSeekFrame == q.frame);
    CHECK(t.actor.stage.owner.runtime.first == q.frame);
    CHECK(mm_movie_step_actor_time(1, &t.s) && t.actorSeekFrame == q.frame);
    CHECK(t.actor.stage.owner.runtime.first == q.frame + 1);
    t.frame = q.frame;
    CHECK(mm_movie_step_actor_time(-1, &t.s) && t.actorSeekFrame == 2147483647);
    CHECK(t.actor.stage.owner.runtime.first == q.frame);
    stage_fixture_dispose(&t.actor.stage);
    init(&t);
    t.selected = NULL;
    CHECK(!mm_movie_step_actor_time(1, &t.s) && t.contentBindings == 1 && !t.actorBindings && !t.lastUndoCalls &&
          !t.save_state.autosaveDirty);
    t.scenes.open = NULL;
    CHECK(!mm_movie_step_actor_time(-1, &t.s) && t.sceneScopes == 2 && t.contentBindings == 1 && !t.eventCount);
    init(&t);
    t.selected = 0;
    CHECK(!actor_command(&t, MM_MOVIE_ACTOR_STAGE, -1, NULL) && t.error == MM_MOVIE_EDIT_NO_ACTOR && !t.selectionCalls);
    init(&t);
    CHECK(!actor_command(&t, MM_MOVIE_ACTOR_STAGE, 99, NULL) && !t.selected && t.selectionCalls == 1 &&
          t.error == MM_MOVIE_EDIT_NO_ACTOR);
    for (type = 0; type < 3; ++type)
    {
        init(&t);
        CHECK(stage_fixture_init(&t.actor.stage, t.frame));
        t.fail = type == 1 ? FAIL_STAGE : type == 2 ? FAIL_COMMIT : 0;
        CHECK(actor_command(&t, MM_MOVIE_ACTOR_STAGE, 5, NULL) == !type && t.selectionCalls == 1 &&
              t.actor.stage.entrances == 1);
        CHECK(t.save_state.autosaveDirty == !type && t.invalidates == !type && !t.bars && t.commits == (type != 1));
        CHECK(t.actor.stage.owner.runtime.state.onStage == !type);
        CHECK(mm_actor_events_count(t.actor.stage.owner.track.events) == (type ? 0 : 4));
        if (!type)
        {
            CHECK(t.undo.refs == 1 && !t.undo.actor_state.actor && t.undo.actor_state.actor_id == 5);
            CHECK(t.undo.base.frame == t.frame && t.undo.actor_state.track.track.events &&
                  !mm_actor_events_count(t.undo.actor_state.track.track.events));
            release_actor_undo(&t, &t.undo);
        }
        CHECK(!t.clears && t.restore == !!type && !t.copy.refs && !t.undo.refs);
        stage_fixture_dispose(&t.actor.stage);
    }
    return 0;
}
static int retime_after_scene_change(void)
{
    Test movie, next;
    init(&movie);
    init(&next);
    next.actor.id = 22;
    next.frame = 43;
    CHECK(seed_edit_track(&movie) && seed_edit_track(&next));
    movie.undoCount = 1;
    CHECK(mm_movie_step_actor_time(1, &movie.s));
    CHECK(movie.actorSeekFrame == 10 && movie.undo.actor_state.last_frame == 10 && !next.actorSeeks);
    movie.scenes.open = &next;
    CHECK(mm_movie_step_actor_time(-2, &movie.s));
    CHECK(next.actorSeekFrame == 41 && movie.undo.actor_state.last_frame == 41);
    CHECK(movie.actorSeeks == 1 && next.actorSeeks == 1 && movie.contentBindings == 1 && next.contentBindings == 1);
    CHECK(movie.actor.stage.owner.runtime.first == 10 && next.actor.stage.owner.runtime.first == 41);
    stage_fixture_dispose(&movie.actor.stage);
    stage_fixture_dispose(&next.actor.stage);
    return 0;
}
static void cursor(void *p) { event(p, CURSOR); }
static void size_sound(void *p, int alternate) { event(p, alternate ? SIZE_SOUND_ALTERNATE : SIZE_SOUND); }
static void world_dirty(void *p) { event(p, WORLD_DIRTY); }
static void mark_views(void *p) { event(p, MARK_VIEWS); }
static void drag_release(void *p, void *handle) { (void)p; release_undo(handle); }

static int actor_drag(void)
{
    static const int rotate_steps[] = {APPLY, INVALIDATE, COMMIT, UNDO_RELEASE, WORLD_DIRTY, MARK_VIEWS, CURSOR};
    static const int failure_steps[] = {APPLY, WORLD_DIRTY, MARK_VIEWS, CURSOR};
    Test t;
    MMActorDragUndoServices undo = {0};
    MMSceneSelectionServices selection = {0};
    MMSceneOwner owner = {0};
    MMMovieActorDrag drag;
    MMMovieActorDragInput input = {0};
    MMMovieActorDragServices services = {0};
    int axis, kind, tick;
    undo.context = &t;
    undo.commit = commit;
    undo.release = drag_release;
    selection.owner = &owner;
    services.selection = &selection;
    services.movie = &t.s;
    services.undo = &undo;
    services.view = &t;
    services.adjust_cursor = cursor;
    services.size_sound = size_sound;
    services.world_dirty = world_dirty;
    services.mark_views = mark_views;
    owner.selected_actor = &t.actor;
    for (axis = 0; axis < 3; ++axis)
    {
        MMActorEvent event;
        MMActorMatrix actual, expected;
        const unsigned short angle = axis == 1 ? 130 : 65406;
        const int axes[] = {MM_MATRIX_X, MM_MATRIX_Y, MM_MATRIX_Z};
        init(&t);
        t.selected = &t.fresh;
        CHECK(seed_edit_track(&t));
        memset(&drag, 0, sizeof(drag));
        drag.undo.single = &t.undo;
        t.undo.refs = 1;
        drag.undo.group = &t.copy;
        input.tool = MM_MOVIE_DRAG_ROTATE_X + axis;
        input.command = axis != 2;
        input.mouse.dxr = 3 * 65536L;
        input.mouse.dyr = -65536L;
        mm_matrix_identity(&expected);
        mm_matrix_rotate(&expected, axes[axis], angle, 1);
        mm_movie_actor_drag_sample(&drag, &input, &services);
        CHECK(mm_actor_events_get_fixed(t.actor.stage.owner.track.events, 1, &event) &&
              event.aet == (input.command ? MM_ACTOR_ROTATE_FORWARD : MM_ACTOR_ROTATE_HERE));
        CHECK(mm_actor_events_get_payload(t.actor.stage.owner.track.events, 1, &actual) &&
              !memcmp(&actual, &expected, sizeof(actual)));
        CHECK(!drag.undo.single && drag.undo.group == &t.copy && t.undo.refs == 1);
        CHECK(!t.sceneScopes && t.save_state.autosaveDirty && t.eventCount == 7 &&
              !memcmp(t.events, rotate_steps, sizeof(rotate_steps)));
        stage_fixture_dispose(&t.actor.stage);
    }

    init(&t);
    CHECK(seed_edit_track(&t));
    memset(&drag, 0, sizeof(drag));
    drag.undo.single = &t.undo;
    t.fail = FAIL_APPLY;
    mm_movie_actor_drag_sample(&drag, &input, &services);
    CHECK(drag.undo.single == &t.undo && !t.save_state.autosaveDirty && t.eventCount == 4 &&
          !memcmp(t.events, failure_steps, sizeof(failure_steps)));
    CHECK(mm_actor_events_count(t.actor.stage.owner.track.events) == 1);
    stage_fixture_dispose(&t.actor.stage);

    for (kind = MM_MOVIE_DRAG_RESIZE; kind <= MM_MOVIE_DRAG_SQUASH; ++kind)
    {
        const int squash = kind == MM_MOVIE_DRAG_SQUASH;
        init(&t);
        memset(&drag, 0, sizeof(drag));
        input.tool = kind;
        input.mouse.dyr = 0;
        for (tick = 0; tick < 5; ++tick)
        {
            MMActorEvent event;
            MMActorState *state = &t.actor.stage.owner.runtime.state;
            int pixels = tick < 2 ? 1 : tick == 2 ? 0 : -1;
            MMI32 factor = 65536L + (squash ? -65 : 65) * pixels;
            CHECK(seed_edit_track(&t));
            t.eventCount = 0;
            input.mouse.dxr = pixels * 65536L;
            mm_movie_actor_drag_sample(&drag, &input, &services);
            CHECK(mm_actor_events_get_fixed(t.actor.stage.owner.track.events, 1, &event) &&
                  event.aet == (squash ? MM_ACTOR_STRETCH : MM_ACTOR_SIZE) && t.bars == !squash);
            CHECK((squash ? state->transform.aevpull.rScaleX : state->transform.rScaleStep) == factor);
            CHECK(t.events[0] == (tick == 0 ? SIZE_SOUND : tick == 3 ? SIZE_SOUND_ALTERNATE : APPLY));
            CHECK(t.events[t.eventCount - 1] == CURSOR);
            stage_fixture_dispose(&t.actor.stage);
        }
    }

    init(&t);
    memset(&drag, 0, sizeof(drag));
    owner.selected_actor = NULL;
    input.tool = MM_MOVIE_DRAG_COMPOSE;
    input.command = 0;
    mm_movie_actor_drag_sample(&drag, &input, &services);
    CHECK(!t.eventCount);
    input.command = 1;
    mm_movie_actor_drag_sample(&drag, &input, &services);
    CHECK(t.eventCount == 2 && t.events[0] == CURSOR && t.events[1] == MARK_VIEWS);
    return 0;
}

static int seed_scene(Test *t)
{
    if (!mm_scene_owner_init(&t->scene_owner, t, 1, NULL))
        return 0;
    mm_scene_owner_set_movie(&t->scene_owner, t, &t->save_state);
    t->scene_owner.background = mm_background_owner_create(&background_host);
    t->scene_owner.data.transition = 1;
    return t->scene_owner.background != NULL;
}
static void dispose_scene(Test *t)
{
    const MMSceneOwnerServices owners = scene_owners(t);
    if (t->undo.refs)
        release_scene_edit_undo(t, &t->undo);
    mm_scene_owner_dispose(&t->scene_owner, &owners);
}
static int scene_edits(void)
{
    Test t, movie;
    MMMovieEditRequest q;
    MMTag tag = {2, NULL, MM_SOUND_TYPE, 5};
    MMTag external = {0};
    MMMovieSoundPlacement sound = {0};
    MMSceneTrack *track = &t.scene_owner.tracks[MM_SCENE_FRAMES];
    const MMSceneSound *packet;
    MMSceneSoundTag record;
    int kind, fail, missing;
    memset(&q, 0, sizeof(q));
    q.camera = 2;
    q.reason = 1;
    q.delay = 40;
    q.transition = 3;
    q.tag = &tag;
    q.volume = 101;
    q.style = 3;
    q.loop = 2;
    external = tag;
    external.cache = &t;
    sound.tag = &external;
    sound.loop = q.loop;
    sound.volume = q.volume;
    sound.style = q.style;
    for (kind = MM_MOVIE_EDIT_CAMERA; kind <= MM_MOVIE_EDIT_BACKGROUND_SOUND; ++kind)
        for (fail = 0; fail <= 1; ++fail)
        {
            MMSceneTrackEvent event;
            init(&t);
            init(&movie);
            CHECK(seed_scene(&t));
            movie.scenes.open = &t;
            t.scene_owner.data.currentFrame = 19;
            if (fail)
                t.fail = kind == MM_MOVIE_EDIT_CAMERA ? FAIL_CACHE :
                         kind == MM_MOVIE_EDIT_BACKGROUND_SOUND ? FAIL_APPLY : FAIL_COMMIT;
            if (kind == MM_MOVIE_EDIT_BACKGROUND_SOUND)
                CHECK(mm_movie_edit_place_sound(&sound, &movie.s) == !fail);
            else
                CHECK(mm_movie_edit_scene(kind, &q, &movie.s) == !fail);
            CHECK(movie.sceneScopes == 1 && t.sceneBindings == 1 && !movie.sceneBindings && !t.sceneScopes);
            CHECK(movie.save_state.autosaveDirty == (!fail && kind != MM_MOVIE_EDIT_BACKGROUND_SOUND));
            CHECK(movie.invalidates == (!fail && kind == MM_MOVIE_EDIT_CAMERA));
            CHECK(t.undo.refs == !fail && !movie.undo.refs);
            CHECK(track->rows.count == (MMU32)(!fail && kind != MM_MOVIE_EDIT_TRANSITION));
            CHECK(t.scene_owner.runtime.next_event == (MMI32)track->rows.count);
            if (track->rows.count)
                CHECK(mm_scene_track_get(track, 0, &event) && event.frame == 19);
            if (kind == MM_MOVIE_EDIT_CAMERA)
            {
                CHECK(t.camera == (fail ? 0 : 2) && t.cameraCloses == 1);
                CHECK(fail || (t.undo.background.camera == 0 && t.save_state.autosaveDirty == 1 &&
                               mm_scene_track_get(track, 0, &event) && event.kind == MM_SCENE_CHANGE_CAMERA));
            }
            if (kind == MM_MOVIE_EDIT_PAUSE)
            {
                CHECK(t.save_state.autosaveDirty == 1 && t.undo.pause.reason == 0 && t.undo.pause.delay == 0);
                if (!fail)
                {
                    MMI32 values[2];
                    memcpy(values, mm_scene_track_payload(track, 0, NULL), sizeof(values));
                    CHECK(mm_scene_track_get(track, 0, &event) && event.kind == MM_SCENE_PAUSE &&
                          values[0] == q.reason && values[1] == q.delay);
                }
            }
            if (kind == MM_MOVIE_EDIT_TRANSITION)
                CHECK(t.scene_owner.data.transition == (fail ? 1 : 3) && t.undo.transition.transition == 1);
            if (kind == MM_MOVIE_EDIT_BACKGROUND_SOUND)
            {
                CHECK(t.clears == fail && t.sceneSoundFrames == !fail);
                if (!fail)
                {
                    packet = mm_scene_track_payload(track, 0, NULL);
                    CHECK(mm_scene_track_get(track, 0, &event) && event.kind == MM_SCENE_PLAY_SOUND &&
                          packet->fLoop == 1 && t.undo.sound.style == q.style);
                    mm_scene_sound_get_tag(packet, 0, &record);
                    CHECK(record.child == 29 && same_tag(&record.tag, &tag) && external.cache == &t);
                }
            }
            dispose_scene(&t);
        }
    init(&movie);
    movie.scenes.open = NULL;
    for (kind = MM_MOVIE_EDIT_CAMERA; kind <= MM_MOVIE_EDIT_BACKGROUND_SOUND; ++kind)
        CHECK(!mm_movie_edit_scene(kind, &q, &movie.s));
    CHECK(!mm_movie_edit_place_sound(&sound, &movie.s));
    CHECK(movie.sceneScopes == 5 && !movie.eventCount);
    q.loop = 0;
    q.queue = 2;
    for (missing = 0; missing < 4; ++missing)
    {
        init(&t);
        open_movie_sound(&t);
        CHECK(seed_scene(&t));
        q.volume = (missing & 1) ? -1 : 101;
        q.style = (missing & 2) ? 0 : 3;
        CHECK(mm_movie_edit_scene(MM_MOVIE_EDIT_BACKGROUND_SOUND, &q, &t.s));
        packet = mm_scene_track_payload(track, 0, NULL);
        CHECK(packet->vlm == ((missing & 1) ? 83 : 101) && packet->sty == ((missing & 2) ? 4 : 3));
        CHECK(!t.sound_cache.live && t.sound_cache.destroyed == !!missing && t.save_state.autosaveDirty);
        CHECK(q.volume == ((missing & 1) ? -1 : 101) && q.style == ((missing & 2) ? 0 : 3));
        if (missing)
            CHECK(t.events[0] == SOUND_FETCH && t.events[1] == SOUND_RELEASE && t.events[2] == APPLY);
        else
            CHECK(t.events[0] == APPLY);
        dispose_scene(&t);
        lookup_sound_close(&t.sound_cache);
    }
    init(&t);
    CHECK(seed_scene(&t));
    tag.sid = 0;
    tag.type = MM_SOUND_CHUNK;
    fixture_chunk_seed_link(&t.archive, MM_SOUND_MOVIE, 10, MM_SOUND_SCENE, 20, 0);
    fixture_chunk_seed_link(&t.archive, MM_SOUND_SCENE, 20, MM_SOUND_CHUNK, 5, 12);
    fixture_chunk_seed_link(&t.archive, MM_SOUND_SCENE, 20, MM_SOUND_CHUNK, 6, 13);
    q.volume = 101;
    q.style = 3;
    CHECK(mm_movie_edit_scene(MM_MOVIE_EDIT_BACKGROUND_SOUND, &q, &t.s));
    CHECK(t.sceneInputNumber == 12 && tag.number == 5);
    release_scene_edit_undo(&t, &t.undo);
    tag.number = 6;
    CHECK(mm_movie_edit_scene(MM_MOVIE_EDIT_BACKGROUND_SOUND, &q, &t.s));
    packet = mm_scene_track_payload(track, 0, NULL);
    CHECK(packet->ctagc == 2 && t.undo.sound.sound && t.undo.sound.sound->ctagc == 1);
    CHECK(t.sceneInputNumber == 13 && tag.number == 6 && !tag.cache && t.movieSoundBindings == 4);
    dispose_scene(&t);
    init(&t);
    t.fail = FAIL_SOUND;
    open_movie_sound(&t);
    q.volume = -1;
    CHECK(!mm_movie_edit_scene(MM_MOVIE_EDIT_BACKGROUND_SOUND, &q, &t.s) && !t.sceneBindings && !t.sound_cache.live &&
          !t.save_state.autosaveDirty);
    CHECK(t.eventCount == 1 && t.events[0] == SOUND_FETCH && !t.sound_cache.destroyed);
    lookup_sound_close(&t.sound_cache);
    return 0;
}
static int seed_route(Actor *actor, MMI32 frame, int clipboard)
{
    MMActorRoutePoint point = {{0, 0, 0}, 0};
    MMActorEvent event = {0};
    const MMI32 action[] = {0, 0};
    MMActorOwner *owner = &actor->stage.owner;
    if (!stage_fixture_init(&actor->stage, frame))
        return 0;
    if (clipboard)
        point.dwr = 65536L;
    if (!mm_actor_path_insert(owner->track.route, 0, &point))
        return 0;
    if (clipboard)
    {
        point.xyz.dxr = 65536L;
        point.dwr = 0;
        return mm_actor_path_insert(owner->track.route, 1, &point);
    }
    owner->runtime.actor = actor->id;
    owner->runtime.state.actionEvent = 0;
    owner->runtime.state.nextEvent = 1;
    event.aet = MM_ACTOR_ACTION;
    event.nfrm = frame;
    return mm_actor_events_insert(owner->track.events, 0, sizeof(action), action, &event);
}
static void bind_clipboard_scene(void *p, MMSceneContentServices *out)
{
    Test *t = p;
    MMSceneContentServices content = {0};
    ++t->clipboardBindings;
    content.selection.owner = &t->scene_owner;
    content.actors = t->s.actors;
    *out = content;
}
static int with_clipboard_scene(void *p, MMMovieSceneOperation operation, void *request)
{
    Test *t = p;
    MMMovieSceneServices services = {0};
    ++t->clipboardScopes;
    services.state = &t->scenes;
    services.bind_content = bind_clipboard_scene;
    return operation(request, &services);
}
static int paste_route(Test *t, MMActorPath *route)
{
    MMActorClipboard clipboard = {0};
    clipboard.route_only = 1;
    clipboard.payload.track.route = route;
    return mm_movie_paste_actor_clipboard(&clipboard, with_clipboard_scene, &t->s);
}
static int pasting(void)
{
    Test t;
    int fault;
    const int failures[] = {0, FAIL_DUP, FAIL_PASTE, FAIL_UNDO, FAIL_COMMIT};
    for (fault = 0; fault < (int)(sizeof(failures) / sizeof(failures[0])); ++fault)
    {
        init(&t);
        CHECK(seed_route(&t.actor, t.frame, 0) && seed_route(&t.fresh, t.frame, 1));
        t.fail = failures[fault];
        t.scene_owner.selected_actor = &t.actor;
        t.selected = &t.fresh;
        CHECK(paste_route(&t, t.fresh.stage.owner.track.route) == !fault);
        CHECK(t.clipboardScopes == 1 && t.clipboardBindings == 1 && !t.placeCalls);
        CHECK(!t.copy.refs && t.undo.refs == !fault && t.save_state.autosaveDirty == !fault && t.invalidates == !fault);
        CHECK(mm_actor_path_count(t.actor.stage.owner.track.route) == (fault ? 1 : 2));
        CHECK(mm_actor_events_count(t.actor.stage.owner.track.events) == (fault ? 1 : 4));
        CHECK(mm_actor_path_count(t.fresh.stage.owner.track.route) == 2 &&
              !mm_actor_events_count(t.fresh.stage.owner.track.events));
        CHECK(t.restore == !!fault && !t.clears);
        if (!fault)
        {
            const MMActorUndoState *record = &t.undo.actor_state;
            CHECK(!record->actor && record->actor_id == t.actor.id && record->base->frame == t.frame);
            CHECK(mm_actor_path_count(record->track.track.route) == 1 &&
                  mm_actor_events_count(record->track.track.events) == 1);
            release_actor_undo(&t, &t.undo);
        }
        CHECK(!t.copy.refs && !t.undo.refs);
        stage_fixture_dispose(&t.fresh.stage);
        stage_fixture_dispose(&t.actor.stage);
    }
    init(&t);
    CHECK(!paste_route(&t, NULL) && t.error == MM_MOVIE_EDIT_NO_ACTOR && t.clipboardBindings == 1);
    t.scenes.open = NULL;
    t.error = -1;
    CHECK(!paste_route(&t, NULL) && t.error == -1 && t.clipboardScopes == 2 && t.clipboardBindings == 1);
    init(&t);
    t.switchSelection = 1;
    t.scene_owner.selected_actor = &t.actor;
    t.fail = FAIL_COMMIT;
    CHECK(seed_route(&t.actor, t.frame, 0) && seed_route(&t.fresh, t.frame, 1));
    t.fresh.stage.owner.runtime.actor = 6;
    t.fresh.stage.owner.runtime.state.cel = 123;
    CHECK(!paste_route(&t, t.fresh.stage.owner.track.route) && !t.undoOnFresh && t.undo.actor_state.actor_id == 5 &&
          t.scene_owner.selected_actor == &t.fresh && !t.copy.refs && !t.save_state.autosaveDirty);
    CHECK(mm_actor_path_count(t.actor.stage.owner.track.route) == 1 &&
          mm_actor_events_count(t.actor.stage.owner.track.events) == 1);
    CHECK(t.fresh.stage.owner.runtime.state.cel == 123 && mm_actor_path_count(t.fresh.stage.owner.track.route) == 2 &&
          !mm_actor_events_count(t.fresh.stage.owner.track.events));
    stage_fixture_dispose(&t.fresh.stage);
    stage_fixture_dispose(&t.actor.stage);
    return 0;
}

typedef struct ClipboardTest
{
    MMMovieSaveState save_state;
    MMMovieClipboardServices services;
    StageOwnerFixture stage;
    int has_scene, text_mode, route_only, formats, refs, paste_refs, text_success;
    int late_text, text_reads;
    int pasted, enabled_text, tool, text_queued, generic, diagnosis, cues;
    int sounds, invalidated;
} ClipboardTest;

static void *clip_scene(void *p)
{
    return ((ClipboardTest *)p)->has_scene ? p : 0;
}
static int clip_text_mode(void *p)
{
    return ((ClipboardTest *)p)->text_mode;
}
static void *clip_selected(void *p)
{
    return p;
}
static int clip_yes(void *p)
{
    return p != 0;
}
static int clip_empty(void *p)
{
    return !((ClipboardTest *)p)->formats;
}
static int clip_format(void *p, int kind, void **document)
{
    ClipboardTest *t = p;
    if (!(t->formats & (1 << kind)))
        return 0;
    if (document)
    {
        if (kind == MM_MOVIE_CLIP_TEXT_BOX && ++t->text_reads == 1 && t->late_text)
            return 0;
        *document = p;
        ++t->refs;
    }
    return 1;
}
static int clip_route(void *p)
{
    return ((ClipboardTest *)p)->route_only;
}
static void clip_release(void *p)
{
    --((ClipboardTest *)p)->refs;
}
static void clip_paste_actor(void *p, void *document)
{
    ClipboardTest *t = document;
    t->paste_refs = t->refs;
    ((ClipboardTest *)p)->pasted = 1 << MM_MOVIE_CLIP_ACTOR;
}
static int clip_with_text_paste(void *context, void *scene, void *document, MMTextBoxPasteApply apply)
{
    ClipboardTest *t = context;
    if (scene != t || document != t || apply != mm_text_box_clipboard_paste)
        return -82;
    t->paste_refs = t->refs;
    t->pasted = 1 << MM_MOVIE_CLIP_TEXT_BOX;
    return t->text_success;
}
static void clip_enable_text(void *p)
{
    ++((ClipboardTest *)p)->enabled_text;
}
static void clip_set_tool(void *p, int tool)
{
    ((ClipboardTest *)p)->tool = tool;
}
static void clip_cue(void *p, int tool)
{
    if (tool == MM_MOVIE_CLIP_PASTE)
        ++((ClipboardTest *)p)->cues;
}
static void clip_queue_text(void *p, void *text)
{
    ((ClipboardTest *)p)->text_queued += (text == p);
}
static void clip_queue_generic(void *p, int command)
{
    ((ClipboardTest *)p)->generic = command;
}
static void clip_diagnose(void *p, int code)
{
    ((ClipboardTest *)p)->diagnosis = code;
}
static int clip_no_shift(void *p) { (void)p; return 0; }
static void *clip_copy(void *p, int route, int through_end)
{
    ClipboardTest *t = p;
    if (route || through_end)
        return NULL;
    ++t->refs;
    return p;
}
static void clip_publish(void *p, void *document)
{
    ClipboardTest *t = document;
    (void)p;
    ++t->refs;
}
static int clip_sounds_enabled(void *p) { return ((ClipboardTest *)p)->sounds; }
static void clip_sounds(void *p, int value) { ((ClipboardTest *)p)->sounds = value; }
static int clip_delete_survivor(void *p, int through_end)
{
    ClipboardTest *t = p;
    const MMActorStageEditServices stage = stage_fixture_services(&t->stage);
    return !t->sounds && !through_end && mm_actor_owner_stage_edit(&t->stage.owner, 0, &stage);
}
static void clip_invalidate(void *p) { ++((ClipboardTest *)p)->invalidated; }
static void clip_init(ClipboardTest *t)
{
    MMMovieClipboardServices *s = &t->services;
    memset(t, 0, sizeof(*t));
    t->has_scene = 1;
    t->diagnosis = -1;
    s->context = t;
    s->scene = clip_scene;
    s->text_mode = clip_text_mode;
    s->selected_text = s->selected_actor = clip_selected;
    s->text_visible = s->text_selected = s->actor_visible = clip_yes;
    s->empty = clip_empty;
    s->format = clip_format;
    s->route_only = clip_route;
    s->release = clip_release;
    s->shift = clip_no_shift;
    s->copy_actor = clip_copy;
    s->publish = clip_publish;
    s->scene_sounds_enabled = clip_sounds_enabled;
    s->scene_sounds = clip_sounds;
    s->delete_actor = clip_delete_survivor;
    s->save_state = &t->save_state;
    s->invalidate = clip_invalidate;
    s->paste_actor = clip_paste_actor;
    s->with_text_paste = clip_with_text_paste;
    s->enable_text = clip_enable_text;
    s->cue = clip_cue;
    s->set_tool = clip_set_tool;
    s->queue_text = clip_queue_text;
    s->queue_generic = clip_queue_generic;
    s->diagnostic = clip_diagnose;
}
static int clipboard(void)
{
    ClipboardTest t;
    const int actor = 1 << MM_MOVIE_CLIP_ACTOR, text_box = 1 << MM_MOVIE_CLIP_TEXT_BOX;

    clip_init(&t);
    t.formats = actor;
    mm_movie_clipboard_click(MM_MOVIE_CLIP_PASTE, 1, &t.services);
    CHECK(!t.refs && !t.pasted && !t.cues);
    t.route_only = 1;
    mm_movie_clipboard_click(MM_MOVIE_CLIP_PASTE, 0, &t.services);
    CHECK(!t.refs && !t.pasted && !t.cues);
    mm_movie_clipboard_click(MM_MOVIE_CLIP_PASTE, 1, &t.services);
    CHECK(!t.refs && t.pasted == actor && t.paste_refs == 2 && t.cues == 1);

    clip_init(&t);
    t.formats = actor;
    t.has_scene = 0;
    mm_movie_clipboard_command(MM_MOVIE_CLIP_PASTE, &t.services);
    CHECK(!t.refs && !t.pasted && t.cues == 1 && t.diagnosis == MM_MOVIE_CLIP_NO_SCENE);
    t.formats = text_box;
    mm_movie_clipboard_command(MM_MOVIE_CLIP_PASTE, &t.services);
    CHECK(!t.refs && !t.pasted && t.cues == 1);

    clip_init(&t);
    t.text_mode = 1;
    mm_movie_clipboard_command(MM_MOVIE_CLIP_COPY_TOOL, &t.services);
    CHECK(t.text_queued == 1 && t.generic == MM_MOVIE_CLIP_COPY && !t.tool);
    mm_movie_clipboard_command(MM_MOVIE_CLIP_PASTE_TOOL, &t.services);
    CHECK(t.text_queued == 2 && t.generic == MM_MOVIE_CLIP_PASTE && !t.tool);
    t.formats = actor;
    t.route_only = 1;
    mm_movie_clipboard_command(MM_MOVIE_CLIP_PASTE_TOOL, &t.services);
    CHECK(t.tool == MM_MOVIE_CLIP_PASTE && t.text_queued == 2 && !t.refs && !t.pasted);
    mm_movie_clipboard_command(MM_MOVIE_CLIP_PASTE, &t.services);
    CHECK(!t.refs && !t.pasted && t.diagnosis == MM_MOVIE_CLIP_UNSUPPORTED && t.text_queued == 3);
    t.route_only = 0;
    mm_movie_clipboard_command(MM_MOVIE_CLIP_PASTE_TOOL, &t.services);
    CHECK(t.pasted == actor && t.text_queued == 3 && t.paste_refs == 1 && !t.refs);
    t.formats = actor | text_box;
    mm_movie_clipboard_command(MM_MOVIE_CLIP_PASTE_TOOL, &t.services);
    CHECK(t.pasted == text_box && !t.enabled_text && t.cues == 3 && !t.refs);
    t.text_success = 1;
    mm_movie_clipboard_command(MM_MOVIE_CLIP_PASTE, &t.services);
    CHECK(t.enabled_text == 1 && t.cues == 4 && !t.refs);

    clip_init(&t);
    t.formats = text_box;
    t.late_text = 1;
    t.text_success = 1;
    mm_movie_clipboard_command(MM_MOVIE_CLIP_PASTE, &t.services);
    CHECK(t.text_reads == 2 && t.pasted == text_box && t.paste_refs == 1 && !t.refs);
    CHECK(!t.enabled_text && t.cues == 1);

    clip_init(&t);
    t.formats = text_box;
    t.text_success = -73;
    mm_movie_clipboard_command(MM_MOVIE_CLIP_PASTE, &t.services);
    CHECK(t.pasted == text_box && t.paste_refs == 1 && !t.refs && !t.enabled_text && !t.cues);

    clip_init(&t);
    t.formats = text_box;
    t.late_text = 1;
    t.text_success = -73;
    mm_movie_clipboard_command(MM_MOVIE_CLIP_PASTE, &t.services);
    CHECK(t.text_reads == 2 && t.pasted == text_box && t.paste_refs == 1 && !t.refs && !t.cues);

    clip_init(&t);
    CHECK(stage_fixture_init(&t.stage, 1));
    {
        const MMActorStageEditServices stage = stage_fixture_services(&t.stage);
        CHECK(mm_actor_owner_stage_edit(&t.stage.owner, 1, &stage));
    }
    t.stage.owner.runtime.state.frame = 2;
    t.sounds = 1;
    mm_movie_clipboard_click(MM_MOVIE_CLIP_CUT, 1, &t.services);
    CHECK(t.sounds && t.stage.exits == 1 && !t.stage.owner.runtime.state.onStage);
    CHECK(t.save_state.autosaveDirty && t.invalidated == 1 && t.refs == 1);
    clip_release(&t);
    stage_fixture_dispose(&t.stage);
    return 0;
}

static int insertion(void)
{
    Test t;
    MMTag tag;
    int fault;
    memset(&tag, 0, sizeof(tag));
    for (fault = 0; fault <= 1; ++fault)
    {
        init(&t);
        t.fail = fault == 0 ? FAIL_CACHE : FAIL_NEW_ACTOR;
        CHECK(!actor_command(&t, MM_MOVIE_ACTOR_INSERT, 0, &tag));
        CHECK(t.begin == 1 && t.end == 1 && t.events[0] == BEGIN && t.events[1] == CACHE && t.events[2] == END &&
              !t.cacheBackground);
        CHECK(!t.fresh.refs && !t.save_state.autosaveDirty && !t.invalidates);
    }
    return 0;
}
static int allow(void *p) { (void)p; return 1; }
static int write_background_scene(void *p, void *scene, MMU32 *number)
{
    Test *t = p;
    (void)scene;
    *number = 123;
    fixture_chunk_add(&t->archive, MM_SCENE_CHUNK, *number);
    return 1;
}
static int adopt_background_scene(void *p, MMU32 movie, const MMChunkChild *child)
{
    Test *t = p;
    if (movie != FIXTURE_MOVIE_ROOT || child->type != MM_SCENE_CHUNK ||
        child->number != 123 || child->slot != (MMU32)t->data.sceneCount)
        abort();
    return 1;
}
static MMChunkEdit edit_background_movie(void *p)
{
    Test *t = p;
    MMChunkEdit edit = fixture_chunk_edit(&t->archive);
    edit.walk_allocator = &t->archive_allocator;
    return edit;
}
static void *resize_background_archive(void *p, void *bytes, MMU32 before, MMU32 after, int priority)
{
    Test *t = p;
    (void)before;
    (void)priority;
    /* The failed command must restore the order even when fresh storage is unavailable. */
    if (t->backgroundAttempts && (t->fail == FAIL_BACKGROUND || t->fail == FAIL_NEW_UNDO || t->fail == FAIL_COMMIT))
        return NULL;
    return realloc(bytes, after);
}
static void release_background_archive(void *p, void *bytes, MMU32 size)
{
    (void)p;
    (void)size;
    free(bytes);
}
static MMI32 background_frame(void *p)
{
    return ((Test *)p)->selectedFrame;
}
static int background_seek(void *p, MMI32 value)
{
    ((Test *)p)->selectedFrame = value;
    return 1;
}
static int background_first(void *p)
{
    return background_seek(p, 1);
}
static void save_background_archive(void *p)
{
    ++((Test *)p)->archiveSaves;
}
static MMMovieSceneServices background_scenes(Test *t)
{
    MMMovieSceneServices s = {0};
    s.context = t;
    s.state = &t->scenes;
    s.movie = &t->data;
    s.save_state = &t->save_state;
    s.autosave = s.make_resources = s.use_temporary = allow;
    s.stop_loops = s.memory_cleanup = ignore_change;
    s.create = create_background_scene;
    s.session.graph = background_movie_graph;
    s.read = read_background_scene;
    s.start = allow;
    s.seek_first = background_first;
    s.current_frame = background_frame;
    s.seek_frame = background_seek;
    s.bind_edit = bind_scene_edit;
    s.close = s.retain = s.release = ignore_change;
    s.sound_frame = s.scene_change = s.invalidate = ignore_change;
    s.edit = edit_background_movie;
    s.write = write_background_scene;
    s.save = save_background_archive;
    s.remove_actors = s.add_actors = s.rollcall_changed = ignore_change;
    s.sounds_enabled = sounds;
    s.play_sound = play;
    s.flush_sound = flush;
    s.new_undo = new_scene_undo;
    s.add_undo = commit_scene_undo;
    s.release_undo = release_undo;
    return s;
}
static int with_background_scenes(void *p, MMMovieSceneOperation operation, void *request)
{
    Test *t = p;
    const MMMovieSceneServices scenes = background_scenes(t);
    ++t->sceneScopes;
    return operation(request, &scenes);
}
static int seed_background(Test *t)
{
    MMTag tag = {2, NULL, 4, 11};
    MMSceneTrackEvent event;
    event.frame = 0;
    event.kind = MM_SCENE_SET_BACKGROUND;
    t->data.resources = t;
    t->data.movieNumber = FIXTURE_MOVIE_ROOT;
    fixture_scene_archive_init(&t->archive, t->data.sceneCount);
    t->archive.observer = t;
    t->archive.before_insert = adopt_background_scene;
    t->archive.before_unlink = delete_background_scene;
    t->archive_allocator.context = t;
    t->archive_allocator.resize = resize_background_archive;
    t->archive_allocator.release = release_background_archive;
    t->selectedFrame = 9;
    if (!seed_scene(t))
        return 0;
    t->scene_owner.background_tag = tag;
    return mm_scene_track_insert(&t->scene_owner.tracks[MM_SCENE_STARTS], 0, sizeof(tag), &tag, &event);
}
static int backgrounds(void)
{
    Test t;
    MMTag tag = {2, NULL, 4, 5};
    int fault, enabled;
    for (enabled = 0; enabled <= 1; ++enabled)
        for (fault = 0; fault < 6; ++fault)
        {
            init(&t);
            t.s.with_scenes = with_background_scenes;
            CHECK(seed_background(&t));
            t.scene_owner.data.lastFrame = t.scene_owner.data.firstFrame + 1;
            t.soundEnabled = enabled;
            t.fail = fault == 1   ? FAIL_CACHE
                     : fault == 2 ? FAIL_NEW_SCENE
                     : fault == 3 ? FAIL_BACKGROUND
                     : fault == 4 ? FAIL_NEW_UNDO
                     : fault == 5 ? FAIL_COMMIT
                                  : 0;
            CHECK(mm_movie_add_background(&tag, &t.s) == !fault && t.sceneScopes == 1);
            CHECK(t.begin == 1 && t.end == 1 && t.cacheBackground && t.save_state.autosaveDirty == !fault &&
                  t.invalidates == !fault);
            CHECK(t.newScene == (fault != 1) && t.removeScene == (fault >= 3));
            CHECK(t.data.sceneCount == (fault ? 3 : 4) && t.scenes.index == (fault ? 2 : 3));
            CHECK(t.played == (enabled && !fault) && t.flushed == ((!enabled && !fault) || fault >= 3));
            CHECK(t.archiveSaves == !fault && t.selectedFrame == (fault ? 9 : 1));
            CHECK(fixture_scene_slot(&t.archive, 100) == 0 && fixture_scene_slot(&t.archive, 101) == 1 &&
                  fixture_scene_slot(&t.archive, 102) == 2 && fixture_scene_slot(&t.archive, 123) == (fault ? -1 : 3));
            CHECK(t.undo.refs == !fault && !t.clears);
            if (fault >= 3)
                CHECK(t.removedIndex == 3);
            if (fault == 5)
                CHECK(t.notify == MM_MOVIE_UNDO_DISABLED && t.events[t.eventCount - 2] == UNDO_RELEASE &&
                      t.events[t.eventCount - 1] == REMOVE_SCENE);
            if (!fault)
                CHECK(t.undo.base.scene == 3 && t.undo.base.frame == 9 && t.bars &&
                      t.scene_owner.background_tag.number == tag.number &&
                      t.undo.scene.operation == MM_MOVIE_INSERT_SCENE && t.undo.scene.index == 3 &&
                      same_tag(&t.undo.scene.saved.background, &tag));
            if (t.scenes.open)
                dispose_scene(&t);
            mm_movie_session_close(t.data.session);
        }
    init(&t);
    t.s.with_scenes = with_background_scenes;
    t.scenes.open = 0;
    t.scenes.index = -1;
    t.data.title.count = 0;
    t.fail = FAIL_NEW_SCENE;
    CHECK(!mm_movie_add_background(&tag, &t.s) && t.defaults == 1 && t.data.title.count == 7 &&
          !t.removeScene);
    for (fault = 0; fault < 4; ++fault)
    {
        init(&t);
        t.s.with_scenes = with_background_scenes;
        CHECK(seed_background(&t));
        mm_background_owner_camera(t.scene_owner.background)->current = t.camera = 2;
        t.fail = fault == 1 ? FAIL_BACKGROUND : fault == 2 ? FAIL_NEW_UNDO : fault == 3 ? FAIL_COMMIT : 0;
        CHECK(mm_movie_add_background(&tag, &t.s) == !fault && t.sceneScopes == 1);
        CHECK(!t.newScene && !t.removeScene && !t.played && t.undo.refs == !fault);
        /* Replacing an existing background marks the movie before loading its resources. */
        CHECK(t.save_state.autosaveDirty);
        CHECK(t.scene_owner.tracks[MM_SCENE_STARTS].rows.count == 1);
        CHECK(t.scene_owner.background_tag.number == (fault ? 11 : tag.number));
        if (fault)
            CHECK(t.error == MM_MOVIE_EDIT_BACKGROUND_FAILED && !t.clears);
        else
            CHECK(t.undo.background.background && t.undo.background.tag.number == 11 &&
                  t.undo.background.camera == 2);
        dispose_scene(&t);
    }
    return 0;
}
typedef struct MovieViewReleaseProbe
{
    char order[12];
    unsigned count;
} MovieViewReleaseProbe;

static void view_release_event(MovieViewReleaseProbe *probe, char event)
{
    if (probe->count + 1 < sizeof(probe->order))
    {
        probe->order[probe->count++] = event;
        probe->order[probe->count] = 0;
    }
}

static void view_release_ports(void *context)
{
    view_release_event(context, 'p');
}

typedef struct ViewTagCache
{
    MovieViewReleaseProbe *probe;
    int references;
    char retained, released;
} ViewTagCache;

static void view_retain_tag(void *context)
{
    ViewTagCache *cache = (ViewTagCache *)context;
    if (cache->references <= 0)
        view_release_event(cache->probe, '!');
    ++cache->references;
    view_release_event(cache->probe, cache->retained);
}

static void view_release_tag(void *context)
{
    ViewTagCache *cache = (ViewTagCache *)context;
    --cache->references;
    view_release_event(cache->probe, cache->released);
}

static const MMTagServices view_tag_services = {
    NULL, view_retain_tag, view_release_tag, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL
};

static void view_release_handle(void *context, void *handle)
{
    view_release_event(context, *(char *)handle);
}

static int view_lifecycle(void)
{
    MMMovieViewState view = {0};
    MMSceneOwner origin = {0};
    MovieViewReleaseProbe probe = {{0}, 0};
    ViewTagCache cache = {NULL, 1, 'T', 't'};
    MMTag local = {0, NULL, MM_SOUND_CHUNK, 11};
    MMActorDragUndoServices undo = {0};
    MMActorOwnerServices actors = {0};
    MMMovieViewReleaseServices release;
    char single = 'u', group = 'g', selected = 's', placed = 'a';
    undo.context = actors.context = &probe;
    undo.release = actors.release = view_release_handle;
    release.release_port = view_release_ports;
    release.tags = &view_tag_services;
    release.undo = &undo;
    release.actors = &actors;

    view.width = view.height = 20;
    view.tool = 27;
    view.respect_ground = 1;
    view.drag.undo.single = &single;
    view.drag.undo.group = &group;
    view.selection.target = &selected;
    view.selection.origin = &origin;
    view.selection.cancelled = 1;
    view.placement.actor = &placed;
    mm_movie_view_init(&view, 641, 359);
    CHECK(view.width == 641 && view.height == 359 && view.tool == MM_MOVIE_TOOL_COMPOSE);
    CHECK(view.tool_tag.sid == MM_MOVIE_VIEW_NO_TOOL_TAG && !view.tool_tag.cache);
    CHECK(view.recording.replace && !view.respect_ground);
    CHECK(view.drag.undo.single == &single && view.selection.target == &selected && view.placement.actor == &placed);

    cache.probe = &probe;
    local.cache = &cache;
    mm_movie_view_set_tool_tag(&view, &local, &view_tag_services);
    CHECK(cache.references == 2 && !strcmp(probe.order, "T"));
    mm_tag_close(&local, &view_tag_services);
    probe.count = 0;
    view.frame_cache.indexed = &probe;
    view.recording.actor = &placed;
    view.recording.scene = &selected;
    view.recording.replace = 0;
    view.recording.restore_default = 1;
    mm_movie_view_dispose(&view, &release);
    CHECK(!strcmp(probe.order, "ptugsa") && cache.references == 0);
    CHECK(view.tool_tag.sid == MM_MOVIE_VIEW_NO_TOOL_TAG && !view.tool_tag.cache);
    CHECK(!view.drag.undo.single && !view.drag.undo.group && !view.placement.actor);
    CHECK(!view.selection.target && !view.selection.origin && !view.selection.cancelled);
    CHECK(!view.recording.actor && !view.recording.scene && !view.recording.restore_default && view.recording.replace);

    probe.count = 0;
    probe.order[0] = 0;
    release.release_port = NULL;
    mm_movie_view_dispose(&view, &release);
    CHECK(!probe.count);
    return 0;
}

typedef struct FrameCacheProbe FrameCacheProbe;
typedef struct FrameCachePort
{
    FrameCacheProbe *probe;
    int depth, released;
} FrameCachePort;

struct FrameCacheProbe
{
    MMMovieViewFrameCache cache;
    const MMMovieViewFrameServices *services;
    MMPixelRect native, allocated;
    FrameCachePort ports[6];
    int count, allocations, drawing_guard, reentered, fault;
    char trace[12];
};

static void frame_cache_event(FrameCacheProbe *probe, char step)
{
    probe->trace[probe->count++] = step;
    probe->trace[probe->count] = '\0';
}

static int frame_cache_bounds(void *context, MMPixelRect *out)
{
    FrameCacheProbe *probe = (FrameCacheProbe *)context;
    frame_cache_event(probe, 'G');
    *out = probe->native;
    return 1;
}

static int frame_cache_alloc(void *context, const MMPixelRect *bounds, int depth, void **out)
{
    FrameCacheProbe *probe = (FrameCacheProbe *)context;
    FrameCachePort *port;
    frame_cache_event(probe, depth == 8 ? 'I' : 'R');
    if (probe->fault == depth)
        return 0;
    probe->allocated = *bounds;
    port = &probe->ports[probe->allocations++];
    port->probe = probe;
    port->depth = depth;
    *out = port;
    return 1;
}

static void frame_cache_release(void *value)
{
    FrameCachePort *port = (FrameCachePort *)value;
    ++port->released;
    frame_cache_event(port->probe, port->depth == 8 ? 'i' : 'r');
}

static int frame_cache_draw(void *context, void *indexed, const MMPixelRect *bounds)
{
    FrameCacheProbe *probe = (FrameCacheProbe *)context;
    void *nested = indexed;
    int status;
    frame_cache_event(probe, 'D');
    if (probe->reentered || indexed != probe->cache.indexed || bounds->right != probe->cache.bounds.right)
        return -7;
    probe->reentered = 1;
    status = mm_movie_view_cached_frame(&probe->cache, 2, 1, 0, probe->services, &nested);
    probe->reentered = 0;
    if (status == 0 && !nested)
        ++probe->drawing_guard;
    return probe->fault == 'D' ? -2 : 1;
}

static int frame_cache_convert(void *context, void *indexed, void *rgb, const MMPixelRect *bounds)
{
    FrameCacheProbe *probe = (FrameCacheProbe *)context;
    frame_cache_event(probe, 'C');
    if (indexed != probe->cache.indexed || rgb != probe->cache.rgb || bounds->bottom != probe->cache.bounds.bottom)
        return -7;
    return probe->fault == 'C' ? -3 : 1;
}

static int frame_cache_read(FrameCacheProbe *probe, int scale, int redraw, int indexed,
                            int expected, void *value, const char *trace)
{
    void *port = probe;
    probe->count = 0;
    probe->trace[0] = '\0';
    return mm_movie_view_cached_frame(&probe->cache, scale, redraw, indexed, probe->services, &port) == expected &&
           port == value && !strcmp(probe->trace, trace);
}

static int view_frame_cache(void)
{
    FrameCacheProbe probe = {0};
    MMMovieViewFrameServices services = {
        NULL, frame_cache_bounds, frame_cache_alloc, frame_cache_release, frame_cache_draw, frame_cache_convert
    };
    services.context = &probe;
    probe.services = &services;
    probe.native.left = -10;
    probe.native.top = 10;
    probe.native.right = 90;
    probe.native.bottom = 60;
    CHECK(frame_cache_read(&probe, 2, 0, 1, 0, NULL, "G"));
    CHECK(frame_cache_read(&probe, 2, 1, 1, 1, &probe.ports[0], "GID"));
    CHECK(probe.allocated.left == 0 && probe.allocated.top == 0 && probe.allocated.right == 200 &&
          probe.allocated.bottom == 100 && probe.cache.serial == 1 && probe.drawing_guard == 1);
    CHECK(frame_cache_read(&probe, 2, 0, 1, 1, &probe.ports[0], "G"));
    probe.fault = 32;
    CHECK(frame_cache_read(&probe, 2, 0, 0, 0, NULL, "GR"));
    probe.fault = 'C';
    CHECK(frame_cache_read(&probe, 2, 0, 0, -3, NULL, "GRC"));
    probe.fault = 0;
    CHECK(frame_cache_read(&probe, 2, 0, 0, 1, &probe.ports[1], "GC"));
    CHECK(frame_cache_read(&probe, 2, 0, 0, 1, &probe.ports[1], "G"));

    probe.fault = 8;
    CHECK(frame_cache_read(&probe, 4, 0, 1, 0, NULL, "G"));
    CHECK(frame_cache_read(&probe, 4, 1, 1, 0, NULL, "GI"));
    CHECK(frame_cache_read(&probe, 2, 0, 0, 1, &probe.ports[1], "G"));
    probe.fault = 'D';
    CHECK(frame_cache_read(&probe, 4, 1, 1, -2, NULL, "GIriD"));
    CHECK(probe.ports[0].released == 1 && probe.ports[1].released == 1 && probe.cache.serial == 1 && !probe.cache.drawing);
    CHECK(frame_cache_read(&probe, 4, 0, 1, 0, NULL, "G"));
    probe.fault = 0;
    CHECK(frame_cache_read(&probe, 4, 1, 0, 1, &probe.ports[3], "GDRC"));
    CHECK(probe.allocated.right == 400 && probe.allocated.bottom == 200 && probe.cache.serial == 2);
    probe.cache.serial = 0xffffffffUL;
    CHECK(frame_cache_read(&probe, 4, 1, 1, 1, &probe.ports[2], "GD") && probe.cache.serial == 0);
    CHECK(frame_cache_read(&probe, 4, 0, 0, 1, &probe.ports[3], "GC"));
    CHECK(frame_cache_read(&probe, 1, 0, 0, 0, NULL, ""));
    CHECK(frame_cache_read(&probe, 1, 1, 0, 0, NULL, "ri"));
    CHECK(frame_cache_read(&probe, 1, 1, 0, 0, NULL, ""));
    CHECK(!probe.cache.indexed && !probe.cache.rgb && probe.ports[2].released == 1 && probe.ports[3].released == 1);

    probe.native.right = probe.native.left;
    CHECK(frame_cache_read(&probe, 2, 1, 1, 0, NULL, "G"));
    probe.native.left = 0;
    probe.native.right = 2147483647L;
    CHECK(frame_cache_read(&probe, 2, 1, 1, 0, NULL, "G"));
    return 0;
}

typedef struct MovieOnlyProbe
{
    MMMovieOnlyPresentation state;
    MMMovieOnlyRequest frame, publish, pause;
    char trace[10];
    int count, scene, movie, scale, paused, cached, source, published;
    int cursor, active_when_cursor_changed;
    char fail;
} MovieOnlyProbe;

static int movie_only_call(void *context, MMMovieOnlyEffect effect, MMMovieOnlyRequest *request)
{
    static const char effects[] = "VFCSEHUIBQNOP";
    MovieOnlyProbe *probe = (MovieOnlyProbe *)context;
    const char step = effects[effect];
    probe->trace[probe->count++] = step;
    probe->trace[probe->count] = '\0';
    if (step == probe->fail)
        return -2;
    switch (effect)
    {
    case MM_MOVIE_ONLY_READ_VIEW:
        request->viewport.left = 48;
        request->viewport.top = 100;
        request->viewport.right = 592;
        request->viewport.bottom = 406;
        request->scale = probe->scale;
        return probe->scene;
    case MM_MOVIE_ONLY_FRAME:
        probe->frame = *request;
        return probe->cached;
    case MM_MOVIE_ONLY_SET_SOURCE:
        return probe->source;
    case MM_MOVIE_ONLY_HIDE_CURSOR:
    case MM_MOVIE_ONLY_SHOW_CURSOR:
        probe->active_when_cursor_changed = probe->state.active;
        probe->cursor += effect == MM_MOVIE_ONLY_HIDE_CURSOR ? -1 : 1;
        break;
    case MM_MOVIE_ONLY_READ_PLAYBACK:
        request->paused = probe->paused;
        request->scale = probe->scale;
        return probe->movie;
    case MM_MOVIE_ONLY_DRAW_PAUSE:
        probe->pause = *request;
        break;
    case MM_MOVIE_ONLY_PUBLISH:
        probe->publish = *request;
        return probe->published;
    default:
        break;
    }
    return 1;
}

static int movie_only_presentation(void)
{
    MovieOnlyProbe probe = {0};
    MMMovieOnlyServices services = {NULL, movie_only_call};
    services.context = &probe;

    CHECK(mm_movie_only_present(&probe.state, 1, 0, &services) == 0 && !probe.count);
    CHECK(mm_movie_only_present(&probe.state, 0, 0, &services) == 1 && !strcmp(probe.trace, "B"));
    CHECK(mm_movie_only_end(&probe.state, &services) == 0 && !strcmp(probe.trace, "B"));
    CHECK(mm_movie_only_accepts_pointer(&probe.state, 0, 1, 0, 0));
    probe.count = 0;
    CHECK(mm_movie_only_begin(&probe.state, &services) == 0 && !strcmp(probe.trace, "V"));
    probe.count = 0;
    probe.scene = 1;
    probe.scale = 2;
    CHECK(mm_movie_only_begin(&probe.state, &services) == 0 && !strcmp(probe.trace, "VF"));
    CHECK(probe.frame.redraw && probe.frame.indexed && !probe.state.active);
    probe.count = 0;
    probe.cached = 1;
    CHECK(mm_movie_only_begin(&probe.state, &services) == 0 && !strcmp(probe.trace, "VFCS"));
    CHECK(!probe.state.active && !probe.cursor);
    probe.count = 0;
    probe.source = 1;
    probe.scale = 1;
    CHECK(mm_movie_only_begin(&probe.state, &services) == 1 && !strcmp(probe.trace, "VCSH"));
    CHECK(probe.state.active && probe.active_when_cursor_changed && probe.cursor == -1);
    CHECK(mm_movie_only_begin(&probe.state, &services) == 0 && !strcmp(probe.trace, "VCSH"));
    CHECK(mm_movie_only_accepts_pointer(&probe.state, 1, 0, 48, 100));
    CHECK(mm_movie_only_accepts_pointer(&probe.state, 1, 0, 591, 405));
    CHECK(!mm_movie_only_accepts_pointer(&probe.state, 1, 0, 592, 405));
    CHECK(!mm_movie_only_accepts_pointer(&probe.state, 1, 0, 591, 406));
    CHECK(!mm_movie_only_accepts_pointer(&probe.state, 1, 1, 48, 100));
    CHECK(!mm_movie_only_accepts_pointer(&probe.state, 0, 0, 48, 100));

    probe.count = 0;
    CHECK(mm_movie_only_present(&probe.state, 0, 0, &services) == 0 && !strcmp(probe.trace, "Q"));
    probe.count = 0;
    probe.movie = 1;
    probe.cached = 0;
    CHECK(mm_movie_only_present(&probe.state, 0, 0, &services) == 1 && !strcmp(probe.trace, "QFC"));
    probe.count = 0;
    probe.cached = probe.published = 1;
    probe.scale = 2;
    CHECK(mm_movie_only_present(&probe.state, 0, 0, &services) == 1 && !strcmp(probe.trace, "QFP"));
    CHECK(!probe.frame.redraw && probe.frame.indexed && probe.publish.target.right == 1088 &&
          probe.publish.target.bottom == 612);

    probe.count = 0;
    probe.paused = 1;
    CHECK(mm_movie_only_present(&probe.state, 0, 0, &services) == 1 && !strcmp(probe.trace, "QNFOP"));
    CHECK(!probe.frame.redraw && !probe.frame.indexed && !probe.publish.indexed);
    CHECK(probe.pause.center_x == 320 && probe.pause.title_y == 233 && probe.pause.prompt_y == 276);
    CHECK(probe.pause.pause_box.left == 72 && probe.pause.pause_box.top == 198 &&
          probe.pause.pause_box.right == 568 && probe.pause.pause_box.bottom == 308);
    probe.count = 0;
    CHECK(mm_movie_only_present(&probe.state, 0, 1, &services) == 1 && !strcmp(probe.trace, "QNFC"));
    probe.count = 0;
    probe.published = 0;
    CHECK(mm_movie_only_present(&probe.state, 0, 0, &services) == 1 && !strcmp(probe.trace, "QNFOPC"));
    probe.count = 0;
    probe.fail = 'O';
    CHECK(mm_movie_only_present(&probe.state, 0, 0, &services) == -2 && !strcmp(probe.trace, "QNFO"));
    probe.count = 0;
    CHECK(mm_movie_only_end(&probe.state, &services) == 1 && !strcmp(probe.trace, "EUI"));
    CHECK(!probe.state.active && !probe.active_when_cursor_changed && !probe.cursor);
    probe.count = 0;
    probe.fail = 0;
    probe.scale = 4;
    CHECK(mm_movie_only_begin(&probe.state, &services) == 1 && !strcmp(probe.trace, "VFCSH"));
    CHECK(probe.frame.redraw && probe.frame.indexed && probe.state.active);
    CHECK(mm_movie_only_end(&probe.state, &services) == 1 && !probe.cursor);
    return 0;
}

static int studio_window_shortcuts(void)
{
    MMMovieOnlyPresentation state = {0};
    MMStudioWindowInput input = {MM_STUDIO_WINDOW_KEY_DOWN, 32, 0, 0};
    CHECK(mm_studio_window_shortcut(&state, &input, 1, 1) == MM_STUDIO_WINDOW_UNHANDLED);
    state.active = 1;
    CHECK(mm_studio_window_shortcut(&state, &input, 1, 1) == MM_STUDIO_WINDOW_TOGGLE_PAUSE);
    CHECK(mm_studio_window_shortcut(&state, &input, 0, 0) == MM_STUDIO_WINDOW_CONSUME);
    input.repeat = 1;
    CHECK(mm_studio_window_shortcut(&state, &input, 1, 1) == MM_STUDIO_WINDOW_CONSUME);
    input.key = MM_MOVIE_KEY_ESCAPE;
    CHECK(mm_studio_window_shortcut(&state, &input, 1, 1) == MM_STUDIO_WINDOW_CONSUME);
    input.repeat = 0;
    CHECK(mm_studio_window_shortcut(&state, &input, 1, 1) == MM_STUDIO_WINDOW_STOP_PLAYBACK);
    CHECK(mm_studio_window_shortcut(&state, &input, 1, 0) == MM_STUDIO_WINDOW_END_MOVIE_ONLY);
    CHECK(mm_studio_window_shortcut(&state, &input, 0, 0) == MM_STUDIO_WINDOW_CONSUME);
    input.modifiers = MM_STUDIO_WINDOW_ALT;
    CHECK(mm_studio_window_shortcut(&state, &input, 1, 1) == MM_STUDIO_WINDOW_CONSUME);
    input.key = 13;
    CHECK(mm_studio_window_shortcut(&state, &input, 1, 1) == MM_STUDIO_WINDOW_TOGGLE_FULLSCREEN);
    input.repeat = 1;
    CHECK(mm_studio_window_shortcut(&state, &input, 1, 1) == MM_STUDIO_WINDOW_CONSUME);
    state.active = 0;
    CHECK(mm_studio_window_shortcut(&state, &input, 0, 0) == MM_STUDIO_WINDOW_CONSUME);
    input.repeat = 0;
    CHECK(mm_studio_window_shortcut(&state, &input, 0, 0) == MM_STUDIO_WINDOW_TOGGLE_FULLSCREEN);
    input.kind = MM_STUDIO_WINDOW_CHARACTER;
    CHECK(mm_studio_window_shortcut(&state, &input, 0, 0) == MM_STUDIO_WINDOW_UNHANDLED);
    state.active = 1;
    CHECK(mm_studio_window_shortcut(&state, &input, 1, 1) == MM_STUDIO_WINDOW_CONSUME);
    input.kind = MM_STUDIO_WINDOW_OTHER;
    CHECK(mm_studio_window_shortcut(&state, &input, 1, 1) == MM_STUDIO_WINDOW_UNHANDLED);
    return 0;
}

typedef struct StudioPlaybackProbe
{
    char trace[32];
    size_t count;
    int movie, playing, scene, shift, have_tooltip, have_sound_button, start_in_browser;
    unsigned long missing_roles;
    int step_ok, accelerator_depth, scrollbar_depth, view, tool, scenes, actors, text;
    int text_mode, ground, view_role, plane, clicked, scripts_run;
    int create_ok, busy_depth, begin_error, added, inserted, queued, story;
    int placed_entire_scene, applying_at_dispatch, *applying;
    long rollcall_id, camera, action, starting_cel;
    MMTag background;
    MMTextBoxBounds text_bounds;
    MMI32 stepped_frames;
    long tooltip, pause, fallback_flag, script, undo_mode;
    int controls[MM_STUDIO_CONTROL_COUNT], states[MM_STUDIO_CONTROL_COUNT];
} StudioPlaybackProbe;

static int studio_playback_effect(void *context, MMStudioPlaybackEffect effect, MMStudioPlaybackRequest *request)
{
    static const char events[] = "MPSCFIDWBRTONVEUXGAJQKLYZHrucbatpgmelixqwosjvh";
    StudioPlaybackProbe *probe = context;
    if ((unsigned)effect >= sizeof(events) - 1 || probe->count + 1 >= sizeof(probe->trace))
        return -1;
    probe->trace[probe->count++] = events[effect];
    probe->trace[probe->count] = 0;
    switch (effect)
    {
    case MM_STUDIO_PLAY_HAS_MOVIE: return probe->movie;
    case MM_STUDIO_PLAY_IS_PLAYING: return probe->playing;
    case MM_STUDIO_PLAY_HAS_SCENE: return probe->scene;
    case MM_STUDIO_PLAY_SHIFT_HELD: return probe->shift;
    case MM_STUDIO_PLAY_FIND_CONTROL:
        request->control = &probe->controls[request->role];
        if ((probe->missing_roles & (1UL << request->role)) ||
            (request->role == MM_STUDIO_CONTROL_SOUND_PAUSE && !probe->have_sound_button))
            request->control = NULL;
        break;
    case MM_STUDIO_PLAY_HAS_CONTROL_STATE: return probe->states[request->role] == request->value;
    case MM_STUDIO_PLAY_SET_CONTROL_STATE:
        if (!request->control)
            return 0;
        if (request->control != &probe->controls[request->role])
            return -1;
        probe->states[request->role] = (int)request->value;
        if (request->role == MM_STUDIO_CONTROL_ACTION_BROWSER && request->value == MM_STUDIO_CONTROL_FROZEN &&
            probe->start_in_browser)
            probe->playing = 1;
        break;
    case MM_STUDIO_PLAY_SET_WORKSPACE_FRONT:
        if (request->control != &probe->controls[MM_STUDIO_CONTROL_WORKSPACE])
            return -1;
        break;
    case MM_STUDIO_PLAY_RUN_PAUSE_SCRIPT:
        if (request->control != &probe->controls[MM_STUDIO_CONTROL_BACKGROUND])
            return -1;
        probe->fallback_flag = request->value;
        break;
    case MM_STUDIO_PLAY_READ_TOOLTIP:
        request->value = probe->tooltip;
        return probe->have_tooltip;
    case MM_STUDIO_PLAY_SET_TOOLTIP: probe->tooltip = request->value; break;
    case MM_STUDIO_PLAY_EDIT_PAUSE: probe->pause = request->value; break;
    case MM_STUDIO_PLAY_STEP_ACTOR_TIME:
        probe->stepped_frames = (MMI32)request->value;
        return probe->step_ok;
    case MM_STUDIO_PLAY_ACCELERATORS: probe->accelerator_depth += request->value ? -1 : 1; break;
    case MM_STUDIO_PLAY_SCROLL_AUTOADJUST: probe->scrollbar_depth += request->value ? -1 : 1; break;
    case MM_STUDIO_PLAY_FIND_TOOL_VIEW:
        probe->view_role = (int)request->value;
        return probe->view;
    case MM_STUDIO_PLAY_READ_TOOL: request->value = probe->tool; break;
    case MM_STUDIO_PLAY_SET_TOOL: probe->tool = (int)request->value; break;
    case MM_STUDIO_PLAY_CONTROL_AVAILABLE: return request->control != NULL;
    case MM_STUDIO_PLAY_RUN_TOOL_SCRIPT:
        if (request->control)
        {
            probe->script = request->value;
            ++probe->scripts_run;
        }
        break;
    case MM_STUDIO_PLAY_READ_UNDO_MODE: request->value = probe->undo_mode; break;
    case MM_STUDIO_PLAY_READ_SCENE_COUNT: request->value = probe->scenes; break;
    case MM_STUDIO_PLAY_HAS_SCENE_ACTORS: return probe->actors;
    case MM_STUDIO_PLAY_HAS_SCENE_TEXT: return probe->text;
    case MM_STUDIO_PLAY_SET_MOVEMENT_PLANE: probe->plane = (int)request->value; break;
    case MM_STUDIO_PLAY_SET_RESPECT_GROUND: probe->ground = (int)request->value; break;
    case MM_STUDIO_PLAY_TEXT_MODE: return probe->text_mode;
    case MM_STUDIO_PLAY_QUEUE_CLICK: probe->clicked = request->role; break;
    case MM_STUDIO_PLAY_SCENE_BUSY:
        probe->busy_depth += request->value ? 1 : -1;
        return request->value && probe->begin_error ? probe->begin_error : 1;
    case MM_STUDIO_PLAY_ADD_BACKGROUND:
        ++probe->added;
        probe->background = *request->tag;
        if (probe->create_ok > 0)
            probe->scene = 1;
        return probe->create_ok;
    case MM_STUDIO_PLAY_INSERT_TEXT_BOX:
        ++probe->inserted;
        probe->story = (int)request->value;
        probe->text_bounds = *request->text_bounds;
        return probe->create_ok;
    case MM_STUDIO_PLAY_QUEUE_SCENE:
        ++probe->queued;
        probe->background = *request->tag;
        break;
    case MM_STUDIO_PLAY_INSERT_ACTOR: probe->background = *request->tag; return probe->create_ok;
    case MM_STUDIO_PLAY_START_ACTOR_PLACEMENT: probe->placed_entire_scene = (int)request->value; break;
    case MM_STUDIO_PLAY_CHOOSE_ROLL_CALL:
        probe->rollcall_id = request->value;
        probe->applying_at_dispatch = *probe->applying;
        return probe->create_ok;
    case MM_STUDIO_PLAY_CHANGE_CAMERA: probe->camera = request->value; return probe->create_ok;
    case MM_STUDIO_PLAY_APPLY_ACTION:
        probe->action = request->value;
        probe->starting_cel = request->starting_cel;
        return probe->create_ok;
    default: break;
    }
    return 1;
}

static int studio_playback_commands(void)
{
    StudioPlaybackProbe probe = {0};
    MMStudioPlaybackServices services = {NULL, 1, studio_playback_effect};
    long saved = 99;
    services.context = &probe;
    CHECK(!mm_studio_play_command(&saved, &services) && !strcmp(probe.trace, "M"));
    CHECK(saved == 99);

    probe.count = 0;
    probe.movie = probe.scene = probe.shift = probe.have_tooltip = 1;
    probe.tooltip = 222;
    CHECK(mm_studio_play_command(&saved, &services) == 1 && !strcmp(probe.trace, "MFPRTDSPCOV"));
    CHECK(saved == 222 && probe.tooltip == 0x0FFFFFFFL);
    CHECK(probe.states[MM_STUDIO_CONTROL_ACTION_BROWSER] == MM_STUDIO_CONTROL_FROZEN);

    probe.count = 0;
    probe.have_tooltip = 0;
    probe.start_in_browser = 1;
    CHECK(mm_studio_play_command(&saved, &services) == 1 && !strcmp(probe.trace, "MFPRTDSPV"));
    CHECK(saved == 180 && probe.tooltip == 0x0FFFFFFFL);

    probe.count = 0;
    CHECK(mm_studio_play_command(&saved, &services) == 1 && !strcmp(probe.trace, "MFPTDFWSPV"));
    CHECK(probe.tooltip == saved && probe.states[MM_STUDIO_CONTROL_ACTION_BROWSER] == MM_STUDIO_CONTROL_DEFAULT);

    probe.count = 0;
    probe.playing = probe.scene = 0;
    CHECK(mm_studio_play_command(&saved, &services) == 1 && !strcmp(probe.trace, "MFPRTDS"));
    probe.count = 0;
    CHECK(!mm_studio_pause_command(MM_STUDIO_PAUSE_CLICK, &services) && !strcmp(probe.trace, "S"));

    probe.count = 0;
    probe.states[MM_STUDIO_CONTROL_PLAY] = MM_STUDIO_CONTROL_RECORDING;
    CHECK(mm_studio_play_stopped(saved, &services) == 1 && !strcmp(probe.trace, "NFIDFDT"));
    CHECK(probe.tooltip == saved && probe.states[MM_STUDIO_CONTROL_PLAY] == MM_STUDIO_CONTROL_DEFAULT);
    probe.count = 0;
    services.supports_movie_only = 0;
    CHECK(mm_studio_play_stopped(saved, &services) == 1 && !strcmp(probe.trace, "FIFDT"));

    probe.count = 0;
    probe.scene = 1;
    CHECK(mm_studio_pause_command(MM_STUDIO_PAUSE_CLICK, &services) == 1 && probe.pause == MM_PLAYBACK_WAIT_CLICK);
    CHECK(mm_studio_pause_command(MM_STUDIO_PAUSE_SOUND, &services) == 1 && probe.pause == MM_PLAYBACK_WAIT_SOUND);
    CHECK(mm_studio_pause_command(MM_STUDIO_PAUSE_CLEAR, &services) == 1 && probe.pause == MM_PLAYBACK_WAIT_NONE);
    CHECK(mm_studio_pause_command(0, &services) == 1 && !strcmp(probe.trace, "SESESESU"));

    probe.count = 0;
    probe.have_sound_button = 1;
    CHECK(mm_studio_pause_indicator(MM_PLAYBACK_WAIT_SOUND, &services) == 1 && !strcmp(probe.trace, "FD"));
    CHECK(probe.states[MM_STUDIO_CONTROL_SOUND_PAUSE] == MM_STUDIO_CONTROL_OPEN);
    probe.count = 0;
    probe.have_sound_button = 0;
    CHECK(mm_studio_pause_indicator(MM_PLAYBACK_WAIT_CLICK, &services) == 1 && !strcmp(probe.trace, "FDFB"));
    CHECK(!probe.fallback_flag);
    return 0;
}

static int studio_recording_and_actor_timing(void)
{
    StudioPlaybackProbe probe = {0};
    MMStudioPlaybackServices services = {NULL, 1, studio_playback_effect};
    int active = 0;
    services.context = &probe;
    CHECK(mm_studio_recording_indicator(1, &services) == 1 && !strcmp(probe.trace, "FID"));
    CHECK(probe.states[MM_STUDIO_CONTROL_PLAY] == MM_STUDIO_CONTROL_RECORDING);
    probe.count = 0;
    CHECK(mm_studio_recording_indicator(1, &services) == 1 && !strcmp(probe.trace, "FI"));
    probe.count = 0;
    CHECK(mm_studio_recording_indicator(0, &services) == 1 && !strcmp(probe.trace, "FID"));
    CHECK(probe.states[MM_STUDIO_CONTROL_PLAY] == MM_STUDIO_CONTROL_DEFAULT);

    probe.count = 0;
    probe.missing_roles = 1 << MM_STUDIO_CONTROL_SOONER;
    CHECK(!mm_studio_actor_timing_begin(&active, &services) && !strcmp(probe.trace, "F"));
    CHECK(!active && !probe.accelerator_depth && !probe.scrollbar_depth);
    probe.count = 0;
    probe.missing_roles = 1 << MM_STUDIO_CONTROL_LATER;
    CHECK(!mm_studio_actor_timing_begin(&active, &services) && !strcmp(probe.trace, "FDFFD"));
    CHECK(probe.states[MM_STUDIO_CONTROL_SOONER] == MM_STUDIO_CONTROL_CLOSED);
    CHECK(!active && !probe.accelerator_depth && !probe.scrollbar_depth);

    probe.count = probe.missing_roles = 0;
    CHECK(mm_studio_actor_timing_begin(&active, &services) == 1 && !strcmp(probe.trace, "FDFDAJ"));
    CHECK(active && probe.accelerator_depth == 1 && probe.scrollbar_depth == 1);
    CHECK(probe.states[MM_STUDIO_CONTROL_SOONER] == MM_STUDIO_CONTROL_OPEN &&
          probe.states[MM_STUDIO_CONTROL_LATER] == MM_STUDIO_CONTROL_OPEN);
    probe.count = 0;
    probe.step_ok = 1;
    CHECK(mm_studio_actor_timing_step(-1, &services) == 1 && !strcmp(probe.trace, "X"));
    CHECK(probe.stepped_frames == -1);
    probe.count = probe.step_ok = 0;
    CHECK(mm_studio_actor_timing_step(1, &services) == 1 && !strcmp(probe.trace, "XGFD"));
    CHECK(probe.stepped_frames == 1 && probe.states[MM_STUDIO_CONTROL_SOONER] == MM_STUDIO_CONTROL_CLOSED);
    CHECK(probe.states[MM_STUDIO_CONTROL_LATER] == MM_STUDIO_CONTROL_OPEN);

    probe.count = 0;
    CHECK(mm_studio_actor_timing_end(&active, &services) == 1 && !strcmp(probe.trace, "JFDFDA"));
    CHECK(!active && !probe.accelerator_depth && !probe.scrollbar_depth);
    CHECK(probe.states[MM_STUDIO_CONTROL_LATER] == MM_STUDIO_CONTROL_CLOSED);
    probe.count = 0;
    CHECK(!mm_studio_actor_timing_end(&active, &services) && !probe.count);
    return 0;
}

static int studio_tool_commands(void)
{
    StudioPlaybackProbe probe = {0};
    MMStudioPlaybackServices services = {NULL, 1, studio_playback_effect};
    services.context = &probe;
    CHECK(!mm_studio_tool_command(MM_STUDIO_TOOL_COMPOSE, &services) && !strcmp(probe.trace, "Q"));
    probe.count = 0;
    probe.view = 1;
    probe.tool = MM_MOVIE_TOOL_PLACE;
    CHECK(mm_studio_tool_command(MM_STUDIO_TOOL_COMPOSE, &services) == 1 && !strcmp(probe.trace, "QK"));
    CHECK(probe.tool == MM_MOVIE_TOOL_PLACE);
    probe.count = 0;
    CHECK(mm_studio_tool_command(MM_STUDIO_TOOL_ACTION, &services) == 1 && !strcmp(probe.trace, "QLY"));
    CHECK(probe.tool == MM_MOVIE_TOOL_ACTION);
    probe.count = 0;
    CHECK(mm_studio_tool_command(MM_STUDIO_TOOL_COMPOSE, &services) == 1 && !strcmp(probe.trace, "QKY"));
    CHECK(probe.tool == MM_MOVIE_TOOL_COMPOSE);
    probe.count = 0;
    CHECK(mm_studio_tool_command(12, &services) == 1 && !strcmp(probe.trace, "QZ"));
    probe.count = 0;
    CHECK(mm_studio_tool_command(MM_STUDIO_TOOL_ROTATE_NORM, &services) == 1 &&
          probe.tool == MM_MOVIE_TOOL_NORMALIZE_ROTATION);
    CHECK(mm_studio_tool_command(MM_STUDIO_TOOL_TRANSFORM_NORM, &services) == 1 &&
          probe.tool == MM_MOVIE_TOOL_NORMALIZE_SIZE);
    CHECK(mm_studio_tool_command(MM_STUDIO_TOOL_TEXT_SCROLL, &services) == 1 && probe.tool == MM_MOVIE_TOOL_TEXT_CREDIT);
    CHECK(mm_studio_tool_command(MM_STUDIO_TOOL_SOONER, &services) == 1 && probe.tool == MM_MOVIE_TOOL_SOONER_LATER);
    CHECK(!strcmp(probe.trace, "QYQYQYQY"));

    probe.count = 0;
    CHECK(mm_studio_tool_changed(MM_MOVIE_TOOL_DEFAULT, &services) == 1 && !strcmp(probe.trace, "FIDFr"));
    CHECK(probe.states[MM_STUDIO_CONTROL_SETTINGS_COVER] == MM_STUDIO_CONTROL_OPEN &&
          probe.script == MM_STUDIO_TOOL_SCRIPT_RESET);
    probe.count = 0;
    CHECK(mm_studio_tool_changed(MM_MOVIE_TOOL_TEXT_MOVE, &services) == 1 && !strcmp(probe.trace, "FIDFID"));
    CHECK(probe.states[MM_STUDIO_CONTROL_TEXTS_COVER] == MM_STUDIO_CONTROL_OPEN &&
          probe.states[MM_STUDIO_CONTROL_TEXT_SELECT] == MM_STUDIO_CONTROL_SELECTED);
    probe.count = 0;
    CHECK(mm_studio_tool_changed(MM_MOVIE_TOOL_TEXT_MOVE, &services) == 1 && !strcmp(probe.trace, "FIFI"));
    probe.count = 0;
    CHECK(mm_studio_tool_changed(MM_MOVIE_TOOL_RECORD_SAME_ACTION, &services) == 1 && !strcmp(probe.trace, "FIDFID"));
    CHECK(probe.states[MM_STUDIO_CONTROL_ACTORS_COVER] == MM_STUDIO_CONTROL_OPEN &&
          probe.states[MM_STUDIO_CONTROL_CONTINUE] == MM_STUDIO_CONTROL_SELECTED);

    probe.count = 0;
    probe.scene = 0;
    probe.script = -1;
    CHECK(mm_studio_refresh_tool_states(&services) == 1 && !strcmp(probe.trace, "FHSr"));
    CHECK(probe.script == MM_STUDIO_TOOL_SCRIPT_RESET);
    probe.count = 0;
    probe.scene = 1;
    probe.undo_mode = MM_MOVIE_REDO_READY;
    CHECK(mm_studio_refresh_tool_states(&services) == 1 && !strcmp(probe.trace, "FHSrFDFDFDFDFDuFDFD"));
    CHECK(probe.script == MM_STUDIO_TOOL_SCRIPT_ENABLE_SCENE);
    CHECK(probe.states[MM_STUDIO_CONTROL_ACTORS_COVER] == MM_STUDIO_CONTROL_CLOSED &&
          probe.states[MM_STUDIO_CONTROL_SOUNDS_COVER] == MM_STUDIO_CONTROL_CLOSED &&
          probe.states[MM_STUDIO_CONTROL_TEXTS_COVER] == MM_STUDIO_CONTROL_CLOSED);
    CHECK(probe.states[MM_STUDIO_CONTROL_SCROLLBARS_COVER] == MM_STUDIO_CONTROL_OPEN &&
          probe.states[MM_STUDIO_CONTROL_UNDOS_COVER] == MM_STUDIO_CONTROL_OPEN &&
          probe.states[MM_STUDIO_CONTROL_BOOKS_COVER] == MM_STUDIO_CONTROL_OPEN &&
          probe.states[MM_STUDIO_CONTROL_UNDO] == MM_STUDIO_CONTROL_CLOSED);
    probe.count = 0;
    probe.missing_roles = 1UL << MM_STUDIO_CONTROL_BACKGROUND;
    CHECK(mm_studio_refresh_tool_states(&services) == 1 && !strcmp(probe.trace, "FHFDFDFDFDFDuFDFD"));
    probe.count = probe.missing_roles = 0;
    CHECK(mm_studio_enable_content_tools(0, &services) == 1 && probe.script == MM_STUDIO_TOOL_SCRIPT_ENABLE_ACTOR);
    CHECK(mm_studio_enable_content_tools(1, &services) == 1 && probe.script == MM_STUDIO_TOOL_SCRIPT_ENABLE_TEXT);
    CHECK(!strcmp(probe.trace, "FrFr"));
    probe.count = 0;
    CHECK(mm_studio_undo_indicator(MM_MOVIE_UNDO_READY, &services) == 1 &&
          probe.states[MM_STUDIO_CONTROL_UNDO] == MM_STUDIO_CONTROL_OPEN);
    CHECK(mm_studio_undo_indicator(MM_MOVIE_UNDO_DISABLED, &services) == 1 &&
          probe.states[MM_STUDIO_CONTROL_UNDO] == MM_STUDIO_CONTROL_DISABLED);
    CHECK(!strcmp(probe.trace, "FDFD"));
    return 0;
}

static int studio_scene_tool_notices(void)
{
    StudioPlaybackProbe probe = {0};
    MMStudioPlaybackServices services = {NULL, 1, studio_playback_effect};
    services.context = &probe;
    probe.scene = 1;
    CHECK(mm_studio_scene_removed(&services) == 1 && !strcmp(probe.trace, "S"));
    probe.count = 0;
    CHECK(mm_studio_actor_removed(&services) == 1 && !strcmp(probe.trace, "S"));
    probe.count = 0;
    probe.scene = 0;
    CHECK(mm_studio_scene_removed(&services) == 1 && !strcmp(probe.trace, "SFHSrbFD"));
    CHECK(probe.script == MM_STUDIO_TOOL_SCRIPT_RESET &&
          probe.states[MM_STUDIO_CONTROL_UNDOS_COVER] == MM_STUDIO_CONTROL_OPEN);
    probe.count = 0;
    CHECK(mm_studio_actor_removed(&services) == 1 && !strcmp(probe.trace, "SFHSr"));

    probe.count = 0;
    probe.scene = 1;
    probe.scenes = 2;
    CHECK(mm_studio_scene_restored(&services) == 1 && !strcmp(probe.trace, "c"));
    probe.count = 0;
    probe.scenes = 1;
    CHECK(mm_studio_scene_restored(&services) == 1 && !strcmp(probe.trace, "cFHSrFDFDFDFDFDuFDFDbat"));
    CHECK(probe.script == MM_STUDIO_TOOL_SCRIPT_ENABLE_SCENE);
    probe.count = 0;
    probe.actors = 1;
    CHECK(mm_studio_scene_restored(&services) == 1 && !strcmp(probe.trace, "cFHSrFDFDFDFDFDuFDFDbaFrt"));
    CHECK(probe.script == MM_STUDIO_TOOL_SCRIPT_ENABLE_ACTOR);
    probe.count = 0;
    probe.text = 1;
    CHECK(mm_studio_scene_restored(&services) == 1 && !strcmp(probe.trace, "cFHSrFDFDFDFDFDuFDFDbaFrtFr"));
    CHECK(probe.script == MM_STUDIO_TOOL_SCRIPT_ENABLE_TEXT);
    return 0;
}

static int studio_rollover_cursors(void)
{
    CHECK(mm_studio_rollover_cursor(MM_MOVIE_TOOL_PLACE) == MM_STUDIO_CURSOR_NONE);
    CHECK(mm_studio_rollover_cursor(MM_MOVIE_TOOL_COUNT) == MM_STUDIO_CURSOR_NONE);
    CHECK(mm_studio_rollover_cursor(-1) == MM_STUDIO_CURSOR_NONE);
    CHECK(mm_studio_rollover_cursor(MM_MOVIE_TOOL_DEFAULT) == MM_STUDIO_CURSOR_DEFAULT);
    CHECK(mm_studio_rollover_cursor(MM_MOVIE_TOOL_PASTE_OBJECT) == MM_STUDIO_CURSOR_DEFAULT);
    CHECK(mm_studio_rollover_cursor(MM_MOVIE_TOOL_PASTE_ROUTE) == MM_STUDIO_CURSOR_PASTE_ROUTE);
    CHECK(mm_studio_rollover_cursor(MM_MOVIE_TOOL_COSTUME) == MM_STUDIO_CURSOR_COSTUME);
    CHECK(mm_studio_rollover_cursor(MM_MOVIE_TOOL_ACTOR_EASEL) == MM_STUDIO_CURSOR_COSTUME);
    CHECK(mm_studio_rollover_cursor(MM_MOVIE_TOOL_DELETE_ACTOR) == MM_STUDIO_CURSOR_DELETE);
    CHECK(mm_studio_rollover_cursor(MM_MOVIE_TOOL_DELETE_SCENE) == MM_STUDIO_CURSOR_DELETE);
    CHECK(mm_studio_rollover_cursor(MM_MOVIE_TOOL_COMPOSE_ALL) == MM_STUDIO_CURSOR_COMPOSE_ALL);
    CHECK(mm_studio_rollover_cursor(MM_MOVIE_TOOL_TWEAK) == MM_STUDIO_CURSOR_TWEAK);
    CHECK(mm_studio_rollover_cursor(MM_MOVIE_TOOL_SELECT_ACTOR) == MM_STUDIO_CURSOR_HAND);
    CHECK(mm_studio_rollover_cursor(MM_MOVIE_TOOL_TEXT_LEFT_RIGHT) == MM_STUDIO_CURSOR_TEXT_LEFT_RIGHT);
    CHECK(mm_studio_rollover_cursor(MM_MOVIE_TOOL_TEXT_STYLE) == MM_STUDIO_CURSOR_TEXT_STYLE);
    CHECK(mm_studio_rollover_cursor(MM_MOVIE_TOOL_LISTENER) == MM_STUDIO_CURSOR_LISTENER);
    return 0;
}

static int studio_movement_commands(void)
{
    static const long preserved[] = {
        MM_MOVIE_TOOL_COMPOSE, MM_MOVIE_TOOL_RECORD_SAME_ACTION, MM_MOVIE_TOOL_ACTION, MM_MOVIE_TOOL_PLACE
    };
    StudioPlaybackProbe probe = {0};
    MMStudioPlaybackServices services = {NULL, 1, studio_playback_effect};
    MMMovieViewState view = {0};
    size_t i;
    services.context = &probe;
    mm_movie_view_init(&view, 544, 306);
    CHECK(view.pointer.axes.m[0][0] == 65536 && view.pointer.axes.m[1][2] == 65536 && view.pointer.axes.m[2][1] == -65536);
    view.pointer.axes.m[3][0] = 23;
    mm_movie_view_set_movement_plane(&view, MM_MOVIE_MOVEMENT_XY);
    CHECK(view.pointer.axes.m[1][1] == 65536 && view.pointer.axes.m[2][2] == -65536);
    CHECK(view.pointer.axes.m[1][2] == 0 && view.pointer.axes.m[2][1] == 0 && view.pointer.axes.m[3][0] == 23);
    mm_movie_view_set_movement_plane(&view, MM_MOVIE_MOVEMENT_XZ);
    CHECK(view.pointer.axes.m[1][1] == 0 && view.pointer.axes.m[2][2] == 0 && view.pointer.axes.m[3][0] == 23);

    CHECK(mm_studio_movement_command(-1, 0, &services) == 0 && !probe.count);
    CHECK(mm_studio_movement_command(MM_STUDIO_MOVEMENT_XY, 0, &services) == 1 && !strcmp(probe.trace, "Q"));
    probe.count = 0;
    probe.view = 1;
    probe.tool = MM_MOVIE_TOOL_ROTATE_X;
    CHECK(mm_studio_movement_command(MM_STUDIO_MOVEMENT_XY, 0, &services) == 1 && !strcmp(probe.trace, "QpKmYFIDFID"));
    CHECK(probe.plane == MM_MOVIE_MOVEMENT_XY && probe.view_role == MM_STUDIO_VIEW_ACTIVE);
    CHECK(probe.tool == MM_MOVIE_TOOL_COMPOSE && probe.states[MM_STUDIO_CONTROL_COMPOSE] == MM_STUDIO_CONTROL_SELECTED);
    for (i = 0; i < sizeof(preserved) / sizeof(preserved[0]); ++i)
    {
        probe.count = 0;
        probe.tool = (int)preserved[i];
        CHECK(mm_studio_movement_command(MM_STUDIO_MOVEMENT_XZ, 0, &services) == 1 && !strcmp(probe.trace, "QpK"));
        CHECK(probe.tool == preserved[i] && probe.plane == MM_MOVIE_MOVEMENT_XZ);
    }
    probe.count = 0;
    probe.tool = MM_MOVIE_TOOL_TEXT_COLOR;
    probe.text_mode = 1;
    CHECK(mm_studio_movement_command(MM_STUDIO_MOVEMENT_RESPECT_GROUND, -1, &services) == 1);
    CHECK(!strcmp(probe.trace, "QgKm") && probe.tool == MM_MOVIE_TOOL_TEXT_COLOR);
    CHECK(probe.ground == 1 && probe.view_role == MM_STUDIO_VIEW_FIRST);

    probe.count = 0;
    CHECK(mm_studio_movement_command(MM_STUDIO_MOVEMENT_TOGGLE_PLANE, 0, &services) == 1);
    CHECK(!strcmp(probe.trace, "FHe") && probe.clicked == MM_STUDIO_CONTROL_MOVEMENT_PLANE);
    probe.missing_roles = 1UL << MM_STUDIO_CONTROL_MOVEMENT_PLANE;
    probe.count = 0;
    CHECK(mm_studio_movement_command(MM_STUDIO_MOVEMENT_TOGGLE_PLANE, 0, &services) == 1 && !strcmp(probe.trace, "FH"));
    return 0;
}

static int studio_actor_placement_controls(void)
{
    StudioPlaybackProbe probe = {0};
    MMStudioPlaybackServices services = {NULL, 1, studio_playback_effect};
    services.context = &probe;
    probe.view = 1;
    probe.states[MM_STUDIO_CONTROL_MOVEMENT_PLANE] = MM_STUDIO_CONTROL_OPEN;
    probe.states[MM_STUDIO_CONTROL_RESPECT_GROUND] = MM_STUDIO_CONTROL_CLOSED;
    CHECK(mm_studio_actor_placed(&services) == 1 && !strcmp(probe.trace, "QFHIDFHIDFD"));
    CHECK(probe.view_role == MM_STUDIO_VIEW_FIRST);
    CHECK(probe.states[MM_STUDIO_CONTROL_MOVEMENT_PLANE] == MM_STUDIO_CONTROL_CLOSED);
    CHECK(probe.states[MM_STUDIO_CONTROL_RESPECT_GROUND] == MM_STUDIO_CONTROL_OPEN);
    CHECK(probe.states[MM_STUDIO_CONTROL_COMPOSE] == MM_STUDIO_CONTROL_SELECTED);
    probe.count = 0;
    CHECK(mm_studio_actor_placed(&services) == 1 && !strcmp(probe.trace, "QFHIFHIFD"));
    CHECK(probe.scripts_run == 0);

    probe.count = 0;
    probe.missing_roles = (1UL << MM_STUDIO_CONTROL_MOVEMENT_PLANE) | (1UL << MM_STUDIO_CONTROL_RESPECT_GROUND);
    probe.plane = MM_MOVIE_MOVEMENT_XY;
    probe.ground = 1;
    CHECK(mm_studio_actor_placed(&services) == 1 && !strcmp(probe.trace, "QFHpFrFHgFrFD"));
    CHECK(probe.plane == MM_MOVIE_MOVEMENT_XZ && !probe.ground);
    CHECK(probe.scripts_run == 2 && probe.script == MM_STUDIO_TOOL_SCRIPT_RESET_MOVEMENT);
    return 0;
}

static int studio_creation_commands(void)
{
    StudioPlaybackProbe probe = {0};
    MMStudioPlaybackServices services = {NULL, 1, studio_playback_effect};
    MMI32 tag[4] = {2, -1, MM_BACKGROUND, -180};
    MMI32 text[4] = {0};
    services.context = &probe;
    CHECK(mm_studio_create_command(-1, tag, &services) == 0 && !probe.count);
    CHECK(mm_studio_create_command(MM_STUDIO_CREATE_SCENE, tag, &services) == 1 && !strcmp(probe.trace, "lMl"));
    CHECK(!probe.added && !probe.busy_depth);
    probe.count = 0;
    probe.movie = 1;
    probe.create_ok = 1;
    CHECK(mm_studio_create_command(MM_STUDIO_CREATE_SCENE, tag, &services) == 1);
    CHECK(!strcmp(probe.trace, "lMSiFHSrFDFDFDFDFDuFDFDl") && probe.added == 1 && !probe.busy_depth);
    CHECK(probe.background.sid == 2 && probe.background.type == MM_BACKGROUND && !probe.background.cache);
    CHECK(probe.background.number == (MMU32)tag[3] && probe.script == MM_STUDIO_TOOL_SCRIPT_ENABLE_SCENE);
    probe.count = 0;
    CHECK(mm_studio_create_command(MM_STUDIO_CREATE_SCENE, tag, &services) == 1);
    CHECK(!strcmp(probe.trace, "lMSil") && probe.added == 2 && !probe.busy_depth);

    probe.count = 0;
    probe.scene = probe.create_ok = 0;
    CHECK(mm_studio_create_command(MM_STUDIO_CREATE_SCENE, tag, &services) == 1 && !strcmp(probe.trace, "lMSil"));
    probe.count = 0;
    probe.create_ok = -5;
    CHECK(mm_studio_create_command(MM_STUDIO_CREATE_SCENE, tag, &services) == -5 && !strcmp(probe.trace, "lMSil"));
    CHECK(!probe.busy_depth);
    probe.count = 0;
    probe.begin_error = -7;
    CHECK(mm_studio_create_command(MM_STUDIO_CREATE_SCENE, tag, &services) == -7 && !strcmp(probe.trace, "ll"));
    CHECK(!probe.busy_depth);

    probe.count = 0;
    CHECK(mm_studio_create_command(MM_STUDIO_CREATE_TEXT_BOX, text, &services) == 1 && !strcmp(probe.trace, "S"));
    CHECK(!probe.inserted);
    probe.count = 0;
    probe.scene = probe.create_ok = 1;
    CHECK(mm_studio_create_command(MM_STUDIO_CREATE_TEXT_BOX, text, &services) == 1 && !strcmp(probe.trace, "SxFr"));
    CHECK(probe.story && probe.script == MM_STUDIO_TOOL_SCRIPT_ENABLE_TEXT);
    CHECK(probe.text_bounds.left == 177 && probe.text_bounds.top == 78);
    CHECK(probe.text_bounds.right == 317 && probe.text_bounds.bottom == 178);
    probe.count = 0;
    text[0] = -1;
    CHECK(mm_studio_create_command(MM_STUDIO_CREATE_TEXT_BOX, text, &services) == 1 && !strcmp(probe.trace, "SxFr"));
    CHECK(!probe.story);
    probe.count = 0;
    probe.create_ok = 0;
    CHECK(mm_studio_create_command(MM_STUDIO_CREATE_TEXT_BOX, text, &services) == 1 && !strcmp(probe.trace, "Sx"));

    probe.count = 0;
    probe.view = 1;
    probe.tool = MM_MOVIE_TOOL_TEXT_MOVE;
    CHECK(mm_studio_choose_background(7, 0x80000001UL, &services) == 1 && !strcmp(probe.trace, "qQYFIDFr"));
    CHECK(probe.queued == 1 && probe.tool == MM_MOVIE_TOOL_DEFAULT && probe.view_role == MM_STUDIO_VIEW_ACTIVE);
    CHECK(probe.background.sid == 7 && probe.background.type == MM_BACKGROUND && probe.background.number == 0x80000001UL);
    CHECK(!probe.background.cache && probe.script == MM_STUDIO_TOOL_SCRIPT_RESET);
    return 0;
}

static int studio_actor_browser_choices(void)
{
    StudioPlaybackProbe probe = {0};
    MMStudioPlaybackServices services = {NULL, 1, studio_playback_effect};
    int applying = 0;
    const MMU32 number = 0x80000010UL;
    services.context = &probe;
    probe.applying = &applying;
    CHECK(mm_studio_choose_actor_template(6, number, &services) == 1 && !strcmp(probe.trace, "Qw"));
    probe.view = 1;
    probe.count = 0;
    CHECK(mm_studio_choose_actor_template(6, number, &services) == 1 && !strcmp(probe.trace, "QS"));
    probe.scene = 1;
    probe.count = 0;
    CHECK(mm_studio_choose_actor_template(6, number, &services) == 1 && !strcmp(probe.trace, "QSo"));
    CHECK(!probe.placed_entire_scene && probe.view_role == MM_STUDIO_VIEW_FIRST);
    probe.create_ok = 1;
    probe.count = 0;
    CHECK(mm_studio_choose_actor_template(6, number, &services) == 1 && !strcmp(probe.trace, "QSos"));
    CHECK(probe.placed_entire_scene && probe.background.type == MM_TMPL && !probe.background.cache);
    CHECK(probe.background.sid == 6 && probe.background.number == number);

    probe.count = 0;
    CHECK(mm_studio_choose_rollcall_actor(17, &applying, &services) == 1 && !strcmp(probe.trace, "SQjm"));
    CHECK(probe.rollcall_id == 17 && probe.view_role == MM_STUDIO_VIEW_ACTIVE && probe.applying_at_dispatch && !applying);
    probe.count = 0;
    probe.text_mode = 1;
    probe.create_ok = 0;
    CHECK(mm_studio_choose_rollcall_actor(21, &applying, &services) == 1 && !strcmp(probe.trace, "SQjmYFIDFID"));
    CHECK(probe.rollcall_id == 21 && probe.tool == MM_MOVIE_TOOL_COMPOSE && !applying);
    probe.count = 0;
    probe.create_ok = -4;
    CHECK(mm_studio_choose_rollcall_actor(21, &applying, &services) == -4 && !strcmp(probe.trace, "SQj"));
    CHECK(probe.applying_at_dispatch && !applying);
    return 0;
}

typedef struct StudioBrowserProbe
{
    char trace[12];
    size_t length;
    MMStudioBrowserRequest frames[4], highlight, label;
    long preview;
    int refresh, reject_highlight;
} StudioBrowserProbe;

static int studio_browser_effect(void *context, MMStudioBrowserEffect effect, MMStudioBrowserRequest *request)
{
    StudioBrowserProbe *probe = context;
    static const char events[] = "DLHPRT";
    if ((unsigned)effect >= sizeof(events) - 1 || probe->length + 1 >= sizeof(probe->trace))
        return -1;
    probe->trace[probe->length++] = events[effect];
    probe->trace[probe->length] = 0;
    switch (effect)
    {
    case MM_STUDIO_BROWSER_DRAW_FRAME:
        if (request->frame < 0 || request->frame >= 4)
            return -1;
        probe->frames[request->frame] = *request;
        break;
    case MM_STUDIO_BROWSER_SHOW_PAGE: probe->label = *request; break;
    case MM_STUDIO_BROWSER_CHANGE_HIGHLIGHT:
        probe->highlight = *request;
        if (probe->reject_highlight && request->frame_state == MM_STUDIO_BROWSER_SELECTED)
            return MM_STUDIO_BROWSER_HIGHLIGHT_REJECTED;
        break;
    case MM_STUDIO_BROWSER_PREVIEW: probe->preview = request->thumbnail; break;
    case MM_STUDIO_BROWSER_REFRESH: return probe->refresh;
    case MM_STUDIO_BROWSER_RESOLVE_THUMBNAIL:
        if (request->thumbnail != 120 || request->source != 6)
            return -1;
        request->thumbnail = 9;
        break;
    default: return -1;
    }
    return 1;
}

static int studio_browser_navigation(void)
{
    MMStudioBrowserState state = {0};
    StudioBrowserProbe probe = {0};
    MMStudioBrowserServices services = {NULL, studio_browser_effect};
    services.context = &probe;
    state.selection = 9;
    state.capacity = 4;
    state.scroll_step = MM_STUDIO_BROWSER_NONE;
    state.wrap = 1;
    CHECK(!mm_studio_browser_scroll_visible(&state, 4) && mm_studio_browser_scroll_visible(&state, 5));
    mm_studio_browser_step(&state, 12, 0);
    CHECK(mm_studio_browser_draw(&state, 12, &services) == 1 && !strcmp(probe.trace, "DDDDL"));
    CHECK(state.first == 8 && state.visible == 4 && probe.label.page == 3 && probe.label.pages == 3);
    CHECK(probe.frames[1].frame_state == MM_STUDIO_BROWSER_SELECTED && probe.frames[1].thumbnail == 9);
    mm_studio_browser_step(&state, 12, 1);
    CHECK(!state.first && state.selection == 9);

    mm_studio_browser_step(&state, 11, 0);
    probe.length = 0;
    CHECK(mm_studio_browser_draw(&state, 11, &services) == 1 && state.visible == 3);
    CHECK(probe.frames[3].frame_state == MM_STUDIO_BROWSER_HIDDEN && probe.frames[3].thumbnail == -1);
    CHECK(mm_studio_browser_select_frame(&state, 3, &services) == 0 && !strcmp(probe.trace, "DDDDL"));
    probe.length = 0;
    CHECK(mm_studio_browser_select_frame(&state, 2, &services) == 1 && !strcmp(probe.trace, "HHP"));
    CHECK(state.selection == 10 && probe.highlight.frame == 2 && probe.preview == 10);
    probe.length = 0;
    probe.reject_highlight = 1;
    CHECK(mm_studio_browser_select_frame(&state, 1, &services) == 0 && !strcmp(probe.trace, "HH"));
    CHECK(state.selection == MM_STUDIO_BROWSER_NONE);
    mm_studio_browser_step(&state, 11, 0);
    mm_studio_browser_layout(&state, 11);
    CHECK(state.first == 4);

    probe.length = 0;
    CHECK(mm_studio_browser_select_thumbnail(&state, 120, 6, 1, 1, &services) == 0);
    CHECK(!strcmp(probe.trace, "R") && state.first == 4 && state.selection == -1);
    probe.length = 0;
    probe.refresh = 1;
    CHECK(mm_studio_browser_select_thumbnail(&state, 120, 6, 1, 1, &services) == 1);
    CHECK(!strcmp(probe.trace, "RT") && state.first == 8 && state.selection == 9);
    probe.length = 0;
    CHECK(mm_studio_browser_select_thumbnail(&state, 0, 0, 0, 0, &services) == 1);
    CHECK(!probe.length && !state.first && state.selection == -1);

    state.scroll_step = 1;
    state.wrap = 0;
    state.keep_visible_selection = 1;
    mm_studio_browser_reveal_selection(&state, 4);
    mm_studio_browser_layout(&state, 6);
    CHECK(state.first == 2 && state.selection == 4);
    mm_studio_browser_reveal_selection(&state, 5);
    mm_studio_browser_step(&state, 6, 1);
    CHECK(state.first == 2 && state.selection == 5);
    mm_studio_browser_step(&state, 6, 0);
    CHECK(state.first == 1);
    mm_studio_browser_layout(&state, 3);
    CHECK(!state.first);
    state.capacity = 0;
    probe.length = 0;
    CHECK(mm_studio_browser_draw(&state, 0, &services) == 1 && !strcmp(probe.trace, "L"));
    CHECK(!state.visible && probe.label.page == 1 && probe.label.pages == 1);
    return 0;
}

typedef struct BrowserTextRowsProbe
{
    MMStudioBrowserTextRow rows[3];
    int count, stop_at, stop_status;
} BrowserTextRowsProbe;

static int record_browser_text_row(void *context, const MMStudioBrowserTextRow *row)
{
    BrowserTextRowsProbe *probe = context;
    if (probe->count >= 3)
        return -1;
    probe->rows[probe->count++] = *row;
    return probe->count == probe->stop_at ? probe->stop_status : 1;
}

static int studio_browser_text_rows(void)
{
    MMStudioBrowserState page = {0};
    BrowserTextRowsProbe probe = {0};
    MMStudioBrowserTextRowServices services = {NULL, record_browser_text_row};
    const MMStudioBrowserTextRow *row;
    long id;
    int i;

    services.context = &probe;
    page.first = 5;
    page.capacity = 3;
    page.visible = 1;
    page.override_index = 6;
    page.override_control = 90;
    CHECK(mm_studio_browser_create_text_rows(&page, 300, 6, -4, &services) == 1);
    CHECK(probe.count == 3);
    for (i = 0; i < probe.count; ++i)
    {
        row = &probe.rows[i];
        CHECK(row->parent == 300 + i && row->control == (i == 1 ? 90 : MM_STUDIO_TEXT_AUTO_CONTROL_ID));
        CHECK(row->horizontal == MM_FONT_ALIGN_LEFT && row->vertical == MM_FONT_ALIGN_TOP);
        CHECK(row->absolute.left == 6 && row->absolute.top == -4);
        CHECK(row->absolute.right == -6 && row->absolute.bottom == 4);
        CHECK(row->relative.left == 0 && row->relative.top == 0);
        CHECK(row->relative.right == MM_GRAPHICS_RELATIVE_ONE && row->relative.bottom == MM_GRAPHICS_RELATIVE_ONE);
    }

    probe.count = 0;
    probe.stop_at = 2;
    CHECK(mm_studio_browser_create_text_rows(&page, 300, 0, 0, &services) == 0 && probe.count == 2);
    probe.count = 0;
    probe.stop_status = -2;
    CHECK(mm_studio_browser_create_text_rows(&page, 300, 0, 0, &services) == -2 && probe.count == 2);
    probe.count = 0;
    CHECK(mm_studio_browser_create_text_rows(&page, LONG_MAX, 0, 0, &services) == 0 && probe.count == 0);
    page.capacity = 0;
    CHECK(mm_studio_browser_create_text_rows(&page, LONG_MAX, 0, 0, &services) == 1 && probe.count == 0);

    page.first = LONG_MAX;
    page.override_index = LONG_MAX;
    page.override_control = MM_STUDIO_BROWSER_NONE;
    id = 70;
    CHECK(!mm_studio_browser_frame_override(&page, 1, &id) && id == 70);
    CHECK(mm_studio_browser_frame_override(&page, 0, &id) && id == MM_STUDIO_BROWSER_NONE);
    page.first = 0;
    page.override_index = MM_STUDIO_BROWSER_NONE;
    id = 70;
    CHECK(!mm_studio_browser_frame_override(&page, -1, &id) && id == 70);
    return 0;
}

typedef struct BrowserLabelProbe
{
    unsigned short storage[MM_STRING_MAX + 2];
    MMStringValue label;
    char trace[4];
    int length, text_status, font_status, horizontal, vertical;
    MMI32 font;
} BrowserLabelProbe;

static int browser_label_text(void *context, const MMStringValue *label)
{
    BrowserLabelProbe *probe = context;
    probe->trace[probe->length++] = label ? 'T' : 'C';
    probe->trace[probe->length] = 0;
    if (label)
    {
        probe->label.unit = label->unit;
        mm_string_value_copy(&probe->label, label->buffer);
    }
    else
        mm_string_value_clear(&probe->label);
    return probe->text_status;
}

static int browser_label_font(void *context, MMI32 font, int horizontal, int vertical)
{
    BrowserLabelProbe *probe = context;
    probe->trace[probe->length++] = 'F';
    probe->trace[probe->length] = 0;
    probe->font = font;
    probe->horizontal = horizontal;
    probe->vertical = vertical;
    return probe->font_status;
}

static int studio_browser_labels(void)
{
    const char action[] = {'A', 0, 'B'}, sound[] = "Bells";
    const unsigned short face[] = {'F', 0x00e9, 'l'};
    unsigned char text[24], offsets[16];
    MMStringTable labels = {0};
    MMCollectionStorage storage = {0};
    MMBrowserThumbnailRow row = {0};
    MMArray thumbnails = {NULL, sizeof(row), 1, -1, 0, 0};
    BrowserLabelProbe probe = {0};
    MMStudioBrowserLabelServices services = {NULL, browser_label_text, browser_label_font};
    MMI32 font = 37, selected = 99;

    services.context = &probe;
    probe.text_status = 1;
    probe.font_status = 1;
    probe.label.buffer = probe.storage;
    thumbnails.storage = &storage;
    storage.buffers[0].data = (unsigned char *)&row;
    storage.buffers[0].capacity = sizeof(row);
    row.label_index = 1;
    labels.strings = text;
    labels.string_capacity = sizeof(text);
    labels.entries = offsets;
    labels.entry_capacity = sizeof(offsets);
    labels.unit_bytes = 1;
    labels.stride = 4;
    labels.free_count = -1;
    CHECK(mm_strings_add(&labels, action, sizeof(action), NULL, NULL));
    CHECK(mm_strings_add(&labels, sound, 5, NULL, NULL));
    CHECK(mm_studio_browser_draw_label(&labels, NULL, 0, MM_STUDIO_BROWSER_LABEL_TEXT, &services) == 1);
    CHECK(!strcmp(probe.trace, "T") && mm_string_value_equal(&probe.label, action, sizeof(action)));
    probe.length = 0;
    CHECK(mm_studio_browser_draw_label(&labels, &thumbnails, 0, MM_STUDIO_BROWSER_LABEL_NAMED, &services) == 1);
    CHECK(!strcmp(probe.trace, "T") && mm_string_value_equal(&probe.label, sound, 5));
    CHECK(mm_studio_browser_clear_label(&services) == 1 && !strcmp(probe.trace, "TC"));
    CHECK(mm_string_value_count(&probe.label) == 0);

    probe.length = 0;
    probe.text_status = 0;
    CHECK(mm_studio_browser_draw_label(&labels, &thumbnails, 0, MM_STUDIO_BROWSER_LABEL_NAMED, &services) == 1);
    CHECK(mm_studio_browser_draw_label(&labels, NULL, 0, MM_STUDIO_BROWSER_LABEL_TEXT, &services) == 0);
    CHECK(!strcmp(probe.trace, "TT"));
    row.label_index = 7;
    probe.length = 0;
    CHECK(mm_studio_browser_draw_label(&labels, &thumbnails, 0, MM_STUDIO_BROWSER_LABEL_NAMED, &services) == 0);
    CHECK(!mm_studio_browser_label_font(&labels, 0, &selected) && selected == 99 && probe.length == 0);

    labels.count = labels.bytes = 0;
    labels.unit_bytes = 2;
    labels.stride = 8;
    CHECK(mm_strings_add(&labels, face, 3, &font, NULL));
    CHECK(mm_studio_browser_label_font(&labels, 0, &selected) && selected == font);
    CHECK(!mm_studio_browser_label_font(&labels, 1, &selected) && selected == font);
    probe.text_status = 1;
    CHECK(mm_studio_browser_draw_label(&labels, NULL, 0, MM_STUDIO_BROWSER_LABEL_FONT, &services) == 1);
    CHECK(!strcmp(probe.trace, "TF") && probe.label.unit == 2 && mm_string_value_equal(&probe.label, face, 3));
    CHECK(probe.font == font && probe.horizontal == MM_FONT_ALIGN_LEFT && probe.vertical == MM_FONT_ALIGN_MIDDLE);
    probe.length = 0;
    probe.text_status = -2;
    CHECK(mm_studio_browser_draw_label(&labels, NULL, 0, MM_STUDIO_BROWSER_LABEL_FONT, &services) == -2);
    CHECK(!strcmp(probe.trace, "T"));
    probe.length = 0;
    probe.text_status = 1;
    probe.font_status = -1;
    CHECK(mm_studio_browser_draw_label(&labels, NULL, 0, MM_STUDIO_BROWSER_LABEL_FONT, &services) == -1);
    CHECK(!strcmp(probe.trace, "TF"));
    return 0;
}

typedef struct BrowserPopupProbe
{
    MMPixelRect position;
    int measured, positioned, use_parent, measure_status;
} BrowserPopupProbe;

static int browser_popup_measure(void *context, int use_parent, MMPixelRect *row, MMPixelRect *bounds)
{
    BrowserPopupProbe *probe = context;
    MMPixelRect frame = {3, 4, 67, 18}, parent = {5, 7, 73, 23}, popup = {10, 20, 110, 90};
    ++probe->measured;
    probe->use_parent = use_parent;
    *row = use_parent ? parent : frame;
    *bounds = popup;
    return probe->measure_status;
}

static int browser_popup_position(void *context, const MMPixelRect *bounds)
{
    BrowserPopupProbe *probe = context;
    ++probe->positioned;
    probe->position = *bounds;
    return 1;
}

static int studio_browser_popups(void)
{
    BrowserPopupProbe probe = {0};
    MMStudioBrowserPopupServices services = {NULL, browser_popup_measure, browser_popup_position};
    MMStudioBrowserPopupPayload payload = {17, 29};
    MMBrowserThumbnailRow entries[] = {
        {{1, NULL, 3, 1}, 0, 7, 0},
        {{2, NULL, 0x80000001UL, 0x80000001UL}, 0, 8, 0},
        {{2, NULL, 0x80000001UL, 0}, 0, 9, 0}
    };
    MMCollectionStorage storage = {0};
    MMArray rows = {NULL, sizeof(entries[0]), 3, -1, 0, 0};
    unsigned char text[8], offsets[8];
    MMStringTable labels = {0};
    MMI32 font = 37;
    MMStudioBrowserPopupKind standard, style;
    int warn;

    services.context = &probe;
    probe.measure_status = 1;
    standard = mm_studio_browser_popup_kind(0x545a5448UL);
    style = mm_studio_browser_popup_kind(MM_STUDIO_BROWSER_STYLE_ROOT);
    CHECK(standard == MM_STUDIO_BROWSER_POPUP_THUMBNAILS && style == MM_STUDIO_BROWSER_POPUP_STYLE);
    CHECK(mm_studio_browser_resize_popup(4, 3, 0, MM_STUDIO_BROWSER_POPUP_FONT, &services) == 1);
    CHECK(!probe.measured && !probe.positioned);
    CHECK(mm_studio_browser_resize_popup(3, 3, 0, style, &services) == 1);
    CHECK(probe.measured == 1 && probe.positioned == 1 && !probe.use_parent);
    CHECK(probe.position.left == 10 && probe.position.top == 20 && probe.position.right == 110 &&
          probe.position.bottom == 70);
    CHECK(mm_studio_browser_resize_popup(3, 5, 1, standard, &services) == 1);
    CHECK(probe.position.top == 40 && probe.position.bottom == 90);
    CHECK(mm_studio_browser_resize_popup(2, 5, 0, MM_STUDIO_BROWSER_POPUP_FONT, &services) == 1);
    CHECK(probe.use_parent && probe.position.top == 20 && probe.position.bottom == 66);
    CHECK(mm_studio_browser_resize_popup(0, 5, 0, standard, &services) == 1);
    CHECK(probe.position.top == 20 && probe.position.bottom == 28);
    probe.measure_status = -2;
    CHECK(mm_studio_browser_resize_popup(2, 5, 1, standard, &services) == -2);
    CHECK(probe.measured == 5 && probe.positioned == 4);

    rows.storage = &storage;
    storage.buffers[0].data = (unsigned char *)entries;
    storage.buffers[0].capacity = sizeof(entries);
    CHECK(mm_studio_browser_find_popup(style, &rows, MM_BROWSER_THUMBNAIL_BY_INDEX,
                                      mm_signed_word(0x80000001UL), 0, &warn) == 1 && !warn);
    CHECK(mm_studio_browser_find_popup(style, &rows, MM_BROWSER_THUMBNAIL_BY_INDEX,
                                      mm_signed_word(0x80000002UL), 0, &warn) == MM_STUDIO_BROWSER_NONE && !warn);
    CHECK(mm_studio_browser_find_popup(standard, &rows, MM_BROWSER_THUMBNAIL_BY_INDEX, 2, 0, &warn) == 2 && !warn);
    CHECK(mm_studio_browser_find_popup(standard, &rows, MM_BROWSER_THUMBNAIL_BY_CHUNK, 1, 1, &warn) == 0 && !warn);
    CHECK(mm_studio_browser_find_popup(standard, &rows, MM_BROWSER_THUMBNAIL_BY_CHUNK,
                                      1, 2, &warn) == MM_STUDIO_BROWSER_NONE && warn);
    CHECK(mm_studio_browser_find_popup(standard, &rows, MM_BROWSER_THUMBNAIL_BY_CHUNK,
                                      MM_STUDIO_BROWSER_NONE, 2, &warn) == MM_STUDIO_BROWSER_NONE && !warn);
    CHECK(!mm_studio_browser_popup_payload(style, &rows, NULL, 3, 0, &payload));
    CHECK(payload.first == 17 && payload.second == 29);
    CHECK(mm_studio_browser_popup_payload(style, &rows, NULL, 1, 7, &payload));
    CHECK((MMU32)payload.first == 0x80000001UL && (MMU32)payload.second == 0x80000001UL);
    CHECK(mm_studio_browser_popup_payload(standard, &rows, NULL, 1, 7, &payload));
    CHECK(payload.first == 1 && payload.second == 7);

    labels.strings = text;
    labels.string_capacity = sizeof(text);
    labels.entries = offsets;
    labels.entry_capacity = sizeof(offsets);
    labels.unit_bytes = 1;
    labels.stride = 8;
    labels.free_count = -1;
    CHECK(mm_strings_add(&labels, "Face", 4, &font, NULL));
    CHECK(mm_studio_browser_popup_payload(MM_STUDIO_BROWSER_POPUP_FONT, NULL, &labels, 0, 7, &payload));
    CHECK(payload.first == font && payload.second == 0);
    return 0;
}

typedef struct BrowserPopupOpenProbe
{
    char trace[12];
    int length, fail_at, failure, release_status;
} BrowserPopupOpenProbe;

static int browser_popup_open_effect(void *context, MMStudioBrowserPopupOpenEffect effect,
                                     const MMStudioBrowserPopupOpenPolicy *policy)
{
    static const char phases[] = "BALGIQDCZR";
    BrowserPopupOpenProbe *probe = context;
    if ((unsigned)effect >= sizeof(phases) - 1 || policy->wrap || policy->scroll_step != 1 ||
        policy->handler_priority != -1000)
        return -1;
    probe->trace[probe->length++] = phases[effect];
    probe->trace[probe->length] = 0;
    if (effect == MM_STUDIO_BROWSER_POPUP_RELEASE)
        return probe->release_status;
    return effect == probe->fail_at ? probe->failure : 1;
}

static int studio_browser_open_popups(void)
{
    BrowserPopupOpenProbe probe = {0};
    MMStudioBrowserPopupOpenServices services = {NULL, browser_popup_open_effect};
    services.context = &probe;
    probe.fail_at = -1;
    probe.release_status = 1;
    CHECK(mm_studio_browser_open_popup(MM_STUDIO_BROWSER_POPUP_STYLE, &services) == 1);
    CHECK(!strcmp(probe.trace, "BAGIQDCZ"));
    probe.length = 0;
    CHECK(mm_studio_browser_open_popup(MM_STUDIO_BROWSER_POPUP_FONT, &services) == 1);
    CHECK(!strcmp(probe.trace, "BALGIQDZ"));
    probe.length = 0;
    probe.fail_at = MM_STUDIO_BROWSER_POPUP_ALLOCATE;
    CHECK(mm_studio_browser_open_popup(MM_STUDIO_BROWSER_POPUP_FONT, &services) == 0 && !strcmp(probe.trace, "BA"));
    probe.length = 0;
    probe.fail_at = MM_STUDIO_BROWSER_POPUP_BIND_GRAPHICS;
    CHECK(mm_studio_browser_open_popup(MM_STUDIO_BROWSER_POPUP_FONT, &services) == 0 && !strcmp(probe.trace, "BALGR"));
    probe.length = 0;
    probe.fail_at = MM_STUDIO_BROWSER_POPUP_REGISTER;
    CHECK(mm_studio_browser_open_popup(MM_STUDIO_BROWSER_POPUP_STYLE, &services) == 0 &&
          !strcmp(probe.trace, "BAGIQR"));
    probe.length = 0;
    probe.fail_at = MM_STUDIO_BROWSER_POPUP_DRAW;
    probe.release_status = -1;
    CHECK(mm_studio_browser_open_popup(MM_STUDIO_BROWSER_POPUP_THUMBNAILS, &services) == -1 &&
          !strcmp(probe.trace, "BAGIQDR"));
    probe.length = 0;
    probe.fail_at = MM_STUDIO_BROWSER_POPUP_RESIZE;
    probe.failure = -2;
    CHECK(mm_studio_browser_open_popup(MM_STUDIO_BROWSER_POPUP_STYLE, &services) == -2 &&
          !strcmp(probe.trace, "BAGIQDCZR"));
    return 0;
}

typedef struct BrowserGraphicProbe
{
    char trace[8];
    int length, centered, generated, vertical, cleared;
    int create_status, text_status, help_status;
    long id, help_slot;
    MMU32 number;
    unsigned short label[8];
    MMI32 count;
    MMPixelRect placed;
} BrowserGraphicProbe;

static void browser_graphic_event(BrowserGraphicProbe *probe, char event)
{
    probe->trace[probe->length++] = event;
    probe->trace[probe->length] = 0;
}

static int browser_graphic_create(void *context, MMU32 number, const long *id, MMPixelRect *rect, MMPixelRect *parent)
{
    BrowserGraphicProbe *probe = context;
    MMPixelRect graphic = {4, 6, 25, 27}, frame = {0, 0, 26, 14};
    browser_graphic_event(probe, 'G');
    probe->number = number;
    probe->generated = !id;
    probe->id = id ? *id : 0;
    probe->centered = parent != NULL;
    *rect = graphic;
    if (parent)
        *parent = frame;
    return probe->create_status;
}

static int browser_graphic_position(void *context, const MMPixelRect *rect)
{
    BrowserGraphicProbe *probe = context;
    browser_graphic_event(probe, 'P');
    probe->placed = *rect;
    return 1;
}

static int browser_rollcall_text(void *context, const long *id, int vertical, const MMStringValue *name)
{
    BrowserGraphicProbe *probe = context;
    browser_graphic_event(probe, 'T');
    probe->generated = !id;
    probe->id = id ? *id : 0;
    probe->vertical = vertical;
    if (name->unit != 2 || mm_string_value_count(name) != 2 ||
        ((const unsigned short *)name->buffer)[2] != 0x03a9)
        return -1;
    return probe->text_status;
}

static int browser_rollcall_help(void *context, long slot, const MMStringValue *name)
{
    BrowserGraphicProbe *probe = context;
    browser_graphic_event(probe, 'H');
    probe->help_slot = slot;
    probe->cleared = !name;
    if (name)
    {
        probe->count = mm_string_value_count(name);
        if (name->unit != 2 || probe->count > 8)
            return -1;
        memcpy(probe->label, (const unsigned short *)name->buffer + 1, probe->count * sizeof(unsigned short));
    }
    return probe->help_status;
}

static int studio_browser_graphic_rows(void)
{
    const unsigned short actor_name[] = {'A'}, prop_name[] = {'P'}, text_name[] = {'T', 0x03a9};
    BrowserGraphicProbe probe = {0};
    MMStudioBrowserGraphicServices graphic = {NULL, browser_graphic_create, browser_graphic_position};
    MMStudioBrowserRollCallServices rollcall = {NULL, NULL, 50, 60, browser_rollcall_text, browser_rollcall_help};
    MMStudioBrowserState page = {0};
    MMRollCallTable table;
    MMRollCallActor row = {0};

    graphic.context = rollcall.context = &probe;
    rollcall.graphic = &graphic;
    probe.create_status = probe.help_status = 1;
    page.first = 4;
    page.visible = 2;
    page.override_index = MM_STUDIO_BROWSER_NONE;
    CHECK(mm_studio_browser_draw_graphic(&page, 33, -3, 4, 0, &graphic) == 1);
    CHECK(!strcmp(probe.trace, "GP") && probe.generated && !probe.centered && probe.number == 33);
    CHECK(probe.placed.left == 1 && probe.placed.top == 10 && probe.placed.right == 22 && probe.placed.bottom == 31);

    CHECK(mm_rollcall_table_init(&table, sizeof(row), 2, MM_TEXT_UTF16_LE, 0, NULL) == MM_STORAGE_OK);
    row.data.actor_id = 1;
    row.data.template_number = 75;
    CHECK(mm_rollcall_table_add(&table, actor_name, 1, &row));
    row.data.actor_id = 2;
    row.data.browser_flags = MM_MOVIE_PROP;
    row.data.reference_count = 1;
    row.data.template_number = 76;
    CHECK(mm_rollcall_table_add(&table, prop_name, 1, &row));
    row.data.actor_id = 3;
    row.data.browser_flags = MM_MOVIE_PROP | MM_MOVIE_TEXT;
    CHECK(mm_rollcall_table_add(&table, text_name, 2, &row));

    page.override_index = 6;
    page.override_control = -1;
    probe.length = 0;
    CHECK(mm_studio_browser_draw_rollcall(&page, &table, 1, 0, -3, 4, &rollcall) == 1);
    CHECK(!strcmp(probe.trace, "GPH") && !probe.generated && probe.id == -1 && probe.centered && probe.number == 76);
    CHECK(probe.placed.left == 3 && probe.placed.top == 7 && probe.placed.right == 26 && probe.placed.bottom == 26);
    CHECK(probe.help_slot == 62 && probe.count == 1 && probe.label[0] == 'P');

    probe.length = 0;
    CHECK(mm_studio_browser_draw_rollcall(&page, &table, 1, 1, -3, 4, &rollcall) == 1);
    CHECK(!strcmp(probe.trace, "TH") && !probe.generated && probe.id == -1 && probe.vertical == MM_FONT_ALIGN_MIDDLE);
    CHECK(probe.help_slot == 62 && probe.count == 2 && probe.label[0] == 'T' && probe.label[1] == 0x03a9);

    probe.length = 0;
    probe.create_status = 0;
    CHECK(mm_studio_browser_draw_rollcall(&page, &table, 1, 0, -3, 4, &rollcall) == 0 && !strcmp(probe.trace, "G"));
    probe.length = 0;
    probe.text_status = -2;
    CHECK(mm_studio_browser_draw_rollcall(&page, &table, 1, 1, -3, 4, &rollcall) == -2 && !strcmp(probe.trace, "T"));
    probe.length = 0;
    CHECK(mm_studio_browser_draw_rollcall(&page, &table, 0, 0, -3, 4, &rollcall) == 0 && probe.length == 0);
    CHECK(mm_studio_browser_clear_rollcall_help(3, 0, &rollcall) == 1 && !strcmp(probe.trace, "H"));
    CHECK(probe.cleared && probe.help_slot == 53);
    CHECK(mm_rollcall_table_dispose(&table) == MM_STORAGE_OK);
    return 0;
}

typedef struct BrowserLifecycleProbe
{
    char trace[40];
    MMU32 length;
    MMStudioBrowserContext *context;
    long stock, first_on_save;
    int restore, build, clear_stock, retain, arrows, override, fail_load, fail_apply;
} BrowserLifecycleProbe;

static int browser_lifecycle(void *context, MMStudioBrowserEffect effect, MMStudioBrowserRequest *request)
{
    BrowserLifecycleProbe *probe = context;
    char event;
    int status = 1;
    switch (effect)
    {
    case MM_STUDIO_BROWSER_NEW_STOCK:
        request->source = 2;
        request->thumbnail = 20;
        event = 'N';
        break;
    case MM_STUDIO_BROWSER_RESTORE_STOCK:
        probe->restore = request->count == probe->stock;
        event = 'R';
        break;
    case MM_STUDIO_BROWSER_LOAD_STOCK:
        probe->build = request->enabled;
        request->count = probe->stock;
        status = !probe->fail_load;
        event = 'L';
        break;
    case MM_STUDIO_BROWSER_EMPTY_STOCK: event = 'E'; break;
    case MM_STUDIO_BROWSER_SORT_STOCK:
        if (request->source != 2)
            return -1;
        event = 'S';
        break;
    case MM_STUDIO_BROWSER_BIND_CONTEXT:
        probe->clear_stock = request->enabled;
        event = 'C';
        break;
    case MM_STUDIO_BROWSER_REFRESH:
        status = 0;
        event = 'F';
        break;
    case MM_STUDIO_BROWSER_RESOLVE_THUMBNAIL:
        if (request->thumbnail == 20 && request->source == 2)
            request->thumbnail = 5;
        else if (request->thumbnail == 120 && request->source == 6)
            request->thumbnail = 9;
        else
            request->thumbnail = MM_STUDIO_BROWSER_NONE;
        event = 'T';
        break;
    case MM_STUDIO_BROWSER_MEASURE:
        request->capacity = 4;
        request->count = 14;
        event = 'M';
        break;
    case MM_STUDIO_BROWSER_SHOW_ARROWS:
        probe->arrows = request->enabled;
        event = 'A';
        break;
    case MM_STUDIO_BROWSER_READ_OVERRIDE:
        request->thumbnail = 120;
        request->source = 6;
        request->control = 90;
        status = probe->override;
        event = 'O';
        break;
    case MM_STUDIO_BROWSER_HIDE_CAST: event = 'H'; break;
    case MM_STUDIO_BROWSER_CLEAR_TOOL_TAG: event = 'K'; break;
    case MM_STUDIO_BROWSER_READ_SELECTION:
        if (request->thumbnail != 9)
            return -1;
        request->thumbnail = 120;
        request->source = 6;
        event = 'I';
        break;
    case MM_STUDIO_BROWSER_BUSY: event = request->enabled ? 'B' : 'b'; break;
    case MM_STUDIO_BROWSER_APPLY_SELECTION:
        if (request->thumbnail != 120 || request->source != 6)
            return -1;
        status = probe->fail_apply ? -3 : 1;
        event = 'P';
        break;
    case MM_STUDIO_BROWSER_DISMISS: event = 'D'; break;
    case MM_STUDIO_BROWSER_STOP_AUDIO: event = 'Q'; break;
    case MM_STUDIO_BROWSER_SAVE_STOCK:
        if (request->count != probe->stock)
            return -1;
        probe->retain = request->enabled;
        probe->first_on_save = probe->context->first;
        event = 'V';
        break;
    case MM_STUDIO_BROWSER_MINIMIZE_CACHE: event = 'm'; break;
    case MM_STUDIO_BROWSER_RELEASE_GRAPHICS: event = 'G'; break;
    default: return -1;
    }
    if (probe->length + 1 >= sizeof(probe->trace))
        return -1;
    probe->trace[probe->length++] = event;
    probe->trace[probe->length] = 0;
    return status;
}

static int studio_browser_lifecycle(void)
{
    MMStudioBrowserState state = {0};
    MMStudioBrowserContext context = {0};
    BrowserLifecycleProbe probe = {0};
    MMStudioBrowserServices services = {NULL, browser_lifecycle};
    long stock_count = 0;
    services.context = &probe;
    probe.context = &context;
    probe.stock = 8;
    mm_studio_browser_configure(&state, 1, -1);
    CHECK(mm_studio_browser_initialize_list(&state, &context, 50, 7, -1, 6, &stock_count, &services));
    CHECK(!strcmp(probe.trace, "NLSCFTTMAO") && probe.arrows && probe.build && probe.clear_stock);
    CHECK(state.first == 4 && state.selection == -1 && stock_count == 8 && context.id == 50);
    CHECK(context.root_number == 7 && !context.has_stock);

    state.first = 12;
    probe.length = 0;
    CHECK(mm_studio_browser_release(&state, &context, stock_count, &services));
    CHECK(!strcmp(probe.trace, "VmG") && probe.retain && probe.first_on_save == 12);
    CHECK(context.has_stock && context.stock_count == 8 && context.first == 12);

    probe.length = 0;
    state.first = 0;
    CHECK(mm_studio_browser_initialize_list(&state, &context, 50, 7, 120, 6, &stock_count, &services));
    CHECK(!strcmp(probe.trace, "RLCFTMAO") && probe.restore && !probe.build && !probe.clear_stock);
    CHECK(state.first == 12 && state.selection == 9);

    probe.length = 0;
    probe.override = 1;
    state.first = 0;
    CHECK(mm_studio_browser_initialize_list(&state, &context, 50, 7, -1, 6, &stock_count, &services));
    CHECK(!strcmp(probe.trace, "RLCFTMAOT") && state.first == 8 && state.selection == -1);
    CHECK(state.override_control == 90 && state.override_index == 9);

    probe.length = 0;
    probe.fail_load = 1;
    CHECK(!mm_studio_browser_initialize_list(&state, &context, 50, 8, -1, 6, &stock_count, &services));
    CHECK(!strcmp(probe.trace, "NL") && context.root_number == 7 && context.has_stock);
    probe.length = 0;
    probe.fail_load = 0;
    probe.stock = 0;
    CHECK(!mm_studio_browser_initialize_list(&state, NULL, 50, 8, -1, 6, &stock_count, &services));
    CHECK(!strcmp(probe.trace, "NLE"));

    probe.length = 0;
    CHECK(mm_studio_browser_finish(&state, 0, 0, &services) == 1 && !strcmp(probe.trace, "QD"));
    probe.length = 0;
    CHECK(mm_studio_browser_finish(&state, 1, 1, &services) == 1 && !strcmp(probe.trace, "KHDQ"));
    probe.length = 0;
    state.selection = 9;
    CHECK(mm_studio_browser_finish(&state, 1, 0, &services) == 1 && !strcmp(probe.trace, "HIBPbD"));
    probe.length = 0;
    CHECK(mm_studio_browser_finish(&state, 1, 1, &services) == 1 && !strcmp(probe.trace, "HIBPbDQ"));
    probe.length = 0;
    probe.fail_apply = 1;
    CHECK(mm_studio_browser_finish(&state, 1, 1, &services) == -3 && !strcmp(probe.trace, "HIBPb"));
    return 0;
}

typedef struct BrowserLaunchProbe
{
    MMStudioBrowserLaunch browser;
    MMStudioBrowserLaunchEffect effects[32];
    MMU32 count;
    int fail_effect, fail_status, busy, visible;
    MMI32 sound_source;
} BrowserLaunchProbe;

static int browser_launch_effect(void *context, MMStudioBrowserLaunchEffect effect, MMStudioBrowserLaunchRequest *request)
{
    BrowserLaunchProbe *probe = context;
    if (probe->count == sizeof(probe->effects) / sizeof(probe->effects[0]))
        return -1;
    probe->effects[probe->count++] = effect;
    if (probe->fail_effect == (int)effect + 1)
        return probe->fail_status;
    switch (effect)
    {
    case MM_STUDIO_LAUNCH_BUSY:
        probe->busy += request->enabled ? 1 : -1;
        break;
    case MM_STUDIO_LAUNCH_READ_BACKGROUND:
        request->background_number = 0x80002000UL;
        request->tag.number = 15;
        request->tag.sid = 7;
        request->camera = 3;
        break;
    case MM_STUDIO_LAUNCH_READ_ACTION: request->action = 13; break;
    case MM_STUDIO_LAUNCH_READ_SOUND_TOOL:
        request->tag.sid = probe->sound_source;
        request->tag.number = 75;
        break;
    case MM_STUDIO_LAUNCH_INITIALIZE: probe->browser = request->browser; break;
    case MM_STUDIO_LAUNCH_VISIBLE: probe->visible = request->enabled; break;
    case MM_STUDIO_LAUNCH_FIND_CONTEXT: return 0;
    default: break;
    }
    return 1;
}

static int browser_launch_saw(const BrowserLaunchProbe *probe, MMStudioBrowserLaunchEffect effect)
{
    MMU32 i;
    for (i = 0; i < probe->count; ++i)
        if (probe->effects[i] == effect)
            return 1;
    return 0;
}

static int studio_browser_launch(void)
{
    static const MMStudioBrowserFamily families[] = {
        MM_STUDIO_BROWSER_BACKGROUNDS, MM_STUDIO_BROWSER_CAMERAS, MM_STUDIO_BROWSER_TEMPLATES,
        MM_STUDIO_BROWSER_TEMPLATES, MM_STUDIO_BROWSER_ACTIONS, MM_STUDIO_BROWSER_SCENE_SORTER,
        MM_STUDIO_BROWSER_SOUNDS, MM_STUDIO_BROWSER_SOUNDS, MM_STUDIO_BROWSER_SOUNDS,
        MM_STUDIO_BROWSER_IMPORT_SOUNDS, MM_STUDIO_BROWSER_IMPORT_SOUNDS, MM_STUDIO_BROWSER_IMPORT_SOUNDS,
        MM_STUDIO_BROWSER_ROLL_CALL, MM_STUDIO_BROWSER_ROLL_CALL
    };
    const MMU32 types[] = {0x424b5448UL, 0x424b5448UL, 0x50525448UL, 0x544d5448UL, 0, 0,
                          0x53465448UL, 0x53565448UL, 0x534d5448UL, 0x53465448UL, 0x53565448UL, 0x534d5448UL,
                          0x50525448UL, 0x544d5448UL};
    MMStudioBrowserLaunchServices services = {NULL, browser_launch_effect};
    BrowserLaunchProbe probe;
    long ids[MM_STUDIO_LAUNCH_COUNT];
    int i, cached, sorter, roll_call;
    services.context = &probe;
    for (i = 0; i < MM_STUDIO_LAUNCH_COUNT; ++i)
        ids[i] = 200 + 11 * i;
    for (i = 0; i < MM_STUDIO_LAUNCH_COUNT; ++i)
    {
        memset(&probe, 0, sizeof(probe));
        probe.sound_source = i == MM_STUDIO_LAUNCH_EFFECT ? 0 : 6;
        probe.visible = -1;
        CHECK(mm_studio_browser_launch(ids[i], 2, ids, &services) == 1);
        CHECK(!probe.busy && probe.effects[0] == MM_STUDIO_LAUNCH_BUSY &&
              probe.effects[probe.count - 1] == MM_STUDIO_LAUNCH_BUSY);
        sorter = i == MM_STUDIO_LAUNCH_SORTER;
        roll_call = families[i] == MM_STUDIO_BROWSER_ROLL_CALL;
        cached = i <= MM_STUDIO_LAUNCH_ACTOR || families[i] == MM_STUDIO_BROWSER_SOUNDS;
        CHECK(probe.visible == (sorter ? -1 : 1));
        CHECK(browser_launch_saw(&probe, MM_STUDIO_LAUNCH_OPEN_SORTER) == sorter);
        CHECK(browser_launch_saw(&probe, MM_STUDIO_LAUNCH_DRAW) == !sorter);
        CHECK(browser_launch_saw(&probe, MM_STUDIO_LAUNCH_NEW_CONTEXT) == cached &&
              browser_launch_saw(&probe, MM_STUDIO_LAUNCH_SAVE_CONTEXT) == cached);
        CHECK(browser_launch_saw(&probe, MM_STUDIO_LAUNCH_PUBLISH_ROLL_CALL) == roll_call);
        if (sorter)
            continue;
        CHECK(probe.browser.id == ids[i] && probe.browser.family == families[i] && probe.browser.root_type == types[i]);
        CHECK(probe.browser.prop == (i == MM_STUDIO_LAUNCH_PROP || i == MM_STUDIO_LAUNCH_ROLL_CALL_PROP));
        CHECK(probe.browser.root_number == (i == MM_STUDIO_LAUNCH_CAMERA ? 0x80002000UL : MM_BROWSER_THUMBNAIL_ANY));
        if (i == MM_STUDIO_LAUNCH_BACKGROUND)
            CHECK(probe.browser.selection == mm_signed_word(0x80002000UL) && probe.browser.source == 7);
        if (i == MM_STUDIO_LAUNCH_CAMERA)
            CHECK(probe.browser.selection == 3 && probe.browser.source == 7 &&
                  probe.browser.child_type == 0x43415448UL && probe.browser.key == MM_BROWSER_THUMBNAIL_BY_CHILD);
        if (i == MM_STUDIO_LAUNCH_ACTION)
            CHECK(probe.browser.first == 13 && probe.browser.selection == 13 &&
                  browser_launch_saw(&probe, MM_STUDIO_LAUNCH_PREPARE_ACTIONS));
        if (families[i] == MM_STUDIO_BROWSER_SOUNDS)
            CHECK(probe.browser.selection == 75 && probe.browser.source == probe.sound_source &&
                  probe.browser.sound_style == MM_SOUND_STYLE_EFFECT + i - MM_STUDIO_LAUNCH_EFFECT);
        if (families[i] == MM_STUDIO_BROWSER_IMPORT_SOUNDS)
            CHECK(probe.browser.selection == MM_STUDIO_BROWSER_NONE &&
                  probe.browser.sound_style == MM_SOUND_STYLE_EFFECT + i - MM_STUDIO_LAUNCH_IMPORT_EFFECT &&
                  !browser_launch_saw(&probe, MM_STUDIO_LAUNCH_READ_SOUND_TOOL));
    }

    memset(&probe, 0, sizeof(probe));
    probe.fail_effect = MM_STUDIO_LAUNCH_HAS_SCENE + 1;
    CHECK(mm_studio_browser_launch(ids[MM_STUDIO_LAUNCH_BACKGROUND], 2, ids, &services) == 1);
    CHECK(probe.browser.selection == MM_STUDIO_BROWSER_NONE && probe.browser.source == 2 && !probe.busy);
    probe.count = 0;
    CHECK(!mm_studio_browser_launch(ids[MM_STUDIO_LAUNCH_CAMERA], 2, ids, &services));
    CHECK(!probe.visible && !probe.busy && !browser_launch_saw(&probe, MM_STUDIO_LAUNCH_CREATE));

    memset(&probe, 0, sizeof(probe));
    probe.fail_effect = MM_STUDIO_LAUNCH_NEW_CONTEXT + 1;
    probe.sound_source = MM_STUDIO_BROWSER_NONE;
    CHECK(mm_studio_browser_launch(ids[MM_STUDIO_LAUNCH_EFFECT], 2, ids, &services) == 1);
    CHECK(probe.visible && !probe.busy && probe.browser.source == 2 && probe.browser.selection == MM_STUDIO_BROWSER_NONE);
    CHECK(!browser_launch_saw(&probe, MM_STUDIO_LAUNCH_SAVE_CONTEXT));

    memset(&probe, 0, sizeof(probe));
    probe.fail_effect = MM_STUDIO_LAUNCH_FIND_CONTEXT + 1;
    probe.fail_status = 1;
    CHECK(mm_studio_browser_launch(ids[MM_STUDIO_LAUNCH_PROP], 2, ids, &services) == 1);
    CHECK(probe.visible && !probe.busy && browser_launch_saw(&probe, MM_STUDIO_LAUNCH_SAVE_CONTEXT));
    CHECK(!browser_launch_saw(&probe, MM_STUDIO_LAUNCH_NEW_CONTEXT));

    memset(&probe, 0, sizeof(probe));
    probe.fail_effect = MM_STUDIO_LAUNCH_DRAW + 1;
    CHECK(mm_studio_browser_launch(ids[MM_STUDIO_LAUNCH_ACTOR], 2, ids, &services) == 1);
    CHECK(probe.visible && !probe.busy && !browser_launch_saw(&probe, MM_STUDIO_LAUNCH_DROP_BROWSER));

    memset(&probe, 0, sizeof(probe));
    probe.fail_effect = MM_STUDIO_LAUNCH_INITIALIZE + 1;
    probe.fail_status = -2;
    CHECK(mm_studio_browser_launch(ids[MM_STUDIO_LAUNCH_ROLL_CALL_ACTOR], 2, ids, &services) == -2);
    CHECK(!probe.visible && !probe.busy && browser_launch_saw(&probe, MM_STUDIO_LAUNCH_DROP_BROWSER));
    CHECK(!browser_launch_saw(&probe, MM_STUDIO_LAUNCH_PUBLISH_ROLL_CALL));

    memset(&probe, 0, sizeof(probe));
    probe.fail_effect = MM_STUDIO_LAUNCH_OPEN_SORTER + 1;
    probe.visible = -1;
    CHECK(mm_studio_browser_launch(ids[MM_STUDIO_LAUNCH_SORTER], 2, ids, &services) == 1);
    CHECK(probe.visible == -1 && !probe.busy && browser_launch_saw(&probe, MM_STUDIO_LAUNCH_SORTER_ERROR));
    return 0;
}

typedef struct SplotProbe
{
    MMStudioSplotEffect effects[64];
    MMU32 ticks, camera_root, camera_slot;
    unsigned size, openings[MM_STUDIO_SPLOT_ASSET_COUNT];
    int open[MM_STUDIO_SPLOT_ASSET_COUNT], reads, busy, purges, handoffs, failure;
    MMI32 sounds;
    MMU32 music;
} SplotProbe;

static MMU32 splot_clock(void *context)
{
    return ++((SplotProbe *)context)->ticks;
}

static int splot_effect(void *context, MMStudioSplotEffect effect, MMStudioSplotRequest *request)
{
    static const MMI32 counts[] = {3, 2, 4, 3, 2};
    SplotProbe *probe = context;
    if (probe->size == sizeof(probe->effects) / sizeof(probe->effects[0]))
        return -1;
    probe->effects[probe->size++] = effect;
    if (probe->failure == (int)effect + 1)
        return 0;
    switch (effect)
    {
    case MM_STUDIO_SPLOT_BUSY: probe->busy += request->value ? 1 : -1; break;
    case MM_STUDIO_SPLOT_OPEN_CATALOG:
        ++probe->openings[request->asset];
        probe->open[request->asset] = 1;
        request->count = counts[request->asset];
        if (request->asset == MM_STUDIO_SPLOT_CAMERA)
        {
            if (request->root_type != 0x424b5448UL || request->child_type != 0x43415448UL)
                return -1;
            probe->camera_root = request->root_number;
        }
        break;
    case MM_STUDIO_SPLOT_CLOSE_CATALOG: probe->open[request->asset] = 0; break;
    case MM_STUDIO_SPLOT_CATALOG_COUNT:
        request->count = probe->open[request->asset] ? counts[request->asset] : 0;
        return probe->open[request->asset];
    case MM_STUDIO_SPLOT_READ_TAG:
        if (!probe->open[request->asset] || request->index < 0 || request->index >= counts[request->asset])
            return -1;
        request->tag.sid = 2;
        request->tag.number = 100 + 10 * request->asset + request->index;
        ++probe->reads;
        break;
    case MM_STUDIO_SPLOT_BUILD_CAMERA_TAG:
        if (request->tag.sid != 2 || request->tag.number != probe->camera_root || request->child_type != 0x43414d20UL)
            return -1;
        probe->camera_slot = request->camera;
        request->tag.number = 800;
        break;
    case MM_STUDIO_SPLOT_CHANGE_CAMERA:
        if (request->tag.number != 800 || request->camera != probe->camera_slot)
            return -1;
        break;
    case MM_STUDIO_SPLOT_SCENE_COUNT: request->count = 1; break;
    case MM_STUDIO_SPLOT_SOUND_DURATION: probe->sounds = request->value; break;
    case MM_STUDIO_SPLOT_PURGE_FILES: ++probe->purges; break;
    case MM_STUDIO_SPLOT_HANDOFF: ++probe->handoffs; break;
    default: break;
    }
    return 1;
}

static int splot_edit(void *context, MMMovieEditApply apply, const void *request)
{
    SplotProbe *probe = context;
    const MMMovieSoundPlacement *sound = request;
    if (apply != mm_movie_edit_place_sound || probe->effects[probe->size - 1] != MM_STUDIO_SPLOT_CACHE_TAG ||
        sound->actor || !sound->loop || sound->queue || sound->cel || sound->tag->sid != 2 ||
        sound->volume != MM_MOVIE_SOUND_DEFAULT_VOLUME || sound->style != MM_MOVIE_SOUND_DEFAULT_STYLE)
        return -1;
    probe->music = sound->tag->number;
    return 1;
}

static int studio_splot(void)
{
    MMStudioSplot splot = {0};
    SplotProbe probe = {0};
    MMStudioSplotServices services = {NULL, 1, splot_effect, splot_edit};
    MMI32 flags[MM_STUDIO_SPLOT_ROLL_COUNT] = {0};
    MMI32 first[MM_STUDIO_SPLOT_ASSET_COUNT];
    const MMStudioSplotEffect accept[] = {
        MM_STUDIO_SPLOT_CLOSE_SCENE, MM_STUDIO_SPLOT_CLEAR_UNDO, MM_STUDIO_SPLOT_HANDOFF,
        MM_STUDIO_SPLOT_RELEASE_GRAPHICS
    };
    int i;
    services.context = &probe;
    probe.ticks = 0x1200;
    CHECK(mm_studio_splot_init(&splot, NULL, splot_clock, &probe));
    CHECK(splot.deck_count == MM_STUDIO_SPLOT_ASSET_COUNT && probe.ticks == 0x1205);
    for (i = 0; i < MM_STUDIO_SPLOT_ASSET_COUNT; ++i)
        CHECK(splot.random[i].seed == mm_random_seed_from_ticks(0x1201 + i));

    probe.failure = MM_STUDIO_SPLOT_NEW_VIEW + 1;
    CHECK(!mm_studio_splot_prepare_view(400, &services));
    CHECK(probe.size == 7 && probe.effects[5] == MM_STUDIO_SPLOT_RELEASE_MOVIE &&
          probe.effects[6] == MM_STUDIO_SPLOT_RELEASE_CLIENT);
    probe.failure = 0;
    probe.size = 0;
    CHECK(mm_studio_splot_prepare_view(400, &services) && probe.size == 7 &&
          probe.effects[5] == MM_STUDIO_SPLOT_INVALIDATE && probe.effects[6] == MM_STUDIO_SPLOT_RELEASE_CLIENT);

    probe.size = 0;
    CHECK(mm_studio_splot_roll(&splot, flags, &services) && splot.dirty && !probe.busy);
    CHECK(flags[0] == 1 && flags[1] == 1 && flags[2] == 1 && flags[3] == 1);
    CHECK(probe.camera_root == (MMU32)(100 + splot.selected[MM_STUDIO_SPLOT_BACKGROUND]));
    memcpy(first, splot.selected, sizeof(first));
    memset(flags, 0, sizeof(flags));
    flags[MM_STUDIO_SPLOT_ROLL_CAMERA] = 2;
    probe.size = 0;
    CHECK(mm_studio_splot_roll(&splot, flags, &services) && splot.dirty && flags[MM_STUDIO_SPLOT_ROLL_CAMERA] == 2);
    for (i = 0; i < MM_STUDIO_SPLOT_ASSET_COUNT; ++i)
        CHECK((first[i] != splot.selected[i]) == (i == MM_STUDIO_SPLOT_CAMERA) && probe.openings[i] == 1);

    memset(flags, 0, sizeof(flags));
    flags[MM_STUDIO_SPLOT_ROLL_CAST] = 1;
    probe.size = 0;
    CHECK(mm_studio_splot_roll(&splot, flags, &services));
    CHECK(splot.selected[MM_STUDIO_SPLOT_ACTOR] != first[MM_STUDIO_SPLOT_ACTOR] &&
          splot.selected[MM_STUDIO_SPLOT_PROP] != first[MM_STUDIO_SPLOT_PROP] &&
          splot.selected[MM_STUDIO_SPLOT_MUSIC] == first[MM_STUDIO_SPLOT_MUSIC]);

    memset(flags, 0, sizeof(flags));
    flags[MM_STUDIO_SPLOT_ROLL_BACKGROUND] = 1;
    probe.size = 0;
    CHECK(mm_studio_splot_roll(&splot, flags, &services) && flags[MM_STUDIO_SPLOT_ROLL_CAMERA] == 1);
    CHECK(splot.selected[MM_STUDIO_SPLOT_BACKGROUND] != first[MM_STUDIO_SPLOT_BACKGROUND] &&
          probe.openings[MM_STUDIO_SPLOT_CAMERA] == 2 &&
          probe.camera_root == (MMU32)(100 + splot.selected[MM_STUDIO_SPLOT_BACKGROUND]));

    for (i = 1; i <= 5; ++i)
    {
        probe.size = 0;
        CHECK(mm_studio_splot_update(&splot, &services) && !probe.busy && probe.purges == (i == 5));
        CHECK(probe.effects[2] == MM_STUDIO_SPLOT_REMOVE_SCENE &&
              probe.effects[probe.size - 2] == MM_STUDIO_SPLOT_PLAY_SOUND &&
              probe.camera_slot == (MMU32)(110 + splot.selected[MM_STUDIO_SPLOT_CAMERA]) &&
              probe.music == (MMU32)(140 + splot.selected[MM_STUDIO_SPLOT_MUSIC]) &&
              probe.sounds == MM_FRAME_SOUND_LONG);
    }
    probe.failure = MM_STUDIO_SPLOT_CACHE_BACKGROUND + 1;
    probe.size = 0;
    CHECK(!mm_studio_splot_update(&splot, &services) && !probe.busy && splot.dirty);
    CHECK(probe.sounds == MM_FRAME_SOUND_OFF && probe.effects[probe.size - 2] == MM_STUDIO_SPLOT_CACHE_BACKGROUND &&
          probe.effects[probe.size - 1] == MM_STUDIO_SPLOT_BUSY);
    probe.failure = MM_STUDIO_SPLOT_OPEN_CATALOG + 1;
    probe.open[MM_STUDIO_SPLOT_CAMERA] = 0;
    memset(flags, 0, sizeof(flags));
    probe.size = 0;
    CHECK(!mm_studio_splot_roll(&splot, flags, &services) && !splot.dirty && !probe.busy);
    CHECK(probe.effects[probe.size - 2] == MM_STUDIO_SPLOT_CLOSE_CATALOG &&
          probe.effects[probe.size - 1] == MM_STUDIO_SPLOT_BUSY);
    probe.size = 0;
    CHECK(mm_studio_splot_update(&splot, &services) && !probe.size);
    probe.failure = 0;
    probe.size = 0;
    CHECK(mm_studio_splot_dismiss(1, 1, &services) && probe.handoffs == 1 &&
          probe.size == sizeof(accept) / sizeof(accept[0]) && !memcmp(probe.effects, accept, sizeof(accept)));
    probe.size = 0;
    CHECK(mm_studio_splot_dismiss(0, 1, &services) && probe.handoffs == 1 && probe.purges == 2 && !probe.busy &&
          probe.effects[0] == MM_STUDIO_SPLOT_STOP_SOUND && probe.effects[4] == MM_STUDIO_SPLOT_RELEASE_GRAPHICS);
    probe.size = 0;
    CHECK(mm_studio_splot_dispose(&splot, 1, &services) && !splot.deck_count && probe.sounds == MM_FRAME_SOUND_SHORT);
    for (i = 0; i < MM_STUDIO_SPLOT_ASSET_COUNT; ++i)
        CHECK(!probe.open[i]);
    return 0;
}

typedef struct StudioSceneSeek
{
    MMSceneOwner scene;
    void *caption;
    int status, calls;
} StudioSceneSeek;

static int studio_seek_idle(void *p) { (void)p; return 0; }
static void studio_seek_notice(void *p, int notice, int value) { (void)p; (void)notice; (void)value; }
static int studio_seek_caption(void *p, MMTextBoxRuntimeApply apply, void *request)
{
    StudioSceneSeek *seek = p;
    (void)apply;
    CHECK(*(const MMI32 *)request == seek->scene.data.currentFrame);
    CHECK(seek->scene.runtime.publication.phase == MM_MOVIE_FRAME_PREPARED);
    return 0;
}

static int studio_apply_scene_seek(StudioSceneSeek *seek, MMSceneRuntimeApply apply, void *request)
{
    MMSceneRuntimeServices runtime = {0};
    MMSceneMemberList *captions = &seek->scene.members[MM_SCENE_TEXTS];
    ++seek->calls;
    if (seek->status < 0)
        return seek->status;
    seek->caption = seek;
    captions->count = seek->status == 0;
    captions->storage.buffers[0].data = (unsigned char *)&seek->caption;
    runtime.events.owner = &seek->scene;
    runtime.events.with_caption = studio_seek_caption;
    runtime.playing = runtime.recording = studio_seek_idle;
    runtime.notice = studio_seek_notice;
    return apply(request, &runtime);
}

typedef struct TheaterProbe
{
    MMStudioTheaterEffect effects[48];
    unsigned size;
    MMI32 parent;
    StudioSceneSeek seek;
    int busy, purges, current, client, pending, pending_view, has_scenes, playing;
    int opened, loaded, pending_switch, discarded_view, failure, failure_status;
} TheaterProbe;

static int theater_effect(void *context, MMStudioTheaterEffect effect, MMStudioTheaterRequest *request)
{
    TheaterProbe *probe = context;
    if (probe->size == sizeof(probe->effects) / sizeof(probe->effects[0]))
        return -1;
    probe->effects[probe->size++] = effect;
    if (probe->failure == (int)effect + 1)
        return probe->failure_status;
    switch (effect)
    {
    case MM_STUDIO_THEATER_CREATE: probe->parent = request->value; break;
    case MM_STUDIO_THEATER_OPEN_COMPLETED: probe->opened = request->value; break;
    case MM_STUDIO_THEATER_NEW_CLIENT: probe->client = 1; break;
    case MM_STUDIO_THEATER_BUSY: probe->busy += request->value ? 1 : -1; break;
    case MM_STUDIO_THEATER_HAS_MOVIE: return probe->current;
    case MM_STUDIO_THEATER_RELEASE_MOVIE: probe->current = 0; break;
    case MM_STUDIO_THEATER_PURGE_FILES: ++probe->purges; break;
    case MM_STUDIO_THEATER_OPEN_MOVIE:
        if (!probe->client)
            return -1;
        probe->pending = 1;
        break;
    case MM_STUDIO_THEATER_RELEASE_CLIENT: probe->client = 0; break;
    case MM_STUDIO_THEATER_NEW_VIEW:
        if (!probe->pending)
            return -1;
        probe->pending_view = 1;
        break;
    case MM_STUDIO_THEATER_HAS_SCENES: return probe->has_scenes;
    case MM_STUDIO_THEATER_SWITCH_SCENE:
        if (request->value != 0 || !(request->pending_movie ? probe->pending : probe->current))
            return -1;
        probe->pending_switch = request->pending_movie;
        break;
    case MM_STUDIO_THEATER_PUBLISH_MOVIE:
        if (probe->current || !probe->pending_view)
            return -1;
        probe->current = 1;
        probe->pending = probe->pending_view = 0;
        break;
    case MM_STUDIO_THEATER_DISCARD_MOVIE:
        probe->discarded_view += probe->pending_view;
        probe->pending = probe->pending_view = 0;
        break;
    case MM_STUDIO_THEATER_LOAD_COMPLETED: probe->loaded = request->value; break;
    case MM_STUDIO_THEATER_IS_PLAYING: return probe->playing;
    case MM_STUDIO_THEATER_TOGGLE_PLAY: probe->playing = !probe->playing; break;
    default: break;
    }
    return 1;
}

static int theater_scene_runtime(void *p, MMSceneRuntimeApply apply, void *request)
{
    TheaterProbe *probe = p;
    CHECK(probe->size == 4 && probe->effects[3] == MM_STUDIO_THEATER_SWITCH_SCENE && !probe->pending_switch);
    return studio_apply_scene_seek(&probe->seek, apply, request);
}

typedef struct NavigationProbe
{
    MMStudioNavigationEffect effects[8];
    MMU32 values[8];
    int count, editor, building, close, choice, finish;
} NavigationProbe;

static int navigation_effect(void *context, MMStudioNavigationEffect effect, MMU32 value)
{
    NavigationProbe *probe = context;
    if (probe->count >= 8)
        return -1;
    probe->effects[probe->count] = effect;
    probe->values[probe->count++] = value;
    switch (effect)
    {
    case MM_STUDIO_NAV_LOAD_STUDIO: return probe->editor;
    case MM_STUDIO_NAV_LOAD_BUILDING: return probe->building;
    case MM_STUDIO_NAV_PREPARE_SHUTDOWN: return probe->close;
    case MM_STUDIO_NAV_FINISH_SHUTDOWN: return probe->finish;
    case MM_STUDIO_NAV_QUERY_EXIT: return probe->choice;
    default: return 1;
    }
}

static int studio_navigation(void)
{
    NavigationProbe probe = {{MM_STUDIO_NAV_LOAD_STUDIO}, {0}, 0, 1, 1, 1, MM_STUDIO_EXIT_CANCEL, 1};
    MMStudioNavigationServices services = {NULL, navigation_effect};
    MMStudioQuitState quit = {0, 0, 0, 0};
    services.context = &probe;

    CHECK(mm_studio_enter(71, 315, &services) > 0 && probe.count == 3 &&
          probe.effects[0] == MM_STUDIO_NAV_LOAD_STUDIO && probe.effects[1] == MM_STUDIO_NAV_RELEASE_ROOM &&
          probe.values[1] == 71 && probe.effects[2] == MM_STUDIO_NAV_RUN_PROJECT && probe.values[2] == 315);
    probe.count = 0;
    CHECK(mm_studio_enter(71, MM_STUDIO_NO_PROJECT, &services) > 0 && probe.count == 2);
    probe.count = probe.editor = 0;
    CHECK(!mm_studio_enter(71, 315, &services) && probe.count == 2 && probe.effects[1] == MM_STUDIO_NAV_LOAD_FAILED);
    probe.count = probe.close = 0;
    CHECK(!mm_studio_return_to_building(&services) && probe.count == 2 &&
          probe.effects[0] == MM_STUDIO_NAV_PREPARE_SHUTDOWN &&
          probe.effects[1] == MM_STUDIO_NAV_RESTORE_ROOM && probe.values[1] == 0);
    probe.count = 0;
    probe.close = 1;
    probe.building = 0;
    CHECK(!mm_studio_return_to_building(&services) && probe.count == 3 &&
          probe.effects[1] == MM_STUDIO_NAV_LOAD_BUILDING &&
          probe.effects[2] == MM_STUDIO_NAV_RESTORE_ROOM && probe.values[2] == 1);
    probe.count = 0;
    probe.building = 1;
    CHECK(mm_studio_return_to_building(&services) > 0 && probe.count == 4 &&
          probe.effects[2] == MM_STUDIO_NAV_FINISH_SHUTDOWN && probe.values[2] == 1 &&
          probe.effects[3] == MM_STUDIO_NAV_RELEASE_STUDIO);
    probe.count = 0;
    probe.finish = -9;
    CHECK(mm_studio_return_to_building(&services) == -9 && probe.count == 4 &&
          probe.effects[3] == MM_STUDIO_NAV_RELEASE_STUDIO);

    probe.count = 0;
    probe.finish = 1;
    CHECK(!mm_studio_exit(&services) && probe.count == 1 && probe.effects[0] == MM_STUDIO_NAV_QUERY_EXIT);
    probe.count = 0;
    probe.choice = MM_STUDIO_EXIT_BUILDING;
    CHECK(mm_studio_exit(&services) > 0 && probe.count == 5 &&
          probe.effects[2] == MM_STUDIO_NAV_LOAD_BUILDING &&
          probe.effects[3] == MM_STUDIO_NAV_FINISH_SHUTDOWN && probe.values[3] == 1 &&
          probe.effects[4] == MM_STUDIO_NAV_RELEASE_STUDIO);
    probe.count = 0;
    probe.building = 0;
    CHECK(!mm_studio_exit(&services) && probe.count == 4 &&
          probe.effects[3] == MM_STUDIO_NAV_RESTORE_ROOM && probe.values[3] == 1);
    probe.count = 0;
    probe.choice = MM_STUDIO_EXIT_QUIT;
    CHECK(mm_studio_exit(&services) > 0 && probe.count == 4 &&
          probe.effects[2] == MM_STUDIO_NAV_FINISH_SHUTDOWN && probe.values[2] == 0 &&
          probe.effects[3] == MM_STUDIO_NAV_MARK_QUIT);
    probe.count = probe.close = 0;
    CHECK(!mm_studio_exit(&services) && probe.count == 2);

    probe.count = 0;
    quit.quitting = quit.in_portfolio = 1;
    CHECK(!mm_studio_quit(&quit, 1, &services) && !probe.count);
    quit.quitting = 0;
    CHECK(!mm_studio_quit(&quit, 0, &services) && probe.count == 1 &&
          probe.effects[0] == MM_STUDIO_NAV_ENSURE_INTERACTIVE);
    probe.count = quit.in_portfolio = 0;
    quit.modal_depth = 1;
    CHECK(!mm_studio_quit(&quit, 1, &services) && probe.count == 1 &&
          probe.effects[0] == MM_STUDIO_NAV_ENSURE_INTERACTIVE);
    probe.count = 0;
    quit.suspended_commands = 1;
    CHECK(!mm_studio_quit(&quit, 0, &services) && probe.count == 1 &&
          probe.effects[0] == MM_STUDIO_NAV_PREPARE_SHUTDOWN);
    probe.count = 0;
    probe.close = 1;
    CHECK(mm_studio_quit(&quit, 0, &services) > 0 && probe.count == 3 &&
          probe.effects[1] == MM_STUDIO_NAV_FINISH_SHUTDOWN && probe.values[1] == 0 &&
          probe.effects[2] == MM_STUDIO_NAV_MARK_QUIT);
    probe.count = 0;
    CHECK(mm_studio_quit(&quit, 1, &services) > 0 && probe.count == 2 &&
          probe.effects[0] == MM_STUDIO_NAV_FORCE_CLOSE && probe.effects[1] == MM_STUDIO_NAV_MARK_QUIT);
    return 0;
}

typedef struct StudioShutdownProbe
{
    int movie, views, scrollbars, busy, purges, query, close, purge;
} StudioShutdownProbe;

static int studio_shutdown_effect(void *context, MMStudioShutdownEffect effect, int value)
{
    StudioShutdownProbe *probe = context;
    switch (effect)
    {
    case MM_STUDIO_SHUTDOWN_HAS_MOVIE: return probe->movie;
    case MM_STUDIO_SHUTDOWN_QUERY_CLOSE: return probe->query;
    case MM_STUDIO_SHUTDOWN_UNBIND_SCROLLBARS: probe->scrollbars = 0; break;
    case MM_STUDIO_SHUTDOWN_CLOSE_VIEWS:
        if (!probe->movie || probe->scrollbars)
            return -3;
        if (probe->close <= 0)
            return probe->close;
        probe->views = 0;
        break;
    case MM_STUDIO_SHUTDOWN_DROP_MOVIE:
        if (!probe->movie || probe->views)
            return -3;
        probe->movie = 0;
        break;
    case MM_STUDIO_SHUTDOWN_BUSY:
        if (probe->busy == value)
            return -3;
        probe->busy = value;
        break;
    case MM_STUDIO_SHUTDOWN_PURGE:
        if (probe->movie || !probe->busy)
            return -3;
        ++probe->purges;
        return probe->purge;
    }
    return 1;
}

static int studio_shutdown(void)
{
    StudioShutdownProbe probe = {1, 3, 1, 0, 0, 0, 1, 1};
    MMStudioShutdownServices services = {NULL, studio_shutdown_effect};
    services.context = &probe;
    CHECK(!mm_studio_prepare_shutdown(&services) && probe.movie && probe.views == 3 && probe.scrollbars);
    probe.query = 1;
    CHECK(mm_studio_prepare_shutdown(&services) > 0 && probe.movie && probe.views == 3 && probe.scrollbars);
    probe.close = -5;
    CHECK(mm_studio_finish_shutdown(1, &services) == -5 && probe.movie && probe.views == 3 && !probe.purges);
    probe.close = 1;
    probe.purge = -7;
    CHECK(mm_studio_finish_shutdown(1, &services) == -7 && !probe.movie && !probe.views &&
          !probe.scrollbars && !probe.busy && probe.purges == 1);
    CHECK(mm_studio_finish_shutdown(0, &services) > 0 && probe.purges == 1);
    probe.movie = probe.views = probe.scrollbars = 1;
    probe.query = -3;
    CHECK(mm_studio_finish_shutdown(0, &services) > 0 && !probe.movie && !probe.views && probe.purges == 1);
    return 0;
}

enum { PLACE_RESTORE_BUILDING = 10, PLACE_PURGE_BUILDING, PLACE_RESTORE_EDITOR, PLACE_PURGE_EDITOR };

typedef struct StudioPlaceProbe
{
    int steps[12];
    int count, fail_effect, fail_status, fail_budget;
} StudioPlaceProbe;

static int place_effect(void *context, MMStudioPlaceEffect effect)
{
    StudioPlaceProbe *probe = context;
    if (probe->count >= 12)
        return -1;
    probe->steps[probe->count++] = effect;
    return (int)effect == probe->fail_effect ? probe->fail_status : 1;
}

static MMI32 place_cache_count(void *context, MMStudioPlace place)
{
    (void)context;
    return place == MM_STUDIO_PLACE_BUILDING ? 2 : 1;
}

static int place_cache_budget(void *context, MMStudioPlace place, MMI32 index, int restore)
{
    StudioPlaceProbe *probe = context;
    if (probe->count >= 12 || index < 0 || index >= place_cache_count(context, place))
        return -1;
    probe->steps[probe->count++] =
        (place == MM_STUDIO_PLACE_BUILDING ? PLACE_RESTORE_BUILDING : PLACE_RESTORE_EDITOR) + !restore;
    return probe->fail_budget ? -3 : 1;
}

static int studio_place_lifecycle(void)
{
    StudioPlaceProbe probe = {{0}, 0, -1, 0, 0};
    MMStudioPlaceServices services = {NULL, place_effect, place_cache_count, place_cache_budget};
    services.context = &probe;
    CHECK(mm_studio_start_place(MM_STUDIO_PLACE_EDITOR, &services) > 0 && probe.count == 4 &&
          probe.steps[0] == MM_STUDIO_PLACE_CREATE_EDITOR && probe.steps[1] == PLACE_RESTORE_EDITOR &&
          probe.steps[2] == PLACE_PURGE_BUILDING && probe.steps[3] == PLACE_PURGE_BUILDING);
    probe.count = 0;
    probe.fail_effect = MM_STUDIO_PLACE_CREATE_EDITOR;
    CHECK(!mm_studio_start_place(MM_STUDIO_PLACE_EDITOR, &services) && probe.count == 2 &&
          probe.steps[1] == MM_STUDIO_PLACE_REPORT_EDITOR_FAILURE);
    probe.count = 0;
    CHECK(mm_studio_start_place(MM_STUDIO_PLACE_BUILDING, &services) > 0 && probe.count == 7 &&
          probe.steps[0] == MM_STUDIO_PLACE_BEGIN_BUSY && probe.steps[1] == MM_STUDIO_PLACE_PREPARE_BUILDING &&
          probe.steps[2] == MM_STUDIO_PLACE_RUN_BUILDING && probe.steps[3] == PLACE_RESTORE_BUILDING &&
          probe.steps[4] == PLACE_RESTORE_BUILDING && probe.steps[5] == PLACE_PURGE_EDITOR &&
          probe.steps[6] == MM_STUDIO_PLACE_RELEASE_BUILDING);
    probe.count = 0;
    probe.fail_effect = MM_STUDIO_PLACE_PREPARE_BUILDING;
    CHECK(!mm_studio_start_place(MM_STUDIO_PLACE_BUILDING, &services) && probe.count == 4 &&
          probe.steps[2] == MM_STUDIO_PLACE_END_BUSY && probe.steps[3] == MM_STUDIO_PLACE_RELEASE_BUILDING);
    probe.count = 0;
    probe.fail_effect = MM_STUDIO_PLACE_RUN_BUILDING;
    probe.fail_status = -2;
    CHECK(mm_studio_start_place(MM_STUDIO_PLACE_BUILDING, &services) == -2 && probe.count == 5 &&
          probe.steps[3] == MM_STUDIO_PLACE_END_BUSY && probe.steps[4] == MM_STUDIO_PLACE_RELEASE_BUILDING);
    probe.count = 0;
    probe.fail_effect = -1;
    probe.fail_budget = 1;
    CHECK(mm_studio_start_place(MM_STUDIO_PLACE_BUILDING, &services) == -3 && probe.count == 5 &&
          probe.steps[3] == PLACE_RESTORE_BUILDING && probe.steps[4] == MM_STUDIO_PLACE_RELEASE_BUILDING);
    return 0;
}

typedef struct StudioMovieLoadProbe
{
    int count[MM_STUDIO_MOVIE_PROJECT_RESULT + 1];
    int current, candidate, previous, busy, lights, purges, canceled, fail_file, result;
    int fail_effect, fail_status;
} StudioMovieLoadProbe;

static int studio_movie_load_effect(void *context, MMStudioMovieLoadEffect effect, int value)
{
    StudioMovieLoadProbe *probe = context;
    ++probe->count[effect];
    if ((int)effect == probe->fail_effect)
        return probe->fail_status;
    switch (effect)
    {
    case MM_STUDIO_MOVIE_HAS_CURRENT: return probe->current != 0;
    case MM_STUDIO_MOVIE_QUERY_CLOSE: return !probe->canceled;
    case MM_STUDIO_MOVIE_KEEP_LIGHTS: probe->lights = value; break;
    case MM_STUDIO_MOVIE_CREATE:
        if (value && probe->fail_file)
            return 0;
        if (probe->candidate || !probe->lights)
            return -3;
        probe->candidate = value ? 3 : 2;
        break;
    case MM_STUDIO_MOVIE_BUSY:
        probe->busy += value ? 1 : -1;
        if (probe->busy != value)
            return -3;
        break;
    case MM_STUDIO_MOVIE_BIND:
        if (!probe->busy || !probe->candidate)
            return -3;
        probe->previous = probe->current;
        probe->current = probe->candidate;
        probe->candidate = 0;
        break;
    case MM_STUDIO_MOVIE_HAS_SCENES: return probe->current >= 3;
    case MM_STUDIO_MOVIE_ROLL_BACK:
        probe->current = probe->previous;
        probe->previous = 0;
        break;
    case MM_STUDIO_MOVIE_RETIRE_PREVIOUS:
        if (probe->lights)
            return -3;
        probe->previous = 0;
        break;
    case MM_STUDIO_MOVIE_DROP_CANDIDATE: probe->candidate = 0; break;
    case MM_STUDIO_MOVIE_PURGE_FILES:
        if (!probe->busy || probe->previous || probe->current != 2)
            return -3;
        ++probe->purges;
        break;
    case MM_STUDIO_MOVIE_PROJECT_RESULT: probe->result = value; break;
    default: break;
    }
    return 1;
}

static int studio_movie_replacement(void)
{
    StudioMovieLoadProbe probe;
    MMStudioMovieLoadServices services = {NULL, 1, studio_movie_load_effect};
    services.context = &probe;
    memset(&probe, 0, sizeof(probe));
    probe.fail_effect = -1;
    probe.current = 1;
    CHECK(mm_studio_movie_open_command(&services) == MM_STUDIO_MOVIE_LOADED && probe.current == 3);
    CHECK(probe.count[MM_STUDIO_MOVIE_PICK_FILE] == 1 && probe.count[MM_STUDIO_MOVIE_QUERY_CLOSE] == 2 &&
          probe.count[MM_STUDIO_MOVIE_CREATE] == 2 && probe.count[MM_STUDIO_MOVIE_SELECT_SCENE] == 1 &&
          probe.count[MM_STUDIO_MOVIE_DROP_BROWSERS] == 2 && probe.count[MM_STUDIO_MOVIE_SHOW_SCENE_TOOLS] == 1 &&
          probe.purges == 1 && !probe.previous && !probe.candidate && !probe.lights && !probe.busy);

    memset(probe.count, 0, sizeof(probe.count));
    probe.canceled = 1;
    CHECK(mm_studio_movie_new_command(1, &services) == MM_STUDIO_MOVIE_LOAD_CANCELED);
    CHECK(probe.count[MM_STUDIO_MOVIE_FIND_CAST] == 1 && !probe.count[MM_STUDIO_MOVIE_PLAY_CAST] &&
          !probe.count[MM_STUDIO_MOVIE_CREATE] && probe.current == 3);
    CHECK(mm_studio_movie_project_command(&services) == MM_STUDIO_MOVIE_LOAD_CANCELED);
    CHECK(!probe.result && !probe.count[MM_STUDIO_MOVIE_PROJECT_ERROR] &&
          !probe.count[MM_STUDIO_MOVIE_PROJECT_AUTOSAVE]);

    probe.canceled = 0;
    probe.fail_file = 1;
    CHECK(mm_studio_movie_load(1, &services) == MM_STUDIO_MOVIE_LOAD_FAILED && probe.current == 2 &&
          probe.purges == 2 && !probe.candidate && !probe.previous && !probe.lights && !probe.busy);
    probe.fail_file = 0;
    probe.fail_effect = MM_STUDIO_MOVIE_SELECT_SCENE;
    probe.fail_status = -8;
    CHECK(mm_studio_movie_load(1, &services) == -8 && probe.current == 2 &&
          probe.count[MM_STUDIO_MOVIE_ROLL_BACK] == 1 && !probe.candidate && !probe.previous &&
          !probe.lights && !probe.busy);

    memset(probe.count, 0, sizeof(probe.count));
    services.clear_files_before_open = 0;
    probe.fail_effect = MM_STUDIO_MOVIE_NEW_VIEW;
    probe.fail_status = 0;
    CHECK(mm_studio_movie_load(1, &services) == MM_STUDIO_MOVIE_LOAD_FAILED && probe.current == 2 &&
          probe.count[MM_STUDIO_MOVIE_ROLL_BACK] == 1 && !probe.count[MM_STUDIO_MOVIE_RETIRE_PREVIOUS] &&
          !probe.previous && !probe.busy);
    probe.fail_effect = -1;
    CHECK(mm_studio_movie_project_command(&services) == MM_STUDIO_MOVIE_LOADED && probe.result &&
          probe.count[MM_STUDIO_MOVIE_PROJECT_AUTOSAVE] == 1 && probe.count[MM_STUDIO_MOVIE_PROJECT_SAVE_AS] == 1);

    memset(probe.count, 0, sizeof(probe.count));
    probe.candidate = 4;
    probe.current = 0;
    CHECK(mm_studio_movie_adopt(&services) == MM_STUDIO_MOVIE_LOADED && probe.current == 4 &&
          !probe.count[MM_STUDIO_MOVIE_CREATE] && !probe.count[MM_STUDIO_MOVIE_QUERY_CLOSE] &&
          !probe.count[MM_STUDIO_MOVIE_COMMIT_CONTAINER] && !probe.lights && !probe.busy);
    return 0;
}

typedef struct StudioStartupProbe
{
    MMStudioStartupEffect effects[24];
    int values[24];
    int count, busy, handoff, palette, requested_status, blank_status;
    int fail_effect, fail_status;
} StudioStartupProbe;

static int studio_startup_effect(void *context, MMStudioStartupEffect effect, int value)
{
    StudioStartupProbe *probe = context;
    if (probe->count >= 24)
        return -3;
    probe->effects[probe->count] = effect;
    probe->values[probe->count++] = value;
    if ((int)effect == probe->fail_effect)
        return probe->fail_status;
    switch (effect)
    {
    case MM_STUDIO_STARTUP_TAKE_HANDOFF: return probe->handoff;
    case MM_STUDIO_STARTUP_BUSY:
        if (probe->busy == value)
            return -3;
        probe->busy = value;
        break;
    case MM_STUDIO_STARTUP_PALETTE_COUNT: return 3;
    case MM_STUDIO_STARTUP_TRY_PALETTE: return value == probe->palette;
    case MM_STUDIO_STARTUP_RELEASE_SETUP: return probe->busy ? 1 : -3;
    case MM_STUDIO_STARTUP_LOAD_MOVIE:
        if (probe->busy || probe->handoff)
            return -3;
        return value ? probe->requested_status : probe->blank_status;
    case MM_STUDIO_STARTUP_ADOPT_HANDOFF: return probe->handoff && !probe->busy ? 1 : -3;
    case MM_STUDIO_STARTUP_RELEASE_HANDOFF: probe->handoff = 0; break;
    default: break;
    }
    return 1;
}

typedef struct StudioTitleProbe
{
    MMStringValue size_string;
    MMI32 applied_size;
    int create_result, read_result, report_result, publish_result;
    unsigned count;
    char order[8];
} StudioTitleProbe;

static int studio_title_effect(void *context, MMStudioTitleEffect effect, MMStudioTitleRequest *request)
{
    StudioTitleProbe *probe = context;
    probe->order[probe->count++] = "crswp"[effect];
    probe->order[probe->count] = '\0';
    switch (effect)
    {
    case MM_STUDIO_TITLE_CREATE_CONTROL: return probe->create_result;
    case MM_STUDIO_TITLE_READ_SIZE:
        request->size_string = probe->size_string;
        return probe->read_result;
    case MM_STUDIO_TITLE_APPLY_SIZE:
        probe->applied_size = request->size;
        return 1;
    case MM_STUDIO_TITLE_REPORT_BAD_SIZE: return probe->report_result;
    case MM_STUDIO_TITLE_PUBLISH: return probe->publish_result;
    }
    return -1;
}

static int studio_title_display(void)
{
    unsigned char narrow[257] = {2, '1', '0', 0};
    unsigned short wide[257] = {6, ' ', '+', '0', 'x', '1', '4', 0};
    StudioTitleProbe probe = {0};
    MMStudioTitleServices services = {NULL, studio_title_effect};
    services.context = &probe;
    probe.publish_result = probe.report_result = probe.read_result = 1;
    probe.size_string.buffer = narrow;
    probe.size_string.unit = 1;
    CHECK(mm_studio_title_display(0, &services) == 0 && !strcmp(probe.order, "c"));
    probe.count = 0;
    probe.create_result = 1;
    CHECK(mm_studio_title_display(0, &services) == 1 && !strcmp(probe.order, "crsp"));
    CHECK(probe.applied_size == 10);
    probe.count = 0;
    CHECK(mm_studio_title_display(1, &services) == 1 && !strcmp(probe.order, "p"));
    probe.count = 0;
    probe.size_string.buffer = wide;
    probe.size_string.unit = 2;
    CHECK(mm_studio_title_display(0, &services) == 1 && !strcmp(probe.order, "crsp"));
    CHECK(probe.applied_size == 20);
    probe.count = 0;
    wide[2] = '-';
    CHECK(mm_studio_title_display(0, &services) == 1 && !strcmp(probe.order, "crwp"));
    probe.count = 0;
    wide[2] = '?';
    CHECK(mm_studio_title_display(0, &services) == 1 && !strcmp(probe.order, "crwp"));
    probe.count = 0;
    probe.read_result = 0;
    CHECK(mm_studio_title_display(0, &services) == 1 && !strcmp(probe.order, "crwp"));
    probe.count = 0;
    probe.read_result = -2;
    CHECK(mm_studio_title_display(0, &services) == -2 && !strcmp(probe.order, "cr"));
    probe.count = 0;
    probe.publish_result = -1;
    CHECK(mm_studio_title_display(1, &services) == -1 && !strcmp(probe.order, "p"));
    return 0;
}

typedef struct StudioTextControlProbe
{
    MMStringValue rendered;
    MMStudioTextControlPlacement placement;
    int measured, drawn, fail_measure, draw_result;
} StudioTextControlProbe;

static int studio_text_control_measure(void *context, const MMStringValue *text, MMI32 *width)
{
    StudioTextControlProbe *probe = context;
    MMI32 index, count = mm_string_value_count(text);
    ++probe->measured;
    if (probe->measured == probe->fail_measure)
        return -2;
    *width = 0;
    for (index = 1; index <= count; ++index)
    {
        unsigned ch = text->unit == 1 ? ((const unsigned char *)text->buffer)[index] :
                                       ((const unsigned short *)text->buffer)[index];
        *width += ch == '.' ? 2 : 5;
    }
    return 1;
}

static int studio_text_control_render(void *context, const MMStringValue *text,
                                      const MMStudioTextControlPlacement *placement)
{
    StudioTextControlProbe *probe = context;
    probe->placement = *placement;
    mm_string_value_copy(&probe->rendered, text->buffer);
    ++probe->drawn;
    return probe->draw_result;
}

static int studio_text_control_layout(void)
{
    unsigned char narrow[257], narrow_scratch[257], narrow_result[257], max_text[255];
    unsigned short wide[257], wide_scratch[257], wide_result[257];
    static const unsigned short wide_label[] = {0x00e9, 'T', 'B'};
    static const unsigned short wide_shortened[] = {0x00e9, 'T', '.', '.'};
    MMStringValue text = {NULL, 1, NULL, NULL}, scratch = {NULL, 1, NULL, NULL};
    StudioTextControlProbe probe = {0};
    MMStudioTextControlServices services = {NULL, studio_text_control_measure, studio_text_control_render};
    services.context = &probe;
    probe.rendered.buffer = narrow_result;
    probe.rendered.unit = 1;
    probe.draw_result = 1;
    text.buffer = narrow;
    scratch.buffer = narrow_scratch;

    mm_string_value_set(&text, "ABCDE", 5);
    CHECK(mm_studio_text_control_draw(&text, &scratch, 31, 19, MM_FONT_ALIGN_CENTER, MM_FONT_ALIGN_MIDDLE, &services) == 1);
    CHECK(probe.measured == 1 && probe.drawn == 1 && mm_string_value_equal_values(&text, &probe.rendered));
    CHECK(probe.placement.x == 15 && probe.placement.y == 9);
    CHECK(probe.placement.horizontal == MM_FONT_ALIGN_CENTER && probe.placement.vertical == MM_FONT_ALIGN_MIDDLE);

    CHECK(mm_studio_text_control_draw(&text, &scratch, 25, 19, MM_FONT_ALIGN_CENTER, MM_FONT_ALIGN_MIDDLE, &services) == 1);
    CHECK(probe.measured == 3 && probe.drawn == 2 && mm_string_value_equal(&probe.rendered, "ABCD..", 6));
    CHECK(probe.placement.x == 0 && probe.placement.y == 9);
    CHECK(probe.placement.horizontal == MM_FONT_ALIGN_LEFT && probe.placement.vertical == MM_FONT_ALIGN_MIDDLE);
    CHECK(mm_studio_text_control_draw(&text, &scratch, 4, 10, MM_FONT_ALIGN_LEFT, MM_FONT_ALIGN_TOP, &services) == 0);
    CHECK(probe.measured == 9 && probe.drawn == 2 && mm_string_value_equal(&text, "ABCDE", 5));

    probe.fail_measure = 11;
    CHECK(mm_studio_text_control_draw(&text, &scratch, 25, 10, MM_FONT_ALIGN_LEFT, MM_FONT_ALIGN_TOP, &services) == -2);
    CHECK(probe.drawn == 2 && mm_string_value_equal(&text, "ABCDE", 5));
    probe.draw_result = -1;
    CHECK(mm_studio_text_control_draw(&text, &scratch, 30, 11, MM_FONT_ALIGN_RIGHT, MM_FONT_ALIGN_BOTTOM, &services) == -1);
    CHECK(probe.placement.x == 0 && probe.placement.y == 0 && probe.placement.horizontal == MM_FONT_ALIGN_RIGHT);
    probe.draw_result = 1;

    memset(max_text, 'A', sizeof(max_text));
    mm_string_value_set(&text, max_text, sizeof(max_text));
    CHECK(mm_studio_text_control_draw(&text, &scratch, 1273, 10, MM_FONT_ALIGN_LEFT, MM_FONT_ALIGN_TOP, &services) == 1);
    CHECK(mm_string_value_count(&probe.rendered) == 255 && narrow_result[254] == 'A' && narrow_result[255] == '.');
    CHECK(mm_string_value_equal(&text, max_text, sizeof(max_text)));

    text.buffer = wide;
    scratch.buffer = wide_scratch;
    probe.rendered.buffer = wide_result;
    text.unit = scratch.unit = probe.rendered.unit = 2;
    mm_string_value_set(&text, wide_label, 3);
    CHECK(mm_studio_text_control_draw(&text, &scratch, 15, 10, MM_FONT_ALIGN_LEFT, MM_FONT_ALIGN_BASELINE, &services) == 1);
    CHECK(probe.placement.vertical == MM_FONT_ALIGN_BASELINE && mm_string_value_equal(&probe.rendered, wide_shortened, 4));
    CHECK(mm_string_value_equal(&text, wide_label, 3));
    mm_string_value_clear(&text);
    CHECK(mm_studio_text_control_draw(&text, &scratch, 1, 10, MM_FONT_ALIGN_LEFT, MM_FONT_ALIGN_TOP, &services) == 1);
    CHECK(mm_string_value_count(&probe.rendered) == 0);
    return 0;
}

typedef struct StudioTextCreateProbe
{
    MMStudioTextControlCreateRequest allocated, styled;
    int results[MM_STUDIO_TEXT_CONTROL_DISCARD + 1];
    MMI32 named_font;
    char order[12];
    unsigned count;
} StudioTextCreateProbe;

static int studio_text_create_effect(void *context, MMStudioTextControlCreateEffect effect,
                                     MMStudioTextControlCreateRequest *request)
{
    StudioTextCreateProbe *probe = context;
    probe->order[probe->count++] = "piadnsx"[effect];
    probe->order[probe->count] = '\0';
    switch (effect)
    {
    case MM_STUDIO_TEXT_CONTROL_ASSIGN_ID: request->control = 93; break;
    case MM_STUDIO_TEXT_CONTROL_ALLOCATE: probe->allocated = *request; break;
    case MM_STUDIO_TEXT_CONTROL_DEFAULT_FONT: request->font = 14; request->font_size = 11; break;
    case MM_STUDIO_TEXT_CONTROL_NAMED_FONT: request->font = probe->named_font; break;
    case MM_STUDIO_TEXT_CONTROL_APPLY_STYLE: probe->styled = *request; break;
    default: break;
    }
    return probe->results[effect];
}

static int studio_text_control_creation(void)
{
    StudioTextCreateProbe probe = {0};
    MMStudioTextControlCreateServices services = {NULL, studio_text_create_effect};
    const MMPixelRect *bounds = &probe.allocated.relative;
    unsigned i;
    services.context = &probe;
    for (i = 0; i < sizeof(probe.results) / sizeof(probe.results[0]); ++i)
        probe.results[i] = 1;

    CHECK(mm_studio_text_control_create(62, MM_STUDIO_TEXT_AUTO_CONTROL_ID, MM_STUDIO_TEXT_NO_FONT_RESOURCE,
                                       MM_FONT_ALIGN_TOP, &services) == 1);
    CHECK(!strcmp(probe.order, "piads") && probe.allocated.parent == 62 && probe.allocated.control == 93);
    CHECK(bounds->left == 0 && bounds->top == 0 && bounds->right == MM_GRAPHICS_RELATIVE_ONE &&
          bounds->bottom == MM_GRAPHICS_RELATIVE_ONE);
    bounds = &probe.allocated.absolute;
    CHECK(!bounds->left && !bounds->top && !bounds->right && !bounds->bottom);
    CHECK(probe.styled.font == 14 && probe.styled.font_size == 11 &&
          probe.styled.horizontal == MM_FONT_ALIGN_CENTER && probe.styled.vertical == MM_FONT_ALIGN_TOP);

    probe.count = 0;
    probe.named_font = 7;
    CHECK(mm_studio_text_control_create(62, 19, 2, MM_FONT_ALIGN_MIDDLE, &services) == 1);
    CHECK(!strcmp(probe.order, "padns") && probe.allocated.control == 19 && probe.styled.font_resource == 2);
    CHECK(probe.styled.font == 7 && probe.styled.font_size == 11 && probe.styled.vertical == MM_FONT_ALIGN_MIDDLE);

    probe.count = 0;
    probe.named_font = MM_STUDIO_TEXT_NO_FONT;
    CHECK(mm_studio_text_control_create(62, 19, 2, MM_FONT_ALIGN_MIDDLE, &services) == 1);
    CHECK(!strcmp(probe.order, "padns") && probe.styled.font == 14);
    probe.count = 0;
    probe.results[MM_STUDIO_TEXT_CONTROL_NAMED_FONT] = 0;
    CHECK(mm_studio_text_control_create(62, 19, 2, MM_FONT_ALIGN_MIDDLE, &services) == 1);
    CHECK(!strcmp(probe.order, "padns") && probe.styled.font == 14);

    probe.count = 0;
    probe.results[MM_STUDIO_TEXT_CONTROL_NAMED_FONT] = -2;
    probe.results[MM_STUDIO_TEXT_CONTROL_DISCARD] = -1;
    CHECK(mm_studio_text_control_create(62, 19, 2, MM_FONT_ALIGN_MIDDLE, &services) == -2);
    CHECK(!strcmp(probe.order, "padnx"));
    probe.count = 0;
    probe.results[MM_STUDIO_TEXT_CONTROL_DEFAULT_FONT] = 0;
    CHECK(mm_studio_text_control_create(62, 19, 2, MM_FONT_ALIGN_MIDDLE, &services) == -1);
    CHECK(!strcmp(probe.order, "padx"));
    probe.count = 0;
    probe.results[MM_STUDIO_TEXT_CONTROL_ALLOCATE] = 0;
    CHECK(mm_studio_text_control_create(62, 19, 2, MM_FONT_ALIGN_MIDDLE, &services) == 0);
    CHECK(!strcmp(probe.order, "pa"));
    probe.count = 0;
    probe.results[MM_STUDIO_TEXT_CONTROL_FIND_PARENT] = 0;
    CHECK(mm_studio_text_control_create(62, MM_STUDIO_TEXT_AUTO_CONTROL_ID, 2, MM_FONT_ALIGN_MIDDLE, &services) == 0);
    CHECK(!strcmp(probe.order, "p"));
    return 0;
}

typedef struct StudioTextFontProbe
{
    int find, report, map;
    char order[5];
    unsigned count;
} StudioTextFontProbe;

static int studio_text_font_effect(void *context, MMStudioTextFontEffect effect, MMI32 *font)
{
    StudioTextFontProbe *probe = context;
    probe->order[probe->count++] = "frm"[effect];
    probe->order[probe->count] = '\0';
    if (effect == MM_STUDIO_TEXT_FONT_FIND)
    {
        if (probe->find > 0)
            *font = 7;
        return probe->find;
    }
    if (effect == MM_STUDIO_TEXT_FONT_REPORT_MISSING)
        return probe->report;
    if (probe->map > 0)
        *font = 42;
    return probe->map;
}

static int studio_text_font_resolution(void)
{
    StudioTextFontProbe probe = {0};
    MMStudioTextFontServices services = {NULL, studio_text_font_effect};
    MMI32 font;
    services.context = &probe;
    probe.find = probe.report = probe.map = 1;
    CHECK(mm_studio_text_resolve_font(1, &font, &services) == 1 && font == 7 && !strcmp(probe.order, "f"));
    probe.count = probe.find = 0;
    CHECK(mm_studio_text_resolve_font(1, &font, &services) == 0 && font == 42 && !strcmp(probe.order, "frm"));
    probe.count = 0;
    CHECK(mm_studio_text_resolve_font(0, &font, &services) == 0 && font == 42 && !strcmp(probe.order, "fm"));
    probe.count = probe.map = 0;
    CHECK(mm_studio_text_resolve_font(0, &font, &services) == 0 && font == MM_STUDIO_TEXT_NO_FONT);
    probe.count = 0;
    probe.report = -1;
    CHECK(mm_studio_text_resolve_font(1, &font, &services) == -1 && !strcmp(probe.order, "fr"));
    return 0;
}

static int studio_movie_startup(void)
{
    StudioStartupProbe probe;
    MMStudioStartupServices services = {NULL, studio_startup_effect};
    memset(&probe, 0, sizeof(probe));
    services.context = &probe;
    probe.palette = 1;
    probe.requested_status = probe.blank_status = 1;
    probe.fail_effect = -1;

    CHECK(mm_studio_movie_startup(0, 1, &services) == 1 && probe.count == 16);
    CHECK(probe.effects[0] == MM_STUDIO_STARTUP_CREATE_CLIENT &&
          probe.effects[1] == MM_STUDIO_STARTUP_TAKE_HANDOFF &&
          probe.effects[6] == MM_STUDIO_STARTUP_TRY_PALETTE && probe.values[6] == 0 &&
          probe.effects[7] == MM_STUDIO_STARTUP_TRY_PALETTE && probe.values[7] == 1);
    CHECK(probe.effects[9] == MM_STUDIO_STARTUP_RUN_SCRIPT && probe.values[9] == 0 &&
          probe.effects[12] == MM_STUDIO_STARTUP_RELEASE_SETUP && probe.values[12] == 1 &&
          probe.effects[13] == MM_STUDIO_STARTUP_BUSY && probe.values[13] == 0 &&
          probe.effects[14] == MM_STUDIO_STARTUP_LOAD_MOVIE && probe.values[14] == 0);

    probe.count = 0;
    CHECK(mm_studio_movie_startup(1, 0, &services) == 1 && probe.count == 16 &&
          probe.values[9] == 1 && probe.values[14] == 1);
    probe.count = 0;
    probe.requested_status = 0;
    CHECK(mm_studio_movie_startup(1, 1, &services) == 0 && probe.count == 16 &&
          probe.effects[15] == MM_STUDIO_STARTUP_RELEASE_HANDOFF);
    probe.count = 0;
    CHECK(mm_studio_movie_startup(1, 0, &services) == 1 && probe.count == 17 &&
          probe.effects[14] == MM_STUDIO_STARTUP_LOAD_MOVIE && probe.values[14] == 1 &&
          probe.effects[15] == MM_STUDIO_STARTUP_LOAD_MOVIE && probe.values[15] == 0);
    probe.count = 0;
    probe.requested_status = -7;
    CHECK(mm_studio_movie_startup(1, 0, &services) == -7 && probe.count == 16);

    probe.count = 0;
    probe.handoff = 1;
    CHECK(mm_studio_movie_startup(1, 1, &services) == 1 && probe.count == 17 && !probe.handoff &&
          probe.effects[14] == MM_STUDIO_STARTUP_ADOPT_HANDOFF &&
          probe.effects[15] == MM_STUDIO_STARTUP_RESET_TITLE &&
          probe.effects[16] == MM_STUDIO_STARTUP_RELEASE_HANDOFF);
    probe.count = 0;
    probe.handoff = 1;
    probe.fail_effect = MM_STUDIO_STARTUP_ADOPT_HANDOFF;
    CHECK(mm_studio_movie_startup(1, 0, &services) == 0 && probe.count == 16 && !probe.handoff &&
          probe.effects[15] == MM_STUDIO_STARTUP_RELEASE_HANDOFF);

    probe.count = 0;
    probe.handoff = 1;
    probe.palette = -1;
    probe.fail_effect = MM_STUDIO_STARTUP_FETCH_SCRIPT;
    probe.fail_status = -5;
    CHECK(mm_studio_movie_startup(0, 0, &services) == -5 && probe.count == 13 &&
          probe.effects[8] == MM_STUDIO_STARTUP_TRY_PALETTE && probe.values[8] == 2 &&
          probe.effects[10] == MM_STUDIO_STARTUP_RELEASE_SETUP && probe.values[10] == 0 &&
          probe.effects[11] == MM_STUDIO_STARTUP_BUSY && probe.values[11] == 0 &&
          probe.effects[12] == MM_STUDIO_STARTUP_RELEASE_HANDOFF && !probe.handoff);
    return 0;
}

static int studio_theater(void)
{
    TheaterProbe probe = {0};
    MMStudioTheaterServices services = {NULL, 1, theater_effect, theater_scene_runtime};
    const MMStudioTheaterEffect replace[] = {
        MM_STUDIO_THEATER_NEW_CLIENT, MM_STUDIO_THEATER_READ_PORTFOLIO, MM_STUDIO_THEATER_BUSY,
        MM_STUDIO_THEATER_HAS_MOVIE, MM_STUDIO_THEATER_CLOSE_VIEW, MM_STUDIO_THEATER_RELEASE_MOVIE,
        MM_STUDIO_THEATER_BUSY, MM_STUDIO_THEATER_PURGE_FILES, MM_STUDIO_THEATER_BUSY,
        MM_STUDIO_THEATER_OPEN_MOVIE, MM_STUDIO_THEATER_RELEASE_CLIENT, MM_STUDIO_THEATER_NEW_VIEW,
        MM_STUDIO_THEATER_HAS_SCENES, MM_STUDIO_THEATER_SWITCH_SCENE, MM_STUDIO_THEATER_PUBLISH_MOVIE,
        MM_STUDIO_THEATER_BUSY, MM_STUDIO_THEATER_LOAD_COMPLETED
    };
    const MMStudioTheaterEffect rewind[] = {
        MM_STUDIO_THEATER_HAS_MOVIE, MM_STUDIO_THEATER_HAS_SCENES, MM_STUDIO_THEATER_STOP_SOUNDS,
        MM_STUDIO_THEATER_SWITCH_SCENE
    };
    services.context = &probe;
    CHECK(mm_studio_theater_open(42, 0, &services) && probe.parent == 42 && probe.opened && probe.size == 2);
    probe.size = 0;
    CHECK(!mm_studio_theater_open(45, 1, &services) && probe.parent == 42 && probe.size == 1 &&
          probe.effects[0] == MM_STUDIO_THEATER_DUPLICATE);

    probe.size = 0;
    probe.current = probe.has_scenes = 1;
    CHECK(mm_studio_theater_load(&services) && probe.current && probe.loaded && probe.purges == 1 &&
          !probe.busy && !probe.client && !probe.pending && probe.pending_switch == 1);
    CHECK(probe.size == sizeof(replace) / sizeof(replace[0]) && !memcmp(probe.effects, replace, sizeof(replace)));

    probe.size = 0;
    probe.failure = MM_STUDIO_THEATER_CLOSE_VIEW + 1;
    CHECK(!mm_studio_theater_load(&services) && probe.current && !probe.loaded && probe.purges == 1 &&
          !probe.busy && !probe.client && !probe.pending && probe.size == 9);
    probe.size = 0;
    probe.failure = MM_STUDIO_THEATER_SWITCH_SCENE + 1;
    probe.failure_status = -4;
    CHECK(mm_studio_theater_load(&services) == -4 && !probe.current && !probe.loaded && probe.purges == 2 &&
          !probe.busy && !probe.client && !probe.pending && probe.discarded_view == 1);

    probe.size = 0;
    probe.current = 1;
    services.purge_cached_files = 0;
    CHECK(mm_studio_theater_load(&services) == -4 && probe.current && !probe.loaded && probe.purges == 2 &&
          !probe.busy && !probe.pending && probe.discarded_view == 2);
    probe.size = 0;
    probe.failure = MM_STUDIO_THEATER_READ_PORTFOLIO + 1;
    probe.failure_status = 0;
    CHECK(!mm_studio_theater_load(&services) && probe.current && !probe.loaded && !probe.busy && probe.size == 5);

    probe.failure = 0;
    probe.size = 0;
    probe.has_scenes = 0;
    CHECK(mm_studio_theater_load(&services) && probe.loaded && probe.current && !probe.busy && probe.purges == 2);
    CHECK(probe.size == 13 && probe.effects[5] == MM_STUDIO_THEATER_NEW_VIEW &&
          probe.effects[6] == MM_STUDIO_THEATER_HAS_SCENES && probe.effects[8] == MM_STUDIO_THEATER_CLOSE_VIEW);
    probe.has_scenes = 1;
    probe.size = 0;
    CHECK(mm_studio_theater_control(MM_STUDIO_THEATER_PLAY, &services) && probe.playing && probe.size == 4);
    CHECK(probe.effects[1] == MM_STUDIO_THEATER_SHOW_VIEW && probe.effects[3] == MM_STUDIO_THEATER_TOGGLE_PLAY);
    probe.size = 0;
    CHECK(mm_studio_theater_control(MM_STUDIO_THEATER_PLAY, &services) && probe.playing && probe.size == 3);
    probe.size = 0;
    CHECK(mm_studio_theater_control(MM_STUDIO_THEATER_STOP, &services) && !probe.playing && probe.size == 3);
    probe.size = 0;
    CHECK(mm_studio_theater_control(MM_STUDIO_THEATER_STOP, &services) && !probe.playing && probe.size == 2);
    probe.size = 0;
    probe.seek.status = 1;
    probe.seek.scene.data.firstFrame = 17;
    probe.seek.scene.data.currentFrame = 22;
    probe.seek.scene.data.lastFrame = 25;
    CHECK(mm_studio_theater_control(MM_STUDIO_THEATER_REWIND, &services) && probe.seek.calls == 1 &&
          probe.seek.scene.data.currentFrame == 17 && probe.seek.scene.runtime.publication.phase == MM_MOVIE_FRAME_COMMITTED &&
          probe.size == sizeof(rewind) / sizeof(rewind[0]) && !memcmp(probe.effects, rewind, sizeof(rewind)));
    probe.size = 0;
    probe.seek.scene.data.currentFrame = 22;
    probe.seek.status = -5;
    CHECK(mm_studio_theater_control(MM_STUDIO_THEATER_REWIND, &services) == -5 && probe.seek.calls == 2 &&
          probe.seek.scene.data.currentFrame == 22);
    probe.size = 0;
    probe.seek.status = 0;
    CHECK(!mm_studio_theater_control(MM_STUDIO_THEATER_REWIND, &services) && probe.seek.calls == 3 &&
          probe.seek.scene.data.currentFrame == 17 && probe.seek.scene.runtime.publication.phase == MM_MOVIE_FRAME_PARTIAL);
    probe.size = 0;
    probe.has_scenes = 0;
    CHECK(!mm_studio_theater_control(MM_STUDIO_THEATER_REWIND, &services) && probe.size == 2);
    probe.size = 0;
    services.purge_cached_files = 1;
    CHECK(mm_studio_theater_dispose(&services) && !probe.current && !probe.busy && probe.purges == 3 && probe.size == 4);
    return 0;
}

typedef struct ThumbnailIterator
{
    const char *const *entries;
    unsigned count, position;
    int directories;
} ThumbnailIterator;

typedef struct ThumbnailDiscoveryFixture
{
    ThumbnailIterator siblings, archives;
    unsigned visits;
    int unavailable_directory, opened, sibling_scans, live_iterators;
    MMI32 visited_sources[6];
    char visited_names[6][64];
} ThumbnailDiscoveryFixture;

#define THUMBNAIL_FILE_TYPE 0x00335448L

static unsigned thumbnail_upper(void *context, unsigned ch)
{
    (void)context;
    return ch >= 'a' && ch <= 'z' ? ch - 'a' + 'A' : ch;
}

static int thumbnail_separator(void *context, unsigned ch)
{
    (void)context;
    return ch == '/';
}

static unsigned thumbnail_slash(void *context)
{
    (void)context;
    return '/';
}

static MMI32 thumbnail_full_path(void *context, const void *input, void *output, MMI32 capacity)
{
    const char *path = input, *end = path + strlen(path) - 3;
    MMI32 count;
    (void)context;
    CHECK(strcmp(end, "/..") == 0);
    while (end > path && end[-1] != '/')
        --end;
    count = (MMI32)(end - path);
    CHECK(count > 0 && count < capacity);
    memcpy(output, path, count);
    ((char *)output)[count] = 0;
    return count;
}

static int thumbnail_equal(void *context, const void *a, const void *b)
{
    (void)context;
    return !strcmp(a, b);
}

static int thumbnail_directory_info(void *context, const void *name, MMFilenameInfo *info)
{
    (void)context;
    CHECK(!strncmp(name, "/Root/", 6));
    info->directory = 1;
    info->hidden = info->system = 0;
    return MM_FILENAME_FOUND;
}

static int next_thumbnail_entry(void *context, void *iterator, void *output, MMI32 capacity, MMFilenameEnumInfo *info)
{
    ThumbnailIterator *cursor = iterator;
    const char *name;
    size_t length;
    (void)context;
    if (cursor->position == cursor->count)
        return MM_FILENAME_CASE_END;
    name = cursor->entries[cursor->position++];
    length = strlen(name);
    CHECK(length < (size_t)capacity);
    memcpy(output, name, length + 1);
    info->directory = cursor->directories;
    info->hidden = info->system = info->link = 0;
    return MM_FILENAME_CASE_ENTRY;
}

static int first_thumbnail_entry(void *context, const void *pattern, void **iterator, void *output, MMI32 capacity,
                                 MMFilenameEnumInfo *info)
{
    static const char *const siblings[] = {"Product", "Unregistered", "Disabled", "Legacy"};
    static const char *const product[] = {"notes.txt", "base.3th"};
    static const char *const legacy[] = {"legacy.3th"};
    static const char *const managed[] = {"managed.3th"};
    ThumbnailDiscoveryFixture *fixture = context;
    ThumbnailIterator *cursor;
    if (!strcmp(pattern, "/Root/*"))
    {
        cursor = &fixture->siblings;
        cursor->entries = siblings;
        cursor->count = sizeof(siblings) / sizeof(siblings[0]);
        cursor->directories = 1;
        ++fixture->sibling_scans;
    }
    else
    {
        cursor = &fixture->archives;
        cursor->directories = 0;
        if (!strcmp(pattern, "/Root/Product/*"))
        {
            cursor->entries = product;
            cursor->count = sizeof(product) / sizeof(product[0]);
        }
        else if (!strcmp(pattern, "/Root/Legacy/*"))
        {
            cursor->entries = legacy;
            cursor->count = sizeof(legacy) / sizeof(legacy[0]);
        }
        else
        {
            CHECK(!strcmp(pattern, "/Managed/*"));
            cursor->entries = managed;
            cursor->count = sizeof(managed) / sizeof(managed[0]);
        }
    }
    cursor->position = 0;
    ++fixture->live_iterators;
    *iterator = cursor;
    return next_thumbnail_entry(context, cursor, output, capacity, info);
}

static void close_thumbnail_iterator(void *context, void *iterator)
{
    ThumbnailDiscoveryFixture *fixture = context;
    if ((iterator != &fixture->siblings && iterator != &fixture->archives) || fixture->live_iterators <= 0)
        abort();
    --fixture->live_iterators;
}

static void set_thumbnail_path(const MMFilenameValue *name, const char *path, MMI32 type)
{
    mm_filename_owned_set_path(name, path, (MMI32)strlen(path), NULL);
    name->state->type = type;
}

static int thumbnail_source_for_name(void *context, const void *name, MMU32 count, MMI32 *sid)
{
    (void)context;
    if (count == 7 && !memcmp(name, "Product", count))
        *sid = 2;
    else if (count == 8 && !memcmp(name, "Disabled", count))
        *sid = 7;
    else if (count == 6 && !memcmp(name, "Legacy", count))
        *sid = 8;
    else
    {
        CHECK(count == 12 && !memcmp(name, "Unregistered", count));
        return 0;
    }
    return 1;
}

static int thumbnail_source_at(void *context, MMU32 index, MMI32 *sid)
{
    const MMI32 sources[] = {7, 8, 13, 11, 12};
    (void)context;
    if (index >= sizeof(sources) / sizeof(sources[0]))
        return 0;
    *sid = sources[index];
    return 1;
}

static int thumbnail_access(void *context, MMI32 sid, const MMFilenameValue *directory)
{
    ThumbnailDiscoveryFixture *fixture = context;
    char full[256];
    if (sid == 7)
        return MM_SOURCE_DISABLED;
    if (sid == 8)
        return MM_SOURCE_LEGACY;
    if (sid == 13)
        return MM_SOURCE_MISSING;
    CHECK((sid == 11 || sid == 12) && directory);
    if (sid == 11 && fixture->unavailable_directory)
    {
        memset(full, 'a', sizeof(full));
        full[0] = full[254] = '/';
        full[255] = 0;
        set_thumbnail_path(directory, full, MM_FILENAME_DIRECTORY);
    }
    else
        set_thumbnail_path(directory, "/Managed/", MM_FILENAME_DIRECTORY);
    return MM_SOURCE_AVAILABLE;
}

static int thumbnail_has_archives(void *context, MMI32 sid)
{
    (void)context;
    return sid == 12;
}

static int thumbnail_archive_at(void *context, MMI32 sid, MMU32 index, const MMFilenameValue *name)
{
    static const char *const paths[] = {"/Pack/second.3th", "/Pack/first.3th", "/Pack/notes.txt"};
    (void)context;
    CHECK(sid == 12);
    if (index >= sizeof(paths) / sizeof(paths[0]))
        return 0;
    set_thumbnail_path(name, paths[index], index == 2 ? 0x00545854L : THUMBNAIL_FILE_TYPE);
    return 1;
}

static int remember_thumbnail_file(void *context, MMFilenameValue *name, MMI32 sid)
{
    ThumbnailDiscoveryFixture *fixture = context;
    const size_t length = mm_string_value_count(&name->path);
    CHECK(fixture->visits < sizeof(fixture->visited_sources) / sizeof(fixture->visited_sources[0]));
    CHECK(length < sizeof(fixture->visited_names[0]));
    fixture->visited_sources[fixture->visits] = sid;
    memcpy(fixture->visited_names[fixture->visits++], (const char *)name->path.buffer + 1, length + 1);
    return 1;
}

static int unavailable_thumbnail_file(void *context, MMFilenameValue *name, MMI32 budget, MMResourceCache **cache)
{
    ThumbnailDiscoveryFixture *fixture = context;
    (void)budget;
    CHECK(name->state->type == THUMBNAIL_FILE_TYPE);
    ++fixture->opened;
    *cache = NULL;
    return 0;
}

static int unexpected_actor_graphic(void *context, MMU32 number, MMU32 graphic)
{
    (void)context;
    (void)number;
    (void)graphic;
    abort();
}

static int studio_browser_thumbnail_discovery(void)
{
    ThumbnailDiscoveryFixture fixture = {0};
    const MMI32 sources[] = {2, 8, 11, 12, 12, 12};
    const char *const paths[] = {"/Root/Product/base.3th", "/Root/Legacy/legacy.3th", "/Managed/managed.3th",
                                 "/Pack/second.3th", "/Pack/first.3th", "/Pack/notes.txt"};
    MMFilenameEnumHost filesystem = {0};
    MMBrowserThumbnailFiles files = {NULL, NULL, THUMBNAIL_FILE_TYPE, thumbnail_source_for_name,
                                     thumbnail_source_at, thumbnail_access, thumbnail_has_archives,
                                     thumbnail_archive_at, unavailable_thumbnail_file};
    MMBrowserThumbnailScan scan;
    MMFilenameOwned8 storage;
    const MMFilenameValue product = mm_filename_owned8_view(&storage, NULL);
    MMBrowserThumbnailList list = {0};
    unsigned i;

    files.context = &fixture;
    files.filesystem = &filesystem;
    filesystem.context = &fixture;
    filesystem.path.value.upper = thumbnail_upper;
    filesystem.path.value.separator = thumbnail_separator;
    filesystem.path.separator = thumbnail_slash;
    filesystem.path.full_path = thumbnail_full_path;
    filesystem.path.equal = thumbnail_equal;
    filesystem.path.info = thumbnail_directory_info;
    filesystem.first = first_thumbnail_entry;
    filesystem.next = next_thumbnail_entry;
    filesystem.close = close_thumbnail_iterator;
    set_thumbnail_path(&product, "/Root/Product/", MM_FILENAME_DIRECTORY);

    CHECK(mm_browser_thumbnail_begin(&scan, &files, &product));
    CHECK(mm_browser_thumbnail_discover(&scan, 1, remember_thumbnail_file, &fixture));
    mm_browser_thumbnail_close(&scan);
    CHECK(!fixture.live_iterators && fixture.visits == 6 &&
          !memcmp(fixture.visited_sources, sources, sizeof(sources)));
    for (i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i)
        CHECK(!strcmp(fixture.visited_names[i], paths[i]));

    fixture.visits = 0;
    fixture.unavailable_directory = 1;
    CHECK(mm_browser_thumbnail_begin(&scan, &files, &product));
    CHECK(mm_browser_thumbnail_discover(&scan, 1, remember_thumbnail_file, &fixture));
    mm_browser_thumbnail_close(&scan);
    CHECK(!fixture.live_iterators && fixture.visits == 2 &&
          !memcmp(fixture.visited_sources, sources, 2 * sizeof(sources[0])));

    fixture.unavailable_directory = 0;
    CHECK(mm_browser_thumbnail_begin(&scan, &files, &product));
    CHECK(mm_browser_thumbnail_populate(&scan, &list) && fixture.opened == 5);
    mm_browser_thumbnail_close(&scan);
    CHECK(!fixture.live_iterators);

    fixture.opened = 0;
    fixture.sibling_scans = 0;
    list.add_actor_graphic = unexpected_actor_graphic;
    CHECK(mm_browser_thumbnail_begin(&scan, &files, &product));
    CHECK(!mm_browser_thumbnail_populate(&scan, &list) && fixture.opened == 1 && !fixture.sibling_scans);
    mm_browser_thumbnail_close(&scan);
    CHECK(!fixture.live_iterators);
    return 0;
}

static int studio_browser_thumbnail_order(void)
{
    MMBrowserThumbnailRow entries[] = {
        {{6, NULL, 0, 3}, 10, 8, 0},
        {{6, NULL, 0, 0x80000020UL}, 11, 3, 1},
        {{6, NULL, 0, 3}, 12, 9, 2},
        {{8, NULL, 0, 3}, 13, 7, 3},
        {{8, NULL, 0, 1}, 14, 8, 4},
        {{6, NULL, 0, 1}, 15, 5, 5},
        {{6, NULL, 0, 3}, 16, 7, 6},
        {{6, NULL, 0, 3}, 17, 2, 7}
    };
    MMBrowserThumbnailRow children[] = {
        {{8, NULL, 0, 70}, 21, 3, 0},
        {{6, NULL, 0, 20}, 22, 1, 1},
        {{6, NULL, 0, 30}, 23, 3, 2},
        {{8, NULL, 0, 40}, 24, 0x80000004UL, 3}
    };
    const MMU32 order[] = {11, 10, 14, 13, 15, 16};
    const char expected[] = "BAEDFG";
    char names[] = "ABCDEFGH";
    unsigned char text[16], offsets[32];
    MMStringTable labels = {0};
    MMCollectionStorage storage = {0};
    MMArray rows = {NULL, sizeof(entries[0]), 0, -1, 0, 0};
    MMU32 index, length;
    const void *label;
    MMI32 value, source;
    int conflict = 0;

    rows.storage = &storage;
    rows.count = sizeof(entries) / sizeof(entries[0]);
    storage.buffers[0].data = (unsigned char *)entries;
    storage.buffers[0].capacity = sizeof(entries);
    labels.strings = text;
    labels.entries = offsets;
    labels.string_capacity = sizeof(text);
    labels.entry_capacity = sizeof(offsets);
    labels.stride = 4;
    labels.unit_bytes = 1;
    labels.free_count = -1;
    for (index = 0; index < rows.count; ++index)
        CHECK(mm_strings_add(&labels, &names[index], 1, NULL, NULL));

    CHECK(mm_browser_thumbnail_sort(&rows, &labels, MM_BROWSER_THUMBNAIL_BY_INDEX, 6, &conflict));
    CHECK(rows.count == 8 && labels.count == 8 && entries[1].graphic == 11);
    CHECK(mm_browser_thumbnail_sort(&rows, &labels, MM_BROWSER_THUMBNAIL_BY_CHUNK, 6, &conflict));
    CHECK(!conflict && rows.count == 6 && labels.count == 6);
    for (index = 0; index < rows.count; ++index)
    {
        CHECK(entries[index].graphic == order[index]);
        CHECK(mm_strings_get(&labels, entries[index].label_index, &label, &length));
        CHECK(length == 1 && *(const char *)label == expected[index]);
    }
    CHECK(mm_browser_thumbnail_find(&rows, MM_BROWSER_THUMBNAIL_BY_CHUNK, mm_signed_word(0x80000020UL), 6) == 0);
    CHECK(mm_browser_thumbnail_find(&rows, MM_BROWSER_THUMBNAIL_BY_CHUNK, 3, -1) == 1);
    CHECK(mm_browser_thumbnail_find(&rows, MM_BROWSER_THUMBNAIL_BY_CHUNK, 3, 8) == 3);
    CHECK(mm_browser_thumbnail_find(&rows, MM_BROWSER_THUMBNAIL_BY_CHUNK, -1, -1) == -1);
    CHECK(mm_browser_thumbnail_selection(&rows, MM_BROWSER_THUMBNAIL_BY_CHUNK, 0, &value, &source));
    CHECK((MMU32)value == 0x80000020UL && source == 6);
    CHECK(mm_browser_thumbnail_selection(&rows, MM_BROWSER_THUMBNAIL_BY_INDEX, 3, &value, &source));
    CHECK(value == 3 && source == 0 && !mm_browser_thumbnail_selection(&rows, MM_BROWSER_THUMBNAIL_BY_INDEX, 6, &value, &source));
    CHECK(!mm_studio_browser_trim_stock(&rows, &labels, 7) && rows.count == 6 && labels.count == 6);
    CHECK(mm_studio_browser_trim_stock(&rows, &labels, 4) && rows.count == 4 && labels.count == 4);
    CHECK(mm_strings_get(&labels, entries[3].label_index, &label, &length));
    CHECK(length == 1 && *(const char *)label == expected[3]);

    storage.buffers[0].data = (unsigned char *)children;
    storage.buffers[0].capacity = sizeof(children);
    rows.count = sizeof(children) / sizeof(children[0]);
    CHECK(mm_browser_thumbnail_sort(&rows, NULL, MM_BROWSER_THUMBNAIL_BY_CHILD, 6, &conflict));
    CHECK(conflict && rows.count == 3 && children[0].graphic == 24 && children[1].graphic == 22 && children[2].graphic == 21);
    CHECK(mm_browser_thumbnail_find(&rows, MM_BROWSER_THUMBNAIL_BY_CHILD, 70, 8) == 2);
    CHECK(mm_browser_thumbnail_find(&rows, MM_BROWSER_THUMBNAIL_BY_CHILD, 3, -1) == -1);
    CHECK(mm_browser_thumbnail_selection(&rows, MM_BROWSER_THUMBNAIL_BY_CHILD, 2, &value, &source));
    CHECK(value == 70 && source == 8);

    children[0].tag.type = 3;
    children[0].tag.number = 3;
    children[1].tag.type = 1;
    children[1].tag.number = 1;
    children[2].tag.type = 2;
    children[2].tag.number = 0;
    CHECK(mm_browser_thumbnail_find_style(&rows, 3) == 1);
    CHECK(mm_browser_thumbnail_find_style(&rows, 2) == -1);
    return 0;
}

static int studio_camera_and_action_choices(void)
{
    StudioPlaybackProbe probe = {0};
    MMStudioPlaybackServices services = {NULL, 1, studio_playback_effect};
    services.context = &probe;
    probe.scene = probe.view = 1;
    CHECK(mm_studio_choose_camera(2, &services) == 1 && !strcmp(probe.trace, "SvQYFIDFr"));
    CHECK(probe.camera == 2 && probe.tool == MM_MOVIE_TOOL_DEFAULT && probe.view_role == MM_STUDIO_VIEW_ACTIVE);

    probe.count = 0;
    CHECK(mm_studio_finish_camera_browser(&services) == 1 && !strcmp(probe.trace, "QYFIFr"));
    CHECK(probe.camera == 2);

    probe.count = 0;
    CHECK(mm_studio_choose_action(3, 11, &services) == 1 && !strcmp(probe.trace, "Sh"));
    CHECK(probe.tool == MM_MOVIE_TOOL_DEFAULT);
    probe.count = 0;
    probe.create_ok = 1;
    probe.states[MM_STUDIO_CONTROL_ACTION_BROWSER] = MM_STUDIO_CONTROL_SELECTED;
    CHECK(mm_studio_choose_action(4, -2, &services) == 1 && !strcmp(probe.trace, "ShQYFIDFIDFD"));
    CHECK(probe.action == 4 && probe.starting_cel == -2 && probe.tool == MM_MOVIE_TOOL_RECORD_SAME_ACTION);
    CHECK(probe.states[MM_STUDIO_CONTROL_ACTION_BROWSER] == MM_STUDIO_CONTROL_DEFAULT &&
          probe.states[MM_STUDIO_CONTROL_CONTINUE] == MM_STUDIO_CONTROL_SELECTED);

    probe.count = 0;
    probe.scene = 0;
    CHECK(mm_studio_choose_action(7, 0, &services) == 1 && !strcmp(probe.trace, "S"));
    return 0;
}

typedef struct StudioActionPreviewProbe
{
    char trace[16];
    size_t count;
    int cycling, refused;
    long action, cel_count, displayed;
} StudioActionPreviewProbe;

static int studio_action_preview_effect(void *context, MMStudioActionPreviewEffect effect, long *value)
{
    static const char events[] = "ACDNIc?";
    StudioActionPreviewProbe *probe = context;
    if ((unsigned)effect >= sizeof(events) - 1 || probe->count + 1 >= sizeof(probe->trace))
        return -1;
    probe->trace[probe->count++] = events[effect];
    probe->trace[probe->count] = 0;
    switch (effect)
    {
    case MM_STUDIO_PREVIEW_SET_ACTION: probe->action = *value; return !probe->refused;
    case MM_STUDIO_PREVIEW_SET_CYCLING: probe->cycling = *value != 0; break;
    case MM_STUDIO_PREVIEW_DISPLAY_CEL: probe->displayed = *value; break;
    case MM_STUDIO_PREVIEW_CEL_COUNT: *value = probe->cel_count; return probe->cel_count != 0;
    case MM_STUDIO_PREVIEW_IS_CYCLING: return probe->cycling;
    case MM_STUDIO_PREVIEW_READ_CEL: *value = probe->displayed; break;
    default: break;
    }
    return 1;
}

static int studio_action_preview(void)
{
    StudioActionPreviewProbe probe = {0};
    MMStudioActionPreviewServices services = {NULL, studio_action_preview_effect};
    long start = 4;
    services.context = &probe;
    probe.refused = 1;
    CHECK(mm_studio_preview_action(7, &start, &services) == 1 && !strcmp(probe.trace, "ACD"));
    CHECK(!start && probe.cycling && probe.action == 7 && probe.displayed == 4);
    probe.count = 0;
    CHECK(mm_studio_step_action_cel(MM_STUDIO_ACTION_CEL_FORWARD, &start, &services) == 1 && !strcmp(probe.trace, "N"));
    CHECK(!start && probe.cycling);
    probe.count = 0;
    probe.cel_count = 8;
    CHECK(mm_studio_step_action_cel(MM_STUDIO_ACTION_CEL_FORWARD, &start, &services) == 1 && !strcmp(probe.trace, "NICcD"));
    CHECK(start == 5 && !probe.cycling && probe.displayed == 5);
    probe.count = 0;
    CHECK(mm_studio_step_action_cel(MM_STUDIO_ACTION_CEL_BACK, &start, &services) == 1 && !strcmp(probe.trace, "NID"));
    CHECK(start == 4 && probe.displayed == 4);
    probe.count = 0;
    probe.cel_count = 1;
    probe.cycling = 1;
    probe.displayed = 12;
    CHECK(mm_studio_step_action_cel(MM_STUDIO_ACTION_CEL_BACK, &start, &services) == 1 && !strcmp(probe.trace, "NICc"));
    CHECK(start == 12 && !probe.cycling);
    return 0;
}

typedef struct StudioTextProbe
{
    char trace[20];
    size_t count, font_count;
    int scene, views, allocate, failed_font;
    MMU32 properties, style;
    MMTextCharacter selection;
    MMStudioTextRequest popup, defaults;
    long fonts[4], tool, cursor;
} StudioTextProbe;

static int studio_text_effect(void *context, MMStudioTextEffect effect, MMStudioTextRequest *request)
{
    static const char events[] = "SYBNAPVRDTC";
    StudioTextProbe *probe = context;
    if ((unsigned)effect >= sizeof(events) - 1 || probe->count + 1 >= sizeof(probe->trace))
        return -1;
    probe->trace[probe->count++] = events[effect];
    probe->trace[probe->count] = 0;
    switch (effect)
    {
    case MM_STUDIO_TEXT_READ_SELECTION:
        request->properties = probe->properties;
        request->character = probe->selection;
        return probe->scene;
    case MM_STUDIO_TEXT_READ_SYSTEM_FONT: request->value = 1; break;
    case MM_STUDIO_TEXT_BEGIN_FONT_LIST: probe->font_count = 0; return probe->allocate;
    case MM_STUDIO_TEXT_READ_FONT_COUNT: request->value = 4; break;
    case MM_STUDIO_TEXT_APPEND_FONT:
        if (request->value == probe->failed_font)
            return 0;
        probe->fonts[probe->font_count++] = request->value;
        break;
    case MM_STUDIO_TEXT_SHOW_POPUP: probe->popup = *request; break;
    case MM_STUDIO_TEXT_FIND_VIEWS: return probe->views;
    case MM_STUDIO_TEXT_READ_STYLE: request->character.style = probe->style; break;
    case MM_STUDIO_TEXT_WRITE_DEFAULT: probe->defaults = *request; break;
    case MM_STUDIO_TEXT_SELECT_TOOL: probe->tool = request->tool; break;
    case MM_STUDIO_TEXT_SELECT_CURSOR: probe->cursor = request->tool; break;
    }
    return 1;
}

static int studio_text_format_commands(void)
{
    StudioTextProbe probe = {0};
    MMStudioTextServices services = {NULL, studio_text_effect};
    services.context = &probe;
    CHECK(mm_studio_text_format_command(-1, 0, 0, &services) == 0 && !probe.count);
    CHECK(mm_studio_text_format_command(MM_STUDIO_TEXT_OPEN_FONT, 0, 0, &services) == 1 && !strcmp(probe.trace, "S"));
    probe.scene = probe.allocate = 1;
    probe.failed_font = -1;
    probe.properties = MM_STUDIO_TEXT_HAVE_FONT | MM_STUDIO_TEXT_HAVE_SIZE | MM_STUDIO_TEXT_HAVE_BOLD;
    probe.selection.font = 3;
    probe.selection.height = 28;
    probe.selection.style = 5;
    probe.count = 0;
    CHECK(mm_studio_text_format_command(MM_STUDIO_TEXT_OPEN_FONT, 0, 0, &services) == 1);
    CHECK(!strcmp(probe.trace, "SYBNAAAP") && probe.font_count == 3);
    CHECK(probe.fonts[0] == 0 && probe.fonts[1] == 2 && probe.fonts[2] == 3);
    CHECK(probe.popup.selection == 3 && probe.popup.result_command == MM_STUDIO_TEXT_SET_FONT);
    probe.count = 0;
    probe.failed_font = 2;
    CHECK(mm_studio_text_format_command(MM_STUDIO_TEXT_OPEN_FONT, 0, 0, &services) == 1);
    CHECK(!strcmp(probe.trace, "SYBNAA") && probe.font_count == 1);
    probe.count = 0;
    CHECK(mm_studio_text_format_command(MM_STUDIO_TEXT_OPEN_SIZE, 0, 0, &services) == 1 && !strcmp(probe.trace, "SP"));
    CHECK(probe.popup.selection == 28 && !probe.popup.by_index && probe.popup.result_command == MM_STUDIO_TEXT_SET_SIZE);
    probe.count = 0;
    CHECK(mm_studio_text_format_command(MM_STUDIO_TEXT_OPEN_STYLE, 0, 0, &services) == 1 && !strcmp(probe.trace, "SP"));
    CHECK(probe.popup.selection == -1 && probe.popup.by_index && probe.popup.result_command == MM_STUDIO_TEXT_SET_STYLE);
    probe.properties |= MM_STUDIO_TEXT_HAVE_ITALIC;
    probe.count = 0;
    CHECK(mm_studio_text_format_command(MM_STUDIO_TEXT_OPEN_STYLE, 0, 0, &services) == 1 && probe.popup.selection == 5);
    probe.count = 0;
    CHECK(mm_studio_text_format_command(MM_STUDIO_TEXT_OPEN_BACKGROUND, 0, 0, &services) == 1);
    CHECK(probe.popup.selection == -1 && !probe.popup.by_index && probe.popup.result_command == MM_STUDIO_TEXT_SET_BACKGROUND);

    probe.count = 0;
    CHECK(mm_studio_text_format_command(MM_STUDIO_TEXT_SET_FONT, 17, 0, &services) == 1 && !strcmp(probe.trace, "V"));
    probe.views = 1;
    probe.style = 0x84;
    probe.count = 0;
    CHECK(mm_studio_text_format_command(MM_STUDIO_TEXT_SET_STYLE, 5, 2, &services) == 1 && !strcmp(probe.trace, "VRDTC"));
    CHECK(probe.defaults.character.style == 0x82 && probe.tool == MM_MOVIE_TOOL_TEXT_STYLE && probe.cursor == probe.tool);
    probe.count = 0;
    CHECK(mm_studio_text_format_command(MM_STUDIO_TEXT_SET_BACKGROUND, 0, 0, &services) == 1 && !strcmp(probe.trace, "VDTC"));
    CHECK(probe.defaults.transparent && probe.tool == MM_MOVIE_TOOL_TEXT_BACKGROUND && probe.cursor == probe.tool);
    probe.count = 0;
    CHECK(mm_studio_text_format_command(MM_STUDIO_TEXT_SET_COLOR, 128, 0, &services) == 1 && !strcmp(probe.trace, "VDTC"));
    CHECK(!probe.defaults.transparent && probe.defaults.value == 128);
    CHECK(probe.tool == MM_MOVIE_TOOL_TEXT_COLOR && probe.cursor == probe.tool);
    probe.count = 0;
    CHECK(mm_studio_text_format_command(MM_STUDIO_TEXT_SET_COLOR, 255, 0, &services) == 0 && !probe.count);
    return 0;
}

static int studio_tool_sounds(void)
{
    MMStudioToolSound sound;
    CHECK(mm_studio_tool_sound(MM_MOVIE_TOOL_ROTATE_Y, 0, &sound) == 1);
    CHECK(sound.cue == MM_STUDIO_SOUND_ROTATE && sound.repeat == -1 && sound.stop_on_release);
    CHECK(mm_studio_tool_sound(MM_MOVIE_TOOL_COMPOSE, MM_STUDIO_MOD_COMMAND | MM_STUDIO_MOD_SHIFT, &sound) == 1);
    CHECK(sound.cue == MM_STUDIO_SOUND_MOVE_ONE && sound.repeat == 1 && !sound.stop_on_release);
    CHECK(mm_studio_tool_sound(MM_MOVIE_TOOL_COMPOSE, MM_STUDIO_MOD_SHIFT, &sound) == 1);
    CHECK(sound.cue == MM_STUDIO_SOUND_MOVE_ALL);
    CHECK(mm_studio_tool_sound(MM_MOVIE_TOOL_DELETE_ACTOR, MM_STUDIO_MOD_SHIFT, &sound) == 1);
    CHECK(sound.cue == MM_STUDIO_SOUND_DELETE_TEXT);
    CHECK(mm_studio_tool_sound(MM_MOVIE_TOOL_SQUASH_STRETCH, 0, &sound) == 1);
    CHECK(sound.cue == MM_STUDIO_SOUND_STRETCH && sound.repeat == 1 && sound.stop_on_release);
    CHECK(mm_studio_tool_sound(MM_MOVIE_TOOL_RESIZE, MM_STUDIO_MOD_SHIFT, &sound) == 1);
    CHECK(sound.cue == MM_STUDIO_SOUND_SHRINK && sound.repeat == 1 && sound.stop_on_release);
    CHECK(mm_studio_tool_sound(MM_MOVIE_TOOL_COPY_TEXT, 0, &sound) == 1 && sound.cue == MM_STUDIO_SOUND_COPY);
    CHECK(mm_studio_tool_sound(MM_MOVIE_TOOL_DEFAULT, 0, &sound) == 0 && sound.cue == MM_STUDIO_SOUND_COPY);
    CHECK(mm_studio_tool_sound(-1, 0, &sound) == -1 && sound.cue == MM_STUDIO_SOUND_COPY);
    return 0;
}

typedef struct StudioScrollProbe
{
    char trace[18];
    size_t count;
    StudioSceneSeek seek;
    int available, playing, enabled, seek_ok, scene, sound, drained, tracks;
    int thumb_controls, marker_available;
    MMStudioScrollRequest ranges[2];
    MMI32 track_width[2], thumb_width[2], counters[2], thumbs[2], sought, marker;
} StudioScrollProbe;

static int studio_scroll_effect(void *context, MMStudioScrollEffect effect, MMStudioScrollRequest *request)
{
    static const char events[] = "FRTPCSKEDUHMWsg";
    StudioScrollProbe *probe = context;
    int bar = request->scene;
    if ((unsigned)effect >= sizeof(events) - 1 || probe->count + 1 >= sizeof(probe->trace))
        return -1;
    probe->trace[probe->count++] = events[effect];
    probe->trace[probe->count] = 0;
    switch (effect)
    {
    case MM_STUDIO_SCROLL_READ_RANGE:
        probe->scene = request->scene;
        request->first = probe->ranges[bar].first;
        request->last = probe->ranges[bar].last;
        request->current = probe->ranges[bar].current;
        return probe->available;
    case MM_STUDIO_SCROLL_READ_THUMB_WIDTH:
        request->value = probe->thumb_width[bar];
        return (probe->thumb_controls & (1 << bar)) != 0;
    case MM_STUDIO_SCROLL_READ_TRACK_WIDTH:
        request->value = probe->track_width[bar];
        return (probe->tracks & (1 << bar)) != 0;
    case MM_STUDIO_SCROLL_IS_PLAYING: return probe->playing;
    case MM_STUDIO_SCROLL_SHOW_COUNTER: probe->counters[bar] = request->value; break;
    case MM_STUDIO_SCROLL_PLAY_TOOL_SOUND: probe->sound = request->value; break;
    case MM_STUDIO_SCROLL_SWITCH_SCENE: probe->sought = request->value; return probe->seek_ok;
    case MM_STUDIO_SCROLL_SOUNDS_ENABLED: return probe->enabled;
    case MM_STUDIO_SCROLL_DRAIN_SOUNDS: probe->drained = request->value; break;
    case MM_STUDIO_SCROLL_HAS_TRACK: return (probe->tracks & (1 << bar)) != 0;
    case MM_STUDIO_SCROLL_MOVE_THUMB: probe->thumbs[bar] = request->value; break;
    case MM_STUDIO_SCROLL_READ_SOUND_MARKER:
        request->value = probe->marker;
        return probe->marker_available;
    case MM_STUDIO_SCROLL_WRITE_SOUND_MARKER: probe->marker = request->value; break;
    default: break;
    }
    return 1;
}

static int scroll_scene_runtime(void *p, MMSceneRuntimeApply apply, void *request)
{
    StudioScrollProbe *probe = p;
    StudioSceneSeek *seek = &probe->seek;
    const MMStudioScrollRequest *range = &probe->ranges[0];
    int status;
    CHECK(!probe->scene && probe->count + 1 < sizeof(probe->trace));
    probe->trace[probe->count++] = 'K';
    probe->trace[probe->count] = 0;
    seek->scene.data.firstFrame = range->first;
    seek->scene.data.lastFrame = range->last;
    seek->scene.data.currentFrame = range->current;
    status = studio_apply_scene_seek(seek, apply, request);
    probe->sought = seek->scene.data.currentFrame;
    return status;
}

static int studio_scroll_commands(void)
{
    StudioScrollProbe probe = {0};
    MMStudioScrollServices services = {NULL, studio_scroll_effect, scroll_scene_runtime};
    MMStudioScrollState state = {0};
    services.context = &probe;
    CHECK(mm_studio_scroll_command(100001, MM_STUDIO_SCROLL_LAST, 0, 1, &state, &services) == 0 && !probe.count);
    CHECK(mm_studio_scroll_command(MM_STUDIO_SCROLL_FRAME, MM_STUDIO_SCROLL_LAST, 0, 1, &state, &services) == 1);
    CHECK(!strcmp(probe.trace, "FR"));
    probe.available = probe.seek_ok = 1;
    probe.seek.status = 1;
    probe.ranges[0].first = -2;
    probe.ranges[0].last = 7;
    probe.ranges[0].current = 7;
    probe.tracks = probe.thumb_controls = 3;
    probe.thumb_width[0] = 10;
    probe.track_width[0] = 100;
    probe.count = 0;
    CHECK(mm_studio_scroll_command(MM_STUDIO_SCROLL_START, MM_STUDIO_SCROLL_NEXT_FRAME, 0, 0, &state, &services) == 1);
    CHECK(!state.button_adds_frames && state.counter_frozen && !strcmp(probe.trace, "RU"));
    probe.count = 0;
    CHECK(mm_studio_scroll_command(MM_STUDIO_SCROLL_START, MM_STUDIO_SCROLL_NEXT_FRAME, 1, 0, &state, &services) == 1);
    CHECK(!state.button_adds_frames && state.counter_frozen && probe.sought == 8 && probe.sound == MM_MOVIE_TOOL_ADD_FRAME);
    CHECK(!probe.drained && !strcmp(probe.trace, "RUPSKEDU"));
    probe.count = 0;
    probe.ranges[0].current = -2;
    probe.enabled = 1;
    CHECK(mm_studio_scroll_command(MM_STUDIO_SCROLL_START, MM_STUDIO_SCROLL_PREVIOUS_FRAME, 1, 0, &state, &services) == 1);
    CHECK(!state.button_adds_frames && probe.sought == -3 && probe.drained && !strcmp(probe.trace, "RUPSKEDU"));
    probe.count = 0;
    CHECK(mm_studio_scroll_command(MM_STUDIO_SCROLL_FRAME, MM_STUDIO_SCROLL_PREVIOUS_FRAME, 0, 1, &state, &services) == 1);
    CHECK(!state.counter_frozen && probe.sought == -2 && !strcmp(probe.trace, "FRPKEDU"));
    probe.count = 0;
    CHECK(mm_studio_scroll_command(MM_STUDIO_SCROLL_FRAME_THUMB, MM_STUDIO_SCROLL_THUMB, 45, 0, &state, &services) == 1);
    CHECK(probe.counters[0] == 6 && !strcmp(probe.trace, "RTWPC"));
    probe.count = 0;
    CHECK(mm_studio_scroll_command(MM_STUDIO_SCROLL_FRAME_THUMB, MM_STUDIO_SCROLL_THUMB, 45, 1, &state, &services) == 1);
    CHECK(probe.sought == 3 && !strcmp(probe.trace, "RTWPKEDU"));
    probe.count = 0;
    probe.track_width[0] = 8;
    CHECK(mm_studio_scroll_command(MM_STUDIO_SCROLL_FRAME, MM_STUDIO_SCROLL_TRACK, 14, 1, &state, &services) == 1);
    CHECK(probe.sought == -2 && !strcmp(probe.trace, "FRTWPKEDU"));
    probe.count = 0;
    probe.seek.status = 0;
    CHECK(!mm_studio_scroll_command(MM_STUDIO_SCROLL_FRAME, MM_STUDIO_SCROLL_LAST, 0, 1, &state, &services));
    CHECK(probe.sought == 7 && probe.seek.scene.runtime.publication.phase == MM_MOVIE_FRAME_PARTIAL &&
          !strcmp(probe.trace, "FRPK"));
    probe.count = 0;
    probe.seek.status = -5;
    CHECK(mm_studio_scroll_command(MM_STUDIO_SCROLL_FRAME, MM_STUDIO_SCROLL_LAST, 0, 1, &state, &services) == -5);
    CHECK(probe.sought == -2 && !strcmp(probe.trace, "FRPK"));
    probe.count = 0;
    probe.playing = 1;
    CHECK(mm_studio_scroll_command(MM_STUDIO_SCROLL_FRAME, MM_STUDIO_SCROLL_LAST, 0, 1, &state, &services) == 1);
    CHECK(!strcmp(probe.trace, "FRP"));
    probe.playing = 0;
    probe.ranges[1].first = probe.ranges[1].current = 0;
    probe.ranges[1].last = 2;
    probe.count = 0;
    CHECK(mm_studio_scroll_command(MM_STUDIO_SCROLL_SCENE, MM_STUDIO_SCROLL_NEXT_SCENE, 0, 1, &state, &services) == 1);
    CHECK(probe.scene && probe.sought == 1 && probe.sound == MM_MOVIE_TOOL_NEXT_SCENE && !strcmp(probe.trace, "RPSKEDU"));
    probe.seek_ok = 0;
    probe.count = 0;
    CHECK(mm_studio_scroll_command(MM_STUDIO_SCROLL_SCENE, MM_STUDIO_SCROLL_LAST, 0, 1, &state, &services) == 0);
    CHECK(probe.sought == 2 && !strcmp(probe.trace, "RPK"));
    return 0;
}

static int studio_scroll_refresh(void)
{
    StudioScrollProbe probe = {0};
    MMStudioScrollServices services = {NULL, studio_scroll_effect, scroll_scene_runtime};
    MMStudioScrollState state = {0};
    services.context = &probe;
    CHECK(mm_studio_scroll_refresh(&state, &services) == 0 && !strcmp(probe.trace, "R"));
    CHECK(!state.counter_frozen);

    probe.available = 1;
    probe.tracks = probe.thumb_controls = 3;
    probe.thumb_width[0] = probe.thumb_width[1] = 15;
    probe.track_width[0] = 114;
    probe.track_width[1] = 125;
    probe.ranges[0].first = -2;
    probe.ranges[0].last = 6;
    probe.ranges[0].current = 2;
    probe.ranges[1].last = 2;
    probe.ranges[1].current = 2;
    probe.count = 0;
    CHECK(mm_studio_scroll_refresh(&state, &services) == 1 && !strcmp(probe.trace, "RHTWMRHTWMCC"));
    CHECK(probe.thumbs[0] == 49 && probe.thumbs[1] == 110);
    CHECK(probe.counters[0] == 5 && probe.counters[1] == 3);

    probe.count = 0;
    CHECK(mm_studio_scroll_autoadjust(&state, 0, &services) == 1 && !strcmp(probe.trace, "RU"));
    CHECK(state.counter_frozen && state.counter_first == -2);
    probe.ranges[0].first = probe.ranges[0].current = -3;
    probe.count = 0;
    CHECK(mm_studio_scroll_refresh(&state, &services) == 1 && !strcmp(probe.trace, "RHTWMRHTWMCC"));
    CHECK(probe.thumbs[0] == 0 && probe.counters[0] == 0);

    probe.count = 0;
    CHECK(mm_studio_scroll_autoadjust(&state, 1, &services) == 1 && !probe.count);
    CHECK(!state.counter_frozen);
    probe.ranges[0].last = -3;
    probe.tracks = 1;
    probe.thumbs[1] = -1;
    CHECK(mm_studio_scroll_refresh(&state, &services) == 1 && !strcmp(probe.trace, "RHMRHCC"));
    CHECK(probe.thumbs[0] == 0 && probe.thumbs[1] == -1);
    CHECK(probe.counters[0] == 1 && probe.counters[1] == 3);

    probe.ranges[0].first = (-2147483647L - 1);
    probe.ranges[0].last = 2147483647L;
    probe.ranges[0].current = 0;
    probe.track_width[0] = 1015;
    probe.count = 0;
    CHECK(mm_studio_scroll_refresh(&state, &services) == 1 && !strcmp(probe.trace, "RHTWMRHCC"));
    CHECK(probe.thumbs[0] == 500);

    probe.thumb_controls = 0;
    probe.count = 0;
    CHECK(mm_studio_scroll_refresh(&state, &services) == 1 && !strcmp(probe.trace, "RHTMRHCC"));
    CHECK(probe.thumbs[0] == 0 && probe.thumbs[1] == -1);

    probe.count = 0;
    CHECK(mm_studio_scroll_sound_marker(1, &services) == 0 && !strcmp(probe.trace, "s"));
    probe.count = 0;
    probe.marker_available = 1;
    probe.marker = MM_STUDIO_SCROLL_SOUND_UNSET;
    CHECK(mm_studio_scroll_sound_marker(1, &services) == 1 && !strcmp(probe.trace, "sg"));
    CHECK(probe.marker == MM_STUDIO_SCROLL_SOUND_CUE);
    probe.count = 0;
    CHECK(mm_studio_scroll_sound_marker(1, &services) == 1 && !strcmp(probe.trace, "s"));
    probe.count = 0;
    CHECK(mm_studio_scroll_sound_marker(0, &services) == 1 && !strcmp(probe.trace, "sg"));
    CHECK(probe.marker == MM_STUDIO_SCROLL_SOUND_QUIET);
    return 0;
}

typedef struct StudioScrollSetupProbe
{
    char trace[12];
    unsigned count;
    int allocation, label_failure, label_result, cleanup_result;
} StudioScrollSetupProbe;

static int studio_scroll_setup_effect(void *context, MMStudioScrollSetupEffect effect, MMStudioScrollLabel label)
{
    StudioScrollSetupProbe *probe = context;
    int result = 1;
    char event;
    switch (effect)
    {
    case MM_STUDIO_SCROLL_NEW_CONTROLS: event = 'a'; result = probe->allocation; break;
    case MM_STUDIO_SCROLL_NEW_LABEL:
        event = "fsp"[label];
        if ((int)label == probe->label_failure)
            result = probe->label_result;
        break;
    case MM_STUDIO_SCROLL_DROP_LABEL: event = "FSP"[label]; result = probe->cleanup_result; break;
    case MM_STUDIO_SCROLL_DROP_CONTROLS: event = 'r'; break;
    default: return -1;
    }
    probe->trace[probe->count++] = event;
    probe->trace[probe->count] = 0;
    return result;
}

static int studio_scroll_setup(void)
{
    StudioScrollSetupProbe probe = {0};
    MMStudioScrollSetupServices services = {NULL, studio_scroll_setup_effect};
    MMStudioScrollFps fps = {0};
    MMI32 whole = -1, hundredths = -1;
    unsigned i;

    services.context = &probe;
    probe.label_failure = -1;
    probe.cleanup_result = 1;
    CHECK(mm_studio_scroll_setup(0, &services) == 0 && !strcmp(probe.trace, "a"));
    probe.count = 0;
    probe.allocation = 1;
    CHECK(mm_studio_scroll_setup(0, &services) == 1 && !strcmp(probe.trace, "afs"));
    probe.count = 0;
    CHECK(mm_studio_scroll_setup(1, &services) == 1 && !strcmp(probe.trace, "afsp"));
    probe.count = 0;
    probe.label_failure = MM_STUDIO_SCROLL_LABEL_FRAME;
    CHECK(mm_studio_scroll_setup(0, &services) == 0 && !strcmp(probe.trace, "afr"));
    probe.count = 0;
    probe.label_failure = MM_STUDIO_SCROLL_LABEL_SCENE;
    CHECK(mm_studio_scroll_setup(0, &services) == 0 && !strcmp(probe.trace, "afsFr"));
    probe.count = 0;
    probe.label_failure = MM_STUDIO_SCROLL_LABEL_FPS;
    probe.label_result = -2;
    probe.cleanup_result = -1;
    CHECK(mm_studio_scroll_setup(1, &services) == -2 && !strcmp(probe.trace, "afspSFr"));

    CHECK(!mm_studio_scroll_sample_fps(&fps, 100, 100, 0, &whole, &hundredths));
    CHECK(whole == -1 && hundredths == -1);
    for (i = 1; i <= MM_STUDIO_SCROLL_FPS_SAMPLES; ++i)
    {
        CHECK(mm_studio_scroll_sample_fps(&fps, 100 + i * 50, 100, (MMI32)i, &whole, &hundredths));
        CHECK(whole == 20 && hundredths == 0);
    }
    CHECK(fps.next == 1);
    CHECK(mm_studio_scroll_sample_fps(&fps, 1200, 1100, 1, &whole, &hundredths));
    CHECK(whole == 10 && hundredths == 0);
    memset(&fps, 0, sizeof(fps));
    CHECK(mm_studio_scroll_sample_fps(&fps, 0x20, 0xfffffff0UL, 3, &whole, &hundredths));
    CHECK(whole == 62 && hundredths == 50);
    return 0;
}

static int view_draw_rect(const MMPixelRect *rect, MMI32 left, MMI32 top, MMI32 right, MMI32 bottom)
{
    return rect->left == left && rect->top == top && rect->right == right && rect->bottom == bottom;
}

typedef struct StudioDamageProbe StudioDamageProbe;
typedef struct StudioDamagePort
{
    StudioDamageProbe *owner;
    int releases;
} StudioDamagePort;
struct StudioDamageProbe
{
    MMStudioPresentation state;
    unsigned char canvas[6][36], previous[6][36];
    MMPixelRect dirty[5];
    StudioDamagePort ports[6];
    int scale, allocations, fail_alloc, locks, clears, refreshed, draws, fail_draw;
    MMU32 movie_serial, published;
    MMI32 grid;
};

static int studio_damage_resolve(void *context, MMI32 *scale)
{
    *scale = ((StudioDamageProbe *)context)->scale;
    return 1;
}

static int studio_damage_describe(void *context, MMStudioPresentationView *view)
{
    static const MMPixelRect native = {0, 0, 8, 6}, viewport = {2, 2, 6, 5};
    static const MMPixelRect frame = {1, 0, 4, 2}, scene = {6, 2, 8, 4};
    StudioDamageProbe *probe = (StudioDamageProbe *)context;
    view->native = native;
    view->viewport = viewport;
    view->counters[0] = frame;
    view->counters[1] = scene;
    view->movie_serial = probe->movie_serial;
    view->grid = probe->grid;
    return 1;
}

static int studio_damage_allocate(void *context, const MMPixelRect *bounds, void **out)
{
    StudioDamageProbe *probe = (StudioDamageProbe *)context;
    StudioDamagePort *port;
    if (probe->allocations == probe->fail_alloc || bounds->left || bounds->top)
        return 0;
    port = &probe->ports[probe->allocations++];
    port->owner = probe;
    *out = port;
    return 1;
}

static void studio_damage_release(void *value)
{
    ++((StudioDamagePort *)value)->releases;
}

static void studio_damage_clear(void *context)
{
    ++((StudioDamageProbe *)context)->clears;
}

static int studio_damage_lock(void *context, void *snapshot, MMPixelSurface *canvas, MMPixelSurface *previous)
{
    StudioDamageProbe *probe = (StudioDamageProbe *)context;
    if (((StudioDamagePort *)snapshot)->owner != probe || probe->locks || probe->state.drawing)
        return -3;
    ++probe->locks;
    canvas->pixels = probe->canvas;
    canvas->width = 8;
    canvas->height = 6;
    canvas->pitch = 36;
    canvas->depth = 32;
    *previous = *canvas;
    previous->pixels = probe->previous;
    return 1;
}

static void studio_damage_unlock(void *context)
{
    --((StudioDamageProbe *)context)->locks;
}

static int studio_damage_refresh(void *context, MMU32 *serial)
{
    StudioDamageProbe *probe = (StudioDamageProbe *)context;
    ++probe->refreshed;
    *serial = ++probe->movie_serial;
    return 1;
}

static int studio_damage_draw(void *context, void *value, const MMPixelRect *scaled, const MMPixelRect *dirty)
{
    StudioDamageProbe *probe = (StudioDamageProbe *)context;
    if (((StudioDamagePort *)value)->owner != probe || probe->locks || !probe->state.drawing ||
        scaled->right != 8 * probe->scale || probe->draws >= 5 || probe->fail_draw)
        return -2;
    probe->dirty[probe->draws++] = *dirty;
    return 1;
}

static int studio_damage_publish(void *context, void *port, const MMPixelRect *scaled, MMU32 serial)
{
    StudioDamageProbe *probe = (StudioDamageProbe *)context;
    if (port != probe->state.port || probe->locks || probe->state.drawing || scaled->bottom != 6 * probe->scale)
        return -3;
    probe->published = serial;
    return 1;
}

static int studio_presentation_damage(void)
{
    StudioDamageProbe probe = {0};
    MMStudioPresentationServices services = {NULL, studio_damage_resolve, studio_damage_describe,
        studio_damage_allocate, studio_damage_release, studio_damage_clear, studio_damage_lock, studio_damage_unlock,
        studio_damage_refresh, studio_damage_draw, studio_damage_publish};
    services.context = &probe;
    probe.fail_alloc = -1;
    probe.scale = 2;
    probe.movie_serial = 1;
    CHECK(mm_studio_present(&probe.state, 0, &services) == 1 && probe.draws == 5 && probe.published == 1);
    CHECK(view_draw_rect(&probe.dirty[0], 0, 0, 8, 2) && view_draw_rect(&probe.dirty[1], 0, 5, 8, 6));
    CHECK(view_draw_rect(&probe.dirty[2], 0, 2, 2, 5) && view_draw_rect(&probe.dirty[3], 6, 2, 8, 5));
    CHECK(view_draw_rect(&probe.dirty[4], 2, 2, 6, 5));
    probe.draws = 0;
    probe.canvas[1][33] = 1;
    CHECK(mm_studio_present(&probe.state, 0, &services) == 1 && !probe.draws && probe.published == 1);
    CHECK(!probe.previous[1][33]);
    probe.canvas[1][12] = 1;
    probe.canvas[3][28] = 1;
    CHECK(mm_studio_present(&probe.state, 0, &services) == 1 && probe.draws == 2 && probe.published == 2);
    CHECK(view_draw_rect(&probe.dirty[0], 1, 0, 4, 2) && view_draw_rect(&probe.dirty[1], 6, 2, 8, 4));
    CHECK(!probe.refreshed);
    probe.draws = 0;
    probe.canvas[3][16] = 1;
    CHECK(mm_studio_present(&probe.state, 0, &services) == 1 && probe.refreshed == 1 && probe.draws == 1);
    CHECK(view_draw_rect(&probe.dirty[0], 2, 2, 6, 5));
    probe.draws = 0;
    ++probe.movie_serial;
    CHECK(mm_studio_present(&probe.state, 0, &services) == 1 && probe.refreshed == 1 && probe.draws == 1);
    CHECK(view_draw_rect(&probe.dirty[0], 2, 2, 6, 5) && probe.published == 4);

    probe.draws = 0;
    ++probe.grid;
    probe.fail_draw = 1;
    CHECK(mm_studio_present(&probe.state, 0, &services) == -2 && probe.state.repaint && !probe.state.drawing);
    probe.fail_draw = 0;
    probe.state.serial = 0xffffffffUL;
    CHECK(mm_studio_present(&probe.state, 0, &services) == 1 && probe.draws == 5 && probe.published == 1);
    probe.scale = 4;
    probe.fail_alloc = 3;
    CHECK(mm_studio_present(&probe.state, 0, &services) == 0 && probe.ports[2].releases == 1);
    CHECK(probe.state.port == &probe.ports[0] && probe.state.snapshot == &probe.ports[1]);
    CHECK(!probe.ports[0].releases && !probe.ports[1].releases);
    CHECK(mm_studio_present(&probe.state, 1, &services) == 0 && probe.state.port == &probe.ports[0]);
    probe.scale = 1;
    CHECK(mm_studio_present(&probe.state, 0, &services) == 0 && !probe.state.port && !probe.state.snapshot);
    CHECK(probe.ports[0].releases == 1 && probe.ports[1].releases == 1 && !probe.locks);
    return 0;
}

typedef struct StudioTransitionProbe
{
    MMPixelRect workspace, sources[5], destinations[5];
    char trace[8];
    int count, copies, active, during_copy, found, fail_copy;
} StudioTransitionProbe;

static void studio_transition_event(StudioTransitionProbe *probe, char action)
{
    probe->trace[probe->count++] = action;
    probe->trace[probe->count] = '\0';
}

static void studio_transition_clear(void *context)
{
    StudioTransitionProbe *probe = (StudioTransitionProbe *)context;
    studio_transition_event(probe, probe->active ? 'C' : '!');
}

static int studio_transition_workspace(void *context, MMPixelRect *out)
{
    StudioTransitionProbe *probe = (StudioTransitionProbe *)context;
    studio_transition_event(probe, 'W');
    *out = probe->workspace;
    return probe->found;
}

static int studio_transition_record(StudioTransitionProbe *probe, char action, const MMPixelRect *source,
                                    const MMPixelRect *destination)
{
    if (probe->copies >= 5)
        return -3;
    studio_transition_event(probe, action);
    probe->during_copy = probe->active;
    probe->sources[probe->copies] = *source;
    probe->destinations[probe->copies++] = *destination;
    return probe->copies == probe->fail_copy ? -2 : 1;
}

static int studio_transition_plain(void *context, const MMPixelRect *source, const MMPixelRect *destination)
{
    return studio_transition_record((StudioTransitionProbe *)context, 'P', source, destination);
}

static int studio_transition_apply(void *context, const MMPixelRect *source, const MMPixelRect *destination)
{
    return studio_transition_record((StudioTransitionProbe *)context, 'T', source, destination);
}

static int studio_transition_copy(void)
{
    StudioTransitionProbe probe = {0};
    MMStudioTransitionServices services = {NULL, studio_transition_clear, studio_transition_workspace,
                                           studio_transition_plain, studio_transition_apply};
    const MMPixelRect source = {10, 20, 210, 180}, destination = {30, 40, 230, 200};
    const MMPixelRect workspace = {80, 65, 181, 175}, outside = {0, 0, 28, 31};
    const MMPixelRect partial = {75, 85, 95, 115}, translated = {10, 5, 30, 35};
    services.context = &probe;
    probe.workspace = workspace;

    CHECK(mm_studio_transition_copy(&probe.active, MM_GRAPHICS_MOVIE_NONE, &source, &destination, &services) == 1);
    CHECK(!strcmp(probe.trace, "P") && !probe.during_copy && !probe.active);
    CHECK(view_draw_rect(&probe.sources[0], 10, 20, 210, 180));
    probe.count = probe.copies = 0;
    CHECK(mm_studio_transition_copy(&probe.active, MM_GRAPHICS_MOVIE_CUT, &source, &destination, &services) == 1);
    CHECK(!strcmp(probe.trace, "CT") && probe.during_copy && !probe.active);
    CHECK(view_draw_rect(&probe.destinations[0], 30, 40, 230, 200));
    probe.count = probe.copies = 0;
    CHECK(mm_studio_transition_copy(&probe.active, MM_GRAPHICS_MOVIE_DISSOLVE, &source, &destination, &services) == 1);
    CHECK(!strcmp(probe.trace, "CWT") && !probe.active);

    probe.count = probe.copies = 0;
    probe.found = 1;
    CHECK(mm_studio_transition_copy(&probe.active, MM_GRAPHICS_MOVIE_DISSOLVE, &source, &destination, &services) == 1);
    CHECK(!strcmp(probe.trace, "CWPPPPT") && !probe.active);
    CHECK(view_draw_rect(&probe.destinations[0], 30, 40, 230, 65) && view_draw_rect(&probe.sources[0], 10, 20, 210, 45));
    CHECK(view_draw_rect(&probe.destinations[1], 30, 175, 230, 200) && view_draw_rect(&probe.sources[1], 10, 155, 210, 180));
    CHECK(view_draw_rect(&probe.destinations[2], 30, 65, 80, 175) && view_draw_rect(&probe.sources[2], 10, 45, 60, 155));
    CHECK(view_draw_rect(&probe.destinations[3], 181, 65, 230, 175) && view_draw_rect(&probe.sources[3], 161, 45, 210, 155));
    CHECK(view_draw_rect(&probe.destinations[4], 80, 65, 181, 175) && view_draw_rect(&probe.sources[4], 60, 45, 161, 155));

    probe.count = probe.copies = 0;
    CHECK(mm_studio_transition_copy(&probe.active, MM_GRAPHICS_MOVIE_FADE_BLACK, &translated, &partial, &services) == 1);
    CHECK(!strcmp(probe.trace, "CWPT") && probe.copies == 2);
    CHECK(view_draw_rect(&probe.destinations[0], 75, 85, 80, 115) && view_draw_rect(&probe.sources[0], 10, 5, 15, 35));
    CHECK(view_draw_rect(&probe.destinations[1], 80, 85, 95, 115) && view_draw_rect(&probe.sources[1], 15, 5, 30, 35));
    probe.count = probe.copies = 0;
    CHECK(mm_studio_transition_copy(&probe.active, MM_GRAPHICS_MOVIE_BLACK, &outside, &outside, &services) == 1);
    CHECK(!strcmp(probe.trace, "CWP") && view_draw_rect(&probe.destinations[0], 0, 0, 28, 31));

    probe.count = probe.copies = 0;
    probe.active = 1;
    probe.fail_copy = 2;
    CHECK(mm_studio_transition_copy(&probe.active, MM_GRAPHICS_MOVIE_DISSOLVE, &source, &destination, &services) == -2);
    CHECK(!strcmp(probe.trace, "CWPP") && probe.active);
    probe.count = probe.copies = 0;
    probe.active = 0;
    probe.found = -4;
    CHECK(mm_studio_transition_copy(&probe.active, MM_GRAPHICS_MOVIE_DISSOLVE, &source, &destination, &services) == -4);
    CHECK(!strcmp(probe.trace, "CW") && !probe.active);
    return 0;
}

typedef struct ViewRefreshProbe
{
    MMDocumentViews views;
    MMDocumentViewServices storage;
    MMWorldBuffers buffers;
    MMPixelRect marked[4];
    void *visited[4], *active;
    char trace[10];
    char failure;
    int modes[4], effects, visits, add_on_scroll, change_active;
    int first, second, third;
} ViewRefreshProbe;

static int view_refresh_call(void *context, MMMovieViewRefreshEffect effect, MMMovieViewRefreshRequest *request)
{
    static const char effects[] = "SDAI";
    ViewRefreshProbe *probe = (ViewRefreshProbe *)context;
    const char step = effects[effect];
    probe->trace[probe->effects++] = step;
    probe->trace[probe->effects] = '\0';
    if (step == probe->failure)
        return -2;
    if (effect == MM_MOVIE_REFRESH_ACTIVE_VIEW)
        request->active = probe->active;
    if (effect == MM_MOVIE_REFRESH_UPDATE_SCROLLBARS && probe->add_on_scroll)
        return mm_document_views_add(&probe->views, &probe->third, &probe->storage) ? 1 : -3;
    if (effect == MM_MOVIE_REFRESH_INVALIDATE)
    {
        probe->modes[probe->visits] = request->damage_mode;
        probe->visited[probe->visits++] = request->view;
        if (probe->change_active)
            probe->active = &probe->second;
    }
    return 1;
}

static int apply_clean_world(MMWorldApply apply, const void *request)
{
    MMWorldRender render = {0};
    MMWorldBuffers buffers = {0};
    MMWorldRenderServices services = {0};
    MMWorldBinding world = {0};
    world.buffers = &buffers;
    world.render = &render;
    world.render_services = &services;
    return apply(request, &world);
}

static void view_refresh_mark(void *context, void *target, const MMRegion *region)
{
    ViewRefreshProbe *probe = context;
    probe->trace[probe->effects++] = 'M';
    probe->trace[probe->effects] = '\0';
    probe->marked[probe->visits] = region->bounds;
    probe->visited[probe->visits++] = target;
}

static int view_refresh_world(void *context, MMWorldAccess access, MMWorldApply apply, const void *request)
{
    ViewRefreshProbe *probe = context;
    MMWorldPresentationServices presentation = {NULL, view_refresh_mark, NULL};
    MMWorldBinding world = {0};
    if (access == MM_WORLD_BIND_RENDER || probe->failure == 'M')
    {
        const char step = access == MM_WORLD_BIND_RENDER ? 'R' : 'M';
        probe->trace[probe->effects++] = step;
        probe->trace[probe->effects] = '\0';
        return probe->failure == step ? -2 : apply_clean_world(apply, request);
    }
    CHECK(access == MM_WORLD_BIND_PRESENTATION);
    presentation.context = probe;
    world.buffers = &probe->buffers;
    world.presentation = &presentation;
    return apply(request, &world);
}

static void *view_refresh_target(void *view)
{
    return view;
}

static int refresh_views_test(ViewRefreshProbe *probe, MMMovieViewRefresh refresh, int expected, const char *trace)
{
    MMMovieScenes scenes = {0};
    MMMovieState movie = {0};
    MMMovieWorldServices world = {NULL, NULL, NULL, NULL, view_refresh_world};
    MMMovieViewRefreshServices services = {NULL, view_refresh_call, NULL, view_refresh_target};
    const MMPixelRect dirty = {1, 2, 5, 6};
    world.context = services.context = probe;
    world.movie = &movie;
    world.scenes = &scenes;
    services.world = &world;
    probe->effects = probe->visits = 0;
    probe->trace[0] = '\0';
    probe->buffers.scale = 1;
    probe->buffers.half_x = 1;
    mm_region_set_rect(&probe->buffers.dirty_screen, &dirty);
    return mm_movie_refresh_views(&probe->views, refresh, &services) == expected && !strcmp(probe->trace, trace);
}

static int movie_view_refresh(void)
{
    ViewRefreshProbe probe = {0};
    CHECK(mm_document_views_init(&probe.views, NULL, 0));
    CHECK(refresh_views_test(&probe, MM_MOVIE_REFRESH_VIEWS, 1, ""));
    CHECK(refresh_views_test(&probe, MM_MOVIE_REFRESH_SCROLLBARS, 1, "S"));
    CHECK(refresh_views_test(&probe, MM_MOVIE_REFRESH_RENDERED, 1, "RD"));
    CHECK(mm_document_views_add(&probe.views, &probe.first, &probe.storage));
    CHECK(mm_document_views_add(&probe.views, &probe.second, &probe.storage));
    probe.active = &probe.first;
    CHECK(refresh_views_test(&probe, MM_MOVIE_REFRESH_VIEWS, 1, "AIAI"));
    CHECK(probe.visited[0] == &probe.first && probe.visited[1] == &probe.second);
    CHECK(probe.modes[0] == MM_GRAPHICS_DAMAGE_MARK && probe.modes[1] == MM_GRAPHICS_DAMAGE_SYSTEM);
    probe.change_active = 1;
    CHECK(refresh_views_test(&probe, MM_MOVIE_REFRESH_VIEWS, 1, "AIAI"));
    CHECK(probe.modes[0] == MM_GRAPHICS_DAMAGE_MARK && probe.modes[1] == MM_GRAPHICS_DAMAGE_MARK);
    probe.change_active = 0;
    probe.active = NULL;
    probe.add_on_scroll = 1;
    CHECK(refresh_views_test(&probe, MM_MOVIE_REFRESH_SCROLLBARS, 1, "SAIAIAI"));
    CHECK(probe.visits == 3 && probe.visited[2] == &probe.third);
    CHECK(probe.modes[0] == MM_GRAPHICS_DAMAGE_SYSTEM && probe.modes[1] == MM_GRAPHICS_DAMAGE_SYSTEM &&
          probe.modes[2] == MM_GRAPHICS_DAMAGE_SYSTEM);
    CHECK(refresh_views_test(&probe, MM_MOVIE_REFRESH_RENDERED, 1, "RDMMM"));
    CHECK(probe.visited[0] == &probe.first && probe.visited[2] == &probe.third);
    CHECK(view_draw_rect(&probe.marked[0], 2, 2, 10, 6) && view_draw_rect(&probe.marked[1], 0, 0, 0, 0));
    CHECK(mm_region_empty(&probe.buffers.dirty_screen));
    probe.failure = 'M';
    CHECK(refresh_views_test(&probe, MM_MOVIE_REFRESH_RENDERED, -2, "RDM") && !probe.visits);
    CHECK(!mm_region_empty(&probe.buffers.dirty_screen));
    probe.failure = 'R';
    CHECK(refresh_views_test(&probe, MM_MOVIE_REFRESH_RENDERED, -2, "R") && !probe.visits);
    probe.failure = 'I';
    CHECK(refresh_views_test(&probe, MM_MOVIE_REFRESH_VIEWS, -2, "AI") && !probe.visits);
    CHECK(mm_document_views_dispose(&probe.views, &probe.storage));
    return 0;
}

typedef struct AuthoringRefreshProbe
{
    MMMovieSaveState save;
    MMWorldRender world;
    int effects;
} AuthoringRefreshProbe;

static void authoring_invalidate(void *context)
{
    AuthoringRefreshProbe *probe = context;
    probe->effects = probe->effects * 10 + (probe->save.autosaveDirty && probe->world.changed ? 1 : 0);
}

static void authoring_scrollbars(void *context)
{
    AuthoringRefreshProbe *probe = context;
    probe->effects = probe->effects * 10 + 2;
}

static void authoring_present(void *context)
{
    AuthoringRefreshProbe *probe = context;
    probe->effects = probe->effects * 10 + 3;
}

static int authoring_refresh(void)
{
    AuthoringRefreshProbe probe = {0};
    MMMovieAuthoringRefreshServices services = {NULL, authoring_invalidate, authoring_scrollbars, authoring_present};
    services.context = &probe;
    mm_movie_edit_publish_authoring(&probe.save, &probe.world, 1, &services);
    CHECK(probe.effects == 12 && probe.save.autosaveDirty && !probe.save.documentDirty && probe.world.changed);
    probe.effects = 0;
    probe.save.autosaveDirty = 0;
    probe.save.documentDirty = 1;
    mm_world_render_init(&probe.world);
    mm_movie_edit_publish_authoring(&probe.save, &probe.world, 0, &services);
    CHECK(probe.effects == 123 && probe.save.autosaveDirty && probe.save.documentDirty && probe.world.changed);
    return 0;
}

static int view_tool_tag(void)
{
    MMMovieViewState view = {0};
    MovieViewReleaseProbe probe = {{0}, 0};
    ViewTagCache first = {NULL, 1, 'A', 'a'}, second = {NULL, 1, 'B', 'b'};
    MMTag a = {0, NULL, MM_SOUND_CHUNK, 101}, b = {0, NULL, MM_SOUND_CHUNK, 102};
    const MMTag source = {6, NULL, MM_SOUND_CHUNK, 103};
    const MMTag invalid = {MM_MOVIE_VIEW_NO_TOOL_TAG, NULL, MM_SOUND_CHUNK, 104};

    first.probe = second.probe = &probe;
    a.cache = &first;
    b.cache = &second;
    mm_movie_view_init(&view, 640, 480);
    mm_movie_view_set_tool_tag(&view, &a, &view_tag_services);
    mm_tag_close(&a, &view_tag_services);
    CHECK(first.references == 1 && view.tool_tag.cache == &first && !strcmp(probe.order, "Aa"));
    mm_movie_view_set_tool_tag(&view, &view.tool_tag, &view_tag_services);
    CHECK(first.references == 1 && view.tool_tag.number == 101 && !strcmp(probe.order, "AaAa"));
    mm_movie_view_set_tool_tag(&view, &b, &view_tag_services);
    CHECK(first.references == 0 && second.references == 2 && !strcmp(probe.order, "AaAaBa"));
    CHECK(view.tool_tag.cache == &second && view.tool_tag.number == 102 && view.tool_tag.type == MM_SOUND_CHUNK);
    mm_movie_view_set_tool_tag(&view, &source, &view_tag_services);
    CHECK(second.references == 1 && b.cache == &second && !strcmp(probe.order, "AaAaBab"));
    CHECK(view.tool_tag.sid == 6 && view.tool_tag.number == 103 && !view.tool_tag.cache);
    mm_tag_close(&b, &view_tag_services);
    mm_movie_view_set_tool_tag(&view, &invalid, &view_tag_services);
    CHECK(second.references == 0 && !strcmp(probe.order, "AaAaBabb"));
    CHECK(view.tool_tag.sid == MM_MOVIE_VIEW_NO_TOOL_TAG && !view.tool_tag.cache && !view.tool_tag.number);
    return 0;
}

typedef struct ViewDrawProbe
{
    char effects[9];
    MMMovieViewDrawRequest requests[8];
    void *target;
    MMI32 blit_bounds[4], blit_width, blit_height;
    int count, pose, fail_at;
} ViewDrawProbe;

static int view_draw_call(void *context, MMMovieViewDrawOperation operation, MMMovieViewDrawRequest *request)
{
    static const char effects[] = "METPL";
    ViewDrawProbe *probe = (ViewDrawProbe *)context;
    if (probe->count == (int)(sizeof(probe->requests) / sizeof(probe->requests[0])))
        return -8;
    probe->requests[probe->count] = *request;
    probe->effects[probe->count++] = effects[operation];
    if (probe->count == probe->fail_at)
        return -9;
    if (operation == MM_MOVIE_DRAW_READ_POSE)
    {
        request->pose.dxr = 131071L;
        request->pose.dyr = -131071L;
        request->pose.dzr = -2147483647L - 1;
        return probe->pose;
    }
    return 1;
}

static MMSceneOwner *view_draw_scene_owner(void *scene)
{
    return scene;
}

static void view_draw_blit(void *context, void *target, const MMPixelSurface *source, const MMI32 bounds[4])
{
    ViewDrawProbe *probe = context;
    probe->effects[probe->count++] = 'B';
    probe->target = target;
    probe->blit_width = source->width;
    probe->blit_height = source->height;
    memcpy(probe->blit_bounds, bounds, sizeof(probe->blit_bounds));
}

static int view_draw_world(void *context, MMWorldAccess access, MMWorldApply apply, const void *request)
{
    ViewDrawProbe *probe = context;
    MMWorldBuffers buffers = {0};
    MMWorldPresentationServices presentation = {NULL, NULL, view_draw_blit};
    MMWorldBinding world = {0};
    unsigned char pixels[6] = {0};
    if (access == MM_WORLD_BIND_RENDER)
    {
        probe->effects[probe->count++] = 'R';
        return probe->count == probe->fail_at ? -9 : apply_clean_world(apply, request);
    }
    CHECK(access == MM_WORLD_BIND_PRESENTATION);
    if (probe->count + 1 == probe->fail_at)
    {
        probe->effects[probe->count++] = 'B';
        return -9;
    }
    buffers.width = 12;
    buffers.height = 8;
    buffers.buffer_width = buffers.working.surface.width = 3;
    buffers.buffer_height = buffers.working.surface.height = 2;
    buffers.working.surface.pixels = pixels;
    buffers.working.surface.pitch = 3;
    buffers.working.surface.depth = 8;
    buffers.working.bytes = sizeof(pixels);
    presentation.context = probe;
    world.buffers = &buffers;
    world.presentation = &presentation;
    return apply(request, &world);
}

static int view_drawing(void)
{
    MMMovieViewState view = {0};
    ViewDrawProbe probe = {0};
    MMMovieScenes scenes = {0};
    MMMovieState movie = {0};
    MMSceneOwner scene = {0};
    MMMovieWorldServices world = {NULL, NULL, NULL, view_draw_scene_owner, view_draw_world};
    MMMovieViewDrawServices services = {NULL, view_draw_call, NULL, NULL};
    const MMPixelRect overflow = {51, 43, 280, 121};
    const MMPixelRect inside = {17, 21, 260, 100};
    const MMPixelRect outside_right = {263, 25, 280, 100};
    const MMPixelRect outside_bottom = {40, 108, 220, 119};
    const MMPixelRect frame = {8, 11, 45, 47};
    const MMMovieViewDrawRequest *label;
    int n, destination;

    world.context = services.context = &probe;
    world.movie = &movie;
    world.scenes = &scenes;
    services.world = &world;
    services.destination = &destination;
    mm_movie_view_init(&view, 260, 100);
    view.text_frame = frame;
    CHECK(mm_movie_view_draw(&view, &overflow, 1, &services) == 1 && !strcmp(probe.effects, "MME"));
    CHECK(view_draw_rect(&probe.requests[0].bounds, 260, 43, 280, 121));
    CHECK(view_draw_rect(&probe.requests[1].bounds, 51, 100, 280, 121));
    CHECK(view_draw_rect(&probe.requests[2].bounds, 0, 0, 260, 100));

    memset(&probe, 0, sizeof(probe));
    CHECK(mm_movie_view_draw(&view, &outside_right, 0, &services) == 1 && !strcmp(probe.effects, "ME"));
    CHECK(view_draw_rect(&probe.requests[0].bounds, 260, 25, 280, 100));
    memset(&probe, 0, sizeof(probe));
    CHECK(mm_movie_view_draw(&view, &outside_bottom, 0, &services) == 1 && !strcmp(probe.effects, "ME"));
    CHECK(view_draw_rect(&probe.requests[0].bounds, 40, 100, 220, 119));

    memset(&probe, 0, sizeof(probe));
    scenes.open = &scene;
    view.text_frame.bottom = view.text_frame.top;
    CHECK(mm_movie_view_draw(&view, &inside, 0, &services) == 1 && !strcmp(probe.effects, "RB"));
    CHECK(probe.target == &destination && probe.blit_width == 3 && probe.blit_height == 2);
    CHECK(probe.blit_bounds[0] == 0 && probe.blit_bounds[1] == 0 &&
          probe.blit_bounds[2] == 12 && probe.blit_bounds[3] == 8);
    memset(&probe, 0, sizeof(probe));
    CHECK(mm_movie_view_draw(&view, &inside, 1, &services) == 1 && !strcmp(probe.effects, "RBP"));

    memset(&probe, 0, sizeof(probe));
    probe.pose = 1;
    view.text_frame = frame;
    CHECK(mm_movie_view_draw(&view, &overflow, 1, &services) == 1 && !strcmp(probe.effects, "MMRBTPL"));
    CHECK(view_draw_rect(&probe.requests[4].bounds, 8, 11, 45, 47));
    label = &probe.requests[6];
    CHECK(label->x == 4 && label->y == 4 && label->pose.dxr == 1 && label->pose.dyr == -1 && label->pose.dzr == -32768L);

    for (n = 1; n <= 7; ++n)
    {
        memset(&probe, 0, sizeof(probe));
        probe.pose = 1;
        probe.fail_at = n;
        CHECK(mm_movie_view_draw(&view, &overflow, 1, &services) == -9 && probe.count == n);
    }
    return 0;
}

typedef struct ToolSwitchProbe
{
    MMMovieViewState view;
    char calls[16];
    int count, fail_at, actor, text, actor_template, original_scene, new_scene;
    int have_actor, have_text, have_template, change_scene, restore_timing, format_result;
    int notified_text_mode;
    long notified_tool, requested_tool;
    void *scene, *selected_scene, *selected;
} ToolSwitchProbe;

static int tool_switch_call(void *context, MMMovieToolOperation operation, MMMovieToolRequest *request)
{
    static const char marks[] = "FSTMUERHIABPC";
    ToolSwitchProbe *probe = context;
    if (probe->count + 1 >= (int)sizeof(probe->calls))
        return -1;
    probe->calls[probe->count++] = marks[operation];
    probe->calls[probe->count] = 0;
    if (probe->count == probe->fail_at)
        return -62;
    switch (operation)
    {
    case MM_MOVIE_TOOL_FIND_SCENE:
        request->scene = probe->scene;
        break;
    case MM_MOVIE_TOOL_READ_SELECTION:
        request->actor = probe->have_actor ? &probe->actor : NULL;
        request->text = probe->have_text ? &probe->text : NULL;
        break;
    case MM_MOVIE_TOOL_READ_TEMPLATE:
        request->actor_template = probe->have_template ? &probe->actor_template : NULL;
        break;
    case MM_MOVIE_TOOL_END_TIMING:
        if (probe->change_scene)
            probe->scene = &probe->new_scene;
        break;
    case MM_MOVIE_TOOL_RESTORE_TIMING:
        return probe->restore_timing;
    case MM_MOVIE_TOOL_RESELECT_ACTOR:
    case MM_MOVIE_TOOL_RESELECT_TEXT:
        probe->selected_scene = request->scene;
        probe->selected = operation == MM_MOVIE_TOOL_RESELECT_ACTOR ? request->actor : request->text;
        probe->notified_tool = probe->view.tool;
        probe->notified_text_mode = probe->view.text_mode;
        break;
    case MM_MOVIE_TOOL_SET_TEXT_FORMAT:
        probe->selected = request->text;
        probe->requested_tool = request->tool;
        probe->notified_tool = probe->view.tool;
        probe->notified_text_mode = probe->view.text_mode;
        return probe->format_result;
    default:
        break;
    }
    return 1;
}

static void tool_switch_setup(ToolSwitchProbe *probe, long previous)
{
    memset(probe, 0, sizeof(*probe));
    probe->scene = &probe->original_scene;
    probe->have_actor = probe->have_text = probe->have_template = 1;
    probe->view.tool = previous;
    probe->view.mouse_down_seen = 1;
}

static int view_tool_switch(void)
{
    static const long formats[] = {
        MM_MOVIE_TOOL_TEXT_COLOR, MM_MOVIE_TOOL_TEXT_FONT, MM_MOVIE_TOOL_TEXT_STYLE, MM_MOVIE_TOOL_TEXT_SIZE
    };
    static const char timing[] = "FSTERHIFB";
    ToolSwitchProbe probe;
    MMMovieToolServices services;
    unsigned i;
    int fault;
    services.context = &probe;
    services.call = tool_switch_call;

    tool_switch_setup(&probe, MM_MOVIE_TOOL_COMPOSE);
    CHECK(mm_movie_view_set_tool(&probe.view, MM_MOVIE_TOOL_TEXT_MOVE, &services) == 1);
    CHECK(!strcmp(probe.calls, "FSTFB") && probe.view.text_mode && probe.view.tool == MM_MOVIE_TOOL_TEXT_MOVE);
    CHECK(probe.notified_tool == MM_MOVIE_TOOL_COMPOSE && probe.notified_text_mode);
    CHECK(probe.selected_scene == &probe.original_scene && probe.selected == &probe.text);
    CHECK(probe.view.tool_template == &probe.actor_template);

    tool_switch_setup(&probe, MM_MOVIE_TOOL_TEXT_STORY);
    CHECK(mm_movie_view_set_tool(&probe.view, MM_MOVIE_TOOL_TEXT_CREDIT, &services) == 1);
    CHECK(!strcmp(probe.calls, "FST") && probe.view.text_mode && !probe.selected);
    for (i = 0; i < sizeof(formats) / sizeof(formats[0]); ++i)
    {
        tool_switch_setup(&probe, MM_MOVIE_TOOL_TEXT_MOVE);
        probe.format_result = i != 0;
        CHECK(mm_movie_view_set_tool(&probe.view, formats[i], &services) == 1);
        CHECK(!strcmp(probe.calls, "FSTPC") && probe.view.tool == formats[i] && probe.requested_tool == formats[i]);
        CHECK(probe.selected == &probe.text && probe.notified_tool == MM_MOVIE_TOOL_TEXT_MOVE &&
              probe.notified_text_mode);
    }
    tool_switch_setup(&probe, MM_MOVIE_TOOL_TEXT_MOVE);
    probe.have_text = 0;
    CHECK(mm_movie_view_set_tool(&probe.view, MM_MOVIE_TOOL_TEXT_SIZE, &services) == 1);
    CHECK(!strcmp(probe.calls, "FSTFB") && !probe.selected && probe.selected_scene == &probe.original_scene);
    tool_switch_setup(&probe, MM_MOVIE_TOOL_COMPOSE);
    CHECK(mm_movie_view_set_tool(&probe.view, MM_MOVIE_TOOL_TEXT_SIZE, &services) == 1);
    CHECK(!strcmp(probe.calls, "FSTFB") && probe.selected == &probe.text);

    tool_switch_setup(&probe, MM_MOVIE_TOOL_TEXT_MOVE);
    probe.view.text_mode = 1;
    CHECK(mm_movie_view_set_tool(&probe.view, MM_MOVIE_TOOL_COPY_OBJECT, &services) == 1);
    CHECK(!strcmp(probe.calls, "FST") && probe.view.text_mode && probe.view.mouse_down_seen);
    probe.count = 0;
    CHECK(mm_movie_view_set_tool(&probe.view, MM_MOVIE_TOOL_SOONER_LATER, &services) == 1);
    CHECK(!strcmp(probe.calls, "FSTFA") && !probe.view.text_mode && !probe.view.mouse_down_seen);
    CHECK(probe.selected == &probe.actor && probe.notified_tool == MM_MOVIE_TOOL_COPY_OBJECT);
    probe.count = 0;
    probe.view.mouse_down_seen = 1;
    CHECK(mm_movie_view_set_tool(&probe.view, MM_MOVIE_TOOL_SOONER_LATER, &services) == 1);
    CHECK(!strcmp(probe.calls, "FST") && !probe.view.mouse_down_seen);

    tool_switch_setup(&probe, MM_MOVIE_TOOL_SOONER_LATER);
    probe.change_scene = probe.restore_timing = 1;
    CHECK(mm_movie_view_set_tool(&probe.view, MM_MOVIE_TOOL_TEXT_MOVE, &services) == 1);
    CHECK(!strcmp(probe.calls, timing) && probe.selected_scene == &probe.new_scene && probe.selected == &probe.text);
    for (fault = 1; fault <= (int)strlen(timing); ++fault)
    {
        tool_switch_setup(&probe, MM_MOVIE_TOOL_SOONER_LATER);
        probe.restore_timing = 1;
        probe.fail_at = fault;
        CHECK(mm_movie_view_set_tool(&probe.view, MM_MOVIE_TOOL_TEXT_MOVE, &services) == -62);
        CHECK(probe.count == fault && !memcmp(probe.calls, timing, fault));
        CHECK(probe.view.tool == MM_MOVIE_TOOL_SOONER_LATER && probe.view.text_mode == (fault >= 8));
    }
    tool_switch_setup(&probe, MM_MOVIE_TOOL_SOONER_LATER);
    CHECK(mm_movie_view_set_tool(&probe.view, MM_MOVIE_TOOL_COMPOSE, &services) == 1);
    CHECK(!strcmp(probe.calls, "FSTER") && !probe.view.text_mode && probe.view.mouse_down_seen);
    tool_switch_setup(&probe, MM_MOVIE_TOOL_SOONER_LATER);
    probe.have_actor = 0;
    probe.view.tool_template = &probe.actor_template;
    CHECK(mm_movie_view_set_tool(&probe.view, MM_MOVIE_TOOL_COMPOSE, &services) == 1);
    CHECK(!strcmp(probe.calls, "FSE") && probe.view.tool_template == &probe.actor_template);
    probe.scene = NULL;
    probe.count = 0;
    CHECK(mm_movie_view_set_tool(&probe.view, MM_MOVIE_TOOL_TEXT_MOVE, &services) == 1);
    CHECK(!strcmp(probe.calls, "FF") && !probe.view.tool_template && probe.view.text_mode);

    tool_switch_setup(&probe, MM_MOVIE_TOOL_UNDO);
    probe.have_template = 0;
    CHECK(mm_movie_view_set_tool(&probe.view, MM_MOVIE_TOOL_COMPOSE, &services) == 1);
    CHECK(!strcmp(probe.calls, "FSTMUFA") && !probe.view.tool_template && probe.selected == &probe.actor);
    probe.count = 0;
    CHECK(mm_movie_view_set_tool(&probe.view, MM_MOVIE_TOOL_UNDO, &services) == 1);
    CHECK(!strcmp(probe.calls, "FSTMU") && probe.view.tool == MM_MOVIE_TOOL_UNDO && !probe.view.text_mode);
    return 0;
}

typedef struct HoverProbe
{
    MMMovieViewState view;
    char calls[16];
    int count, fail_at, have_scene, playing, first_actor, second_actor, clipboard;
    int clipboard_present, route_only, held, released, release_status;
    int invalid_sound, pause_type, scene_wait, replay_notice;
    MMI32 scene_volume;
    MMU32 scene_sound_offset;
    void *hit, *replayed_actor;
    long x, y, cursor;
} HoverProbe;

static int hover_probe_record(HoverProbe *probe, char mark)
{
    if (probe->count + 1 >= (int)sizeof(probe->calls))
        return -1;
    probe->calls[probe->count++] = mark;
    probe->calls[probe->count] = 0;
    return probe->count == probe->fail_at ? -85 : 1;
}

static int hover_probe_call(void *context, MMMovieHoverOperation operation, MMMovieHoverRequest *request)
{
    static const char marks[] = "SPHCBODXAYU";
    HoverProbe *probe = context;
    int status = hover_probe_record(probe, marks[operation]);
    if (status < 0)
        return status;
    switch (operation)
    {
    case MM_MOVIE_HOVER_HAS_SCENE:
        return probe->have_scene;
    case MM_MOVIE_HOVER_IS_PLAYING:
        return probe->playing;
    case MM_MOVIE_HOVER_HIT_ACTOR:
        probe->x = request->x;
        probe->y = request->y;
        request->actor = probe->hit;
        break;
    case MM_MOVIE_HOVER_CURSOR:
        probe->cursor = request->cursor;
        break;
    case MM_MOVIE_HOVER_CLIPBOARD:
        if (!probe->clipboard_present)
            return 0;
        request->document = &probe->clipboard;
        ++probe->held;
        break;
    case MM_MOVIE_HOVER_ROUTE_ONLY:
        return request->document == &probe->clipboard && probe->held ? probe->route_only : -1;
    case MM_MOVIE_HOVER_RELEASE_CLIPBOARD:
        if (request->document != &probe->clipboard || !probe->held)
            return -1;
        --probe->held;
        ++probe->released;
        return probe->release_status;
    case MM_MOVIE_HOVER_REPLAY_ACTOR:
        probe->replayed_actor = request->actor;
        return 0;
    default:
        break;
    }
    return 1;
}

static void hover_probe_sound(void *context, MMSceneSound *sound, MMU32 offset)
{
    HoverProbe *probe = context;
    probe->scene_volume = sound->vlm;
    probe->scene_sound_offset = offset;
}

static void hover_probe_pause(void *context, int reason)
{
    ((HoverProbe *)context)->pause_type = reason;
}

static void hover_probe_notice(void *context, int notice, int value)
{
    (void)value;
    ((HoverProbe *)context)->replay_notice = notice;
}

static int hover_probe_scene(void *context, MMSceneRuntimeApply apply, void *request)
{
    HoverProbe *probe = context;
    MMSceneOwner scene = {0};
    MMPlaybackState playback = {0};
    MMSceneRuntimeServices runtime = {0};
    MMSceneTrackEvent event = {0};
    MMSceneTrack *track = &scene.tracks[MM_SCENE_FRAMES];
    MMSceneSound sound = {42, 2, 0, 0};
    MMI32 pause[2] = {MM_PLAYBACK_WAIT_CLICK, 8};
    int status = hover_probe_record(probe, 'F');
    if (status < 0)
        return status;

    if (!mm_scene_track_init(track, NULL, 0))
        return -1;
    event.frame = scene.data.currentFrame = 4;
    event.kind = MM_SCENE_PAUSE;
    status = mm_scene_track_insert(track, 0, sizeof(pause), pause, &event);
    event.kind = MM_SCENE_PLAY_SOUND;
    if (status && mm_scene_track_insert(track, 1, sizeof(sound) - probe->invalid_sound, &sound, &event))
    {
        scene.runtime.next_event = 2;
        runtime.context = runtime.events.context = probe;
        runtime.events.owner = &scene;
        runtime.events.playback = &playback;
        runtime.events.pause_type = hover_probe_pause;
        runtime.events.play_sound = hover_probe_sound;
        runtime.notice = hover_probe_notice;
        status = apply(request, &runtime);
        probe->scene_wait = playback.wait;
    }
    else
        status = -1;
    mm_scene_track_dispose(track);
    return status;
}

static void hover_setup(HoverProbe *probe, long tool)
{
    memset(probe, 0, sizeof(*probe));
    probe->have_scene = 1;
    probe->hit = &probe->first_actor;
    probe->cursor = -1;
    probe->release_status = 1;
    probe->view.tool = tool;
    probe->view.tool_tag.sid = MM_MOVIE_VIEW_NO_TOOL_TAG;
}

static int hover_cursors(void)
{
    HoverProbe probe;
    MMMovieHoverInput input = {-17, 259, 0};
    MMMovieHoverServices services;
    services.context = &probe;
    services.call = hover_probe_call;
    services.with_scene = hover_probe_scene;

    hover_setup(&probe, MM_MOVIE_TOOL_LISTENER);
    probe.have_scene = 0;
    probe.view.listener_over_scene = 1;
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == 1);
    CHECK(!strcmp(probe.calls, "SC") && probe.cursor == MM_MOVIE_TOOL_DEFAULT && probe.view.listener_over_scene);
    hover_setup(&probe, MM_MOVIE_TOOL_PLACE);
    probe.playing = 1;
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == 1);
    CHECK(!strcmp(probe.calls, "SPC") && probe.cursor == MM_MOVIE_TOOL_DEFAULT);
    hover_setup(&probe, MM_MOVIE_TOOL_PLACE);
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == 0 && !strcmp(probe.calls, "SP"));
    hover_setup(&probe, MM_MOVIE_TOOL_UNDO);
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == 1 && !strcmp(probe.calls, "SPU"));
    CHECK(probe.cursor == -1);

    hover_setup(&probe, MM_MOVIE_TOOL_CHOP_SCENE);
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == 1);
    CHECK(!strcmp(probe.calls, "SPC") && probe.cursor == MM_MOVIE_TOOL_CHOP_SCENE);
    hover_setup(&probe, MM_MOVIE_TOOL_TEXT_COLOR);
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == 1);
    CHECK(!strcmp(probe.calls, "SPC") && probe.cursor == MM_MOVIE_TOOL_DEFAULT);
    hover_setup(&probe, MM_MOVIE_TOOL_MATCHER);
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == 1 && probe.cursor == MM_MOVIE_TOOL_DEFAULT);
    probe.view.tool_tag.sid = 7;
    probe.count = 0;
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == 1);
    CHECK(!strcmp(probe.calls, "SPC") && probe.cursor == MM_MOVIE_TOOL_MATCHER);

    hover_setup(&probe, MM_MOVIE_TOOL_COMPOSE);
    probe.hit = NULL;
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == 1);
    CHECK(!strcmp(probe.calls, "SPHC") && probe.cursor == MM_MOVIE_TOOL_DEFAULT);
    CHECK(probe.x == input.x && probe.y == input.y);
    probe.count = 0;
    probe.hit = &probe.first_actor;
    input.modifiers = MM_MOVIE_HOVER_COMMAND | MM_MOVIE_HOVER_SHIFT;
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == 1);
    CHECK(!strcmp(probe.calls, "SPHC") && probe.cursor == MM_MOVIE_TOOL_TWEAK);
    input.modifiers = MM_MOVIE_HOVER_SHIFT;
    probe.count = 0;
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == 1);
    CHECK(!strcmp(probe.calls, "SPHC") && probe.cursor == MM_MOVIE_TOOL_COMPOSE_ALL);

    hover_setup(&probe, MM_MOVIE_TOOL_SOONER_LATER);
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == 1);
    CHECK(!strcmp(probe.calls, "SPHC") && probe.cursor == MM_MOVIE_TOOL_SOONER_LATER);
    probe.count = 0;
    probe.view.mouse_down_seen = 1;
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == 1);
    CHECK(!strcmp(probe.calls, "SPHC") && probe.cursor == MM_MOVIE_TOOL_COMPOSE);
    return 0;
}

static int hover_clipboard(void)
{
    HoverProbe probe;
    MMMovieHoverInput input = {0};
    MMMovieHoverServices services;
    int fault;
    services.context = &probe;
    services.call = hover_probe_call;
    services.with_scene = hover_probe_scene;

    hover_setup(&probe, MM_MOVIE_TOOL_PASTE_OBJECT);
    probe.view.text_mode = 1;
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == 1);
    CHECK(!strcmp(probe.calls, "SPC") && probe.cursor == MM_MOVIE_TOOL_DEFAULT);
    hover_setup(&probe, MM_MOVIE_TOOL_PASTE_OBJECT);
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == 1);
    CHECK(!strcmp(probe.calls, "SPHBC") && probe.cursor == MM_MOVIE_TOOL_PASTE_OBJECT && !probe.released);
    hover_setup(&probe, MM_MOVIE_TOOL_PASTE_OBJECT);
    probe.clipboard_present = probe.route_only = 1;
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == 1);
    CHECK(!strcmp(probe.calls, "SPHBOCD") && probe.cursor == MM_MOVIE_TOOL_PASTE_ROUTE);
    CHECK(!probe.held && probe.released == 1);
    hover_setup(&probe, MM_MOVIE_TOOL_PASTE_OBJECT);
    probe.clipboard_present = 1;
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == 1);
    CHECK(!strcmp(probe.calls, "SPHBOCD") && probe.cursor == MM_MOVIE_TOOL_PASTE_OBJECT && !probe.held);
    for (fault = 5; fault <= 6; ++fault)
    {
        hover_setup(&probe, MM_MOVIE_TOOL_PASTE_OBJECT);
        probe.clipboard_present = 1;
        probe.fail_at = fault;
        probe.release_status = -19;
        CHECK(mm_movie_view_hover(&probe.view, &input, &services) == -85);
        CHECK(probe.count == fault + 1 && probe.calls[fault] == 'D' && !probe.held && probe.released == 1);
    }
    return 0;
}

static int hover_listener(void)
{
    HoverProbe probe;
    MMMovieHoverInput input = {0};
    MMMovieHoverServices services;
    services.context = &probe;
    services.call = hover_probe_call;
    services.with_scene = hover_probe_scene;

    hover_setup(&probe, MM_MOVIE_TOOL_LISTENER);
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == 1);
    CHECK(!strcmp(probe.calls, "SPCHXAY") && probe.cursor == MM_MOVIE_TOOL_LISTENER);
    CHECK(probe.view.listener_actor == &probe.first_actor && probe.replayed_actor == &probe.first_actor);
    probe.count = 0;
    CHECK(mm_movie_view_roll_off(&probe.view, &services) == 0 && !probe.count);
    CHECK(probe.view.listener_actor == &probe.first_actor && !probe.view.listener_over_scene);
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == 1 && !strcmp(probe.calls, "SPCH"));
    probe.count = 0;
    probe.hit = &probe.second_actor;
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == 1 && !strcmp(probe.calls, "SPCHXAY"));
    CHECK(probe.view.listener_actor == &probe.second_actor && probe.replayed_actor == &probe.second_actor);
    probe.count = 0;
    probe.hit = NULL;
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == 1 && !strcmp(probe.calls, "SPCHXFY"));
    CHECK(probe.scene_volume == 42 && !probe.scene_sound_offset &&
          probe.pause_type == MM_PLAYBACK_WAIT_CLICK && probe.scene_wait == MM_PLAYBACK_WAIT_NONE);
    CHECK(!probe.view.listener_actor && probe.view.listener_over_scene);
    probe.count = 0;
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == 1 && !strcmp(probe.calls, "SPCH"));
    probe.count = 0;
    CHECK(mm_movie_view_roll_off(&probe.view, &services) == 0 && !strcmp(probe.calls, "X"));
    CHECK(!probe.view.listener_over_scene);
    probe.count = 0;
    probe.view.listener_over_scene = 1;
    probe.view.tool = MM_MOVIE_TOOL_COMPOSE;
    CHECK(mm_movie_view_roll_off(&probe.view, &services) == 0 && !probe.count && !probe.view.listener_over_scene);

    hover_setup(&probe, MM_MOVIE_TOOL_LISTENER);
    probe.view.listener_actor = &probe.first_actor;
    probe.hit = NULL;
    probe.fail_at = 5;
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == -85);
    CHECK(!strcmp(probe.calls, "SPCHX") && probe.view.listener_over_scene);
    CHECK(probe.view.listener_actor == &probe.first_actor);

    hover_setup(&probe, MM_MOVIE_TOOL_LISTENER);
    probe.hit = NULL;
    probe.fail_at = 6;
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == -85);
    CHECK(!strcmp(probe.calls, "SPCHXF") && probe.view.listener_over_scene && !probe.scene_volume);

    hover_setup(&probe, MM_MOVIE_TOOL_LISTENER);
    probe.hit = NULL;
    probe.invalid_sound = 1;
    CHECK(mm_movie_view_hover(&probe.view, &input, &services) == 1);
    CHECK(!strcmp(probe.calls, "SPCHXFY") && probe.view.listener_over_scene && !probe.scene_volume);
    CHECK(probe.replay_notice == MM_SCENE_GOTO_FAILURE);
    return 0;
}

typedef struct ObjectQueryProbe
{
    int object, other, found, visible, hit_at, picks;
    int calls, observed, fail_at;
    MMI32 x, y, id;
} ObjectQueryProbe;

static int object_query_probe(void *context, MMMovieObjectQueryEffect effect, MMMovieObjectQueryRequest *request)
{
    static const MMPixelRect bounds = {70, 55, 111, 95};
    ObjectQueryProbe *probe = context;
    ++probe->calls;
    probe->observed |= 1 << effect;
    if (probe->calls == probe->fail_at)
        return -79;
    switch (effect)
    {
    case MM_MOVIE_QUERY_FIND_ACTOR:
    case MM_MOVIE_QUERY_FIND_TEXT:
        probe->id = request->id;
        request->object = probe->found ? &probe->object : NULL;
        break;
    case MM_MOVIE_QUERY_ACTOR_GEOMETRY:
    case MM_MOVIE_QUERY_TEXT_ORIGIN:
        if (request->object != &probe->object)
            return -80;
        request->x = probe->x;
        request->y = probe->y;
        request->bounds = bounds;
        return probe->visible;
    case MM_MOVIE_QUERY_PICK_ACTOR:
        if (request->object != &probe->object)
            return -80;
        ++probe->picks;
        request->picked = probe->picks == probe->hit_at ? &probe->object : &probe->other;
        break;
    }
    return 1;
}

static int movie_object_queries(void)
{
    ObjectQueryProbe probe = {0};
    MMMovieObjectQueryServices services;
    MMI32 result;
    int actor, fault;
    services.context = &probe;
    services.call = object_query_probe;
    CHECK(mm_movie_query_object(1, 0, 5, 0, NULL, &result) == 0 && result == 0);
    CHECK(mm_movie_query_object(1, 1, 5, 0, NULL, &result) == 0 && result == -1);
    for (actor = 0; actor < 2; ++actor)
    {
        int find = actor ? MM_MOVIE_QUERY_FIND_ACTOR : MM_MOVIE_QUERY_FIND_TEXT;
        int geometry = actor ? MM_MOVIE_QUERY_ACTOR_GEOMETRY : MM_MOVIE_QUERY_TEXT_ORIGIN;
        memset(&probe, 0, sizeof(probe));
        CHECK(mm_movie_query_object(actor, 0, 5, 0, &services, &result) == 0 && result == 0);
        CHECK(mm_movie_query_object(actor, 1, 5, 0, &services, &result) == 0 && result == -1);
        CHECK(probe.observed == 1 << find && probe.calls == 2 && probe.id == 5);
        probe.found = 1;
        CHECK(mm_movie_query_object(actor, 0, 7, 0, &services, &result) == 1 && result == 1);
        CHECK(probe.observed == 1 << find && probe.calls == 3 && probe.id == 7);
        CHECK(mm_movie_query_object(actor, 1, 7, 0, &services, &result) == 0 && result == -1);
        CHECK(probe.observed == ((1 << find) | (1 << geometry)) && probe.calls == 5 && !probe.picks);
        probe.visible = 1;
        probe.x = 91;
        probe.y = 64;
        probe.hit_at = 1;
        CHECK(mm_movie_query_object(actor, 1, 7, 0, &services, &result) == 1 && result == 0x005b0040);
        CHECK(probe.calls == 7 + actor && probe.picks == actor);
    }

    probe.picks = 0;
    probe.hit_at = 3;
    CHECK(mm_movie_query_object(1, 1, 7, 0x12345678UL, &services, &result) == 1 && probe.picks == 3);
    CHECK(result == 0x005e0016);
    probe.picks = 0;
    probe.hit_at = 1001;
    CHECK(mm_movie_query_object(1, 1, 7, 0, &services, &result) == 0 && result == -1 && probe.picks == 1001);
    probe.x = -2;
    probe.y = 20;
    CHECK(mm_movie_query_object(0, 1, 7, 0, &services, &result) == 1 && result == -131052L);
    probe.y = -2;
    CHECK(mm_movie_query_object(0, 1, 7, 0, &services, &result) == 1 && result == -2);
    for (fault = 1; fault <= 4; ++fault)
    {
        probe.calls = probe.picks = 0;
        probe.fail_at = fault;
        CHECK(mm_movie_query_object(1, 1, 7, 0, &services, &result) == -79);
        CHECK(result == -1 && probe.calls == fault);
    }
    return 0;
}

typedef struct KeyRepeatProbe
{
    char calls[16];
    unsigned count, fail;
    MMU32 settings[2];
    int filtered;
} KeyRepeatProbe;

static int key_repeat_probe_call(KeyRepeatProbe *probe, char effect)
{
    unsigned attempt = 1u << probe->count;
    probe->calls[probe->count++] = effect;
    probe->calls[probe->count] = '\0';
    return !(probe->fail & attempt);
}

static void key_repeat_probe_filter(void *context, int slow)
{
    KeyRepeatProbe *probe = context;
    key_repeat_probe_call(probe, slow ? '+' : '-');
    probe->filtered = slow;
}

static int key_repeat_probe_read(void *context, MMMovieKeyRepeatSetting setting, MMU32 *value)
{
    KeyRepeatProbe *probe = context;
    if (!key_repeat_probe_call(probe, "ds"[setting]))
        return 0;
    *value = probe->settings[setting];
    return 1;
}

static int key_repeat_probe_write(void *context, MMMovieKeyRepeatSetting setting, MMU32 value)
{
    KeyRepeatProbe *probe = context;
    if (!key_repeat_probe_call(probe, "DS"[setting]))
        return 0;
    probe->settings[setting] = value;
    return 1;
}

static int view_key_repeat(void)
{
    KeyRepeatProbe probe = {0};
    MMMovieKeyRepeat state = {0};
    MMMovieKeyRepeatServices filter = {NULL, key_repeat_probe_filter, NULL, NULL, 0, 0};
    MMMovieKeyRepeatServices system = {NULL, NULL, key_repeat_probe_read, key_repeat_probe_write, 3, 0};
    unsigned fault;

    filter.context = system.context = &probe;
    CHECK(mm_movie_key_repeat_set(NULL, 1, 1, &filter) && !probe.count && !probe.filtered);
    CHECK(mm_movie_key_repeat_set(NULL, 1, 0, &filter) && probe.filtered);
    probe.filtered = 0; /* Native capture can reset the filter. */
    CHECK(mm_movie_key_repeat_set(NULL, 1, 0, &filter) && probe.filtered);
    CHECK(mm_movie_key_repeat_set(NULL, 0, 1, &filter) && !probe.filtered);
    CHECK(mm_movie_key_repeat_set(NULL, 0, 0, &filter) && !strcmp(probe.calls, "++--"));

    probe.count = 0;
    probe.settings[MM_MOVIE_KEY_REPEAT_DELAY] = 1;
    probe.settings[MM_MOVIE_KEY_REPEAT_SPEED] = 12;
    CHECK(mm_movie_key_repeat_set(&state, 1, 1, &system) && !probe.count);
    CHECK(mm_movie_key_repeat_set(&state, 0, 0, &system) && !probe.count);
    CHECK(mm_movie_key_repeat_set(&state, 1, 0, &system));
    CHECK(probe.settings[0] == 3 && probe.settings[1] == 0);
    CHECK(mm_movie_key_repeat_set(&state, 1, 0, &system) && !strcmp(probe.calls, "dsDS"));
    CHECK(mm_movie_key_repeat_set(&state, 0, 1, &system));
    CHECK(mm_movie_key_repeat_set(&state, 0, 0, &system) && !strcmp(probe.calls, "dsDSDS"));
    CHECK(probe.settings[0] == 1 && probe.settings[1] == 12);

    for (fault = 0; fault < 4; ++fault)
    {
        static const char *const expected[] = {"d", "ds", "dsD", "dsDSD"};
        probe.count = 0;
        probe.fail = 1u << fault;
        CHECK(!mm_movie_key_repeat_set(&state, 1, 0, &system));
        CHECK(mm_movie_key_repeat_set(&state, 0, 0, &system));
        CHECK(!strcmp(probe.calls, expected[fault]));
        CHECK(probe.settings[0] == 1 && probe.settings[1] == 12);
    }
    probe.count = 0;
    probe.fail = (1u << 3) | (1u << 4);
    CHECK(!mm_movie_key_repeat_set(&state, 1, 0, &system) && state.restore_delay && !state.restore_speed);
    CHECK(probe.settings[0] == 3 && probe.settings[1] == 12);
    CHECK(mm_movie_key_repeat_set(&state, 0, 0, &system) && !strcmp(probe.calls, "dsDSDD"));
    CHECK(probe.settings[0] == 1 && probe.settings[1] == 12);

    probe.count = 0;
    probe.fail = (1u << 3) | (1u << 4) | (1u << 5);
    CHECK(!mm_movie_key_repeat_set(&state, 1, 0, &system));
    CHECK(!mm_movie_key_repeat_set(&state, 1, 0, &system) && !strcmp(probe.calls, "dsDSDD"));
    CHECK(mm_movie_key_repeat_set(&state, 1, 0, &system) && !strcmp(probe.calls, "dsDSDDDdsDS"));
    CHECK(mm_movie_key_repeat_set(&state, 0, 0, &system));
    CHECK(probe.settings[0] == 1 && probe.settings[1] == 12);

    for (fault = 0; fault < 2; ++fault)
    {
        probe.count = 0;
        probe.fail = 1u << (4 + fault);
        CHECK(mm_movie_key_repeat_set(&state, 1, 0, &system));
        CHECK(!mm_movie_key_repeat_set(&state, 0, 0, &system) && !strcmp(probe.calls, "dsDSDS"));
        CHECK(probe.settings[0] == (fault ? 1u : 3u) && probe.settings[1] == (fault ? 0u : 12u));
        CHECK(mm_movie_key_repeat_set(&state, 0, 0, &system));
        CHECK(!strcmp(probe.calls, fault ? "dsDSDSS" : "dsDSDSD"));
        CHECK(probe.settings[0] == 1 && probe.settings[1] == 12);
    }
    return 0;
}

typedef struct TrackProbe
{
    MMMovieViewState view;
    char calls[16];
    int count, fail_at, captured, finish_up;
} TrackProbe;

static int track_probe_call(void *context, MMMovieTrackOperation operation)
{
    static const char trace[] = "FSCQLKDGUBEVPK";
    TrackProbe *probe = context;
    probe->calls[probe->count++] = trace[operation];
    probe->calls[probe->count] = '\0';
    if (probe->count == probe->fail_at)
        return -87;
    switch (operation)
    {
    case MM_MOVIE_TRACK_EXPECT_FREE: return probe->captured ? -88 : 1;
    case MM_MOVIE_TRACK_EXPECT_SELF: return probe->captured ? 1 : -88;
    case MM_MOVIE_TRACK_CAPTURE: probe->captured = 1; break;
    case MM_MOVIE_TRACK_DOWN: probe->view.mouse_down_seen = 1; break;
    case MM_MOVIE_TRACK_UP: return probe->finish_up;
    case MM_MOVIE_TRACK_RELEASE:
        probe->captured = 0;
        break;
    default: break;
    }
    return 1;
}

static int view_track_mouse(void)
{
    TrackProbe probe = {0};
    MMMovieTrackServices services;
    const char *release = "SGUBEVP";
    int fault;
    services.context = &probe;
    services.call = track_probe_call;

    probe.view.mouse_down_seen = 1;
    probe.finish_up = 1;
    CHECK(mm_movie_view_track_mouse(&probe.view, 1, 1, &services) == 1);
    CHECK(!strcmp(probe.calls, "FCD") && probe.captured);
    probe.count = 0;
    CHECK(mm_movie_view_track_mouse(&probe.view, 0, 1, &services) == 1);
    CHECK(!strcmp(probe.calls, "SG") && probe.captured);
    probe.count = 0;
    CHECK(mm_movie_view_track_mouse(&probe.view, 0, 0, &services) == 1);
    CHECK(!strcmp(probe.calls, release) && !probe.captured && probe.view.mouse_down_seen);
    probe.count = 0;
    CHECK(mm_movie_view_track_mouse(&probe.view, 1, 0, &services) == 1);
    CHECK(!strcmp(probe.calls, "FCDUBEVP") && !probe.captured);

    probe.count = 0;
    probe.finish_up = 0;
    probe.captured = 1;
    probe.view.mouse_down_seen = 0;
    CHECK(mm_movie_view_track_mouse(&probe.view, 0, 0, &services) == 1);
    CHECK(!strcmp(probe.calls, "SGU") && probe.captured && !probe.view.mouse_down_seen);
    probe.count = 0;
    CHECK(mm_movie_view_track_mouse(&probe.view, 0, 1, &services) == 1);
    CHECK(!strcmp(probe.calls, "SD") && probe.captured && probe.view.mouse_down_seen);
    probe.count = 0;
    CHECK(mm_movie_view_handoff_tracking(&services) == 1);
    CHECK(!strcmp(probe.calls, "EK") && !probe.captured);
    probe.count = 0;
    CHECK(mm_movie_view_track_mouse(&probe.view, 0, 1, &services) == -88);
    CHECK(!strcmp(probe.calls, "S"));
    probe.count = 0;
    probe.captured = 1;
    CHECK(mm_movie_view_track_mouse(&probe.view, 1, 1, &services) == -88);
    CHECK(!strcmp(probe.calls, "F"));
    for (fault = 1; fault <= (int)strlen(release); ++fault)
    {
        probe.count = 0;
        probe.fail_at = fault;
        probe.captured = probe.finish_up = 1;
        CHECK(mm_movie_view_track_mouse(&probe.view, 0, 0, &services) == -87);
        CHECK(probe.count == fault && !strncmp(probe.calls, release, fault));
    }
    return 0;
}

typedef struct PlaceProbe
{
    MMMovieViewState view;
    char calls[24];
    int count, selected, actor, actor_refs, roll_refs, captured, fail_at;
    int seen_at_clock, seen_at_release;
} PlaceProbe;

static int place_trace(PlaceProbe *probe, char event)
{
    probe->calls[probe->count++] = event;
    probe->calls[probe->count] = '\0';
    return probe->count == probe->fail_at ? -98 : 1;
}

static void place_retain(void *context, void *actor)
{
    PlaceProbe *probe = context;
    (void)actor;
    place_trace(probe, '+');
    ++probe->actor_refs;
}

static void place_release(void *context, void *actor)
{
    PlaceProbe *probe = context;
    (void)actor;
    place_trace(probe, '-');
    --probe->actor_refs;
}

static void place_remove_roll(void *context, void *actor)
{
    PlaceProbe *probe = context;
    (void)actor;
    place_trace(probe, 'M');
    --probe->roll_refs;
}

static void place_add_roll(void *context, void *actor)
{
    PlaceProbe *probe = context;
    (void)actor;
    place_trace(probe, 'B');
    ++probe->roll_refs;
}

static int place_probe_call(void *context, MMMoviePlacementOperation operation, MMMoviePlacementRequest *request)
{
    static const char trace[] = "LHSWTNU";
    PlaceProbe *probe = context;
    int status = place_trace(probe, trace[operation]);
    if (status < 0)
        return status;
    switch (operation)
    {
    case MM_MOVIE_PLACE_SELECTED_ACTOR: request->actor = probe->selected ? &probe->actor : NULL; break;
    case MM_MOVIE_PLACE_SET_TOOL: probe->view.tool = request->tool; break;
    default: break;
    }
    return 1;
}

static int place_probe_track(void *context, MMMovieTrackOperation operation)
{
    PlaceProbe *probe = context;
    int status;
    switch (operation)
    {
    case MM_MOVIE_TRACK_CAPTURE:
        status = place_trace(probe, 'C');
        if (status > 0)
            probe->captured = 1;
        return status;
    case MM_MOVIE_TRACK_CONFINE: return place_trace(probe, 'Q');
    case MM_MOVIE_TRACK_SAMPLE_CLOCK:
        probe->seen_at_clock = probe->view.mouse_down_seen;
        return place_trace(probe, 'K');
    case MM_MOVIE_TRACK_SLOW_KEYS: return place_trace(probe, 'Y');
    case MM_MOVIE_TRACK_RELEASE:
        status = place_trace(probe, 'E');
        probe->seen_at_release = probe->view.mouse_down_seen;
        if (status > 0)
            probe->captured = 0;
        return status;
    default: return -99;
    }
}

static int view_placement(void)
{
    PlaceProbe probe = {0};
    MMMovieTrackServices tracking;
    MMActorOwnerServices actors = {0};
    MMActorPlacementEditServices edit = {0};
    MMMoviePlacementServices services;
    MMActorTrackEdit entrance = {0};
    tracking.context = actors.context = edit.context = services.context = &probe;
    tracking.call = place_probe_track;
    actors.retain = place_retain;
    actors.release = place_release;
    edit.remove_roll = place_remove_roll;
    edit.add_roll = place_add_roll;
    services.tracking = &tracking;
    services.actors = &actors;
    services.edit = &edit;
    services.call = place_probe_call;

    mm_movie_view_init(&probe.view, 544, 306);
    CHECK(mm_movie_view_end_placement(&probe.view, &services) == 0 && !probe.count);
    CHECK(mm_movie_view_begin_placement(&probe.view, 1, NULL, &services) == 0);
    CHECK(!strcmp(probe.calls, "L") && probe.view.tool == MM_MOVIE_TOOL_COMPOSE && !probe.captured);

    probe.count = 0;
    probe.selected = probe.actor_refs = probe.roll_refs = probe.view.mouse_down_seen = 1;
    CHECK(mm_movie_view_begin_placement(&probe.view, 1, NULL, &services) == 1);
    CHECK(!strcmp(probe.calls, "LHWT+MNCQKY") && probe.view.tool == MM_MOVIE_TOOL_PLACE);
    CHECK(probe.view.placement.actor == &probe.actor && probe.view.placement.entire_scene);
    CHECK(probe.actor_refs == 2 && !probe.roll_refs && probe.captured && !probe.seen_at_clock);

    probe.count = 0;
    probe.view.mouse_down_seen = 1;
    CHECK(mm_movie_view_end_placement(&probe.view, &services) == 1);
    CHECK(!strcmp(probe.calls, "SWTB-UE") && probe.view.tool == MM_MOVIE_TOOL_COMPOSE);
    CHECK(!probe.view.placement.actor && probe.actor_refs == 1 && probe.roll_refs == 1);
    CHECK(!probe.captured && probe.seen_at_release && !probe.view.mouse_down_seen);

    CHECK(mm_actor_track_create(&entrance.before.track, NULL, 0, NULL));
    entrance.frame = 7;
    probe.count = 0;
    CHECK(mm_movie_view_begin_placement(&probe.view, 0, &entrance, &services) == 1);
    CHECK(!strcmp(probe.calls, "LHWT+NCQKY") && !probe.view.placement.entire_scene);
    CHECK(probe.view.placement.entrance.frame == 7 && probe.view.placement.entrance.before.track.events);
    CHECK(!entrance.before.track.events && probe.actor_refs == 2 && probe.roll_refs == 1);
    probe.count = 0;
    CHECK(mm_movie_view_end_placement(&probe.view, &services) == 1);
    CHECK(!strcmp(probe.calls, "SWT-UE") && probe.actor_refs == 1 && probe.roll_refs == 1);
    CHECK(!probe.view.placement.entrance.before.track.events && !probe.captured);

    probe.count = 0;
    probe.fail_at = 4;
    CHECK(mm_movie_view_begin_placement(&probe.view, 1, NULL, &services) == -98);
    CHECK(!strcmp(probe.calls, "LHWT") && !probe.view.placement.actor && !probe.captured);
    CHECK(probe.view.tool == MM_MOVIE_TOOL_COMPOSE && probe.actor_refs == 1 && probe.roll_refs == 1);
    return 0;
}

typedef struct PressProbe
{
    MMMovieViewState view;
    MMMovieSaveState save_state;
    MMMoviePressRequest last_request;
    MMMovieSoundPlacement placement;
    int calls[24];
    int count, playing, scene, hit, enabled, accepted, fail_at;
    int actor, actor_template, seen_at_sound, size_at_undo;
} PressProbe;

enum
{
    PRESS_EASEL_EDIT = -7, PRESS_CLEAR_HISTORY = -6, PRESS_NOTIFY_HISTORY = -5,
    PRESS_SOUND_EDIT = -4, PRESS_SLOW_KEYS = -3, PRESS_RELEASE = -2, PRESS_RESTORE_KEYS = -1
};

static int press_probe_track(void *context, MMMovieTrackOperation operation)
{
    PressProbe *probe = context;
    int note = PRESS_SLOW_KEYS;
    if (operation == MM_MOVIE_TRACK_RELEASE)
        note = PRESS_RELEASE;
    else if (operation == MM_MOVIE_TRACK_RESTORE_KEYS)
        note = PRESS_RESTORE_KEYS;
    probe->calls[probe->count++] = note;
    return 1;
}

static int press_probe_call(void *context, MMMoviePressOperation operation, MMMoviePressRequest *request)
{
    PressProbe *probe = context;
    probe->calls[probe->count++] = operation;
    if (probe->count == probe->fail_at)
        return -91;
    switch (operation)
    {
    case MM_MOVIE_PRESS_IS_PLAYING: return probe->playing;
    case MM_MOVIE_PRESS_HAS_SCENE: return probe->scene;
    case MM_MOVIE_PRESS_SOUNDS_ENABLED: return probe->enabled;
    case MM_MOVIE_PRESS_PICK_ACTOR:
        if (probe->hit)
        {
            request->actor = &probe->actor;
            request->part = 4;
        }
        break;
    case MM_MOVIE_PRESS_READ_TEMPLATE:
        request->actor_template = &probe->actor_template;
        break;
    case MM_MOVIE_PRESS_UI_SOUND:
    case MM_MOVIE_PRESS_PLAY_SOUND:
    case MM_MOVIE_PRESS_CLEAR_SOUND:
        probe->seen_at_sound = probe->view.mouse_down_seen;
        break;
    case MM_MOVIE_PRESS_CAPTURE_DRAG_UNDO:
        probe->size_at_undo = probe->view.drag.size_direction;
        break;
    case MM_MOVIE_PRESS_REMOVE_SCENE:
    case MM_MOVIE_PRESS_REMOVE_ACTOR:
    case MM_MOVIE_PRESS_CHOP_SCENE:
    case MM_MOVIE_PRESS_ACTOR_EASEL:
    case MM_MOVIE_PRESS_START_RECORDING:
        return probe->accepted;
    default: break;
    }
    probe->last_request = *request;
    return 1;
}

static void press_clear_history(void *context)
{
    PressProbe *probe = context;
    if (probe->save_state.autosaveDirty)
        probe->calls[probe->count++] = PRESS_CLEAR_HISTORY;
}

static void press_notify_history(void *context, int mode)
{
    PressProbe *probe = context;
    if (mode == MM_MOVIE_UNDO_DISABLED && probe->save_state.autosaveDirty)
        probe->calls[probe->count++] = PRESS_NOTIFY_HISTORY;
}

static int press_probe_edit(void *context, MMMovieEditApply apply, const void *request)
{
    PressProbe *probe = context;
    if (!request)
    {
        MMMovieEditServices edit = {0};
        MMMovieUndoServices undo = {0};
        probe->calls[probe->count++] = PRESS_EASEL_EDIT;
        if (probe->count == probe->fail_at)
            return -91;
        undo.context = probe;
        undo.clear = press_clear_history;
        undo.notify = press_notify_history;
        edit.save_state = &probe->save_state;
        edit.undo = &undo;
        return apply(NULL, &edit);
    }
    probe->calls[probe->count++] = PRESS_SOUND_EDIT;
    probe->placement = *(const MMMovieSoundPlacement *)request;
    if (probe->count == probe->fail_at || apply != mm_movie_edit_place_sound)
        return -91;
    return probe->accepted;
}

static void press_setup(PressProbe *probe, long tool)
{
    memset(probe, 0, sizeof(*probe));
    mm_movie_view_init(&probe->view, 544, 306);
    probe->view.tool = tool;
    probe->scene = probe->enabled = 1;
}

#define PRESS(op) MM_MOVIE_PRESS_##op
#define PRESS_GUARD PRESS_SLOW_KEYS, PRESS(RESET_SELECTION), PRESS(IS_PLAYING)
#define PRESS_PREP PRESS_GUARD, PRESS(HAS_SCENE)
#define PRESS_ACTOR PRESS_PREP, PRESS(PICK_ACTOR), PRESS(REMEMBER_POINTER)
#define PRESS_NO_ACTOR PRESS_PREP, PRESS(REMEMBER_POINTER)
#define PRESS_FINISH PRESS(SOUNDS_ENABLED), PRESS(PLAY_SOUND), PRESS(MARK_VIEWS)
#define EXPECT_PRESS(sequence) \
    CHECK(probe.count == (int)(sizeof(sequence) / sizeof(sequence[0])) && \
          !memcmp(probe.calls, sequence, sizeof(sequence)))

static int view_mouse_down(void)
{
    static const int playing[] = {PRESS_GUARD};
    static const int missing_scene[] = {PRESS_PREP};
    static const int place[] = {PRESS_NO_ACTOR, PRESS_FINISH};
    static const int resize[] = {PRESS_ACTOR, PRESS(HIDE_CURSOR), PRESS(CAPTURE_DRAG_UNDO), PRESS_FINISH};
    static const int compose[] = {PRESS_ACTOR, PRESS(HIDE_CURSOR), PRESS(CAPTURE_DRAG_UNDO), PRESS(UI_SOUND), PRESS_FINISH};
    static const int missed[] = {PRESS_ACTOR, PRESS(MARK_VIEWS)};
    static const int retime[] = {PRESS_ACTOR, PRESS(FREEZE_TIME), PRESS(HIGHLIGHT_ACTOR), PRESS(UI_SOUND), PRESS_FINISH};
    static const int listener[] = {PRESS_ACTOR, PRESS_RELEASE, PRESS_RESTORE_KEYS, PRESS(OPEN_LISTENER), PRESS_FINISH};
    static const int action[] = {PRESS_ACTOR, PRESS_RELEASE, PRESS_RESTORE_KEYS, PRESS(ACTOR_CLICKED),
                                 PRESS(SELECT_ACTOR), PRESS(READ_TEMPLATE), PRESS(OPEN_ACTION), PRESS_FINISH};
    static const int record_refused[] = {PRESS_ACTOR, PRESS(READ_TEMPLATE), PRESS(START_RECORDING), PRESS_FINISH};
    static const int unarmed[] = {PRESS_ACTOR, PRESS_FINISH};
    static const int scene_matcher[] = {PRESS_ACTOR, PRESS(BAD_SCENE_SOUND), PRESS_FINISH};
    static const int sound_edit[] = {PRESS_ACTOR, PRESS_SOUND_EDIT, PRESS_FINISH};
    static const int deleted[] = {PRESS_ACTOR, PRESS(REMOVE_SCENE), PRESS(UPDATE_ROLL_CALL), PRESS(SCENE_REMOVED),
                                  PRESS(INVALIDATE_BARS), PRESS(UI_SOUND), PRESS_FINISH};
    static const int chop_refused[] = {PRESS_NO_ACTOR, PRESS(CHOP_SCENE), PRESS_FINISH};
    static const int pasted[] = {PRESS_ACTOR, PRESS(CLIPBOARD), PRESS_FINISH};
    static const int costume[] = {PRESS_ACTOR, PRESS(COSTUME), PRESS_FINISH};
    static const int easel[] = {PRESS_ACTOR, PRESS(ACTOR_CLICKED), PRESS(ACTOR_EASEL), PRESS_EASEL_EDIT,
                                PRESS_CLEAR_HISTORY, PRESS_NOTIFY_HISTORY, PRESS_FINISH};
    static const int easel_cancelled[] = {PRESS_ACTOR, PRESS(ACTOR_CLICKED), PRESS(ACTOR_EASEL), PRESS_FINISH};
    static const int easel_failed[] = {PRESS_ACTOR, PRESS(ACTOR_CLICKED), PRESS(ACTOR_EASEL), PRESS_EASEL_EDIT};
    static const int normalize[] = {PRESS_ACTOR, PRESS(UI_SOUND), PRESS(NORMALIZE_SIZE), PRESS_FINISH};
    static const int text[] = {PRESS_NO_ACTOR, PRESS(DESELECT_TEXT), PRESS(SOUNDS_ENABLED), PRESS(CLEAR_SOUND),
                               PRESS(MARK_VIEWS)};
    PressProbe probe;
    const MMTag sound_tag = {6, NULL, MM_SOUND_CHUNK, 115};
    MMMoviePressInput input = {100, -20, MM_RECORD_GESTURE_COMMAND | MM_RECORD_GESTURE_SHIFT};
    MMMovieTrackServices tracking;
    MMMoviePressServices services;
    int fault;
    tracking.context = services.context = &probe;
    tracking.call = press_probe_track;
    services.tracking = &tracking;
    services.call = press_probe_call;
    services.with_edit = press_probe_edit;

    press_setup(&probe, MM_MOVIE_TOOL_COMPOSE);
    probe.playing = 1;
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == 0 && !probe.view.mouse_down_seen);
    EXPECT_PRESS(playing);
    probe.count = probe.playing = probe.scene = 0;
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == 0 && !probe.view.mouse_down_seen);
    EXPECT_PRESS(missing_scene);

    press_setup(&probe, MM_MOVIE_TOOL_PLACE);
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == 1 && probe.seen_at_sound);
    EXPECT_PRESS(place);
    press_setup(&probe, MM_MOVIE_TOOL_RESIZE);
    probe.hit = 1;
    probe.view.drag.size_direction = -1;
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == 1);
    EXPECT_PRESS(resize);
    CHECK(probe.size_at_undo == -1 && !probe.view.drag.size_direction && probe.last_request.transform);
    CHECK(probe.last_request.pointer.tool == MM_SCENE_POINTER_TRANSFORM && probe.last_request.pointer.shift);
    CHECK(probe.last_request.pointer.x == 100 && probe.last_request.pointer.y == -20);
    press_setup(&probe, MM_MOVIE_TOOL_COMPOSE);
    probe.hit = 1;
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == 1);
    EXPECT_PRESS(compose);
    CHECK(!probe.last_request.transform && probe.last_request.with_modifiers && !probe.seen_at_sound);

    press_setup(&probe, MM_MOVIE_TOOL_SOONER_LATER);
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == 1 && !probe.view.mouse_down_seen);
    EXPECT_PRESS(missed);
    probe.count = 0;
    probe.hit = 1;
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == 1 && probe.seen_at_sound);
    EXPECT_PRESS(retime);
    probe.count = 0;
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == 1 && probe.view.mouse_down_seen);
    EXPECT_PRESS(missed);

    press_setup(&probe, MM_MOVIE_TOOL_LISTENER);
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == 1);
    EXPECT_PRESS(listener);
    press_setup(&probe, MM_MOVIE_TOOL_ACTION);
    probe.hit = 1;
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == 1);
    EXPECT_PRESS(action);
    CHECK(probe.view.tool_template == &probe.actor_template);
    press_setup(&probe, MM_MOVIE_TOOL_RECORD_SAME_ACTION);
    probe.hit = 1;
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == 1);
    EXPECT_PRESS(record_refused);
    CHECK(probe.view.tool_template == &probe.actor_template && probe.last_request.modifiers == input.modifiers);

    press_setup(&probe, MM_MOVIE_TOOL_MATCHER);
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == 1);
    EXPECT_PRESS(unarmed);
    CHECK(!probe.placement.tag);
    probe.count = 0;
    mm_movie_view_set_tool_tag(&probe.view, &sound_tag, mm_tag_local_cache_services());
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == 1);
    EXPECT_PRESS(scene_matcher);
    CHECK(!probe.placement.tag);
    probe.count = 0;
    probe.hit = 1;
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == 1);
    EXPECT_PRESS(sound_edit);
    CHECK(probe.placement.actor && probe.placement.cel && probe.placement.queue && !probe.placement.loop &&
          probe.placement.tag == &probe.view.tool_tag && probe.placement.tag->number == 115 &&
          probe.placement.volume == MM_MOVIE_SOUND_DEFAULT_VOLUME &&
          probe.placement.style == MM_MOVIE_SOUND_DEFAULT_STYLE);
    press_setup(&probe, MM_MOVIE_TOOL_LOOPER);
    mm_movie_view_set_tool_tag(&probe.view, &sound_tag, mm_tag_local_cache_services());
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == 1);
    EXPECT_PRESS(sound_edit);
    CHECK(!probe.placement.actor && !probe.placement.cel && probe.placement.queue && probe.placement.loop &&
          probe.placement.tag == &probe.view.tool_tag);
    probe.count = 0;
    probe.view.mouse_down_seen = 0;
    probe.fail_at = 7;
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == -91 && !probe.view.mouse_down_seen);
    CHECK(probe.count == probe.fail_at && probe.calls[probe.count - 1] == PRESS_SOUND_EDIT);

    press_setup(&probe, MM_MOVIE_TOOL_DELETE_SCENE);
    probe.accepted = 1;
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == 1);
    EXPECT_PRESS(deleted);
    press_setup(&probe, MM_MOVIE_TOOL_CHOP_SCENE_BACK);
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == 1);
    EXPECT_PRESS(chop_refused);
    CHECK(probe.last_request.backwards);
    press_setup(&probe, MM_MOVIE_TOOL_PASTE_OBJECT);
    probe.hit = 1;
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == 1);
    EXPECT_PRESS(pasted);
    CHECK(probe.last_request.clipboard == MM_MOVIE_CLIP_PASTE && probe.last_request.paste_hit);
    press_setup(&probe, MM_MOVIE_TOOL_COSTUME);
    probe.hit = 1;
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == 1);
    EXPECT_PRESS(costume);
    CHECK(probe.last_request.part == 4 && probe.last_request.actor == &probe.actor);
    press_setup(&probe, MM_MOVIE_TOOL_ACTOR_EASEL);
    probe.hit = probe.accepted = 1;
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == 1);
    EXPECT_PRESS(easel);
    CHECK(probe.save_state.autosaveDirty && !probe.save_state.documentDirty);
    press_setup(&probe, MM_MOVIE_TOOL_ACTOR_EASEL);
    probe.hit = 1;
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == 1);
    EXPECT_PRESS(easel_cancelled);
    CHECK(!mm_movie_save_dirty(&probe.save_state));
    press_setup(&probe, MM_MOVIE_TOOL_ACTOR_EASEL);
    probe.hit = probe.accepted = 1;
    probe.fail_at = (int)(sizeof(easel_failed) / sizeof(easel_failed[0]));
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == -91);
    EXPECT_PRESS(easel_failed);
    CHECK(!mm_movie_save_dirty(&probe.save_state));
    press_setup(&probe, MM_MOVIE_TOOL_NORMALIZE_SIZE);
    probe.hit = 1;
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == 1);
    EXPECT_PRESS(normalize);
    press_setup(&probe, MM_MOVIE_TOOL_TEXT_COLOR);
    probe.view.text_mode = 1;
    probe.enabled = 0;
    CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == 1 && !probe.seen_at_sound);
    EXPECT_PRESS(text);

    for (fault = 2; fault <= (int)(sizeof(compose) / sizeof(compose[0])); ++fault)
    {
        press_setup(&probe, MM_MOVIE_TOOL_COMPOSE);
        probe.hit = 1;
        probe.fail_at = fault;
        CHECK(mm_movie_view_mouse_down(&probe.view, &input, &services) == -91);
        CHECK(probe.count == fault && !memcmp(probe.calls, compose, fault * sizeof(compose[0])));
        CHECK(probe.view.mouse_down_seen == (fault == (int)(sizeof(compose) / sizeof(compose[0]))));
    }
    return 0;
}

#undef EXPECT_PRESS
#undef PRESS_FINISH
#undef PRESS_NO_ACTOR
#undef PRESS_ACTOR
#undef PRESS_PREP
#undef PRESS_GUARD
#undef PRESS

typedef struct ViewDragProbe
{
    MMMovieViewState view;
    MMActorOwner actor;
    MMBackgroundCameraState camera;
    MMMovieDragRequest last;
    int calls[16], count, fail_at;
    int playing, minimized, scene, consumed, selected, placed, up, down, record_result;
    MMU32 tick;
} ViewDragProbe;

static int view_drag_call(void *context, MMMovieDragOperation operation, MMMovieDragRequest *request)
{
    ViewDragProbe *probe = context;
    probe->calls[probe->count++] = operation;
    if (probe->count == probe->fail_at)
        return -95;
    switch (operation)
    {
    case MM_MOVIE_DRAG_IS_PLAYING: return probe->playing;
    case MM_MOVIE_DRAG_IS_MINIMIZED: return probe->minimized;
    case MM_MOVIE_DRAG_HAS_SCENE: return probe->scene;
    case MM_MOVIE_DRAG_RESOLVE_SELECTION: return probe->consumed;
    case MM_MOVIE_DRAG_SELECTED_ACTOR: request->actor = probe->selected ? &probe->actor : NULL; break;
    case MM_MOVIE_DRAG_DEPTH_KEYS: request->up = probe->up; request->down = probe->down; break;
    case MM_MOVIE_DRAG_CLOCK: request->tick = probe->tick; probe->tick += 10; break;
    case MM_MOVIE_DRAG_CAMERA: request->camera = &probe->camera; break;
    case MM_MOVIE_DRAG_PLACE_ACTOR: return probe->placed;
    case MM_MOVIE_DRAG_RECORD: probe->last = *request; return probe->record_result;
    default: break;
    }
    probe->last = *request;
    return 1;
}

#define DRAG(op) MM_MOVIE_DRAG_##op
#define DRAG_GUARD DRAG(IS_PLAYING), DRAG(IS_MINIMIZED), DRAG(HAS_SCENE)
#define DRAG_SELECTED DRAG_GUARD, DRAG(SELECTED_ACTOR)
#define DRAG_KEYBOARD DRAG(CLOCK), DRAG(DEPTH_KEYS), DRAG(CLOCK)
#define DRAG_RECORD_SAMPLE DRAG_SELECTED, DRAG_KEYBOARD, DRAG(CAMERA), DRAG(CLOCK)
#define EXPECT_DRAG(sequence) \
    CHECK(probe.count == (int)(sizeof(sequence) / sizeof(sequence[0])) && \
          !memcmp(probe.calls, sequence, sizeof(sequence)))

static int view_mouse_drag(void)
{
    static const int playing[] = {DRAG(IS_PLAYING)};
    static const int minimized[] = {DRAG(IS_PLAYING), DRAG(IS_MINIMIZED)};
    static const int no_scene[] = {DRAG_GUARD};
    static const int deferred[] = {DRAG_GUARD, DRAG(RESOLVE_SELECTION)};
    static const int no_actor[] = {DRAG_SELECTED};
    static const int rotate[] = {DRAG_GUARD, DRAG(RESOLVE_SELECTION), DRAG(SELECTED_ACTOR), DRAG(CAMERA), DRAG(TRANSFORM)};
    static const int placed[] = {DRAG_SELECTED, DRAG(CAMERA), DRAG(PLACE_ACTOR), DRAG(WORLD_DIRTY), DRAG(MARK_VIEWS),
                                DRAG(CAMERA), DRAG(ADJUST_POINTER)};
    static const int refused[] = {DRAG_SELECTED, DRAG(CAMERA), DRAG(PLACE_ACTOR), DRAG(ADJUST_POINTER)};
    static const int mismatch[] = {DRAG_RECORD_SAMPLE};
    static const int point[] = {DRAG_RECORD_SAMPLE, DRAG(RECORD), DRAG(UPDATE_SCROLLBARS), DRAG(ADJUST_POINTER),
                               DRAG(MARK_VIEWS)};
    static const int cancelled[] = {DRAG_RECORD_SAMPLE, DRAG(RECORD), DRAG(RECORD_CANCELLED), DRAG(MARK_VIEWS)};
    static const int cel[] = {DRAG_RECORD_SAMPLE, DRAG(RECORD), DRAG(MARK_VIEWS)};
    static const MMPixelRect bounds = {0, 0, 544, 306};
    const MMI32 world_scale = mm_fixed_mul(163840L, 72089L);
    ViewDragProbe probe = {0};
    MMMovieDragInput input = {91, 59, MM_RECORD_GESTURE_COMMAND, MM_RECORD_GESTURE_SHIFT};
    MMMovieDragServices services;
    MMActorRoutePoint route = {{0, 0, 0}, 0};
    MMTemplateOwnerHost host = {0};
    MMTemplateOwner *text, *other_text;
    int fault;
    services.context = &probe;
    services.keyboard_depth = 0;
    services.call = view_drag_call;

    mm_movie_view_init(&probe.view, 544, 306);
    mm_movie_view_center_pointer(&probe.view);
    CHECK(probe.view.pointer.x == 272 && probe.view.pointer.y == 153);
    probe.view.pointer.depth = 123;
    CHECK(mm_movie_view_adjust_pointer(&probe.view, 50, 50, &bounds) == 0);
    CHECK(probe.view.pointer.x == 50 && probe.view.pointer.y == 50 && !probe.view.pointer.depth);
    CHECK(mm_movie_view_adjust_pointer(&probe.view, 494, 50, &bounds) == 1);
    CHECK(probe.view.pointer.x == 272 && probe.view.pointer.y == 153);
    mm_movie_view_anchor_pointer(&probe.view, 90, 60);

    probe.playing = 1;
    CHECK(mm_movie_view_mouse_drag(&probe.view, &input, &services) == 0);
    EXPECT_DRAG(playing);
    probe.count = probe.playing = 0;
    probe.minimized = 1;
    CHECK(mm_movie_view_mouse_drag(&probe.view, &input, &services) == 0);
    EXPECT_DRAG(minimized);
    probe.count = probe.minimized = 0;
    CHECK(mm_movie_view_mouse_drag(&probe.view, &input, &services) == 0);
    EXPECT_DRAG(no_scene);
    probe.count = 0;
    probe.scene = probe.view.selection.cancelled = probe.consumed = 1;
    CHECK(mm_movie_view_mouse_drag(&probe.view, &input, &services) == 0);
    EXPECT_DRAG(deferred);
    probe.count = probe.view.selection.cancelled = probe.consumed = 0;
    CHECK(mm_movie_view_mouse_drag(&probe.view, &input, &services) == 0);
    EXPECT_DRAG(no_actor);

    mm_actor_owner_init(&probe.actor);
    CHECK(mm_actor_track_create(&probe.actor.track, NULL, 0, NULL));
    CHECK(mm_actor_path_insert(probe.actor.track.route, 0, &route));
    probe.camera.mouse.m[0][0] = probe.camera.mouse.m[1][1] = probe.camera.mouse.m[2][2] = 65536L;
    probe.camera.position.dzr = -250 * 65536L;
    probe.count = 0;
    probe.selected = probe.view.selection.cancelled = probe.view.respect_ground = 1;
    probe.view.tool = MM_MOVIE_TOOL_ROTATE_Y;
    CHECK(mm_movie_view_mouse_drag(&probe.view, &input, &services) == 1);
    EXPECT_DRAG(rotate);
    CHECK(probe.last.pointer.tool == MM_SCENE_POINTER_TRANSFORM && probe.last.sample.tool == MM_MOVIE_DRAG_ROTATE_Y);
    CHECK(probe.last.sample.mouse.dxr == 65536L && probe.last.sample.mouse.dyr == 65536L);
    CHECK(probe.last.sample.world.dxr == mm_fixed_mul(1310L, world_scale) && !probe.last.sample.world.dyr);
    CHECK(probe.last.sample.world.dzr == mm_fixed_mul(-1310L, world_scale));
    CHECK(probe.last.sample.shift && !probe.last.sample.command && probe.last.sample.ground);
    probe.count = probe.view.selection.cancelled = 0;
    probe.placed = 1;
    probe.camera.next_point = 7;
    probe.camera.last_point = 3;
    probe.view.tool = MM_MOVIE_TOOL_PLACE;
    CHECK(mm_movie_view_mouse_drag(&probe.view, &input, &services) == 1);
    EXPECT_DRAG(placed);
    CHECK(probe.camera.next_point == 3);
    probe.count = probe.placed = 0;
    probe.camera.next_point = 7;
    CHECK(mm_movie_view_mouse_drag(&probe.view, &input, &services) == 1);
    EXPECT_DRAG(refused);
    CHECK(probe.camera.next_point == 7);

    host.name_unit = 1;
    text = mm_template_owner_create(&host, 1);
    other_text = mm_template_owner_create(&host, 1);
    CHECK(text && other_text);
    mm_template_owner_state(text)->flags = MM_TEMPLATE_TEXT;
    mm_template_owner_state(other_text)->flags = MM_TEMPLATE_TEXT;
    services.keyboard_depth = 1;
    probe.count = 0;
    probe.up = probe.actor.runtime.recording.recording = 1;
    probe.view.tool = MM_MOVIE_TOOL_RECORD_SAME_ACTION;
    probe.actor.runtime.template_object = text;
    probe.tick = 200;
    probe.view.pointer.last_sample = 100;
    CHECK(mm_movie_view_mouse_drag(&probe.view, &input, &services) == 1);
    EXPECT_DRAG(mismatch);
    CHECK(!mm_movie_view_record_template_matches(&probe.view, text));
    CHECK(probe.view.pointer.last_sample == 210 && probe.view.pointer.depth > 4 * 65536L);
    probe.count = 0;
    probe.view.tool_template = other_text;
    probe.record_result = MM_RECORD_GESTURE_POINT;
    CHECK(mm_movie_view_mouse_drag(&probe.view, &input, &services) == 1);
    EXPECT_DRAG(point);
    CHECK(!probe.last.sample.mouse.dxr && !probe.last.sample.mouse.dyr && probe.last.sample.mouse.dzr > 4 * 65536L);
    CHECK(probe.last.modifiers == MM_RECORD_GESTURE_COMMAND && probe.last.tick == 250);
    probe.count = 0;
    probe.record_result = MM_RECORD_GESTURE_CEL;
    CHECK(mm_movie_view_mouse_drag(&probe.view, &input, &services) == 1);
    EXPECT_DRAG(cel);
    probe.count = 0;
    probe.record_result = MM_RECORD_GESTURE_CANCELLED;
    CHECK(mm_movie_view_mouse_drag(&probe.view, &input, &services) == 1);
    EXPECT_DRAG(cancelled);

    for (fault = 1; fault <= (int)(sizeof(cancelled) / sizeof(cancelled[0])); ++fault)
    {
        probe.fail_at = fault;
        probe.count = 0;
        CHECK(mm_movie_view_mouse_drag(&probe.view, &input, &services) == -95);
        CHECK(probe.count == fault && !memcmp(probe.calls, cancelled, fault * sizeof(cancelled[0])));
    }
    mm_template_owner_release(other_text);
    mm_template_owner_release(text);
    mm_actor_track_dispose(&probe.actor.track, NULL);
    return 0;
}

#undef EXPECT_DRAG
#undef DRAG_RECORD_SAMPLE
#undef DRAG_KEYBOARD
#undef DRAG_SELECTED
#undef DRAG_GUARD
#undef DRAG

typedef struct MouseUpProbe
{
    MMMovieViewState view;
    int calls[24], count, fail_at;
    int toggled, playing, scene, selected, placed;
    int original_scene, other_scene, selection, placement, recorded_actor;
    const MMTemplateOwner *actor_template;
    void *warp_actor, *notice_actor, *cancel_actor;
    MMI32 x, y, found_id;
} MouseUpProbe;

enum { MOUSE_UP_RESTORE_KEYS = -1 };

static int mouse_up_probe_track(void *context, MMMovieTrackOperation operation)
{
    MouseUpProbe *probe = context;
    if (operation != MM_MOVIE_TRACK_RESTORE_KEYS)
        return -97;
    probe->calls[probe->count++] = MOUSE_UP_RESTORE_KEYS;
    return probe->count == probe->fail_at ? -96 : 1;
}

static int mouse_up_probe_call(void *context, MMMovieMouseUpOperation operation, MMMovieMouseUpRequest *request)
{
    MouseUpProbe *probe = context;
    probe->calls[probe->count++] = operation;
    if (probe->count == probe->fail_at)
        return -96;
    switch (operation)
    {
    case MM_MOVIE_MOUSE_UP_RESOLVE_SELECTION:
        probe->x = request->x;
        probe->y = request->y;
        return probe->toggled;
    case MM_MOVIE_MOUSE_UP_IS_PLAYING: return probe->playing;
    case MM_MOVIE_MOUSE_UP_READ_SCENE:
        request->scene = probe->scene == 1 ? &probe->original_scene : probe->scene ? &probe->other_scene : NULL;
        break;
    case MM_MOVIE_MOUSE_UP_SELECTED_ACTOR: request->actor = probe->selected ? &probe->selection : NULL; break;
    case MM_MOVIE_MOUSE_UP_FINISH_PLACEMENT:
        probe->view.placement.actor = NULL;
        return probe->placed;
    case MM_MOVIE_MOUSE_UP_WARP_ACTOR: probe->warp_actor = request->actor; break;
    case MM_MOVIE_MOUSE_UP_ACTOR_PLACED: probe->notice_actor = request->actor; break;
    case MM_MOVIE_MOUSE_UP_READ_TEMPLATE: request->actor_template = probe->actor_template; break;
    case MM_MOVIE_MOUSE_UP_COMMIT_RECORDING: probe->view.recording.previous.track.events = NULL; break;
    case MM_MOVIE_MOUSE_UP_FIND_ACTOR:
        probe->found_id = request->actor_id;
        request->actor = &probe->recorded_actor;
        break;
    case MM_MOVIE_MOUSE_UP_CANCEL_RECORDING:
        probe->cancel_actor = request->actor;
        probe->view.recording.previous.track.events = NULL;
        break;
    default: break;
    }
    return 1;
}

static void mouse_up_setup(MouseUpProbe *probe, long tool)
{
    memset(probe, 0, sizeof(*probe));
    mm_movie_view_init(&probe->view, 544, 306);
    probe->view.tool = tool;
    probe->scene = probe->selected = 1;
}

#define UP(op) MM_MOVIE_MOUSE_UP_##op
#define UP_CLEAR UP(CLEAR_MODIFIERS), MOUSE_UP_RESTORE_KEYS
#define UP_SCENE UP(IS_PLAYING), UP(STOP_UI_SOUND), UP(READ_SCENE)
#define UP_ACTOR UP_CLEAR, UP_SCENE, UP(SELECTED_ACTOR), UP(ACTOR_CLICKED)
#define UP_PLACE UP_CLEAR, UP_SCENE, UP(SELECTED_ACTOR), UP(SET_COMPOSE), UP(ANNOUNCE_COMPOSE), UP(FINISH_PLACEMENT)
#define EXPECT_UP(sequence) \
    CHECK(probe.count == (int)(sizeof(sequence) / sizeof(sequence[0])) && \
          !memcmp(probe.calls, sequence, sizeof(sequence)))

static int view_mouse_up(void)
{
    static const int paused[] = {UP_CLEAR, UP(RESUME_PLAYBACK)};
    static const int playing[] = {UP_CLEAR, UP(IS_PLAYING)};
    static const int no_scene[] = {UP_CLEAR, UP_SCENE};
    static const int toggled[] = {UP(RESOLVE_SELECTION), UP_ACTOR, UP(SHOW_CURSOR)};
    static const int moved[] = {UP_ACTOR, UP(WARP_ACTOR), UP(SHOW_CURSOR)};
    static const int floating[] = {UP(CLEAR_MODIFIERS), UP_SCENE, UP(SELECTED_ACTOR)};
    static const int placed[] = {UP_PLACE, UP(WARP_ACTOR), UP(SHOW_CURSOR), UP(ACTOR_PLACED)};
    static const int refused[] = {UP_PLACE, UP(WARP_CENTER), UP(SHOW_CURSOR)};
    static const int sooner_later[] = {UP_ACTOR, UP(CAPTURE_TIMING_UNDO), UP(WORLD_DIRTY), UP(MARK_VIEWS),
                                     UP(START_SOONER_LATER)};
    static const int committed[] = {UP_ACTOR, UP(READ_TEMPLATE), UP(COMMIT_RECORDING), UP(INVALIDATE_BARS),
                                    UP(WARP_ACTOR), UP(SHOW_CURSOR), UP(RECORDING_STOPPED)};
    static const int restored[] = {UP_ACTOR, UP(READ_TEMPLATE), UP(READ_SCENE), UP(FIND_ACTOR),
                                   UP(CANCEL_RECORDING), UP(RECORDING_STOPPED), UP(SHOW_CURSOR)};
    static const int discarded[] = {UP_ACTOR, UP(READ_TEMPLATE), UP(READ_SCENE), UP(CANCEL_RECORDING),
                                    UP(RECORDING_STOPPED), UP(SHOW_CURSOR)};
    MouseUpProbe probe;
    MMMovieTrackServices tracking;
    MMMovieMouseUpServices services;
    MMActorTrack track = {0};
    MMTemplateOwnerHost host = {0};
    MMTemplateOwner *actor_template;
    int fault;
    tracking.context = services.context = &probe;
    tracking.call = mouse_up_probe_track;
    services.tracking = &tracking;
    services.call = mouse_up_probe_call;
    CHECK(mm_actor_track_create(&track, NULL, 0, NULL));
    host.name_unit = 1;
    actor_template = mm_template_owner_create(&host, 0);
    CHECK(actor_template);

    mouse_up_setup(&probe, MM_MOVIE_TOOL_COMPOSE);
    probe.view.pause_until_click = 1;
    CHECK(mm_movie_view_mouse_up(&probe.view, 3, 5, &services) == 1);
    EXPECT_UP(paused);
    probe.count = probe.view.pause_until_click = 0;
    probe.playing = 1;
    CHECK(mm_movie_view_mouse_up(&probe.view, 3, 5, &services) == 1);
    EXPECT_UP(playing);
    probe.count = probe.playing = probe.scene = 0;
    CHECK(mm_movie_view_mouse_up(&probe.view, 3, 5, &services) == 1);
    EXPECT_UP(no_scene);

    mouse_up_setup(&probe, MM_MOVIE_TOOL_COMPOSE);
    probe.view.selection.target = &probe.selection;
    probe.toggled = 1;
    CHECK(mm_movie_view_mouse_up(&probe.view, 21, 55, &services) == 1);
    EXPECT_UP(toggled);
    CHECK(probe.x == 21 && probe.y == 55 && !probe.warp_actor);
    probe.count = 0;
    probe.view.selection.target = NULL;
    CHECK(mm_movie_view_mouse_up(&probe.view, 21, 55, &services) == 1);
    EXPECT_UP(moved);
    CHECK(probe.warp_actor == &probe.selection);

    mouse_up_setup(&probe, MM_MOVIE_TOOL_PLACE);
    probe.view.placement.actor = &probe.placement;
    probe.view.recording.previous.track.events = track.events;
    CHECK(mm_movie_view_mouse_up(&probe.view, 3, 5, &services) == 0);
    EXPECT_UP(floating);
    CHECK(probe.view.recording.previous.track.events == track.events && !probe.cancel_actor);
    probe.count = 0;
    probe.view.recording.previous.track.events = NULL;
    probe.view.mouse_down_seen = probe.placed = 1;
    CHECK(mm_movie_view_mouse_up(&probe.view, 3, 5, &services) == 1);
    EXPECT_UP(placed);
    CHECK(!probe.view.placement.actor && probe.warp_actor == &probe.placement && probe.notice_actor == &probe.placement);
    for (fault = 1; fault <= (int)(sizeof(placed) / sizeof(placed[0])); ++fault)
    {
        mouse_up_setup(&probe, MM_MOVIE_TOOL_PLACE);
        probe.view.placement.actor = &probe.placement;
        probe.view.mouse_down_seen = probe.placed = 1;
        probe.fail_at = fault;
        CHECK(mm_movie_view_mouse_up(&probe.view, 3, 5, &services) == -96);
        CHECK(probe.count == fault && !memcmp(probe.calls, placed, fault * sizeof(placed[0])));
    }
    mouse_up_setup(&probe, MM_MOVIE_TOOL_PLACE);
    probe.view.placement.actor = &probe.placement;
    probe.view.mouse_down_seen = 1;
    CHECK(mm_movie_view_mouse_up(&probe.view, 3, 5, &services) == 1);
    EXPECT_UP(refused);
    CHECK(!probe.warp_actor && !probe.notice_actor);

    mouse_up_setup(&probe, MM_MOVIE_TOOL_SOONER_LATER);
    CHECK(mm_movie_view_mouse_up(&probe.view, 3, 5, &services) == 1);
    EXPECT_UP(sooner_later);
    mouse_up_setup(&probe, MM_MOVIE_TOOL_RECORD_SAME_ACTION);
    probe.actor_template = probe.view.tool_template = actor_template;
    probe.view.recording.actor = &probe.selection;
    probe.view.recording.previous.track.events = track.events;
    CHECK(mm_movie_view_mouse_up(&probe.view, 3, 5, &services) == 1);
    EXPECT_UP(committed);
    CHECK(!probe.view.recording.previous.track.events && !probe.cancel_actor);

    probe.count = 0;
    probe.view.tool_template = NULL;
    probe.view.recording.previous.track.events = track.events;
    probe.view.recording.scene = &probe.original_scene;
    probe.view.recording.actor_id = 17;
    CHECK(mm_movie_view_mouse_up(&probe.view, 3, 5, &services) == 1);
    EXPECT_UP(restored);
    CHECK(probe.found_id == 17 && probe.cancel_actor == &probe.recorded_actor);
    probe.count = 0;
    probe.scene = 2;
    probe.view.recording.previous.track.events = track.events;
    probe.cancel_actor = &probe.selection;
    CHECK(mm_movie_view_mouse_up(&probe.view, 3, 5, &services) == 1);
    EXPECT_UP(discarded);
    CHECK(!probe.cancel_actor && !probe.view.recording.previous.track.events);

    mm_template_owner_release(actor_template);
    mm_actor_track_dispose(&track, NULL);
    return 0;
}

#undef EXPECT_UP
#undef UP_PLACE
#undef UP_ACTOR
#undef UP_SCENE
#undef UP_CLEAR
#undef UP

typedef struct ViewUndoProbe
{
    MMDocumentUndo history;
    char effects[5];
    int count, direction, mode, step;
    MMMovieViewTool tool;
    char fail;
} ViewUndoProbe;

static int view_undo_effect(ViewUndoProbe *probe, char effect)
{
    probe->effects[probe->count++] = effect;
    return effect == probe->fail ? -2 : 1;
}

static int view_undo_cue(void *context, MMMovieViewTool tool)
{
    ViewUndoProbe *probe = (ViewUndoProbe *)context;
    probe->tool = tool;
    return view_undo_effect(probe, 'C');
}

static int view_undo_replay(void *context, int redo)
{
    ViewUndoProbe *probe = (ViewUndoProbe *)context;
    const int status = view_undo_effect(probe, 'R');
    probe->direction = redo;
    if (status < 0)
        return status;
    probe->history.done += probe->step;
    return probe->step != 0;
}

static int view_undo_notify(void *context, int mode)
{
    ViewUndoProbe *probe = (ViewUndoProbe *)context;
    probe->mode = mode;
    return view_undo_effect(probe, 'N');
}

static int view_undo_redraw(void *context)
{
    return view_undo_effect((ViewUndoProbe *)context, 'D');
}

static int view_undo_commands(void)
{
    static const struct ViewUndoCase
    {
        int ready, count, done, redo, step, mode;
    } cases[] = {
        {0, 0, 0, 0, 0, MM_MOVIE_UNDO_DISABLED},
        {1, 0, 0, 1, 0, MM_MOVIE_UNDO_DISABLED},
        {1, 1, 1, 0, -1, MM_MOVIE_REDO_READY},
        {1, 1, 0, 1, 1, MM_MOVIE_UNDO_READY},
        {1, 2, 2, 0, -1, MM_MOVIE_UNDO_READY},
        {1, 2, 0, 1, 1, MM_MOVIE_UNDO_READY},
        {1, 1, 1, 0, 0, MM_MOVIE_UNDO_READY},
        {1, 1, 0, 1, 0, MM_MOVIE_REDO_READY}
    };
    ViewUndoProbe probe;
    MMMovieViewUndoServices services = {NULL, view_undo_cue, view_undo_replay, view_undo_notify, view_undo_redraw};
    const char *effects = "CRND";
    size_t i;

    services.context = &probe;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
    {
        const struct ViewUndoCase *row = &cases[i];
        memset(&probe, 0, sizeof(probe));
        probe.history.ready = row->ready;
        probe.history.count = row->count;
        probe.history.done = row->done;
        probe.step = row->step;
        CHECK(mm_movie_view_undo(&probe.history, row->redo, &services) == 1);
        CHECK(!strcmp(probe.effects, effects) && probe.direction == row->redo && probe.mode == row->mode);
        CHECK(probe.tool == (row->redo ? MM_MOVIE_TOOL_REDO : MM_MOVIE_TOOL_UNDO));
    }
    for (i = 0; effects[i]; ++i)
    {
        memset(&probe, 0, sizeof(probe));
        probe.fail = effects[i];
        CHECK(mm_movie_view_undo(&probe.history, 0, &services) == -2);
        CHECK(strlen(probe.effects) == i + 1 && !strncmp(probe.effects, effects, i + 1));
    }
    return 0;
}

typedef struct ListenerTestSound
{
    const char *name;
    MMI32 style;
    int invalid;
} ListenerTestSound;

typedef struct ListenerTestRow
{
    const ListenerTestSound *sounds[3];
    MMResourceCache *cache;
    MMU32 count;
    int volume, loop, queries, cache_refs;
    char label[32];
    int named;
    MMStudioListenerIcon icon;
    int shown_volume;
} ListenerTestRow;

typedef struct ListenerProbe
{
    ListenerTestRow rows[MM_STUDIO_LISTENER_SLOTS];
    SoundLookupFixture resources;
    MMFrameSoundRequest played[3];
    MMU32 played_numbers[3];
    MMMovieSoundTarget edit_target;
    MMSoundLevelEdit edits[MM_STUDIO_LISTENER_SLOTS];
    MMU32 plays, edit_count;
    int stops, applies, lookup_failure;
} ListenerProbe;

static int listener_query(void *context, MMI32 style, int motion, MMSoundQuery *out)
{
    ListenerProbe *probe = context;
    ListenerTestRow *source;
    MMU32 i;
    int slot;
    switch (style)
    {
    case MM_SOUND_STYLE_SPEECH: slot = motion ? MM_STUDIO_LISTENER_MOTION_SPEECH : MM_STUDIO_LISTENER_SPEECH; break;
    case MM_SOUND_STYLE_EFFECT: slot = motion ? MM_STUDIO_LISTENER_MOTION_EFFECT : MM_STUDIO_LISTENER_EFFECT; break;
    case MM_SOUND_STYLE_MUSIC: slot = MM_STUDIO_LISTENER_MUSIC; break;
    default: return -2;
    }
    source = &probe->rows[slot];
    source->cache = probe->resources.cache;
    ++source->queries;
    for (i = 0; i < source->count; ++i)
    {
        MMTag tag = {0};
        tag.cache = source;
        tag.type = MM_SOUND_CHUNK;
        tag.number = (MMU32)slot * 3 + i;
        if (!mm_sound_tags_add(&out->tags, &tag))
            return 0;
    }
    out->volume = source->volume;
    out->loop = source->loop;
    return 1;
}

static void listener_retain(void *cache) { ++((ListenerTestRow *)cache)->cache_refs; }
static void listener_release(void *cache)
{
    if (--((ListenerTestRow *)cache)->cache_refs < 0)
        abort();
}

static MMResourceCache *listener_cache(void *context)
{
    const ListenerTestRow *source = context;
    assert(source->cache_refs > 0);
    return source->cache;
}

static int listener_external(void *context, const MMTag *tag)
{
    (void)context;
    (void)tag;
    return 0;
}

static int listener_locate(void *context, MMU32 type, MMU32 number, MMBlockFile *block, int *packed)
{
    ListenerProbe *probe = ((SoundLookupFixture *)context)->context;
    if (number >= MM_STUDIO_LISTENER_SLOTS * 3 || !probe->rows[number / 3].sounds[number % 3])
        return 0;
    return lookup_sound_locate(context, type, number, block, packed);
}

static void listener_describe(void *context, MMU32 number, MMSoundState *state)
{
    ListenerProbe *probe = context;
    const ListenerTestSound *sound = probe->rows[number / 3].sounds[number % 3];
    state->resource.style = sound->style;
    state->invalid = (unsigned char)sound->invalid;
}

static void listener_sound_name(void *context, MMU32 number, MMSoundOwner *owner)
{
    ListenerProbe *probe = context;
    const char *name = probe->rows[number / 3].sounds[number % 3]->name;
    const MMStringValue value = mm_sound_owner_name(owner);
    mm_string_value_set(&value, name, (MMI32)strlen(name));
}

static int listener_lookup_guard(void *context, int (*operation)(void *), void *args)
{
    ListenerProbe *probe = context;
    return probe->lookup_failure ? probe->lookup_failure : operation(args);
}

static MMSoundLookup listener_lookup(ListenerProbe *probe)
{
    MMSoundLookup lookup = lookup_sound_open(&probe->resources, probe, listener_external, listener_describe);
    probe->resources.name = listener_sound_name;
    probe->resources.cache->services.locate = listener_locate;
    lookup.tags.cache = listener_cache;
    lookup.guard_context = probe;
    lookup.guard = listener_lookup_guard;
    return lookup;
}

static int listener_set_name(void *context, MMStudioListenerSlot slot, const MMStringValue *name)
{
    ListenerProbe *probe = context;
    ListenerTestRow *row = &probe->rows[slot];
    const MMI32 count = mm_string_value_count(name);
    CHECK(name->unit == 1 && count >= 0 && (size_t)count < sizeof(row->label));
    memcpy(row->label, (const char *)name->buffer + 1, (size_t)count + 1);
    ++row->named;
    return 1;
}

static int listener_show_controls(void *context, MMStudioListenerSlot slot, MMI32 volume, MMStudioListenerIcon icon)
{
    ListenerProbe *probe = context;
    probe->rows[slot].icon = icon;
    probe->rows[slot].shown_volume = volume;
    return 1;
}

static int listener_stop(void *context)
{
    ListenerProbe *probe = context;
    ++probe->stops;
    probe->plays = 0;
    return 1;
}

static int listener_play(void *context, const MMFrameSoundRequest *request)
{
    ListenerProbe *probe = context;
    CHECK(probe->plays < 3 && mm_sound_owner_references(request->sound) == 1);
    probe->played_numbers[probe->plays] = mm_sound_owner_binding(request->sound)->number;
    probe->played[probe->plays++] = *request;
    return 1;
}

static int listener_edit(void *context, MMMovieEditApply apply, const void *request)
{
    ListenerProbe *probe = context;
    if (apply == mm_movie_edit_query_sound)
    {
        const MMMovieSoundQueryRequest *query = request;
        CHECK(query->target->scene == probe &&
              (!query->target->actor || query->target->actor == &probe->rows[0]));
        return listener_query(probe, query->style, query->motion_match, query->output);
    }
    if (apply == mm_movie_edit_listener)
    {
        const MMMovieSoundLevelRequest *edit = request;
        CHECK(edit->count <= MM_STUDIO_LISTENER_SLOTS);
        ++probe->applies;
        probe->edit_target = *edit->target;
        probe->edit_count = edit->count;
        memcpy(probe->edits, edit->changes, edit->count * sizeof(*edit->changes));
        return 1;
    }
    return -2;
}

static int studio_listener(void)
{
    const ListenerTestSound speech = {"First Line", MM_SOUND_STYLE_SPEECH, 0};
    const ListenerTestSound effect = {"", MM_SOUND_STYLE_EFFECT, 0};
    const ListenerTestSound music = {"", MM_SOUND_STYLE_MUSIC, 0};
    const ListenerTestSound deleted = {"Deleted", MM_SOUND_STYLE_EFFECT, 1};
    MMStudioListener listener = {0};
    ListenerProbe probe = {0};
    ListenerTestRow *spoken = &probe.rows[MM_STUDIO_LISTENER_SPEECH];
    ListenerTestRow *ordinary_effect = &probe.rows[MM_STUDIO_LISTENER_EFFECT];
    ListenerTestRow *matched_speech = &probe.rows[MM_STUDIO_LISTENER_MOTION_SPEECH];
    ListenerTestRow *matched_effect = &probe.rows[MM_STUDIO_LISTENER_MOTION_EFFECT];
    ListenerTestRow *midi = &probe.rows[MM_STUDIO_LISTENER_MUSIC];
    const MMFrameSoundRequest *request = &probe.played[0];
    MMTagServices tags = {0};
    MMMovieSoundTarget target = {0};
    MMStudioListenerServices services = {NULL, listener_edit, listener_set_name,
                                         listener_show_controls, listener_stop, listener_play,
                                         NULL, NULL, {0}};
    target.scene = &probe;
    target.actor = spoken;
    tags.retain = listener_retain;
    tags.release = listener_release;
    services.tags = &tags;
    services.context = &probe;
    services.lookup = listener_lookup(&probe);
    spoken->sounds[0] = &deleted;
    spoken->sounds[1] = &speech;
    spoken->sounds[2] = &effect;
    spoken->count = 3;
    spoken->volume = 80;
    spoken->loop = 1;
    ordinary_effect->sounds[0] = &deleted;
    ordinary_effect->count = 1;
    matched_speech->sounds[0] = &speech;
    matched_speech->count = 1;
    matched_effect->sounds[0] = &effect;
    matched_effect->count = 1;
    matched_effect->volume = 120;

    CHECK(mm_studio_listener_init(&listener, &target, 42, &services) == 1);
    CHECK(spoken->queries == 1 && ordinary_effect->queries == 1 && matched_effect->queries == 1);
    CHECK(!matched_speech->queries && !midi->queries);
    CHECK(spoken->named == 1 && !strcmp(spoken->label, "First Line") && spoken->shown_volume == 80 &&
          spoken->icon == MM_STUDIO_LISTENER_CHAIN);
    CHECK(!ordinary_effect->named && matched_effect->named == 1 && !matched_effect->label[0] &&
          matched_effect->shown_volume == 120);
    CHECK(matched_effect->icon == MM_STUDIO_LISTENER_MATCH);
    CHECK(mm_studio_listener_accept(&listener, &services) == 1 && probe.applies == 1 && !probe.edit_count);

    CHECK(mm_studio_listener_volume(&listener, MM_STUDIO_LISTENER_SPEECH, 25));
    CHECK(spoken->cache_refs == 3 && ordinary_effect->cache_refs == 1 && matched_effect->cache_refs == 1);
    CHECK(mm_studio_listener_preview(&listener, MM_STUDIO_LISTENER_SPEECH, 1, &services) == 1);
    CHECK(probe.stops == 1 && probe.plays == 2 && probe.played_numbers[0] == 1 && probe.played_numbers[1] == 2);
    CHECK(probe.played[1].queued && spoken->cache_refs == 3);
    /* A later missing cue is skipped during preview. The leading tombstone still counts as a cue. */
    spoken->sounds[2] = NULL;
    CHECK(mm_studio_listener_preview(&listener, MM_STUDIO_LISTENER_SPEECH, 1, &services) == 1);
    CHECK(probe.stops == 2 && probe.plays == 1 && probe.played_numbers[0] == 1);
    CHECK(request->object == 42 && request->actor && request->loop && request->queued);
    CHECK(request->volume == 25 && request->style == MM_SOUND_STYLE_SPEECH && request->priority == 1);
    CHECK(request->offset == 0 && !probe.resources.live);

    CHECK(mm_studio_listener_volume(&listener, MM_STUDIO_LISTENER_MOTION_EFFECT, -1));
    CHECK(mm_studio_listener_preview(&listener, MM_STUDIO_LISTENER_MOTION_EFFECT, 1, &services) == 1);
    CHECK(probe.stops == 2 && probe.plays == 1);
    CHECK(mm_studio_listener_preview(&listener, -1, 0, &services) == 1 && probe.stops == 3 && !probe.plays);
    CHECK(!mm_studio_listener_volume(&listener, -1, 0));
    CHECK(mm_studio_listener_accept(&listener, &services) == 1 && probe.applies == 2 && probe.edit_count == 2);
    CHECK(probe.edit_target.scene == target.scene && probe.edit_target.actor == target.actor);
    CHECK(probe.edits[0].style == MM_SOUND_STYLE_SPEECH && probe.edits[0].volume == 25);
    CHECK(!probe.edits[0].motion_match && !probe.edits[0].remove);
    CHECK(probe.edits[1].style == MM_SOUND_STYLE_EFFECT && probe.edits[1].motion_match && probe.edits[1].remove);
    mm_studio_listener_dispose(&listener);
    CHECK(!spoken->cache_refs && !ordinary_effect->cache_refs && !matched_effect->cache_refs);
    lookup_sound_close(&probe.resources);

    memset(&probe, 0, sizeof(probe));
    target.actor = NULL;
    services.lookup = listener_lookup(&probe);
    spoken->sounds[0] = &speech;
    spoken->count = 1;
    midi->sounds[0] = &music;
    midi->count = 1;
    midi->loop = 1;
    midi->volume = 140;
    CHECK(mm_studio_listener_init(&listener, &target, 42, &services) == 1);
    CHECK(spoken->icon == MM_STUDIO_LISTENER_SINGLE && midi->icon == MM_STUDIO_LISTENER_LOOP);
    CHECK(!matched_speech->queries && !matched_effect->queries && midi->named == 1 && !midi->label[0]);
    CHECK(mm_studio_listener_preview(&listener, MM_STUDIO_LISTENER_MUSIC, 1, &services) == 1);
    CHECK(probe.stops == 1 && probe.plays == 1 && probe.played_numbers[0] == MM_STUDIO_LISTENER_MUSIC * 3 &&
          request->object == 0);
    CHECK(request->actor && request->loop && !request->queued && request->volume == 140);
    CHECK(mm_studio_listener_volume(&listener, MM_STUDIO_LISTENER_MUSIC, 90));
    CHECK(mm_studio_listener_accept(&listener, &services) == 1 && probe.edit_count == 1);
    CHECK(probe.edit_target.scene == target.scene && !probe.edit_target.actor &&
          probe.edits[0].style == MM_SOUND_STYLE_MUSIC && probe.edits[0].volume == 90);
    mm_studio_listener_dispose(&listener);
    CHECK(!spoken->cache_refs && !midi->cache_refs);

    midi->sounds[0] = NULL;
    CHECK(mm_studio_listener_init(&listener, &target, 0, &services) == 0);
    CHECK(!spoken->cache_refs && !ordinary_effect->cache_refs && !midi->cache_refs);
    mm_studio_listener_dispose(&listener);
    CHECK(!midi->cache_refs);
    probe.lookup_failure = -2;
    CHECK(mm_studio_listener_init(&listener, &target, 0, &services) == -2 && !spoken->cache_refs);
    lookup_sound_close(&probe.resources);
    return 0;
}

typedef struct RecorderProbe
{
    char log[32], fail;
    size_t length;
    int failure, recording, playing, have_sound, named;
    MMU32 now, duration, selected_chunk;
    MMI32 rate, channels, sample_bytes, meter, interval, record_button, style, imported_style;
} RecorderProbe;

static int recorder_event(RecorderProbe *probe, char action)
{
    if (probe->length + 1 == sizeof(probe->log))
        return -2;
    probe->log[probe->length++] = action;
    probe->log[probe->length] = '\0';
    return probe->fail == action ? probe->failure : 1;
}

static void recorder_clear_log(RecorderProbe *probe)
{
    probe->length = 0;
    probe->log[0] = '\0';
    probe->fail = '\0';
}

static int recorder_open(void *context, MMI32 rate, MMI32 channels, MMI32 sample_bytes, MMU32 duration)
{
    RecorderProbe *probe = context;
    probe->rate = rate;
    probe->channels = channels;
    probe->sample_bytes = sample_bytes;
    probe->duration = duration;
    return recorder_event(probe, 'O');
}

static int recorder_device(void *context, MMStudioRecorderDevice action)
{
    RecorderProbe *probe = context;
    int status = recorder_event(probe, "stpryh"[action]);
    if (status <= 0)
        return status;
    switch (action)
    {
    case MM_STUDIO_RECORDER_RECORDING: return probe->recording;
    case MM_STUDIO_RECORDER_PLAYING: return probe->playing;
    case MM_STUDIO_RECORDER_HAVE_SOUND: return probe->have_sound;
    default: return 1;
    }
}

static int recorder_time(void *context, MMU32 *now)
{
    RecorderProbe *probe = context;
    *now = probe->now;
    return recorder_event(probe, 'T');
}

static int recorder_ui(void *context, MMStudioRecorderEffect effect, MMI32 value)
{
    RecorderProbe *probe = context;
    switch (effect)
    {
    case MM_STUDIO_RECORDER_ALARM: probe->interval = value; break;
    case MM_STUDIO_RECORDER_METER: probe->meter = value; break;
    case MM_STUDIO_RECORDER_RECORD_BUTTON: probe->record_button = value; break;
    default: break;
    }
    return recorder_event(probe, "CAMRPBN"[effect]);
}

static int recorder_file(void *context, MMStudioRecordingFileEffect effect, MMI32 style, MMU32 *chunk)
{
    RecorderProbe *probe = context;
    int status = recorder_event(probe, "nfwbcd"[effect]);
    if (status <= 0)
        return status;
    switch (effect)
    {
    case MM_STUDIO_RECORDING_READ_NAME: return probe->named;
    case MM_STUDIO_RECORDING_SELECT_SOUND:
        probe->selected_chunk = *chunk;
        probe->style = style;
        break;
    default: break;
    }
    return 1;
}

static int recorder_open_wave(void *context, MMSoundFileImport *file)
{
    file->file = context;
    return recorder_event(context, 'o');
}

static int recorder_sound_save(void *context, MMMovieSoundOperation run, void *argument)
{
    RecorderProbe *probe = context;
    const MMMovieSoundImportRequest *request = argument;
    int status = recorder_event(probe, 'i');
    if (run != mm_movie_sound_import_scoped || request->file->file != probe || request->working_cache)
        return -3;
    if (status > 0)
    {
        *request->output = 91;
        probe->imported_style = request->style;
    }
    return status;
}

static int studio_recorder(void)
{
    MMStudioRecorder recorder = {0};
    RecorderProbe probe = {0};
    MMStudioRecorderServices sound = {NULL, recorder_open, recorder_device, recorder_time, recorder_ui};
    MMStudioRecordingFileServices output = {NULL, recorder_file, recorder_open_wave, recorder_sound_save};
    int dismiss;
    sound.context = output.context = &probe;

    probe.fail = 'O';
    CHECK(mm_studio_recorder_init(&recorder, 1, &sound) == 0 && !strcmp(probe.log, "OB"));
    recorder_clear_log(&probe);
    CHECK(mm_studio_recorder_init(&recorder, 1, &sound) == 1 && !strcmp(probe.log, "OCM"));
    CHECK(probe.rate == 11025 && probe.channels == 1 && probe.sample_bytes == 1);
    CHECK(probe.duration == 10000 && probe.meter == 0 && recorder.style == MM_SOUND_STYLE_SPEECH);

    recorder_clear_log(&probe);
    probe.fail = 's';
    CHECK(mm_studio_recorder_record(&recorder, &sound) == 0 && !strcmp(probe.log, "sRB"));
    CHECK(!recorder.recording && probe.record_button == 0);
    recorder_clear_log(&probe);
    probe.now = 0xffffffffUL - 499;
    CHECK(mm_studio_recorder_record(&recorder, &sound) == 1 && !strcmp(probe.log, "sTA"));
    CHECK(recorder.recording && probe.interval == 0);

    recorder_clear_log(&probe);
    probe.recording = 1;
    probe.now = 500;
    CHECK(mm_studio_recorder_alarm(&recorder, &sound) == 1 && !strcmp(probe.log, "TMryA"));
    CHECK(probe.meter == 10 && probe.interval == MM_CLOCK_TICKS_PER_SECOND / 10);
    recorder_clear_log(&probe);
    probe.now = 10000;
    probe.recording = 0;
    CHECK(mm_studio_recorder_alarm(&recorder, &sound) == 1 && !strcmp(probe.log, "TMryR"));
    CHECK(!recorder.recording && probe.meter == 99 && !probe.record_button);

    recorder_clear_log(&probe);
    CHECK(mm_studio_recorder_preview(&recorder, &sound) == 1 && !strcmp(probe.log, "hP"));
    recorder_clear_log(&probe);
    CHECK(mm_studio_recorder_record(&recorder, &sound) == 1);
    recorder_clear_log(&probe);
    probe.fail = 't';
    CHECK(mm_studio_recorder_preview(&recorder, &sound) == 1 && !strcmp(probe.log, "tRP"));
    CHECK(recorder.recording && probe.record_button == 1 && !recorder.playing);
    recorder_clear_log(&probe);
    probe.have_sound = 1;
    CHECK(mm_studio_recorder_preview(&recorder, &sound) == 1 && !strcmp(probe.log, "tRhpA"));
    CHECK(!recorder.recording && !probe.record_button && recorder.playing && probe.interval == 0);
    recorder_clear_log(&probe);
    CHECK(mm_studio_recorder_alarm(&recorder, &sound) == 1 && !strcmp(probe.log, "ryP") && !recorder.playing);
    recorder_clear_log(&probe);
    CHECK(mm_studio_recorder_preview(&recorder, &sound) == 1 && recorder.playing);
    recorder_clear_log(&probe);
    CHECK(mm_studio_recorder_preview(&recorder, &sound) == 1 && !strcmp(probe.log, "htP") && !recorder.playing);

    recorder_clear_log(&probe);
    probe.have_sound = 0;
    dismiss = 1;
    CHECK(mm_studio_recorder_accept(&recorder, &dismiss, &sound, &output) == 1);
    CHECK(dismiss && !strcmp(probe.log, "ryh"));
    recorder_clear_log(&probe);
    probe.recording = probe.playing = probe.have_sound = 1;
    CHECK(mm_studio_recorder_accept(&recorder, &dismiss, &sound, &output) == 1);
    CHECK(!dismiss && !strcmp(probe.log, "rtRytPhnN"));

    recorder_clear_log(&probe);
    probe.named = 1;
    probe.recording = probe.playing = 0;
    dismiss = 1;
    CHECK(mm_studio_recorder_accept(&recorder, &dismiss, &sound, &output) == 1);
    CHECK(dismiss && !strcmp(probe.log, "ryhnfwoibcd"));
    CHECK(probe.selected_chunk == 91 && probe.style == MM_SOUND_STYLE_SPEECH && probe.imported_style == probe.style);

    recorder_clear_log(&probe);
    probe.fail = 'w';
    CHECK(mm_studio_recorder_accept(&recorder, &dismiss, &sound, &output) == 0);
    CHECK(dismiss && !strcmp(probe.log, "ryhnfwd"));
    recorder_clear_log(&probe);
    probe.fail = 'o';
    CHECK(mm_studio_recorder_accept(&recorder, &dismiss, &sound, &output) == 0);
    CHECK(dismiss && !strcmp(probe.log, "ryhnfwod"));
    recorder_clear_log(&probe);
    probe.fail = 'i';
    probe.failure = -2;
    CHECK(mm_studio_recorder_accept(&recorder, &dismiss, &sound, &output) == -2);
    CHECK(dismiss && !strcmp(probe.log, "ryhnfwoicd"));

    recorder_clear_log(&probe);
    CHECK(mm_studio_recorder_init(&recorder, 0, &sound) == 1);
    CHECK(mm_studio_recorder_accept(&recorder, &dismiss, &sound, &output) == 1);
    CHECK(probe.style == MM_SOUND_STYLE_EFFECT && probe.imported_style == probe.style);
    return 0;
}

typedef struct TextEaselProbe
{
    char log[40], fail;
    size_t length;
    MMStudioTextStyle original, draft;
    MMTag tag;
    MMU32 thumbnail;
    MMI32 selection, source, shape;
    int accepted, changed_actor, failure;
} TextEaselProbe;

static int text_easel_event(TextEaselProbe *probe, char event)
{
    if (probe->length + 1 == sizeof(probe->log))
        return -2;
    probe->log[probe->length++] = event;
    probe->log[probe->length] = '\0';
    return event == probe->fail ? probe->failure : 1;
}

static void text_easel_clear(TextEaselProbe *probe)
{
    probe->length = 0;
    probe->log[0] = '\0';
    probe->fail = '\0';
}

static int text_easel_read(void *context, MMStudioTextStyle *style)
{
    TextEaselProbe *probe = context;
    *style = probe->draft;
    return text_easel_event(probe, 'r');
}

static int text_easel_material_number(void *context, MMU32 *number)
{
    *number = 86;
    return text_easel_event(context, 'u');
}

static int text_easel_popup(void *context, MMStudioTextChoice choice, MMU32 thumbnail, MMI32 source, MMI32 selection)
{
    TextEaselProbe *probe = context;
    probe->thumbnail = thumbnail;
    probe->source = source;
    probe->selection = selection;
    return text_easel_event(probe, "012"[choice]);
}

static int text_easel_cache(void *context, const MMTag *tag)
{
    TextEaselProbe *probe = context;
    probe->tag = *tag;
    return text_easel_event(probe, tag->type == 0x54444620UL ? 'f' : 'm');
}

static int text_easel_change(void *context, const MMStringValue *name, MMI32 shape, const MMTag *font)
{
    TextEaselProbe *probe = context;
    probe->shape = shape;
    if (font)
        probe->tag = *font;
    return text_easel_event(probe, name ? 'n' : 'c');
}

static int text_easel_material(void *context, const MMTag *tag)
{
    TextEaselProbe *probe = context;
    probe->tag = *tag;
    return text_easel_event(probe, 's');
}

static int text_easel_busy(void *context, int busy)
{
    return text_easel_event(context, busy ? '+' : '-');
}

static int text_easel_catalog(void *context, MMStudioTextChoice choice, MMU32 thumbnail, MMI32 *count)
{
    TextEaselProbe *probe = context;
    probe->thumbnail = thumbnail;
    *count = 3;
    return text_easel_event(probe, "FSX"[choice]);
}

static int text_easel_draw(void *context, MMStudioTextChoice choice, MMI32 count, MMI32 *index)
{
    *index = count - 1;
    return text_easel_event(context, "abc"[choice]);
}

static int text_easel_asset(void *context, MMStudioTextChoice choice, MMI32 index, MMTag *tag)
{
    tag->sid = 2;
    tag->cache = NULL;
    tag->type = choice == MM_STUDIO_TEXT_PICK_FONT ? 0x54444620UL : 0x4d54524cUL;
    tag->number = 200 + index;
    return text_easel_event(context, "xyz"[choice]);
}

static int text_easel_edit(void *context, MMStudioTextEditEffect effect, MMStudioTextEditRequest *request)
{
    TextEaselProbe *probe = context;
    int status = text_easel_event(probe, "ABCDEFGHIJK"[effect]);
    if (status <= 0)
        return status;
    switch (effect)
    {
    case MM_STUDIO_TEXT_READ_ACTOR: request->original = probe->original; break;
    case MM_STUDIO_TEXT_READ_PREVIEW: request->draft = probe->draft; break;
    case MM_STUDIO_TEXT_INSERT: request->actor = probe; break;
    case MM_STUDIO_TEXT_COUNT_COSTUMES: request->costumes = 2; break;
    case MM_STUDIO_TEXT_CLOSING: probe->accepted = request->accepted; break;
    case MM_STUDIO_TEXT_EDIT_ERROR: probe->changed_actor = request->actor != NULL; break;
    default: break;
    }
    return status;
}

static int studio_text_easel(void)
{
    unsigned char text[257] = {2, '3', 'D'};
    unsigned short wide[257] = {2, ' ', ' '};
    TextEaselProbe probe = {0};
    MMStudioTextPreviewServices preview = {
        NULL, NULL, text_easel_read, text_easel_material_number, text_easel_popup,
        text_easel_cache, text_easel_change, text_easel_material, text_easel_busy,
        text_easel_catalog, text_easel_draw, text_easel_asset};
    MMStudioTextEditServices edit = {NULL, NULL, text_easel_edit};
    preview.context = edit.context = &probe;
    preview.tags = edit.tags = mm_tag_local_cache_services();
    probe.draft.name.unit = 1;
    probe.draft.name.buffer = text;
    probe.draft.shape = 4;
    probe.draft.font.sid = 3;
    probe.draft.font.type = 0x54444620UL;
    probe.draft.font.number = 76;
    probe.original = probe.draft;

    CHECK(mm_studio_text_popup(MM_STUDIO_TEXT_PICK_FONT, 2, &preview) == 1 && !strcmp(probe.log, "r0"));
    CHECK(probe.thumbnail == 0x54465448UL && probe.source == 3 && probe.selection == 76);
    text_easel_clear(&probe);
    CHECK(mm_studio_text_popup(MM_STUDIO_TEXT_PICK_SHAPE, 2, &preview) == 1 && !strcmp(probe.log, "r1"));
    CHECK(probe.thumbnail == 0x54535448UL && probe.source == 2 && probe.selection == 4);
    text_easel_clear(&probe);
    probe.fail = 'u';
    CHECK(mm_studio_text_popup(MM_STUDIO_TEXT_PICK_MATERIAL, 2, &preview) == 1 && !strcmp(probe.log, "u2"));
    CHECK(probe.thumbnail == 0x4d545448UL && probe.source == 2 && probe.selection == -1);

    text_easel_clear(&probe);
    CHECK(mm_studio_text_choose(MM_STUDIO_TEXT_PICK_FONT, 76, 3, &preview) == 1 && !strcmp(probe.log, "r"));
    text_easel_clear(&probe);
    CHECK(mm_studio_text_choose(MM_STUDIO_TEXT_PICK_FONT, 76, 2, &preview) == 1 && !strcmp(probe.log, "rfc"));
    CHECK(probe.tag.sid == 2 && probe.shape == -1);
    text_easel_clear(&probe);
    CHECK(mm_studio_text_choose(MM_STUDIO_TEXT_PICK_SHAPE, 4, 2, &preview) == 1 && !strcmp(probe.log, "r"));
    text_easel_clear(&probe);
    CHECK(mm_studio_text_choose(MM_STUDIO_TEXT_PICK_SHAPE, 5, 2, &preview) == 1 && !strcmp(probe.log, "rc"));
    CHECK(probe.shape == 5);
    text_easel_clear(&probe);
    CHECK(mm_studio_text_rename(&probe.draft.name, &preview) == 1 && !strcmp(probe.log, "n") && probe.shape == -1);

    text_easel_clear(&probe);
    CHECK(mm_studio_text_shuffle(&preview) == 1 && !strcmp(probe.log, "+bFaxfcXczms-"));
    CHECK(probe.shape == 9 && probe.tag.number == 202);
    text_easel_clear(&probe);
    probe.fail = 'f';
    CHECK(mm_studio_text_shuffle(&preview) == 1 && !strcmp(probe.log, "+bFaxfXczms-"));
    text_easel_clear(&probe);
    probe.fail = 'f';
    probe.failure = -2;
    CHECK(mm_studio_text_shuffle(&preview) == -2 && !strcmp(probe.log, "+bFaxf-"));

    text_easel_clear(&probe);
    CHECK(mm_studio_text_accept(NULL, &edit) == 1 && !strcmp(probe.log, "BCDEEFIJ") && probe.accepted);
    text_easel_clear(&probe);
    probe.fail = 'E';
    probe.failure = 0;
    CHECK(mm_studio_text_accept(NULL, &edit) == 0 && !strcmp(probe.log, "BCDEK") && probe.changed_actor);
    text_easel_clear(&probe);
    CHECK(mm_studio_text_accept(&probe, &edit) == 1 && !strcmp(probe.log, "ABGIJ") && probe.accepted);
    text_easel_clear(&probe);
    ++probe.draft.font.sid;
    CHECK(mm_studio_text_accept(&probe, &edit) == 1 && !strcmp(probe.log, "ABHIJ") && probe.accepted);
    text_easel_clear(&probe);
    probe.draft.name.buffer = wide;
    probe.draft.name.unit = 2;
    CHECK(mm_studio_text_accept(NULL, &edit) == 1 && !strcmp(probe.log, "BI") && !probe.accepted);
    text_easel_clear(&probe);
    wide[2] = 0x100;
    CHECK(mm_studio_text_accept(NULL, &edit) == 1 && !strcmp(probe.log, "BCDEEFIJ") && probe.accepted);
    return 0;
}

typedef struct ActorEaselProbe
{
    char order[40];
    size_t length;
    int refused, accessories, lookup, mapped, costumes, cycle_result;
    int scales, redraws, known, accessory;
    MMI32 clicked, before, next;
} ActorEaselProbe;

static int actor_easel_effect(void *context, MMStudioActorEaselInitEffect effect)
{
    ActorEaselProbe *probe = context;
    probe->order[probe->length++] = "CPIN"[effect];
    return effect != probe->refused;
}

static int actor_easel_is_accessory(void *context, MMI32 set)
{
    ActorEaselProbe *probe = context;
    return (probe->accessories & (1 << set)) != 0;
}

static int actor_easel_accessory(void *context, MMI32 target, MMI32 *mapped)
{
    ActorEaselProbe *probe = context;
    ++probe->lookup;
    if (target != 0)
        return 0;
    *mapped = probe->mapped;
    return 1;
}

static int actor_easel_costume_count(void *context, MMI32 set)
{
    ActorEaselProbe *probe = context;
    probe->clicked = set;
    return probe->costumes;
}

static int actor_easel_cycle(void *context, MMI32 set, int known, MMI32 before, int accessory, MMI32 *after)
{
    ActorEaselProbe *probe = context;
    probe->clicked = set;
    probe->known = known;
    probe->before = before;
    probe->accessory = accessory;
    *after = probe->next;
    return probe->cycle_result;
}

static int actor_easel_scale(void *context)
{
    ActorEaselProbe *probe = context;
    ++probe->scales;
    return 1;
}

static int actor_easel_redraw(void *context)
{
    ActorEaselProbe *probe = context;
    ++probe->redraws;
    return 1;
}

static int studio_actor_easel(void)
{
    static const unsigned short expected[5][3] = {
        {0, 0x3ffc, 0}, {0, 0x7ff8, 0}, {0, 0xbff4, 0}, {0x3ffc, 0, 0}, {0, 0, 0}};
    static const unsigned masks[5] = {2, 2, 2, 1, 0};
    unsigned char name[257] = {2, 'Z', 'o'}, draft[257] = {2, ' ', ' '};
    unsigned short custom[3] = {16, 0xeaab, 128}, angles[3];
    MMTag material = {2, NULL, 0x4d54524c, 94};
    MMTag unused = {-1, NULL, 7, 8};
    MMStringValue original = {NULL, 1, NULL, NULL}, changed = {NULL, 1, NULL, NULL};
    MMStudioActorPreview preview = {0};
    MMActorCostumeChange change;
    MMActorCostumeBatch batch;
    ActorEaselProbe probe = {0};
    MMStudioActorPreviewServices services = {
        NULL, actor_easel_is_accessory, actor_easel_accessory, actor_easel_costume_count,
        actor_easel_cycle, actor_easel_scale, actor_easel_redraw};
    int index;

    probe.refused = MM_STUDIO_ACTOR_EASEL_PREVIEW;
    CHECK(!mm_studio_actor_easel_prepare(&probe, actor_easel_effect) && !strcmp(probe.order, "CP"));
    memset(&probe, 0, sizeof(probe));
    probe.refused = -1;
    CHECK(mm_studio_actor_easel_prepare(&probe, actor_easel_effect) && !strcmp(probe.order, "CPIN"));
    original.buffer = name;
    changed.buffer = draft;
    CHECK(!mm_studio_actor_easel_has_rename(&original, &changed));
    draft[1] = 'Z';
    draft[2] = 'o';
    CHECK(!mm_studio_actor_easel_has_rename(&original, &changed));
    draft[2] = 'e';
    CHECK(mm_studio_actor_easel_has_rename(&original, &changed));

    services.context = &probe;
    probe.accessories = 1 << 2;
    probe.costumes = 2;
    probe.cycle_result = 1;
    probe.next = 78;
    CHECK(mm_studio_actor_preview_init(&preview, NULL, &unused, -23));
    CHECK(mm_studio_actor_preview_prepare(&preview, 4, &services) == 1 && preview.single_accessory == 2);
    batch = mm_studio_actor_preview_costumes(&preview);
    CHECK(batch.count == 4 && !batch.read(batch.context, 1, &change));
    CHECK(mm_studio_actor_preview_click(&preview, -1, &services) == 1 && !probe.redraws);
    preview.tool = MM_STUDIO_PREVIEW_COSTUME;
    CHECK(mm_studio_actor_preview_cursor(&preview, 1, &services) == MM_STUDIO_PREVIEW_CURSOR_COSTUME);
    CHECK(mm_studio_actor_preview_click(&preview, 1, &services) == 1 && probe.redraws == 1);
    CHECK(!probe.known && !probe.accessory && probe.clicked == 1 && !probe.scales);
    CHECK(batch.read(batch.context, 1, &change) && change.body_set == 1 && change.costume == 78 && change.custom);
    CHECK(change.tag.sid == -1 && change.tag.type == 7 && change.tag.number == 8);
    CHECK(!batch.read(batch.context, 2, &change));

    probe.cycle_result = 0;
    CHECK(mm_studio_actor_preview_click(&preview, 1, &services) == 1 && probe.redraws == 2);
    CHECK(probe.known && probe.before == 78 && batch.read(batch.context, 1, &change) && change.costume == 78);
    mm_studio_actor_preview_material(&preview, 1, &material);
    CHECK(batch.read(batch.context, 1, &change) && !change.custom && change.tag.number == 94 && change.costume == -23);
    CHECK(mm_studio_actor_preview_click(&preview, 1, &services) == 1 && !probe.known);

    preview.tool = MM_STUDIO_PREVIEW_ACCESSORY;
    CHECK(mm_studio_actor_preview_cursor(&preview, 0, &services) == MM_STUDIO_PREVIEW_CURSOR_HAND && !probe.lookup);
    CHECK(mm_studio_actor_preview_click(&preview, 0, &services) == 1 && probe.clicked == 2 && probe.scales == 1);
    CHECK(!batch.read(batch.context, 2, &change) && probe.redraws == 4);
    probe.accessories = (1 << 1) | (1 << 2);
    CHECK(mm_studio_actor_preview_prepare(&preview, 4, &services) == 1 && preview.single_accessory == -1);
    CHECK(!batch.read(batch.context, 1, &change));
    CHECK(mm_studio_actor_preview_cursor(&preview, 3, &services) == MM_STUDIO_PREVIEW_CURSOR_DEFAULT);
    CHECK(mm_studio_actor_preview_click(&preview, 3, &services) == 1 && probe.lookup == 2 && probe.scales == 1);
    probe.mapped = 1;
    probe.cycle_result = 1;
    CHECK(mm_studio_actor_preview_click(&preview, 0, &services) == 1 && probe.clicked == 1 && probe.accessory);
    CHECK(batch.read(batch.context, 1, &change) && change.costume == 78 && probe.scales == 2);

    CHECK(!mm_studio_actor_preview_view(&preview, MM_STUDIO_PREVIEW_VIEW_DEFAULT, NULL, angles));
    for (index = 0; index < 5; ++index)
    {
        CHECK(mm_studio_actor_preview_view(&preview, MM_STUDIO_PREVIEW_VIEW_NEXT, NULL, angles) == masks[index]);
        CHECK(!memcmp(angles, expected[index], sizeof(angles)));
    }
    CHECK(mm_studio_actor_preview_view(&preview, MM_STUDIO_PREVIEW_VIEW_CUSTOM, custom, angles) == 7);
    CHECK(!memcmp(angles, custom, sizeof(angles)) && preview.viewpoint == -1);
    CHECK(!mm_studio_actor_preview_view(&preview, MM_STUDIO_PREVIEW_VIEW_NEXT, NULL, angles) && !preview.viewpoint);
    mm_studio_actor_preview_dispose(&preview);
    CHECK(!preview.count && !preview.costumes.buffers[0].data);
    return 0;
}

typedef struct PreviewSceneProbe
{
    char order[32], fail;
    size_t length;
    int failure;
    MMI32 action, cel, alarm;
    unsigned axes;
} PreviewSceneProbe;

static int preview_scene_step(PreviewSceneProbe *probe, char effect)
{
    probe->order[probe->length++] = effect;
    probe->order[probe->length] = '\0';
    return probe->fail == effect ? probe->failure : 1;
}

static void preview_scene_clear(PreviewSceneProbe *probe)
{
    probe->length = 0;
    probe->order[0] = '\0';
    probe->fail = '\0';
}

static int preview_scene_effect(void *context, MMStudioPreviewEffect effect, MMI32 value)
{
    PreviewSceneProbe *probe = context;
    if (effect == MM_STUDIO_PREVIEW_ARM_ALARM)
        probe->alarm = value;
    return preview_scene_step(probe, "tbcwlsfrkaKLTBW"[effect]);
}

static MMI32 preview_scene_sets(void *context)
{
    preview_scene_step(context, 'n');
    return 1;
}

static int preview_scene_orient(void *context, unsigned axes, const unsigned short angles[3])
{
    PreviewSceneProbe *probe = context;
    probe->axes = axes;
    (void)angles;
    return preview_scene_step(probe, 'o');
}

static int preview_scene_pose(void *context, MMI32 action, MMI32 cel)
{
    PreviewSceneProbe *probe = context;
    probe->action = action;
    probe->cel = cel;
    return preview_scene_step(probe, 'p');
}

typedef struct StudioEaselProbe
{
    MMStudioEaselServices services;
    MMStudioEaselActivation activation;
    int result[MM_STUDIO_EASEL_RELEASE + 1];
    char order[24];
    unsigned int count;
} StudioEaselProbe;

static int studio_easel_effect(void *context, MMStudioEaselEffect effect)
{
    StudioEaselProbe *probe = context;
    const char labels[] = "paiVbsdfemkr";
    int status = probe->result[effect];
    probe->order[probe->count++] = labels[effect];
    probe->order[probe->count] = '\0';
    if (effect == MM_STUDIO_EASEL_INITIALIZE && status > 0)
        return mm_studio_easel_initialize(&probe->activation, &probe->services);
    if (effect == MM_STUDIO_EASEL_RELEASE)
    {
        int disposed = mm_studio_easel_dispose(&probe->activation, &probe->services);
        return status <= 0 ? status : disposed;
    }
    return status;
}

static int studio_easel_lifecycle(void)
{
    static const struct Failure
    {
        MMStudioEaselEffect effect;
        int result;
        const char *order;
    } failures[] = {
        {MM_STUDIO_EASEL_PREPARE_GRAPHICS, 0, "p"},
        {MM_STUDIO_EASEL_ALLOCATE, 0, "pa"},
        {MM_STUDIO_EASEL_INITIALIZE, -1, "pair"},
        {MM_STUDIO_EASEL_BIND_GRAPHICS, 0, "paibr"},
        {MM_STUDIO_EASEL_ENTER_INITIAL_STATE, 0, "paibsr"},
        {MM_STUDIO_EASEL_DISABLE_ACCELERATORS, 0, "paibsdr"},
        {MM_STUDIO_EASEL_PAUSE_ACTION, -2, "paibsdfrem"},
        {MM_STUDIO_EASEL_VISIBLE, -1, "paibsdfVrem"}
    };
    StudioEaselProbe probe = {0};
    unsigned int i, j;

    probe.services.context = &probe;
    probe.services.effect = studio_easel_effect;
    for (i = 0; i < sizeof(probe.result) / sizeof(probe.result[0]); ++i)
        probe.result[i] = 1;
    CHECK(mm_studio_easel_open(&probe.services) == 1 && !strcmp(probe.order, "paibsdfV"));
    probe.count = 0;
    probe.result[MM_STUDIO_EASEL_ACCEPT] = 0;
    CHECK(mm_studio_easel_dismiss(1, &probe.services) == 1 && !strcmp(probe.order, "k"));
    CHECK(probe.activation.accelerators_disabled && probe.activation.action_paused);
    probe.count = 0;
    probe.result[MM_STUDIO_EASEL_ACCEPT] = -2;
    CHECK(mm_studio_easel_dismiss(1, &probe.services) == -2 && !strcmp(probe.order, "k"));
    probe.count = 0;
    CHECK(mm_studio_easel_dismiss(0, &probe.services) == 1 && !strcmp(probe.order, "rem"));
    probe.count = 0;
    CHECK(mm_studio_easel_dispose(&probe.activation, &probe.services) == 1 && probe.count == 0);

    probe.result[MM_STUDIO_EASEL_ACCEPT] = 1;
    CHECK(mm_studio_easel_open(&probe.services) == 1);
    probe.count = 0;
    probe.result[MM_STUDIO_EASEL_ENABLE_ACCELERATORS] = -2;
    CHECK(mm_studio_easel_dismiss(1, &probe.services) == -2 && !strcmp(probe.order, "krem"));
    CHECK(!probe.activation.accelerators_disabled && !probe.activation.action_paused);

    for (i = 0; i < sizeof(failures) / sizeof(failures[0]); ++i)
    {
        for (j = 0; j < sizeof(probe.result) / sizeof(probe.result[0]); ++j)
            probe.result[j] = 1;
        probe.count = 0;
        probe.result[failures[i].effect] = failures[i].result;
        CHECK(mm_studio_easel_open(&probe.services) == failures[i].result);
        CHECK(!strcmp(probe.order, failures[i].order));
        CHECK(!probe.activation.accelerators_disabled && !probe.activation.action_paused);
    }
    return 0;
}

typedef struct StudioEaselLaunchProbe
{
    MMArray fonts;
    MMTag font;
    MMTemplateOwner *actor_template;
    void *actor, *opened_actor;
    MMU32 font_thumbnail_type;
    MMI32 shape;
    int speech, result[MM_STUDIO_EASEL_OPEN_LISTENER + 1];
    char order[16];
    unsigned count;
} StudioEaselLaunchProbe;

static int studio_easel_launch_effect(void *context, MMStudioEaselLaunchEffect effect, MMStudioEaselLaunchRequest *request)
{
    StudioEaselLaunchProbe *probe = context;
    const char labels[] = "sbefcFntril";
    probe->order[probe->count++] = labels[effect];
    probe->order[probe->count] = '\0';
    switch (effect)
    {
    case MM_STUDIO_EASEL_READ_SELECTION:
        request->actor = probe->actor;
        request->actor_template = probe->actor_template;
        break;
    case MM_STUDIO_EASEL_OPEN_FONTS:
        probe->font_thumbnail_type = request->font_thumbnail_type;
        request->fonts = probe->fonts;
        break;
    case MM_STUDIO_EASEL_CLOSE_FONTS:
        request->fonts.storage = NULL;
        break;
    case MM_STUDIO_EASEL_CACHE_FONT:
        probe->font = request->font;
        break;
    case MM_STUDIO_EASEL_OPEN_NEW_TEXT:
        probe->shape = request->shape;
        break;
    case MM_STUDIO_EASEL_OPEN_TEXT_ACTOR:
    case MM_STUDIO_EASEL_OPEN_COSTUME:
    case MM_STUDIO_EASEL_OPEN_LISTENER:
        probe->opened_actor = request->actor;
        break;
    case MM_STUDIO_EASEL_OPEN_RECORDER:
        probe->speech = request->speech;
        break;
    default:
        break;
    }
    return probe->result[effect];
}

static int studio_easel_launch(void)
{
    MMBrowserThumbnailRow fonts[] = {
        {{8, NULL, 0x54444620UL, 73}, 10, 0, 0},
        {{6, NULL, 0x54444620UL, 12}, 11, 1, 0}
    };
    MMTemplateOwnerHost template_host = {0};
    MMCollectionStorage storage = {0};
    MMArray rows = {NULL, sizeof(fonts[0]), 2, -1, 0, 0};
    StudioEaselLaunchProbe probe = {0};
    MMStudioEaselLaunchServices services = {NULL, studio_easel_launch_effect};
    unsigned i;

    storage.buffers[0].data = (unsigned char *)fonts;
    storage.buffers[0].capacity = sizeof(fonts);
    rows.storage = &storage;
    probe.fonts = rows;
    services.context = &probe;
    for (i = 0; i < sizeof(probe.result) / sizeof(probe.result[0]); ++i)
        probe.result[i] = 1;

    probe.shape = -1;
    CHECK(mm_studio_easel_launch(MM_STUDIO_EASEL_LAUNCH_NEW_TEXT, 0, &services) == 1);
    CHECK(!strcmp(probe.order, "bfcFne") && probe.font_thumbnail_type == MM_STUDIO_TEXT_FONT_THUMBNAIL);
    CHECK(probe.font.sid == 8 && probe.font.type == fonts[0].tag.type && probe.font.number == 73);
    CHECK(probe.shape == MM_TEXT_NORMAL);

    probe.count = probe.fonts.count = 0;
    CHECK(mm_studio_easel_launch(MM_STUDIO_EASEL_LAUNCH_NEW_TEXT, 0, &services) == 0 && !strcmp(probe.order, "bfce"));
    probe.count = 0;
    probe.fonts.count = rows.count;
    probe.result[MM_STUDIO_EASEL_OPEN_FONTS] = -2;
    probe.result[MM_STUDIO_EASEL_CLOSE_FONTS] = -1;
    CHECK(mm_studio_easel_launch(MM_STUDIO_EASEL_LAUNCH_NEW_TEXT, 0, &services) == -2 && !strcmp(probe.order, "bfce"));
    probe.count = 0;
    probe.result[MM_STUDIO_EASEL_OPEN_FONTS] = probe.result[MM_STUDIO_EASEL_CLOSE_FONTS] = 1;
    probe.result[MM_STUDIO_EASEL_CACHE_FONT] = 0;
    CHECK(mm_studio_easel_launch(MM_STUDIO_EASEL_LAUNCH_NEW_TEXT, 0, &services) == 0 && !strcmp(probe.order, "bfcFe"));

    probe.count = 0;
    CHECK(mm_studio_easel_launch(MM_STUDIO_EASEL_LAUNCH_ACTOR, 0, &services) == 0 && !strcmp(probe.order, "s"));
    probe.count = 0;
    CHECK(mm_studio_easel_launch(MM_STUDIO_EASEL_LAUNCH_LISTENER, 0, &services) == 1 && !strcmp(probe.order, "sl"));
    CHECK(!probe.opened_actor);
    probe.count = 0;
    probe.actor = fonts;
    CHECK(mm_studio_easel_launch(MM_STUDIO_EASEL_LAUNCH_LISTENER, 0, &services) == 1 && !strcmp(probe.order, "sl"));
    CHECK(probe.opened_actor == fonts);

    template_host.name_unit = 1;
    probe.actor_template = mm_template_owner_create(&template_host, 0);
    CHECK(probe.actor_template);
    probe.count = 0;
    CHECK(mm_studio_easel_launch(MM_STUDIO_EASEL_LAUNCH_ACTOR, 0, &services) == 1 && !strcmp(probe.order, "sbre"));
    CHECK(probe.opened_actor == fonts);
    probe.count = 0;
    mm_template_owner_state(probe.actor_template)->flags = MM_TEMPLATE_TEXT;
    CHECK(mm_studio_easel_launch(MM_STUDIO_EASEL_LAUNCH_ACTOR, 0, &services) == 1 && !strcmp(probe.order, "sbte"));
    mm_template_owner_release(probe.actor_template);

    probe.count = 0;
    CHECK(mm_studio_easel_launch(MM_STUDIO_EASEL_LAUNCH_RECORDER, 0, &services) == 1 && !strcmp(probe.order, "bie"));
    CHECK(!probe.speech);
    probe.count = 0;
    probe.result[MM_STUDIO_EASEL_OPEN_RECORDER] = -2;
    CHECK(mm_studio_easel_launch(MM_STUDIO_EASEL_LAUNCH_RECORDER, -1, &services) == -2 && !strcmp(probe.order, "bie"));
    CHECK(probe.speech == 1);
    return 0;
}

static int studio_actor_preview_scene(void)
{
    MMStudioActorPreview preview = {0};
    PreviewSceneProbe probe = {0};
    ActorEaselProbe costume_probe = {0};
    MMStudioActorPreviewServices brush = {NULL, actor_easel_is_accessory, NULL, NULL, NULL, NULL, NULL};
    MMStudioPreviewSceneServices scene = {
        NULL, preview_scene_effect, preview_scene_sets, preview_scene_orient, preview_scene_pose};

    scene.context = &probe;
    brush.context = &costume_probe;
    CHECK(mm_studio_actor_preview_init(&preview, NULL, NULL, 0));
    CHECK(mm_studio_actor_preview_setup(&preview, 29, 1, 1, &brush, &scene) == 1);
    CHECK(!strcmp(probe.order, "tbcnwlsofrpfrka") && probe.axes == 0);
    CHECK(probe.action == 29 && probe.cel == 0 && probe.alarm == 0 && preview.action == 29);
    CHECK(preview.cycling && preview.count == 1);

    preview_scene_clear(&probe);
    CHECK(mm_studio_actor_preview_tick(&preview, &scene) == 1 && !strcmp(probe.order, "pra"));
    CHECK(probe.action == 29 && probe.cel == 1 && preview.cel == 1 && probe.alarm == 10);
    preview_scene_clear(&probe);
    preview.cycling = 0;
    CHECK(mm_studio_actor_preview_tick(&preview, &scene) == 1 && !strcmp(probe.order, "a"));
    CHECK(preview.cel == 1 && probe.alarm == 10);

    preview_scene_clear(&probe);
    CHECK(mm_studio_actor_preview_display(&preview, -1, &scene) == 1 && !strcmp(probe.order, "pr"));
    CHECK(preview.cel == -1 && probe.cel == -1);
    preview_scene_clear(&probe);
    CHECK(mm_studio_actor_preview_action(&preview, 17, &scene) == 1 && !strcmp(probe.order, "pfr"));
    CHECK(preview.action == 17 && probe.action == 17 && !preview.cel && !probe.cel);

    preview_scene_clear(&probe);
    preview.cycling = 1;
    probe.fail = 'p';
    CHECK(mm_studio_actor_preview_tick(&preview, &scene) == 1 && !strcmp(probe.order, "pa"));
    CHECK(preview.cel == 0 && probe.cel == 1);
    preview_scene_clear(&probe);
    probe.fail = 'p';
    probe.failure = -2;
    CHECK(mm_studio_actor_preview_tick(&preview, &scene) == -2 && !strcmp(probe.order, "p"));

    preview_scene_clear(&probe);
    CHECK(mm_studio_actor_preview_release(&preview, &scene) == 1 && !strcmp(probe.order, "KLTBW"));
    CHECK(!preview.count && !preview.costumes.buffers[0].data);
    preview_scene_clear(&probe);
    CHECK(mm_studio_actor_preview_release(&preview, &scene) == 1 && !*probe.order);

    probe.failure = 0;
    probe.fail = 'w';
    CHECK(mm_studio_actor_preview_setup(&preview, 0, 0, 0, &brush, &scene) == 0);
    CHECK(!strcmp(probe.order, "tbnwTB") && !preview.costumes.buffers[0].data);
    preview_scene_clear(&probe);
    probe.fail = 'a';
    CHECK(mm_studio_actor_preview_setup(&preview, 0, 1, 0, &brush, &scene) == 0);
    CHECK(!strcmp(probe.order, "tbnwlsofrpfrkaKLTBW") && !preview.resources);
    preview_scene_clear(&probe);
    CHECK(mm_studio_actor_preview_setup(&preview, 6, 0, 0, &brush, &scene) == 1);
    CHECK(!strcmp(probe.order, "tbnwlsofrpfr") && !preview.cycling);
    preview_scene_clear(&probe);
    CHECK(mm_studio_actor_preview_release(&preview, &scene) == 1 && !strcmp(probe.order, "LTBW"));
    return 0;
}

static int studio_actor_preview_camera(void)
{
    MMBodyBounds bounds = {{-65537L, -65536L, 0}, {65535L, 65536L, 65536L}};
    MMStudioPreviewCamera tall, wide, deep;
    mm_studio_actor_preview_camera(&bounds, 200, 100, &tall);
    mm_studio_actor_preview_camera(&bounds, 100, 200, &wide);
    CHECK(tall.position.dxr == -1 && !tall.position.dyr && tall.position.dzr > 65536L);
    CHECK(wide.position.dxr == -1 && !wide.position.dyr && wide.position.dzr == 2 * tall.position.dzr - 65536L);
    CHECK(tall.fov == 10920 && wide.fov == tall.fov && tall.far_plane == 65536000L);
    CHECK(tall.near_plane == 6553L && wide.near_plane == 6553L);
    bounds.max[2] = 655360L;
    mm_studio_actor_preview_camera(&bounds, 200, 100, &deep);
    CHECK(deep.near_plane == 65536L && deep.position.dzr == tall.position.dzr + 589824L);
    bounds.max[0] = bounds.min[0];
    bounds.max[1] = bounds.min[1];
    mm_studio_actor_preview_camera(&bounds, 200, 100, &deep);
    CHECK(deep.position.dzr == bounds.max[2]);
    return 0;
}

int main(void)
{
    if (view_lifecycle() || view_tool_tag() || view_drawing() || view_frame_cache() || movie_only_presentation() ||
        studio_window_shortcuts() || studio_playback_commands() || studio_recording_and_actor_timing() ||
        studio_tool_commands() || studio_scene_tool_notices() || studio_rollover_cursors() || studio_movement_commands() ||
        studio_actor_placement_controls() || studio_creation_commands() || studio_actor_browser_choices() ||
        studio_browser_navigation() || studio_browser_text_rows() || studio_browser_labels() || studio_browser_popups() ||
        studio_browser_open_popups() || studio_browser_graphic_rows() ||
        studio_browser_lifecycle() ||
        studio_browser_launch() || studio_splot() ||
        studio_theater() || studio_navigation() || studio_shutdown() || studio_place_lifecycle() ||
        studio_movie_replacement() ||
        studio_movie_startup() || studio_title_display() || studio_text_control_layout() ||
        studio_text_control_creation() || studio_text_font_resolution() ||
        studio_browser_thumbnail_discovery() ||
        studio_browser_thumbnail_order() ||
        studio_camera_and_action_choices() || studio_action_preview() ||
        studio_text_format_commands() || studio_tool_sounds() ||
        studio_scroll_commands() || studio_scroll_refresh() || studio_scroll_setup() ||
        studio_presentation_damage() || studio_transition_copy() || movie_view_refresh() || authoring_refresh() ||
        view_tool_switch() || hover_cursors() ||
        hover_clipboard() || hover_listener() || movie_object_queries() || view_key_repeat() ||
        view_track_mouse() || view_placement() || view_mouse_down() || view_mouse_drag() || view_mouse_up() ||
        view_undo_commands() || registration() || choosing() || actor_edits() ||
        costume_batch() || studio_listener() || studio_recorder() || studio_text_easel() || studio_actor_easel() ||
        studio_easel_lifecycle() || studio_easel_launch() || studio_actor_preview_scene() || studio_actor_preview_camera() ||
        listener_actor_edits() || retime_after_scene_change() || actor_drag() ||
        scene_edits() || pasting() || clipboard() || insertion() || backgrounds())
        return 1;
    puts("Movie actor/scene edits, placement, sound defaults, clipboard and undo control passed");
    return 0;
}
