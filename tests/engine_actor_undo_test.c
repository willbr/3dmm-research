#include "mm/actor_undo.h"
#include "mm/movie_save.h"
#include "mm/frame_sound.h"
#include "mm/movie_rollcall.h"
#include "mm/scene_content.h"
#include "scene_member_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr,"undo check %d: %s\n",__LINE__,#c); exit(1); } } while (0)
typedef struct Fixture Fixture;
typedef struct Actor
{
    Fixture *fixture;
    MMActorOwner owner;
    int refs, reset;
} Actor;
typedef union RollCallBuffer
{
    void *alignment;
    unsigned char bytes[1024];
} RollCallBuffer;
static const char before[] = {'b',0,'f'};
static const char after[] = {'a',0,'t'};
struct Fixture
{
    MMMovieUndoContext base;
    MMActorUndoState state;
    MMActorUndoServices services;
    MMMovieScenes scenes;
    MMSceneOwner scene;
    MMMovieSaveState save_state;
    void *caption;
    SceneMemberMemory member_memory;
    MMActorEventTable empty_events;
    MMActorOwner create_snapshot;
    Actor old,incoming;
    char trace[128]; int count,fail,text,no_view,rename_failure,dead;
    MMMovieState movie;
    RollCallBuffer roll_buffers[2];
    unsigned roll_allocations;
    MMFrameSoundQueue sounds;
    MMFrameSoundRequest pending_sound;
    int assigned,selected,range_queries,cleared,flushes,plays,retained;
    int switch_refused, history_notices, cue_played, in_scene_scope;
    int create_refs,registered,created,reset;
    int indicators, fail_replay;
};
static void mark(Fixture *f,char c) { CHECK(!f->dead && f->count<126); f->trace[f->count++]=c; f->trace[f->count]=0; }
static Actor *live_actor(const Fixture *f)
{
    return mm_scene_member_at(&f->scene, MM_SCENE_ACTORS, 0);
}
static int matches(const MMMovieTitle *name,const void *text,MMU32 count)
{ return name->count==count && (!count || !memcmp(mm_movie_title_text(name),text,count*name->unit)); }
static int refuse_autosave(void *p)
{
    Fixture *f = p;
    CHECK(f->fail == 1 && f->scenes.index == 2 && f->scenes.open == f);
    ++f->switch_refused;
    return 0;
}
static void bind_runtime(void *, MMSceneRuntimeServices *);
static void bind_content(void *, MMSceneContentServices *);
static int with_scenes(void *p, MMMovieSceneOperation operation, void *request)
{
    Fixture *f = p;
    MMMovieSceneServices scenes = {0};
    int result;
    mark(f, 'S');
    if (f->fail == 1)
        f->scenes.index = 2;
    scenes.context = f;
    scenes.state = &f->scenes;
    scenes.autosave = refuse_autosave;
    scenes.bind_runtime = bind_runtime;
    scenes.bind_content = bind_content;
    CHECK(!f->in_scene_scope);
    f->in_scene_scope = 1;
    result = operation(request, &scenes);
    f->in_scene_scope = 0;
    return result;
}
static int idle(void *p) { (void)p; return 0; }
static void notice(void *p, int kind, int value)
{
    Fixture *f = p;
    if (kind == MM_SCENE_SOUND_INDICATOR && f->count >= 2 && f->trace[f->count - 2] == 'T')
    {
        CHECK(f->save_state.autosaveDirty && value == !!f->old.owner.runtime.state.nextEvent);
        if (f->state.sooner_later)
            CHECK(f->old.owner.runtime.time_frozen);
        mark(f, 'M');
        mark(f, 'K');
        ++f->indicators;
    }
    if (kind == MM_SCENE_INVALIDATE_VIEWS_AND_SCROLLBARS)
    {
        CHECK(f->trace[f->count - 1] == 'I' && f->state.has_scene_last &&
              f->scene.data.lastFrame == f->state.scene_last);
        mark(f, 'B');
    }
}
static const MMActorOwner *scene_actor_owner(void *p, void *actor)
{
    Actor *a = actor;
    CHECK(a->fixture == p);
    return &a->owner;
}
static void bind_range_actor(void *p, MMActorPlaybackServices *out)
{
    Actor *actor = p;
    Fixture *f = actor->fixture;
    MMActorPlaybackServices playback = {0};
    CHECK(actor == live_actor(f) && !f->state.actor);
    if (f->state.track.track.events)
        CHECK(f->save_state.autosaveDirty && f->indicators == f->range_queries + 1);
    mark(f, 'I');
    ++f->range_queries;
    playback.owner = &actor->owner;
    playback.timeline.motion = mm_actor_track_motion_services();
    *out = playback;
}
static int seek_caption(void *p, MMTextBoxRuntimeApply apply, void *context)
{
    Fixture *f = p;
    (void)apply;
    CHECK(*(const MMI32 *)context == f->base.frame && f->scene.runtime.publication.phase == MM_MOVIE_FRAME_PREPARED);
    return -2;
}
static void bind_runtime(void *scene, MMSceneRuntimeServices *out)
{
    Fixture *f = scene;
    MMSceneRuntimeServices runtime = {0};
    CHECK(f->in_scene_scope);
    mark(f, 'G');
    if (f->fail == 2)
    {
        MMSceneMemberList *members = &f->scene.members[MM_SCENE_TEXTS];
        f->caption = f;
        members->count = 1;
        members->storage.buffers[0].data = (unsigned char *)&f->caption;
    }
    runtime.context = f;
    runtime.events.context = f;
    runtime.events.owner = &f->scene;
    runtime.events.actor_owner = scene_actor_owner;
    runtime.events.bind_actor_playback = bind_range_actor;
    runtime.events.with_caption = seek_caption;
    runtime.playing = runtime.recording = idle;
    runtime.notice = notice;
    *out = runtime;
}
static void clear(void *p)
{
    Fixture *f = p;
    CHECK(!f->in_scene_scope && f->scene.data.currentFrame == f->base.frame &&
          f->scene.runtime.publication.phase == MM_MOVIE_FRAME_PARTIAL && !f->flushes);
    mark(f, 'C');
    ++f->cleared;
    f->dead = !f->retained;
}
static void history_notice(void *p, int mode)
{
    Fixture *f = p;
    CHECK(f->cleared == 1 && mode == MM_MOVIE_UNDO_DISABLED);
    ++f->history_notices;
}
static void bind_history(void *p, MMMovieUndoServices *out)
{
    MMMovieUndoServices services = {0};
    services.context = p;
    services.clear = clear;
    services.notify = history_notice;
    *out = services;
}
static MMFrameSoundQueue *sound_queue(void *p)
{
    Fixture *f = p;
    CHECK(!f->sounds.count && f->scene.data.currentFrame == f->base.frame &&
          f->scene.runtime.publication.phase == MM_MOVIE_FRAME_COMMITTED);
    f->sounds.count = 1;
    return &f->sounds;
}
static void release_cue(void *p)
{
    Fixture *f = p;
    CHECK(!f->sounds.count);
    if (!f->cue_played)
    {
        mark(f, 'F');
        ++f->flushes;
    }
    f->cue_played = 0;
}
static void play_cue(void *p, const MMFrameSoundRequest *request)
{
    Fixture *f = p;
    CHECK(request->sound == f && !f->sounds.count);
    mark(f, 'P');
    ++f->plays;
    f->cue_played = 1;
}
static void retain(void *p,void *actor)
{ Fixture *f=(Fixture *)p; mark(f,'R'); CHECK(actor && (actor==f->state.actor || actor==live_actor(f))); ++((Actor *)actor)->refs; }
static void release(void *p,void *actor)
{
    Fixture *f = p;
    Actor *a = actor;
    mark(f, 'D');
    CHECK(a->fixture == f && a->refs > 0);
    CHECK(f->state.actor == a || (f->fail == 3 && a == &f->old));
    --a->refs;
}
static MMActorOwner *owner(void *p, void *actor)
{
    Actor *a = actor;
    CHECK(a->fixture == p);
    return &a->owner;
}
static MMI32 actor_id(void *p, void *actor)
{
    return owner(p, actor)->runtime.actor;
}
static void retain_scene_actor(void *p, void *actor)
{
    Fixture *f = p;
    Actor *a = actor;
    CHECK(a == f->state.actor && a->refs > 0);
    ++a->refs;
}
static void release_scene_actor(void *p, void *actor)
{
    Actor *a = actor;
    CHECK(a->fixture == p && a->refs > 0);
    --a->refs;
}
static void bind_scene_actor(void *p, void *actor)
{
    Fixture *f = p;
    MMActorRuntime *runtime = &owner(p, actor)->runtime;
    CHECK(actor == f->state.actor && runtime->actor == f->state.actor_id);
    mark(f, 'A');
    runtime->scene = f;
    runtime->body = &f->scene;
}
static int costume_for_seek(void *p) { (void)p; return 1; }
static void bind_membership_playback(void *p, MMActorPlaybackServices *out)
{
    Actor *a = p;
    MMActorPlaybackServices playback = {0};
    playback.owner = &a->owner;
    playback.timeline.motion = mm_actor_track_motion_services();
    playback.effects.reset_costume = costume_for_seek;
    *out = playback;
}
static int ready(void *p, void *actor)
{
    Fixture *f = p;
    CHECK(actor == f->state.actor);
    return f->fail != 3;
}
static int add_roll(void *p, void *actor, int template_name)
{
    Fixture *f = p;
    CHECK(actor == f->state.actor && template_name);
    return 1;
}
static void remove_roll(void *p, void *actor, int delete_if_only)
{
    Fixture *f = p;
    CHECK(!delete_if_only && actor != live_actor(f));
    if (actor != f->state.actor)
        mark(f, 'X');
}
static int scene_view_mode(void *p)
{
    Fixture *f = p;
    return f->no_view ? -1 : f->text;
}
static void ignore_effect(void *p) { (void)p; }
static void hilite(void *p, void *actor, int selected)
{
    CHECK(((Actor *)actor)->fixture == p);
    (void)selected;
}
static void selection_notice(void *p)
{
    Fixture *f = p;
    CHECK(f->scene.selected_actor == live_actor(f));
    if (f->state.sooner_later && f->state.track.track.events)
        CHECK(!f->old.owner.runtime.time_frozen);
    mark(f, 'Q');
    ++f->selected;
}
static void hide_actor(void *p, void *actor)
{
    CHECK(actor != live_actor(p));
    owner(p, actor)->runtime.state.onStage = 0;
}
static void bind_content(void *scene, MMSceneContentServices *out)
{
    Fixture *f = scene;
    MMSceneContentServices content = {0};
    CHECK(f->in_scene_scope);
    content.context = f;
    content.events.context = f;
    content.events.owner = &f->scene;
    content.events.owners.context = f;
    content.events.owners.release = release_scene_actor;
    content.events.bind_actor = bind_scene_actor;
    content.events.bind_actor_playback = bind_membership_playback;
    content.selection.context = f;
    content.selection.owner = &f->scene;
    content.selection.view_mode = scene_view_mode;
    content.selection.hilite = hilite;
    content.selection.invalidate = ignore_effect;
    content.selection.action_menu = selection_notice;
    content.retain = retain_scene_actor;
    content.actor_id = actor_id;
    content.actor_ready = ready;
    content.hide_actor = hide_actor;
    content.add_roll = add_roll;
    content.remove_roll = remove_roll;
    content.end_placement = content.indicator = content.invalidate = ignore_effect;
    *out = content;
}
static void *resize_rollcall(void *p, void *data, MMU32 previous, MMU32 size, int priority)
{
    Fixture *f = p;
    (void)previous;
    (void)priority;
    if (f->rename_failure || size > sizeof(f->roll_buffers[0].bytes))
        return NULL;
    if (data)
        return data;
    CHECK(f->roll_allocations < 2);
    return f->roll_buffers[f->roll_allocations++].bytes;
}
static void release_rollcall(void *p, void *data, MMU32 size)
{
    (void)p;
    (void)data;
    (void)size;
}
static void seed_rollcall(Fixture *f, unsigned unit, const void *name, MMU32 count)
{
    MMStorageAllocator allocator = {NULL, resize_rollcall, release_rollcall};
    MMRollCallActor row = {0};
    allocator.context = f;
    f->roll_allocations = 0;
    CHECK(mm_rollcall_table_init(&f->movie.actors, sizeof(row), unit, 0, 0, &allocator) == MM_STORAGE_OK);
    row.data.actor_id = 7;
    CHECK(mm_rollcall_table_add(&f->movie.actors, name, count, &row));
    row.data.actor_id = 9;
    CHECK(mm_rollcall_table_add(&f->movie.actors, name, count, &row));
}
static int rollcall_matches(const Fixture *f, MMI32 id, const void *text, MMU32 count)
{
    const void *name;
    MMU32 length;
    return mm_movie_rollcall_name(&f->movie.actors, id, &name, &length) && length == count &&
           (!count || !memcmp(name, text, count * f->movie.actors.unit));
}
static void rollcall_changed(void *p)
{
    Fixture *f = p;
    mark(f, 'W');
    ++f->assigned;
}
static void bind_rollcall(void *p, void *movie, MMMovieRollCallServices *out)
{
    Fixture *f = p;
    MMMovieRollCallServices rollcall = {0};
    CHECK(movie == f);
    rollcall.context = f;
    rollcall.data = &f->movie;
    rollcall.changed = rollcall_changed;
    *out = rollcall;
}
static void release_body(void *p, void *body)
{
    Fixture *f = p;
    CHECK(body == &f->scene);
}
static void reset_membership_lifetime(void *p)
{
    Actor *a = p;
    Fixture *f = a->fixture;
    CHECK(a == f->state.actor && a != live_actor(f) && !a->owner.runtime.scene && !a->owner.runtime.body);
    mark(f, 'Z');
    ++a->reset;
}
static void recording(void *p, int enabled)
{
    ((Actor *)p)->owner.runtime.recording.recording = enabled;
}
static void bind_reset_route(void *p, void *actor, MMActorRouteEditServices *out)
{
    MMActorRouteEditServices route = {0};
    CHECK(owner(p, actor)->runtime.state.frame == 2147483647L);
    route.edits.context = actor;
    route.life_dirty = reset_membership_lifetime;
    route.default_costume = ignore_effect;
    route.recording = recording;
    *out = route;
}
static int invoke(void *p)
{
    Fixture *f=(Fixture *)p;
    return mm_actor_undo_toggle(&f->state,&f->services);
}
static int reset_track_costume(void *p)
{
    Fixture *f = p;
    if (f->fail_replay)
    {
        f->fail_replay = 0;
        return -1;
    }
    return 1;
}

static int apply_track_event(void *p, MMI32 index)
{
    Fixture *f = p;
    MMActorEvent event;
    CHECK(mm_actor_events_get_fixed(f->old.owner.track.events, index, &event));
    CHECK(event.aet == MM_ACTOR_SOUND);
    return 1;
}

static void bind_track_edit(void *p, void *actor, MMActorSubrouteEditServices *out)
{
    Fixture *f = p;
    MMActorSubrouteEditServices edit = {0};
    CHECK(actor == live_actor(f));
    mark(f, 'T');
    edit.live = &f->old.owner;
    edit.timeline.motion = mm_actor_track_motion_services();
    edit.playback.context = f;
    edit.playback.reset_costume = reset_track_costume;
    edit.playback.apply_event = apply_track_event;
    f->fail_replay = f->fail == 5;
    *out = edit;
}

static void init(Fixture *f)
{
    MMActorUndoServices *s;
    MMSceneTrack *starts;
    const MMSceneTrackEvent start = {0, MM_SCENE_ADD_ACTOR};
    void *actor = &f->old;
    memset(f,0,sizeof(*f)); s=&f->services; s->context=f;
    s->invoke_undo=invoke; s->runtime.with_scenes=with_scenes;
    s->runtime.bind_history=bind_history; s->runtime.sound_queue=sound_queue;
    s->actors.context = f;
    s->actors.owner = owner;
    s->actors.retain = retain;
    s->actors.release = release;
    s->actors.release_body = release_body;
    s->actors.route_services = bind_reset_route;
    s->bind_rollcall = bind_rollcall;
    s->bind_track_edit = bind_track_edit;
    mm_movie_undo_context_init(&f->base); CHECK(mm_actor_undo_init(&f->state,&f->base,1));
    seed_rollcall(f, 1, after, sizeof(after));
    f->old.fixture = f->incoming.fixture = f;
    f->old.refs = f->incoming.refs = 1;
    mm_actor_owner_init(&f->old.owner);
    mm_actor_owner_init(&f->incoming.owner);
    f->old.owner.runtime.actor = f->incoming.owner.runtime.actor = 7;
    f->old.owner.runtime.first = f->incoming.owner.runtime.first = 1;
    f->old.owner.runtime.last = 25;
    f->incoming.owner.runtime.last = 33;
    f->old.owner.track.events = f->incoming.owner.track.events = &f->empty_events;
    f->old.owner.runtime.scene = f;
    f->old.owner.runtime.body = &f->scene;
    f->base.movie=f; f->state.actor=&f->incoming; f->state.actor_id=7; f->base.scene=3;
    f->base.frame=11; f->state.last_frame=22;
    f->scenes.open = f;
    f->scenes.index = f->base.scene;
    mm_frame_sound_queue_prepare(&f->sounds);
    f->sounds.duration = MM_FRAME_SOUND_LONG;
    f->pending_sound.sound = f;
    f->sounds.storage.buffers[0].data = (unsigned char *)&f->pending_sound;
    f->sounds.storage.buffers[0].capacity = sizeof(f->pending_sound);
    f->sounds.release = release_cue;
    f->sounds.output.context = f;
    f->sounds.output.begin = f->sounds.output.end = ignore_effect;
    f->sounds.output.play = play_cue;
    init_scene_members(&f->scene, &f->member_memory);
    mm_scene_owner_set_movie(&f->scene, f, &f->save_state);
    starts = &f->scene.tracks[MM_SCENE_STARTS];
    starts->storage.min_grow[0] = starts->storage.min_grow[1] = 0;
    CHECK(mm_scene_track_insert(starts, 0, sizeof(actor), &actor, &start));
    CHECK(mm_scene_member_append(&f->scene, MM_SCENE_ACTORS, actor));
    f->scene.runtime.disabled |= MM_SCENE_EFFECT_ACTORS;
    f->scene.data.currentFrame = 0;
    f->scene.data.lastFrame = 30;
}
static void init_tracks(Fixture *f)
{
    f->state.actor = NULL;
    f->old.owner.runtime.first = f->old.owner.runtime.state.frame = f->base.frame;
    f->state.track.first = f->base.frame;
    f->old.owner.track.events = mm_actor_events_create(NULL, 0, 0);
    f->state.track.track.events = mm_actor_events_create(NULL, 0, 0);
    CHECK(f->old.owner.track.events && f->state.track.track.events);
}

static void dispose_tracks(Fixture *f)
{
    mm_actor_track_dispose(&f->old.owner.track, NULL);
    mm_actor_undo_dispose(&f->state, &f->services);
}

static void add_marker_cue(Fixture *f)
{
    MMActorEvent event = {0};
    const MMActorSound cue = {0};
    const MMActorRoutePoint point = {0};
    f->old.owner.track.route = mm_actor_path_create(NULL, 1, 0);
    CHECK(f->old.owner.track.route && mm_actor_path_insert(f->old.owner.track.route, 0, &point));
    event.aet = MM_ACTOR_SOUND;
    event.nfrm = f->base.frame;
    CHECK(mm_actor_events_insert(f->state.track.track.events, 0, sizeof(cue), &cue, &event));
}
static MMActorUndoState *create_undo(void *p,void **undo)
{
    Fixture *f=(Fixture *)p; mark(f,'U'); ++f->created;
    if (f->fail==1) return NULL;
    CHECK(mm_actor_undo_init(&f->state,&f->base,1));
    f->create_refs=1; *undo=f;
    return &f->state;
}
static void retain_create(void *p,void *actor)
{
    Fixture *f=(Fixture *)p;
    CHECK(actor==&f->incoming && f->state.actor==actor && !f->state.actor_id && !f->state.sound && !f->state.name.count);
    mark(f,'a'); ++f->incoming.refs;
}
static int register_undo(void *p,void *undo)
{
    Fixture *f=(Fixture *)p; CHECK(undo==f && f->state.actor==&f->incoming && f->state.actor_id==29 && f->state.sound);
    CHECK(!f->state.name.count || matches(&f->state.name,before,sizeof(before)));
    mark(f,'j'); if (f->fail==2) return 0; ++f->create_refs; ++f->registered; return 1;
}
static void clear_create(void *p) { Fixture *f=(Fixture *)p; mark(f,'c'); ++f->cleared; }
static void release_create(void *p,void *undo)
{ Fixture *f=(Fixture *)p; CHECK(undo==f && f->create_refs>0); mark(f,'d'); if (!--f->create_refs) --f->incoming.refs; }
static MMActorOwner *create_owner(void *p,void *actor)
{
    Fixture *f=(Fixture *)p;
    CHECK(actor==&f->incoming);
    return &f->create_snapshot;
}
static void reset_create(void *p)
{
    Fixture *f=(Fixture *)p;
    CHECK(f->create_refs==1 && f->registered && !f->create_snapshot.runtime.scene);
    mark(f,'z');
    ++f->reset;
}
static void clear_recording(void *p,int recording)
{
    ((Fixture *)p)->create_snapshot.runtime.recording.recording=recording;
}
static void default_costume(void *p) { (void)p; }
static void route_services(void *p,void *actor,MMActorRouteEditServices *route)
{
    Fixture *f=(Fixture *)p;
    CHECK(actor==&f->incoming);
    memset(route,0,sizeof(*route));
    route->edits.context=f;
    route->life_dirty=reset_create;
    route->recording=clear_recording;
    route->default_costume=default_costume;
}
int main(void)
{
    Fixture f; MMActorUndoCreateServices c; MMActorOwnerServices actors; int mode,fail,result;
    MMActorEventTable *live_events, *saved_events;
    void *start_actor;
    unsigned unit,i;
    unsigned short text_units[255];
    unsigned char text_bytes[255];
    char long_name[180];
    memset(long_name, 'r', sizeof(long_name));
    long_name[2] = 0;
    init(&f);
    f.old.owner.runtime.recording.recording = 1;
    CHECK(mm_actor_undo_toggle(&f.state,&f.services));
    CHECK(!strcmp(f.trace,"SGFRAQQDGIZF") && f.state.actor==&f.old && live_actor(&f)==&f.incoming);
    CHECK(mm_scene_track_get_object(&f.scene.tracks[MM_SCENE_STARTS], 0, &start_actor) && start_actor == &f.incoming);
    CHECK(f.scene.data.lastFrame == 33 && f.range_queries == 1);
    CHECK(f.old.refs==1 && f.incoming.refs==1 && f.old.reset==1);
    CHECK(!f.old.owner.runtime.scene && !f.old.owner.runtime.body && !f.old.owner.runtime.recording.recording);
    init(&f);
    f.fail = 3;
    CHECK(!mm_actor_undo_toggle(&f.state, &f.services));
    CHECK(f.state.actor == &f.incoming && live_actor(&f) == &f.old && f.old.refs == 1 && f.incoming.refs == 1);
    CHECK(mm_scene_track_get_object(&f.scene.tracks[MM_SCENE_STARTS], 0, &start_actor) && start_actor == &f.old);
    CHECK(f.old.owner.runtime.scene == &f && !f.old.reset && !f.range_queries);
    f.fail = 0;
    CHECK(mm_actor_undo_toggle(&f.state, &f.services) && f.state.actor == &f.old && live_actor(&f) == &f.incoming);
    init(&f);
    init_tracks(&f);
    add_marker_cue(&f);
    f.state.has_scene_last = 1;
    f.state.scene_last = 13;
    f.scene.data.lastFrame = 27;
    CHECK(mm_actor_undo_toggle(&f.state, &f.services));
    CHECK(!strcmp(f.trace, "SGFGTGMKQGIBF") && live_actor(&f) == &f.old &&
          f.scene.data.lastFrame == 13 && f.state.scene_last == 27);
    CHECK(f.save_state.autosaveDirty && f.indicators == 1 && f.old.owner.runtime.state.nextEvent == 1);
    live_events = f.old.owner.track.events;
    saved_events = f.state.track.track.events;
    mm_movie_save_mark_edit(&f.save_state, 0);
    f.fail = 5;
    CHECK(!mm_actor_undo_redo(&f.state, &f.services) && f.scene.data.lastFrame == 13 && f.state.scene_last == 27);
    CHECK(!f.save_state.autosaveDirty && f.indicators == 1 && f.range_queries == 1);
    CHECK(f.old.owner.track.events == live_events && f.state.track.track.events == saved_events);
    CHECK(f.old.owner.runtime.state.frame == 11 && f.old.owner.runtime.state.nextEvent == 1);
    f.fail = 0;
    CHECK(mm_actor_undo_redo(&f.state, &f.services) && f.scene.data.lastFrame == 27 && f.state.scene_last == 13);
    CHECK(f.save_state.autosaveDirty && f.indicators == 2 && !f.old.owner.runtime.state.nextEvent);
    dispose_tracks(&f);
    init(&f);
    init_tracks(&f);
    f.state.sooner_later = f.state.select_in_actor_view = 1;
    f.old.owner.runtime.time_frozen = 1;
    CHECK(mm_actor_undo_toggle(&f.state, &f.services));
    CHECK(f.scene.data.currentFrame == 11 && !f.old.owner.runtime.time_frozen && !strcmp(f.trace, "SGFTGMKQGIF"));
    f.old.owner.runtime.time_frozen = 1;
    f.fail = 5;
    CHECK(!mm_actor_undo_redo(&f.state, &f.services));
    CHECK(f.scene.data.currentFrame == 22 && f.base.frame == 11 && f.old.owner.runtime.time_frozen);
    f.fail = 0;
    CHECK(mm_actor_undo_redo(&f.state, &f.services));
    CHECK(f.scene.data.currentFrame == 22 && f.base.frame == 11 && !f.old.owner.runtime.time_frozen && live_actor(&f) == &f.old);
    dispose_tracks(&f);
    for (mode = 0; mode < 4; ++mode)
    {
        init(&f);
        init_tracks(&f);
        f.state.sound = 1;
        f.text = mode == 1;
        f.no_view = mode == 2;
        f.fail = mode == 3 ? 5 : 0;
        CHECK(mm_actor_undo_toggle(&f.state, &f.services) == (mode != 3));
        CHECK(f.selected == (mode == 0) && f.plays == (mode != 3) && f.flushes == 1 + (mode == 3));
        CHECK(f.scene.selected_actor == (mode == 0 ? &f.old : NULL));
        CHECK(f.save_state.autosaveDirty == (mode != 3) && f.indicators == (mode != 3));
        CHECK(live_actor(&f) == &f.old);
        CHECK(mm_actor_undo_redo(&f.state, &f.services) == (mode != 3));
        CHECK(f.plays == (mode == 3 ? 0 : 2));
        dispose_tracks(&f);
    }
    init(&f);
    init_tracks(&f);
    f.no_view = 1;
    CHECK(mm_actor_undo_toggle(&f.state, &f.services) && f.scene.selected_actor == &f.old && f.selected == 1);
    dispose_tracks(&f);
    init(&f);
    init_tracks(&f);
    f.state.actor_id = 9;
    saved_events = f.state.track.track.events;
    CHECK(!mm_actor_undo_toggle(&f.state, &f.services) && f.state.track.track.events == saved_events);
    CHECK(!strcmp(f.trace, "SGFF") && !f.scene.selected_actor && !f.save_state.autosaveDirty);
    dispose_tracks(&f);
    init(&f);
    init_tracks(&f);
    CHECK(mm_actor_undo_set_name(&f.state, long_name, sizeof(long_name)));
    f.rename_failure = 1;
    CHECK(!mm_actor_undo_toggle(&f.state, &f.services) && !strcmp(f.trace, "SGFF"));
    CHECK(matches(&f.state.name, long_name, sizeof(long_name)) && rollcall_matches(&f, 7, after, sizeof(after)));
    f.rename_failure = 0;
    f.fail = 5;
    CHECK(!mm_actor_undo_toggle(&f.state, &f.services));
    CHECK(matches(&f.state.name, long_name, sizeof(long_name)) && rollcall_matches(&f, 7, after, sizeof(after)));
    f.fail = 0;
    CHECK(mm_actor_undo_toggle(&f.state, &f.services));
    CHECK(matches(&f.state.name, after, sizeof(after)) && rollcall_matches(&f, 7, long_name, sizeof(long_name)));
    CHECK(mm_actor_undo_redo(&f.state, &f.services));
    CHECK(matches(&f.state.name, long_name, sizeof(long_name)) && rollcall_matches(&f, 7, after, sizeof(after)));
    dispose_tracks(&f);
    for (mode=0;mode<64;++mode)
    {
        init(&f); f.state.sound=(mode&2)!=0;
        f.text=(mode&4)!=0; f.no_view=(mode&8)!=0; f.rename_failure=(mode&16)!=0;
        if (mode&1)
            CHECK(mm_actor_undo_set_name(&f.state, f.rename_failure ? long_name : before,
                                         f.rename_failure ? sizeof(long_name) : sizeof(before)));
        if (mode&32) f.incoming.owner.runtime.actor=9;
        CHECK(mm_actor_undo_toggle(&f.state,&f.services));
        CHECK(f.state.actor==&f.old && f.old.reset==1 && live_actor(&f)==&f.incoming);
        CHECK(f.state.actor_id==f.incoming.owner.runtime.actor && f.old.refs==1 && f.incoming.refs==1);
        CHECK(f.selected==(!(mode&32) + (!f.text && !f.no_view)) && f.plays==f.state.sound && f.flushes==2-f.state.sound);
        CHECK(matches(&f.state.name,after,(mode&1)?sizeof(after):0));
        CHECK(f.assigned==((mode&1) && !f.rename_failure));
        CHECK(rollcall_matches(&f, f.state.actor_id, f.assigned ? before : after, sizeof(after)));
    }
    for (fail=1;fail<=4;++fail)
    {
        init(&f); f.fail=fail; f.incoming.owner.runtime.actor=9;
        if (fail == 4)
            CHECK(mm_rollcall_table_delete(&f.movie.actors, 0));
        CHECK(mm_actor_undo_set_name(&f.state,before,sizeof(before)));
        result=mm_actor_undo_toggle(&f.state,&f.services); CHECK(result==(fail==4));
        if (fail==1) CHECK(!strcmp(f.trace,"S") && !f.cleared && f.switch_refused == 1 && f.scenes.index == 2);
        if (fail==2) CHECK(!strcmp(f.trace,"SGC") && f.dead && f.cleared==1 && f.history_notices == 1);
        if (fail==3)
        {
            CHECK(f.state.actor == &f.incoming && f.state.actor_id == 9 && f.incoming.refs == 1 && !f.old.refs);
            CHECK(!live_actor(&f) && !f.scene.tracks[MM_SCENE_STARTS].rows.count && !f.range_queries && !f.old.reset);
            CHECK(matches(&f.state.name,after,sizeof(after)) && rollcall_matches(&f, 9, before, sizeof(before)));
        }
        if (fail==4) CHECK(matches(&f.state.name,before,sizeof(before)) && !f.assigned && !f.cleared);
    }
    init(&f); f.state.actor=NULL; CHECK(mm_actor_undo_toggle(&f.state,&f.services));
    CHECK(!strcmp(f.trace,"SGFRXGZF") && !live_actor(&f) && f.state.actor==&f.old && f.old.refs==1);
    CHECK(!f.scene.tracks[MM_SCENE_STARTS].rows.count);
    init(&f);
    CHECK(mm_group_delete(&f.scene.tracks[MM_SCENE_STARTS].rows, 0) == MM_STORAGE_OK);
    mm_scene_member_remove(&f.scene, MM_SCENE_ACTORS, 0);
    f.old.refs = 0;
    CHECK(mm_actor_undo_toggle(&f.state,&f.services) && !f.state.actor && live_actor(&f)==&f.incoming && !f.old.reset);
    for (fail=0;fail<4;++fail)
    {
        init(&f); f.state.sooner_later=1; f.fail=fail; f.retained=1;
        CHECK(mm_actor_undo_redo(&f.state,&f.services)==!fail);
        CHECK(f.scene.data.currentFrame == (fail == 1 ? 0 : 22) && f.base.frame == 11 &&
              f.state.actor == (fail ? &f.incoming : &f.old));
    }
    init(&f); CHECK(mm_actor_undo_redo(&f.state,&f.services) && f.scene.data.currentFrame == 11);
    init(&f); f.state.actor=NULL; mm_actor_undo_set_actor(&f.state,&f.incoming,&f.services);
    CHECK(f.state.actor==&f.incoming && f.incoming.refs==2); mm_actor_undo_dispose(&f.state,&f.services);
    CHECK(!f.state.actor && f.incoming.refs==1); mm_actor_undo_dispose(&f.state,&f.services); CHECK(f.incoming.refs==1);
    for (mode=0;mode<2;++mode) for (fail=0;fail<3;++fail)
    {
        init(&f); f.fail=fail; memset(&c,0,sizeof(c)); c.context=&f;
        c.create=create_undo; c.add=register_undo; c.clear=clear_create; c.release=release_create;
        memset(&actors,0,sizeof(actors));
        actors.context=&f; actors.owner=create_owner; actors.retain=retain_create; actors.route_services=route_services;
        mm_actor_runtime_init(&f.create_snapshot.runtime);
        f.create_snapshot.runtime.state.frame=11;
        f.create_snapshot.runtime.scene=&f;
        f.create_snapshot.runtime.recording.recording=1;
        CHECK(mm_actor_undo_create(&f.incoming,29,1,mode?before:NULL,mode?sizeof(before):0,&actors,&c)==!fail);
        CHECK(f.created==1 && f.reset==!fail && f.incoming.refs==(fail?1:2));
        CHECK(!strcmp(f.trace,fail==1?"U":fail==2?"Uajcd":"Uajdz"));
        if (fail!=1) CHECK(matches(&f.state.name,before,mode?sizeof(before):0));
        if (!fail)
            CHECK(f.create_refs==1 && !f.create_snapshot.runtime.scene &&
                  !f.create_snapshot.runtime.recording.recording && f.create_snapshot.runtime.state.frame==2147483647L);
        else
            CHECK(f.create_snapshot.runtime.scene==&f && f.create_snapshot.runtime.recording.recording &&
                  f.create_snapshot.runtime.state.frame==11);
    }
    for (i=0;i<255;++i) { text_units[i]=(unsigned short)(i==3?0:0x3a9+i); text_bytes[i]=(unsigned char)(i==3?0:128+i); }
    for (unit=1;unit<=2;++unit)
    {
        init(&f); CHECK(mm_actor_undo_init(&f.state,&f.base,unit));
        CHECK(f.state.base==&f.base && !f.state.actor && !f.state.name.count && f.state.name.unit==unit);
        CHECK(mm_actor_undo_set_name(&f.state,unit==1?(const void *)text_bytes:(const void *)text_units,255));
        CHECK(f.state.name.count==255 && !memcmp(mm_movie_title_text(&f.state.name),unit==1?(const void *)text_bytes:(const void *)text_units,255*unit));
        CHECK(!mm_actor_undo_set_name(&f.state,text_units,256) && f.state.name.count==255);
        CHECK(!mm_actor_undo_init(&f.state,&f.base,4) && f.state.name.count==255);
    }
    init(&f);
    CHECK(mm_actor_undo_init(&f.state,&f.base,2) && mm_rollcall_table_dispose(&f.movie.actors) == MM_STORAGE_OK);
    seed_rollcall(&f, 2, text_units + 2, 5);
    f.state.actor=&f.incoming; f.state.actor_id=f.incoming.owner.runtime.actor;
    CHECK(mm_actor_undo_set_name(&f.state,text_units,255));
    CHECK(mm_actor_undo_toggle(&f.state,&f.services));
    CHECK(matches(&f.state.name,text_units+2,5) && rollcall_matches(&f, 7, text_units, 255));
    CHECK(mm_actor_undo_redo(&f.state,&f.services));
    CHECK(matches(&f.state.name,text_units,255) && rollcall_matches(&f, 7, text_units + 2, 5));
    init(&f); f.state.sooner_later=1;
    CHECK(mm_actor_undo_set_name(&f.state,before,sizeof(before)));
    CHECK(mm_actor_undo_redo(&f.state,&f.services) && f.base.frame == 11 && f.scene.data.currentFrame == 22);
    CHECK(f.state.actor==&f.old && matches(&f.state.name,after,sizeof(after)) && f.old.refs==1 && f.incoming.refs==1);
    mm_actor_undo_dispose(&f.state,&f.services); CHECK(!f.state.actor && !f.old.refs && matches(&f.state.name,after,sizeof(after)));
    puts("actor undo C89 checks passed"); return 0;
}
