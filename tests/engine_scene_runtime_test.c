#include "mm/scene_runtime.h"
#include "mm/movie_save.h"
#include "mm/actor_owner.h"
#include "mm/body_runtime.h"
#include "mm/playback.h"
#include "mm/scene_control.h"
#include "mm/scene_sound.h"
#include "scene_member_fixture.h"
#include "scene_prerender_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x)                                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(x))                                                                                                      \
        {                                                                                                              \
            fprintf(stderr, "Scene runtime line %d\n", __LINE__);                                                      \
            exit(1);                                                                                                   \
        }                                                                                                              \
    } while (0)
#include "scene_world_fixture.h"

typedef struct Object
{
    int id, fail, seek_started;
    struct Fixture *scene;
    MMActorOwner actor;
    MMActorMotionSound replay_cue;
    MMTextBoxState caption;
} Object;
typedef struct Fixture
{
    MMSceneRuntimeServices services;
    MMSceneOwner owner;
    MMMovieSaveState save_state;
    MMPlaybackState playback;
    SceneMemberMemory members;
    MMSceneTrack *frames;
    Object actors[3], texts[2];
    int playing, recording, fail_camera, fail_replay;
    int notices[7], sound, snapshots, ends, grow, runtime_binds;
    int ops[128], used, sound_plays, sound_cursor, pause_cursor[4], wait_before_notice, camera, camera_calls, duplicates;
} Fixture;
static void log_op(Fixture *f, int op)
{
    CHECK(f->used < 128);
    f->ops[f->used++] = op;
}
static void pause_type(void *p, int reason)
{
    Fixture *f = (Fixture *)p;
    CHECK(reason == 1 || reason == 3);
    f->pause_cursor[reason] = f->owner.runtime.next_event;
    f->wait_before_notice = f->playback.wait;
    log_op(f, 9 + reason);
}
static void play_sound(void *p, MMSceneSound *packet, MMU32 start)
{
    Fixture *f = (Fixture *)p;
    if (packet->sty == MM_SCENE_EVENT_MIDI)
    {
        CHECK(packet == f->owner.owned[MM_SCENE_BACKGROUND_SOUND] && start == 333);
        log_op(f, 68);
        return;
    }
    CHECK(packet->sty == 2 && start == 0);
    ++f->sound_plays;
    f->sound_cursor = f->owner.runtime.next_event;
    log_op(f, 11);
}
static void *duplicate_sound(void *p, void *payload)
{
    Fixture *f = (Fixture *)p;
    CHECK(((MMSceneSound *)payload)->sty == MM_SCENE_EVENT_MIDI);
    ++f->duplicates;
    return NULL;
}
static const MMBackgroundOwnerHost background_host = {0};
static int set_camera(void *p, MMBackgroundOwner *background, MMI32 camera)
{
    Fixture *f = (Fixture *)p;
    CHECK(background == f->owner.background);
    ++f->camera_calls;
    f->camera = camera;
    return !f->fail_camera;
}
static void event_diagnostic(void *p, int issue)
{
    CHECK(issue == MM_SCENE_EVENT_FIRST_CAMERA_FAILED);
    log_op((Fixture *)p, 30);
}
static void add_members(Fixture *f, int list, int count)
{
    Object *objects = list == MM_SCENE_TEXTS ? f->texts : f->actors;
    MMI32 i;
    for (i = mm_scene_member_count(&f->owner, list); i < count; ++i)
        CHECK(mm_scene_member_append(&f->owner, list, &objects[i]));
}
static int seek_fault(void *p)
{
    Object *actor = p;
    Fixture *f = actor->scene;
    if (!actor->seek_started)
    {
        actor->seek_started = 1;
        log_op(f, 40 + actor->id);
        if (f->grow && actor->id == 0)
            add_members(f, MM_SCENE_ACTORS, 3);
    }
    return actor->fail ? -3 : 0;
}
static int seek_noop(void *p)
{
    (void)p;
    return 1;
}
static void bind_seek_actor(void *p, MMActorPlaybackServices *out)
{
    Object *actor = p;
    MMActorPlaybackServices playback = {0};
    actor->seek_started = 0;
    playback.owner = &actor->actor;
    playback.timeline = mm_actor_track_timeline_services();
    playback.effects.context = actor;
    playback.effects.fault = seek_fault;
    playback.effects.reset_costume = seek_noop;
    playback.effects.suppress_sounds = seek_noop;
    *out = playback;
}
static void add_seek_actors(Fixture *f, int count)
{
    MMActorRoutePoint point = {0};
    int i;
    f->services.events.bind_actor_playback = bind_seek_actor;
    for (i = 0; i < 3; ++i)
    {
        MMActorOwner *actor = &f->actors[i].actor;
        mm_actor_owner_init(actor);
        actor->runtime.first = actor->runtime.state.frame = 1;
        actor->runtime.last = 10;
        CHECK(mm_actor_track_create(&actor->track, NULL, 0, NULL));
        CHECK(mm_actor_path_insert(actor->track.route, 0, &point));
    }
    add_members(f, MM_SCENE_ACTORS, count);
}
static void add_opening_cue(MMActorOwner *actor)
{
    MMActorEvent event = {0};
    MMActorSound sound = {0};
    event.nfrm = 1;
    event.aet = MM_ACTOR_SOUND;
    sound.cel = -1;
    CHECK(mm_actor_events_insert(actor->track.events, 0, sizeof(sound), &sound, &event));
}
static int seek_caption_view_count(void *p, MMTextBoxOperation operation, MMTextBoxRequest *request)
{
    Object *caption = p;
    Fixture *f = caption->scene;
    CHECK(operation == MM_TBOX_VIEW_COUNT);
    CHECK(f->owner.runtime.publication.phase == MM_MOVIE_FRAME_PREPARED);
    log_op(f, 40 + caption->id);
    request->value = 0;
    return caption->fail ? -3 : 1;
}
static int with_seek_caption(void *p, MMTextBoxRuntimeApply apply, void *context)
{
    Object *caption = p;
    MMTextBoxRuntime box = {0};
    MMTextBoxRuntimeServices services = {0};
    CHECK(*(const MMI32 *)context == caption->scene->owner.data.currentFrame);
    services.context = caption;
    services.call = seek_caption_view_count;
    return apply(context, &caption->caption, &box, &services);
}
static int replay_cel_count(void *p, MMI32 action, MMI32 *count)
{
    (void)p;
    CHECK(!action);
    *count = 1;
    return 1;
}
static int replay_cue(void *p, const MMActorSound *cue)
{
    Object *actor = p;
    CHECK(cue->cel == 0 && cue->tag.number == (MMU32)actor->id);
    log_op(actor->scene, 60 + actor->id);
    return actor->scene->fail_replay != actor->id + 1;
}
static void bind_replay_sound(void *p, MMActorSoundServices *sound)
{
    MMActorSoundServices services = {0};
    services.context = p;
    services.cues_only = 1;
    services.cel_count = replay_cel_count;
    services.cue = replay_cue;
    *sound = services;
}
static void bind_replay_actor(void *p, MMActorPlaybackServices *out)
{
    Object *actor = p;
    MMActorPlaybackServices playback = {0};
    playback.owner = &actor->actor;
    playback.effects.event_hooks.context = actor;
    playback.effects.event_hooks.bind_sound = bind_replay_sound;
    *out = playback;
}
static void add_replay_actors(Fixture *scene, int count)
{
    int i;
    scene->services.events.bind_actor_playback = bind_replay_actor;
    for (i = 0; i < count; ++i)
    {
        Object *actor = &scene->actors[i];
        actor->actor.runtime.state.onStage = 1;
        actor->replay_cue.sound.tag.number = actor->id;
        actor->actor.sounds.count = 1;
        actor->actor.sounds.storage.buffers[0].data = (unsigned char *)&actor->replay_cue;
    }
    add_members(scene, MM_SCENE_ACTORS, count);
}
static int playing(void *p)
{
    return ((Fixture *)p)->playing;
}
static int recording(void *p)
{
    return ((Fixture *)p)->recording;
}
static void notice(void *p, int kind, int value)
{
    Fixture *f = (Fixture *)p;
    CHECK(kind >= 0 && kind < 7);
    if (kind == MM_SCENE_INVALIDATE)
        CHECK(f->owner.runtime.publication.phase == MM_MOVIE_FRAME_COMMITTED &&
              f->owner.runtime.publication.frame == f->owner.data.currentFrame);
    ++f->notices[kind];
    if (kind == MM_SCENE_SOUND_INDICATOR)
        f->sound = value;
    log_op(f, 110 + kind);
}
static void init(Fixture *f)
{
    int i;
    MMSceneRuntimeServices *s;
    if (f->frames)
        mm_scene_track_dispose(f->frames);
    for (i = 0; i < 3; ++i)
        mm_actor_track_dispose(&f->actors[i].actor.track, NULL);
    mm_scene_owner_remove_background(&f->owner);
    memset(f, 0, sizeof(*f));
    init_scene_members(&f->owner, &f->members);
    mm_scene_owner_set_movie(&f->owner, f, &f->save_state);
    f->frames = &f->owner.tracks[MM_SCENE_FRAMES];
    CHECK(mm_scene_track_init(f->frames, NULL, 0));
    f->owner.background = mm_background_owner_create(&background_host);
    CHECK(f->owner.background);
    f->owner.data.firstFrame = f->owner.data.currentFrame = 1;
    f->owner.data.lastFrame = 10;
    for (i = 0; i < 3; ++i)
    {
        f->actors[i].id = i;
        f->actors[i].scene = f;
    }
    for (i = 0; i < 2; ++i)
    {
        f->texts[i].id = i + 3;
        f->texts[i].scene = f;
    }
    s = &f->services;
    s->context = f;
    s->events.context = f;
    s->events.owner = &f->owner;
    s->events.pause_type = pause_type;
    s->events.playback = &f->playback;
    s->events.play_sound = play_sound;
    s->events.duplicate_sound = duplicate_sound;
    s->events.set_camera = set_camera;
    s->events.diagnostic = event_diagnostic;
    s->events.with_caption = with_seek_caption;
    s->playing = playing;
    s->recording = recording;
    s->notice = notice;
}
static void append(Fixture *f, MMI32 frame, int kind, MMI32 bytes, const void *payload)
{
    MMSceneTrackEvent event;
    event.frame = frame;
    event.kind = kind;
    CHECK(mm_scene_track_insert(f->frames, f->frames->rows.count, bytes, payload, &event));
}
static void events(Fixture *f)
{
    MMI32 pause[2] = {1, 10}, camera = 4;
    MMSceneSound sound = {0, 2, 0, 0};
    append(f, 1, MM_SCENE_PAUSE, sizeof(pause), pause);
    append(f, 3, MM_SCENE_PLAY_SOUND, sizeof(sound), &sound);
    pause[0] = 3;
    pause[1] = 30;
    append(f, 3, MM_SCENE_PAUSE, sizeof(pause), pause);
    append(f, 7, MM_SCENE_CHANGE_CAMERA, sizeof(camera), &camera);
}
static void seeks(void)
{
    Fixture f = {0};
    MMSceneSound midi = {0, MM_SCENE_EVENT_MIDI, 0, 0};
    int sound;
    init(&f);
    events(&f);
    f.recording = 1;
    add_seek_actors(&f, 1);
    add_members(&f, MM_SCENE_TEXTS, 1);
    add_opening_cue(&f.actors[0].actor);
    f.actors[0].actor.runtime.state.nextEvent = 1;
    CHECK(mm_scene_goto(3, &f.services));
    CHECK(f.owner.runtime.next_event == 3 && f.owner.data.currentFrame == 3);
    CHECK(f.actors[0].actor.runtime.state.frame == 3 && f.texts[0].caption.current == 3);
    CHECK(f.sound_plays == 1 && f.sound_cursor == 1 && f.pause_cursor[1] == 0 && f.pause_cursor[3] == 2);
    CHECK(!f.playback.wait && !f.playback.pauseTicks);
    CHECK(f.used == 9 && f.ops[0] == 111 && f.ops[1] == 110 && f.ops[2] == 10 && f.ops[3] == 11 &&
          f.ops[4] == 12 && f.ops[5] == 40 && f.ops[6] == 43 && f.ops[7] == 110 + MM_SCENE_INVALIDATE && f.ops[8] == 110 + MM_SCENE_SOUND_INDICATOR && f.sound);
    f.used = 0;
    f.sound_plays = 0;
    f.sound = 0;
    CHECK(mm_scene_goto(3, &f.services));
    CHECK(!f.sound_plays && f.used == 3 && f.ops[0] == 40 && f.ops[1] == 43 && f.ops[2] == 110 + MM_SCENE_INVALIDATE);
    f.used = 0;
    CHECK(mm_scene_replay(0, &f.services));
    CHECK(f.used == 1 && f.ops[0] == 12 && !f.sound_plays);
    CHECK(!f.playback.wait && !f.playback.pauseTicks);
    f.used = 0;
    add_replay_actors(&f, 1);
    CHECK(mm_scene_replay((MMU32) ~(MMU32)0, &f.services));
    CHECK(f.used == 3 && f.ops[0] == 12 && f.ops[1] == 11 && f.ops[2] == 60);
    CHECK(!f.wait_before_notice && f.playback.wait == MM_PLAYBACK_WAIT_TIME && f.playback.pauseTicks == 30);
    f.services.events.bind_actor_playback = bind_seek_actor;
    f.actors[0].actor.runtime.state.onStage = 0;
    f.used = 0;
    f.sound = 0;
    CHECK(mm_scene_goto(1, &f.services));
    CHECK(f.ops[0] == 110 && f.ops[1] == 10);
    CHECK(f.owner.runtime.next_event == 1 && f.sound == 1);
    CHECK(f.actors[0].actor.runtime.state.frame == 1 && f.texts[0].caption.current == 1);

    init(&f);
    events(&f);
    f.owner.runtime.disabled = 0;
    CHECK(mm_scene_goto(3, &f.services));
    CHECK(f.sound_plays == 1 && f.sound_cursor == 1 && f.pause_cursor[3] == 2 && !f.wait_before_notice);
    CHECK(f.playback.wait == MM_PLAYBACK_WAIT_TIME && f.playback.pauseTicks == 30 && f.owner.runtime.next_event == 3);

    init(&f);
    events(&f);
    f.owner.runtime.disabled = 0;
    CHECK(mm_scene_goto(4, &f.services));
    CHECK(!f.sound_plays && !f.playback.wait && !f.playback.pauseTicks && !f.sound);
    CHECK(f.pause_cursor[3] == 2 && !f.camera_calls && f.owner.runtime.next_event == 3);
    CHECK(mm_scene_goto(7, &f.services));
    CHECK(f.camera_calls == 1 && f.camera == 4 && f.owner.runtime.next_event == 4);

    init(&f);
    events(&f);
    CHECK(mm_scene_track_put(f.frames, 1, sizeof(midi), &midi));
    CHECK(!mm_scene_goto(11, &f.services));
    CHECK(f.duplicates == 1 && !f.sound_plays && f.owner.runtime.next_event == 1);
    CHECK(f.owner.data.currentFrame == 11 && f.owner.data.lastFrame == 11 && f.save_state.autosaveDirty);
    CHECK(f.notices[MM_SCENE_GOTO_FAILURE] == 1 && !f.notices[MM_SCENE_INVALIDATE]);
    init(&f);
    events(&f);
    f.fail_camera = 1;
    CHECK(!mm_scene_goto(7, &f.services));
    CHECK(f.owner.runtime.next_event == 3 && f.owner.data.currentFrame == 7 && f.camera == 4 && !f.sound_plays);
    CHECK(f.notices[MM_SCENE_GOTO_FAILURE] == 1 && !f.notices[MM_SCENE_INVALIDATE]);
    init(&f);
    events(&f);
    f.owner.runtime.next_event = 4;
    f.owner.data.currentFrame = 8;
    f.fail_camera = 1;
    CHECK(!mm_scene_goto(1, &f.services));
    CHECK(f.owner.runtime.next_event == 4 && f.owner.data.currentFrame == 1 && f.camera_calls == 1 && f.camera == 0);
    CHECK(f.notices[MM_SCENE_GOTO_FAILURE] == 1 && f.ops[1] == 30);
    init(&f);
    events(&f);
    f.owner.runtime.next_event = 3;
    CHECK(mm_scene_track_put(f.frames, 1, sizeof(midi), &midi));
    f.owner.data.currentFrame = 3;
    CHECK(!mm_scene_replay(8, &f.services));
    CHECK(f.owner.runtime.next_event == 3 && f.notices[MM_SCENE_GOTO_FAILURE] == 1);
    f.owner.runtime.next_event = 4;
    f.owner.data.currentFrame = 7;
    CHECK(mm_scene_replay((MMU32) ~(MMU32)0, &f.services) && !f.camera_calls);
    init(&f);
    add_seek_actors(&f, 2);
    add_members(&f, MM_SCENE_TEXTS, 1);
    f.actors[1].fail = 1;
    CHECK(!mm_scene_goto(2, &f.services));
    CHECK(!f.notices[MM_SCENE_GOTO_FAILURE] && !f.notices[MM_SCENE_INVALIDATE]);
    CHECK(f.actors[0].actor.runtime.state.frame == 2 && f.texts[0].caption.current == 0);
    CHECK(f.owner.runtime.publication.phase == MM_MOVIE_FRAME_PARTIAL);
    init(&f);
    add_members(&f, MM_SCENE_TEXTS, 2);
    f.texts[1].fail = 1;
    CHECK(!mm_scene_goto(2, &f.services));
    CHECK(!f.notices[MM_SCENE_GOTO_FAILURE] && !f.notices[MM_SCENE_INVALIDATE]);
    CHECK(f.texts[0].caption.current == 2 && f.texts[1].caption.current == 0);
    CHECK(f.owner.runtime.publication.phase == MM_MOVIE_FRAME_PARTIAL);
    init(&f);
    add_replay_actors(&f, 3);
    f.fail_replay = 2;
    CHECK(mm_scene_replay(MM_SCENE_EFFECT_ACTORS, &f.services) && !f.used);
    CHECK(!mm_scene_replay(MM_SCENE_EFFECT_ACTORS | MM_SCENE_EFFECT_SOUNDS, &f.services));
    CHECK(f.used == 2 && f.ops[0] == 60 && f.ops[1] == 61 && !f.notices[MM_SCENE_GOTO_FAILURE]);
    init(&f);
    f.owner.runtime.disabled = 12;
    add_members(&f, MM_SCENE_ACTORS, 3);
    add_members(&f, MM_SCENE_TEXTS, 2);
    CHECK(mm_scene_goto(2, &f.services));
    CHECK(f.used == 3);
    init(&f);
    add_seek_actors(&f, 1);
    add_opening_cue(&f.actors[0].actor);
    f.actors[0].actor.runtime.state.frame = 0;
    f.grow = 1;
    sound = 0;
    CHECK(mm_scene_force(1, 0, &sound, &f.services));
    CHECK(sound == 1 && f.used == 3 && f.ops[2] == 42);
    CHECK(f.actors[0].actor.runtime.state.frame == 1 && mm_scene_member_count(&f.owner, MM_SCENE_ACTORS) == 3);
    f.used = 0;
    f.grow = 0;
    f.actors[0].actor.runtime.state.frame = f.actors[0].actor.runtime.state.nextEvent = 0;
    CHECK(mm_scene_force(1, 0, 0, &f.services));
    f.actors[1].fail = 1;
    f.actors[0].actor.runtime.state.frame = f.actors[0].actor.runtime.state.nextEvent = 0;
    f.used = 0;
    sound = 0;
    CHECK(!mm_scene_force(1, 0, &sound, &f.services) && sound && f.used == 2);
    init(&f);
    f.owner.runtime.disabled = 12;
    CHECK(mm_scene_goto((-2147483647 - 1), &f.services));
    CHECK(f.owner.data.firstFrame == (-2147483647 - 1));
    CHECK(mm_scene_goto(2147483647, &f.services));
    CHECK(f.owner.data.lastFrame == 2147483647);
    mm_scene_track_dispose(f.frames);
    mm_scene_owner_remove_background(&f.owner);
}
static void bind_range_actor(void *object, MMActorPlaybackServices *out)
{
    MMActorPlaybackServices services = {0};
    services.owner = object;
    *out = services;
}
static int range_caption(void *caption, MMTextBoxRuntimeApply apply, void *context)
{
    MMTextBoxRuntime box = {0};
    MMTextBoxRuntimeServices services = {0};
    return apply(context, caption, &box, &services);
}
static void ranges(void)
{
    Fixture f = {0};
    MMActorOwner actors[2] = {0};
    MMTextBoxState caption = {0};
    MMSceneTrackEvent row;
    MMI32 first_camera = 1, last_camera = 2, pause[2] = {1, 10}, camera;
    int i;
    init(&f);
    append(&f, 1, MM_SCENE_CHANGE_CAMERA, sizeof(first_camera), &first_camera);
    append(&f, 1, MM_SCENE_PAUSE, sizeof(pause), pause);
    append(&f, 1, MM_SCENE_CHANGE_CAMERA, sizeof(last_camera), &last_camera);
    f.services.events.bind_actor_playback = bind_range_actor;
    f.services.events.with_caption = range_caption;
    actors[0].runtime.first = -2;
    actors[0].runtime.last = 12;
    actors[1].runtime.first = MM_ACTOR_FRAME_UNPLACED;
    actors[1].runtime.last = 100;
    caption.first = -4;
    caption.end = 12;
    CHECK(mm_scene_member_append(&f.owner, MM_SCENE_ACTORS, &actors[0]));
    CHECK(mm_scene_member_append(&f.owner, MM_SCENE_ACTORS, &actors[1]));
    CHECK(mm_scene_member_append(&f.owner, MM_SCENE_TEXTS, &caption));
    mm_scene_extend_range(&f.services);
    CHECK(f.owner.data.firstFrame == -4 && f.owner.data.lastFrame == 12);
    for (i = 0; i < 2; ++i)
    {
        CHECK(mm_scene_track_get(f.frames, i, &row) && row.frame == -4 && row.kind == MM_SCENE_CHANGE_CAMERA);
        memcpy(&camera, mm_scene_track_payload(f.frames, i, NULL), sizeof(camera));
        CHECK(camera == i + 1);
    }
    CHECK(mm_scene_track_get(f.frames, 2, &row) && row.frame == 1 && row.kind == MM_SCENE_PAUSE);
    CHECK(!f.save_state.autosaveDirty);
    mm_scene_track_dispose(f.frames);
    mm_scene_owner_remove_background(&f.owner);
}
static void playback_position(void)
{
    MMSceneOwner owner = {0};
    MMMovieLiveFrame *position = &owner.runtime.publication;
    int phase;
    owner.data.currentFrame = 4;
    position->frame = 4;
    CHECK(!mm_scene_playback_position(&owner));
    for (phase = MM_MOVIE_FRAME_PARTIAL; phase <= MM_MOVIE_FRAME_COMMITTED; ++phase)
    {
        position->phase = phase;
        CHECK(mm_scene_playback_position(&owner) == position);
    }
    owner.data.currentFrame = 5;
    CHECK(!mm_scene_playback_position(&owner));
}
static void prepares_playback_frame(void)
{
    Fixture f = {0};
    const MMU32 other_effects = MM_SCENE_EFFECT_SOUNDS | MM_SCENE_EFFECT_PAUSES;
    int fail;
    for (fail = 0; fail < 2; ++fail)
    {
        init(&f);
        add_members(&f, MM_SCENE_ACTORS, 1);
        add_members(&f, MM_SCENE_TEXTS, 2);
        f.playing = 1;
        f.actors[0].fail = 1;
        f.texts[1].fail = fail;
        f.owner.data.currentFrame = 4;
        f.owner.runtime.disabled = other_effects | MM_SCENE_EFFECT_TEXTS;
        if (fail)
            f.owner.runtime.disabled |= MM_SCENE_EFFECT_ACTORS;
        CHECK(mm_scene_prepare_playback_frame(&f.services) == !fail);
        CHECK(f.owner.data.currentFrame == 4 && f.owner.runtime.disabled == other_effects);
        CHECK(!f.snapshots && f.used == (fail ? 2 : 3) && f.ops[0] == 43 && f.ops[1] == 44);
        CHECK(f.notices[MM_SCENE_INVALIDATE] == !fail);
        CHECK(f.texts[0].caption.current == 4 && f.texts[1].caption.current == (fail ? 0 : 4));
    }
    mm_scene_track_dispose(f.frames);
    mm_scene_owner_remove_background(&f.owner);
}

typedef struct CaptionScrollProbe
{
    int scrolling, remaining[2], queries[2], steps[2], scrolling_at_step[2], step_error[2];
    MMTextBoxState captions[2];
    MMTextBoxRuntime boxes[2];
} CaptionScrollProbe;

static int caption_needs_scroll(void *context, void *caption)
{
    CaptionScrollProbe *probe = context;
    int i = ((Object *)caption)->id - 3;
    CHECK(i >= 0 && i < 2);
    ++probe->queries[i];
    return probe->remaining[i];
}

static int caption_scroll(void *context, void *caption)
{
    CaptionScrollProbe *probe = context;
    int i = ((Object *)caption)->id - 3;
    CHECK(i >= 0 && i < 2);
    probe->scrolling_at_step[i] = probe->scrolling;
    if (probe->step_error[i])
        return probe->step_error[i];
    ++probe->steps[i];
    --probe->remaining[i];
    return 1;
}

typedef struct CaptionScrollHost
{
    CaptionScrollProbe *probe;
    void *caption;
} CaptionScrollHost;

static int caption_call(void *context, MMTextBoxOperation operation, MMTextBoxRequest *request)
{
    CaptionScrollHost *host = context;
    if (operation == MM_TBOX_VIEW)
    {
        request->object = host->caption;
        return 1;
    }
    CHECK(request->object == host->caption);
    if (operation == MM_TBOX_NEEDS_SCROLL)
    {
        int status = caption_needs_scroll(host->probe, host->caption);
        if (status < 0)
            return status;
        request->value = status;
        return 1;
    }
    CHECK(operation == MM_TBOX_SCROLL);
    return caption_scroll(host->probe, host->caption);
}

static int with_caption(void *context, void *caption, MMTextBoxRuntimeApply apply, void *operation_context)
{
    CaptionScrollProbe *probe = context;
    CaptionScrollHost host;
    MMTextBoxRuntimeServices runtime = {0};
    int index = ((Object *)caption)->id - 3;
    CHECK(index >= 0 && index < 2);
    host.probe = probe;
    host.caption = caption;
    runtime.context = &host;
    runtime.call = caption_call;
    return apply(operation_context, &probe->captions[index], &probe->boxes[index], &runtime);
}

static void scans_and_steps_captions(void)
{
    Fixture f = {0};
    CaptionScrollProbe probe = {0};
    MMSceneCaptionScrollServices services = {NULL, with_caption};
    services.context = &probe;
    init(&f);
    add_members(&f, MM_SCENE_ACTORS, 1);
    CHECK(!mm_scene_playback_scroll(&f.owner, NULL, &services));
    add_members(&f, MM_SCENE_TEXTS, 2);
    probe.remaining[0] = 1;
    probe.remaining[1] = 2;
    probe.captions[0].story = 1;
    probe.captions[1].first = 3;
    probe.captions[1].current = 4;
    CHECK(!mm_scene_playback_scroll(&f.owner, &probe.scrolling, &services));
    CHECK(!probe.queries[0] && !probe.queries[1] && !probe.scrolling);
    probe.captions[0].story = 0;
    probe.captions[1].current = 3;

    CHECK(mm_scene_playback_scroll(&f.owner, NULL, &services) == 1);
    CHECK(probe.queries[0] == 1 && probe.queries[1] == 0);
    CHECK(!probe.scrolling && !probe.steps[0] && !probe.steps[1]);
    CHECK(mm_scene_playback_scroll(&f.owner, &probe.scrolling, &services) == 1);
    CHECK(probe.steps[0] == 1 && probe.steps[1] == 1);
    CHECK(probe.scrolling && !probe.scrolling_at_step[0] && probe.scrolling_at_step[1]);

    probe.scrolling = 0;
    CHECK(mm_scene_playback_scroll(&f.owner, &probe.scrolling, &services) == 1);
    CHECK(probe.steps[0] == 1 && probe.steps[1] == 2 && !probe.scrolling_at_step[1]);
    probe.scrolling = 0;
    CHECK(!mm_scene_playback_scroll(&f.owner, &probe.scrolling, &services));
    CHECK(!probe.scrolling && probe.steps[0] == 1 && probe.steps[1] == 2);

    probe.remaining[0] = 1;
    probe.remaining[1] = -2;
    CHECK(mm_scene_playback_scroll(&f.owner, &probe.scrolling, &services) == -2);
    CHECK(probe.scrolling && probe.steps[0] == 2 && probe.steps[1] == 2);

    probe.scrolling = 0;
    probe.remaining[0] = 1;
    probe.step_error[0] = -1;
    CHECK(mm_scene_playback_scroll(&f.owner, &probe.scrolling, &services) == -1);
    CHECK(!probe.scrolling && probe.steps[0] == 2 && probe.steps[1] == 2);
    mm_scene_track_dispose(f.frames);
    mm_scene_owner_remove_background(&f.owner);
}

static void replays_playback_scene(void)
{
    Fixture f = {0};
    MMSceneSound background = {65536, MM_SCENE_EVENT_MIDI, 1, 0};
    int fail;
    for (fail = 0; fail < 2; ++fail)
    {
        init(&f);
        events(&f);
        add_replay_actors(&f, 1);
        add_members(&f, MM_SCENE_TEXTS, 1);
        f.owner.data.firstFrame = 3;
        f.owner.data.currentFrame = 3;
        f.owner.runtime.background_frame = 1;
        f.owner.owned[MM_SCENE_BACKGROUND_SOUND] = &background;
        f.owner.runtime.next_event = 3;
        f.owner.runtime.disabled = MM_SCENE_EFFECT_PAUSES | MM_SCENE_EFFECT_SOUNDS;
        f.fail_replay = fail;
        CHECK(mm_scene_replay_playback(&f.services) == !fail);
        CHECK(f.owner.runtime.disabled == (MM_SCENE_EFFECT_SOUNDS | MM_SCENE_EFFECT_TEXTS));
        CHECK(f.owner.data.currentFrame == 3 && f.owner.runtime.next_event == 3);
        CHECK(f.used == (fail ? 3 : 4));
        CHECK(f.ops[0] == 12 && f.ops[1] == 11 && f.ops[2] == 60);
        CHECK(!f.wait_before_notice && f.playback.wait == MM_PLAYBACK_WAIT_TIME && f.playback.pauseTicks == 30);
        if (!fail)
            CHECK(f.ops[3] == 68);
    }
    mm_scene_track_dispose(f.frames);
    mm_scene_owner_remove_background(&f.owner);
}

typedef struct RuntimeActor
{
    MMActorOwner owner;
    const MMBodyRuntimeServices *body_services;
    int cues, motions, motion_queries, poses, binds, seek_failures;
    int reject_cue, fail_seek;
    int incomplete_lifetimes;
} RuntimeActor;

enum { ACTOR_FRAME_CUE = 41, ACTOR_MOTION_CUE = 42 };

static int actor_cue(void *p, const MMActorSound *sound)
{
    RuntimeActor *actor = p;
    MMActorEvent event;
    if (sound->tag.number == ACTOR_MOTION_CUE)
    {
        CHECK(sound->cel == 0 && actor->cues > 0 && actor->motion_queries == actor->motions + 1);
        ++actor->motions;
        return 1;
    }
    CHECK(sound->tag.number == ACTOR_FRAME_CUE && sound->cel == -1 && actor->owner.runtime.state.frame == 2);
    CHECK(mm_actor_events_get_fixed(actor->owner.track.events, 0, &event) && event.nfrm == 2);
    ++actor->cues;
    return !actor->reject_cue;
}

static int actor_sound_cels(void *p, MMI32 action, MMI32 *count)
{
    RuntimeActor *actor = p;
    CHECK(action == actor->owner.runtime.state.action);
    *count = 1;
    ++actor->motion_queries;
    return 1;
}

static void bind_actor_sound(void *p, MMActorSoundServices *sound)
{
    MMActorSoundServices s = {0};
    s.context = p;
    s.cues_only = 1;
    s.cel_count = actor_sound_cels;
    s.cue = actor_cue;
    *sound = s;
}

static void actor_position(void *p)
{
    RuntimeActor *actor = p;
    CHECK(actor->owner.runtime.state.position.dxr == 65536);
    ++actor->poses;
}

static int actor_cel(void *p)
{
    return ((RuntimeActor *)p)->poses > 0;
}

static int actor_fault(void *p)
{
    return ((RuntimeActor *)p)->fail_seek ? -3 : 0;
}

static void actor_seek_failed(void *p, MMI32 frame)
{
    RuntimeActor *actor = p;
    CHECK(frame == 3);
    ++actor->seek_failures;
}

static void attach_actor(void *p, void *object)
{
    Fixture *scene = p;
    RuntimeActor *actor = object;
    actor->owner.runtime.scene = &scene->owner;
}

static void actor_lifetime_diagnostic(void *p, int issue)
{
    RuntimeActor *actor = p;
    CHECK(issue == MM_ACTOR_LIFETIME_INCOMPLETE);
    ++actor->incomplete_lifetimes;
}

static void bind_actor_playback(void *object, MMActorPlaybackServices *playback)
{
    RuntimeActor *actor = object;
    MMActorPlaybackEffects effects = {0};
    CHECK(actor->owner.runtime.scene);
    ++actor->binds;
    effects.context = actor;
    effects.event_hooks.context = actor;
    effects.event_hooks.bind_sound = bind_actor_sound;
    effects.position_body = actor_position;
    effects.select_cel = actor_cel;
    effects.renderer.body = actor->body_services;
    effects.fault = actor_fault;
    effects.seek_failed = actor_seek_failed;
    playback->owner = &actor->owner;
    playback->timeline = mm_actor_track_timeline_services();
    playback->timeline.context = actor;
    playback->timeline.diagnostic = actor_lifetime_diagnostic;
    playback->effects = effects;
}

static void actor_owner_playback(void)
{
    Fixture scene = {0};
    RuntimeActor actors[2] = {0};
    MMActorPlaybackServices playback;
    MMActorRoutePoint point = {0};
    MMActorEvent event = {0};
    MMActorSound sound = {0};
    MMI32 freeze = 1;
    int i;
    init(&scene);
    scene.services.events.bind_actor = attach_actor;
    scene.services.events.bind_actor_playback = bind_actor_playback;
    point.xyz.dxr = 65536;
    for (i = 0; i < 2; ++i)
    {
        RuntimeActor *actor = &actors[i];
        void *object = actor;
        mm_actor_owner_init(&actor->owner);
        actor->owner.runtime.first = actor->owner.runtime.state.frame = 1;
        actor->owner.runtime.last = 5;
        actor->owner.runtime.state.step = 0;
        CHECK(mm_actor_track_create(&actor->owner.track, NULL, 0, NULL));
        CHECK(mm_actor_path_insert(actor->owner.track.route, 0, &point));
        CHECK(!mm_scene_play_event(1, MM_SCENE_ADD_ACTOR, &object, 0, &scene.services.events));
        CHECK(actor->owner.runtime.scene == &scene.owner && mm_scene_member_count(&scene.owner, MM_SCENE_ACTORS) == i);
        actor->owner.runtime.body = object;
        CHECK(mm_scene_play_event(1, MM_SCENE_ADD_ACTOR, &object, 0, &scene.services.events));
    }
    actors[0].owner.runtime.state.onStage = 1;
    event.aet = MM_ACTOR_SOUND;
    event.nfrm = -1;
    event.rtel.dnfrm = 1;
    sound.tag.number = ACTOR_FRAME_CUE;
    sound.cel = -1;
    CHECK(mm_actor_events_insert(actors[0].owner.track.events, 0, sizeof(sound), &sound, &event));
    sound.tag.number = ACTOR_MOTION_CUE;
    sound.cel = 0;
    CHECK(mm_actor_events_insert(actors[0].owner.track.events, 1, sizeof(sound), &sound, &event));
    event.aet = MM_ACTOR_FREEZE;
    CHECK(mm_actor_events_insert(actors[0].owner.track.events, 2, sizeof(freeze), &freeze, &event));
    CHECK(mm_scene_goto(2, &scene.services));
    CHECK(actors[0].owner.runtime.state.frame == 2 && actors[1].owner.runtime.state.frame == 2);
    CHECK(actors[0].owner.runtime.state.frozen);
    CHECK(mm_actor_events_get_fixed(actors[0].owner.track.events, 2, &event) && event.nfrm == 2);
    CHECK(scene.sound && actors[0].cues == 1 && actors[0].motions == 1 && actors[0].poses == 1);
    CHECK(mm_scene_replay(MM_SCENE_EFFECT_ACTORS, &scene.services));
    CHECK(actors[0].binds == 3 && actors[0].cues == 1);
    CHECK(mm_actor_events_get_fixed(actors[0].owner.track.events, 0, &event));
    event.nfrm = -2;
    CHECK(mm_actor_events_set_fixed(actors[0].owner.track.events, 0, &event));
    actors[0].reject_cue = 1;
    CHECK(!mm_scene_replay(MM_SCENE_EFFECT_ACTORS | MM_SCENE_EFFECT_SOUNDS, &scene.services));
    CHECK(actors[0].cues == 2 && actors[0].motion_queries == 1 && actors[0].motions == 1 && actors[1].binds == 3);
    actors[0].reject_cue = 0;
    CHECK(mm_scene_replay(MM_SCENE_EFFECT_ACTORS | MM_SCENE_EFFECT_SOUNDS, &scene.services));
    CHECK(actors[0].cues == 3 && actors[0].motions == 2 && !actors[1].motions);
    bind_actor_playback(&actors[0], &playback);
    CHECK(mm_actor_owner_seek(playback.owner, 4, NULL, &playback.timeline, &playback.effects) > 0);
    CHECK(mm_actor_owner_seek(playback.owner, 3, NULL, &playback.timeline, &playback.effects) > 0);
    CHECK(actors[0].owner.runtime.state.frame == 3 && actors[0].motions == 4 && actors[0].poses == 2);
    actors[1].fail_seek = 1;
    actors[0].owner.runtime.state.onStage = 0;
    CHECK(!mm_scene_goto(3, &scene.services));
    CHECK(actors[0].owner.runtime.state.frame == 3 && actors[0].seek_failures == 0 && actors[1].seek_failures == 1);
    CHECK(scene.owner.runtime.publication.phase == MM_MOVIE_FRAME_PARTIAL);
    CHECK(scene.notices[MM_SCENE_INVALIDATE] == 1);
    for (i = 0; i < 2; ++i)
    {
        mm_actor_track_dispose(&actors[i].owner.track, NULL);
        mm_actor_sounds_dispose(&actors[i].owner.sounds);
    }
    mm_scene_track_dispose(scene.frames);
    mm_scene_owner_remove_background(&scene.owner);
}

static void bind_runtime(void *p, MMSceneRuntimeServices *out)
{
    Fixture *scene = p;
    ++scene->runtime_binds;
    *out = scene->services;
}

static void actor_owner_lifetimes(MMI32 partial_first)
{
    Fixture scene = {0};
    RuntimeActor actors[3] = {0};
    MMScenePlaybackServices playback = {0};
    MMActorRoutePoint point = {0};
    MMActorEvent event = {0};
    MMActorEntrance entrance = {0};
    MMSceneTrackEvent camera_row;
    MMI32 step = -65536L, camera = 2;
    int i;
    init(&scene);
    scene.services.events.bind_actor_playback = bind_actor_playback;
    playback.context = &scene;
    playback.owner = &scene.owner;
    playback.bind_actor_playback = bind_actor_playback;
    playback.bind_runtime = bind_runtime;
    append(&scene, 1, MM_SCENE_CHANGE_CAMERA, sizeof(camera), &camera);
    for (i = 0; i < 3; ++i)
    {
        RuntimeActor *actor = &actors[i];
        mm_actor_owner_init(&actor->owner);
        CHECK(mm_actor_track_create(&actor->owner.track, NULL, 0, NULL));
        attach_actor(&scene, actor);
        CHECK(mm_scene_member_append(&scene.owner, MM_SCENE_ACTORS, actor));
    }
    actors[0].owner.runtime.first = partial_first;
    actors[0].owner.runtime.last = 900;
    actors[0].owner.runtime.life_dirty = 1;
    point.dwr = 65536;
    CHECK(mm_actor_path_insert(actors[0].owner.track.route, 0, &point));
    point.xyz.dxr = 65536;
    point.dwr = 0;
    CHECK(mm_actor_path_insert(actors[0].owner.track.route, 1, &point));
    event.aet = MM_ACTOR_ADD;
    event.nfrm = partial_first;
    CHECK(mm_actor_events_insert(actors[0].owner.track.events, 0, sizeof(entrance), &entrance, &event));
    event.aet = MM_ACTOR_STEP;
    CHECK(mm_actor_events_insert(actors[0].owner.track.events, 1, sizeof(step), &step, &event));
    actors[1].owner.runtime.last = 999;
    actors[2].owner.runtime.first = 12;
    actors[2].owner.runtime.life_dirty = 1;

    mm_scene_extend_range(&scene.services);
    CHECK(scene.owner.data.firstFrame == (partial_first < 1 ? partial_first : 1));
    CHECK(scene.owner.data.lastFrame == 12);
    CHECK(mm_scene_track_get(scene.frames, 0, &camera_row) && camera_row.frame == scene.owner.data.firstFrame);
    CHECK(actors[0].incomplete_lifetimes == 1 && actors[0].owner.runtime.life_dirty);
    CHECK(actors[0].owner.runtime.last == partial_first + 1);
    CHECK(actors[1].owner.runtime.last == 999 && !actors[2].owner.runtime.life_dirty);
    CHECK(actors[0].binds == 1 && actors[1].binds == 1 && actors[2].binds == 1);

    actors[2].owner.runtime.life_dirty = 1;
    CHECK(!mm_scene_start_playing(&playback));
    CHECK(!scene.runtime_binds && actors[0].incomplete_lifetimes == 2);
    CHECK(actors[1].binds == 2 && actors[2].binds == 1 && actors[2].owner.runtime.life_dirty);
    mm_scene_member_remove(&scene.owner, MM_SCENE_ACTORS, 1);
    CHECK(mm_scene_start_playing(&playback));
    CHECK(scene.runtime_binds == 1 && actors[0].incomplete_lifetimes == 3);
    CHECK(actors[2].binds == 2 && !actors[2].owner.runtime.life_dirty);

    for (i = 0; i < 3; ++i)
    {
        mm_actor_track_dispose(&actors[i].owner.track, NULL);
        mm_actor_sounds_dispose(&actors[i].owner.sounds);
    }
    mm_scene_track_dispose(scene.frames);
    mm_scene_owner_remove_background(&scene.owner);
}

typedef struct PrerenderActors
{
    Fixture scene;
    SceneWorldFixture world;
    MMBodyRuntimeServices body_services;
    RuntimeActor actors[3];
    PrerenderBody bodies[3];
} PrerenderActors;

static void prerender_rendered(void *p, const MMRenderFrame *frame)
{
    PrerenderActors *f = p;
    const MMMovieLiveFrame *position = mm_scene_playback_position(&f->scene.owner);
    CHECK(frame->scene->position.phase == (position ? position->phase : 0));
    if (position)
        CHECK(frame->scene->position.frame == position->frame);
    ++f->scene.snapshots;
    log_op(&f->scene, 100);
}

static void prerender_restored(void *p)
{
    PrerenderActors *f = p;
    ++f->scene.ends;
    log_op(&f->scene, 101);
}

static int prerender_world(void *p, MMWorldAccess access, MMWorldApply apply, const void *request)
{
    PrerenderActors *f = p;
    return with_scene_world(&f->world, access, apply, request);
}

static void init_prerender_actors(PrerenderActors *f, int count)
{
    Fixture *scene = &f->scene;
    MMActorRoutePoint point = {0};
    int i;
    init(scene);
    scene->playing = 1;
    scene->services.events.bind_actor_playback = bind_actor_playback;
    scene->services.with_world = prerender_world;
    init_scene_world(&f->world, f, prerender_rendered, prerender_restored);
    f->body_services = prerender_body_services();
    for (i = 0; i < count; ++i)
    {
        RuntimeActor *actor = &f->actors[i];
        PrerenderBody *body = &f->bodies[i];
        mm_actor_owner_init(&actor->owner);
        CHECK(mm_actor_track_create(&actor->owner.track, NULL, 0, NULL));
        CHECK(mm_actor_path_insert(actor->owner.track.route, 0, &point));
        attach_actor(scene, actor);
        actor->owner.runtime.body = body;
        actor->owner.runtime.first = actor->owner.runtime.state.frame = 1;
        actor->owner.runtime.last = 10;
        actor->owner.runtime.state.frozen = 1;
        actor->owner.runtime.state.celCount = 3;
        init_prerender_body(body, 0);
        actor->body_services = &f->body_services;
        CHECK(mm_scene_member_append(&scene->owner, MM_SCENE_ACTORS, actor));
    }
}

static void dispose_prerender_actors(PrerenderActors *f)
{
    MMI32 i;
    for (i = 0; i < mm_scene_member_count(&f->scene.owner, MM_SCENE_ACTORS); ++i)
    {
        mm_actor_track_dispose(&f->actors[i].owner.track, NULL);
        mm_actor_sounds_dispose(&f->actors[i].owner.sounds);
    }
    mm_scene_track_dispose(f->scene.frames);
    mm_scene_owner_remove_background(&f->scene.owner);
    dispose_scene_world(&f->world);
}

static void prerender_frame_boundaries(void)
{
    enum { IDLE, MID_SCENE, EXPLICIT_START, AT_CUT, ALL_LIVE };
    int scenario;
    for (scenario = IDLE; scenario <= ALL_LIVE; ++scenario)
    {
        PrerenderActors f = {0};
        Fixture *scene = &f.scene;
        MMActorRuntime *actor = &f.actors[0].owner.runtime;
        PrerenderBody *body = &f.bodies[0];
        int cached = scenario == EXPLICIT_START || scenario == AT_CUT;
        init_prerender_actors(&f, 1);
        if (scenario != ALL_LIVE)
            events(scene);
        if (scenario == IDLE)
            scene->playing = 0;
        else if (scenario == AT_CUT)
        {
            scene->owner.runtime.next_event = 4;
            scene->owner.data.currentFrame = actor->state.frame = 7;
        }
        else if (scenario == ALL_LIVE)
            actor->state.frozen = 0;
        else
        {
            scene->owner.runtime.next_event = 3;
            scene->owner.data.currentFrame = actor->state.frame = 4;
        }
        scene->owner.runtime.publication.phase = MM_MOVIE_FRAME_COMMITTED;
        scene->owner.runtime.publication.frame = scenario == EXPLICIT_START ? 3 : scene->owner.data.currentFrame;
        mm_scene_prerender(scenario == IDLE || scenario == EXPLICIT_START, &scene->services);
        CHECK(scene->snapshots == cached && actor->prerendered == cached && body->state.shape.hidden == cached);
        CHECK(body->attached == !cached);
        CHECK(f.actors[0].binds == (scenario <= MID_SCENE ? 0 : 2));
        CHECK(body->detaches == (scenario >= EXPLICIT_START));
        CHECK(body->attaches == (scenario == ALL_LIVE));
        mm_scene_end_prerender(&scene->services);
        CHECK(scene->ends == 1 && !actor->prerendered && !body->state.shape.hidden && body->attached);
        dispose_prerender_actors(&f);
    }
}

static void prerender_owner_rendered(void *p, const MMRenderFrame *frame)
{
    PrerenderActors *f = p;
    CHECK(f->bodies[0].attached && !f->actors[0].owner.runtime.prerendered);
    CHECK(!f->bodies[1].attached && !f->bodies[2].attached);
    CHECK(f->bodies[1].state.shape.hidden == (f->scene.snapshots ? 1 : 2));
    CHECK(f->bodies[2].state.shape.hidden == 1 && f->actors[2].owner.runtime.life_dirty);
    prerender_rendered(p, frame);
}

static void prerender_owner_restored(void *p)
{
    PrerenderActors *f = p;
    CHECK(!f->bodies[0].attached && f->actors[0].owner.runtime.prerendered);
    prerender_restored(p);
}

static void actor_owner_prerender(void)
{
    PrerenderActors f = {0};
    Fixture *scene = &f.scene;
    MMScenePlaybackServices playback = {0};
    MMActorEvent event = {0};
    MMI32 camera = 2, freeze = 0;
    int i;
    init_prerender_actors(&f, 3);
    f.world.rendered = prerender_owner_rendered;
    f.world.restored = prerender_owner_restored;
    playback.context = scene;
    playback.owner = &scene->owner;
    playback.bind_runtime = bind_runtime;
    append(scene, 7, MM_SCENE_CHANGE_CAMERA, sizeof(camera), &camera);
    for (i = 0; i < 3; ++i)
    {
        RuntimeActor *actor = &f.actors[i];
        PrerenderBody *body = &f.bodies[i];
        actor->owner.runtime.state.frozen = i != 1;
        actor->owner.runtime.prerendered = i != 2;
        actor->owner.runtime.life_dirty = i == 2;
        init_prerender_body(body, actor->owner.runtime.prerendered);
    }
    event.aet = MM_ACTOR_FREEZE;
    event.nfrm = 8;
    CHECK(mm_actor_events_insert(f.actors[0].owner.track.events, 0, sizeof(freeze), &freeze, &event));

    mm_scene_prerender(0, &scene->services);
    CHECK(scene->snapshots == 1 && f.actors[0].owner.runtime.prerendered && f.bodies[0].state.shape.hidden == 1);
    CHECK(!f.actors[1].owner.runtime.prerendered && f.bodies[1].attached);
    CHECK(!f.actors[2].owner.runtime.prerendered && f.bodies[2].attached);

    scene->owner.runtime.next_event = 1;
    scene->owner.data.currentFrame = 7;
    for (i = 0; i < 3; ++i)
        f.actors[i].owner.runtime.state.frame = 7;
    mm_scene_prerender(0, &scene->services);
    CHECK(scene->snapshots == 1 && !f.actors[0].owner.runtime.prerendered && f.bodies[0].attached);

    scene->owner.runtime.next_event = 0;
    scene->owner.data.currentFrame = 1;
    for (i = 0; i < 3; ++i)
        f.actors[i].owner.runtime.state.frame = 1;
    mm_scene_prerender(1, &scene->services);
    CHECK(scene->snapshots == 2 && f.actors[0].owner.runtime.prerendered);
    mm_scene_stop_playing(&playback);
    CHECK(scene->ends == 1 && !scene->notices[MM_SCENE_PRERENDER_ASSERT]);
    for (i = 0; i < 3; ++i)
    {
        CHECK(f.bodies[i].attached && !f.bodies[i].state.shape.hidden && !f.actors[i].owner.runtime.prerendered);
        CHECK(f.actors[i].binds == 7);
    }
    dispose_prerender_actors(&f);
}

int main(void)
{
    seeks();
    prepares_playback_frame();
    scans_and_steps_captions();
    replays_playback_scene();
    actor_owner_playback();
    actor_owner_lifetimes(-4);
    actor_owner_lifetimes(20);
    actor_owner_prerender();
    playback_position();
    ranges();
    prerender_frame_boundaries();
    puts("C89 Scene frame/replay, caption scrolling, partial failures, range and prerender policy passed.");
    return 0;
}
