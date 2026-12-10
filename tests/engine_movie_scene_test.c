/* Movie scene-container transactions, retry paths and ownership. */
#include "mm/movie_scene.h"
#include "mm/frame_sound.h"
#include "mm/movie_archive_edit.h"
#include "mm/movie_placement_batch.h"
#include "mm/movie_save.h"
#include "mm/movie_scene_journal.h"
#include "mm/movie_undo.h"
#include "mm/material_resource.h"
#include "mm/scene_runtime.h"
#include "movie_scene_session_fixture.h"
#include "scene_snapshot_fixture.h"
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
enum { ACTR = 0x41435452, BKGD = 0x424b4744, MTRL = 0x4d54524c, SCEN = 0x5343454e };
enum
{
    MAKE = 1,
    TEMP,
    AUTO,
    WRITE,
    ADOPT,
    READ,
    START,
    SEEK,
    CREATE,
    UNDO,
    ADD_UNDO,
    ORDER_ALLOC,
    PRESERVE_MATERIALS,
    SNAPSHOT_OPEN,
    SNAPSHOT_WRITE,
    SNAPSHOT_COPY,
    SEEK_POSITION
};
typedef struct Test Test;
typedef struct Scene
{
    Test *test;
    int index, refs, closed;
    MMI32 frame;
} Scene;
struct Test
{
    MMMovieScenes state;
    MMMovieState data;
    ChunkIndexFixture archive;
    MMStorageAllocator archive_allocator;
    MMMovieSceneServices s;
    MMMovieSaveState save_state;
    Scene scenes[32];
    int used, fail, failures, skip;
    int autosaves, reads, starts, seeks, stops, memory, changes, sound, invalidates;
    int position_seeks, scope_calls, scope_error;
    MMI32 invalidated_frame;
    MMSceneOwner runtime_owner;
    int runtime_starts, runtime_seeks, hidden_actors, scene_loaded;
    int runtime_marker_count, runtime_markers[4];
    int change_index[8], change_open[8];
    int saves, deletes, adds, removes;
    int rollcall, errors, enabled, played, flushed, cleared, missing;
    int undo_refs, tag_refs, snapshot_copies, snapshot_writes;
    MMMovieSceneUndoRecord undo;
    SnapshotFile snapshot_file;
};
static int succeeds(Test *t, int operation)
{
    if (t->fail != operation || !t->failures)
        return 1;
    if (t->skip)
    {
        --t->skip;
        return 1;
    }
    --t->failures;
    return 0;
}
static void *resize_archive(void *p, void *old, MMU32 before, MMU32 bytes, int priority)
{
    Test *t = p;
    (void)before;
    (void)priority;
    if (t->fail == PRESERVE_MATERIALS || t->fail == ORDER_ALLOC)
    {
        if (t->removes || t->deletes)
            abort();
        if (!succeeds(t, t->fail))
            return NULL;
    }
    return realloc(old, bytes);
}
static void release_archive(void *p, void *data, MMU32 bytes)
{
    (void)p;
    (void)bytes;
    free(data);
}
static Scene *new_scene(Test *t, int index)
{
    Scene *s = &t->scenes[t->used++];
    s->test = t;
    s->index = index;
    s->refs = 1;
    return s;
}
static int autosave(void *p)
{
    Test *t = p;
    ++t->autosaves;
    return succeeds(t, AUTO);
}
static int make(void *p)
{
    return succeeds(p, MAKE);
}
static int temporary(void *p)
{
    return succeeds(p, TEMP);
}
static void stop(void *p)
{
    ++((Test *)p)->stops;
}
static void memory(void *p)
{
    ++((Test *)p)->memory;
}
static void movie_graph(void *file, MMMovieSessionGraph *out)
{
    *out = fixture_scene_graph(&((Test *)file)->archive);
}
static void *read_scene(void *p, void *resources, MMU32 number, const MMMovieSession *session)
{
    Test *t = p;
    MMI32 i = fixture_scene_slot(&t->archive, number);
    if (p != resources || session != t->data.session || i < 0)
        return NULL;
    ++t->reads;
    return succeeds(t, READ) ? new_scene(t, i) : 0;
}
static void *create(void *p)
{
    return succeeds(p, CREATE) ? new_scene(p, -2) : 0;
}
static int start(void *p)
{
    Scene *s = p;
    ++s->test->starts;
    return succeeds(s->test, START);
}
static int seek(void *p)
{
    Scene *s = p;
    ++s->test->seeks;
    return succeeds(s->test, SEEK);
}
static int seek_position(void *p, MMI32 frame)
{
    Scene *scene = p;
    ++scene->test->position_seeks;
    if (!succeeds(scene->test, SEEK_POSITION))
        return 0;
    scene->frame = frame;
    return 1;
}
static void retain(void *p)
{
    ++((Scene *)p)->refs;
}
static void release(void *p)
{
    if (p)
        --((Scene *)p)->refs;
}
static void close_scene(void *p)
{
    if (p)
    {
        ++((Scene *)p)->closed;
        release(p);
    }
}
static void sound(void *p)
{
    ++((Scene *)p)->test->sound;
}
static void change(void *p)
{
    Test *t = p;
    t->change_index[t->changes] = t->state.index;
    t->change_open[t->changes++] = t->state.open != 0;
}
static void invalidate(void *p)
{
    Test *t = p;
    ++t->invalidates;
    if (t->state.open)
        t->invalidated_frame = ((Scene *)t->state.open)->frame;
}
static MMChunkAccess chunks(void *p)
{
    return fixture_chunk_access(&((Test *)p)->archive);
}
static MMChunkEdit edit_archive(void *p)
{
    Test *t = p;
    MMChunkEdit edit = fixture_chunk_edit(&t->archive);
    edit.walk_allocator = &t->archive_allocator;
    return edit;
}
static int write_scene(void *p, void *s, MMU32 *n)
{
    Test *t = p;
    (void)s;
    if (!succeeds(t, WRITE))
        return 0;
    *n = 123;
    fixture_chunk_add(&t->archive, MM_SCENE_CHUNK, *n);
    return 1;
}
static int insert_link(void *p, MMU32 parent, const MMChunkChild *child)
{
    Test *t = p;
    if (parent != FIXTURE_MOVIE_ROOT || child->type != MM_SCENE_CHUNK || child->number != 123)
        abort();
    return succeeds(t, ADOPT);
}
static void erase_link(void *p, MMU32 parent, const MMChunkChild *child)
{
    Test *t = p;
    if (parent != FIXTURE_MOVIE_ROOT || child->type != MM_SCENE_CHUNK)
        abort();
    ++t->deletes;
}
static void bad_archive_edit(void *p, int issue)
{
    (void)p;
    fprintf(stderr, "unexpected archive issue %d\n", issue);
    abort();
}
static void missing_link(void *p)
{
    ++((Test *)p)->missing;
}
static void save(void *p)
{
    ++((Test *)p)->saves;
}
static void remove_actors(void *p)
{
    ++((Scene *)p)->test->removes;
}
static void add_actors(void *p)
{
    ++((Scene *)p)->test->adds;
}
static void rollcall(void *p)
{
    ++((Test *)p)->rollcall;
}
static void error(void *p)
{
    ++((Test *)p)->errors;
}
static int enabled(void *p)
{
    return ((Test *)p)->enabled;
}
static void play(void *p)
{
    ++((Test *)p)->played;
}
static void flush(void *p)
{
    ++((Test *)p)->flushed;
}
static void *new_undo(void *p, MMMovieSceneUndoRecord **record)
{
    Test *t = p;
    if (!succeeds(t, UNDO))
        return 0;
    t->undo_refs = 1;
    *record = &t->undo;
    return t;
}
static int add_undo(void *p, void *u)
{
    Test *t = p;
    (void)u;
    if (!succeeds(t, ADD_UNDO))
        return 0;
    ++t->undo_refs;
    return 1;
}
static void release_undo(void *p)
{
    Test *t = p;
    if (--t->undo_refs == 0)
        mm_movie_scene_undo_dispose(&t->undo, t->s.undo_tags);
}
static MMPrivateArchive *open_snapshot(void *p)
{
    Test *t = p;
    return succeeds(t, SNAPSHOT_OPEN) ? snapshot_file_open(&t->snapshot_file) : NULL;
}
static void snapshot_long_op(void *p) { (void)p; }
static int write_snapshot(void *p, void *scene, MMPrivateArchive *archive, MMU32 *number)
{
    Test *t = p;
    const Scene *value = scene;
    ++t->snapshot_writes;
    if (!succeeds(t, SNAPSHOT_WRITE))
        return 0;
    *number = (MMU32)value->index + 40U;
    put_snapshot(archive, *number);
    return 1;
}
static int copy_snapshot(void *p, const MMSceneSnapshot *snapshot, MMU32 *number)
{
    Test *t = p;
    ++t->snapshot_copies;
    return succeeds(t, SNAPSHOT_COPY) && has_snapshot(snapshot->archive, snapshot->number) &&
        write_scene(p, NULL, number);
}
static void retain_tag(void *p) { ++((Test *)p)->tag_refs; }
static void release_tag(void *p) { --((Test *)p)->tag_refs; }
static void clear(void *p)
{
    Test *t = p;
    ++t->cleared;
    if (t->undo_refs)
        release_undo(t);
}
static void init(Test *t, int count, int current)
{
    MMMovieSceneServices *s;
    memset(t, 0, sizeof(*t));
    mm_movie_scenes_init(&t->state);
    t->data.sceneCount = count;
    t->data.movieNumber = FIXTURE_MOVIE_ROOT;
    t->data.resources = t;
    fixture_scene_archive_init(&t->archive, count);
    t->archive_allocator.context = t;
    t->archive_allocator.resize = resize_archive;
    t->archive_allocator.release = release_archive;
    t->archive.observer = t;
    t->archive.before_insert = insert_link;
    t->archive.before_unlink = erase_link;
    if (current != -1)
    {
        t->state.open = new_scene(t, current);
        t->state.index = current;
    }
    t->enabled = 1;
    s = &t->s;
    s->context = t;
    s->state = &t->state;
    s->movie = &t->data;
    s->save_state = &t->save_state;
    s->autosave = autosave;
    s->make_resources = make;
    s->use_temporary = temporary;
    s->stop_loops = stop;
    s->memory_cleanup = memory;
    s->session.graph = movie_graph;
    s->read = read_scene;
    s->create = create;
    s->start = start;
    s->seek_first = seek;
    s->close = close_scene;
    s->retain = retain;
    s->release = release;
    s->sound_frame = sound;
    s->scene_change = change;
    s->invalidate = invalidate;
    s->edit = edit_archive;
    s->write = write_scene;
    s->archive_issue = bad_archive_edit;
    s->missing_link = missing_link;
    s->save = save;
    s->remove_actors = remove_actors;
    s->add_actors = add_actors;
    s->rollcall_changed = rollcall;
    s->switch_error = error;
    s->sounds_enabled = enabled;
    s->play_sound = play;
    s->flush_sound = flush;
    s->new_undo = new_undo;
    s->snapshot.context = t;
    s->snapshot.open = open_snapshot;
    s->snapshot.begin = s->snapshot.end = snapshot_long_op;
    s->snapshot.write = write_snapshot;
    s->copy_snapshot = copy_snapshot;
    s->add_undo = add_undo;
    s->release_undo = release_undo;
    s->clear_undo = clear;
}
static int clean(Test *t)
{
    int i;
    if (t->state.open)
        mm_movie_scene_close_open(&t->s);
    if (t->undo_refs)
        clear(t);
    mm_movie_session_close(t->data.session);
    if (t->snapshot_file.refs)
        return 0;
    for (i = 0; i < t->used; ++i)
        if (t->scenes[i].refs != 0)
            return 0;
    return 1;
}
static int with_test_scenes(void *p, MMMovieSceneOperation operation, void *request)
{
    Test *t = p;
    ++t->scope_calls;
    return t->scope_error ? t->scope_error : operation(request, &t->s);
}
static int scene_command(Test *t, MMMovieSceneCommand command, MMI32 index, MMI32 frame)
{
    const int calls = t->scope_calls;
    const int result = mm_movie_scene_command(t, with_test_scenes, command, index, frame);
    if (t->scope_calls != calls + 1)
        abort();
    return result;
}
static int command_rejection(void)
{
    Test t;
    init(&t, 2, 0);
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_SWITCH, -2, 0));
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_SWITCH, 2, 0));
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_NEW, 3, 0));
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_REMOVE, 2, 0));
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_REMOVE_UNDOABLE, -1, 0));
    t.scope_error = -31;
    CHECK(scene_command(&t, MM_MOVIE_SCENE_CMD_SWITCH, 1, 0) == -31);
    CHECK(t.state.index == 0 && t.state.open == &t.scenes[0] && t.data.sceneCount == 2);
    CHECK(!t.autosaves && !t.stops && !t.reads && t.used == 1 && !t.removes && !t.undo_refs);
    CHECK(clean(&t));
    init(&t, 2, 0);
    CHECK(scene_command(&t, MM_MOVIE_SCENE_CMD_CLOSE, 0, 0) && !t.state.open && t.state.index == -1);
    CHECK(t.autosaves == 1 && !t.stops && !t.memory && clean(&t));
    return 0;
}
static int switching(void)
{
    Test t;
    int fault, attempts;
    init(&t, 3, 0);
    CHECK(scene_command(&t, MM_MOVIE_SCENE_CMD_SWITCH, 0, 0) && t.autosaves == 0 && t.stops == 0);
    CHECK(scene_command(&t, MM_MOVIE_SCENE_CMD_SWITCH, -1, 0) && !t.state.open && t.state.index == -1);
    CHECK(t.autosaves == 1 && t.stops == 1 && t.memory == 1 && t.changes == 0 && clean(&t));
    init(&t, 3, 0);
    t.fail = AUTO;
    t.failures = 1;
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_SWITCH, 1, 0) && t.state.index == 0 && t.stops == 0 && t.reads == 0);
    CHECK(t.scenes[0].refs == 1 && clean(&t));
    for (fault = READ; fault <= SEEK; ++fault)
        for (attempts = 1; attempts <= 2; ++attempts)
        {
            init(&t, 3, 0);
            t.fail = fault;
            t.failures = attempts;
            CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_SWITCH, 1, 0));
            CHECK(t.reads == 2 && t.stops == 1 && t.memory == 1 && t.autosaves == 1);
            CHECK(t.state.index == (attempts == 1 ? 0 : -1));
            CHECK((t.state.open != 0) == (attempts == 1));
            CHECK(t.sound == (attempts == 1) && t.invalidates == (attempts == 1));
            CHECK(t.changes == (fault == SEEK ? 2 : 1));
            CHECK(t.change_index[0] == -1);
            CHECK(t.change_open[0] == (fault == SEEK || attempts == 1));
            if (t.changes == 2)
                CHECK(t.change_index[1] == -1 && t.change_open[1]);
            CHECK(clean(&t));
        }
    init(&t, 3, -1);
    t.fail = READ;
    t.failures = 1;
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_SWITCH, 1, 0) && t.reads == 1 && t.changes == 1 && clean(&t));
    init(&t, 3, -1);
    t.fail = SEEK;
    t.failures = 1;
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_SWITCH, 1, 0) && t.reads == 1 && t.seeks == 1 &&
          t.changes == 1 && t.change_open[0] && t.state.index == -1 && !t.state.open && clean(&t));
    return 0;
}
static int seek_rewind_frame(void *p)
{
    Scene *scene = p;
    if (!seek(scene))
        return 0;
    scene->frame = -3;
    return 1;
}
static int rewinding(void)
{
    Test t;
    init(&t, 2, 0);
    t.s.seek_first = seek_rewind_frame;
    ((Scene *)t.state.open)->frame = 45;
    CHECK(scene_command(&t, MM_MOVIE_SCENE_CMD_REWIND, 0, 0) && t.state.index == 0 && t.seeks == 1);
    CHECK(((Scene *)t.state.open)->frame == -3 && !t.reads && !t.invalidates && clean(&t));

    init(&t, 2, 1);
    t.s.seek_first = seek_rewind_frame;
    CHECK(scene_command(&t, MM_MOVIE_SCENE_CMD_REWIND, 0, 0) && t.state.index == 0 && t.seeks == 2);
    CHECK(((Scene *)t.state.open)->frame == -3 && t.reads == 1 && t.invalidates == 1 && clean(&t));

    init(&t, 2, 1);
    t.fail = READ;
    t.failures = 1;
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_REWIND, 0, 0) && t.state.index == 1 && t.seeks == 1 && t.reads == 2);
    CHECK(t.invalidates == 1 && clean(&t));

    init(&t, 2, 1);
    t.fail = SEEK;
    t.failures = t.skip = 1;
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_REWIND, 0, 0) && t.state.index == 0 && t.seeks == 2);
    CHECK(t.invalidates == 1 && clean(&t));

    init(&t, 0, -1);
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_REWIND, 0, 0) && !t.reads && !t.seeks && !t.invalidates && clean(&t));
    return 0;
}
static int setting_position(void)
{
    Test t;
    init(&t, 3, 0);
    t.s.seek_frame = seek_position;
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_POSITION, -1, 4));
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_POSITION, 3, 4));
    CHECK(t.state.index == 0 && t.state.open == &t.scenes[0] && !t.autosaves &&
          !t.position_seeks && !t.invalidates);

    CHECK(scene_command(&t, MM_MOVIE_SCENE_CMD_POSITION, 0, -3));
    CHECK(t.position_seeks == 1 && t.invalidates == 1 && t.invalidated_frame == -3 && !t.reads);
    CHECK(scene_command(&t, MM_MOVIE_SCENE_CMD_POSITION, 2, 17));
    CHECK(t.state.index == 2 && t.state.open != &t.scenes[0] && t.scenes[0].closed);
    CHECK(t.position_seeks == 2 && t.seeks == 1 && t.invalidates == 3 && t.invalidated_frame == 17);

    t.fail = SEEK_POSITION;
    t.failures = 1;
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_POSITION, 1, 4));
    CHECK(t.state.index == 1 && t.position_seeks == 3 && t.invalidates == 4 && t.invalidated_frame == 0);
    CHECK(scene_command(&t, MM_MOVIE_SCENE_CMD_POSITION, 1, 4));
    CHECK(t.position_seeks == 4 && t.invalidates == 5 && t.invalidated_frame == 4);

    t.fail = READ;
    t.failures = 1;
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_POSITION, 0, 10));
    CHECK(t.state.index == 1 && t.position_seeks == 4 && t.invalidates == 6 && t.invalidated_frame == 0);
    CHECK(clean(&t));

    init(&t, 0, -1);
    t.s.seek_frame = seek_position;
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_POSITION, 0, 1) && !t.reads && !t.position_seeks && !t.invalidates);
    CHECK(clean(&t));
    return 0;
}
static void runtime_pause(void *p, int reason)
{
    Test *t = p;
    if (reason != 2 || t->state.open || t->state.index != -1)
        abort();
    ++t->runtime_starts;
}
static void runtime_notice(void *p, int notice, int value)
{
    Test *t = p;
    if (notice == MM_SCENE_INVALIDATE)
    {
        if (!t->state.open || t->state.index != 0)
            abort();
        ++t->runtime_seeks;
    }
    if (notice == MM_SCENE_SOUND_INDICATOR)
    {
        if (!t->state.open || t->state.index != 0 || t->runtime_marker_count >= 4 ||
            (t->runtime_marker_count < 2 && t->invalidates))
            abort();
        t->runtime_markers[t->runtime_marker_count++] = value;
    }
}
static int runtime_idle(void *p)
{
    (void)p;
    return 0;
}
static void bind_runtime(void *p, MMSceneRuntimeServices *runtime)
{
    Test *t = ((Scene *)p)->test;
    memset(runtime, 0, sizeof(*runtime));
    runtime->context = t;
    runtime->movie = t->data.session;
    runtime->events.context = t;
    runtime->events.owner = &t->runtime_owner;
    runtime->events.pause_type = runtime_pause;
    runtime->notice = runtime_notice;
    runtime->recording = runtime_idle;
    runtime->playing = runtime_idle;
}
static int typed_runtime(void)
{
    Test t;
    MMSceneTrack *starts, *frames;
    const MMSceneTrackEvent start_event = {0, MM_SCENE_PAUSE}, sound_event = {-3, MM_SCENE_PLAY_SOUND};
    const MMI32 pause[] = {2, 0};
    const MMSceneSound sound = {0};
    init(&t, 1, -1);
    t.s.bind_runtime = bind_runtime;
    t.s.start = NULL;
    t.s.seek_first = NULL;
    t.s.sound_frame = NULL;
    t.runtime_owner.data.firstFrame = -3;
    t.runtime_owner.data.lastFrame = 12;
    t.runtime_owner.data.currentFrame = -4;
    t.runtime_owner.runtime.disabled = MM_SCENE_EFFECT_SOUNDS;
    starts = &t.runtime_owner.tracks[MM_SCENE_STARTS];
    frames = &t.runtime_owner.tracks[MM_SCENE_FRAMES];
    CHECK(mm_scene_track_init(starts, NULL, 0) && mm_scene_track_init(frames, NULL, 0));
    CHECK(mm_scene_track_insert(starts, 0, sizeof(pause), pause, &start_event));
    CHECK(mm_scene_track_insert(frames, 0, sizeof(sound), &sound, &sound_event));
    CHECK(scene_command(&t, MM_MOVIE_SCENE_CMD_SWITCH, 0, 0) && t.runtime_starts == 1 && t.runtime_seeks == 1 && !t.sound);
    CHECK(t.runtime_marker_count == 2 && t.runtime_markers[0] == 1 && t.runtime_markers[1] == 1);
    CHECK(t.change_index[0] == -1 && t.change_open[0] && t.runtime_owner.data.currentFrame == -3);
    CHECK(scene_command(&t, MM_MOVIE_SCENE_CMD_POSITION, 0, 7) && t.runtime_owner.data.currentFrame == 7);
    CHECK(scene_command(&t, MM_MOVIE_SCENE_CMD_REWIND, 0, 0) && t.runtime_owner.data.currentFrame == -3);
    CHECK(t.runtime_marker_count == 4 && !t.runtime_markers[2] && t.runtime_markers[3] == 1);
    CHECK(t.runtime_starts == 1 && t.runtime_seeks == 3 && t.reads == 1 && t.invalidates == 2 && clean(&t));
    mm_scene_track_dispose(starts);
    mm_scene_track_dispose(frames);
    return 0;
}
static MMSceneOwner *close_owner(void *p, void *scene)
{
    if (((Scene *)scene)->test != p)
        abort();
    return &((Test *)p)->runtime_owner;
}
static void hide_scene_actor(void *p, void *actor, int show)
{
    if (p != actor || show)
        abort();
    ++((Test *)p)->hidden_actors;
}
static void release_closed_scene(void *p, void *scene)
{
    if (((Test *)p)->hidden_actors == 0)
        abort();
    close_scene(scene);
}
static int typed_close_retry(void)
{
    Test t;
    MMSceneOwnerServices owners = {0};
    init(&t, 2, 0);
    t.s.owners.context = &t;
    t.s.owners.state = close_owner;
    t.s.owners.actor_visibility = hide_scene_actor;
    t.s.owners.release = release_closed_scene;
    t.s.close = NULL;
    CHECK(mm_scene_owner_init(&t.runtime_owner, NULL, 1, NULL));
    CHECK(mm_scene_member_append(&t.runtime_owner, MM_SCENE_ACTORS, &t));
    t.fail = SEEK;
    t.failures = 1;
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_SWITCH, 1, 0) && t.used == 3 && t.state.open == &t.scenes[2] && t.state.index == 0);
    CHECK(t.hidden_actors == 2 && t.scenes[0].closed == 1 && t.scenes[1].closed == 1);
    CHECK(!t.scenes[2].closed && t.sound == 1 && t.invalidates == 1);
    CHECK(clean(&t) && t.hidden_actors == 3 && t.scenes[2].closed == 1);
    mm_scene_owner_dispose(&t.runtime_owner, &owners);
    return 0;
}
static void *create_owned_scene(void *p, void *movie)
{
    if (p != movie)
        abort();
    return create(p);
}
static int can_notify_scene(void *p)
{
    (void)p;
    return 1;
}
static void notify_scene_loaded(void *p, void *scene)
{
    Test *t = p;
    if (scene != &t->scenes[0] || t->data.sceneCount || t->state.open)
        abort();
    ++t->scene_loaded;
}
static int typed_scene_creation(void)
{
    Test t;
    init(&t, 0, -1);
    t.s.create = NULL;
    t.s.owners.context = &t;
    t.s.owners.create_scene = create_owned_scene;
    t.s.owners.can_notify = can_notify_scene;
    t.s.owners.loaded = notify_scene_loaded;
    t.fail = CREATE;
    t.failures = 1;
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_NEW, 0, 0) && !t.scene_loaded && !t.used);
    CHECK(scene_command(&t, MM_MOVIE_SCENE_CMD_NEW, 0, 0) && t.scene_loaded == 1 && t.data.sceneCount == 1 && t.state.index == 0);
    CHECK(t.scenes[0].closed == 2 && clean(&t));
    return 0;
}
static int insertion(void)
{
    Test t;
    Scene *input;
    MMChunkEdit edit;
    const MMChunkChild other = {ACTR, 200, 1};
    int fault, muted;
    for (fault = MAKE; fault <= SEEK; ++fault)
    {
        init(&t, 3, 0);
        input = new_scene(&t, -2);
        t.fail = fault;
        t.failures = 1;
        CHECK(!mm_movie_scene_insert(1, input, &t.s));
        CHECK(input->refs == 1 && t.save_state.autosaveDirty == 0 && t.rollcall == 0 && t.adds == 0);
        CHECK(t.data.sceneCount == 3);
        CHECK(t.archive.count == 4 && t.archive.rows[0].entry.child_count == 3);
        CHECK(t.deletes == (fault >= READ));
        CHECK(t.saves == (fault >= READ ? 2 : 0));
        CHECK(fixture_scene_slot(&t.archive, 100) == 0 && fixture_scene_slot(&t.archive, 101) == 1 &&
              fixture_scene_slot(&t.archive, 102) == 2 && fixture_scene_slot(&t.archive, 123) == -1);
        if (fault >= ADOPT)
            CHECK(t.state.index == 0 && !t.missing);
        release(input);
        CHECK(clean(&t));
    }
    for (muted = 0; muted < 2; ++muted)
    {
        init(&t, 3, 0);
        input = new_scene(&t, -2);
        t.enabled = !muted;
        CHECK(mm_movie_scene_insert(1, input, &t.s));
        CHECK(t.data.sceneCount == 4 && t.state.index == 1 && t.saves == 1);
        CHECK(fixture_scene_slot(&t.archive, 100) == 0 && fixture_scene_slot(&t.archive, 123) == 1 &&
              fixture_scene_slot(&t.archive, 101) == 2 && fixture_scene_slot(&t.archive, 102) == 3);
        CHECK(t.save_state.autosaveDirty == 1 && t.rollcall == 1 && t.adds == 1 && t.played == !muted && t.flushed == muted);
        CHECK(input->refs == 1 && input->closed == 1);
        release(input);
        CHECK(clean(&t));
    }
    init(&t, 0, -1);
    t.fail = CREATE;
    t.failures = 1;
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_NEW, 0, 0) && t.used == 0 && clean(&t));
    init(&t, 0, -1);
    CHECK(scene_command(&t, MM_MOVIE_SCENE_CMD_NEW, 0, 0) && t.scenes[0].closed == 2 && clean(&t));
    init(&t, 3, 2);
    t.fail = ORDER_ALLOC;
    t.failures = 1;
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_NEW, 0, 0) && t.data.sceneCount == 3 && t.state.index == 2 &&
          !t.saves && !t.save_state.autosaveDirty);
    CHECK(t.archive.count == 4 && fixture_scene_slot(&t.archive, 100) == 0 &&
          fixture_scene_slot(&t.archive, 101) == 1 && fixture_scene_slot(&t.archive, 102) == 2 && clean(&t));
    init(&t, 3, 2);
    fixture_chunk_add(&t.archive, other.type, other.number);
    edit = edit_archive(&t);
    t.archive.before_insert = NULL;
    CHECK(mm_chunk_adopt(&edit, MM_MOVIE_CHUNK, FIXTURE_MOVIE_ROOT, &other, 1) == MM_CHUNK_OK);
    CHECK(scene_command(&t, MM_MOVIE_SCENE_CMD_NEW, 0, 0) && fixture_scene_slot(&t.archive, other.number) == 1 &&
          fixture_scene_slot(&t.archive, 100) == 1 && fixture_scene_slot(&t.archive, 102) == 3);
    CHECK(scene_command(&t, MM_MOVIE_SCENE_CMD_REMOVE, 0, 0) && fixture_scene_slot(&t.archive, other.number) == 1 &&
          fixture_scene_slot(&t.archive, 100) == 0 && fixture_scene_slot(&t.archive, 102) == 2 && clean(&t));
    return 0;
}
static int removal(void)
{
    Test t;
    MMChunkEdit edit;
    const MMChunkChild missing = {MM_SCENE_CHUNK, 100, 0};
    const MMChunkChild background = {BKGD, 2, 0};
    MMChunkAccess index;
    MMChunkEntry asset;
    MMU32 row;
    int i;
    for (i = 0; i < 3; ++i)
    {
        init(&t, 3, i);
        CHECK(scene_command(&t, MM_MOVIE_SCENE_CMD_REMOVE, i, 0));
        CHECK(t.data.sceneCount == 2 && t.state.index == (i < 2 ? i : 1));
        CHECK(t.removes == 1 && t.deletes == 1 && t.saves == 1 && t.save_state.autosaveDirty == 1);
        CHECK(t.archive.count == 3 && fixture_scene_slot(&t.archive, 100 + i) == -1);
        CHECK(fixture_scene_slot(&t.archive, i == 0 ? 101 : 100) == 0 &&
              fixture_scene_slot(&t.archive, i == 2 ? 101 : 102) == 1);
        CHECK(clean(&t));
    }
    init(&t, 1, 0);
    CHECK(scene_command(&t, MM_MOVIE_SCENE_CMD_REMOVE, 0, 0) && t.data.sceneCount == 0 && !t.state.open &&
          !t.save_state.autosaveDirty && clean(&t));
    init(&t, 3, 0);
    t.fail = TEMP;
    t.failures = 1;
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_REMOVE, 1, 0) && t.state.index == 0 && t.reads == 0 && clean(&t));
    init(&t, 3, 0);
    t.fail = READ;
    t.failures = 1;
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_REMOVE, 1, 0) && t.state.index == 0 && t.reads == 2 && !t.deletes && clean(&t));
    init(&t, 3, 0);
    edit = edit_archive(&t);
    t.archive.before_unlink = NULL;
    CHECK(mm_chunk_unlink(&edit, MM_MOVIE_CHUNK, FIXTURE_MOVIE_ROOT, &missing) == MM_CHUNK_OK);
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_REMOVE, 0, 0) && t.state.index == 0 && t.data.sceneCount == 3 &&
          t.missing == 1 && !t.deletes && !t.removes && clean(&t));
    init(&t, 3, 0);
    fixture_chunk_add(&t.archive, BKGD, background.number);
    edit = edit_archive(&t);
    t.archive.before_insert = NULL;
    CHECK(mm_chunk_adopt(&edit, SCEN, 101, &background, 1) == MM_CHUNK_OK);
    t.fail = PRESERVE_MATERIALS;
    t.failures = 1;
    t.skip = 1;
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_REMOVE, 1, 0) && t.state.index == 0 && t.data.sceneCount == 3 && !t.removes &&
          !t.deletes && !t.saves && !t.save_state.autosaveDirty && !t.failures);
    index = chunks(&t);
    CHECK(mm_chunk_at(&index, 0, &asset) == MM_CHUNK_OK && asset.type == BKGD && !asset.flags &&
          asset.parent_count == 1 && fixture_scene_slot(&t.archive, 101) == 1);
    t.fail = 0;
    CHECK(scene_command(&t, MM_MOVIE_SCENE_CMD_REMOVE, 1, 0) && t.data.sceneCount == 2 && t.state.index == 1);
    index = chunks(&t);
    CHECK(mm_chunk_find(&index, SCEN, 101, &row) == MM_CHUNK_NOT_FOUND &&
          mm_chunk_at(&index, 0, &asset) == MM_CHUNK_OK && asset.type == BKGD &&
          (asset.flags & MM_CHUNK_LONER) && !asset.parent_count && clean(&t));
    init(&t, 3, 0);
    t.fail = READ;
    t.failures = 1;
    CHECK(scene_command(&t, MM_MOVIE_SCENE_CMD_REMOVE, 0, 0) && t.data.sceneCount == 2 && !t.state.open &&
          t.errors == 1 && t.save_state.autosaveDirty && clean(&t));
    for (i = 0; i < 2; ++i)
    {
        Scene *captured;
        init(&t, 3, i);
        captured = i ? &t.scenes[1] : t.state.open;
        CHECK(scene_command(&t, MM_MOVIE_SCENE_CMD_REMOVE_UNDOABLE, 0, 0));
        CHECK(t.data.sceneCount == 2 && t.undo.operation == MM_MOVIE_REMOVE_SCENE && t.undo.index == 0 &&
              !captured->refs && t.undo_refs == 1 && t.snapshot_file.refs == 1 && t.snapshot_writes == 1 &&
              has_snapshot(t.undo.saved.snapshot.archive, 40));
        CHECK(t.starts == 1 + i && clean(&t));
    }
    init(&t, 3, 0);
    t.fail = UNDO;
    t.failures = 1;
    CHECK(scene_command(&t, MM_MOVIE_SCENE_CMD_REMOVE_UNDOABLE, 0, 0) && t.data.sceneCount == 3 && !t.removes && clean(&t));
    init(&t, 3, 0);
    t.fail = ADD_UNDO;
    t.failures = 1;
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_REMOVE_UNDOABLE, 0, 0) && t.data.sceneCount == 3 && !t.undo_refs && clean(&t));
    init(&t, 3, 0);
    t.fail = TEMP;
    t.failures = 1;
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_REMOVE_UNDOABLE, 0, 0) && t.data.sceneCount == 3 && t.cleared == 1 && clean(&t));
    init(&t, 3, 1);
    t.fail = START;
    t.failures = 1;
    CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_REMOVE_UNDOABLE, 0, 0) && !t.undo_refs && clean(&t));
    for (i = SNAPSHOT_OPEN; i <= SNAPSHOT_WRITE; ++i)
    {
        init(&t, 3, 0);
        t.fail = i;
        t.failures = 1;
        CHECK(!scene_command(&t, MM_MOVIE_SCENE_CMD_REMOVE_UNDOABLE, 0, 0) && t.state.index == 0 && t.data.sceneCount == 3 &&
              !t.removes && !t.undo_refs && !t.snapshot_file.refs && clean(&t));
    }
    return 0;
}

typedef struct Undo
{
    Test movie;
    MMSceneOwner owner;
    MMFrameSoundQueue sounds;
    MMFrameSoundRequest pending;
    int background, notify, removed, unknown, fail_background, history_notices;
} Undo;
static const MMBackgroundOwnerHost background_host = {0};
static MMBackgroundOwner *fetch_background(void *p, MMTag *tag)
{
    Undo *u = p;
    (void)tag;
    ++u->background;
    if (u->fail_background)
    {
        u->movie.fail = ORDER_ALLOC;
        u->movie.failures = 1;
        return NULL;
    }
    return mm_background_owner_create(&background_host);
}
static int set_camera(void *p, MMBackgroundOwner *background, MMI32 camera)
{
    (void)p;
    return background && camera == 0;
}
static void ignore_background(void *p, void *background)
{
    (void)p;
    (void)background;
}
static void ignore_change(void *p) { (void)p; }
static int cannot_notify(void *p) { (void)p; return 0; }
static void bind_scene_edit(void *p, MMSceneEditServices *out)
{
    Undo *u = (Undo *)((Scene *)p)->test;
    MMSceneEditServices s = {0};
    s.context = s.sound.context = s.sound.events.context = s.sound.events.owners.context = u;
    s.sound.events.owner = &u->owner;
    s.sound.events.owners.release = ignore_background;
    s.sound.events.fetch_background = fetch_background;
    s.sound.events.set_camera = set_camera;
    s.scene_change = ignore_change;
    s.can_notify = cannot_notify;
    *out = s;
}
static void notify(void *p, int removed)
{
    Undo *u = p;
    u->notify = u->movie.flushed ? -1 : u->notify + 1;
    u->removed = removed;
}
static void uclear(void *p)
{
    Test *t = p;
    t->cleared = t->flushed == 1 ? 1 : -1;
}
static void unknown(void *p)
{
    ++((Undo *)p)->unknown;
}
static int with_undo_scenes(void *p, MMMovieSceneOperation apply, void *record)
{
    Undo *u = p;
    return apply(record, &u->movie.s);
}
static MMFrameSoundQueue *undo_queue(void *p)
{
    return &((Undo *)p)->sounds;
}
static void history_notice(void *p, int mode)
{
    Undo *u = p;
    u->history_notices += mode == MM_MOVIE_UNDO_DISABLED && u->movie.cleared == 1 ? 1 : -1;
}
static void bind_history(void *p, MMMovieUndoServices *out)
{
    MMMovieUndoServices s = {0};
    s.context = p;
    s.clear = uclear;
    s.notify = history_notice;
    *out = s;
}
static int undoing(void)
{
    const int kinds[] = {MM_MOVIE_INSERT_SCENE, MM_MOVIE_REMOVE_SCENE, MM_MOVIE_SCENE_UNDO_EMPTY};
    const MMMovieUndoRuntimeServices runtime = {with_undo_scenes, bind_history, undo_queue};
    const MMMovieUndoContext base = {NULL, 0, 9};
    Undo u;
    MMTag tag = {2, NULL, 4, 5};
    int k, redo, fault;
    for (k = 0; k < 3; ++k)
        for (redo = 0; redo <= 1; ++redo)
            for (fault = 0; fault <= SNAPSHOT_COPY; ++fault)
            {
                Scene *snapshot;
                MMSceneEditServices edit;
                MMMovieSceneUndoRecord record = {0};
                MMMovieUndoContext position = base;
                const int kind = kinds[k];
                int result, removed = (kind == MM_MOVIE_REMOVE_SCENE) == redo;
                memset(&u, 0, sizeof(u));
                init(&u.movie, 3, 2);
                CHECK(mm_scene_owner_init(&u.owner, NULL, 1, NULL));
                position.movie = &u;
                u.movie.s.bind_edit = bind_scene_edit;
                u.movie.s.notify_scene_undo = notify;
                u.movie.s.invalid_undo = unknown;
                u.pending.sound = &u.movie;
                u.sounds.storage.buffers[0].data = (unsigned char *)&u.pending;
                u.sounds.storage.buffers[0].capacity = sizeof(u.pending);
                u.sounds.count = 1;
                u.sounds.release = u.movie.s.flush_sound;
                u.movie.fail = (removed && fault == TEMP) ||
                                   (!removed && !redo && (fault == AUTO || fault == WRITE || fault == SNAPSHOT_COPY)) ||
                                   (!removed && redo && fault == CREATE)
                               ? fault : 0;
                u.movie.failures = 1;
                u.fail_background = fault == START;
                snapshot = new_scene(&u.movie, 2);
                bind_scene_edit(snapshot, &edit);
                record.operation = kind;
                record.index = 2;
                if (kind == MM_MOVIE_REMOVE_SCENE)
                    CHECK(mm_scene_snapshot_save(&record.saved.snapshot, snapshot, &u.movie.s.snapshot));
                else if (kind == MM_MOVIE_INSERT_SCENE)
                    record.saved.background = tag;
                result = mm_movie_scene_undo(&record, redo, &position, &runtime);
                if (kind == MM_MOVIE_SCENE_UNDO_EMPTY)
                    CHECK(!result && u.unknown == 1 && u.movie.data.sceneCount == 3);
                else if (removed)
                    CHECK(result == (fault != TEMP) && u.movie.deletes == result &&
                          u.movie.data.sceneCount == 3 - result);
                else if (!redo)
                {
                    const MMChunkAccess archive = chunks(&u.movie);
                    MMU32 position;
                    CHECK(result == (fault != AUTO && fault != WRITE && fault != SNAPSHOT_COPY) &&
                          u.movie.adds == result && u.movie.data.sceneCount == 3 + result && u.movie.snapshot_copies == 1);
                    CHECK(mm_chunk_find(&archive, MM_SCENE_CHUNK, 123, &position) ==
                          (result ? MM_CHUNK_OK : MM_CHUNK_NOT_FOUND));
                    if (fault == AUTO)
                        CHECK(u.movie.state.open && u.movie.state.index == 2);
                }
                else
                {
                    CHECK(result == (fault != CREATE && fault != START));
                    CHECK(u.background == (fault != CREATE) && u.movie.deletes == (fault == START));
                    CHECK(u.movie.data.sceneCount == 3 + result);
                    CHECK(u.movie.saves == result && u.movie.adds == result);
                    CHECK(fixture_scene_slot(&u.movie.archive, 102) == (result ? 3 : 2) &&
                          fixture_scene_slot(&u.movie.archive, 123) == (result ? 2 : -1));
                    CHECK(u.owner.tracks[MM_SCENE_STARTS].rows.count == (unsigned)result);
                    if (result)
                        CHECK(u.owner.background_tag.number == tag.number);
                }
                CHECK(!u.sounds.count && u.movie.flushed == 1 && u.movie.cleared == !result &&
                      u.notify == result && u.history_notices == !result);
                CHECK(u.movie.save_state.autosaveDirty == result && !u.movie.save_state.documentDirty);
                if (result)
                    CHECK(u.removed == removed);
                mm_scene_owner_dispose(&u.owner, &edit.sound.events.owners);
                mm_movie_scene_undo_dispose(&record, NULL);
                release(snapshot);
                CHECK(clean(&u.movie));
            }
    return 0;
}
static int undo_insertion_ownership(void)
{
    Test t;
    MMTagServices tags = {0};
    MMTag tag = {0};
    const int failures[] = {0, UNDO, ADD_UNDO};
    int i;
    tags.retain = retain_tag;
    tags.release = release_tag;
    tag.cache = &t;
    tag.type = BKGD;
    tag.number = 17;
    for (i = 0; i < 3; ++i)
    {
        init(&t, 3, 2);
        t.s.undo_tags = &tags;
        t.fail = failures[i];
        t.failures = 1;
        CHECK(mm_movie_scene_record_insertion(2, &tag, &t.s) == (i == 0));
        CHECK(t.tag_refs == (i == 0) && t.undo_refs == (i == 0));
        if (!i)
            CHECK(t.undo.operation == MM_MOVIE_INSERT_SCENE && t.undo.index == 2 &&
                  t.undo.saved.background.cache == &t && t.undo.saved.background.number == 17);
        CHECK(clean(&t) && !t.tag_refs && t.undo.operation == MM_MOVIE_SCENE_UNDO_EMPTY);
    }
    return 0;
}
typedef struct Cursor
{
    MMPolledMovie playback;
    MMI32 selected, frame;
    int keep_audio, keep_framing, count, fail, failure;
    char trace[24];
} Cursor;

static int cursor_effect(void *p, MMMovieSceneCursorEffect effect, MMMovieSceneCursorRequest *request)
{
    static const char steps[] = "CSLFIVOWXH";
    Cursor *c = (Cursor *)p;
    if (c->count >= (int)sizeof(c->trace) - 1)
        return -99;
    c->trace[c->count++] = steps[effect];
    c->trace[c->count] = 0;
    if ((int)effect == c->fail)
        return c->failure;
    switch (effect)
    {
    case MM_MOVIE_SCENE_LOAD:
        c->keep_framing = request->keep_framing;
        c->keep_audio = request->keep_audio;
        break;
    case MM_MOVIE_SCENE_SET_FRAME:
        c->frame = request->frame;
        break;
    default:
        break;
    }
    return 1;
}

static void cursor_clear_trace(Cursor *c)
{
    c->count = 0;
    c->trace[0] = 0;
}

static int cursor_operations(void)
{
    Cursor c;
    MMMovieSceneCursorServices services = {NULL, NULL, NULL, cursor_effect};
    const unsigned keep = MM_MOVIE_SCENE_KEEP_AUDIO | MM_MOVIE_SCENE_KEEP_FRAMING;
    memset(&c, 0, sizeof(c));
    services.context = &c;
    services.selected = &c.selected;
    services.playback = &c.playback;
    c.selected = -1;
    c.fail = -1;
    CHECK(!mm_movie_scene_cursor_select(2, 2, 0, &services) && !c.count && c.selected == -1);
    CHECK(mm_movie_scene_cursor_select(0, 2, MM_MOVIE_SCENE_INITIAL | keep, &services) == 1);
    CHECK(!strcmp(c.trace, "LVOW") && c.selected == 0 && c.keep_framing && !c.keep_audio);
    CHECK(c.playback.restore_audio && !c.playback.finished);
    cursor_clear_trace(&c);
    CHECK(mm_movie_scene_cursor_select(1, 2, keep, &services) == 1);
    CHECK(!strcmp(c.trace, "CLVOW") && c.selected == 1 && c.keep_framing && c.keep_audio);
    CHECK(!c.playback.restore_audio);
    cursor_clear_trace(&c);
    CHECK(mm_movie_scene_cursor_select(0, 2, 0, &services) == 1);
    CHECK(!strcmp(c.trace, "CSLIVOW") && c.selected == 0 && !c.keep_framing && !c.keep_audio);
    cursor_clear_trace(&c);
    c.fail = MM_MOVIE_SCENE_READ_SOUNDS;
    c.playback.finished = 1;
    CHECK(!mm_movie_scene_cursor_select(1, 2, keep, &services));
    CHECK(!strcmp(c.trace, "CLVOWS") && c.selected == -1 && c.playback.finished);
    cursor_clear_trace(&c);
    c.fail = MM_MOVIE_SCENE_LOAD;
    c.failure = -7;
    CHECK(mm_movie_scene_cursor_select(0, 2, keep, &services) == -7 && !strcmp(c.trace, "CL"));
    cursor_clear_trace(&c);
    CHECK(!mm_movie_scene_cursor_seek(4, &services) && !strcmp(c.trace, "X"));
    c.selected = 0;
    c.fail = MM_MOVIE_SCENE_SET_FRAME;
    c.failure = 0;
    cursor_clear_trace(&c);
    CHECK(!mm_movie_scene_cursor_seek(4, &services) && !strcmp(c.trace, "XF") && c.playback.finished);
    c.fail = -1;
    cursor_clear_trace(&c);
    CHECK(mm_movie_scene_cursor_seek(-2, &services) == 1 && !strcmp(c.trace, "XFHO"));
    CHECK(c.frame == -2 && c.selected == 0 && c.playback.restore_audio && !c.playback.finished);
    return 0;
}

typedef struct RangeTest
{
    MMI32 selected, camera;
    MMPolledMovie playback;
    MMMovieRangeEdit live, published;
    MMSceneState stored;
    int fail, fail_restore, steps;
    char trace[20];
} RangeTest;

static void range_step(RangeTest *r, char step)
{
    r->trace[r->steps++] = step;
    r->trace[r->steps] = 0;
}

static void range_position(void *p, MMMovieRangeEdit *edit)
{
    *edit = ((RangeTest *)p)->live;
}

static int range_effect(void *p, MMMovieRangeEffect effect, const MMMovieRangeEdit *edit, int restoring)
{
    static const char forward[] = "CPBFRX", restore[] = "cpbfrx";
    RangeTest *r = p;
    range_step(r, (restoring ? restore : forward)[effect]);
    if ((!restoring && (int)effect == r->fail) ||
        (restoring && (int)effect == r->fail_restore))
        return 0;
    if (effect == MM_MOVIE_RANGE_SET_BOUNDS)
    {
        r->live.first = edit->first;
        r->live.last = edit->last;
    }
    if (effect == MM_MOVIE_RANGE_SET_FRAME)
        r->live.frame = edit->frame;
    return 1;
}

static void range_publish(void *p)
{
    RangeTest *r = p;
    range_step(r, '!');
    r->published = r->live;
}
static void camera_at(void *p, void *group, MMI32 index, MMI32 *frame, int *kind)
{
    (void)group;
    (void)index;
    *frame = ((RangeTest *)p)->camera;
    *kind = MM_SCENE_CHANGE_CAMERA;
}
static void move_opening_camera(void *p, void *group, MMI32 index, MMI32 frame)
{
    (void)group;
    (void)index;
    range_step(p, 'M');
    ((RangeTest *)p)->camera = frame;
}
static int range_open_events(void *p, MMMovieEventView *view)
{
    range_step(p, 'O');
    view->context = p;
    view->group = NULL;
    view->count = 1;
    view->read = camera_at;
    return 1;
}
static int range_replace_events(void *p) { range_step(p, 'E'); return !((RangeTest *)p)->fail; }
static int range_drop_thumbnail(void *p) { range_step(p, 'T'); return 1; }
static int range_write_scene(void *p) { range_step(p, 'W'); return 1; }

static int extending(void)
{
    RangeTest r;
    MMMovieRangeServices edit = {NULL, NULL, NULL, range_position, range_effect, range_publish};
    MMSceneRangeStoreServices store = {NULL, range_open_events, move_opening_camera, range_replace_events,
                                      range_drop_thumbnail, range_write_scene};
    memset(&r, 0, sizeof(r));
    edit.context = store.context = &r;
    edit.selected = &r.selected;
    edit.playback = &r.playback;
    r.live.first = r.live.last = r.live.frame = 1;
    r.playback.finished = 1;
    r.fail_restore = -1;
    r.fail = MM_MOVIE_RANGE_PREPARE;
    CHECK(!mm_movie_scene_extend(-1, &edit) && !strcmp(r.trace, "CP"));
    CHECK(r.live.first == 1 && r.playback.finished);
    r.steps = 0;
    r.fail = MM_MOVIE_RANGE_PREPARE_FRAME;
    CHECK(!mm_movie_scene_extend(-1, &edit) && !strcmp(r.trace, "CPBFRbf"));
    CHECK(r.live.first == 1 && r.live.frame == 1 && r.playback.finished && r.selected == 0);
    r.steps = 0;
    r.fail = -1;
    CHECK(mm_movie_scene_extend(-1, &edit) == 1 && !strcmp(r.trace, "CPBFR!"));
    CHECK(r.published.first == 0 && r.published.frame == 0 && r.published.last == 1);
    CHECK(!r.playback.finished && r.playback.restore_audio);
    r.steps = 0;
    CHECK(mm_movie_scene_extend(1, &edit) == MM_MOVIE_RANGE_BOUNDARY && !strcmp(r.trace, "C"));
    r.steps = 0;
    r.fail = MM_MOVIE_RANGE_SET_FRAME;
    r.fail_restore = MM_MOVIE_RANGE_SET_BOUNDS;
    CHECK(!mm_movie_scene_extend(-1, &edit) && !strcmp(r.trace, "CPBFbx") && r.selected == -1);
    CHECK(r.published.first == 0);
    r.steps = 0;
    r.selected = 0;
    r.live = r.published;
    r.fail = MM_MOVIE_RANGE_PREPARE_FRAME;
    r.fail_restore = MM_MOVIE_RANGE_SET_FRAME;
    CHECK(!mm_movie_scene_extend(-1, &edit) && !strcmp(r.trace, "CPBFRbfx") && r.selected == -1);
    CHECK(r.live.first == r.published.first && r.live.frame == -1);
    r.steps = 0;
    r.stored.firstFrame = r.stored.lastFrame = r.camera = 1;
    CHECK(mm_scene_range_store(&r.stored, -2147483647L - 1L, 2, &store) == MM_SCENE_RANGE_INVALID);
    CHECK(!r.steps);
    r.fail = 0;
    CHECK(mm_scene_range_store(&r.stored, 1, 2, &store) == 1 && !strcmp(r.trace, "W"));
    CHECK(r.stored.lastFrame == 2 && r.camera == 1);
    r.steps = 0;
    CHECK(mm_scene_range_store(&r.stored, -2, 3, &store) == 1 && !strcmp(r.trace, "OMETW"));
    CHECK(r.stored.firstFrame == -2 && r.stored.lastFrame == 3 && r.camera == -2);
    r.steps = 0;
    r.fail = 1;
    CHECK(!mm_scene_range_store(&r.stored, -3, 4, &store) && !strcmp(r.trace, "OME"));
    CHECK(r.stored.lastFrame == 3);
    return 0;
}

static int journal(void)
{
    const MMI32 opening = (-2147483647 - 1);
    MMMovieSceneDefinitions scenes, old_scenes;
    MMMovieCameraJournal cameras, old_cameras;
    MMPreviewLiveScene scene = {8, 20, 2};
    MMMovieCameraEdit cut = {8, 3, 1};
    const MMPreviewLiveScene *definitions;
    const MMMovieCameraEdit *edits;
    MMPreviewLiveCameraEdits view;
    MMPreviewLiveCamera cue;
    MMU32 count;

    CHECK(mm_movie_scene_definitions_init(&scenes, NULL) && mm_movie_scene_definitions_init(&old_scenes, NULL));
    CHECK(mm_movie_scene_definitions_append(&scenes, &scene));
    scene.number = 2;
    CHECK(mm_movie_scene_definitions_append(&scenes, &scene));
    CHECK(mm_movie_scene_definitions_copy(&old_scenes, &scenes));
    scene.number = 8;
    scene.source = 6;
    scene.background = 80;
    mm_movie_scene_definitions_retarget(&scenes, &scene);
    definitions = mm_movie_scene_definitions_data(&scenes);
    CHECK(definitions[0].number == 8 && definitions[0].background == 80 && definitions[1].number == 2);
    CHECK(mm_movie_scene_definitions_uses_source(&scenes, 6) && !mm_movie_scene_definitions_uses_source(&old_scenes, 6));
    mm_movie_scene_definitions_dispose(&scenes);
    mm_movie_scene_definitions_dispose(&old_scenes);

    CHECK(mm_movie_camera_journal_init(&cameras, NULL) && mm_movie_camera_journal_init(&old_cameras, NULL));
    CHECK(mm_movie_camera_journal_set(&cameras, &cut));
    cut.frame = opening;
    cut.camera = 2;
    CHECK(mm_movie_camera_journal_set(&cameras, &cut));
    cut.scene = (MMU32)-1;
    CHECK(mm_movie_camera_journal_set(&cameras, &cut));
    cut.scene = 2;
    CHECK(mm_movie_camera_journal_set(&cameras, &cut));
    CHECK(mm_movie_camera_journal_copy(&old_cameras, &cameras));
    cut.scene = 8;
    cut.frame = 3;
    cut.camera = 5;
    CHECK(mm_movie_camera_journal_set(&cameras, &cut) && cameras.count == 4);
    edits = mm_movie_camera_journal_find(&cameras, 8, &count);
    CHECK(edits && count == 2 && edits[0].frame == opening && edits[1].frame == 3 && edits[1].camera == 5);
    edits = mm_movie_camera_journal_find(&old_cameras, 8, &count);
    CHECK(edits && count == 2 && edits[1].camera == 1);
    CHECK(!mm_movie_camera_journal_find(&cameras, 7, &count) && count == 0);
    view = mm_movie_camera_journal_preview(&cameras, (MMU32)-1);
    CHECK(view.count == 1);
    view.get(view.context, 0, &cue);
    CHECK(cue.frame == opening && cue.camera == 2);
    mm_movie_camera_journal_dispose(&cameras);
    mm_movie_camera_journal_dispose(&old_cameras);
    return 0;
}

typedef struct CameraApplyProbe
{
    MMU32 current;
    MMI32 first;
    int fail;
} CameraApplyProbe;

static int apply_camera_journal(void *context, MMU32 scene, const MMU32 *actor, int scene_list,
                                const MMMovieSceneJournal *journal)
{
    CameraApplyProbe *probe = context;
    MMU32 count;
    const MMMovieSceneRange *range = mm_movie_range_journal_find(&journal->ranges, scene);
    const MMMovieCameraEdit *rows = mm_movie_camera_journal_find(&journal->cameras, scene, &count);
    (void)actor;
    (void)scene_list;
    if (probe->fail)
        return probe->fail;
    probe->current = count ? rows[0].camera : 0;
    probe->first = range ? range->first : 1;
    return 1;
}

static int scene_edit_history(void)
{
    MMMovieSceneEdits edits;
    CameraApplyProbe probe = {0};
    MMMovieCameraEdit cut = {8, 3, 1};
    MMMovieSceneRange range = {8, -2, 33};
    CHECK(mm_movie_scene_edits_init(&edits, NULL));
    CHECK(mm_movie_scene_edits_camera(&edits, &cut, &probe, apply_camera_journal) == 1 && probe.current == 1);
    cut.camera = 2;
    CHECK(mm_movie_scene_edits_camera(&edits, &cut, &probe, apply_camera_journal) == 1 && probe.current == 2);
    CHECK(mm_movie_scene_edits_replay(&edits, 0, &probe, apply_camera_journal) == 1 && probe.current == 1);
    probe.fail = -1;
    cut.camera = 3;
    CHECK(mm_movie_scene_edits_camera(&edits, &cut, &probe, apply_camera_journal) == -1 && probe.current == 1);
    CHECK(mm_movie_camera_journal_data(&edits.journal.cameras)[0].camera == 1 && edits.history.done == 1);
    CHECK(mm_movie_scene_edits_replay(&edits, 1, &probe, apply_camera_journal) == -1 && edits.history.done == 1);
    probe.fail = 0;
    CHECK(mm_movie_scene_edits_replay(&edits, 1, &probe, apply_camera_journal) == 1 && probe.current == 2);
    CHECK(mm_movie_scene_edits_replay(&edits, 0, &probe, apply_camera_journal) == 1 && probe.current == 1);
    CHECK(mm_movie_scene_edits_camera(&edits, &cut, &probe, apply_camera_journal) == 1 && probe.current == 3);
    CHECK(mm_movie_scene_edits_replay(&edits, 1, &probe, apply_camera_journal) == 0);
    CHECK(mm_movie_scene_edits_replay(&edits, 0, &probe, apply_camera_journal) == 1 && probe.current == 1);
    CHECK(mm_movie_scene_edits_replay(&edits, 0, &probe, apply_camera_journal) == 1 && !probe.current);
    CHECK(!edits.journal.cameras.count && probe.first == 1);
    CHECK(mm_movie_scene_edits_camera(&edits, &cut, &probe, apply_camera_journal) == 1 && probe.current == 3);
    CHECK(mm_movie_scene_edits_range(&edits, &range, &probe, apply_camera_journal) == 1 && probe.first == -2);
    cut.camera = 4;
    CHECK(mm_movie_scene_edits_camera(&edits, &cut, &probe, apply_camera_journal) == 1 && probe.current == 4);
    CHECK(mm_movie_scene_edits_replay(&edits, 0, &probe, apply_camera_journal) == 1 &&
          probe.first == -2 && probe.current == 3);
    CHECK(mm_movie_scene_edits_replay(&edits, 0, &probe, apply_camera_journal) == 1 &&
          probe.first == 1 && probe.current == 3);
    CHECK(mm_movie_scene_edits_replay(&edits, 1, &probe, apply_camera_journal) == 1 &&
          probe.first == -2 && probe.current == 3);
    mm_movie_scene_edits_dispose(&edits);
    return 0;
}

typedef struct MaterialGraph
{
    MMChunkEntry rows[12];
    MMChunkChild kept[4];
    MMU32 count;
    int unreadable, allocCalls, failAt, liveBlocks;
} MaterialGraph;

static void material_graph_init(MaterialGraph *graph)
{
    static const MMChunkEntry rows[] = {
        {ACTR, 0, 0, 0, 0, 4, 1, 0}, {ACTR, 1, 0, 0, 0, 2, 1, 0},
        {ACTR, 2, 0, 0, 0, 1, 2, 0}, {ACTR, 3, 0, 0, 0, 1, 1, 0},
        {BKGD, 10, 0, 0, 0, 0, 1, 0},
        {MTRL, 10, 0, 0, 0, 1, 2, 0}, {MTRL, 11, 0, 0, 0, 0, 2, 0},
        {MTRL, 12, 0, 0, MM_CHUNK_LONER, 0, 1, 0}, {MTRL, 13, 0, 0, 0, 0, 1, 0},
        {MTRL, 14, 0, 0, 0, 0, 1, 0}, {SCEN, 1, 0, 0, 0, 3, 1, 0},
        {SCEN, 2, 0, 0, 0, 1, 1, 0}
    };
    memset(graph, 0, sizeof(*graph));
    memcpy(graph->rows, rows, sizeof(rows));
}
static int material_entry(void *p, MMU32 row, MMChunkEntry *entry)
{
    *entry = ((MaterialGraph *)p)->rows[row];
    return 1;
}

static int material_child(void *p, MMU32 row, MMU32 i, MMChunkChild *child)
{
    static const MMChunkChild links[][4] = {
        {{ACTR, 2, 0}, {MTRL, 10, 1}, {MTRL, 11, 2}, {MTRL, 12, 3}},
        {{ACTR, 2, 0}, {MTRL, 10, 1}}, {{MTRL, 13, 0}}, {{MTRL, 11, 0}},
        {{0}}, {{MTRL, 14, 0}}, {{0}}, {{0}}, {{0}}, {{0}},
        {{ACTR, 0, 0}, {BKGD, 10, 0}, {ACTR, 1, 1}}, {{ACTR, 3, 0}}
    };
    MaterialGraph *graph = (MaterialGraph *)p;
    if (graph->unreadable && row == 1)
        return 0;
    *child = links[row][i];
    return 1;
}

static MMU32 material_count(void *p)
{
    (void)p;
    return 12;
}
static void material_store(void *p, MMU32 row, const MMChunkEntry *entry, int initialize)
{
    MaterialGraph *graph = p;
    if (initialize || !(entry->flags & MM_CHUNK_LONER))
        abort();
    graph->rows[row] = *entry;
    graph->kept[graph->count].type = entry->type;
    graph->kept[graph->count++].number = entry->number;
}
static void *material_resize(void *p, void *old, MMU32 before, MMU32 bytes, int priority)
{
    MaterialGraph *graph = p;
    void *data;
    (void)before;
    (void)priority;
    ++graph->allocCalls;
    if (graph->failAt && graph->allocCalls >= graph->failAt)
        return NULL;
    data = realloc(old, bytes);
    if (data && !old)
        ++graph->liveBlocks;
    return data;
}
static void material_release(void *p, void *data, MMU32 bytes)
{
    MaterialGraph *graph = p;
    (void)bytes;
    --graph->liveBlocks;
    free(data);
}

static void edit_file_retain(void *file) { ++*(int *)file; }
static void edit_file_release(void *file) { --*(int *)file; }

static int membership_journal(void)
{
    const MMMovieEditFileServices files = {edit_file_retain, edit_file_release};
    MaterialGraph memory;
    MMStorageAllocator allocator = {NULL, material_resize, material_release};
    MMMovieSceneDefinitions scenes;
    MMMovieActorMembershipJournal live, undo;
    MMMovieLiveDefinitions definitions;
    MMPreviewLiveScene scene = {9, 2, 18}, selected;
    MMPreviewLiveProp prop = {9, 3, 8, 18, 4, -2, 10, {32700, 0, -32700}}, visible;
    MMPreviewLiveDefinitions view;
    char name[] = "Generated text";
    char oversized[MM_MOVIE_ACTOR_NAME_BYTES + 1];
    int file = 1;
    memset(&memory, 0, sizeof(memory));
    allocator.context = &memory;
    definitions.scenes = &scenes;
    definitions.members = &undo;
    CHECK(mm_movie_scene_definitions_init(&scenes, &allocator) &&
          mm_movie_membership_journal_init(&live, &allocator, &files) &&
          mm_movie_membership_journal_init(&undo, &allocator, &files));
    CHECK(mm_movie_scene_definitions_append(&scenes, &scene));
    memory.failAt = memory.allocCalls + 1;
    CHECK(!mm_movie_membership_journal_add_source(&live, &prop, name, &file) && !live.count && file == 1);
    memory.failAt = 0;
    CHECK(mm_movie_membership_journal_add_source(&live, &prop, name, &file) && file == 2);
    CHECK(!mm_movie_membership_journal_add_source(&live, &prop, "Duplicate", &file) && live.count == 1 &&
          live.additions == 1 && file == 2);
    name[0] = 'X';
    prop.number = 2;
    prop.first = 12;
    CHECK(mm_movie_membership_journal_add_source(&live, &prop, "Shelf", NULL));
    memset(oversized, 'X', sizeof(oversized) - 1);
    oversized[sizeof(oversized) - 1] = 0;
    CHECK(!mm_movie_membership_journal_add_source(&live, &prop, oversized, &file) && live.count == 2 && file == 2);
    memory.failAt = memory.allocCalls + 1;
    CHECK(!mm_movie_membership_journal_copy(&undo, &live) && !undo.count && file == 2);
    memory.failAt = 0;
    CHECK(mm_movie_membership_journal_copy(&undo, &live) && undo.additions == 2 && file == 3);
    mm_movie_membership_journal_dispose(&live);
    CHECK(file == 2 && !strcmp(mm_movie_membership_journal_data(&undo)[0].draft.source.name, "Generated text"));
    CHECK(mm_movie_membership_journal_started(&undo, 9, -2) && !mm_movie_membership_journal_started(&undo, 9, -3) &&
          !mm_movie_membership_journal_started(&undo, 8, 99));
    view = mm_movie_definitions_preview(&definitions);
    CHECK(view.scene_count == 1 && view.prop_count == 2);
    view.scene(view.context, 0, &selected);
    CHECK(selected.number == scene.number && selected.background == scene.background && selected.source == scene.source);
    view.prop(view.context, 0, &visible);
    CHECK(visible.number == 3 && mm_movie_prop_placement_valid(visible.point));
    view.prop(view.context, 1, &visible);
    CHECK(visible.number == 2 && visible.first == 12);
    visible.point[2] = -32701;
    CHECK(!mm_movie_prop_placement_valid(visible.point));
    mm_movie_membership_journal_dispose(&undo);
    mm_movie_scene_definitions_dispose(&scenes);
    CHECK(file == 1 && !memory.liveBlocks);
    return 0;
}

static int range_journal(void)
{
    MaterialGraph memory;
    MMStorageAllocator allocator = {NULL, material_resize, material_release};
    MMMovieRangeJournal live, undo;
    MMMovieSceneRange range = {(MMU32)-1, -20, 30};
    memset(&memory, 0, sizeof(memory));
    allocator.context = &memory;
    CHECK(mm_movie_range_journal_init(&live, &allocator) && mm_movie_range_journal_init(&undo, &allocator));
    CHECK(mm_movie_range_journal_set(&live, &range));
    range.scene = 3;
    CHECK(mm_movie_range_journal_set(&live, &range));
    CHECK(mm_movie_range_journal_data(&live)[0].scene == 3 && !mm_movie_range_journal_find(&live, 4));
    memory.failAt = memory.allocCalls + 1;
    CHECK(!mm_movie_range_journal_copy(&undo, &live) && !undo.count);
    memory.failAt = 0;
    CHECK(mm_movie_range_journal_copy(&undo, &live));
    range.first = 31;
    CHECK(!mm_movie_range_journal_set(&live, &range) && mm_movie_range_journal_find(&live, 3)->first == -20);
    range.first = 1;
    CHECK(mm_movie_range_journal_set(&live, &range) && live.count == 2 &&
          mm_movie_range_journal_find(&live, 3)->first == 1 && mm_movie_range_journal_find(&undo, 3)->first == -20);
    CHECK(mm_movie_range_journal_find(&live, (MMU32)-1)->last == 30);
    mm_movie_range_journal_dispose(&undo);
    mm_movie_range_journal_dispose(&live);
    CHECK(!memory.liveBlocks);
    return 0;
}

static int track_journal(void)
{
    const MMMovieEditFileServices files = {edit_file_retain, edit_file_release};
    MaterialGraph memory;
    MMStorageAllocator allocator = {NULL, material_resize, material_release};
    MMMovieActorTrackJournal current, undo, empty;
    MMMovieActorTrackEdit edit = {9, 7, 20, NULL, 0, 0};
    int original = 1, other = 1, replacement = 1;
    memset(&memory, 0, sizeof(memory));
    allocator.context = &memory;
    CHECK(mm_movie_track_journal_init(&current, &allocator, &files) &&
          mm_movie_track_journal_init(&undo, &allocator, &files) &&
          mm_movie_track_journal_init(&empty, &allocator, &files));
    edit.file = &original;
    CHECK(mm_movie_track_journal_set(&current, &edit) && original == 2);
    edit.actor = 3;
    edit.file = &other;
    CHECK(mm_movie_track_journal_set(&current, &edit) && other == 2 &&
          mm_movie_track_journal_data(&current)[0].actor == 3);
    edit.scene = (MMU32)-1;
    edit.file = &replacement;
    CHECK(mm_movie_track_journal_set(&undo, &edit) && replacement == 2);
    memory.failAt = memory.allocCalls + 1;
    CHECK(!mm_movie_track_journal_set(&empty, &edit) && !empty.count && replacement == 2);
    CHECK(!mm_movie_track_journal_copy(&undo, &current) && undo.count == 1 &&
          mm_movie_track_journal_has_scene(&undo, (MMU32)-1) && original == 2 && other == 2 && replacement == 2);
    memory.failAt = 0;
    CHECK(mm_movie_track_journal_copy(&undo, &current) && original == 3 && other == 3 && replacement == 1);
    edit.scene = 9;
    edit.actor = 7;
    edit.source = 21;
    CHECK(mm_movie_track_journal_set(&current, &edit) && original == 2 && replacement == 2 &&
          mm_movie_track_journal_find(&undo, 9, 7)->source == 20);
    CHECK(mm_movie_track_journal_set(&current, mm_movie_track_journal_find(&current, 9, 7)) && replacement == 2);
    CHECK(mm_movie_track_journal_copy(&undo, &undo) && mm_movie_track_journal_has_scene(&current, 9) &&
          !mm_movie_track_journal_has_scene(&current, 8) && !mm_movie_track_journal_find(&current, 9, 6));
    mm_movie_track_journal_dispose(&current);
    CHECK(mm_movie_track_journal_find(&undo, 9, 7)->file == &original && original == 2 && replacement == 1);
    mm_movie_track_journal_dispose(&empty);
    mm_movie_track_journal_dispose(&undo);
    CHECK(original == 1 && other == 1 && !memory.liveBlocks);
    return 0;
}

static int pose_journal(void)
{
    MMMoviePoseJournal live, undo;
    const MMMovieActorPoseEdit *pose;
    const MMPreviewActorShape changed = {{1, 0, 0, 0, 1, 0, 0, 0, 1}, {2, 1, 1}};
    const MMPreviewActorShape identity = {{1, 0, 0, 0, 1, 0, 0, 0, 1}, {1, 1, 1}};
    const float forward[3] = {2, 0, -3}, back[3] = {-2, 0, 3};
    float offset[3] = {99, 99, 99};
    MaterialGraph memory;
    MMStorageAllocator allocator = {NULL, material_resize, material_release};
    memset(&memory, 0, sizeof(memory));
    allocator.context = &memory;
    CHECK(mm_movie_pose_journal_init(&live, &allocator) && mm_movie_pose_journal_init(&undo, &allocator));
    memory.failAt = 1;
    CHECK(!mm_movie_pose_journal_move(&live, 4, 8, forward, offset) && !live.count && offset[0] == 99);
    memory.failAt = 0;
    CHECK(mm_movie_pose_journal_move(&live, 4, 8, forward, offset) && offset[0] == 2 && offset[2] == -3);
    CHECK(mm_movie_pose_journal_move(&live, 4, 8, back, offset) && !live.count && !offset[0] && !offset[2]);
    CHECK(mm_movie_pose_journal_shape(&live, 4, 8, &changed));
    CHECK(mm_movie_pose_journal_move(&live, 4, 8, forward, offset));
    CHECK(mm_movie_pose_journal_copy(&undo, &live));
    CHECK(mm_movie_pose_journal_include(&live, 4, 8) && live.count == 1);
    CHECK(mm_movie_pose_journal_move(&live, 4, 8, back, offset) && live.count == 1);
    pose = mm_movie_pose_journal_find(&live, 4, 8);
    CHECK(pose && pose->has_shape && !pose->offset[0] && pose->shape.scale[0] == 2);
    CHECK(mm_movie_pose_journal_shape(&live, 4, 8, &identity) && live.count == 1);
    CHECK(mm_movie_pose_journal_include(&live, (MMU32)-1, 0));
    CHECK(mm_movie_pose_journal_include(&live, 4, 3) && live.count == 3);
    CHECK(mm_movie_pose_journal_data(&live)[0].actor == 3);
    pose = mm_movie_pose_journal_find(&live, (MMU32)-1, 0);
    CHECK(pose && !pose->has_shape && pose->shape.rotation[4] == 1 && pose->shape.scale[2] == 1);
    CHECK(mm_movie_pose_journal_has_scene(&live, 4) && !mm_movie_pose_journal_has_scene(&live, 5));
    mm_movie_pose_journal_dispose(&live);
    pose = mm_movie_pose_journal_find(&undo, 4, 8);
    CHECK(pose && pose->offset[0] == 2 && pose->shape.scale[0] == 2);
    mm_movie_pose_journal_dispose(&undo);
    CHECK(!memory.liveBlocks);
    return 0;
}

typedef struct PlacementHost
{
    float position[3][3];
    MMPreviewActorShape shape[3];
    MMMoviePoseJournal live, pending;
    int reject_object, reject_prepare, applied, invalidated, committed, moved;
} PlacementHost;

static int placement_read(void *context, MMI32 object, float value[3])
{
    PlacementHost *host = (PlacementHost *)context;
    memcpy(value, host->position[object], sizeof(host->position[object]));
    return 1;
}

static int placement_position(void *context, MMI32 object, const float value[3], int absolute, float result[3])
{
    PlacementHost *host = (PlacementHost *)context;
    unsigned i;
    if (object == host->reject_object)
        return 0;
    for (i = 0; i < 3; ++i)
        host->position[object][i] = absolute ? value[i] : host->position[object][i] + value[i];
    if (result)
        placement_read(context, object, result);
    ++host->applied;
    return 1;
}

static int placement_shape(void *context, MMI32 object, const MMPreviewActorShape *shape)
{
    PlacementHost *host = (PlacementHost *)context;
    if (object == host->reject_object)
        return 0;
    host->shape[object] = *shape;
    ++host->applied;
    return 1;
}

static void placement_invalidate(void *context)
{
    ++((PlacementHost *)context)->invalidated;
}

static MMMoviePoseJournal *placement_prepare(void *context)
{
    PlacementHost *host = (PlacementHost *)context;
    return !host->reject_prepare && mm_movie_pose_journal_copy(&host->pending, &host->live) ? &host->pending : NULL;
}

static void placement_publish(void *context, int moved)
{
    PlacementHost *host = (PlacementHost *)context;
    MMMoviePoseJournal previous = host->live;
    host->live = host->pending;
    host->pending = previous;
    ++host->committed;
    host->moved += moved;
}

static int placement_drafts(void)
{
    const MMPreviewActorShape identity = {{1, 0, 0, 0, 1, 0, 0, 0, 1}, {1, 1, 1}};
    const MMPreviewActorShape scaled = {{1, 0, 0, 0, 1, 0, 0, 0, 1}, {2, 1, 1}};
    const float zero[3] = {0, 0, 0}, target[3] = {3, -4, 5}, final[3] = {6, -2, 0}, bad[3] = {0, 32701, 0};
    float offset[3];
    int shaped;
    PlacementHost host;
    MaterialGraph memory;
    MMMoviePlacementDrafts drafts;
    MMStorageAllocator allocator = {NULL, material_resize, material_release};
    MMMoviePlacementServices s = {NULL, placement_read, placement_position, placement_shape,
                                  placement_invalidate, placement_prepare, placement_publish};
    const MMMovieActorPoseEdit *pose;
    memset(&host, 0, sizeof(host));
    memset(&memory, 0, sizeof(memory));
    allocator.context = &memory;
    s.context = &host;
    host.reject_object = -1;
    host.shape[0] = host.shape[1] = host.shape[2] = identity;
    CHECK(mm_movie_placement_init(&drafts, &allocator));
    CHECK(mm_movie_pose_journal_init(&host.live, NULL) && mm_movie_pose_journal_init(&host.pending, NULL));
    CHECK(mm_movie_placement_valid_position(target) && !mm_movie_placement_valid_position(bad));
    memory.failAt = 1;
    CHECK(mm_movie_placement_preview_shape(&drafts, 0, &identity, &scaled, &s) == MM_MOVIE_PLACEMENT_MEMORY);
    CHECK(!drafts.count && !host.applied && !host.invalidated);
    memory.failAt = 0;
    host.reject_object = 0;
    CHECK(!mm_movie_placement_preview_position(&drafts, 0, zero, target, &s));
    CHECK(!drafts.count && !host.applied && !host.invalidated);
    host.reject_object = -1;
    CHECK(mm_movie_placement_preview_position(&drafts, 2, zero, target, &s) == MM_MOVIE_PLACEMENT_OK);
    CHECK(mm_movie_placement_preview_position(&drafts, 0, zero, target, &s) == MM_MOVIE_PLACEMENT_OK);
    CHECK(mm_movie_placement_preview_shape(&drafts, 0, &identity, &scaled, &s) == MM_MOVIE_PLACEMENT_OK);
    CHECK(drafts.count == 2 && host.shape[0].scale[0] == 2);
    CHECK(mm_movie_placement_worker(&drafts, 0, host.position[0], NULL, offset, &shaped));
    CHECK(shaped && !memcmp(offset, target, sizeof(offset)));
    host.reject_object = 2;
    CHECK(!mm_movie_placement_cancel(&drafts, &s));
    CHECK(drafts.count == 1 && host.shape[0].scale[0] == 1 && !host.position[0][0] && host.position[2][0] == 3);
    host.reject_object = -1;
    CHECK(mm_movie_placement_cancel(&drafts, &s) && !drafts.count && !host.position[2][0] && host.applied == 6);

    CHECK(mm_movie_placement_preview_position(&drafts, 1, zero, target, &s) == MM_MOVIE_PLACEMENT_OK);
    host.reject_prepare = 1;
    CHECK(mm_movie_placement_commit_position(&drafts, 1, 8, 9, target, final, &s) == MM_MOVIE_PLACEMENT_MEMORY);
    host.reject_prepare = 0;
    host.reject_object = 1;
    CHECK(!mm_movie_placement_commit_position(&drafts, 1, 8, 9, target, final, &s));
    CHECK(drafts.count == 1 && !host.live.count && !host.committed && host.position[1][0] == 3);
    host.reject_object = -1;
    CHECK(mm_movie_placement_commit_position(&drafts, 1, 8, 9, target, final, &s) == MM_MOVIE_PLACEMENT_OK);
    CHECK(!drafts.count && host.committed == 1 && host.moved == 1 && host.position[1][0] == 6);
    CHECK(mm_movie_placement_preview_position(&drafts, 1, final, target, &s) == MM_MOVIE_PLACEMENT_OK);
    CHECK(mm_movie_placement_commit_shape(&drafts, 1, 8, 9, &identity, &scaled, &s) == MM_MOVIE_PLACEMENT_OK);
    pose = mm_movie_pose_journal_find(&host.live, 8, 9);
    CHECK(pose && pose->has_shape && pose->offset[0] == 6 && pose->shape.scale[0] == 2);
    CHECK(mm_movie_placement_worker(&drafts, 1, host.position[1], pose, offset, &shaped));
    CHECK(shaped && !memcmp(offset, target, sizeof(offset)));
    CHECK(mm_movie_placement_commit_position(&drafts, 1, 8, 9, target, final, &s) == MM_MOVIE_PLACEMENT_OK);
    CHECK(!drafts.count && host.committed == 2 && host.moved == 1 && host.position[1][0] == 6);
    CHECK(host.invalidated == host.applied);
    mm_movie_pose_journal_dispose(&host.pending);
    mm_movie_pose_journal_dispose(&host.live);
    mm_movie_placement_dispose(&drafts);
    CHECK(!memory.liveBlocks);
    return 0;
}

typedef struct ReplayProbe
{
    char events[24];
    unsigned count;
    char fail;
    float offset[3][3];
    MMPreviewActorShape shape[3];
} ReplayProbe;

static int replay_event(ReplayProbe *probe, char event)
{
    if (probe->count >= sizeof(probe->events) - 1)
        return 0;
    probe->events[probe->count++] = event;
    probe->events[probe->count] = 0;
    return event != probe->fail;
}

static int replay_track(void *context, MMI32 object, MMI32 source)
{
    return object == 0 && source == 20 && replay_event((ReplayProbe *)context, 'T');
}

static int replay_text(void *context, MMI32 object, MMI32 source)
{
    return (object == 0 || object == 1) && source == 21 + object && replay_event((ReplayProbe *)context, 'X');
}

static int replay_name(void *context, MMI32 actor, const char *name)
{
    return ((actor == 101 && !strcmp(name, "First")) || (actor == 102 && !strcmp(name, "Second"))) &&
           replay_event((ReplayProbe *)context, 'N');
}

static int replay_material(void *context, MMI32 object, MMI32 source)
{
    return object == 0 && source == 21 && replay_event((ReplayProbe *)context, 'M');
}

static int replay_offset(void *context, MMI32 object, const float offset[3])
{
    ReplayProbe *probe = (ReplayProbe *)context;
    if ((object != 0 && object != 2) || !replay_event(probe, 'P'))
        return 0;
    memcpy(probe->offset[object], offset, sizeof(probe->offset[object]));
    return 1;
}

static int replay_shape(void *context, MMI32 object, const MMPreviewActorShape *shape)
{
    ReplayProbe *probe = (ReplayProbe *)context;
    if ((object != 0 && object != 2) || !replay_event(probe, 'S'))
        return 0;
    probe->shape[object] = *shape;
    return 1;
}

static const MMPreviewActor *replay_actor_view(const void *actor) { return (const MMPreviewActor *)actor; }
static void replay_actor_release(void *context, void *actor) { (void)context; (void)actor; }

static int worker_placements(void)
{
    const MMPreviewActorShape identity = {{1, 0, 0, 0, 1, 0, 0, 0, 1}, {1, 1, 1}};
    const MMPreviewActorShape saved = {{1, 0, 0, 0, 1, 0, 0, 0, 1}, {2, 1, 1}};
    const float delta[3] = {2, -1, 3}, temporary[3] = {5, 1, 2};
    MMPreviewLive live;
    MMPreviewActor actors[3] = {0};
    MMPreviewLiveServices live_services = {0};
    MMPreviewObjectRows rows;
    MMMoviePoseJournal poses;
    MMMoviePlacementDrafts drafts;
    MMMovieWorkerPlacements batch;
    PlacementHost host = {0};
    MaterialGraph memory = {0};
    MMStorageAllocator allocator = {NULL, material_resize, material_release};
    MMMoviePlacementServices services = {NULL, placement_read, placement_position, placement_shape,
                                         placement_invalidate, placement_prepare, placement_publish};
    const MMMovieActorPlacement *published;
    float offset[3];
    int i;
    live_services.actor_release = replay_actor_release;
    CHECK(mm_preview_live_init(&live, NULL));
    live.status.ready = 1;
    live.actor_view = replay_actor_view;
    actors[0].number = 31;
    actors[1].number = 12;
    actors[2].number = 20;
    actors[2].body = &host;
    actors[2].shape = saved;
    actors[2].shape.scale[0] = 3;
    actors[2].state.position.dxr = 5 * 65536L;
    actors[2].state.position.dyr = 65536L;
    actors[2].state.position.dzr = 2 * 65536L;
    for (i = 0; i < 3; ++i)
        CHECK(mm_preview_live_adopt(&live, actors + i) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_object_rows_init(&rows, NULL) && mm_preview_object_rows_capture(&rows, &live) == MM_STORAGE_OK);
    CHECK(mm_movie_pose_journal_init(&poses, NULL) && mm_movie_placement_init(&drafts, NULL));
    CHECK(mm_movie_pose_journal_move(&poses, 9, 31, delta, offset));
    CHECK(mm_movie_pose_journal_move(&poses, 9, 20, delta, offset));
    CHECK(mm_movie_pose_journal_shape(&poses, 9, 20, &saved));
    memcpy(host.position[2], delta, sizeof(delta));
    services.context = &host;
    CHECK(mm_movie_placement_preview_position(&drafts, 2, delta, temporary, &services) == MM_MOVIE_PLACEMENT_OK);
    allocator.context = &memory;
    CHECK(mm_movie_worker_placements_init(&batch, &allocator));
    CHECK(mm_movie_worker_placements_collect(&batch, &rows, &live, &drafts, &poses, 9) == MM_MOVIE_PLACEMENT_OK);
    published = mm_movie_worker_placements_data(&batch);
    CHECK(batch.count == 2 && published[0].object == 0 && published[1].object == 2);
    CHECK(!memcmp(published[0].offset, delta, sizeof(delta)) && !memcmp(&published[0].shape, &identity, sizeof(identity)));
    CHECK(!memcmp(published[1].offset, temporary, sizeof(temporary)) && published[1].shape.scale[0] == 3);
    memory.failAt = memory.allocCalls + 1;
    CHECK(mm_movie_worker_placements_collect(&batch, &rows, &live, &drafts, &poses, 9) == MM_MOVIE_PLACEMENT_MEMORY);
    CHECK(batch.count == 2 && mm_movie_worker_placements_data(&batch) == published);
    memory.failAt = 0;
    actors[2].body = NULL;
    CHECK(mm_movie_worker_placements_collect(&batch, &rows, &live, &drafts, &poses, 9) == MM_MOVIE_PLACEMENT_FAILED);
    CHECK(batch.count == 2 && mm_movie_worker_placements_data(&batch) == published && published[1].shape.scale[0] == 3);
    mm_movie_placement_clear(&drafts);
    CHECK(mm_movie_worker_placements_collect(&batch, &rows, &live, &drafts, &poses, 8) == MM_MOVIE_PLACEMENT_OK && !batch.count);
    mm_movie_worker_placements_dispose(&batch);
    mm_movie_placement_dispose(&drafts);
    mm_movie_pose_journal_dispose(&poses);
    mm_preview_object_rows_dispose(&rows);
    mm_preview_live_dispose(&live, &live_services);
    CHECK(!memory.liveBlocks);
    return 0;
}

static int replay_actor_edits(void)
{
    const MMMovieEditFileServices files = {edit_file_retain, edit_file_release};
    const MMPreviewActorShape changed = {{1, 0, 0, 0, 1, 0, 0, 0, 1}, {2, 1, 1}};
    const float delta[3] = {2, -1, 3};
    MMPreviewLive live;
    MMPreviewActor actors[3];
    MMPreviewLiveServices live_services = {0};
    MMMovieActorTrackJournal tracks;
    MMMovieTextJournal texts;
    MMMoviePoseJournal poses;
    MMMovieActorEdits edits;
    MMMovieActorTrackEdit track = {9, 31, 20, NULL, 0, 0};
    MMMovieActorTextEdit text = {0};
    MMMovieActorPlacement packets[2] = {{0}};
    MMMovieActorReplayServices replay = {NULL, replay_track, replay_text, replay_name,
                                         replay_material, replay_offset, replay_shape};
    ReplayProbe probe;
    float offset[3];
    int file = 1, i;
    memset(actors, 0, sizeof(actors));
    live_services.actor_release = replay_actor_release;
    CHECK(mm_preview_live_init(&live, NULL));
    live.actor_view = replay_actor_view;
    live.status.ready = 1;
    live.status.asset_number = 9;
    actors[0].number = 31;
    actors[1].number = 12;
    actors[2].number = 84;
    actors[1].inactive = 1;
    for (i = 0; i < 3; ++i)
    {
        actors[i].header.actor_id = 101 + i;
        CHECK(mm_preview_live_adopt(&live, actors + i) == MM_PREVIEW_LIVE_OK);
    }
    CHECK(mm_movie_track_journal_init(&tracks, NULL, &files));
    CHECK(mm_movie_text_journal_init(&texts, NULL, &files));
    CHECK(mm_movie_pose_journal_init(&poses, NULL));
    track.file = &file;
    CHECK(mm_movie_track_journal_set(&tracks, &track));
    track.scene = 8;
    track.actor = 84;
    CHECK(mm_movie_track_journal_set(&tracks, &track));
    text.scene = 9;
    text.actor = 31;
    text.source = 21;
    text.file = &file;
    text.custom_material = 1;
    CHECK(mm_text_author_prepare_name("First", &text.name) == MM_TEXT_NAME_OK &&
          mm_movie_text_journal_set(&texts, &text));
    text.actor = 12;
    text.source = 22;
    text.custom_material = 0;
    CHECK(mm_text_author_prepare_name("Second", &text.name) == MM_TEXT_NAME_OK &&
          mm_movie_text_journal_set(&texts, &text));
    CHECK(mm_movie_pose_journal_move(&poses, 9, 31, delta, offset));
    CHECK(mm_movie_pose_journal_shape(&poses, 9, 31, &changed));
    CHECK(mm_movie_pose_journal_move(&poses, 9, 12, delta, offset));
    edits.scene = 9;
    edits.tracks = &tracks;
    edits.texts = &texts;
    edits.poses = &poses;
    replay.context = &probe;
    memset(&probe, 0, sizeof(probe));
    CHECK(mm_movie_actor_replay(&live, &edits, &replay) == MM_MOVIE_REPLAY_OK);
    CHECK(!strcmp(probe.events, "TXNMPSXNPS"));
    CHECK(probe.offset[0][0] == 2 && probe.shape[0].scale[0] == 2);
    CHECK(probe.offset[2][0] == 0 && probe.shape[2].scale[0] == 1 && probe.shape[2].rotation[4] == 1);

    probe.count = 0;
    probe.fail = 'M';
    CHECK(mm_movie_actor_replay(&live, &edits, &replay) == MM_MOVIE_REPLAY_FAILED);
    CHECK(!strcmp(probe.events, "TXNM"));
    probe.count = 0;
    probe.fail = 0;
    CHECK(mm_movie_actor_replay_names(&live, &texts, &probe, replay_name) == MM_MOVIE_REPLAY_OK);
    CHECK(!strcmp(probe.events, "NN"));

    probe.count = 0;
    probe.events[0] = 0;
    packets[1].object = 1;
    CHECK(mm_movie_actor_replay_placements(&live, packets, 2, &replay) == MM_MOVIE_REPLAY_BAD_PLACEMENTS);
    packets[1].object = 0;
    CHECK(mm_movie_actor_replay_placements(&live, packets, 2, &replay) == MM_MOVIE_REPLAY_BAD_PLACEMENTS);
    packets[1].object = 3;
    CHECK(mm_movie_actor_replay_placements(&live, packets, 2, &replay) == MM_MOVIE_REPLAY_BAD_PLACEMENTS);
    CHECK(!probe.count);
    packets[0].object = 2;
    memcpy(packets[0].offset, delta, sizeof(delta));
    packets[0].shape = changed;
    CHECK(mm_movie_actor_replay_placements(&live, packets, 1, &replay) == MM_MOVIE_REPLAY_OK);
    CHECK(!strcmp(probe.events, "PSPS") && probe.offset[0][0] == 0 && probe.shape[0].scale[0] == 1);
    CHECK(probe.offset[2][0] == 2 && probe.shape[2].scale[0] == 2);
    probe.count = 0;
    CHECK(mm_movie_actor_replay_placements(&live, NULL, 0, &replay) == MM_MOVIE_REPLAY_OK);
    CHECK(!strcmp(probe.events, "PSPS") && probe.offset[2][0] == 0 && probe.shape[2].scale[0] == 1);
    mm_movie_pose_journal_dispose(&poses);
    mm_movie_text_journal_dispose(&texts);
    mm_movie_track_journal_dispose(&tracks);
    mm_preview_live_dispose(&live, &live_services);
    CHECK(file == 1);
    return 0;
}

static int text_journal(void)
{
    const MMMovieEditFileServices files = {edit_file_retain, edit_file_release};
    MaterialGraph memory;
    MMStorageAllocator allocator = {NULL, material_resize, material_release};
    MMMovieTextJournal live, undo;
    MMMovieActorTrackJournal tracks;
    MMMoviePoseJournal poses, exported;
    MMMovieActorTextEdit edit = {0};
    MMMovieActorTrackEdit track = {4, 10, 22, NULL, 0, 0};
    MMMovieTextDescription before = {"Text", 4, 19, 0, 1}, after;
    MMMaterialAppearance current = {0};
    const float move[3] = {4, 0, 0};
    float offset[3];
    int old_file = 1, new_file = 1, track_file = 1;
    int changed = MM_MOVIE_TEXT_CHANGED | MM_MOVIE_TEXT_WRITE_MATERIAL;
    memset(&memory, 0, sizeof(memory));
    allocator.context = &memory;
    CHECK(mm_movie_text_journal_init(&live, &allocator, &files) &&
          mm_movie_text_journal_init(&undo, &allocator, &files) &&
          mm_movie_track_journal_init(&tracks, &allocator, &files) &&
          mm_movie_pose_journal_init(&poses, &allocator) && mm_movie_pose_journal_init(&exported, &allocator));

    after = before;
    CHECK(mm_movie_text_font_change(&before, &after, 2) == MM_MOVIE_TEXT_KEEP_FONT);
    CHECK(!mm_movie_text_change(&before, &after, &current, NULL, 0, NULL));
    CHECK(mm_movie_text_change(&before, &after, &current, &current, 1, NULL) == changed);
    after.font = 2;
    CHECK(mm_movie_text_font_change(&before, &after, 2) == MM_MOVIE_TEXT_UNAVAILABLE_FONT);
    after.font_source = 2;
    CHECK(mm_movie_text_font_change(&before, &after, 2) == MM_MOVIE_TEXT_RETAIL_FONT);
    CHECK(mm_movie_text_change(&before, &after, &current, NULL, 0, NULL) == MM_MOVIE_TEXT_CHANGED);
    edit.custom_material = 1;
    CHECK(mm_movie_text_change(&before, &after, &current, NULL, 0, &edit) == changed);

    edit.scene = 4;
    edit.actor = 8;
    edit.source = 21;
    edit.file = &old_file;
    CHECK(mm_text_author_prepare_name("First", &edit.name) == MM_TEXT_NAME_OK);
    CHECK(mm_movie_text_journal_set(&live, &edit) && old_file == 2);
    memory.failAt = memory.allocCalls + 1;
    CHECK(!mm_movie_text_journal_copy(&undo, &live) && !undo.count && old_file == 2);
    memory.failAt = 0;
    CHECK(mm_movie_text_journal_copy(&undo, &live) && old_file == 3);
    edit.file = &new_file;
    CHECK(mm_text_author_prepare_name("Second", &edit.name) == MM_TEXT_NAME_OK);
    CHECK(mm_movie_text_journal_set(&live, &edit) && old_file == 2 && new_file == 2);
    CHECK(!strcmp(mm_movie_text_journal_find(&undo, 4, 8)->name.utf8, "First"));
    CHECK(!strcmp(mm_movie_text_journal_find(&live, 4, 8)->name.legacy, "Second"));
    edit.actor = 3;
    CHECK(mm_movie_text_journal_set(&live, &edit) && new_file == 3);
    CHECK(mm_movie_text_journal_data(&live)[0].actor == 3);

    track.file = &track_file;
    CHECK(mm_movie_track_journal_set(&tracks, &track));
    CHECK(mm_movie_pose_journal_move(&poses, 4, 8, move, offset));
    CHECK(mm_movie_pose_journal_include(&exported, 9, 9));
    memory.failAt = memory.allocCalls + 2;
    CHECK(!mm_movie_pose_journal_export(&exported, &poses, &live, &tracks));
    CHECK(exported.count == 1 && mm_movie_pose_journal_find(&exported, 9, 9));
    memory.failAt = 0;
    CHECK(mm_movie_pose_journal_export(&exported, &poses, &live, &tracks));
    CHECK(poses.count == 1 && exported.count == 3 && mm_movie_pose_journal_data(&exported)[0].actor == 3 &&
          mm_movie_pose_journal_find(&exported, 4, 8)->offset[0] == 4 &&
          mm_movie_pose_journal_find(&exported, 4, 10)->shape.scale[1] == 1);
    mm_movie_pose_journal_dispose(&poses);
    mm_movie_pose_journal_dispose(&exported);
    mm_movie_track_journal_dispose(&tracks);
    mm_movie_text_journal_dispose(&live);
    mm_movie_text_journal_dispose(&undo);
    CHECK(old_file == 1 && new_file == 1 && track_file == 1 && !memory.liveBlocks);
    return 0;
}

static int remove_materials(void)
{
    MaterialGraph graph;
    MMChunkEdit edit = {0};
    MMStorageAllocator allocator = {NULL, material_resize, material_release};
    int i;
    allocator.context = &graph;
    edit.context = &graph;
    edit.walk_allocator = &allocator;
    edit.count = material_count;
    edit.entry = material_entry;
    edit.child = material_child;
    edit.store = material_store;
    material_graph_init(&graph);
    CHECK(mm_movie_archive_preserve_scene_assets(&edit, 1));
    CHECK(graph.count == 3 && graph.kept[0].type == BKGD && graph.kept[0].number == 10 &&
          graph.kept[1].type == MTRL && graph.kept[1].number == 10 && graph.kept[2].number == 13 &&
          !graph.liveBlocks);
    CHECK(graph.rows[4].flags == MM_CHUNK_LONER && graph.rows[5].flags == MM_CHUNK_LONER &&
          graph.rows[8].flags == MM_CHUNK_LONER && !graph.rows[6].flags && !graph.rows[9].flags);
    material_graph_init(&graph);
    CHECK(mm_movie_archive_preserve_scene_assets(&edit, 2) && !graph.count && !graph.liveBlocks);
    material_graph_init(&graph);
    graph.unreadable = 1;
    CHECK(!mm_movie_archive_preserve_scene_assets(&edit, 1) && !graph.count && !graph.liveBlocks);
    for (i = 1; i <= 2; ++i)
    {
        material_graph_init(&graph);
        graph.failAt = i;
        CHECK(!mm_movie_archive_preserve_scene_assets(&edit, 1) &&
              graph.allocCalls >= i && !graph.count && !graph.liveBlocks);
    }
    return 0;
}

int main(void)
{
    if (command_rejection() || switching() || rewinding() || setting_position() || typed_runtime() || typed_close_retry() ||
        typed_scene_creation() || insertion() || removal() ||
        remove_materials() || undoing() ||
        undo_insertion_ownership() ||
        cursor_operations() ||
        extending() || journal() || scene_edit_history() || range_journal() || membership_journal() || track_journal() || pose_journal() ||
        placement_drafts() || worker_placements() || replay_actor_edits() || text_journal())
        return 1;
    puts("Movie scene ownership, retry, rollback and undo passed");
    return 0;
}
