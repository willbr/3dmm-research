#include "mm/actor_create.h"
#include "mm/playback.h"
#include "mm/scene_runtime.h"
#include "mm/scene_sound.h"
#include "scene_member_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x)                                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(x))                                                                                                      \
        {                                                                                                              \
            fprintf(stderr, "Scene events line %d\n", __LINE__);                                                       \
            exit(1);                                                                                                   \
        }                                                                                                              \
    } while (0)
enum
{
    DUP = 1,
    FREE,
    PLAY,
    FETCH,
    CAMERA,
    CREATE_BODY,
    BIND,
    SEEK,
    PAUSE_TYPE,
    DIAG,
    RELEASE,
    PICK,
    PICK_COUNT,
    PICK_ACTOR,
    PICK_OWNER,
    PICK_ORPHAN
};
typedef struct Object
{
    struct Fixture *scene;
    MMActorOwner actor;
    MMTextBoxState caption;
    MMTextBoxRuntime box;
    int id, bound, seeks;
} Object;
typedef struct Payload
{
    MMI32 camera;
    MMSceneSound sound;
    MMI32 pause[2];
    Object *object;
    MMTag tag;
} Payload;
typedef struct Fixture
{
    MMSceneOwner owner;
    SceneMemberMemory members;
    MMSceneEventServices s;
    MMPlaybackState playback;
    MMSceneTrack *frames, *starts;
    MMBackgroundOwner *background;
    MMBackgroundOwnerHost background_host;
    MMStorageAllocator background_allocator;
    MMActorEventTable empty_events;
    Object objects[4];
    Payload packet;
    int ops[128], used, issues[5], live, dup_fail, fetch_fail, camera_fail;
    int seek_fail, camera, releases, sounds, duplicate_volume;
    void *clicked;
    int hit_part, orphan_count;
} Fixture;
static void log_op(Fixture *f, int op)
{
    CHECK(f->used < 128);
    f->ops[f->used++] = op;
}
static void expect(Fixture *f, const int *ops, size_t count)
{
    CHECK(f->used == (int)count);
    CHECK(!memcmp(f->ops, ops, count * sizeof(*ops)));
    f->used = 0;
}
static void *resize_background(void *p, void *object, MMU32 old_bytes, MMU32 bytes, int priority)
{
    (void)p;
    (void)old_bytes;
    (void)priority;
    return realloc(object, bytes);
}
static void release(void *p, void *object, MMU32 bytes)
{
    Fixture *f = (Fixture *)p;
    (void)bytes;
    CHECK(object == f->background);
    ++f->releases;
    log_op(f, RELEASE);
    free(object);
    f->background = NULL;
}
static MMBackgroundOwner *new_background(Fixture *f)
{
    CHECK(!f->background);
    f->background = mm_background_owner_create(&f->background_host);
    CHECK(f->background);
    return f->background;
}
static void free_sound(void *p, void *packet)
{
    Fixture *f = (Fixture *)p;
    CHECK(f->owner.owned[MM_SCENE_BACKGROUND_SOUND] == packet && f->live > 0);
    --f->live;
    log_op(f, FREE);
    free(packet);
}
static void *duplicate(void *p, void *packet)
{
    Fixture *f = (Fixture *)p;
    MMSceneSound *copy;
    log_op(f, DUP);
    f->duplicate_volume = ((const MMSceneSound *)packet)->vlm;
    if (f->dup_fail)
        return NULL;
    copy = (MMSceneSound *)malloc(sizeof(*copy));
    CHECK(copy);
    *copy = *(const MMSceneSound *)packet;
    ++f->live;
    return copy;
}
static void play(void *p, MMSceneSound *packet, MMU32 start)
{
    Fixture *f = (Fixture *)p;
    CHECK(packet && start == 0);
    ++f->sounds;
    log_op(f, PLAY);
}
static MMBackgroundOwner *fetch(void *p, MMTag *tag)
{
    Fixture *f = (Fixture *)p;
    log_op(f, FETCH);
    CHECK(tag->sid == 3 && tag->cache == f && tag->type == 7 && tag->number == 9);
    tag->number = 17;
    return f->fetch_fail ? NULL : new_background(f);
}
static int camera(void *p, MMBackgroundOwner *background, MMI32 camera)
{
    Fixture *f = (Fixture *)p;
    CHECK(background == f->background);
    f->camera = camera;
    log_op(f, CAMERA);
    return !f->camera_fail;
}
static void bind(void *p, void *object)
{
    Object *o = object;
    o->bound = 1;
    o->actor.runtime.scene = p;
    log_op((Fixture *)p, BIND);
}
static MMActorOwner *attachment_owner(void *p, void *object)
{
    Object *o = object;
    CHECK(o->scene == p);
    return &o->actor;
}
static void *create_actor_body(void *p, void *tmpl)
{
    Fixture *f = p;
    const Object *o = mm_scene_member_at(&f->owner, MM_SCENE_ACTORS, 0);
    CHECK(o && o->actor.runtime.scene == f && !o->actor.runtime.body);
    CHECK(o->actor.runtime.template_object == tmpl);
    log_op(f, CREATE_BODY);
    return tmpl;
}
static void bind_actor_body(void *p, void *body, void *scene)
{
    Fixture *f = p;
    Object *o = body;
    CHECK(scene == f && o->actor.runtime.body == body);
    o->bound = 1;
    log_op(f, BIND);
}
static int seek_result(Object *o)
{
    Fixture *f = o->scene;
    ++o->seeks;
    log_op(f, SEEK);
    return f->seek_fail == o->id ? -2 : 0;
}
static int actor_seek_fault(void *p)
{
    Object *o = p;
    CHECK(o->bound && o->actor.runtime.scene == o->scene->s.context);
    CHECK(o->actor.runtime.state.frame == o->scene->owner.data.currentFrame);
    return seek_result(o);
}
static void bind_actor_playback(void *p, MMActorPlaybackServices *out)
{
    Object *o = p;
    MMActorPlaybackServices playback = {0};
    playback.owner = &o->actor;
    playback.timeline = mm_actor_track_timeline_services();
    playback.effects.context = o;
    playback.effects.fault = actor_seek_fault;
    *out = playback;
}
static int caption_view_count(void *p, MMTextBoxOperation op, MMTextBoxRequest *request)
{
    CHECK(op == MM_TBOX_VIEW_COUNT);
    request->value = 0;
    return seek_result(p);
}
static int with_caption(void *p, MMTextBoxRuntimeApply apply, void *context)
{
    Object *o = p;
    MMTextBoxRuntimeServices runtime = {0};
    runtime.context = o;
    runtime.call = caption_view_count;
    return apply(context, &o->caption, &o->box, &runtime);
}
static void pause_type(void *p, int reason)
{
    Fixture *f = (Fixture *)p;
    CHECK(reason == f->packet.pause[0]);
    CHECK(f->playback.wait == MM_PLAYBACK_WAIT_CLICK && f->playback.pauseTicks == 7);
    log_op(f, PAUSE_TYPE);
}
static void diagnostic(void *p, int issue)
{
    Fixture *f = (Fixture *)p;
    CHECK(issue >= 0 && issue < 5);
    ++f->issues[issue];
    log_op(f, DIAG);
}
static void append(MMSceneTrack *track, MMI32 frame, int kind, MMI32 bytes, const void *payload)
{
    MMSceneTrackEvent event;
    event.frame = frame;
    event.kind = kind;
    CHECK(mm_scene_track_insert(track, track->rows.count, bytes, payload, &event));
}
static void init(Fixture *f)
{
    int i;
    MMSceneEventServices *s;
    memset(f, 0, sizeof(*f));
    mm_playback_state_init(&f->playback);
    f->background_allocator.context = f;
    f->background_allocator.resize = resize_background;
    f->background_allocator.release = release;
    f->background_host.allocator = &f->background_allocator;
    init_scene_members(&f->owner, &f->members);
    f->owner.data.currentFrame = 3;
    f->packet.sound.sty = MM_SCENE_EVENT_MIDI;
    f->packet.tag.sid = 3;
    f->packet.tag.cache = f;
    f->packet.tag.type = 7;
    f->packet.tag.number = 9;
    for (i = 0; i < 4; ++i)
    {
        Object *o = &f->objects[i];
        o->id = i + 1;
        o->scene = f;
        o->actor.track.events = &f->empty_events;
        o->actor.runtime.body = o;
        o->actor.runtime.first = 1;
        o->actor.runtime.state.frame = 2;
    }
    f->frames = &f->owner.tracks[MM_SCENE_FRAMES];
    f->starts = &f->owner.tracks[MM_SCENE_STARTS];
    CHECK(mm_scene_track_init(f->frames, NULL, 0) && mm_scene_track_init(f->starts, NULL, 0));
    s = &f->s;
    s->context = f;
    s->owner = &f->owner;
    s->owners.context = f;
    s->owners.sound.context = f;
    s->owners.sound.free = free_sound;
    s->duplicate_sound = duplicate;
    s->play_sound = play;
    s->fetch_background = fetch;
    s->set_camera = camera;
    s->bind_actor = bind;
    s->bind_actor_playback = bind_actor_playback;
    s->with_caption = with_caption;
    s->pause_type = pause_type;
    s->playback = &f->playback;
    s->diagnostic = diagnostic;
}
static int dispatch(Fixture *f, int kind, unsigned mask)
{
    void *payload = NULL;
    switch (kind)
    {
    case MM_SCENE_SET_BACKGROUND:
        payload = &f->packet.tag;
        break;
    case MM_SCENE_PLAY_SOUND:
        payload = &f->packet.sound;
        break;
    case MM_SCENE_ADD_ACTOR:
    case MM_SCENE_ADD_TEXT:
        payload = &f->packet.object;
        break;
    case MM_SCENE_PAUSE:
        payload = f->packet.pause;
        break;
    case MM_SCENE_CHANGE_CAMERA:
        payload = &f->packet.camera;
        break;
    }
    return mm_scene_play_event(8, kind, payload, mask, &f->s);
}
static void cleanup(Fixture *f)
{
    mm_scene_owner_remove_background(&f->owner);
    mm_scene_owner_drop(&f->owner, MM_SCENE_BACKGROUND_SOUND, &f->s.owners);
    mm_scene_track_dispose(f->starts);
    mm_scene_track_dispose(f->frames);
    CHECK(!f->live && !f->background);
}
static void sounds(void)
{
    Fixture f;
    void *old;
    static const int first[] = {DUP}, failed[] = {DUP};
    static const int replaced[] = {DUP, FREE, PLAY}, played[] = {PLAY};
    init(&f);
    f.owner.runtime.background_frame = 2;
    CHECK(dispatch(&f, MM_SCENE_PLAY_SOUND, 1));
    expect(&f, first, 1);
    CHECK(f.live == 1 && f.owner.runtime.background_frame == 8 && !f.sounds);
    old = f.owner.owned[MM_SCENE_BACKGROUND_SOUND];
    CHECK(old);
    f.dup_fail = 1;
    CHECK(!mm_scene_play_event(9, MM_SCENE_PLAY_SOUND, &f.packet.sound, 0, &f.s));
    expect(&f, failed, 1);
    CHECK(f.owner.owned[MM_SCENE_BACKGROUND_SOUND] == old && f.owner.runtime.background_frame == 8);
    f.dup_fail = 0;
    CHECK(dispatch(&f, MM_SCENE_PLAY_SOUND, 0));
    expect(&f, replaced, 3);
    CHECK(f.live == 1 && f.sounds == 1);
    f.packet.sound.sty = 2;
    CHECK(dispatch(&f, MM_SCENE_PLAY_SOUND, 1));
    CHECK(!f.used);
    CHECK(dispatch(&f, MM_SCENE_PLAY_SOUND, 0));
    expect(&f, played, 1);
    CHECK(f.live == 1);
    cleanup(&f);
}
static void backgrounds(void)
{
    Fixture f;
    static const int no_fetch[] = {FETCH}, no_camera[] = {FETCH, CAMERA, RELEASE};
    static const int loaded[] = {FETCH, CAMERA};
    init(&f);
    f.owner.background_tag.number = 41;
    f.fetch_fail = 1;
    CHECK(!dispatch(&f, MM_SCENE_SET_BACKGROUND, 65535));
    expect(&f, no_fetch, sizeof(no_fetch) / sizeof(*no_fetch));
    CHECK(!f.owner.background && f.owner.background_tag.number == 41 && f.playback.transition == -1);
    f.fetch_fail = 0;
    f.camera_fail = 1;
    CHECK(!dispatch(&f, MM_SCENE_SET_BACKGROUND, 0));
    expect(&f, no_camera, sizeof(no_camera) / sizeof(*no_camera));
    CHECK(f.releases == 1 && !f.owner.background && f.owner.background_tag.number == 41 &&
          f.playback.transition == -1);
    f.camera_fail = 0;
    CHECK(dispatch(&f, MM_SCENE_SET_BACKGROUND, 65535));
    expect(&f, loaded, sizeof(loaded) / sizeof(*loaded));
    CHECK(f.owner.background == f.background &&
          f.owner.background_tag.number == 17 && f.owner.background_tag.cache == &f &&
          f.owner.background_tag.sid == 3 && f.playback.transition == 0 && f.camera == 0);
    cleanup(&f);
    init(&f);
    f.playback.transition = 3;
    CHECK(dispatch(&f, MM_SCENE_SET_BACKGROUND, 0));
    expect(&f, loaded, sizeof(loaded) / sizeof(*loaded));
    CHECK(f.playback.transition == 3);
    cleanup(&f);
}
static void objects(void)
{
    Fixture f;
    int text, list;
    static const int bound[] = {BIND, SEEK}, caption[] = {SEEK};
    for (text = 0; text < 2; ++text)
    {
        list = text ? MM_SCENE_TEXTS : MM_SCENE_ACTORS;
        init(&f);
        f.packet.object = &f.objects[0];
        f.members.fail_at = 1;
        CHECK(!dispatch(&f, text ? MM_SCENE_ADD_TEXT : MM_SCENE_ADD_ACTOR, 65535));
        CHECK(!f.used);
        CHECK(!mm_scene_member_count(&f.owner, list) && !f.objects[0].bound && !f.objects[0].seeks);
        f.members.fail_at = 0;
        if (!text)
        {
            static const int bind_only[] = {BIND};
            f.objects[0].actor.runtime.body = NULL;
            CHECK(!dispatch(&f, MM_SCENE_ADD_ACTOR, 0));
            expect(&f, bind_only, 1);
            CHECK(!mm_scene_member_count(&f.owner, list) && f.objects[0].actor.runtime.scene == f.s.context &&
                  !f.objects[0].seeks);
            f.objects[0].actor.runtime.body = &f.objects[0];
        }
        f.seek_fail = 1;
        CHECK(!dispatch(&f, text ? MM_SCENE_ADD_TEXT : MM_SCENE_ADD_ACTOR, 0));
        expect(&f, text ? caption : bound, text ? 1 : 2);
        CHECK(!mm_scene_member_count(&f.owner, list) && f.objects[0].bound == !text);
        f.seek_fail = 0;
        CHECK(dispatch(&f, text ? MM_SCENE_ADD_TEXT : MM_SCENE_ADD_ACTOR, 65535));
        expect(&f, text ? caption : bound, text ? 1 : 2);
        CHECK(mm_scene_member_count(&f.owner, list) == 1 && mm_scene_member_at(&f.owner, list, 0) == &f.objects[0]);
        CHECK((text ? f.objects[0].caption.current : f.objects[0].actor.runtime.state.frame) == f.owner.data.currentFrame);
        f.packet.object = &f.objects[1];
        CHECK(dispatch(&f, text ? MM_SCENE_ADD_TEXT : MM_SCENE_ADD_ACTOR, 0));
        CHECK(mm_scene_member_count(&f.owner, list) == 2 && mm_scene_member_at(&f.owner, list, 1) == &f.objects[1]);
    }
}
static void native_attachment(void)
{
    Fixture f;
    MMActorSceneServices attachment = {NULL, attachment_owner, create_actor_body, bind_actor_body, NULL};
    static const int attached[] = {CREATE_BODY, BIND, SEEK};
    int success;
    attachment.context = &f;
    for (success = 0; success <= 1; ++success)
    {
        Object *actor = &f.objects[0];
        init(&f);
        f.s.actor_attachment = &attachment;
        f.s.bind_actor = NULL;
        f.packet.object = actor;
        actor->actor.runtime.body = NULL;
        actor->actor.runtime.template_object = success ? actor : NULL;
        CHECK(dispatch(&f, MM_SCENE_ADD_ACTOR, 0) == success);
        expect(&f, attached, success ? 3 : 1);
        CHECK(mm_scene_member_count(&f.owner, MM_SCENE_ACTORS) == success);
        CHECK(actor->actor.runtime.scene == f.s.context && actor->bound == success && actor->seeks == success);
        cleanup(&f);
    }
}
static void pauses_and_cameras(void)
{
    Fixture f;
    static const int pause_notice[] = {PAUSE_TYPE};
    static const int absent[] = {DIAG}, changed[] = {CAMERA};
    init(&f);
    f.packet.pause[0] = MM_PLAYBACK_WAIT_TIME;
    f.packet.pause[1] = (-2147483647 - 1);
    mm_playback_set_wait(&f.playback, MM_PLAYBACK_WAIT_CLICK, 7);
    CHECK(dispatch(&f, MM_SCENE_PAUSE, MM_SCENE_EFFECT_PAUSES));
    expect(&f, pause_notice, 1);
    CHECK(f.playback.wait == MM_PLAYBACK_WAIT_CLICK && f.playback.pauseTicks == 7);
    CHECK(dispatch(&f, MM_SCENE_PAUSE, 0));
    expect(&f, pause_notice, 1);
    CHECK(f.playback.wait == MM_PLAYBACK_WAIT_TIME && f.playback.pauseTicks == f.packet.pause[1]);
    CHECK(dispatch(&f, MM_SCENE_CHANGE_CAMERA, 64));
    expect(&f, absent, 1);
    CHECK(f.issues[MM_SCENE_EVENT_NO_BACKGROUND] == 1);
    f.owner.background = new_background(&f);
    f.packet.camera = 2;
    CHECK(dispatch(&f, MM_SCENE_CHANGE_CAMERA, 0));
    expect(&f, changed, 1);
    CHECK(f.camera == 2);
    f.camera_fail = 1;
    CHECK(!dispatch(&f, MM_SCENE_CHANGE_CAMERA, 0));
    expect(&f, changed, 1);
    CHECK(dispatch(&f, 99, 0));
    CHECK(f.issues[MM_SCENE_EVENT_UNKNOWN] == 1);
    f.used = 0;
    CHECK(mm_scene_unplay_event(99, &f.s) && !f.used);
    cleanup(&f);
}
static void rewind_events(void)
{
    Fixture f;
    int i;
    MMSceneSound sound = {0};
    MMSceneTrackEvent event;
    MMI32 camera_number;
    init(&f);
    CHECK(dispatch(&f, MM_SCENE_PLAY_SOUND, 1));
    f.used = 0;
    f.owner.runtime.next_event = 4;
    for (i = 0; i < 4; ++i)
    {
        sound.sty = i == 2 ? MM_SCENE_EVENT_MIDI : 2;
        sound.vlm = 10 + i;
        append(f.frames, i + 1, MM_SCENE_PLAY_SOUND, sizeof(sound), &sound);
    }
    CHECK(mm_scene_unplay_event(MM_SCENE_PLAY_SOUND, &f.s));
    CHECK(!f.used && f.live == 1 && !f.sounds);
    sound.sty = MM_SCENE_EVENT_MIDI;
    sound.vlm = 11;
    CHECK(mm_scene_track_put(f.frames, 1, sizeof(sound), &sound));
    f.dup_fail = 1;
    f.used = 0;
    CHECK(mm_scene_unplay_event(MM_SCENE_PLAY_SOUND, &f.s));
    CHECK(f.duplicate_volume == 11 && f.live == 1 && f.owner.runtime.background_frame == 8);
    f.owner.data.currentFrame = 1;
    f.used = 0;
    CHECK(mm_scene_unplay_event(MM_SCENE_PLAY_SOUND, &f.s));
    CHECK(!f.live && f.owner.runtime.background_frame == 8);
    for (i = 0; i < 4; ++i)
    {
        event.kind = MM_SCENE_CHANGE_CAMERA;
        event.frame = i == 0 ? 2 : i == 3 ? 1 : i + 1;
        camera_number = i + 1;
        CHECK(mm_scene_track_set(f.frames, i, &event));
        CHECK(mm_scene_track_put(f.frames, i, sizeof(camera_number), &camera_number));
    }
    f.owner.runtime.next_event = 3;
    f.owner.background = new_background(&f);
    f.owner.data.currentFrame = 3;
    f.used = 0;
    CHECK(mm_scene_unplay_event(MM_SCENE_CHANGE_CAMERA, &f.s));
    CHECK(f.camera == 2 && f.used == 1 && f.ops[0] == CAMERA);
    CHECK(mm_scene_play_frame_event(3, 0, &f.s) && f.camera == 4);
    CHECK(!mm_scene_play_frame_event(4, 0, &f.s) && f.camera == 4);
    f.camera_fail = 1;
    f.used = 0;
    CHECK(mm_scene_unplay_event(MM_SCENE_CHANGE_CAMERA, &f.s));
    CHECK(f.issues[MM_SCENE_EVENT_RESTORE_FAILED] == 1);
    f.owner.data.currentFrame = 1;
    f.used = 0;
    CHECK(!mm_scene_unplay_event(MM_SCENE_CHANGE_CAMERA, &f.s));
    CHECK(f.camera == 0 && f.issues[MM_SCENE_EVENT_FIRST_CAMERA_FAILED] == 1);
    f.owner.runtime.disabled = 64;
    f.used = 0;
    CHECK(mm_scene_unplay_event(MM_SCENE_CHANGE_CAMERA, &f.s));
    CHECK(!f.used);
    mm_scene_owner_remove_background(&f.owner);
    f.owner.runtime.next_event = 0;
    f.used = 0;
    CHECK(mm_scene_unplay_event(MM_SCENE_CHANGE_CAMERA, &f.s));
    CHECK(f.used == 2 && f.issues[MM_SCENE_EVENT_NO_BACKGROUND] == 2);
    cleanup(&f);
}
static void add_start_object(Fixture *f, int kind, Object *object)
{
    append(f->starts, 0, kind, sizeof(object), &object);
}
static void starts(void)
{
    Fixture f;
    int i;
    init(&f);
    f.owner.runtime.disabled = 65535;
    append(f.starts, 0, MM_SCENE_SET_BACKGROUND, sizeof(f.packet.tag), &f.packet.tag);
    add_start_object(&f, MM_SCENE_ADD_ACTOR, &f.objects[0]);
    add_start_object(&f, MM_SCENE_ADD_TEXT, &f.objects[1]);
    CHECK(mm_scene_start_events(1, &f.s));
    CHECK(mm_scene_member_at(&f.owner, MM_SCENE_ACTORS, 0) == &f.objects[0] &&
          !mm_scene_member_count(&f.owner, MM_SCENE_TEXTS) && f.playback.transition == -1);
    cleanup(&f);
    init(&f);
    for (i = 0; i < 3; ++i)
        add_start_object(&f, MM_SCENE_ADD_ACTOR, &f.objects[i]);
    f.seek_fail = 2;
    CHECK(!mm_scene_start_events(0, &f.s));
    CHECK(mm_scene_member_count(&f.owner, MM_SCENE_ACTORS) == 1 && f.objects[1].bound &&
          !f.objects[2].bound);
    cleanup(&f);
    init(&f);
    append(f.starts, 0, MM_SCENE_SET_BACKGROUND, sizeof(f.packet.tag), &f.packet.tag);
    add_start_object(&f, MM_SCENE_ADD_ACTOR, &f.objects[0]);
    add_start_object(&f, MM_SCENE_ADD_TEXT, &f.objects[1]);
    CHECK(mm_scene_start_events(0, &f.s));
    CHECK(mm_scene_member_count(&f.owner, MM_SCENE_ACTORS) == 1 &&
          mm_scene_member_count(&f.owner, MM_SCENE_TEXTS) == 1 && f.playback.transition == 0);
    cleanup(&f);
}
static void background_query(void)
{
    Fixture f;
    MMTag out, later;
    init(&f);
    out.sid = 99;
    out.cache = &f.objects[3];
    out.type = 12;
    out.number = 34;
    f.owner.background = new_background(&f);
    CHECK(!mm_scene_background_tag(&out, &f.s));
    CHECK(!f.used && out.sid == 99 && out.cache == &f.objects[3] && out.type == 12 && out.number == 34);
    add_start_object(&f, MM_SCENE_ADD_ACTOR, &f.objects[0]);
    append(f.starts, 0, MM_SCENE_SET_BACKGROUND, sizeof(f.packet.tag), &f.packet.tag);
    later = f.packet.tag;
    later.number = 42;
    append(f.starts, 0, MM_SCENE_SET_BACKGROUND, sizeof(later), &later);
    CHECK(mm_scene_background_tag(&out, &f.s));
    CHECK(out.sid == f.packet.tag.sid && out.cache == f.packet.tag.cache && out.type == f.packet.tag.type &&
          out.number == f.packet.tag.number);
    CHECK(!f.used && !f.releases && !f.live);
    CHECK(mm_scene_track_put(f.starts, 1, 0, NULL));
    CHECK(!mm_scene_background_tag(&out, &f.s));
    CHECK(out.number == f.packet.tag.number && !f.used);
    CHECK(mm_group_delete(&f.starts->rows, 2) == MM_STORAGE_OK);
    CHECK(mm_group_delete(&f.starts->rows, 1) == MM_STORAGE_OK);
    CHECK(!mm_scene_background_tag(&out, &f.s));
    CHECK(out.number == f.packet.tag.number && !f.used);
    cleanup(&f);
}
static void *pick_body(void *p, MMI32 x, MMI32 y)
{
    Fixture *f = (Fixture *)p;
    CHECK(x == -7 && y == 13);
    f->hit_part = 41;
    log_op(f, PICK);
    return f->clicked;
}
static MMI32 pick_count(void *p)
{
    Fixture *f = (Fixture *)p;
    CHECK(f->hit_part == 41);
    log_op(f, PICK_COUNT);
    return mm_scene_member_count(&f->owner, MM_SCENE_ACTORS);
}
static void *pick_actor(void *p, MMI32 i)
{
    Fixture *f = (Fixture *)p;
    CHECK(i >= 0 && i < mm_scene_member_count(&f->owner, MM_SCENE_ACTORS));
    log_op(f, PICK_ACTOR);
    return mm_scene_member_at(&f->owner, MM_SCENE_ACTORS, i);
}
static int pick_owner(void *p, void *actor, void *body)
{
    Fixture *f = (Fixture *)p;
    CHECK(body == f->clicked);
    log_op(f, PICK_OWNER);
    return actor == body;
}
static void pick_orphan(void *p)
{
    Fixture *f = (Fixture *)p;
    ++f->orphan_count;
    log_op(f, PICK_ORPHAN);
}
static void picking(void)
{
    Fixture f;
    MMScenePickServices s;
    int i;
    init(&f);
    s.context = &f;
    s.pick = pick_body;
    s.count = pick_count;
    s.actor = pick_actor;
    s.owns_body = pick_owner;
    s.orphan_body = pick_orphan;
    CHECK(!mm_scene_pick_actor(-7, 13, &s) && f.hit_part == 41 && !f.orphan_count);
    {
        const int e[] = {PICK};
        expect(&f, e, 1);
    }
    for (i = 0; i < 3; ++i)
        CHECK(mm_scene_member_append(&f.owner, MM_SCENE_ACTORS, &f.objects[i]));
    f.clicked = &f.objects[1];
    CHECK(mm_scene_pick_actor(-7, 13, &s) == &f.objects[1]);
    {
        const int e[] = {PICK, PICK_COUNT, PICK_ACTOR, PICK_OWNER, PICK_COUNT, PICK_ACTOR, PICK_OWNER};
        expect(&f, e, 7);
    }
    f.clicked = &f.objects[3];
    CHECK(!mm_scene_pick_actor(-7, 13, &s) && f.orphan_count == 1 && f.hit_part == 41);
    CHECK(f.used == 12 && f.ops[f.used - 1] == PICK_ORPHAN && !f.releases && !f.live);
    f.used = 0;
    mm_scene_member_clear(&f.owner, MM_SCENE_ACTORS);
    CHECK(!mm_scene_pick_actor(-7, 13, &s) && f.orphan_count == 2);
    {
        const int e[] = {PICK, PICK_COUNT, PICK_ORPHAN};
        expect(&f, e, 3);
    }
}
int main(void)
{
    sounds();
    backgrounds();
    objects();
    native_attachment();
    pauses_and_cameras();
    rewind_events();
    starts();
    background_query();
    picking();
    puts("C89 Scene event dispatch, ownership, suppression, start prefixes and rewind failures passed.");
    return 0;
}
