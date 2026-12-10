#include "mm/scene_chop.h"
#include "mm/movie_save.h"
#include "mm/scene_sound.h"
#include "mm/background_resource.h"
#include "mm/chunk_copy.h"
#include "mm/codec.h"
#include "mm/frame_sound.h"
#include "mm/material_resource.h"
#include "mm/movie_sound.h"
#include "mm/private_archive_cache.h"
#include "mm/template_create.h"
#include "../libraries/engine/src/actor_archive_internal.h"
#include "scene_member_fixture.h"
#include "scene_snapshot_fixture.h"
#include "movie_scene_session_fixture.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x)                                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(x))                                                                                                      \
        {                                                                                                              \
            fprintf(stderr, "Scene chop: %d\n", __LINE__);                                                             \
            exit(1);                                                                                                   \
        }                                                                                                              \
    } while (0)
typedef struct Obj
{
    int id, alive;
} Obj;
typedef struct SnapshotScene
{
    struct Host *host;
    int refs;
    MMSceneOwner owner;
} SnapshotScene;
typedef struct Host
{
    MMSceneOwner owner;
    SceneMemberMemory members;
    MMSceneSound background_sound;
    Obj objects[5];
    MMSceneTrack *frames;
    int trace[128], traces, fail, stage, removal_sticks, write_calls, switch_calls, dead;
    int sought;
    SnapshotFile file;
    MMMovieScenes movie;
    MMMovieState data;
    MMMovieSaveState save_state;
    ChunkIndexFixture archive;
    SnapshotScene old, initial, restored, neighbor;
    MMSceneSnapshot *record;
    MMSceneSnapshot edit_undo;
    MMFrameSoundQueue sounds;
    MMFrameSoundRequest pending;
    const MMMovieSceneServices *services;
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
static void close_tag(void *p, MMSceneSoundTag *tag)
{
    CHECK(tag->child < 2);
    event((Host *)p, 80 + (int)tag->child);
}
static void release(void *p, void *obj)
{
    CHECK(obj);
    event((Host *)p, 23);
}
static int trim(void *p, void *o, int back)
{
    Obj *v = (Obj *)o;
    event((Host *)p, 100 + back * 10 + v->id);
    return v->alive;
}
static void remove_object(Host *h, void *p, int text)
{
    int i, list = text ? MM_SCENE_TEXTS : MM_SCENE_ACTORS;
    event(h, 120 + text);
    if (h->removal_sticks)
        return;
    for (i = 0; i < mm_scene_member_count(&h->owner, list); ++i)
        if (mm_scene_member_at(&h->owner, list, i) == p)
        {
            mm_scene_member_remove(&h->owner, list, i);
            return;
        }
    CHECK(0);
}
static void remove_actor(void *p, void *o)
{
    remove_object((Host *)p, o, 0);
}
static int remove_text(void *p, void *o)
{
    Host *h = (Host *)p;
    remove_object(h, o, 1);
    return !h->removal_sticks;
}
typedef struct CaptionFixture
{
    MMTextBoxState state;
    MMTextBoxRuntime box;
    int view, seeks, creates, dirty, diagnostics, fail_create, fail_seek;
} CaptionFixture;

static void init_caption(CaptionFixture *caption, MMI32 first, MMI32 end)
{
    memset(caption, 0, sizeof(*caption));
    caption->state.first = first;
    caption->state.end = end;
    caption->state.current = 5;
    caption->view = mm_text_box_visible(&caption->state);
}

static int caption_call(void *p, MMTextBoxOperation op, MMTextBoxRequest *request)
{
    CaptionFixture *caption = (CaptionFixture *)p;
    switch (op)
    {
    case MM_TBOX_VIEW_COUNT:
        if (++caption->seeks == caption->fail_seek)
            return -2;
        request->value = caption->view;
        break;
    case MM_TBOX_VIEW:
        CHECK(caption->view);
        request->object = caption;
        break;
    case MM_TBOX_RELEASE_VIEW:
        CHECK(request->object == caption);
        caption->view = 0;
        break;
    case MM_TBOX_CREATE_VIEW:
        caption->view = ++caption->creates != caption->fail_create;
        request->object = caption->view ? caption : NULL;
        break;
    case MM_TBOX_PLAYING:
        request->value = 0;
        break;
    case MM_TBOX_EDIT_NOTICE:
        CHECK(request->value == 1);
        ++caption->dirty;
        break;
    case MM_TBOX_DIAGNOSTIC:
        CHECK(request->value == MM_TBOX_CHOP_INVISIBLE);
        ++caption->diagnostics;
        break;
    default:
        CHECK(0);
    }
    return 1;
}

static int with_caption(void *p, MMTextBoxRuntimeApply operation, void *context)
{
    CaptionFixture *caption = (CaptionFixture *)p;
    MMTextBoxRuntimeServices runtime = {0};
    runtime.context = caption;
    runtime.call = caption_call;
    return operation(context, &caption->state, &caption->box, &runtime);
}
static void discard(void *p)
{
    Host *h = (Host *)p;
    CHECK(!h->owner.owned[MM_SCENE_BACKGROUND_SOUND]);
    h->owner.runtime.background_frame = -99;
    event(h, 143);
}
static void bad_lifetime(void *p)
{
    event((Host *)p, 144);
}
static void *new_undo(void *p)
{
    Host *h = (Host *)p;
    event(h, 150);
    return h->fail == 1 ? NULL : &h->edit_undo;
}
static MMSceneSnapshot *undo_snapshot(void *u)
{
    return u;
}
static MMPrivateArchive *open_edit_snapshot(void *p)
{
    Host *h = p;
    event(h, 151);
    return h->fail == 2 ? NULL : snapshot_file_open(&h->file);
}
static void ignore_snapshot_progress(void *p)
{
    (void)p;
}
static int write_edit_snapshot(void *p, void *scene, MMPrivateArchive *archive, MMU32 *number)
{
    CHECK(scene == p);
    *number = 42;
    put_snapshot(archive, *number);
    return 1;
}
static int commit(void *p, void *u)
{
    Host *h = (Host *)p;
    CHECK(u == &h->edit_undo && has_snapshot(h->edit_undo.archive, h->edit_undo.number));
    event(h, 152);
    return h->fail != 3;
}
static void release_undo(void *p, void *u)
{
    Host *h = (Host *)p;
    CHECK(u == &h->edit_undo);
    mm_scene_snapshot_dispose(u);
    event(h, 153);
}
static void clear_undo(void *p)
{
    event((Host *)p, 154);
}
static MMSceneChopServices init(Host *h)
{
    MMSceneChopServices s;
    int i;
    memset(h, 0, sizeof(*h));
    init_scene_members(&h->owner, &h->members);
    mm_scene_owner_set_movie(&h->owner, h, &h->save_state);
    memset(&s, 0, sizeof(s));
    h->owner.data.firstFrame = 1;
    h->owner.data.lastFrame = 10;
    h->owner.data.currentFrame = 5;
    for (i = 0; i < 5; ++i)
        h->objects[i].id = i;
    h->frames = &h->owner.tracks[MM_SCENE_FRAMES];
    CHECK(mm_scene_track_init(h->frames, NULL, 0));
    s.context = h;
    s.events.context = h;
    s.events.owner = &h->owner;
    s.events.owners.context = h;
    s.events.owners.release = release;
    s.events.owners.sound.context = h;
    s.events.owners.sound.free = release;
    s.events.owners.sound.close = close_tag;
    s.events.with_caption = with_caption;
    s.trim_actor = trim;
    s.remove_actor = remove_actor;
    s.remove_text = remove_text;
    s.discard_background_frame = discard;
    s.bad_lifetime = bad_lifetime;
    s.new_undo = new_undo;
    s.undo_snapshot = undo_snapshot;
    s.snapshot.context = h;
    s.snapshot.open = open_edit_snapshot;
    s.snapshot.begin = s.snapshot.end = ignore_snapshot_progress;
    s.snapshot.write = write_edit_snapshot;
    s.commit_undo = commit;
    s.release_undo = release_undo;
    s.clear_undo = clear_undo;
    return s;
}
static void append_frame(Host *h, MMI32 frame, int kind, MMI32 count)
{
    MMSceneTrackEvent row;
    struct
    {
        MMSceneSound header;
        MMSceneSoundTag tags[2];
    } sound = {0};
    MMI32 pause[2] = {0, 0}, bytes = sizeof(frame);
    const void *data = &frame;
    row.frame = frame;
    row.kind = kind;
    if (kind == MM_SCENE_PLAY_SOUND)
    {
        sound.header.ctagc = count;
        sound.tags[1].child = 1;
        data = &sound;
        bytes = mm_scene_sound_size(count);
    }
    else if (kind == MM_SCENE_PAUSE)
    {
        data = pause;
        bytes = sizeof(pause);
    }
    CHECK(mm_scene_track_insert(h->frames, h->frames->rows.count, bytes, data, &row));
}
static void test_caption_runtime(void)
{
    enum { SHOW_CAPTION, FAIL_VIEW_CREATION, FAIL_INITIAL_SEEK, FAIL_SHOW_SEEK, TRIM_CAPTION, TRIM_INVISIBLE_CAPTION };
    Host h;
    MMSceneChopServices s;
    CaptionFixture caption;
    int scenario;

    for (scenario = SHOW_CAPTION; scenario <= TRIM_INVISIBLE_CAPTION; ++scenario)
    {
        s = init(&h);
        init_caption(&caption, 2, 9);
        CHECK(mm_scene_member_append(&h.owner, MM_SCENE_TEXTS, &caption));

        if (scenario == FAIL_VIEW_CREATION)
            caption.fail_create = 1;
        else if (scenario == FAIL_INITIAL_SEEK)
            caption.fail_seek = 1;
        else if (scenario == FAIL_SHOW_SEEK)
            caption.fail_seek = 2;
        else if (scenario == TRIM_INVISIBLE_CAPTION)
        {
            caption.state.current = 1;
            caption.view = 0;
        }

        CHECK(mm_scene_chop(scenario >= TRIM_CAPTION, &s) == (scenario < FAIL_INITIAL_SEEK || scenario >= TRIM_CAPTION));
        if (scenario < FAIL_INITIAL_SEEK)
        {
            CHECK(h.owner.data.lastFrame == 5 && caption.state.current == 5);
            CHECK(caption.state.end == 2147483647L && caption.view && caption.seeks == 3);
            CHECK(caption.dirty == 1 && caption.creates == (scenario == SHOW_CAPTION ? 1 : 2));
        }
        else if (scenario == FAIL_INITIAL_SEEK)
        {
            CHECK(h.owner.data.lastFrame == 10 && caption.state.current == 5);
            CHECK(caption.state.end == 9 && caption.view && caption.seeks == 1 && !caption.dirty);
        }
        else if (scenario == FAIL_SHOW_SEEK)
        {
            CHECK(h.owner.data.lastFrame == 10 && caption.state.current == 2147483646L);
            CHECK(caption.state.end == 2147483647L && !caption.view && caption.seeks == 2);
        }
        else
        {
            CHECK(h.owner.data.firstFrame == 5 && caption.state.first == 5 && caption.state.end == 9);
            CHECK(caption.state.current == (scenario == TRIM_CAPTION ? 5 : 1) && !caption.seeks && !caption.creates);
            CHECK(caption.diagnostics == (scenario == TRIM_INVISIBLE_CAPTION));
        }
        mm_scene_track_dispose(h.frames);
    }
}

static void test_core(void)
{
    Host h;
    MMSceneChopServices s = init(&h);
    int i;
    MMSceneTrackEvent row;
    MMI32 camera;
    CaptionFixture captions[3];
    const int forward[] = {100, 120, 101, 102, 120, 121, 80, 81};
    for (i = 0; i < 3; ++i)
        CHECK(mm_scene_member_append(&h.owner, MM_SCENE_ACTORS, h.objects + i));
    h.objects[1].alive = 1;
    init_caption(&captions[0], 6, 11);
    init_caption(&captions[1], 1, 11);
    init_caption(&captions[2], 1, 5);
    for (i = 0; i < 3; ++i)
        CHECK(mm_scene_member_append(&h.owner, MM_SCENE_TEXTS, captions + i));
    h.owner.runtime.next_event = 1;
    append_frame(&h, 1, MM_SCENE_CHANGE_CAMERA, 0);
    append_frame(&h, 6, MM_SCENE_PLAY_SOUND, 2);
    append_frame(&h, 7, MM_SCENE_PAUSE, 0);
    CHECK(mm_scene_chop(0, &s) && h.save_state.autosaveDirty);
    expect(&h, forward, sizeof(forward) / sizeof(*forward));
    CHECK(mm_scene_member_count(&h.owner, MM_SCENE_ACTORS) == 1 &&
          mm_scene_member_at(&h.owner, MM_SCENE_ACTORS, 0) == h.objects + 1 &&
          mm_scene_member_count(&h.owner, MM_SCENE_TEXTS) == 2 && h.frames->rows.count == 1 &&
          h.owner.data.lastFrame == 5);
    CHECK(captions[1].state.end == 2147483647L && captions[1].state.current == 5 && captions[1].view);
    CHECK(captions[2].state.end == 5 && !captions[2].seeks);
    CHECK(mm_scene_chop_edit(0, &s) && !h.traces);
    mm_scene_track_dispose(h.frames);
    s = init(&h);
    h.removal_sticks = 1;
    CHECK(mm_scene_member_append(&h.owner, MM_SCENE_ACTORS, h.objects));
    CHECK(mm_scene_member_append(&h.owner, MM_SCENE_TEXTS, captions));
    CHECK(mm_scene_chop(0, &s) && mm_scene_member_count(&h.owner, MM_SCENE_ACTORS) == 1 &&
          mm_scene_member_count(&h.owner, MM_SCENE_TEXTS) == 1 && h.owner.data.lastFrame == 5);
    s = init(&h);
    init_caption(&captions[0], 6, 5);
    CHECK(mm_scene_member_append(&h.owner, MM_SCENE_TEXTS, captions));
    CHECK(mm_scene_chop(0, &s));
    {
        const int e[] = {144};
        expect(&h, e, 1);
    }
    s = init(&h);
    init_caption(&captions[0], 1, 5);
    init_caption(&captions[1], 1, 11);
    CHECK(mm_scene_member_append(&h.owner, MM_SCENE_TEXTS, captions));
    CHECK(mm_scene_member_append(&h.owner, MM_SCENE_TEXTS, captions + 1));
    h.owner.runtime.next_event = 5;
    append_frame(&h, 1, MM_SCENE_CHANGE_CAMERA, 0);
    append_frame(&h, 2, MM_SCENE_PLAY_SOUND, 1);
    append_frame(&h, 3, MM_SCENE_CHANGE_CAMERA, 0);
    append_frame(&h, 5, MM_SCENE_PAUSE, 0);
    append_frame(&h, 5, MM_SCENE_PAUSE, 0);
    append_frame(&h, 7, MM_SCENE_PAUSE, 0);
    h.owner.owned[MM_SCENE_BACKGROUND_SOUND] = &h.background_sound;
    h.owner.runtime.background_frame = 2;
    CHECK(mm_scene_chop(1, &s) && h.save_state.autosaveDirty);
    {
        const int e[] = {121, 80, 23, 143};
        expect(&h, e, sizeof(e) / sizeof(*e));
    }
    CHECK(h.owner.data.firstFrame == 5 && h.owner.runtime.next_event == 3 && h.frames->rows.count == 4);
    CHECK(mm_scene_track_get(h.frames, 0, &row) && row.kind == MM_SCENE_CHANGE_CAMERA && row.frame == 5);
    memcpy(&camera, mm_scene_track_payload(h.frames, 0, NULL), sizeof(camera));
    CHECK(camera == 3);
    CHECK(captions[1].state.first == 5 && mm_scene_member_count(&h.owner, MM_SCENE_TEXTS) == 1 &&
          h.owner.runtime.background_frame == -99);
    CHECK(mm_scene_chop_edit(1, &s) && !h.traces);
    mm_scene_track_dispose(h.frames);
    s = init(&h);
    h.owner.owned[MM_SCENE_BACKGROUND_SOUND] = &h.background_sound;
    h.owner.runtime.background_frame = 5;
    CHECK(mm_scene_chop(1, &s) && h.owner.owned[MM_SCENE_BACKGROUND_SOUND] && !h.traces && h.save_state.autosaveDirty);
}
static void test_transaction(void)
{
    Host h;
    MMSceneChopServices s;
    int i;
    for (i = 0; i < 4; ++i)
    {
        s = init(&h);
        h.fail = i;
        CHECK(mm_scene_chop_edit(0, &s) == !i);
        CHECK(!h.edit_undo.archive && !h.file.refs);
        CHECK(h.owner.data.lastFrame == (i ? 10 : 5) && h.save_state.autosaveDirty == !i);
        if (i == 0)
        {
            const int e[] = {150, 151, 152, 153};
            expect(&h, e, 4);
        }
        if (i == 1)
        {
            const int e[] = {150};
            expect(&h, e, 1);
        }
        if (i == 2)
        {
            const int e[] = {150, 151, 153};
            expect(&h, e, 3);
        }
        if (i == 3)
        {
            const int e[] = {150, 151, 152, 153};
            expect(&h, e, 4);
        }
    }
}
/* Snapshot operations are individually numbered; each failure stops at that
 * phase. Clear destroys the record immediately to check failure lifetime rules. */
static int step(Host *h, int n)
{
    CHECK(!h->dead);
    event(h, n);
    return h->fail != n;
}
static MMPrivateArchive *snapshot_open(void *p)
{
    Host *h = p;
    if (!step(h, 1))
        return NULL;
    h->file.fail_resize = h->fail == 2;
    return snapshot_file_open(&h->file);
}
static void begin(void *p)
{
    event((Host *)p, 3);
}
static void end(void *p)
{
    event((Host *)p, 4);
}
static int write(void *p, void *scene, MMPrivateArchive *archive, MMU32 *number)
{
    Host *h = (Host *)p;
    CHECK(scene == &h->old && archive == h->record->archive);
    if (h->movie.open)
        CHECK(!has_snapshot(archive, 17) && h->old.owner.data.currentFrame == 2);
    ++h->write_calls;
    *number = 42;
    if (!step(h, 5))
        return 0;
    put_snapshot(archive, *number);
    return 1;
}
static void movie_graph(void *file, MMMovieSessionGraph *out)
{
    *out = fixture_scene_graph(&((Host *)file)->archive);
}
static void *read_movie_scene(void *p, void *resources, MMU32 number, const MMMovieSession *session)
{
    Host *h = (Host *)p;
    const MMI32 index = fixture_scene_slot(&h->archive, number);
    SnapshotScene *scene;
    CHECK(resources == p && h->data.session == session);
    if (index == 2 && ++h->switch_calls == 1)
    {
        if (!step(h, 8))
            return NULL;
        event(h, 9);
        scene = &h->old;
    }
    else if (index == 2)
    {
        if (h->data.sceneCount == 4 && !step(h, 16))
            return NULL;
        scene = &h->restored;
    }
    else
    {
        CHECK(index == 1 || index == 3);
        scene = index == 1 ? &h->initial : &h->neighbor;
    }
    CHECK(!scene->refs);
    scene->refs = 1;
    return scene;
}
static void retain(void *p)
{
    SnapshotScene *scene = p;
    Host *h = scene->host;
    CHECK(scene->refs > 0);
    if (scene == &h->old)
        event(h, 10);
    ++scene->refs;
}
static void close_scene(void *p)
{
    SnapshotScene *scene = p;
    Host *h = scene->host;
    CHECK(scene->refs > 0);
    if (!--scene->refs && scene == &h->old)
        event(h, 26);
}
static MMSceneOwner *scene_owner(void *context, void *scene)
{
    SnapshotScene *s = scene;
    CHECK(s->host == context);
    return &s->owner;
}
static void release_closed_scene(void *context, void *scene)
{
    CHECK(((SnapshotScene *)scene)->host == context);
    close_scene(scene);
}
static void release_movie_scene(void *p)
{
    SnapshotScene *scene = p;
    Host *h = scene->host;
    CHECK(scene->refs > 0);
    if (scene == &h->old)
        event(h, 22);
    --scene->refs;
}
static int open_archive(void *p)
{
    return step(p, 11);
}
static int temporary(void *p)
{
    Host *h = (Host *)p;
    return h->data.sceneCount == 4 || step(h, 15);
}
static int copy_snapshot(void *p, const MMSceneSnapshot *snapshot, MMU32 *number)
{
    Host *h = (Host *)p;
    CHECK(snapshot == h->record && snapshot->number == 17 && has_snapshot(snapshot->archive, snapshot->number));
    if (!step(h, 6))
        return 0;
    *number = 124;
    fixture_chunk_add(&h->archive, MM_SCENE_CHUNK, *number);
    return 1;
}
static MMChunkEdit edit_archive(void *p) { return fixture_chunk_edit(&((Host *)p)->archive); }
static int succeed(void *p) { (void)p; return 1; }
static void ignore(void *p) { (void)p; }
static int insert_scene_link(void *p, MMU32 parent, const MMChunkChild *child)
{
    (void)p;
    CHECK(parent == FIXTURE_MOVIE_ROOT && child->type == MM_SCENE_CHUNK &&
          child->number == 124 && child->slot == 2);
    return 1;
}
static void erase_scene_link(void *p, MMU32 parent, const MMChunkChild *child)
{
    (void)p;
    CHECK(parent == FIXTURE_MOVIE_ROOT && child->type == MM_SCENE_CHUNK &&
          child->number == 102 && child->slot == 3);
}
static MMMovieSceneServices scene_services(Host *h)
{
    MMMovieSceneServices s = {0};
    h->initial.host = h->old.host = h->restored.host = h->neighbor.host = h;
    h->old.owner.data.firstFrame = 3;
    h->old.owner.data.currentFrame = 8;
    h->initial.refs = 1;
    h->movie.open = &h->initial;
    h->movie.index = 1;
    h->data.sceneCount = 4;
    h->data.movieNumber = FIXTURE_MOVIE_ROOT;
    h->data.resources = h;
    fixture_scene_archive_init(&h->archive, h->data.sceneCount);
    h->archive.before_insert = insert_scene_link;
    h->archive.before_unlink = erase_scene_link;
    s.context = h;
    s.state = &h->movie;
    s.movie = &h->data;
    s.save_state = &h->save_state;
    s.autosave = succeed;
    s.make_resources = open_archive;
    s.use_temporary = temporary;
    s.stop_loops = s.memory_cleanup = ignore;
    s.session.graph = movie_graph;
    s.read = read_movie_scene;
    s.start = succeed;
    s.seek_first = succeed;
    s.retain = retain;
    s.release = release_movie_scene;
    s.owners.context = h;
    s.owners.state = scene_owner;
    s.owners.release = release_closed_scene;
    s.sound_frame = s.scene_change = ignore;
    s.edit = edit_archive;
    s.copy_snapshot = copy_snapshot;
    s.save = s.rollcall_changed = ignore;
    s.remove_actors = s.add_actors = ignore;
    s.sounds_enabled = succeed;
    s.play_sound = ignore;
    return s;
}
static int seek_scene(void *p, MMI32 frame)
{
    SnapshotScene *scene = p;
    Host *h = scene->host;
    CHECK(frame == 9 && scene == &h->restored && h->movie.index == 2);
    h->sought = 1;
    return step(h, 17);
}
static void invalidate(void *p)
{
    Host *h = p;
    if (h->sought)
        CHECK(step(h, 18));
}
static void flush(void *p)
{
    CHECK(step((Host *)p, 19));
}
static void clear_snapshot(void *p)
{
    Host *h = (Host *)p;
    event(h, 20);
    mm_scene_snapshot_dispose(h->record);
    free(h->record);
    h->record = NULL;
    h->dead = 1;
}
static void history_notice(void *p, int mode)
{
    Host *h = p;
    CHECK(h->dead && mode == MM_MOVIE_UNDO_DISABLED);
    event(h, 21);
}
static void bind_history(void *p, MMMovieUndoServices *out)
{
    MMMovieUndoServices s = {0};
    s.context = p;
    s.clear = clear_snapshot;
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
    return apply(record, h->services);
}
static MMSceneSnapshotServices snapshots(Host *h)
{
    MMSceneSnapshotServices s;
    memset(&s, 0, sizeof(s));
    s.context = h;
    s.open = snapshot_open;
    s.begin = begin;
    s.end = end;
    s.write = write;
    return s;
}
static int scoped_thumbnail(void *p)
{
    return step(p, 5);
}
static int with_scene_store(void *scene, MMSceneStoreOperation operation, void *context)
{
    Host *h = ((SnapshotScene *)scene)->host;
    MMSceneStoreServices store = {0};
    CHECK(scene == &h->old);
    store.context = h;
    store.owner = &h->owner;
    store.update_thumbnail = scoped_thumbnail;
    return operation(context, &store);
}
static void test_scoped_snapshot(void)
{
    Host h;
    MMSceneSnapshotServices s;
    MMSceneSnapshot record = {0}, replacement;
    MMSceneOwnerServices owners = {0};
    const int events[] = {1, 3, 5, 4, 5};
    memset(&h, 0, sizeof(h));
    h.old.host = &h;
    s = snapshots(&h);
    s.write = NULL;
    s.with_scene_store = with_scene_store;
    CHECK(mm_scene_owner_init(&h.owner, NULL, 1, NULL));
    CHECK(mm_scene_snapshot_save(&record, &h.old, &s));
    CHECK(has_snapshot(record.archive, record.number));

    replacement = record;
    h.fail = 5;
    CHECK(!mm_scene_snapshot_write(&replacement, &h.old, &s));
    CHECK(replacement.number != record.number && !has_snapshot(record.archive, replacement.number));
    CHECK(has_snapshot(record.archive, record.number));
    expect(&h, events, sizeof(events) / sizeof(events[0]));
    mm_scene_snapshot_dispose(&record);
    mm_scene_owner_dispose(&h.owner, &owners);
    CHECK(!h.file.refs);
}
static void test_snapshot(void)
{
    Host h;
    MMSceneSnapshotServices s;
    MMSceneSnapshot record;
    int i;
    const int failures[] = {0, 6, 8, 11, 5, 15, 16, 17};
    const MMMovieUndoRuntimeServices runtime = {with_scenes, bind_history, sound_queue};
    for (i = 0; i < 4; ++i)
    {
        memset(&h, 0, sizeof(h));
        s = snapshots(&h);
        memset(&record, 0, sizeof(record));
        h.record = &record;
        h.fail = i == 3 ? 5 : i;
        CHECK(mm_scene_snapshot_save(&record, &h.old, &s) == (i == 0));
        if (i == 0)
        {
            const int e[] = {1, 3, 5, 4};
            CHECK(record.archive && has_snapshot(record.archive, record.number));
            expect(&h, e, 4);
        }
        if (i == 1 || i == 2)
        {
            const int e[] = {1};
            CHECK(!record.archive);
            expect(&h, e, 1);
        }
        if (i == 3)
        {
            const int e[] = {1, 3, 5, 4};
            CHECK(record.archive && !has_snapshot(record.archive, record.number));
            expect(&h, e, 4);
        }
        mm_scene_snapshot_dispose(&record);
        CHECK(!record.archive && !h.file.refs);
    }
    for (i = 0; i < (int)(sizeof(failures) / sizeof(failures[0])); ++i)
    {
        MMMovieSceneServices scenes;
        MMMovieUndoContext position;
        int ok;
        memset(&h, 0, sizeof(h));
        scenes = scene_services(&h);
        scenes.invalidate = invalidate;
        scenes.seek_frame = seek_scene;
        scenes.snapshot = snapshots(&h);
        h.services = &scenes;
        position.movie = &h;
        position.scene = 2;
        position.frame = 9;
        h.pending.sound = &h;
        h.sounds.storage.buffers[0].data = (unsigned char *)&h.pending;
        h.sounds.storage.buffers[0].capacity = sizeof(h.pending);
        h.sounds.count = 1;
        h.sounds.release = flush;
        h.fail = failures[i];
        h.record = (MMSceneSnapshot *)malloc(sizeof(*h.record));
        CHECK(h.record);
        h.record->archive = snapshot_open(&h);
        CHECK(h.record->archive);
        h.record->number = 17;
        put_snapshot(h.record->archive, h.record->number);
        h.traces = 0;
        ok = mm_scene_chop_swap(h.record, &position, &runtime);
        CHECK(ok == (h.fail == 0 || h.fail == 16 || h.fail == 17));
        if (!ok)
        {
            CHECK(!h.record && h.dead);
            CHECK(!h.sounds.count && h.traces >= 4 && h.trace[h.traces - 4] == 19 &&
                  h.trace[h.traces - 3] == 20 && h.trace[h.traces - 2] == 21 && h.trace[h.traces - 1] == 4);
        }
        if (h.fail == 0 || h.fail == 17)
        {
            const int e[] = {3, 8, 9, 10, 11, 6, 5, 26, 15, 16, 17, 18, 4};
            expect(&h, e, 13);
            CHECK(h.save_state.autosaveDirty && h.record->number == 42 &&
                  has_snapshot(h.record->archive, h.record->number));
        }
        if (h.fail == 11)
        {
            const int e[] = {3, 8, 9, 10, 11, 22, 19, 20, 21, 4};
            expect(&h, e, 10);
        }
        if (h.fail == 5)
        {
            const int e[] = {3, 8, 9, 10, 11, 6, 5, 15, 26, 19, 20, 21, 4};
            expect(&h, e, 13);
        }
        if (h.fail == 16)
        {
            CHECK(h.record && h.trace[h.traces - 2] == 16 && h.trace[h.traces - 1] == 4);
        }
        if (h.record)
        {
            mm_scene_snapshot_dispose(h.record);
            free(h.record);
        }
        mm_movie_scene_close_open(&scenes);
        mm_movie_session_close(h.data.session);
        CHECK(!h.old.refs && !h.initial.refs && !h.restored.refs && !h.neighbor.refs);
        CHECK(!h.file.refs);
    }
}
static void put_snapshot_actor(const MMMovieArchiveEditor *editor, MMU32 number, const MMActorHeader *header)
{
    unsigned char old_header[sizeof(*header) - sizeof(header->last_frame)];
    unsigned char packed[128] = {'K', 'C', 'D', '2'};
    const size_t prefix = offsetof(MMActorHeader, last_frame);
    MMI32 bytes;
    memcpy(old_header, header, prefix);
    memcpy(old_header + prefix, &header->source_id, sizeof(old_header) - prefix);
    CHECK(mm_codec_encode(MM_CODEC_KCD2, old_header, sizeof(old_header), packed + 8, sizeof(packed) - 8,
                          &bytes, NULL) == MM_DATA_OK);
    packed[7] = sizeof(old_header);
    CHECK(editor->put(editor->context, MM_ACTOR_CHUNK, number, packed, (MMU32)bytes + 8));
    CHECK(mm_chunk_set_flag(&editor->edit, MM_ACTOR_CHUNK, number, MM_CHUNK_PACKED, 1) == MM_CHUNK_OK);
}

static int reject_archive_decode(void *context, void **handle)
{
    (void)context;
    CHECK(*handle);
    return 0;
}

typedef struct SnapshotPayload
{
    MMMovieArchiveEditor editor;
    MMU32 actor;
} SnapshotPayload;

static int read_snapshot_payload(void *out, const MMReadStream *stream)
{
    const SnapshotPayload *read = out;
    MMActorHeader header;
    MMActorEventTable *events = mm_actor_archive_read_event_group(&read->editor, read->actor, NULL);
    CHECK(events && mm_actor_events_count(events) == 2);
    mm_actor_events_release(events);
    CHECK(mm_actor_read_header(stream, &header) && header.last_frame == 2147483647L && header.template_number == 31);
    return 7;
}

static void test_snapshot_copy(void)
{
    static const MMChunkChild links[] = {
        {MM_ACTOR_CHUNK, 23, 0}, {MM_BACKGROUND, 35, 7}, {MM_SOUND_CHUNK, 37, 4},
        {MM_TMPL, 31, 0}, {MM_MATERIAL_CHUNK, 33, 5}
    };
    SnapshotFile source = {0}, destination = {0};
    MMSceneSnapshot snapshot;
    MMPrivateArchive *target = snapshot_file_open(&destination);
    MMResourceServices profile = {0};
    MMMovieArchiveText text = {0};
    MMMovieArchiveFile file;
    MMHandleServices handles;
    MMResourceCache *cache;
    MMMovieArchiveEditor before, after, cached;
    SnapshotPayload read;
    MMChunkAccess chunks;
    MMChunkEntry entry;
    MMActorHeader header = {0};
    MMActorEventTable *events;
    MMActorEvent event = {0};
    MMActorCostume costume = {0};
    MMActorSound sound = {0};
    MMSceneTrack frames, starts;
    MMSceneTrackEvent start = {1, MM_SCENE_SET_BACKGROUND}, frame = {2, MM_SCENE_PLAY_SOUND};
    const MMU32 background[] = {0, 0, MM_BACKGROUND, 35};
    const MMU32 cue[] = {80, 1, 0, 1, 4, 0, 0, MM_SOUND_CHUNK, 37};
    MMMovieSceneSource reader_source = {0};
    MMMovieSceneReader reader;
    MMMovieSceneGroup group;
    MMMovieSceneEvent row;
    MMSceneSoundWire wire;
    MMTag tag;
    MMU32 i, scene, actor, bg, msnd, tmpl, mtrl, number, slot, count;

    snapshot.archive = snapshot_file_open(&source);
    snapshot.number = 17;
    CHECK(snapshot.archive && target);
    before = mm_private_archive_editor(snapshot.archive);
    after = mm_private_archive_editor(target);
    put_snapshot(snapshot.archive, snapshot.number);
    put_snapshot(target, snapshot.number);
    for (i = 0; i < sizeof(links) / sizeof(*links); ++i)
    {
        const MMChunkChild *link = &links[i];
        if (i != 0)
            CHECK(before.put(before.context, link->type, link->number, "a", 1));
        CHECK(after.put(after.context, link->type, link->number, "b", 1));
    }
    header.order = 1;
    header.template_type = MM_TMPL;
    header.template_number = links[3].number;
    actor = links[0].number;
    put_snapshot_actor(&before, actor, &header);
    put_snapshot_actor(&after, actor, &header);
    for (i = 0; i < sizeof(links) / sizeof(*links); ++i)
        CHECK(mm_chunk_adopt(&before.edit, i < 3 ? MM_SCENE_CHUNK : MM_ACTOR_CHUNK,
                             i < 3 ? snapshot.number : actor, &links[i], 1) == MM_CHUNK_OK);
    events = mm_actor_events_create(NULL, 0, 0);
    CHECK(events);
    event.aet = MM_ACTOR_COSTUME;
    costume.tag.type = MM_MATERIAL_CHUNK;
    costume.tag.number = links[4].number;
    CHECK(mm_actor_events_insert(events, 0, sizeof(costume), &costume, &event));
    event.aet = MM_ACTOR_SOUND;
    sound.child = links[2].slot;
    sound.tag.type = MM_SOUND_CHUNK;
    sound.tag.number = links[2].number;
    CHECK(mm_actor_events_insert(events, 1, sizeof(sound), &sound, &event));
    CHECK(mm_actor_archive_write_event_group(&before, events, &number, &actor));
    mm_actor_events_release(events);
    /* Read another extent while the packed actor's decoded stream is live. */
    read.editor = before;
    read.actor = actor;
    CHECK(mm_movie_archive_visit_payload(&read.editor, MM_ACTOR_CHUNK, actor, read_snapshot_payload, &read) == 7);
    CHECK(mm_scene_track_init(&frames, NULL, 0) && mm_scene_track_init(&starts, NULL, 0));
    CHECK(mm_scene_track_insert(&frames, 0, sizeof(cue), cue, &frame));
    CHECK(mm_scene_track_insert(&starts, 0, sizeof(background), background, &start));
    CHECK(mm_scene_archive_write_tracks(&before, snapshot.number, &frames, &starts));
    mm_scene_track_dispose(&frames);
    mm_scene_track_dispose(&starts);

    handles = *mm_private_archive_writer(target).payloads->handles;
    handles.decode = reject_archive_decode;
    profile.handles = &handles;
    cache = mm_private_archive_cache_create(target, 0, &profile, NULL, NULL);
    CHECK(cache);
    text.unit = 1;
    CHECK(mm_movie_archive_cache_init(&file, cache, &text.titles));
    cached = mm_movie_archive_file_editor(&file, text.unit, text.convert);
    CHECK(!mm_actor_archive_read_actor(&cached, actor, &header));
    CHECK(mm_actor_archive_read_actor(&after, actor, &header) && header.last_frame == 2147483647L);
    mm_movie_archive_file_clear(&file);
    scene = 777;
    CHECK(!mm_scene_snapshot_copy_cache(&snapshot, cache, &text, &scene) && scene == 777);
    CHECK(has_snapshot(target, snapshot.number));
    mm_resource_cache_release(cache);

    cache = mm_private_archive_cache_create(target, 0, NULL, NULL, NULL);
    CHECK(cache);
    CHECK(mm_scene_snapshot_copy_cache(&snapshot, cache, &text, &scene) && scene != snapshot.number);
    chunks = mm_chunk_edit_access(&after.edit);
    CHECK(mm_chunk_link_number(&chunks, MM_SCENE_CHUNK, scene, links[0].slot, MM_ACTOR_CHUNK, &actor) == MM_CHUNK_OK &&
          actor != links[0].number);
    CHECK(mm_chunk_link_number(&chunks, MM_SCENE_CHUNK, scene, links[1].slot, MM_BACKGROUND, &bg) == MM_CHUNK_OK &&
          bg != links[1].number);
    CHECK(mm_chunk_link_number(&chunks, MM_SCENE_CHUNK, scene, links[2].slot, MM_SOUND_CHUNK, &msnd) == MM_CHUNK_OK &&
          msnd != links[2].number);
    CHECK(mm_chunk_link_number(&chunks, MM_ACTOR_CHUNK, actor, links[3].slot, MM_TMPL, &tmpl) == MM_CHUNK_OK &&
          tmpl != links[3].number);
    CHECK(mm_chunk_link_number(&chunks, MM_ACTOR_CHUNK, actor, links[4].slot, MM_MATERIAL_CHUNK, &mtrl) == MM_CHUNK_OK &&
          mtrl != links[4].number);
    CHECK(mm_actor_archive_read_actor(&after, actor, &header) && header.template_number == tmpl &&
          header.last_frame == 2147483647L);
    events = mm_actor_archive_read_event_group(&after, actor, NULL);
    CHECK(events && mm_actor_events_count(events) == 2);
    CHECK(mm_actor_events_get_payload(events, 0, &costume) && costume.tag.number == mtrl);
    CHECK(mm_actor_events_get_payload(events, 1, &sound) && sound.tag.number == msnd && sound.child == links[2].slot);
    mm_actor_events_release(events);

    reader_source.graph = mm_movie_owner_graph(mm_private_archive_reader(target));
    reader = mm_movie_scene_reader(&reader_source);
    CHECK(reader.group(reader.context, scene, 1, &group) == MM_MOVIE_OK && group.count == 1);
    reader.event(reader.context, &group, 0, &row);
    mm_movie_scene_event_tag(&row, &tag);
    CHECK(row.kind == MM_SCENE_SET_BACKGROUND && tag.number == bg);
    reader.close(reader.context, &group);
    CHECK(reader.group(reader.context, scene, 0, &group) == MM_MOVIE_OK && group.count == 1);
    reader.event(reader.context, &group, 0, &row);
    CHECK(row.kind == MM_SCENE_PLAY_SOUND && mm_scene_sound_wire(row.data, row.bytes, row.big_endian, &wire));
    mm_scene_sound_wire_tag(&wire, 0, &slot, &tag);
    CHECK(slot == links[2].slot && tag.number == msnd);
    reader.close(reader.context, &group);

    for (count = 0; mm_chunk_at(&chunks, count, &entry) == MM_CHUNK_OK; ++count)
        ;
    CHECK(mm_chunk_unlink(&before.edit, MM_SCENE_CHUNK, snapshot.number, &links[1]) == MM_CHUNK_OK);
    number = scene;
    CHECK(!mm_scene_snapshot_copy_cache(&snapshot, cache, &text, &number) && number == scene);
    chunks = mm_chunk_edit_access(&after.edit);
    for (i = 0; mm_chunk_at(&chunks, i, &entry) == MM_CHUNK_OK; ++i)
        ;
    CHECK(i == count && has_snapshot(target, scene) && has_snapshot(snapshot.archive, snapshot.number));
    mm_scene_snapshot_dispose(&snapshot);
    mm_resource_cache_release(cache);
    mm_private_archive_close(target);
    CHECK(!source.refs && !destination.refs);
}
int main(void)
{
    test_core();
    test_caption_runtime();
    test_transaction();
    test_snapshot();
    test_scoped_snapshot();
    test_snapshot_copy();
    puts("Scene chop policy passed");
    return 0;
}
