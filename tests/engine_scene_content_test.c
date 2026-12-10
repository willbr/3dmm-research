#include "mm/scene_content.h"
#include "mm/frame_sound.h"
#include "mm/actor_clipboard.h"
#include "mm/movie_edit.h"
#include "mm/movie_content.h"
#include "mm/movie_save.h"
#include "mm/text_box_border.h"
#include "actor_stage_owner_fixture.h"
#include "scene_member_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x)                                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(x))                                                                                                      \
        {                                                                                                              \
            fprintf(stderr, "Scene content line %d\n", __LINE__);                                                      \
            exit(1);                                                                                                   \
        }                                                                                                              \
    } while (0)
typedef struct Test Test;
typedef struct Obj
{
    Test *test;
    int refs, id, text, ready, bound, roll, hidden, selected, height;
    MMTextBoxState caption;
    MMTextBoxRuntime caption_runtime;
    int caption_view;
    StageOwnerFixture stage;
} Obj;
typedef struct Undo
{
    MMSceneActorUndo actor;
    MMSceneTextUndo text;
    int refs, istext;
} Undo;
struct Test
{
    MMMovieSaveState save_state;
    MMSceneContentServices s;
    MMSceneContentUndoServices us;
    MMMovieScenes scenes;
    MMSceneOwner owner;
    MMFrameSoundQueue sounds;
    MMFrameSoundRequest pending_sound;
    SceneMemberMemory members;
    MMSceneTrack *starts;
    Undo *active;
    Obj *seek_failure_exempt;
    int live, undo_live, next_id, dirty, invalid, indicator, updated, placement, bind_fail, seek_actor_fail,
        seek_text_fail, insert_fail, roll_fail, roll_calls;
    int paste_diagnostics, new_fail, commit_fail, clears, not_undoable, dup_fail, dups, switched, switch_fail,
        seek_calls, seek_fail, flushes, history_notices, capture_fail, rebuild_fail, issues[7];
    int caption_frame_reads, caption_attach_fail, caption_place_fail;
    int movie_edit_scope, movie_edit_binds, clipboard_view_missing, clipboard_save_attempts, paste_text;
    int caption_create_fail, caption_missing;
    int actor_cache_ops, actor_nuked;
    const MMMovieSaveServices *clipboard_save;
    int log[512], used;
};
static void note(Test *t, int n)
{
    CHECK(t->used < 512);
    t->log[t->used++] = n;
}
static Obj *new_obj(Test *t, int text)
{
    Obj *o = (Obj *)calloc(1, sizeof(*o));
    CHECK(o);
    o->test = t;
    mm_actor_owner_init(&o->stage.owner);
    o->refs = 1;
    o->id = -1;
    o->text = text;
    o->ready = 1;
    ++t->live;
    return o;
}
static void retain(void *p, void *object)
{
    Obj *o = (Obj *)object;
    (void)p;
    CHECK(o && o->refs > 0);
    ++o->refs;
}
static void release(void *p, void *object)
{
    Test *t = (Test *)p;
    Obj *o = (Obj *)object;
    CHECK(o && o->refs > 0);
    note(t, 1);
    if (!--o->refs)
    {
        if (o->stage.owner.track.events)
            stage_fixture_dispose(&o->stage);
        --t->live;
        free(o);
    }
}
static MMActorOwner *actor_owner(void *p, void *object)
{
    (void)p;
    return &((Obj *)object)->stage.owner;
}
static void retain_actor_resource(void *p, void *resource)
{
    Test *t = p;
    CHECK(!resource || resource == &t->owner);
}
static void release_actor_resource(void *p, void *object)
{
    Test *t = p;
    if (object != &t->owner)
        release(p, object);
}
static void bind_actor_route(void *p, void *object, MMActorRouteEditServices *route)
{
    Obj *o = object;
    (void)p;
    *route = stage_fixture_services(&o->stage).subroute.route;
}
static void *resize_starts(void *p, void *old, MMU32 old_bytes, MMU32 bytes, int priority)
{
    Test *t = (Test *)p;
    (void)old_bytes;
    (void)priority;
    return t->insert_fail ? NULL : realloc(old, (size_t)bytes);
}
static void release_starts(void *p, void *data, MMU32 bytes)
{
    (void)p;
    (void)bytes;
    free(data);
}
static void bind(void *p, void *object)
{
    Test *t = (Test *)p;
    Obj *o = (Obj *)object;
    o->bound = 1;
    o->ready = !t->bind_fail;
    o->stage.owner.runtime.scene = t;
    o->stage.owner.runtime.body = o->ready ? &t->owner : NULL;
    note(t, 6);
}
static int fail_actor_seek(void *p)
{
    Obj *actor = p;
    Test *t = actor->test;
    return t->seek_actor_fail && actor != t->seek_failure_exempt ? -2 : 0;
}
static int seek_actor_event(void *p, MMI32 index)
{
    Obj *actor = p;
    return stage_fixture_apply(&actor->stage, &actor->stage.owner.runtime.state, index);
}
static int actor_effect_ok(void *p)
{
    (void)p;
    return 1;
}
static void bind_actor_playback(void *p, MMActorPlaybackServices *out)
{
    Obj *actor = p;
    MMActorPlaybackServices playback = {0};
    playback.owner = &actor->stage.owner;
    CHECK(actor->bound && playback.owner->runtime.scene == actor->test);
    if (playback.owner->runtime.body && !playback.owner->track.events)
        CHECK(mm_actor_track_create(&playback.owner->track, NULL, 0, NULL));
    playback.timeline = mm_actor_track_timeline_services();
    playback.effects.context = actor;
    playback.effects.fault = fail_actor_seek;
    playback.effects.apply_event = seek_actor_event;
    playback.effects.hide = stage_fixture_effect;
    playback.effects.update_pose = stage_fixture_effect;
    playback.effects.position_body = stage_fixture_effect;
    playback.effects.reset_costume = actor_effect_ok;
    playback.effects.select_cel = actor_effect_ok;
    playback.effects.suppress_sounds = actor_effect_ok;
    *out = playback;
}
static int ready(void *p, void *o)
{
    (void)p;
    return ((Obj *)o)->ready;
}
static MMI32 actor_id(void *p, void *o)
{
    (void)p;
    return ((Obj *)o)->id;
}
static void set_id(void *p, void *o, MMI32 id)
{
    (void)p;
    ((Obj *)o)->id = id;
}
static int add_roll(void *p, void *o, int tmpl)
{
    Test *t = (Test *)p;
    Obj *a = (Obj *)o;
    (void)tmpl;
    if (a->id == -1)
        a->id = t->next_id++;
    ++t->roll_calls;
    if (t->roll_calls == t->roll_fail)
        return 0;
    ++a->roll;
    note(t, 10);
    return 1;
}
static void remove_roll(void *p, void *o, int only)
{
    Test *t = (Test *)p;
    Obj *a = (Obj *)o;
    (void)only;
    CHECK(a->roll > 0);
    --a->roll;
    note(t, 11);
}
static int view_mode(void *p)
{
    (void)p;
    return -1;
}
static void selection_invalidate(void *p)
{
    (void)p;
}
static void selection_notice(void *p)
{
    note((Test *)p, 13);
}
static void end_place(void *p)
{
    Test *t = (Test *)p;
    CHECK(!t->owner.selected_actor);
    ++t->placement;
}
static void hide_actor(void *p, void *o)
{
    ((Obj *)o)->hidden = 1;
    note((Test *)p, 14);
}
static MMActorStageEditServices stage(void *o)
{
    Obj *actor = o;
    CHECK(actor->bound && actor->roll == 1 && actor->id != -1);
    actor->stage.owner.runtime.actor = actor->id;
    return stage_fixture_services(&actor->stage);
}
static int paste_is_text(void *p, void *object)
{
    (void)object;
    return ((Test *)p)->paste_text;
}
static void *paste_create_body(void *p, void *object)
{
    Test *t = p;
    (void)object;
    return &t->owner;
}
static void paste_bind_body(void *p, void *body, void *scene)
{
    Test *t = p;
    CHECK(scene == p && body == &t->owner);
}
static void paste_placement(void *p, MMActorPoint *point)
{
    (void)p;
    memset(point, 0, sizeof(*point));
}
static void paste_diagnostic(void *p, int fault)
{
    Test *t = p;
    CHECK(fault == MM_PASTE_EMPTY);
    ++t->paste_diagnostics;
}
static void dirty(void *p)
{
    ++((Test *)p)->dirty;
    note((Test *)p, 15);
}
static void paste_dirty(void *p, void *scene)
{
    CHECK(p == scene);
    dirty(scene);
}
static MMActorPasteServices bind_paste(void *p)
{
    Obj *actor = p;
    MMActorPasteServices s = {0};
    s.context = actor->test;
    s.create.owner = actor->test->s.actors;
    s.create.create_body = paste_create_body;
    s.create.bind_body = paste_bind_body;
    s.is_text = paste_is_text;
    s.placement = paste_placement;
    s.dirty = paste_dirty;
    s.diagnostic = paste_diagnostic;
    s.migrate_text = actor->test->paste_text;
    return s;
}
static void invalidate(void *p)
{
    ++((Test *)p)->invalid;
}
static void indicator(void *p)
{
    ++((Test *)p)->indicator;
}
static void update(void *p)
{
    ++((Test *)p)->updated;
}
static void text_select(void *p, void *o, int value)
{
    CHECK(!((Test *)p)->owner.selected_text && !value);
    ((Obj *)o)->selected = value;
    note((Test *)p, 16);
}
static MMTextBoxState *caption_data(void *p, void *o)
{
    (void)p;
    return &((Obj *)o)->caption;
}
static int caption_call(void *p, MMTextBoxOperation op, MMTextBoxRequest *q)
{
    Obj *o = p;
    Test *t = o->test;
    switch (op)
    {
    case MM_TBOX_SCENE_FRAME:
        CHECK(q->object == &t->owner);
        if (++t->caption_frame_reads == t->caption_attach_fail)
            return -2;
        q->value = t->owner.data.currentFrame;
        break;
    case MM_TBOX_SCENE_LAST:
        q->value = t->owner.data.lastFrame;
        break;
    case MM_TBOX_VIEW_COUNT:
        q->value = o->caption_view;
        break;
    case MM_TBOX_CREATE_VIEW:
        o->caption_view = !t->seek_text_fail;
        q->object = o->caption_view ? o : NULL;
        break;
    case MM_TBOX_VIEW:
        CHECK(o->caption_view);
        q->object = o;
        break;
    case MM_TBOX_ACTIVATE:
        CHECK(q->object == o && !q->value && !t->owner.selected_text && !o->caption_runtime.selected);
        note(t, 16);
        break;
    case MM_TBOX_INVALIDATE:
        CHECK(q->object == o && o->caption_view);
        break;
    case MM_TBOX_ATTACH_MOUSE:
        CHECK(q->object == o && o->caption_view && t->owner.selected_text == o);
        if (t->caption_place_fail)
            return -21;
        ++t->placement;
        break;
    case MM_TBOX_RELEASE_VIEW:
        CHECK(q->object == o);
        o->caption_view = 0;
        break;
    case MM_TBOX_PLAYING:
        q->value = 0;
        break;
    default:
        CHECK(0);
    }
    return 1;
}

static int with_caption(void *p, MMTextBoxRuntimeApply operation, void *context)
{
    Obj *o = p;
    MMTextBoxRuntimeServices runtime = {0};
    runtime.context = o;
    runtime.call = caption_call;
    return operation(context, &o->caption, &o->caption_runtime, &runtime);
}
static int with_caption_capture(void *p, void *o, MMTextBoxRevision *revision, MMTextBoxRevisionCapture capture)
{
    const Obj *caption = o;
    Test *t = p;
    CHECK(capture == mm_text_box_revision_capture);
    if (t->capture_fail)
        return t->capture_fail < 0 ? t->capture_fail : 0;
    revision->content.text.characters = 1;
    revision->content.font = caption->id;
    revision->first = caption->caption.first;
    revision->end = caption->caption.end;
    return 1;
}
static int with_caption_rebuild(void *p, const MMTextBoxRevision *revision, void **out, MMTextBoxRevisionRebuild rebuild)
{
    Test *t = p;
    Obj *caption;
    CHECK(rebuild == mm_text_box_revision_rebuild);
    *out = NULL;
    if (t->rebuild_fail)
        return t->rebuild_fail < 0 ? t->rebuild_fail : 0;
    caption = new_obj(p, 1);
    caption->id = revision->content.font;
    *out = caption;
    return 1;
}
static void issue(void *p, int n)
{
    Test *t = (Test *)p;
    CHECK(n >= 0 && n < 7);
    ++t->issues[n];
}
static void *new_undo(void *p, int text)
{
    Test *t = (Test *)p;
    Undo *u;
    if (t->new_fail)
        return NULL;
    u = (Undo *)calloc(1, sizeof(*u));
    CHECK(u);
    u->refs = 1;
    u->istext = text;
    ++t->undo_live;
    return u;
}
static MMSceneActorUndo *actor_state(void *p, void *u)
{
    (void)p;
    return &((Undo *)u)->actor;
}
static MMSceneTextUndo *text_state(void *p, void *u)
{
    (void)p;
    return &((Undo *)u)->text;
}
static void release_undo(void *p, void *value)
{
    Test *t = (Test *)p;
    Undo *u = (Undo *)value;
    CHECK(u->refs > 0);
    if (!--u->refs)
    {
        if (u->istext)
            mm_scene_text_undo_dispose(&u->text);
        else
            mm_scene_actor_undo_dispose(&u->actor, &t->s.actors);
        --t->undo_live;
        free(u);
    }
}
static int commit(void *p, void *value)
{
    Test *t = (Test *)p;
    Undo *u = (Undo *)value;
    if (t->commit_fail)
        return 0;
    CHECK(!t->active);
    t->active = u;
    ++u->refs;
    return 1;
}
static void clear(void *p)
{
    Test *t = (Test *)p;
    Undo *u = t->active;
    ++t->clears;
    t->active = NULL;
    note(t, 20);
    if (u)
        release_undo(t, u);
}
static void not_undoable(void *p)
{
    ++((Test *)p)->not_undoable;
}
static int refuse_switch(void *p)
{
    Test *t = p;
    CHECK(t->switch_fail && t->scenes.open == t && t->scenes.index != t->us.base.scene);
    return 0;
}
static int undo_caption(void *p, MMTextBoxRuntimeApply operation, void *context)
{
    Test *t = ((Obj *)p)->test;
    CHECK(t->owner.runtime.publication.phase == MM_MOVIE_FRAME_PREPARED);
    if (t->seek_calls == t->seek_fail)
        return -2;
    return with_caption(p, operation, context);
}
static int idle(void *p)
{
    (void)p;
    return 0;
}
static void undo_notice(void *p, int kind, int value)
{
    (void)p;
    (void)kind;
    (void)value;
}
static void bind_undo_runtime(void *p, MMSceneRuntimeServices *out)
{
    Test *t = (Test *)p;
    MMSceneRuntimeServices runtime = {0};
    CHECK(t->switched && !t->switch_fail);
    ++t->seek_calls;
    note(t, 21);
    runtime.context = t;
    runtime.events = t->s.events;
    runtime.events.with_caption = undo_caption;
    runtime.recording = runtime.playing = idle;
    runtime.notice = undo_notice;
    *out = runtime;
}
static void bind_undo_content(void *p, MMSceneContentServices *out)
{
    *out = ((Test *)p)->s;
}
static int with_undo_scenes(void *p, MMMovieSceneOperation operation, void *request)
{
    Test *t = p;
    MMMovieSceneServices services = {0};
    ++t->switched;
    if (t->switch_fail)
        t->scenes.index = 1;
    services.context = t;
    services.state = &t->scenes;
    services.autosave = refuse_switch;
    services.bind_runtime = bind_undo_runtime;
    services.bind_content = bind_undo_content;
    return operation(request, &services);
}
static void *new_actor_snapshot(void *p)
{
    Test *t = (Test *)p;
    if (++t->dups == t->dup_fail)
        return NULL;
    return new_obj(t, 0);
}
static void release_cue(void *p)
{
    Test *t = (Test *)p;
    CHECK(!t->sounds.count);
    ++t->flushes;
    note(t, 22);
}
static MMFrameSoundQueue *undo_queue(void *p)
{
    Test *t = p;
    CHECK(!t->sounds.count);
    t->sounds.count = 1;
    return &t->sounds;
}
static void history_notice(void *p, int mode)
{
    Test *t = p;
    CHECK(mode == MM_MOVIE_UNDO_DISABLED && !t->active && t->clears);
    ++t->history_notices;
}
static void bind_history(void *p, MMMovieUndoServices *out)
{
    MMMovieUndoServices services = {0};
    services.context = p;
    services.clear = clear;
    services.notify = history_notice;
    *out = services;
}
static void init(Test *t)
{
    MMSceneContentServices *s;
    MMSceneEventServices *v;
    MMSceneOwnerServices *o;
    MMStorageAllocator allocator = {NULL, resize_starts, release_starts};
    memset(t, 0, sizeof(*t));
    init_scene_members(&t->owner, &t->members);
    mm_scene_owner_set_movie(&t->owner, t, &t->save_state);
    allocator.context = t;
    t->starts = &t->owner.tracks[MM_SCENE_STARTS];
    CHECK(mm_scene_track_init(t->starts, &allocator, 0));
    t->next_id = 100;
    t->owner.data.currentFrame = t->owner.data.firstFrame = 1;
    t->owner.data.lastFrame = 9;

    s = &t->s;
    s->context = t;
    s->actors.context = t;
    s->actors.owner = actor_owner;
    s->actors.create = new_actor_snapshot;
    s->actors.retain = retain_actor_resource;
    s->actors.release = release_actor_resource;
    s->actors.retain_body = retain_actor_resource;
    s->actors.release_body = release_actor_resource;
    s->actors.retain_template = retain_actor_resource;
    s->actors.release_template = release_actor_resource;
    s->actors.route_services = bind_actor_route;
    v = &s->events;
    v->context = t;
    v->owner = &t->owner;
    v->bind_actor = bind;
    v->bind_actor_playback = bind_actor_playback;
    v->with_caption = with_caption;
    o = &v->owners;
    o->context = t;
    o->release = release;
    o->release_thumbnail = release;
    s->retain = retain;
    s->actor_id = actor_id;
    s->set_actor_id = set_id;
    s->actor_ready = ready;
    s->stage = stage;
    s->actor_paste = bind_paste;
    s->hide_actor = hide_actor;
    s->selection.context = t;
    s->selection.owner = &t->owner;
    s->selection.view_mode = view_mode;
    s->selection.invalidate = selection_invalidate;
    s->selection.action_menu = selection_notice;
    s->selection.text_notice = selection_notice;
    s->selection.select_text = text_select;
    s->end_placement = end_place;
    s->add_roll = add_roll;
    s->remove_roll = remove_roll;
    s->invalidate = invalidate;
    s->indicator = indicator;
    s->update_roll = update;
    s->caption_scene = &t->owner;
    s->caption_data = caption_data;
    s->with_caption_capture = with_caption_capture;
    s->with_caption_rebuild = with_caption_rebuild;
    s->new_undo = new_undo;
    s->actor_state = actor_state;
    s->text_state = text_state;
    s->commit_undo = commit;
    s->release_undo = release_undo;
    s->clear_undo = clear;
    s->not_undoable = not_undoable;
    s->diagnostic = issue;
    t->us.base.movie = t;
    t->us.base.frame = 1;
    t->us.runtime.with_scenes = with_undo_scenes;
    t->us.runtime.sound_queue = undo_queue;
    t->us.runtime.bind_history = bind_history;
    t->scenes.open = t;
    mm_frame_sound_queue_prepare(&t->sounds);
    t->pending_sound.sound = t;
    t->sounds.storage.buffers[0].data = (unsigned char *)&t->pending_sound;
    t->sounds.storage.buffers[0].capacity = sizeof(t->pending_sound);
    t->sounds.release = release_cue;
}
static void clean(Test *t)
{
    MMI32 i;
    void *object;
    clear(t);
    for (i = t->starts->rows.count; i > 0;)
    {
        CHECK(mm_scene_track_get_object(t->starts, --i, &object));
        release(t, object);
    }
    mm_scene_track_dispose(t->starts);
    CHECK(!t->live && !t->undo_live);
}
static void seed_actor_track(Obj *actor, int entrance)
{
    MMActorRoutePoint point = {{65536L, 0, 0}, 0};
    MMActorEvent event = {0};
    MMActorEntrance add = {0};
    CHECK(stage_fixture_init(&actor->stage, 4));
    CHECK(mm_actor_path_insert(actor->stage.owner.track.route, 0, &point));
    event.nfrm = 4;
    event.aet = MM_ACTOR_ADD;
    if (entrance)
        CHECK(mm_actor_events_insert(actor->stage.owner.track.events, 0, sizeof(add), &add, &event));
}
static int clipboard_add_roll(void *p, void *actor, int tmpl)
{
    Obj *object = actor;
    CHECK(((Test *)p)->movie_edit_scope);
    if (!add_roll(p, actor, tmpl))
        return 0;
    object->stage.owner.runtime.actor = object->id;
    return 1;
}
static void *clipboard_view(void *p)
{
    Test *t = p;
    CHECK(t->movie_edit_scope);
    return t->clipboard_view_missing ? NULL : p;
}
static void clipboard_place(void *p, int entire, MMActorTrackEdit *entrance)
{
    Test *t = p;
    CHECK(t->movie_edit_scope && entire && !entrance && t->owner.selected_actor);
    ++t->placement;
}
static void clipboard_invalidate(void *p, int bars)
{
    CHECK(((Test *)p)->movie_edit_scope && bars);
    invalidate(p);
}
static void bind_edit_content(void *p, MMSceneContentServices *out)
{
    Test *t = p;
    ++t->movie_edit_binds;
    *out = t->s;
}
static int with_movie_edit_scene(void *p, MMMovieSceneOperation operation, void *request)
{
    Test *t = p;
    MMMovieSceneServices services = {0};
    int result;
    CHECK(!t->movie_edit_scope);
    t->movie_edit_scope = 1;
    services.state = &t->scenes;
    services.bind_content = bind_edit_content;
    services.working_save = t->clipboard_save;
    result = operation(request, &services);
    t->movie_edit_scope = 0;
    return result;
}

static void *make_movie_actor(void *p, const MMTag *tag)
{
    Test *t = p;
    Obj *actor = new_obj(t, 0);
    CHECK(t->movie_edit_scope && tag->sid == 2);
    CHECK(stage_fixture_init(&actor->stage, t->owner.data.currentFrame));
    return actor;
}
static void movie_actor_long_op(void *p, int begin)
{
    Test *t = p;
    CHECK(t->movie_edit_scope && begin == !(t->actor_cache_ops % 2));
    ++t->actor_cache_ops;
}
static int cache_movie_actor(void *p, const MMTag *tag, int background)
{
    Test *t = p;
    CHECK(t->movie_edit_scope && t->actor_cache_ops % 2 == 1 && !background && tag->sid == 2);
    return 1;
}
static void place_movie_actor(void *p, int entire, MMActorTrackEdit *entrance)
{
    Test *t = p;
    CHECK(t->movie_edit_scope && !entire && !entrance && t->owner.selected_actor);
    ++t->placement;
}
static void movie_actor_nuked(void *p)
{
    Test *t = p;
    CHECK(t->movie_edit_scope && !t->owner.selected_actor);
    ++t->actor_nuked;
}
static void test_movie_actor_membership(void)
{
    static const MMTag tag = {2, NULL, MM_TMPL, 11};
    const MMMovieActorRequest insert = {MM_MOVIE_ACTOR_INSERT, 0, &tag};
    const MMMovieActorRequest choose = {MM_MOVIE_ACTOR_CHOOSE, 140, NULL};
    const MMMovieActorRequest remove = {MM_MOVIE_ACTOR_REMOVE, 0, NULL};
    Test t;
    MMMovieState movie = {0};
    MMMovieEditServices edit = {0};
    MMMovieContentServices text = {0};
    unsigned char empty_name[2] = {0, 0};
    MMStringValue name = {0};
    MMRollCallActor row = {0};
    Obj *first, *second;
    void *event;
    init(&t);
    edit.context = &t;
    edit.with_scenes = with_movie_edit_scene;
    edit.new_actor = make_movie_actor;
    edit.first_view = clipboard_view;
    edit.place_actor = place_movie_actor;
    edit.long_op = movie_actor_long_op;
    edit.cache_tag = cache_movie_actor;
    edit.save_state = &t.save_state;
    edit.invalidate = clipboard_invalidate;
    edit.actor_nuked = movie_actor_nuked;
    edit.rollcall.data = &movie;
    CHECK(mm_rollcall_table_init(&movie.actors, sizeof(row), 1, 0x0303, 0, NULL) == MM_STORAGE_OK);
    row.data.actor_id = choose.id;
    row.data.source_id = tag.sid;
    row.data.template_type = tag.type;
    row.data.template_number = tag.number;
    CHECK(mm_rollcall_table_add(&movie.actors, "Neighbor", 8, &row));
    t.roll_fail = 1;
    CHECK(!mm_movie_actor_command(&insert, &edit) && !t.live && !t.starts->rows.count && !t.owner.selected_actor);
    CHECK(!t.save_state.autosaveDirty && !t.dirty && !t.invalid && t.actor_cache_ops == 2);
    t.roll_fail = 0;
    CHECK(mm_movie_actor_command(&insert, &edit) && t.live == 1 && t.actor_cache_ops == 4 &&
          t.save_state.autosaveDirty);
    first = t.owner.selected_actor;
    CHECK(first && first->refs == 1 && first->stage.owner.runtime.state.onStage);
    CHECK(mm_movie_actor_command(&choose, &edit) && t.live == 2 && t.placement == 1);
    second = t.owner.selected_actor;
    CHECK(second && second->id == 140 && second->refs == 1 && second->stage.owner.runtime.state.onStage);
    CHECK(mm_scene_member_at(&t.owner, MM_SCENE_ACTORS, 0) == first &&
          mm_scene_member_at(&t.owner, MM_SCENE_ACTORS, 1) == second &&
          mm_scene_track_get_object(t.starts, 0, &event) && event == second);
    t.commit_fail = 1;
    CHECK(!mm_movie_actor_command(&remove, &edit) && t.owner.selected_actor == second && !t.active && !t.actor_nuked);
    t.commit_fail = 0;
    text.edit = edit;
    name.buffer = empty_name;
    name.unit = 1;
    CHECK(mm_movie_change_text(second, &name, 0, NULL, NULL, &text) && t.live == 1 &&
          !t.owner.selected_actor && t.actor_nuked == 1);
    CHECK(t.active && t.active->actor.actor_id == 140 && t.active->actor.membership == MM_ACTOR_MEMBERSHIP_REMOVED);
    CHECK(!mm_movie_actor_command(&remove, &edit) && t.actor_nuked == 1);
    CHECK(mm_scene_actor_undo(&t.active->actor, 0, &t.us));
    CHECK(mm_scene_actor_find(140, &t.s) && mm_scene_actor_undo(&t.active->actor, 1, &t.us));
    CHECK(mm_scene_member_count(&t.owner, MM_SCENE_ACTORS) == 1 &&
          mm_scene_member_at(&t.owner, MM_SCENE_ACTORS, 0) == first && !mm_scene_actor_find(140, &t.s));
    clear(&t);
    t.owner.selected_actor = first;
    CHECK(mm_movie_actor_command(&remove, &edit) && !t.live && t.actor_nuked == 2);
    CHECK(mm_rollcall_table_dispose(&movie.actors) == MM_STORAGE_OK);
    clean(&t);
}
static int refuse_clipboard_save(void *p, const MMBlockFileServices *files, void *destination, MMMovieSavePath *path)
{
    Test *t = p;
    CHECK(t->movie_edit_scope && !files && !destination && !path->owner);
    ++t->clipboard_save_attempts;
    return 0;
}
static void retain_unopened_clipboard_tag(void *cache)
{
    CHECK(!cache);
}
static void test_actor_clipboard(void)
{
    Test t;
    MMActorClipboard clipboard;
    MMMovieState movie;
    MMMovieSaveServices save = {0};
    MMTagServices tags = {0};
    MMMovieEditServices edit;
    MMRollCallActor row = {0};
    const void *name;
    MMU32 count;
    Obj *original;
    enum { PASTE_OK, RENAME_FAILED, NO_VIEW, ROLL_FAILED, SAVE_FAILED, REBUILD_FAILED } outcome;
    for (outcome = PASTE_OK; outcome <= REBUILD_FAILED; ++outcome)
    {
        init(&t);
        original = new_obj(&t, 0);
        seed_actor_track(original, 1);
        if (outcome == SAVE_FAILED)
        {
            original->stage.owner.runtime.template_object = &t.owner;
            original->stage.owner.runtime.template_tag.sid = 0;
            tags.retain = retain_unopened_clipboard_tag;
            t.s.actors.tags = &tags;
        }
        mm_actor_clipboard_init(&clipboard, 1);
        CHECK(mm_actor_revision_capture(&clipboard.payload, &original->stage.owner, &t.s.actors));
        release(&t, original);
        ((unsigned char *)clipboard.name)[0] = 4;
        memcpy((unsigned char *)clipboard.name + 1, "Copy", 4);
        memset(&movie, 0, sizeof(movie));
        CHECK(mm_rollcall_table_init(&movie.actors, sizeof(row), 1, 0x0303, 0, NULL) == MM_STORAGE_OK);
        row.data.actor_id = t.next_id;
        if (outcome != RENAME_FAILED)
            CHECK(mm_rollcall_table_add(&movie.actors, "Template", 8, &row));
        memset(&edit, 0, sizeof(edit));
        edit.context = &t;
        edit.first_view = clipboard_view;
        edit.place_actor = clipboard_place;
        edit.save_state = &t.save_state;
        edit.invalidate = clipboard_invalidate;
        edit.rollcall.context = &t;
        edit.rollcall.data = &movie;
        edit.rollcall.changed = update;
        t.s.add_roll = clipboard_add_roll;
        t.clipboard_view_missing = outcome == NO_VIEW;
        t.roll_fail = outcome == ROLL_FAILED;
        t.dup_fail = outcome == REBUILD_FAILED;
        save.context = &t;
        save.data = &movie;
        save.stage_context = &t;
        save.stage_path = refuse_clipboard_save;
        t.clipboard_save = &save;
        t.paste_text = outcome == SAVE_FAILED;
        CHECK(mm_movie_paste_actor_clipboard(&clipboard, with_movie_edit_scene, &edit) == (outcome == PASTE_OK));
        CHECK(t.movie_edit_binds == 1 && t.clipboard_save_attempts == (outcome == SAVE_FAILED));
        CHECK(t.placement == (outcome == PASTE_OK ? 1 : outcome == RENAME_FAILED ? 2 : 0));
        CHECK(t.live == (outcome == PASTE_OK) && t.starts->rows.count == (outcome == PASTE_OK));
        CHECK(t.save_state.autosaveDirty == (outcome == PASTE_OK || outcome == RENAME_FAILED));
        CHECK(mm_scene_member_count(&t.owner, MM_SCENE_ACTORS) == (outcome == PASTE_OK));
        CHECK((t.owner.selected_actor != NULL) == (outcome == PASTE_OK));
        CHECK(mm_actor_events_count(clipboard.payload.track.events) == 1);
        if (outcome == PASTE_OK)
        {
            CHECK(mm_movie_rollcall_name(&movie.actors, row.data.actor_id, &name, &count));
            CHECK(count == 4 && !memcmp(name, "Copy", count));
        }
        CHECK(mm_rollcall_table_dispose(&movie.actors) == MM_STORAGE_OK);
        mm_actor_clipboard_dispose(&clipboard, &t.s.actors);
        clean(&t);
    }
}
static void *new_caption(void *scene, const MMTextBoxBounds *bounds, int story)
{
    Test *t = scene;
    CHECK(bounds->left == 8 && bounds->top == 9 && bounds->right == 120 && bounds->bottom == 72 && story);
    return t->caption_create_fail ? NULL : new_obj(t, 1);
}
static MMI32 default_caption_font(void *p)
{
    CHECK(((Test *)p)->movie_edit_scope);
    return 20;
}
static void set_caption_font(void *p, MMI32 font)
{
    Obj *object = p;
    CHECK(object->text && font == 20);
    object->height = font;
}
static void release_caption(void *p)
{
    release(((Obj *)p)->test, p);
}
static void missing_caption(void *p)
{
    Test *t = p;
    CHECK(t->movie_edit_scope);
    ++t->caption_missing;
}
static int with_caption_edit(void *p, MMTextBoxEditApply operation, void *data)
{
    Obj *caption = p;
    MMTextBoxEditServices services = {0};
    services.context = caption->test;
    services.state = caption_data;
    return operation(caption, &services, data);
}
static void test_movie_caption(void)
{
    static const MMTextBoxBounds bounds = {8, 9, 120, 72};
    const MMMovieCaptionRequest insert = {MM_MOVIE_CAPTION_INSERT, &bounds, 1, 0};
    const MMMovieCaptionRequest remove = {MM_MOVIE_CAPTION_REMOVE, NULL, 0, 0};
    const MMMovieCaptionRequest hide = {MM_MOVIE_CAPTION_HIDE, NULL, 0, 0};
    MMMovieCaptionRequest select = {MM_MOVIE_CAPTION_SELECT, NULL, 0, 0};
    Test t, other;
    MMMovieCaptionServices services = {NULL, with_movie_edit_scene, new_caption, default_caption_font,
                                       set_caption_font, release_caption, missing_caption, with_caption_edit};
    Obj *first, *second;
    init(&t);
    services.context = &t;
    CHECK(!mm_movie_edit_caption(&remove, &services) && t.caption_missing == 1);
    CHECK(!mm_movie_edit_caption(&hide, &services) && t.caption_missing == 2);
    t.caption_create_fail = 1;
    CHECK(!mm_movie_edit_caption(&insert, &services) && !t.live && !t.owner.selected_text);
    t.caption_create_fail = 0;
    t.new_fail = 1;
    CHECK(!mm_movie_edit_caption(&insert, &services) && !t.live && !t.owner.selected_text && !t.placement);
    t.new_fail = 0;
    CHECK(mm_movie_edit_caption(&insert, &services) == 1 && t.live == 1 && t.placement == 1);
    first = t.owner.selected_text;
    CHECK(first->height == 20 && first->refs == 1 && t.movie_edit_binds == 5);
    first->caption.current = 0;
    clear(&t);
    CHECK(mm_movie_edit_caption(&insert, &services) == 1 && t.live == 2 && t.placement == 2);
    second = t.owner.selected_text;
    CHECK(second != first);
    mm_scene_select_text(NULL, &t.s.selection);
    select.index = -1;
    CHECK(!mm_movie_edit_caption(&select, &services) && !t.owner.selected_text);
    select.index = 0;
    CHECK(mm_movie_edit_caption(&select, &services) == 1);
    CHECK(t.owner.selected_text == second);
    select.index = 1;
    CHECK(!mm_movie_edit_caption(&select, &services) && t.owner.selected_text == second);
    clear(&t);
    t.commit_fail = 1;
    CHECK(!mm_movie_edit_caption(&hide, &services));
    CHECK(t.owner.selected_text == second && mm_scene_member_count(&t.owner, MM_SCENE_TEXTS) == 2 && !t.active);
    t.commit_fail = 0;
    CHECK(mm_movie_edit_caption(&hide, &services) == 1);
    CHECK(!t.owner.selected_text && mm_scene_member_count(&t.owner, MM_SCENE_TEXTS) == 1);
    CHECK(t.active && !t.active->text.add && t.active->text.index == 1);
    clear(&t);
    t.caption_place_fail = 1;
    CHECK(mm_movie_edit_caption(&insert, &services) == -21);
    second = t.owner.selected_text;
    CHECK(second && second->refs == 1 && t.live == 2 && t.placement == 2 &&
          mm_scene_member_count(&t.owner, MM_SCENE_TEXTS) == 2);
    CHECK(t.active && t.active->text.add && t.active->text.index == 1);
    init(&other);
    t.scenes.open = &other;
    CHECK(mm_movie_edit_caption(&insert, &services) == 1 && other.live == 1 && other.movie_edit_binds == 1);
    clear(&other);
    CHECK(mm_movie_edit_caption(&remove, &services) == 1 && !other.live && !other.owner.selected_text &&
          t.owner.selected_text == second && t.live == 2);
    t.scenes.open = NULL;
    CHECK(!mm_movie_edit_caption(&insert, &services));
    clean(&other);
    clean(&t);
}
static void test_actor(void)
{
    Test t;
    Obj *a, *b, *extra;
    int failure;
    init(&t);
    a = new_obj(&t, 0);
    CHECK(mm_scene_actor_add(a, &t.s) && a->refs == 2 && a->id == 100 &&
          mm_scene_member_count(&t.owner, MM_SCENE_ACTORS) == 1 &&
          t.starts->rows.count == 1 && t.indicator == 1);
    b = new_obj(&t, 0);
    b->id = a->id;
    CHECK(mm_scene_member_append(&t.owner, MM_SCENE_SELECTION, a));
    CHECK(mm_scene_actor_add(b, &t.s) && a->refs == 1 && a->hidden && b->refs == 2 && t.owner.selected_actor == b &&
          ((Obj *)mm_scene_member_at(&t.owner, MM_SCENE_ACTORS, 0)) == b);
    CHECK(!mm_scene_member_count(&t.owner, MM_SCENE_SELECTION));
    extra = new_obj(&t, 0);
    extra->id = b->id;
    CHECK(mm_scene_member_append(&t.owner, MM_SCENE_SELECTION, b));
    CHECK(mm_scene_member_append(&t.owner, MM_SCENE_SELECTION, NULL));
    CHECK(mm_scene_member_append(&t.owner, MM_SCENE_SELECTION, extra));
    b->roll = 1;
    mm_scene_actor_remove(b->id, &t.s);
    CHECK(!t.starts->rows.count && !mm_scene_member_count(&t.owner, MM_SCENE_ACTORS) &&
          mm_scene_member_count(&t.owner, MM_SCENE_SELECTION) == 1 && t.placement == 1 && b->refs == 1);
    release(&t, a);
    release(&t, b);
    release(&t, extra);
    clean(&t);
    for (failure = 0; failure < 5; ++failure)
    {
        init(&t);
        a = new_obj(&t, 0);
        t.insert_fail = failure == 0;
        t.roll_fail = failure == 1 ? 1 : 0;
        t.members.fail_at = failure == 2;
        t.seek_actor_fail = failure == 3;
        t.bind_fail = failure == 4;
        CHECK(!mm_scene_actor_add(a, &t.s) && a->refs == 1 && !t.starts->rows.count &&
              !mm_scene_member_count(&t.owner, MM_SCENE_ACTORS) && !a->roll &&
              !t.dirty);
        release(&t, a);
        clean(&t);
    }
    init(&t);
    a = new_obj(&t, 0);
    CHECK(mm_scene_actor_add(a, &t.s));
    b = new_obj(&t, 0);
    b->id = a->id;
    t.seek_actor_fail = 1;
    CHECK(!mm_scene_actor_add(b, &t.s) && b->refs == 1 &&
          ((Obj *)mm_scene_member_at(&t.owner, MM_SCENE_ACTORS, 0)) == a);
    release(&t, b);
    release(&t, a);
    clean(&t);
    for (failure = 0; failure < 2; ++failure)
    {
        init(&t);
        a = new_obj(&t, 0);
        CHECK(stage_fixture_init(&a->stage, t.owner.data.currentFrame));
        a->stage.fail_entrance = failure;
        CHECK(mm_scene_actor_add_onstage(a, &t.s) == !failure && a->stage.entrances == 1);
        CHECK(a->refs == (failure ? 1 : 2) && a->hidden == failure);
        CHECK(mm_scene_member_count(&t.owner, MM_SCENE_ACTORS) == !failure);
        CHECK(t.owner.selected_actor == (failure ? NULL : a));
        CHECK(mm_actor_events_count(a->stage.owner.track.events) == (failure ? 1 : 4));
        release(&t, a);
        clean(&t);
    }
    for (failure = 0; failure < 2; ++failure)
    {
        MMActorEvent event;
        init(&t);
        a = new_obj(&t, 0);
        seed_actor_track(a, !failure);
        CHECK(mm_scene_actor_paste(a, &t.s) == !failure);
        CHECK(a->stage.owner.runtime.scene == &t && a->stage.owner.runtime.body == &t.owner &&
              a->stage.owner.runtime.state.frame == t.owner.data.currentFrame - failure);
        if (failure)
            CHECK(t.paste_diagnostics == 1 && !t.dirty && !t.starts->rows.count);
        else
        {
            CHECK(t.updated == 1 && t.invalid == 2 && t.indicator == 2 && t.dirty == 1 && t.save_state.autosaveDirty);
            CHECK(mm_actor_events_get_fixed(a->stage.owner.track.events, 0, &event) && event.nfrm == 1);
        }
        release(&t, a);
        clean(&t);
    }
}
static void test_text(void)
{
    Test t;
    Obj *a;
    int fail;
    for (fail = 0; fail < 3; ++fail)
    {
        init(&t);
        a = new_obj(&t, 1);
        t.insert_fail = fail == 0;
        t.members.fail_at = fail == 1;
        t.seek_text_fail = fail == 2;
        CHECK(!mm_scene_text_add(a, &t.s) && a->refs == 1 && !t.starts->rows.count &&
              !mm_scene_member_count(&t.owner, MM_SCENE_TEXTS) && a->caption_runtime.scene == &t.owner);
        release(&t, a);
        clean(&t);
    }
    init(&t);
    a = new_obj(&t, 1);
    CHECK(mm_scene_text_add(a, &t.s) && a->refs == 2);
    t.owner.selected_text = a;
    a->selected = 1;
    CHECK(mm_scene_text_remove(a, &t.s) && a->refs == 1 && !mm_scene_member_count(&t.owner, MM_SCENE_TEXTS) &&
          !t.owner.selected_text && !a->selected);
    release(&t, a);
    clean(&t);
    init(&t);
    a = new_obj(&t, 1);
    CHECK(mm_scene_text_add_undo(a, &t.s) && t.active->text.caption.end == 2147483647L &&
          t.active->text.index == 0 && a->refs == 2);
    clear(&t);
    t.capture_fail = -47;
    CHECK(!mm_scene_text_remove_undo(a, &t.s) && a->refs == 2 && mm_scene_text_at(0, &t.s) == a && !t.undo_live);
    t.capture_fail = 0;
    t.commit_fail = 1;
    CHECK(!mm_scene_text_remove_undo(a, &t.s) && a->refs == 2 && mm_scene_member_count(&t.owner, MM_SCENE_TEXTS) == 1 &&
          !t.undo_live);
    release(&t, a);
    clean(&t);
    init(&t);
    a = new_obj(&t, 1);
    CHECK(mm_scene_text_add(a, &t.s));
    mm_scene_member_clear(&t.owner, MM_SCENE_TEXTS);
    CHECK(!mm_scene_text_remove(a, &t.s) && a->refs == 1 && !t.starts->rows.count && t.issues[3] == 1);
    release(&t, a);
    clean(&t);
    init(&t);
    a = new_obj(&t, 1);
    t.commit_fail = 1;
    CHECK(!mm_scene_text_add_undo(a, &t.s) && mm_scene_member_count(&t.owner, MM_SCENE_TEXTS) == 1 && a->refs == 2 &&
          t.not_undoable == 1 &&
          !t.undo_live);
    release(&t, a);
    clean(&t);
    init(&t);
    a = new_obj(&t, 1);
    t.capture_fail = -47;
    CHECK(!mm_scene_text_add_undo(a, &t.s) && a->refs == 1 && !mm_scene_member_count(&t.owner, MM_SCENE_TEXTS) &&
          !t.undo_live && !t.starts->rows.count);
    release(&t, a);
    clean(&t);
    init(&t);
    CHECK(!mm_scene_text_at(0, &t.s) && !mm_scene_text_at(-1, &t.s));
    clean(&t);
}
static void test_public(void)
{
    Test t;
    Obj *a, *b;
    MMStorageAllocator allocator;
    init(&t);
    a = new_obj(&t, 0);
    seed_actor_track(a, 1);
    CHECK(mm_scene_actor_add(a, &t.s));
    t.commit_fail = 1;
    CHECK(!mm_scene_actor_remove_undo(a->id, &t.s) && a->refs == 2 && !t.undo_live &&
          mm_scene_member_count(&t.owner, MM_SCENE_ACTORS) == 1);
    release(&t, a);
    clean(&t);
    init(&t);
    a = new_obj(&t, 0);
    seed_actor_track(a, 1);
    CHECK(mm_scene_actor_add(a, &t.s));
    allocator = a->stage.owner.track.route->storage.allocator;
    a->stage.owner.track.route->storage.allocator.context = &t;
    a->stage.owner.track.route->storage.allocator.resize = resize_starts;
    t.insert_fail = 1;
    CHECK(!mm_scene_actor_remove_undo(a->id, &t.s) && !t.undo_live && a->refs == 2 &&
          mm_scene_member_at(&t.owner, MM_SCENE_ACTORS, 0) == a && t.starts->rows.count == 1);
    a->stage.owner.track.route->storage.allocator = allocator;
    release(&t, a);
    clean(&t);
    init(&t);
    CHECK(!mm_scene_actor_remove_undo(17, &t.s) && t.issues[0] == 1);
    clean(&t);
    init(&t);
    a = new_obj(&t, 0);
    CHECK(mm_scene_actor_add(a, &t.s));
    mm_scene_member_remove(&t.owner, MM_SCENE_ACTORS, 0);
    CHECK(!mm_scene_actor_remove_undo(a->id, &t.s) && !t.undo_live &&
          t.starts->rows.count == 1 && a->roll && t.issues[MM_SCENE_CONTENT_ACTOR_ROLL_MISSING] == 1);
    release(&t, a);
    clean(&t);
    init(&t);
    a = new_obj(&t, 0);
    b = new_obj(&t, 0);
    CHECK(mm_scene_actor_add(a, &t.s) && mm_scene_actor_add(b, &t.s));
    mm_scene_roll_remove(0, &t.s);
    CHECK(!a->roll && !b->roll);
    t.roll_calls = 0;
    t.roll_fail = 2;
    CHECK(!mm_scene_roll_add(&t.s) && !a->roll && !b->roll);
    release(&t, a);
    release(&t, b);
    clean(&t);
    init(&t);
    clean(&t);
}
static Obj *add_seek_caption(Test *t)
{
    Obj *caption = new_obj(t, 1);
    CHECK(mm_scene_text_add(caption, &t->s));
    release(t, caption);
    return caption;
}

static void test_actor_undo(void)
{
    Test t;
    Obj *a, *restored, *other;
    Undo *u;
    int fail;
    init(&t);
    a = new_obj(&t, 0);
    seed_actor_track(a, 1);
    a->stage.owner.runtime.origin.dxr = 17;
    u = mm_scene_actor_prepare_undo(a, MM_ACTOR_MEMBERSHIP_ADDED, &t.s);
    CHECK(u && a->refs == 1 && t.dups == 0 &&
          u->actor.actor.track.events != a->stage.owner.track.events &&
          u->actor.actor.track.route != a->stage.owner.track.route);
    release(&t, a);
    t.active = u;
    t.us.base.frame = 5;
    CHECK(mm_scene_actor_undo(&u->actor, 1, &t.us) && u->actor.actor_id == 100 && t.live == 1);
    restored = mm_scene_member_at(&t.owner, MM_SCENE_ACTORS, 0);
    CHECK(restored && restored->id == 100 && restored->refs == 1 &&
          t.owner.data.currentFrame == 5 && t.owner.selected_actor == restored &&
          restored->stage.owner.runtime.scene == &t && restored->stage.owner.runtime.body == &t.owner &&
          restored->stage.owner.runtime.origin.dxr == 17 &&
          mm_actor_path_count(restored->stage.owner.track.route) == 1 &&
          mm_actor_events_count(restored->stage.owner.track.events) == 1);
    t.owner.data.currentFrame = 7;
    CHECK(mm_scene_actor_undo(&u->actor, 0, &t.us) && !mm_scene_member_count(&t.owner, MM_SCENE_ACTORS) &&
          t.owner.data.currentFrame == 5 &&
          t.flushes == 2 && t.updated == 2 && !t.live);
    clean(&t);
    for (fail = 0; fail < 6; ++fail)
    {
        init(&t);
        a = new_obj(&t, 0);
        seed_actor_track(a, 1);
        u = mm_scene_actor_prepare_undo(a, MM_ACTOR_MEMBERSHIP_ADDED, &t.s);
        CHECK(u);
        release(&t, a);
        t.active = u;
        t.switch_fail = fail == 0;
        if (fail == 1)
        {
            add_seek_caption(&t);
            t.us.base.frame = 5;
            t.seek_fail = 1;
        }
        t.insert_fail = fail == 2;
        t.dup_fail = fail == 3 ? 1 : 0;
        t.roll_fail = fail == 4 ? 1 : 0;
        t.seek_actor_fail = fail == 5;
        CHECK(!mm_scene_actor_undo(&u->actor, 1, &t.us) && !t.active && !t.undo_live && t.flushes == 1 &&
              t.history_notices == 1 &&
              t.log[t.used - 2] == 22 && t.log[t.used - 1] == 20);
        CHECK(!mm_scene_member_count(&t.owner, MM_SCENE_ACTORS));
        CHECK(t.starts->rows.count == (MMU32)(fail == 1) && t.live == (fail == 1));
        if (fail == 1)
            CHECK(t.owner.data.currentFrame == 5 && t.owner.runtime.publication.phase == MM_MOVIE_FRAME_PARTIAL);
        clean(&t);
    }
    init(&t);
    a = new_obj(&t, 0);
    seed_actor_track(a, 1);
    CHECK(mm_scene_actor_add(a, &t.s));
    restored = new_obj(&t, 0);
    seed_actor_track(restored, 1);
    restored->id = a->id;
    u = mm_scene_actor_prepare_undo(restored, MM_ACTOR_MEMBERSHIP_EXISTING, &t.s);
    CHECK(u);
    release(&t, restored);
    t.active = u;
    t.seek_failure_exempt = a;
    t.seek_actor_fail = 1;
    CHECK(!mm_scene_actor_undo(&u->actor, 1, &t.us) && !t.undo_live && t.dups == 1 && t.live == 1 && a->refs == 2);
    release(&t, a);
    clean(&t);
    init(&t);
    a = new_obj(&t, 0);
    seed_actor_track(a, 1);
    a->id = 7;
    other = new_obj(&t, 0);
    CHECK(mm_scene_actor_add(a, &t.s) && mm_scene_actor_add(other, &t.s));
    release(&t, a);
    release(&t, other);
    CHECK(mm_scene_actor_remove_undo(7, &t.s) && t.live == 1 && t.dups == 0);
    u = t.active;
    CHECK(mm_scene_actor_undo(&u->actor, 0, &t.us) && mm_scene_member_count(&t.owner, MM_SCENE_ACTORS) == 2);
    restored = mm_scene_member_at(&t.owner, MM_SCENE_ACTORS, 1);
    CHECK(restored && restored->id == 7 && restored->stage.owner.runtime.scene == &t &&
          mm_actor_path_count(restored->stage.owner.track.route) == 1 &&
          mm_actor_events_count(restored->stage.owner.track.events) == 1);
    CHECK(mm_scene_track_get_object(t.starts, 0, (void **)&a) && a == restored &&
          mm_scene_member_at(&t.owner, MM_SCENE_ACTORS, 0) == other);
    CHECK(mm_scene_actor_undo(&u->actor, 1, &t.us) && mm_scene_member_count(&t.owner, MM_SCENE_ACTORS) == 1 &&
          mm_scene_member_at(&t.owner, MM_SCENE_ACTORS, 0) == other && t.live == 1);
    clean(&t);
}
static void test_text_undo(void)
{
    Test t;
    Obj *a, *b, *restored;
    void *event;
    Undo *u;
    int fail;
    init(&t);
    a = new_obj(&t, 1);
    b = new_obj(&t, 1);
    a->id = 31;
    b->id = 32;
    t.owner.data.currentFrame = 3;
    CHECK(mm_scene_text_add(a, &t.s) && mm_scene_text_add(b, &t.s));
    a->caption.end = 10;
    release(&t, a);
    release(&t, b);
    CHECK(mm_scene_text_remove_undo(a, &t.s) && t.live == 1 && mm_scene_text_at(0, &t.s) == b);
    u = t.active;
    t.owner.data.lastFrame = 12;
    t.owner.data.currentFrame = 2;
    t.us.base.frame = 5;
    CHECK(mm_scene_text_undo(&u->text, 0, &t.us));
    restored = mm_scene_text_at(0, &t.s);
    CHECK(restored && restored->id == 31 && restored->refs == 1 && restored->caption.first == 3 &&
          restored->caption.end == 10 && restored->caption.current == 5 && t.owner.data.currentFrame == 5 &&
          t.owner.selected_text == restored && mm_scene_text_at(1, &t.s) == b);
    CHECK(mm_scene_track_get_object(t.starts, 0, &event) && event == restored);
    CHECK(mm_scene_track_get_object(t.starts, 1, &event) && event == b);
    restored->id = 33;
    CHECK(mm_scene_text_undo(&u->text, 1, &t.us) && t.live == 1 && mm_scene_text_at(0, &t.s) == b);
    CHECK(mm_scene_text_undo(&u->text, 0, &t.us) && ((Obj *)mm_scene_text_at(0, &t.s))->id == 33);
    clean(&t);

    init(&t);
    a = new_obj(&t, 1);
    CHECK(mm_scene_text_add_undo(a, &t.s));
    release(&t, a);
    a->id = 42;
    u = t.active;
    CHECK(mm_scene_text_undo(&u->text, 0, &t.us) && !t.live && !t.starts->rows.count);
    CHECK(mm_scene_text_undo(&u->text, 1, &t.us) && t.live == 1 && ((Obj *)mm_scene_text_at(0, &t.s))->id == 42);
    CHECK(((Obj *)mm_scene_text_at(0, &t.s))->caption.end == 2147483647L);
    clean(&t);

    for (fail = 0; fail <= 7; ++fail)
    {
        init(&t);
        b = fail == 1 ? add_seek_caption(&t) : NULL;
        a = new_obj(&t, 1);
        u = (Undo *)new_undo(&t, 1);
        a->caption.first = 3;
        a->caption.end = 8;
        CHECK(with_caption_capture(&t, a, &u->text.caption, mm_text_box_revision_capture) == 1);
        release(&t, a);
        u->text.add = 1;
        t.active = u;
        t.us.base.frame = 5;
        t.switch_fail = fail == 0;
        t.seek_fail = fail == 1 ? 1 : fail == 6 ? 2 : 0;
        t.rebuild_fail = fail == 2 ? -47 : fail == 7;
        t.insert_fail = fail == 3;
        t.members.fail_at = fail == 4;
        t.seek_text_fail = fail == 5;
        CHECK(mm_scene_text_undo(&u->text, 1, &t.us) == (fail == 6));
        if (fail == 6)
            CHECK(t.active && t.live == 1 && t.starts->rows.count == 1 && !t.clears &&
                  t.owner.runtime.publication.phase == MM_MOVIE_FRAME_PARTIAL && t.owner.data.currentFrame == 5 &&
                  t.owner.selected_text == mm_scene_text_at(0, &t.s));
        else if (fail == 1)
            CHECK(!t.active && t.live == 1 && t.starts->rows.count == 1 && mm_scene_text_at(0, &t.s) == b &&
                  t.owner.runtime.publication.phase == MM_MOVIE_FRAME_PARTIAL && t.owner.data.currentFrame == 3);
        else
            CHECK(!t.active && !t.live && !t.starts->rows.count && !mm_scene_text_at(0, &t.s));
        if (fail == 2 || fail == 3 || fail == 4 || fail == 5 || fail == 7)
            CHECK(t.seek_calls == 2 && t.owner.data.currentFrame == 5);
        clean(&t);
    }

    init(&t);
    a = new_obj(&t, 1);
    CHECK(mm_scene_text_add_undo(a, &t.s));
    release(&t, a);
    t.capture_fail = 1;
    CHECK(!mm_scene_text_undo(&t.active->text, 0, &t.us) && !t.active && t.live == 1 && mm_scene_text_at(0, &t.s) == a);
    clean(&t);
}
static void test_caption_runtime(void)
{
    Test t;
    Obj *caption, *restored;
    MMSceneRuntimeServices runtime = {0};
    init(&t);
    t.s.selection.with_caption = with_caption;
    t.s.selection.select_text = NULL;
    t.owner.data.currentFrame = t.us.base.frame = 4;
    caption = new_obj(&t, 1);
    caption->id = 33;
    caption->caption.first = 2;
    t.caption_attach_fail = 2;
    CHECK(!mm_scene_text_add(caption, &t.s));
    CHECK(caption->caption.current == 4 && caption->caption.first == 2 && !caption->caption_runtime.scene);
    CHECK(caption->refs == 1 && !t.starts->rows.count && !mm_scene_text_at(0, &t.s));

    t.seek_text_fail = 1;
    CHECK(!mm_scene_text_add(caption, &t.s));
    CHECK(caption->caption_runtime.scene == &t.owner && caption->refs == 1 && !t.starts->rows.count);
    CHECK(!mm_scene_text_at(0, &t.s));
    t.seek_text_fail = 0;
    CHECK(mm_scene_text_add(caption, &t.s));
    CHECK(caption->caption.first == 4 && caption->caption_view && caption->refs == 2);
    caption->caption.end = 8;

    runtime.events = t.s.events;
    CHECK(mm_scene_force(8, 1, NULL, &runtime) && !caption->caption_view);
    CHECK(mm_scene_force(7, 1, NULL, &runtime) && caption->caption_view);
    t.owner.data.lastFrame = 6;
    mm_scene_extend_range(&runtime);
    CHECK(t.owner.data.firstFrame == 1 && t.owner.data.lastFrame == 7);

    t.owner.selected_text = caption;
    caption->caption_runtime.selected = 1;
    CHECK(mm_scene_text_remove_undo(caption, &t.s) && !mm_scene_text_at(0, &t.s) && !t.owner.selected_text);
    CHECK(caption->caption.current == 3 && !caption->caption_view && !caption->caption_runtime.selected &&
          caption->refs == 1);
    release(&t, caption);
    CHECK(mm_scene_text_undo(&t.active->text, 0, &t.us));
    restored = mm_scene_text_at(0, &t.s);
    CHECK(restored && restored->caption_runtime.scene == &t.owner && restored->caption_view);
    CHECK(restored->id == 33 && restored->caption.first == 4 && restored->caption.end == 8);
    CHECK(mm_scene_text_undo(&t.active->text, 1, &t.us) && !mm_scene_text_at(0, &t.s));
    clean(&t);
}
typedef struct CaptionPointerProbe
{
    Test *scene;
    Obj *caption, *expected_selection;
    MMI32 clicked_index;
    int scopes, fail_scope, pointer, clicked_pressed;
} CaptionPointerProbe;

static int with_caption_scene(void *context, MMTextBoxSceneApply apply, void *data)
{
    CaptionPointerProbe *probe = context;
    if (++probe->scopes == probe->fail_scope)
        return -63;
    return apply(probe->caption, &probe->scene->s, data);
}

static int border_effect(void *context, MMTextBoxBorderOperation op, MMTextBoxBorderRequest *request)
{
    CaptionPointerProbe *probe = context;
    Test *t = probe->scene;
    switch (op)
    {
    case MM_BOX_BORDER_EXPECT_CAPTURE:
        CHECK(!request->value);
        break;
    case MM_BOX_BORDER_CLICK:
        CHECK(request->value && request->index == 1 && t->owner.selected_text == probe->caption);
        note(t, 90);
        break;
    case MM_BOX_BORDER_TOOL:
        request->value = MM_BOX_TOOL_DELETE;
        break;
    case MM_BOX_BORDER_DELETE_SOUND:
        CHECK(!t->active && t->starts->rows.count == 2);
        note(t, 91);
        break;
    default:
        return -62;
    }
    return 1;
}

static int inline_effect(void *context, MMTextBoxToolOperation op, MMTextBoxToolRequest *request)
{
    CaptionPointerProbe *probe = context;
    Test *t = probe->scene;
    switch (op)
    {
    case MM_BOX_TOOL_TRACK_SELECTION:
        break;
    case MM_BOX_TOOL_POINTER:
        request->value = probe->pointer;
        break;
    case MM_BOX_TOOL_CLICKED:
        CHECK(t->owner.selected_text == probe->expected_selection);
        probe->clicked_index = request->index;
        probe->clicked_pressed = request->value;
        note(t, 90);
        break;
    case MM_BOX_TOOL_READ_TOOL:
        request->value = MM_BOX_TOOL_MOVE;
        break;
    case MM_BOX_TOOL_SOUND:
        CHECK(request->value == MM_BOX_TOOL_DELETE && request->word == 1);
        CHECK(!t->active && t->starts->rows.count == 2);
        note(t, 91);
        break;
    default:
        return -62;
    }
    return 1;
}

static void test_caption_pointer_delete(int inline_tool)
{
    enum { REMOVE, REFUSE_UNDO, FAIL_DELETE, FAIL_SCENE };
    Test t;
    Obj *first, *second, *restored;
    CaptionPointerProbe probe = {0};
    MMTextBoxBorder border = {0};
    MMTextBoxBorderInput input = {0};
    MMTextBoxBorderServices services = {0};
    MMTextBoxToolServices tool = {0};
    MMI32 pressed;
    int mode, status, remove_scope = inline_tool ? 2 : 3;
    probe.scene = &t;
    input.pointer = MM_BOX_POINTER_DOWN | MM_BOX_POINTER_HELD;
    probe.pointer = input.pointer;
    services.context = &probe;
    services.call = border_effect;
    services.with_scene = with_caption_scene;
    tool.context = &probe;
    tool.call = inline_effect;
    tool.with_scene = with_caption_scene;
    for (mode = REMOVE; mode <= FAIL_SCENE; ++mode)
    {
        init(&t);
        first = new_obj(&t, 1);
        second = new_obj(&t, 1);
        second->id = 44;
        CHECK(mm_scene_text_add(first, &t.s) && mm_scene_text_add(second, &t.s));
        CHECK(mm_scene_caption_index(&t.owner, first) == 0 && mm_scene_caption_index(&t.owner, second) == 1);
        t.owner.selected_text = mode == REFUSE_UNDO ? second : first;
        t.commit_fail = mode == REFUSE_UNDO;
        t.used = 0;
        pressed = -1;
        probe.caption = second;
        probe.expected_selection = t.owner.selected_text;
        probe.clicked_index = -1;
        probe.scopes = 0;
        probe.fail_scope = mode == FAIL_SCENE ? 1 : mode == FAIL_DELETE ? remove_scope : 0;
        if (inline_tool)
        {
            status = mm_text_box_tool_track(MM_BOX_TOOL_DELETE, &tool);
            pressed = probe.clicked_index;
            CHECK(pressed == -1 || probe.clicked_pressed);
        }
        else
            status = mm_text_box_border_track(&border, &pressed, &input, &services);
        if (mode == FAIL_SCENE)
        {
            CHECK(status == -63 && probe.scopes == 1 && !t.used && pressed == -1);
            CHECK(t.owner.selected_text == first);
        }
        else
        {
            int first_effect = !inline_tool && mode != REFUSE_UNDO;
            CHECK(probe.scopes == remove_scope && pressed == 1);
            CHECK(!first_effect || t.log[0] == 13);
            CHECK(t.log[first_effect] == 90 && t.log[first_effect + 1] == 91);
            CHECK(status == (mode == FAIL_DELETE ? -63 : 1));
        }
        if (mode == REMOVE)
        {
            CHECK(t.active && !t.active->text.add && t.active->text.index == 1 && t.active->text.event == 1);
            CHECK(t.starts->rows.count == 1 && mm_scene_caption_index(&t.owner, second) == -1);
            CHECK(t.owner.selected_text == (inline_tool ? first : NULL));
            CHECK(mm_scene_text_undo(&t.active->text, 0, &t.us));
            restored = mm_scene_text_at(1, &t.s);
            CHECK(restored && restored != second && restored->id == 44 && t.owner.selected_text == restored);
        }
        else
        {
            CHECK(!t.active && t.starts->rows.count == 2 && mm_scene_text_at(1, &t.s) == second);
            CHECK(mode == FAIL_SCENE || t.owner.selected_text == (inline_tool ? probe.expected_selection : second));
        }
        release(&t, second);
        release(&t, first);
        clean(&t);
    }
}

static void test_inline_caption_click_roster(void)
{
    Test t;
    Obj *first, *second;
    CaptionPointerProbe probe = {0};
    MMTextBoxToolServices tool = {0};
    init(&t);
    first = new_obj(&t, 1);
    second = new_obj(&t, 1);
    CHECK(mm_scene_text_add(first, &t.s) && mm_scene_text_add(second, &t.s));
    probe.scene = &t;
    probe.caption = second;
    probe.expected_selection = t.owner.selected_text;
    probe.pointer = MM_BOX_POINTER_DOWN | MM_BOX_POINTER_HELD;
    tool.context = &probe;
    tool.call = inline_effect;
    tool.with_scene = with_caption_scene;
    CHECK(mm_text_box_tool_track(MM_BOX_TOOL_MOVE, &tool) == 1);
    CHECK(probe.clicked_pressed && probe.clicked_index == 1 && probe.scopes == 1);
    CHECK(mm_scene_text_remove(first, &t.s));
    probe.expected_selection = t.owner.selected_text;
    probe.pointer = 0;
    CHECK(mm_text_box_tool_track(MM_BOX_TOOL_MOVE, &tool) == 1);
    CHECK(!probe.clicked_pressed && probe.clicked_index == 0 && probe.scopes == 2);
    release(&t, second);
    release(&t, first);
    clean(&t);
}

int main(void)
{
    test_actor();
    test_actor_clipboard();
    test_movie_actor_membership();
    test_movie_caption();
    test_text();
    test_public();
    test_actor_undo();
    test_text_undo();
    test_caption_runtime();
    test_caption_pointer_delete(0);
    test_caption_pointer_delete(1);
    test_inline_caption_click_roster();
    puts("C89 Scene actor/caption checks passed");
    return 0;
}
