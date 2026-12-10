#include "mm/scene_control.h"
#include "mm/actor_owner.h"
#include "mm/frame_sound.h"
#include "mm/movie_undo.h"
#include "mm/scene_runtime.h"
#include "mm/scene_selection.h"
#include "scene_member_fixture.h"
#include "scene_prerender_fixture.h"
#include "chunk_writer_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x)                                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(x))                                                                                                      \
        {                                                                                                              \
            fprintf(stderr, "Scene control: %d\n", __LINE__);                                                          \
            exit(1);                                                                                                   \
        }                                                                                                              \
    } while (0)
#include "scene_world_fixture.h"

typedef struct Object
{
    int id, view;
    MMActorOwner actor;
    PrerenderBody body;
    MMActorMotionSound replay_cue;
    struct Host *host;
    MMTextBoxState caption;
    MMTextBoxRuntime box;
} Object;
typedef struct Undo
{
    MMSceneTitleUndo title;
    MMSceneTransitionUndo transition;
} Undo;
typedef struct Host
{
    MMSceneState data;
    MMSceneOwner owner, other;
    MMMovieScenes scenes;
    MMMovieUndoContext undo_position;
    MMFrameSoundRequest pending;
    SceneMemberMemory members;
    MMFrameSoundQueue sounds;
    MMPlaybackState playback_state;
    SceneWorldFixture world;
    MMBodyRuntimeServices body_services;
    MMActorPath empty_route;
    Undo *undo;
    void *undo_caption;
    Object objects[8];
    int trace[128], traces, fail, allocations, releases, dead;
    int seek_commits, replace_on_seek, history_notices;
    unsigned char header[16];
    MMMemoryStream memory;
    unsigned char name_wire[32];
    MMU32 name_bytes;
} Host;
static void event(Host *h, int value)
{
    CHECK(h->traces < 128);
    h->trace[h->traces++] = value;
}
static void expect(Host *h, const int *values, int n)
{
    CHECK(h->traces == n && !memcmp(h->trace, values, n * sizeof(*values)));
    h->traces = 0;
}
static void text(MMMovieTitle *t, const char *s)
{
    unsigned short wide[256];
    MMU32 i, n = (MMU32)strlen(s);
    for (i = 0; i < n; ++i)
        wide[i] = (unsigned char)s[i];
    CHECK(mm_movie_title_set(t, t->unit == 1 ? (const void *)s : wide, n));
}
static void init(Host *h, unsigned unit)
{
    int i;
    memset(h, 0, sizeof(*h));
    CHECK(mm_scene_init(&h->data, unit));
    CHECK(mm_scene_owner_init(&h->other, h, unit, NULL));
    text(&h->data.name, "old");
    text(&h->other.data.name, "other");
    h->data.transition = 2;
    h->other.data.transition = 4;
    h->other.data.firstFrame = h->other.data.currentFrame = 1;
    h->other.data.lastFrame = 8;
    h->scenes.open = &h->owner;
    h->body_services = prerender_body_services();
    for (i = 0; i < 8; ++i)
    {
        h->objects[i].id = i;
        h->objects[i].host = h;
        h->objects[i].view = 1;
        init_prerender_body(&h->objects[i].body, 0);
        h->objects[i].actor.runtime.body = &h->objects[i].body;
        h->objects[i].actor.track.route = &h->empty_route;
        h->objects[i].actor.runtime.first = 1;
        h->objects[i].actor.runtime.last = 20;
    }
}
static void *new_undo(void *p, int kind)
{
    Host *h = (Host *)p;
    event(h, 10 + kind);
    if (h->fail == 1)
        return NULL;
    h->undo = (Undo *)calloc(1, sizeof(Undo));
    CHECK(h->undo);
    ++h->allocations;
    return h->undo;
}
static MMSceneTitleUndo *title(void *p, void *u)
{
    Host *h = (Host *)p;
    CHECK(u == h->undo);
    return &h->undo->title;
}
static MMSceneTransitionUndo *transition(void *p, void *u)
{
    Host *h = (Host *)p;
    CHECK(u == h->undo);
    return &h->undo->transition;
}
static int commit(void *p, void *u)
{
    Host *h = (Host *)p;
    CHECK(u == h->undo);
    event(h, 12);
    CHECK(h->data.transition == 2 && h->data.name.count == 3);
    if (h->trace[0] == 10)
        CHECK(h->undo->transition.transition == 2);
    else
        CHECK(h->undo->title.name.count == 3 && h->undo->title.name.unit == h->data.name.unit);
    return h->fail != 2;
}
static void release(void *p, void *u)
{
    Host *h = (Host *)p;
    CHECK(u == h->undo);
    CHECK(h->data.transition == 2 && h->data.name.count == 3);
    event(h, 13);
    ++h->releases;
    free(h->undo);
    h->undo = NULL;
}
static MMScenePropertyServices properties(Host *h)
{
    MMScenePropertyServices s;
    s.context = h;
    s.data = &h->data;
    s.new_undo = new_undo;
    s.title = title;
    s.transition = transition;
    s.commit = commit;
    s.release = release;
    return s;
}
static int refuse_switch(void *p)
{
    Host *h = (Host *)p;
    CHECK(!h->dead && h->fail == 1);
    return 0;
}
static int with_caption(void *p, MMTextBoxRuntimeApply apply, void *context);
static int undo_idle(void *p)
{
    Host *h = (Host *)p;
    CHECK(!h->dead);
    return 0;
}
static void undo_seek_notice(void *p, int kind, int value)
{
    Host *h = p;
    (void)value;
    CHECK(!h->dead && h->other.data.transition == 4);
    if (kind == MM_SCENE_INVALIDATE)
    {
        CHECK(h->other.runtime.publication.phase == MM_MOVIE_FRAME_COMMITTED &&
              h->other.runtime.publication.frame == h->other.data.currentFrame);
        ++h->seek_commits;
        if (h->replace_on_seek)
            h->scenes.open = &h->owner;
    }
    else
        CHECK(kind == MM_SCENE_RESET_PAUSE || kind == MM_SCENE_SOUND_INDICATOR);
}
static void bind_undo_runtime(void *p, MMSceneRuntimeServices *out)
{
    MMSceneOwner *owner = p;
    Host *h = owner->movie;
    MMSceneRuntimeServices runtime = {0};
    CHECK(!h->dead && owner == &h->other && h->scenes.open == owner);
    event(h, 21);
    runtime.context = h;
    runtime.events.owner = owner;
    runtime.events.with_caption = with_caption;
    runtime.recording = runtime.playing = undo_idle;
    runtime.notice = undo_seek_notice;
    *out = runtime;
}
static MMSceneOwner *scene(void *p, void *owner)
{
    Host *h = (Host *)p;
    CHECK(!h->dead);
    event(h, 22);
    CHECK(owner == h->scenes.open);
    return owner;
}
static void release_cue(void *p)
{
    Host *h = (Host *)p;
    CHECK(!h->dead && !h->sounds.count);
    event(h, 23);
}
static void clear(void *p)
{
    Host *h = (Host *)p;
    event(h, 24);
    free(h->undo);
    h->undo = NULL;
    h->dead = 1;
}
static void history_notice(void *p, int mode)
{
    Host *h = p;
    CHECK(mode == MM_MOVIE_UNDO_DISABLED && h->dead && !h->undo);
    ++h->history_notices;
}
static void bind_history(void *p, MMMovieUndoServices *out)
{
    MMMovieUndoServices s = {0};
    s.context = p;
    s.clear = clear;
    s.notify = history_notice;
    *out = s;
}
static MMFrameSoundQueue *sound_queue(void *p)
{
    return &((Host *)p)->sounds;
}
static int with_scenes(void *p, MMMovieSceneOperation apply, void *record)
{
    Host *h = p;
    MMMovieSceneServices scenes = {0};
    event(h, 20);
    h->scenes.open = h->fail == 1 ? &h->owner : &h->other;
    h->scenes.index = h->fail == 1 ? 1 : 0;
    CHECK(!h->sounds.count);
    h->sounds.count = 1;
    scenes.context = h;
    scenes.state = &h->scenes;
    scenes.autosave = refuse_switch;
    scenes.bind_runtime = bind_undo_runtime;
    scenes.owners.context = h;
    scenes.owners.state = scene;
    return apply(record, &scenes);
}
static MMMovieUndoRuntimeServices navigation(Host *h)
{
    MMMovieUndoRuntimeServices s;
    MMSceneMemberList *captions = &h->other.members[MM_SCENE_TEXTS];
    h->owner.data.transition = 9;
    h->undo_caption = &h->objects[0];
    h->objects[0].caption.current = h->other.data.currentFrame;
    captions->count = 1;
    captions->storage.buffers[0].data = (unsigned char *)&h->undo_caption;
    h->undo_position.movie = h;
    h->undo_position.scene = 0;
    h->undo_position.frame = 6;
    h->pending.sound = h;
    h->sounds.release = release_cue;
    h->sounds.storage.buffers[0].data = (unsigned char *)&h->pending;
    h->sounds.storage.buffers[0].capacity = sizeof(h->pending);
    s.with_scenes = with_scenes;
    s.bind_history = bind_history;
    s.sound_queue = sound_queue;
    return s;
}
static void test_properties(void)
{
    Host h;
    MMScenePropertyServices s;
    MMMovieTitle name;
    unsigned unit;
    int kind, fail;
    for (unit = 1; unit <= 2; ++unit)
        for (kind = 0; kind < 2; ++kind)
            for (fail = 0; fail < 3; ++fail)
            {
                init(&h, unit);
                s = properties(&h);
                h.fail = fail;
                CHECK(mm_movie_title_init(&name, unit));
                text(&name, "new title");
                CHECK((kind ? mm_scene_name_edit(&name, &s) : mm_scene_transition_edit(3, &s)) == !fail);
                CHECK(h.allocations == h.releases && !h.undo);
                CHECK(h.data.transition == (!kind && !fail ? 3 : 2));
                CHECK(h.data.name.count == (kind && !fail ? 9 : 3));
                if (fail == 1)
                {
                    CHECK(h.traces == 1 && h.trace[0] == 10 + kind);
                }
                else
                {
                    int e[3];
                    e[0] = 10 + kind;
                    e[1] = 12;
                    e[2] = 13;
                    expect(&h, e, 3);
                }
            }
    /* Full counted native payload, including empty and 255-unit strings. */
    for (unit = 1; unit <= 2; ++unit)
    {
        MMMovieUndoRuntimeServices n;
        int i;
        init(&h, unit);
        n = navigation(&h);
        h.undo = (Undo *)calloc(1, sizeof(Undo));
        CHECK(h.undo);
        CHECK(mm_movie_title_init(&h.undo->title.name, unit));
        CHECK(mm_scene_title_swap(&h.undo->title, &h.undo_position, &n));
        CHECK(h.other.data.name.count == 0 && h.undo->title.name.count == 5);
        h.traces = 0;
        CHECK(mm_scene_title_swap(&h.undo->title, &h.undo_position, &n));
        CHECK(h.other.data.name.count == 5 && h.undo->title.name.count == 0);
        CHECK(mm_movie_title_init(&name, unit));
        for (i = 0; i < 255; ++i)
            if (unit == 2)
                name.text[i] = (unsigned short)(0x1200 + i);
            else
                ((unsigned char *)name.text)[i] = (unsigned char)(128 + i % 128);
        name.count = 255;
        h.other.data.name = name;
        h.traces = 0;
        CHECK(mm_scene_title_swap(&h.undo->title, &h.undo_position, &n));
        CHECK(h.undo->title.name.count == 255 && !memcmp(h.undo->title.name.text, name.text, 255 * unit));
        free(h.undo);
    }
}
static void test_swaps(void)
{
    Host h;
    MMMovieUndoRuntimeServices s;
    int kind, fail;
    for (kind = 0; kind < 2; ++kind)
        for (fail = 0; fail < (kind ? 3 : 4); ++fail)
        {
            int ok;
            init(&h, 1);
            s = navigation(&h);
            h.replace_on_seek = fail == 3;
            h.fail = h.replace_on_seek ? 0 : fail;
            h.undo = (Undo *)calloc(1, sizeof(Undo));
            CHECK(h.undo);
            h.undo->title.name = h.data.name;
            h.undo->transition.transition = 2;
            ok = kind ? mm_scene_title_swap(&h.undo->title, &h.undo_position, &s)
                      : mm_scene_transition_swap(&h.undo->transition, &h.undo_position, &s);
            CHECK(ok == (!h.fail || (kind && h.fail == 2)));
            if (ok)
            {
                if (kind)
                {
                    const int e[] = {20, 22, 23};
                    expect(&h, e, 3);
                    CHECK(h.other.data.name.count == 3 && h.undo->title.name.count == 5 && !h.seek_commits);
                    CHECK(h.other.data.currentFrame == 1 && !h.other.runtime.publication.phase);
                }
                else
                {
                    const int e[] = {20, 21, 22, 23};
                    expect(&h, e, 4);
                    CHECK(((MMSceneOwner *)h.scenes.open)->data.transition == 2 &&
                          h.undo->transition.transition == (h.replace_on_seek ? 9 : 4));
                    CHECK(h.other.data.transition == (h.replace_on_seek ? 4 : 2));
                    CHECK(h.other.data.currentFrame == 6 && h.objects[0].caption.current == 6 && h.seek_commits == 1);
                }
                free(h.undo);
            }
            else
            {
                CHECK(!h.undo && h.dead && h.history_notices == 1 && h.other.data.name.count == 5 &&
                      h.other.data.transition == 4 && !h.seek_commits);
                if (fail == 1)
                {
                    const int e[] = {20, 23, 24};
                    expect(&h, e, 3);
                    CHECK(h.scenes.open == &h.owner && !h.other.runtime.publication.phase);
                }
                else
                {
                    const int e[] = {20, 21, 23, 24};
                    expect(&h, e, 4);
                    CHECK(h.scenes.open == &h.other && h.other.data.currentFrame == 6 && h.objects[0].caption.current == 1);
                    CHECK(h.other.runtime.publication.phase == MM_MOVIE_FRAME_PARTIAL);
                }
            }
        }
}
static void bind_actor(void *object, MMActorPlaybackServices *out)
{
    Object *actor = object;
    MMActorPlaybackServices services = {0};
    event(actor->host, 30 + actor->id);
    services.owner = &actor->actor;
    *out = services;
}
static int playing(void *p)
{
    event(p, 91);
    return 1;
}
static void bind_prerender_actor(void *p, MMActorPlaybackServices *out)
{
    Object *object = p;
    MMActorPlaybackServices services = {0};
    services.owner = &object->actor;
    services.timeline = mm_actor_track_timeline_services();
    services.effects.renderer.body = &object->host->body_services;
    *out = services;
}
static void world_rendered(void *p, const MMRenderFrame *frame)
{
    (void)frame;
    event(p, 93);
}
static void world_restored(void *p)
{
    event(p, 92);
}
static int scene_world_scope(void *p, MMWorldAccess access, MMWorldApply apply, const void *request)
{
    Host *h = p;
    return with_scene_world(&h->world, access, apply, request);
}
static void bind_runtime(void *p, MMSceneRuntimeServices *out)
{
    Host *h = p;
    MMSceneRuntimeServices s = {0};
    s.context = h;
    s.events.owner = &h->owner;
    s.playing = playing;
    s.events.bind_actor_playback = bind_prerender_actor;
    s.with_world = scene_world_scope;
    *out = s;
}
static int caption_call(void *p, MMTextBoxOperation op, MMTextBoxRequest *q)
{
    Object *o = p;
    Host *h = o->host;
    switch (op)
    {
    case MM_TBOX_VIEW_COUNT:
        if (h->fail == 2)
            return -2;
        q->value = 0;
        break;
    case MM_TBOX_SCENE_LAST:
        event(h, 40 + o->id);
        if (h->fail == 1)
            return -2;
        q->value = h->owner.data.lastFrame;
        break;
    case MM_TBOX_VIEW:
        event(h, 70 + o->id);
        q->object = o->view ? o : NULL;
        break;
    case MM_TBOX_RESET_SCROLL:
        CHECK(q->object == o);
        event(h, 80 + o->id);
        break;
    case MM_TBOX_DIAGNOSTIC:
        CHECK(q->value == MM_TBOX_MISSING_PLAYBACK_VIEW);
        event(h, 90);
        break;
    case MM_TBOX_RESTORE_VIEW_BOUNDS:
        CHECK(q->object == o);
        event(h, 100 + o->id);
        if (h->fail == 2 && o->id == 2)
            return -2;
        break;
    default:
        CHECK(0);
    }
    return 1;
}

static int with_caption(void *p, MMTextBoxRuntimeApply apply, void *context)
{
    Object *o = p;
    MMTextBoxRuntimeServices runtime = {0};
    runtime.context = o;
    runtime.call = caption_call;
    return apply(context, &o->caption, &o->box, &runtime);
}

static MMScenePlaybackServices playback(Host *h)
{
    MMScenePlaybackServices s = {0};
    s.context = h;
    s.owner = &h->owner;
    s.bind_actor_playback = bind_actor;
    s.with_caption = with_caption;
    s.bind_runtime = bind_runtime;
    return s;
}

static void test_playback_caption_runtime(void)
{
    static const int startup[] = {36, 70, 80, 42, 72, 82, 75, 90, 91, 93};
    static const int stopped[] = {92, 70, 100, 71, 101, 72, 102, 73, 103, 74, 104, 75};
    Host h;
    MMScenePlaybackServices s;
    int i;
    init(&h, 1);
    init_scene_members(&h.owner, &h.members);
    init_scene_world(&h.world, &h, world_rendered, world_restored);
    h.owner.data.firstFrame = 0;
    s = playback(&h);
    CHECK(mm_scene_member_append(&h.owner, MM_SCENE_ACTORS, &h.objects[6]));
    for (i = 0; i < 6; ++i)
    {
        h.objects[i].caption.first = h.owner.data.currentFrame;
        h.objects[i].caption.current = h.owner.data.currentFrame;
        h.objects[i].caption.end = 21;
        CHECK(mm_scene_member_append(&h.owner, MM_SCENE_TEXTS, &h.objects[i]));
    }
    h.objects[0].caption.story = h.objects[1].caption.story = 1;
    h.objects[1].caption.current = 0;
    h.objects[2].caption.end = 2147483647L;
    h.objects[3].caption.first = 0;
    h.objects[4].caption.end = 0;
    h.objects[5].view = 0;

    CHECK(mm_scene_start_playing(&s));
    expect(&h, startup, sizeof(startup) / sizeof(*startup));
    CHECK(h.objects[6].actor.runtime.prerendered && !h.objects[6].body.attached && h.objects[6].body.state.shape.hidden == 1);
    mm_scene_stop_playing(&s);
    expect(&h, stopped, sizeof(stopped) / sizeof(*stopped));
    CHECK(!h.objects[6].actor.runtime.prerendered && h.objects[6].body.attached && !h.objects[6].body.state.shape.hidden);

    h.fail = 1;
    CHECK(!mm_scene_start_playing(&s));
    expect(&h, startup, 4);
    h.fail = 2;
    mm_scene_stop_playing(&s);
    expect(&h, stopped, 7);
    dispose_scene_world(&h.world);
}
static void test_playback(void)
{
    Host h;
    MMScenePlaybackServices s;
    int i;
    init(&h, 1);
    init_scene_members(&h.owner, &h.members);
    init_scene_world(&h.world, &h, world_rendered, world_restored);
    s = playback(&h);
    for (i = 0; i < 3; ++i)
        CHECK(mm_scene_member_append(&h.owner, MM_SCENE_ACTORS, &h.objects[i]));
    h.objects[1].actor.runtime.first = MM_ACTOR_FRAME_UNPLACED;
    CHECK(!mm_scene_start_playing(&s));
    {
        const int e[] = {30, 31};
        expect(&h, e, 2);
    }
    h.objects[1].actor.runtime.first = 1;
    CHECK(mm_scene_start_playing(&s));
    {
        const int e[] = {30, 31, 32, 91, 93};
        expect(&h, e, 5);
    }
    mm_scene_stop_playing(&s);
    {
        const int e[] = {92};
        expect(&h, e, 1);
    }
    mm_scene_member_clear(&h.owner, MM_SCENE_ACTORS);
    CHECK(mm_scene_start_playing(&s));
    {
        const int e[] = {91};
        expect(&h, e, 1);
    }
    mm_scene_stop_playing(&s);
    {
        const int e[] = {92};
        expect(&h, e, 1);
    }
    dispose_scene_world(&h.world);
}
static int startup_view_mode(void *p)
{
    Host *h = p;
    CHECK(h->sounds.duration == MM_FRAME_SOUND_LONG);
    CHECK(h->owner.runtime.disabled == (MM_SCENE_EFFECT_SOUNDS | MM_SCENE_EFFECT_TEXTS));
    return 0;
}
static void startup_hilite(void *p, void *object, int selected)
{
    CHECK(!selected);
    event(p, 120 + ((Object *)object)->id);
}
static void startup_select_text(void *p, void *object, int selected)
{
    Host *h = p;
    CHECK(object == h->owner.selected_text && !selected);
    event(h, 123);
}
static void startup_invalidate(void *p) { event(p, 124); }
static void startup_menu(void *p) { event(p, 125); }
static void startup_text_notice(void *p) { event(p, 126); }
static void startup_sound(void *p, MMSceneSound *packet, MMU32 start)
{
    Host *h = p;
    CHECK(!h->owner.selected_actor && !h->owner.selected_text);
    CHECK(!mm_scene_member_count(&h->owner, MM_SCENE_SELECTION));
    CHECK(packet->sty == 2 && start == 0);
    event(h, 127);
}
static void startup_pause_type(void *p, int reason)
{
    Host *h = p;
    CHECK(reason == MM_PLAYBACK_WAIT_CLICK && !h->playback_state.wait && !h->playback_state.pauseTicks);
    event(p, 128);
}
static int startup_actor_cels(void *p, MMI32 action, MMI32 *count)
{
    (void)p;
    CHECK(!action);
    *count = 1;
    return 1;
}
static int startup_actor_cue(void *p, const MMActorSound *cue)
{
    Object *actor = p;
    Host *h = actor->host;
    CHECK(cue->cel == 0 && cue->tag.number == (MMU32)actor->id);
    CHECK(h->playback_state.wait == MM_PLAYBACK_WAIT_CLICK && h->playback_state.pauseTicks == 10);
    event(h, 130 + actor->id);
    return h->fail != 1;
}
static void startup_bind_sound(void *p, MMActorSoundServices *out)
{
    MMActorSoundServices sound = {0};
    sound.context = p;
    sound.cues_only = 1;
    sound.cel_count = startup_actor_cels;
    sound.cue = startup_actor_cue;
    *out = sound;
}
static void startup_bind_actor(void *p, MMActorPlaybackServices *out)
{
    Object *actor = p;
    MMActorPlaybackServices playback = {0};
    playback.owner = &actor->actor;
    playback.effects.event_hooks.context = actor;
    playback.effects.event_hooks.bind_sound = startup_bind_sound;
    *out = playback;
}
static void test_prepare_playback(void)
{
    static const int trace[] = {120, 122, 123, 124, 125, 124, 126, 127, 128,
                                130, 132, 30, 32, 71, 81, 91, 93};
    int fail;
    for (fail = 0; fail < 3; ++fail)
    {
        Host h;
        MMScenePlaybackServices play;
        MMSceneSelectionServices selection = {0};
        MMSceneRuntimeServices runtime = {0};
        MMSceneTrack *track;
        MMSceneTrackEvent row = {0};
        MMI32 pause[2] = {1, 10};
        MMSceneSound sound = {0, 2, 0, 0};
        int i;
        init(&h, 1);
        init_scene_members(&h.owner, &h.members);
        init_scene_world(&h.world, &h, world_rendered, world_restored);
        h.fail = fail;
        h.sounds.duration = MM_FRAME_SOUND_SHORT;
        h.owner.runtime.disabled = MM_SCENE_EFFECT_PAUSES | MM_SCENE_EFFECT_SOUNDS | MM_SCENE_EFFECT_TEXTS;
        for (i = 0; i <= 2; i += 2)
        {
            Object *actor = &h.objects[i];
            actor->actor.runtime.state.onStage = 1;
            actor->replay_cue.sound.tag.number = actor->id;
            actor->actor.sounds.count = 1;
            actor->actor.sounds.storage.buffers[0].data = (unsigned char *)&actor->replay_cue;
        }
        if (fail == 2)
            h.objects[2].actor.runtime.first = MM_ACTOR_FRAME_UNPLACED;
        h.objects[1].caption.story = 1;
        h.objects[1].caption.first = h.objects[1].caption.current = h.owner.data.currentFrame;
        h.objects[1].caption.end = h.owner.data.currentFrame + 1;
        CHECK(mm_scene_member_append(&h.owner, MM_SCENE_ACTORS, &h.objects[0]));
        CHECK(mm_scene_member_append(&h.owner, MM_SCENE_ACTORS, &h.objects[2]));
        CHECK(mm_scene_member_append(&h.owner, MM_SCENE_TEXTS, &h.objects[1]));
        CHECK(mm_scene_member_append(&h.owner, MM_SCENE_SELECTION, &h.objects[2]));
        h.owner.selected_actor = &h.objects[0];
        h.owner.selected_text = &h.objects[1];
        track = &h.owner.tracks[MM_SCENE_FRAMES];
        CHECK(mm_scene_track_init(track, NULL, 0));
        row.frame = h.owner.data.currentFrame;
        row.kind = MM_SCENE_PAUSE;
        CHECK(mm_scene_track_insert(track, 0, sizeof(pause), pause, &row));
        row.kind = MM_SCENE_PLAY_SOUND;
        CHECK(mm_scene_track_insert(track, 1, sizeof(sound), &sound, &row));
        h.owner.runtime.next_event = 2;

        selection.context = runtime.context = runtime.events.context = &h;
        selection.owner = runtime.events.owner = &h.owner;
        selection.view_mode = startup_view_mode;
        selection.hilite = startup_hilite;
        selection.select_text = startup_select_text;
        selection.invalidate = startup_invalidate;
        selection.action_menu = startup_menu;
        selection.text_notice = startup_text_notice;
        runtime.events.play_sound = startup_sound;
        runtime.events.pause_type = startup_pause_type;
        runtime.events.playback = &h.playback_state;
        runtime.events.bind_actor_playback = startup_bind_actor;
        play = playback(&h);
        CHECK(mm_scene_prepare_playback(&h.sounds, &selection, &runtime, &play) == !fail);
        expect(&h, trace, fail == 1 ? 10 : (fail == 2 ? 13 : 17));
        mm_scene_track_dispose(track);
        dispose_scene_world(&h.world);
    }
}
static int read(const MMSceneIO *io, MMU32 number, MMReadReceiver receive, void *out)
{
    Host *h = io->context;
    CHECK(number == 7);
    event(h, 110);
    if (h->fail == 1)
        return 0;
    CHECK(mm_memory_stream_init(&h->memory, h->header, 16));
    return receive(out, &h->memory.stream);
}
static int load_name(void *p, MMU32 type, MMU32 number, void *wire, MMU32 capacity, MMU32 *written)
{
    Host *h = (Host *)p;
    CHECK(type == MM_SCENE_CHUNK && number == 7 && h->name_bytes <= capacity);
    event(h, 111);
    memcpy(wire, h->name_wire, h->name_bytes);
    *written = h->name_bytes;
    return 1;
}
static int scene_header_extent(void *p, MMU32 bytes, MMChunkLocation *extent)
{
    CHECK(bytes == MM_SCENE_HEADER_BYTES);
    extent->file = p;
    extent->offset = 64;
    extent->bytes = bytes;
    extent->flags = 0;
    return 1;
}
static int put(void *p, void *file, MMU32 offset, const void *bytes, size_t size)
{
    Host *h = ((ChunkWriterFixture *)p)->context;
    CHECK(file == p && offset == 64 && size == MM_SCENE_HEADER_BYTES);
    event(h, 112);
    if (h->fail == 2)
        return 0;
    memcpy(h->header, bytes, size);
    return 1;
}
static int set_name(void *p, MMU32 type, MMU32 number, const void *wire, MMU32 bytes)
{
    Host *h = (Host *)p;
    CHECK(type == MM_SCENE_CHUNK && number == 7 && bytes && bytes <= sizeof(h->name_wire));
    event(h, 113);
    if (h->name_bytes)
        CHECK(h->name_bytes == bytes && !memcmp(wire, h->name_wire, bytes));
    else
    {
        memcpy(h->name_wire, wire, bytes);
        h->name_bytes = bytes;
    }
    return h->fail != 3;
}
static void test_files(void)
{
    Host h;
    ChunkWriterFixture fixture;
    MMArchiveWriter archive;
    MMSceneIO io = {NULL, read, NULL, {NULL, MM_TEXT_WINDOWS, 0, NULL, load_name, set_name, NULL}, NULL};
    MMSceneState decoded;
    MMI32 value;
    unsigned unit;
    int big, fail;
    const unsigned short one = 1;
    for (unit = 1; unit <= 2; ++unit)
        for (big = 0; big < 2; ++big)
            for (fail = 0; fail < 4; ++fail)
            {
                init(&h, unit);
                h.data.firstFrame = -2;
                h.data.lastFrame = 19;
                CHECK(mm_scene_encode_header(&h.data, 0x303, big, h.header));
                archive = chunk_writer_fixture(&fixture, &h, scene_header_extent, put);
                fixture_chunk_add(&fixture.index, MM_SCENE_CHUNK, 7);
                archive.system = 0x303;
                archive.big_endian = big;
                io.context = &h;
                io.archive = &archive;
                io.titles.encoding = unit == 1 ? MM_TEXT_WINDOWS :
                    (*(const unsigned char *)&one ? MM_TEXT_UTF16_LE : MM_TEXT_UTF16_BE);
                CHECK(mm_chunk_title_write(&h.other.data.name, &h, MM_SCENE_CHUNK, 7, &io.titles));
                h.traces = 0;
                value = 99;
                h.fail = fail;
                CHECK(mm_scene_transition_read(7, unit, &value, &io) == (fail != 1));
                CHECK(value == (fail == 1 ? 99 : 2));
                h.traces = 0;
                CHECK(mm_scene_transition_write(7, unit, 4, &io) == (fail == 0));
                if (fail == 1)
                {
                    const int e[] = {110};
                    expect(&h, e, 1);
                }
                else if (fail == 2)
                {
                    const int e[] = {110, 111, 112};
                    expect(&h, e, 3);
                }
                else
                {
                    const int e[] = {110, 111, 112, 113};
                    expect(&h, e, 4);
                }
                h.fail = 0;
                h.traces = 0;
                value = 99;
                CHECK(mm_scene_transition_read(7, unit, &value, &io));
                CHECK(value == ((fail == 0 || fail == 3) ? 4 : 2));
                CHECK(mm_scene_init(&decoded, unit));
                CHECK(mm_scene_decode_header(&h.memory.stream, &decoded));
                CHECK(decoded.firstFrame == -2 && decoded.lastFrame == 19);
                h.traces = 0;
                CHECK(!mm_scene_transition_write(7, unit, 5, &io));
                {
                    const int e[] = {110, 111};
                    expect(&h, e, 2);
                }
                h.header[0] = h.header[1] = 0;
                value = 99;
                CHECK(!mm_scene_transition_read(7, unit, &value, &io) && value == 99);
            }
}
int main(void)
{
    test_properties();
    test_swaps();
    test_playback();
    test_playback_caption_runtime();
    test_prepare_playback();
    test_files();
    puts("Scene control policy passed");
    return 0;
}
