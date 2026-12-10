#include "mm/actor_group_undo.h"
#include "mm/actor_undo.h"
#include "mm/frame_sound.h"
#include "mm/movie_rollcall.h"
#include "mm/movie_save.h"
#include "mm/movie_title.h"
#include "mm/scene_content.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "group undo check %d: %s\n", __LINE__, #c); exit(1); } } while (0)

typedef struct Child { int id, refs, context; } Child;
typedef struct Fixture
{
    MMMovieUndoContext base;
    MMActorMoveGroup *moves;
    MMActorRenameGroup names;
    MMActorMoveGroupServices move_services;
    MMMovieRollCallServices rename_services;
    Child children[3];
    MMMovieState movie;
    int fail_child, contexts, calls, order[3], mutate_context, append_during_undo;
    int renames;
    int allocations, resize_attempts, fail_resize_from;
    MMActorUndoState history[2];
    MMActorOwner actors[2];
    MMMovieScenes scenes;
    MMSceneOwner scene;
    MMMovieSaveState save_state;
    MMFrameSoundQueue sounds;
    MMFrameSoundRequest pending_sound;
    void *scene_actors[2];
    int view_mode, restored, selected, indicators, range_queries, flushed;
    int restore_order[4];
    Child *retained_at_resize;
} Fixture;

static void *resize_buffer(void *p, void *data, MMU32 old_size, MMU32 size, int priority)
{
    Fixture *f = (Fixture *)p;
    int allocating = data == NULL;
    void *next;
    (void)old_size;
    (void)priority;
    ++f->resize_attempts;
    if (f->retained_at_resize)
        CHECK(f->retained_at_resize->refs == 2);
    if (f->fail_resize_from && f->resize_attempts >= f->fail_resize_from)
        return NULL;
    next = realloc(data, size);
    if (next && allocating)
        ++f->allocations;
    return next;
}

static void free_buffer(void *p, void *data, MMU32 size)
{
    Fixture *f = (Fixture *)p;
    (void)size;
    CHECK(data && f->allocations > 0);
    --f->allocations;
    free(data);
}

static void retain(void *p, void *item)
{
    (void)p;
    ++((Child *)item)->refs;
}

static void release(void *p, void *item)
{
    (void)p;
    CHECK(((Child *)item)->refs > 1);
    --((Child *)item)->refs;
}

static void child_context(void *p, void *item, void *movie, MMI32 scene, MMI32 frame)
{
    Fixture *f = (Fixture *)p;
    CHECK(f->moves && movie == f && scene == 7 && frame == 13);
    ++f->contexts;
    ((Child *)item)->context = 1;
}

static int undo(void *p, void *item, void *document)
{
    Fixture *f = (Fixture *)p;
    Child *child = (Child *)item;
    CHECK(f->moves && document == f && child->context && f->calls < 3);
    f->order[f->calls++] = child->id;
    if (f->mutate_context)
    {
        f->base.scene = 99;
        f->base.frame = 101;
    }
    if (child->id == f->fail_child)
    {
        mm_actor_move_group_dispose(f->moves, &f->move_services);
        free(f->moves);
        f->moves = NULL;
        return 0;
    }
    if (f->append_during_undo && child->id == 1)
        CHECK(mm_actor_move_group_add(f->moves, &f->children[1], &f->move_services));
    return 1;
}

static void rollcall_changed(void *p)
{
    Fixture *f = (Fixture *)p;
    ++f->renames;
}

static void init(Fixture *f)
{
    int i;
    memset(f, 0, sizeof(*f));
    mm_movie_undo_context_init(&f->base);
    f->base.movie = f;
    f->base.scene = 7;
    f->base.frame = 13;
    f->move_services.context = f;
    f->move_services.retain = retain;
    f->move_services.release = release;
    f->move_services.child_context = child_context;
    f->move_services.undo_child = undo;
    f->rename_services.context = f;
    f->rename_services.data = &f->movie;
    f->rename_services.changed = rollcall_changed;
    for (i = 0; i < 3; ++i)
    {
        f->children[i].id = i + 1;
        f->children[i].refs = 1;
    }
}

static void init_moves(Fixture *f)
{
    MMStorageAllocator allocator;
    allocator.context = f;
    allocator.resize = resize_buffer;
    allocator.release = free_buffer;
    init(f);
    f->moves = (MMActorMoveGroup *)malloc(sizeof(*f->moves));
    CHECK(f->moves && mm_actor_move_group_init(f->moves, &f->base, &allocator, 1));
    CHECK(!f->resize_attempts && !f->moves->count);
}

static void dispose_moves(Fixture *f)
{
    if (f->moves)
    {
        mm_actor_move_group_dispose(f->moves, &f->move_services);
        CHECK(!f->moves->count && !mm_actor_move_group_child(f->moves, 0));
        free(f->moves);
        f->moves = NULL;
    }
    CHECK(!f->allocations);
}

static void test_moves(void)
{
    Fixture f;
    int fail, i;
    for (fail = 0; fail < 4; ++fail)
    {
        init_moves(&f);
        f.fail_child = fail;
        f.mutate_context = 1;
        for (i = 0; i < 3; ++i)
        {
            CHECK(mm_actor_move_group_add(f.moves, &f.children[i], &f.move_services));
            if (i == 0)
                CHECK(mm_actor_move_group_add(f.moves, NULL, &f.move_services));
        }
        CHECK(f.moves->count == 4 && !mm_actor_move_group_child(f.moves, 1));
        CHECK(mm_actor_move_group_toggle(f.moves, &f, &f.move_services) == !fail);
        CHECK(f.calls == (fail ? fail : 3) && f.contexts == f.calls && f.base.scene == 99);
        CHECK((f.moves == NULL) == (fail != 0));
        for (i = 0; i < f.calls; ++i)
            CHECK(f.order[i] == i + 1);
        dispose_moves(&f);
        for (i = 0; i < 3; ++i)
            CHECK(f.children[i].refs == 1);
    }

    init_moves(&f);
    CHECK(mm_actor_move_group_toggle(f.moves, &f, &f.move_services) && !f.calls);
    f.fail_resize_from = 1;
    f.retained_at_resize = &f.children[0];
    CHECK(!mm_actor_move_group_add(f.moves, &f.children[0], &f.move_services));
    CHECK(f.children[0].refs == 1 && !f.moves->count);
    f.fail_resize_from = 0;
    CHECK(mm_actor_move_group_add(f.moves, &f.children[0], &f.move_services));
    f.retained_at_resize = NULL;
    f.append_during_undo = 1;
    CHECK(mm_actor_move_group_toggle(f.moves, &f, &f.move_services) && f.calls == 2);
    dispose_moves(&f);
}

static MMActorUndoState *child_state(void *p, void *item)
{
    Fixture *f = p;
    return &f->history[((Child *)item)->id - 1];
}

static void bind_track_runtime(void *, MMSceneRuntimeServices *);
static void bind_track_content(void *, MMSceneContentServices *);
static int with_track_scenes(void *p, MMMovieSceneOperation operation, void *request)
{
    Fixture *f = p;
    MMMovieSceneServices services = {0};
    services.state = &f->scenes;
    services.bind_runtime = bind_track_runtime;
    services.bind_content = bind_track_content;
    return operation(request, &services);
}
static int idle(void *p) { (void)p; return 0; }
static void notice(void *p, int kind, int value)
{
    Fixture *f = p;
    if (kind == MM_SCENE_SOUND_INDICATOR && f->restored == 2 * (f->indicators + 1))
    {
        CHECK(f->save_state.autosaveDirty && !value &&
              f->range_queries == 2 * f->indicators && f->flushed == 2 * f->indicators + 1);
        CHECK(f->selected == (f->view_mode == 0 ? f->indicators + 1 : 0));
        ++f->indicators;
    }
}
static const MMActorOwner *track_actor_owner(void *p, void *actor)
{
    CHECK(((MMActorOwner *)actor)->runtime.scene == p);
    return actor;
}

static void bind_range_actor(void *p, MMActorPlaybackServices *out)
{
    MMActorOwner *actor = p;
    Fixture *f = actor->runtime.scene;
    MMActorPlaybackServices playback = {0};
    CHECK(actor == &f->actors[f->range_queries % 2] &&
          f->save_state.autosaveDirty && f->range_queries / 2 + 1 == f->indicators);
    ++f->range_queries;
    playback.owner = actor;
    playback.timeline.motion = mm_actor_track_motion_services();
    *out = playback;
}

static void bind_track_runtime(void *scene, MMSceneRuntimeServices *out)
{
    Fixture *f = scene;
    MMSceneRuntimeServices runtime = {0};
    runtime.context = f;
    runtime.events.context = f;
    runtime.events.owner = &f->scene;
    runtime.events.actor_owner = track_actor_owner;
    runtime.events.bind_actor_playback = bind_range_actor;
    runtime.playing = runtime.recording = idle;
    runtime.notice = notice;
    *out = runtime;
}
static MMFrameSoundQueue *track_queue(void *p)
{
    Fixture *f = p;
    CHECK(!f->sounds.count && f->scene.data.currentFrame == 13 &&
          f->scene.runtime.publication.phase == MM_MOVIE_FRAME_COMMITTED);
    f->sounds.count = 1;
    return &f->sounds;
}

static void release_cue(void *p)
{
    Fixture *f = p;
    CHECK(!f->sounds.count);
    ++f->flushed;
}

static MMI32 track_actor_id(void *p, void *actor)
{
    return track_actor_owner(p, actor)->runtime.actor;
}

static int evaluate_restored_track(void *p)
{
    MMActorOwner *actor = p;
    Fixture *f = actor->runtime.scene;
    int index = actor == &f->actors[1];
    CHECK(actor->runtime.state.frame == 13 && f->restored < 4);
    f->restore_order[f->restored++] = index;
    if (f->fail_child == 2 && index == 1)
    {
        f->fail_child = 0;
        return -1;
    }
    return 1;
}

static void bind_track_edit(void *p, void *actor, MMActorSubrouteEditServices *out)
{
    MMActorSubrouteEditServices edit = {0};
    edit.live = actor;
    CHECK(edit.live->runtime.scene == p);
    edit.timeline.motion = mm_actor_track_motion_services();
    edit.playback.context = actor;
    edit.playback.reset_costume = evaluate_restored_track;
    *out = edit;
}

static int track_view_mode(void *p) { return ((Fixture *)p)->view_mode; }
static void ignore_selection_invalidation(void *p) { (void)p; }
static void hilite_track_actor(void *p, void *actor, int selected)
{
    CHECK(track_actor_owner(p, actor));
    (void)selected;
}
static void selection_notice(void *p)
{
    Fixture *f = p;
    CHECK(f->scene.selected_actor == &f->actors[1]);
    ++f->selected;
}

static void bind_track_content(void *scene, MMSceneContentServices *out)
{
    Fixture *f = scene;
    MMSceneContentServices content = {0};
    content.context = f;
    content.events.owner = &f->scene;
    content.actor_id = track_actor_id;
    content.selection.context = f;
    content.selection.owner = &f->scene;
    content.selection.view_mode = track_view_mode;
    content.selection.hilite = hilite_track_actor;
    content.selection.invalidate = ignore_selection_invalidation;
    content.selection.action_menu = selection_notice;
    *out = content;
}

static void test_track_moves(void)
{
    Fixture f;
    MMActorUndoServices s = {0};
    MMActorEventTable *live[2], *saved[2];
    int test_case, i;
    s.context = &f;
    s.runtime.with_scenes = with_track_scenes;
    s.runtime.sound_queue = track_queue;
    s.bind_track_edit = bind_track_edit;
    for (test_case = 0; test_case < 6; ++test_case)
    {
        int failure = test_case < 4 ? test_case : 0;
        int selects_actor = test_case == 0;
        init_moves(&f);
        f.scenes.open = &f;
        mm_scene_owner_set_movie(&f.scene, &f, &f.save_state);
        f.scenes.index = f.base.scene;
        mm_frame_sound_queue_prepare(&f.sounds);
        f.pending_sound.sound = &f;
        f.sounds.storage.buffers[0].data = (unsigned char *)&f.pending_sound;
        f.sounds.storage.buffers[0].capacity = sizeof(f.pending_sound);
        f.sounds.release = release_cue;
        f.view_mode = test_case == 4 ? 1 : test_case == 5 ? -1 : 0;
        f.scene.data.firstFrame = 13;
        f.scene.data.lastFrame = 20;
        f.scene.selected_actor = &f.actors[0];
        f.scene.runtime.disabled |= MM_SCENE_EFFECT_ACTORS;
        f.scene.members[MM_SCENE_ACTORS].count = failure == 2 ? 1 : 2;
        f.scene.members[MM_SCENE_ACTORS].storage.buffers[0].data = (unsigned char *)f.scene_actors;
        f.move_services.child_state = child_state;
        for (i = 0; i < 2; ++i)
        {
            CHECK(mm_actor_undo_init(&f.history[i], &f.base, 1));
            f.history[i].actor_id = i + 1;
            live[i] = f.actors[i].track.events = mm_actor_events_create(NULL, 0, 0);
            saved[i] = f.history[i].track.track.events = mm_actor_events_create(NULL, 0, 0);
            CHECK(live[i] && saved[i]);
            f.scene_actors[i] = &f.actors[i];
            f.actors[i].runtime.scene = &f;
            f.actors[i].runtime.actor = i + 1;
            f.actors[i].runtime.first = 13;
            f.history[i].track.first = 25 + i;
            f.history[i].track.has_origin = 1;
            f.actors[i].runtime.origin.dxr = 5 + i;
            f.history[i].track.origin.dxr = 10 + i;
            CHECK(mm_actor_move_group_add(f.moves, &f.children[i], &f.move_services));
        }
        f.fail_resize_from = failure == 1 ? f.resize_attempts + 1 : 0;
        f.fail_child = failure == 3 ? 2 : 0;
        CHECK(mm_actor_move_group_toggle_tracks(f.moves, &f.move_services, &s) == !failure);
        CHECK(f.restored == (failure == 3 ? 4 : failure ? 0 : 2));
        if (f.restored)
            CHECK(f.restore_order[0] == 0 && f.restore_order[1] == 1);
        if (failure == 3)
            CHECK(f.restore_order[2] == 1 && f.restore_order[3] == 0);
        CHECK(f.selected == selects_actor && f.scene.selected_actor == &f.actors[selects_actor]);
        CHECK(f.save_state.autosaveDirty == !failure && f.indicators == !failure);
        CHECK(f.range_queries == 2 * !failure && f.scene.data.lastFrame == (failure ? 20 : 26));
        CHECK(f.flushed == (failure == 1 ? 1 : 2));
        for (i = 0; i < 2; ++i)
        {
            CHECK(f.history[i].track.track.events == (failure ? saved[i] : live[i]));
            CHECK(f.actors[i].runtime.origin.dxr == (failure ? 5 : 10) + i);
            if (failure)
                CHECK(f.actors[i].track.events == live[i]);
        }
        if (!failure)
        {
            f.scene.data.currentFrame = 17;
            mm_movie_save_mark_edit(&f.save_state, 0);
            CHECK(mm_actor_move_group_toggle_tracks(f.moves, &f.move_services, &s));
            CHECK(f.save_state.autosaveDirty && f.indicators == 2 && f.range_queries == 4 && f.scene.data.lastFrame == 26);
            CHECK(f.selected == 2 * selects_actor && f.scene.selected_actor == &f.actors[selects_actor]);
            for (i = 0; i < 2; ++i)
                CHECK(f.actors[i].runtime.origin.dxr == 5 + i);
        }
        for (i = 0; i < 2; ++i)
        {
            mm_actor_track_dispose(&f.actors[i].track, NULL);
            mm_actor_undo_dispose(&f.history[i], &s);
        }
        dispose_moves(&f);
    }
}

static void init_names(Fixture *f, unsigned unit)
{
    MMStorageAllocator allocator;
    allocator.context = f;
    allocator.resize = resize_buffer;
    allocator.release = free_buffer;
    init(f);
    CHECK(mm_actor_rename_group_init(&f->names, unit, 0, &allocator, 1));
    CHECK(mm_rollcall_table_init(&f->movie.actors, sizeof(MMRollCallActor), unit, 0, 0, &allocator) == MM_STORAGE_OK);
    CHECK(!f->resize_attempts && !f->names.names.count);
}

static void dispose_names(Fixture *f)
{
    mm_actor_rename_group_dispose(&f->names);
    CHECK(mm_rollcall_table_dispose(&f->movie.actors) == MM_STORAGE_OK);
    CHECK(!f->allocations && !f->names.names.count && !f->names.names.bytes);
}

static void add_live_name(Fixture *f, MMI32 actor, const void *text, MMU32 count)
{
    MMRollCallActor row = {0};
    row.data.actor_id = actor;
    CHECK(mm_rollcall_table_add(&f->movie.actors, text, count, &row));
}

static void check_saved(Fixture *f, MMU32 index, MMI32 actor, const void *text, MMU32 count)
{
    MMI32 id;
    const void *saved;
    MMU32 size;
    CHECK(mm_rollcall_table_extra(&f->names.names, index, &id) && id == actor);
    CHECK(mm_rollcall_table_name(&f->names.names, index, &saved, &size));
    CHECK(size == count && !memcmp(saved, text, count * f->names.names.unit));
}

static int is_live(const Fixture *f, int actor, const void *text, MMU32 count)
{
    const void *name;
    MMU32 length;
    return mm_movie_rollcall_name(&f->movie.actors, actor, &name, &length) && length == count &&
           (!count || !memcmp(name, text, count * f->movie.actors.unit));
}

static void test_names(void)
{
    Fixture f;
    int i, fail;
    char current[] = {'a', 0, 't'};
    const char saved[] = {'b', 0, 'f'};
    char long_name[180];
    unsigned short wide[255];
    memset(long_name, 'r', sizeof(long_name));
    for (fail = 0; fail < 3; ++fail)
    {
        init_names(&f, 1);
        for (i = 1; i < 4; ++i)
        {
            current[0] = (char)('a' + i);
            if (fail != 1 || i != 2)
                add_live_name(&f, i, current, sizeof(current));
            CHECK(mm_actor_rename_group_add(&f.names, i, fail == 2 && i == 2 ? long_name : saved,
                                          fail == 2 && i == 2 ? sizeof(long_name) : sizeof(saved)));
        }
        if (fail == 2)
            f.fail_resize_from = f.resize_attempts + 1;
        CHECK(mm_actor_rename_group_toggle(&f.names, &f.rename_services) == (fail != 2));
        CHECK(f.renames == 3 - fail && f.movie.actors.count == (fail == 1 ? 2 : 3));
        for (i = 1; i < 4; ++i)
        {
            int processed = !fail || i == 1 || (fail == 1 && i == 3);
            current[0] = (char)('a' + i);
            if (fail != 1 || i != 2)
                CHECK(is_live(&f, i, processed ? saved : current, sizeof(current)));
            if (fail == 2 && i == 2)
                check_saved(&f, (MMU32)(i - 1), i, long_name, sizeof(long_name));
            else
                check_saved(&f, (MMU32)(i - 1), i, processed ? current : saved, sizeof(saved));
        }
        if (!fail)
        {
            CHECK(mm_actor_rename_group_toggle(&f.names, &f.rename_services));
            for (i = 1; i < 4; ++i)
            {
                current[0] = (char)('a' + i);
                CHECK(is_live(&f, i, current, sizeof(current)));
            }
        }
        dispose_names(&f);
    }

    init_names(&f, 1);
    /* A failed reserve of the second buffer leaves the first one allocated.
     * The next append can reuse it and only complete rows become visible. */
    f.fail_resize_from = 2;
    CHECK(!mm_actor_rename_group_add(&f.names, 1, saved, sizeof(saved)));
    CHECK(f.allocations == 1 && !f.names.names.count);
    f.fail_resize_from = 0;
    CHECK(mm_actor_rename_group_add(&f.names, 1, saved, sizeof(saved)));
    CHECK(mm_actor_rename_group_add(&f.names, 1, "x", 1));
    add_live_name(&f, 1, current, sizeof(current));
    CHECK(mm_actor_rename_group_toggle(&f.names, &f.rename_services));
    CHECK(is_live(&f, 1, "x", 1));
    check_saved(&f, 0, 1, current, sizeof(current));
    check_saved(&f, 1, 1, saved, sizeof(saved));
    dispose_names(&f);

    for (i = 0; i < 255; ++i)
        wide[i] = (unsigned short)(i == 3 ? 0 : 0x3a9 + i);
    for (fail = 0; fail < 2; ++fail)
    {
        init_names(&f, 2);
        add_live_name(&f, 1, wide, 255);
        add_live_name(&f, 2, wide, 0);
        CHECK(mm_actor_rename_group_add(&f.names, 1, wide + 2, 5));
        CHECK(mm_actor_rename_group_add(&f.names, 2, wide + 10, 1));
        if (fail)
            f.fail_resize_from = f.resize_attempts + 1;
        CHECK(mm_actor_rename_group_toggle(&f.names, &f.rename_services));
        CHECK(is_live(&f, 1, wide + 2, 5) && is_live(&f, 2, wide + 10, 1));
        check_saved(&f, 0, 1, fail ? wide + 2 : wide, fail ? 5 : 255);
        check_saved(&f, 1, 2, wide, 0);
        if (!fail)
        {
            CHECK(mm_actor_rename_group_toggle(&f.names, &f.rename_services));
            CHECK(is_live(&f, 1, wide, 255));
            CHECK(is_live(&f, 2, wide, 0));
        }
        dispose_names(&f);
    }
}

int main(void)
{
    test_moves();
    test_track_moves();
    test_names();
    puts("composite actor undo C89 checks passed");
    return 0;
}
