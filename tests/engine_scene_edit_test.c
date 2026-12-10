#include "mm/scene_edit.h"
#include "mm/movie_save.h"
#include "mm/frame_sound.h"
#include "mm/movie_undo.h"
#include "mm/scene_runtime.h"
#include "scene_sound_fixture.h"
typedef struct Undo
{
    MMScenePauseUndo pause;
    MMSceneBackgroundUndo back;
    int kind, refs;
} Undo;
typedef struct Edit
{
    Fixture packets;
    MMSceneEditServices s;
    MMMovieUndoRuntimeServices us;
    MMMovieUndoContext undo_position;
    MMMovieScenes scenes;
    MMFrameSoundQueue sounds;
    MMFrameSoundRequest pending;
    MMSceneOwner owner;
    MMMovieSaveState save_state;
    MMSceneTrack *frames, *starts;
    MMBackgroundOwner *backgrounds[3];
    MMBackgroundOwnerHost background_host;
    MMBackgroundServices light_services;
    MMTag published, undo_tag;
    Undo *active;
    MMScenePauseUndo cleared_pause;
    MMSceneBackgroundUndo cleared_back;
    MMTextBoxState caption;
    void *caption_member;
    int insert_fail, fetches, fetch_fail, fetch_fail_all;
    int camera_calls, camera_fail, camera_fail_all, changes, loaded, available, diag[2], event_diag, lights, closes;
    int undo_live, new_fail, commit_fail, commits, clears, not_undoable, switched, seeks, switch_fail, seek_fail,
        flushes, pause_type, edit_binds, history_notices;
    int publications, first, publish_check, temp_refs, temp_closed, child_fail, cache_fail, cache_calls;
    MMI32 published_camera;
    int camera_output_check, expected_camera_output;
    int log[512], used;
} Edit;
static void note(Edit *e, int value)
{
    CHECK(e->used < 512);
    e->log[e->used++] = value;
}
static void *resize_track(void *p, void *data, MMU32 old_bytes, MMU32 bytes, int priority)
{
    Edit *e = (Edit *)p;
    (void)old_bytes;
    (void)priority;
    return e->insert_fail ? NULL : realloc(data, (size_t)bytes);
}
static void release_track(void *p, void *data, MMU32 bytes)
{
    (void)p;
    (void)bytes;
    free(data);
}
static int insert_into(MMSceneTrack *track, MMI32 i, MMI32 frame, int kind, MMI32 bytes, const void *value)
{
    MMSceneTrackEvent row;
    row.frame = frame;
    row.kind = kind;
    return mm_scene_track_insert(track, i, bytes, value, &row);
}
static void lights_off(void *p, MMBackgroundResource *background, MMI32 index)
{
    Edit *e = (Edit *)p;
    CHECK(background == mm_background_owner_resource(e->owner.background) && index == 0);
    ++e->lights;
    note(e, 25);
}
static void remove_light(void *p, MMBackgroundResource *background, MMI32 index)
{
    (void)p;
    (void)background;
    (void)index;
}
static void free_light_memory(void *p, void **buffer)
{
    (void)p;
    CHECK(!*buffer);
}
static MMBackgroundOwner *fetch_back(void *p, MMTag *tag)
{
    Edit *e = (Edit *)p;
    MMBackgroundOwner *background;
    CHECK(tag->number < 3);
    ++e->fetches;
    note(e, 26);
    if (e->fetch_fail_all || e->fetches == e->fetch_fail)
        return NULL;
    background = e->backgrounds[tag->number];
    mm_background_owner_retain(background);
    return background;
}
static int set_camera(void *p, MMBackgroundOwner *background, MMI32 camera)
{
    Edit *e = (Edit *)p;
    if (e->camera_output_check)
    {
        CHECK(e->published_camera == e->expected_camera_output);
        e->camera_output_check = 0;
    }
    ++e->camera_calls;
    note(e, 27);
    if (e->camera_fail_all || e->camera_calls == e->camera_fail)
        return 0;
    mm_background_owner_camera(background)->current = camera;
    mm_background_owner_resource(background)->enabled = 1;
    return 1;
}
static void event_issue(void *p, int issue)
{
    Edit *e = (Edit *)p;
    (void)issue;
    ++e->event_diag;
}
static void tag_output(void *p, const MMTag *tag, int first)
{
    Edit *e = (Edit *)p;
    MMTag stored;
    if (e->publish_check)
    {
        CHECK(!first && !e->publications && !e->lights);
        memcpy(&stored, mm_scene_track_payload(e->starts, 0, NULL), sizeof(stored));
        CHECK(tag->number == stored.number && stored.number == 0);
    }
    e->published = *tag;
    e->first = first;
    ++e->publications;
    note(e, 28);
}
static void camera_output(void *p, MMI32 camera)
{
    Edit *e = (Edit *)p;
    e->published_camera = camera;
    note(e, 29);
}
static void scene_change(void *p)
{
    Edit *e = (Edit *)p;
    ++e->changes;
    note(e, 32);
}
static int available(void *p)
{
    return ((Edit *)p)->available;
}
static void loaded(void *p)
{
    Edit *e = (Edit *)p;
    ++e->loaded;
    note(e, 33);
}
static void close_sound_tag(void *p, MMSceneSoundTag *r)
{
    Edit *e = (Edit *)p;
    ++e->closes;
    note(e, 34);
    if (!r->tag.sid)
    {
        CHECK(r->tag.cache == &e->packets && e->packets.refs[r->tag.number] > 0);
        --e->packets.refs[r->tag.number];
        r->tag.cache = NULL;
    }
}
static void undo_release(void *p, void *u)
{
    Edit *e = (Edit *)p;
    Undo *undo = (Undo *)u;
    CHECK(undo->refs > 0);
    if (!--undo->refs)
    {
        --e->undo_live;
        free(undo);
    }
}
static void *new_undo(void *p, int kind)
{
    Edit *e = (Edit *)p;
    Undo *u;
    if (e->new_fail)
        return NULL;
    u = (Undo *)calloc(1, sizeof(*u));
    CHECK(u);
    u->refs = 1;
    u->kind = kind;
    ++e->undo_live;
    return u;
}
static MMScenePauseUndo *pause_state(void *p, void *u)
{
    (void)p;
    return &((Undo *)u)->pause;
}
static MMSceneBackgroundUndo *background_state(void *p, void *u)
{
    (void)p;
    return &((Undo *)u)->back;
}
static int commit(void *p, void *u)
{
    Edit *e = (Edit *)p;
    Undo *undo = (Undo *)u;
    ++e->commits;
    if (e->commit_fail)
        return 0;
    CHECK(!e->active);
    e->active = undo;
    ++undo->refs;
    return 1;
}
static void clear(void *p)
{
    Edit *e = (Edit *)p;
    Undo *u = e->active;
    ++e->clears;
    note(e, 40);
    e->active = NULL;
    if (u)
    {
        e->cleared_pause = u->pause;
        e->cleared_back = u->back;
        undo_release(e, u);
    }
}
static void not_undoable(void *p)
{
    Edit *e = (Edit *)p;
    ++e->not_undoable;
    note(e, 41);
}
static int camera_tag(void *p, MMI32 camera, MMTag *tag)
{
    Edit *e = (Edit *)p;
    if (e->child_fail)
        return 0;
    tag->sid = 0;
    tag->cache = &e->packets;
    tag->number = (MMU32)camera;
    ++e->temp_refs;
    return 1;
}
static int cache_tag(void *p, const MMTag *tag)
{
    Edit *e = (Edit *)p;
    CHECK(tag->cache == &e->packets && e->temp_refs == 1);
    ++e->cache_calls;
    return !e->cache_fail;
}
static void close_tag(void *p, MMTag *tag)
{
    Edit *e = (Edit *)p;
    CHECK(tag->cache == &e->packets && e->temp_refs == 1);
    --e->temp_refs;
    ++e->temp_closed;
}
static void issue(void *p, int n)
{
    Edit *e = (Edit *)p;
    CHECK(n >= 0 && n < 2);
    ++e->diag[n];
}
static int refuse_switch(void *p)
{
    Edit *e = p;
    CHECK(e->switch_fail);
    return 0;
}
static int caption_view_count(void *p, MMTextBoxOperation operation, MMTextBoxRequest *request)
{
    Edit *e = (Edit *)p;
    CHECK(operation == MM_TBOX_VIEW_COUNT);
    CHECK(e->owner.runtime.publication.phase == MM_MOVIE_FRAME_PREPARED);
    request->value = 0;
    return e->seek_fail ? -2 : 1;
}
static int with_caption(void *p, MMTextBoxRuntimeApply apply, void *context)
{
    Edit *e = (Edit *)p;
    MMTextBoxRuntime box = {0};
    MMTextBoxRuntimeServices services = {0};
    services.context = p;
    services.call = caption_view_count;
    return apply(context, &e->caption, &box, &services);
}
static int idle(void *p)
{
    (void)p;
    return 0;
}
static void seek_notice(void *p, int notice, int value)
{
    (void)p;
    (void)notice;
    (void)value;
}
static void bind_undo_runtime(void *p, MMSceneRuntimeServices *out)
{
    Edit *e = (Edit *)p;
    MMSceneRuntimeServices runtime = {0};
    CHECK(e->switched == e->seeks + 1 && !e->switch_fail);
    ++e->seeks;
    runtime.context = e;
    runtime.events = e->s.sound.events;
    runtime.events.with_caption = with_caption;
    runtime.playing = runtime.recording = idle;
    runtime.notice = seek_notice;
    *out = runtime;
}
static void bind_scene_edit(void *p, MMSceneEditServices *out)
{
    Edit *e = (Edit *)p;
    if (e->seeks)
        CHECK(e->owner.runtime.publication.phase == MM_MOVIE_FRAME_COMMITTED &&
              e->caption.current == e->owner.data.currentFrame);
    ++e->edit_binds;
    *out = e->s;
}
static void pause_type(void *p, int reason)
{
    ((Edit *)p)->pause_type = reason;
}
static void release_cue(void *p)
{
    Edit *e = (Edit *)p;
    CHECK(!e->sounds.count);
    ++e->flushes;
    note(e, 42);
}
static MMFrameSoundQueue *sound_queue(void *p)
{
    return &((Edit *)p)->sounds;
}
static void history_notice(void *p, int mode)
{
    Edit *e = p;
    CHECK(mode == MM_MOVIE_UNDO_DISABLED && !e->active && e->clears);
    ++e->history_notices;
}
static void bind_history(void *p, MMMovieUndoServices *out)
{
    MMMovieUndoServices history = {0};
    history.context = p;
    history.clear = clear;
    history.notify = history_notice;
    *out = history;
}
static int with_scenes(void *p, MMMovieSceneOperation apply, void *record)
{
    Edit *e = p;
    MMMovieSceneServices s = {0};
    ++e->switched;
    CHECK(!e->sounds.count);
    e->sounds.count = 1;
    e->scenes.index = e->switch_fail ? 1 : 0;
    s.context = e;
    s.state = &e->scenes;
    s.autosave = refuse_switch;
    s.bind_runtime = bind_undo_runtime;
    s.bind_edit = bind_scene_edit;
    return apply(record, &s);
}
static void init_edit(Edit *e)
{
    MMSceneEditServices *s;
    MMSceneEventServices *v;
    MMSceneOwnerServices *o;
    MMStorageAllocator allocator = {NULL, resize_track, release_track};
    int i;
    memset(e, 0, sizeof(*e));
    init(&e->packets);
    allocator.context = e;
    CHECK(mm_scene_owner_init(&e->owner, NULL, 1, &allocator));
    mm_scene_owner_set_movie(&e->owner, e, &e->save_state);
    e->frames = &e->owner.tracks[MM_SCENE_FRAMES];
    e->starts = &e->owner.tracks[MM_SCENE_STARTS];
    e->frames->storage.min_grow[0] = e->frames->storage.min_grow[1] = 0;
    s = &e->s;
    s->context = e;
    s->sound.context = e;
    s->sound.events.context = e;
    s->sound.events.owner = &e->owner;
    s->scene_change = scene_change;
    s->can_notify = available;
    s->loaded = loaded;
    s->new_undo = new_undo;
    s->pause_state = pause_state;
    s->background_state = background_state;
    s->commit_undo = commit;
    s->release_undo = undo_release;
    s->clear_undo = clear;
    s->not_undoable = not_undoable;
    s->camera_tag = camera_tag;
    s->cache_tag = cache_tag;
    s->close_tag = close_tag;
    s->diagnostic = issue;
    s->output_context = e;
    s->publish_tag = tag_output;
    s->publish_camera = camera_output;
    v = &s->sound.events;
    v->fetch_background = fetch_back;
    v->set_camera = set_camera;
    v->pause_type = pause_type;
    v->diagnostic = event_issue;
    o = &v->owners;
    o->context = e;
    o->sound.context = e;
    o->sound.close = close_sound_tag;
    e->owner.data.currentFrame = e->owner.data.firstFrame = e->owner.data.lastFrame = 1;
    e->available = 1;
    e->light_services.context = e;
    e->light_services.disable_light = lights_off;
    e->light_services.remove_light = remove_light;
    e->light_services.free_memory = free_light_memory;
    e->background_host.teardown = &e->light_services;
    e->background_host.name_unit = 1;
    for (i = 0; i < 3; ++i)
    {
        const char letter = (char)('A' + i);
        MMStringValue name;
        e->backgrounds[i] = mm_background_owner_create(&e->background_host);
        CHECK(e->backgrounds[i]);
        mm_background_owner_resource(e->backgrounds[i])->light_count = 1;
        name = mm_background_owner_name(e->backgrounds[i]);
        mm_string_value_set(&name, &letter, 1);
    }
    e->undo_position.movie = e;
    e->undo_position.frame = 5;
    e->scenes.open = e;
    e->pending.sound = e;
    e->sounds.release = release_cue;
    e->sounds.storage.buffers[0].data = (unsigned char *)&e->pending;
    e->sounds.storage.buffers[0].capacity = sizeof(e->pending);
    e->us.with_scenes = with_scenes;
    e->us.bind_history = bind_history;
    e->us.sound_queue = sound_queue;
}
static MMTag tag(int n)
{
    MMTag t;
    t.sid = 1;
    t.cache = NULL;
    t.type = 23;
    t.number = (MMU32)n;
    return t;
}
static void existing_background(Edit *e, int n)
{
    MMTag value = tag(n);
    CHECK(insert_into(e->starts, 0, 0, MM_SCENE_SET_BACKGROUND, sizeof(value), &value));
    e->owner.background = e->backgrounds[n];
    mm_background_owner_retain(e->owner.background);
    mm_background_owner_resource(e->owner.background)->enabled = 1;
    e->owner.background_tag = value;
}
static void add_camera(Edit *e, int frame, int camera)
{
    MMI32 value = camera;
    CHECK(insert_into(e->frames, e->frames->rows.count, frame, MM_SCENE_CHANGE_CAMERA, sizeof(value), &value));
}
static MMI32 camera_value(const MMSceneTrack *track, MMI32 index)
{
    MMI32 value;
    memcpy(&value, mm_scene_track_payload(track, index, NULL), sizeof(value));
    return value;
}
static void clean_edit(Edit *e)
{
    int i;
    clear(e);
    CHECK(!e->undo_live && !e->temp_refs);
    mm_scene_owner_remove_background(&e->owner);
    while (e->frames->rows.count)
        CHECK(mm_scene_owner_erase_frame(&e->owner, e->frames->rows.count - 1, &e->s.sound.events.owners));
    mm_scene_track_dispose(e->frames);
    mm_scene_track_dispose(e->starts);
    if (e->owner.owned[MM_SCENE_BACKGROUND_SOUND])
        drop(&e->packets, (MMSceneSound *)e->owner.owned[MM_SCENE_BACKGROUND_SOUND]);
    for (i = 0; i < 3; ++i)
    {
        CHECK(mm_background_owner_references(e->backgrounds[i]) == 1);
        mm_background_owner_release(e->backgrounds[i]);
    }
    clean(&e->packets);
}
static void test_pause(void)
{
    Edit e;
    MMI32 reason = 0, delay = 0;
    init_edit(&e);
    CHECK(mm_scene_pause_edit(&reason, &delay, &e.s) && e.frames->rows.count == 1 && e.owner.runtime.next_event == 1 &&
          e.save_state.autosaveDirty);
    reason = 3;
    delay = 13;
    CHECK(mm_scene_pause_edit(&reason, &delay, &e.s) && reason == 0 && delay == 0 && e.save_state.autosaveDirty);
    reason = 0;
    delay = 0;
    CHECK(mm_scene_pause_edit(&reason, &delay, &e.s) && reason == 3 && delay == 13 && !e.frames->rows.count &&
          !e.owner.runtime.next_event && e.save_state.autosaveDirty);
    add_camera(&e, 1, 1);
    e.owner.runtime.next_event = 1;
    e.owner.data.currentFrame = 3;
    reason = 1;
    delay = 17;
    CHECK(mm_scene_pause_edit(&reason, &delay, &e.s) && reason == 0 && delay == 0 && e.frames->rows.count == 2);
    e.owner.data.currentFrame = 4;
    e.insert_fail = 1;
    reason = 2;
    delay = 29;
    CHECK(!mm_scene_pause_edit(&reason, &delay, &e.s) && reason == 2 && delay == 29 && e.owner.runtime.next_event == 2);
    clean_edit(&e);
}
static void test_camera(void)
{
    Edit e;
    MMI32 old;
    init_edit(&e);
    existing_background(&e, 0);
    CHECK(mm_scene_camera_edit(0, &old, &e.s) && old == 0 && !e.save_state.autosaveDirty && !e.frames->rows.count);
    CHECK(mm_scene_camera_edit(1, &old, &e.s) && old == 0 && e.owner.runtime.next_event == 1 &&
          mm_background_owner_camera(e.backgrounds[0])->current == 1);
    e.camera_output_check = 1;
    e.expected_camera_output = 1;
    CHECK(mm_scene_camera_edit(2, &old, &e.s) && old == 1 && e.frames->rows.count == 1 && e.published_camera == 1);
    CHECK(mm_scene_camera_edit(0, &old, &e.s) && old == 2 && !e.frames->rows.count && !e.owner.runtime.next_event);
    clean_edit(&e);
    init_edit(&e);
    existing_background(&e, 0);
    add_camera(&e, 1, 1);
    add_camera(&e, 4, 2);
    add_camera(&e, 7, 2);
    e.owner.data.currentFrame = 4;
    e.owner.runtime.next_event = 2;
    CHECK(mm_scene_camera_edit(1, &old, &e.s) && old == 2 && e.frames->rows.count == 2 && e.owner.runtime.next_event == 1);
    CHECK(mm_scene_camera_edit(2, &old, &e.s) && old == 1 && e.frames->rows.count == 2 && e.owner.runtime.next_event == 2);
    clean_edit(&e);
    init_edit(&e);
    existing_background(&e, 0);
    add_camera(&e, 1, 1);
    add_camera(&e, 7, 2);
    e.owner.data.currentFrame = 3;
    e.owner.runtime.next_event = 2;
    CHECK(mm_scene_camera_edit(2, &old, &e.s) && old == 2 && !e.camera_calls && e.frames->rows.count == 2);
    clean_edit(&e);
    init_edit(&e);
    existing_background(&e, 0);
    add_camera(&e, 1, 1);
    e.owner.runtime.next_event = 1;
    e.camera_fail = 1;
    CHECK(!mm_scene_camera_edit(2, &old, &e.s) && old == 1 && camera_value(e.frames, 0) == 2 &&
          e.save_state.autosaveDirty);
    clean_edit(&e);
    init_edit(&e);
    existing_background(&e, 0);
    e.camera_fail = 1;
    CHECK(!mm_scene_camera_edit(1, &old, &e.s) && !e.frames->rows.count && !e.owner.runtime.next_event && e.save_state.autosaveDirty);
    clean_edit(&e);
    init_edit(&e);
    existing_background(&e, 0);
    add_camera(&e, 1, 1);
    e.owner.runtime.next_event = 1;
    e.camera_fail = 1;
    CHECK(!mm_scene_camera_edit(0, &old, &e.s) && e.frames->rows.count == 1 && e.owner.runtime.next_event == 1 &&
          !e.save_state.autosaveDirty);
    clean_edit(&e);
    init_edit(&e);
    existing_background(&e, 0);
    e.owner.runtime.disabled = MM_SCENE_EFFECT_CAMERAS;
    CHECK(mm_scene_camera_edit(1, &old, &e.s) && !e.camera_calls);
    clean_edit(&e);
}
static void test_background(void)
{
    Edit e;
    MMTag value = tag(1), old, stored;
    MMSceneSound *sound, *cached;
    int j;
    init_edit(&e);
    sound = make(&e.packets, 3);
    cached = mm_scene_sound_duplicate(sound, &e.packets.s);
    CHECK(cached);
    e.owner.owned[MM_SCENE_BACKGROUND_SOUND] = cached;
    CHECK(insert_into(e.frames, 0, 1, MM_SCENE_PLAY_SOUND, 16 + 3 * sizeof(Record), sound));
    raw_free(&e.packets, sound);
    e.owner.runtime.next_event = 1;
    CHECK(mm_scene_background_edit(&value, &old, &e.s) && old.sid == -1 && e.first && e.loaded == 1 &&
          e.changes == 1 && !e.frames->rows.count && !e.owner.runtime.next_event);
    CHECK(e.owner.data.name.count == 1 && !strcmp(mm_movie_title_text(&e.owner.data.name), "B"));
    CHECK(e.closes == 3 && e.packets.refs[1] == 1 && e.packets.refs[3] == 1 &&
          e.owner.owned[MM_SCENE_BACKGROUND_SOUND] == cached);
    clean_edit(&e);
    init_edit(&e);
    e.available = 0;
    e.owner.runtime.disabled = 0xffffffffUL;
    CHECK(mm_scene_background_edit(&value, &old, &e.s) && !e.loaded && e.changes == 1 && e.camera_calls == 1);
    clean_edit(&e);
    init_edit(&e);
    e.camera_fail = 1;
    CHECK(!mm_scene_background_edit(&value, &old, &e.s) && !e.owner.background && !e.starts->rows.count &&
          mm_background_owner_references(e.backgrounds[1]) == 1);
    clean_edit(&e);
    for (j = 0; j < 3; ++j)
    {
        init_edit(&e);
        existing_background(&e, 0);
        CHECK(mm_movie_title_set(&e.owner.data.name, "Custom", 6));
        add_camera(&e, 1, 2);
        e.owner.runtime.next_event = 1;
        e.publish_check = 1;
        if (j == 1)
            e.fetch_fail = 1;
        if (j == 2)
            e.fetch_fail_all = 1;
        CHECK(mm_scene_background_edit(&value, &old, &e.s) == (j == 0));
        CHECK(old.number == 0 && e.publications == 1 && !e.first && e.lights == 1);
        CHECK(e.save_state.autosaveDirty);
        if (j == 0)
            CHECK(!e.frames->rows.count && !strcmp(mm_movie_title_text(&e.owner.data.name), "B"));
        else
            CHECK(e.frames->rows.count == 1 && !strcmp(mm_movie_title_text(&e.owner.data.name), "Custom"));
        if (j == 2)
            CHECK(!e.owner.background);
        else
            CHECK(e.owner.background == e.backgrounds[j == 0 ? 1 : 0]);
        memcpy(&stored, mm_scene_track_payload(e.starts, 0, NULL), sizeof(stored));
        CHECK(stored.number == (j == 0 ? 1U : 0U));
        clean_edit(&e);
    }
    init_edit(&e);
    e.insert_fail = 1;
    CHECK(!mm_scene_background_edit(&value, &old, &e.s) && e.first && !e.save_state.autosaveDirty && !e.fetches);
    clean_edit(&e);
    init_edit(&e);
    e.fetch_fail = 1;
    CHECK(!mm_scene_background_edit(&value, &old, &e.s) && !e.starts->rows.count && !e.save_state.autosaveDirty);
    clean_edit(&e);
    init_edit(&e);
    e.owner.background = e.backgrounds[0];
    mm_background_owner_retain(e.owner.background);
    CHECK(!mm_scene_background_edit(&value, &old, &e.s) && e.diag[0]);
    clean_edit(&e);
    init_edit(&e);
    existing_background(&e, 0);
    CHECK(mm_scene_is_empty(&e.s));
    e.owner.data.firstFrame = -2147483647L;
    e.owner.data.lastFrame = 2147483647L;
    CHECK(mm_scene_is_empty(&e.s));
    clean_edit(&e);
}
static void test_public(void)
{
    Edit e;
    MMTag value = tag(1);
    init_edit(&e);
    e.commit_fail = 1;
    CHECK(!mm_scene_pause_undo_edit(3, 45, &e.s) && !e.frames->rows.count && !e.undo_live && e.commits == 1);
    clean_edit(&e);
    init_edit(&e);
    CHECK(mm_scene_pause_undo_edit(3, 45, &e.s) && e.active->pause.reason == 0 && e.active->pause.add);
    clean_edit(&e);
    init_edit(&e);
    e.new_fail = 1;
    CHECK(!mm_scene_pause_undo_edit(3, 45, &e.s) && !e.frames->rows.count);
    clean_edit(&e);
    init_edit(&e);
    existing_background(&e, 0);
    e.cache_fail = 1;
    CHECK(!mm_scene_camera_undo_edit(1, &e.s) && e.temp_closed == 1 && !e.frames->rows.count);
    clean_edit(&e);
    init_edit(&e);
    existing_background(&e, 0);
    e.child_fail = 1;
    CHECK(!mm_scene_camera_undo_edit(1, &e.s) && !e.temp_closed && !e.cache_calls && !e.frames->rows.count);
    clean_edit(&e);
    init_edit(&e);
    existing_background(&e, 0);
    e.new_fail = 1;
    CHECK(!mm_scene_camera_undo_edit(1, &e.s) && mm_background_owner_camera(e.backgrounds[0])->current == 1 &&
          e.temp_closed == 1);
    clean_edit(&e);
    init_edit(&e);
    existing_background(&e, 0);
    e.commit_fail = 1;
    e.camera_fail = 2;
    CHECK(!mm_scene_camera_undo_edit(1, &e.s) && e.clears == 1 && e.not_undoable == 1 && !e.temp_refs);
    clean_edit(&e);
    init_edit(&e);
    existing_background(&e, 0);
    CHECK(mm_scene_camera_undo_edit(1, &e.s) && e.active->back.camera == 0 && !e.active->back.background &&
          !e.temp_refs);
    clean_edit(&e);
    init_edit(&e);
    CHECK(!mm_scene_background_undo_edit(&value, &e.s) && e.diag[1] && !e.fetches);
    clean_edit(&e);
    init_edit(&e);
    existing_background(&e, 0);
    e.new_fail = 1;
    CHECK(!mm_scene_background_undo_edit(&value, &e.s) && e.owner.background == e.backgrounds[0] &&
          value.number == 1);
    clean_edit(&e);
    init_edit(&e);
    existing_background(&e, 0);
    e.new_fail = 1;
    e.fetch_fail = 2;
    CHECK(!mm_scene_background_undo_edit(&value, &e.s) && e.clears == 1 && e.not_undoable == 1);
    clean_edit(&e);
    init_edit(&e);
    existing_background(&e, 0);
    CHECK(mm_scene_background_undo_edit(&value, &e.s) && e.active->back.tag.number == 0 &&
          e.active->back.background);
    clean_edit(&e);
}
static void prepare_undo_seek(Edit *e)
{
    e->owner.data.lastFrame = 8;
    e->caption.current = e->owner.data.currentFrame;
    e->caption_member = e;
    e->owner.members[MM_SCENE_TEXTS].count = 1;
    e->owner.members[MM_SCENE_TEXTS].storage.buffers[0].data = (unsigned char *)&e->caption_member;
}
static void test_undo(void)
{
    Edit e;
    Undo *u;
    const MMI32 pause[2] = {3, 71};
    int fail;
    init_edit(&e);
    prepare_undo_seek(&e);
    CHECK(insert_into(e.frames, 0, 5, MM_SCENE_PAUSE, sizeof(pause), pause));
    u = (Undo *)new_undo(&e, 0);
    e.active = u;
    CHECK(mm_scene_pause_undo(&u->pause, &e.undo_position, &e.us) && u->pause.reason == 3 && u->pause.delay == 71 &&
          e.pause_type == 0 && e.flushes == 1 && e.owner.data.currentFrame == 5 && !e.frames->rows.count);
    e.owner.data.currentFrame = 8;
    CHECK(mm_scene_pause_undo(&u->pause, &e.undo_position, &e.us) && u->pause.reason == 0 && e.pause_type == 3 &&
          e.owner.data.currentFrame == 5 && e.frames->rows.count == 1 && e.edit_binds == 2);
    clean_edit(&e);
    for (fail = 0; fail < 3; ++fail)
    {
        init_edit(&e);
        prepare_undo_seek(&e);
        u = (Undo *)new_undo(&e, 0);
        e.active = u;
        u->pause.reason = 3;
        e.switch_fail = fail == 0;
        e.seek_fail = fail == 1;
        e.insert_fail = fail == 2;
        CHECK(!mm_scene_pause_undo(&u->pause, &e.undo_position, &e.us) && !e.active && !e.undo_live && e.flushes == 1 &&
              e.clears == 1 && e.history_notices == 1 && e.edit_binds == (fail == 2) && e.seeks == (fail != 0));
        CHECK(e.owner.data.currentFrame == (fail == 0 ? 1 : 5) && e.caption.current == (fail == 2 ? 5 : 1));
        if (fail == 1)
            CHECK(e.owner.runtime.publication.phase == MM_MOVIE_FRAME_PARTIAL && e.cleared_pause.reason == 3);
        CHECK(e.log[e.used - 2] == 42 && e.log[e.used - 1] == 40);
        clean_edit(&e);
    }
    init_edit(&e);
    existing_background(&e, 0);
    mm_background_owner_camera(e.backgrounds[0])->current = 2;
    u = (Undo *)new_undo(&e, 1);
    e.active = u;
    u->back.background = 1;
    u->back.tag = tag(1);
    u->back.camera = 3;
    CHECK(mm_scene_background_undo(&u->back, &e.undo_position, &e.us) && u->back.tag.number == 0 && u->back.camera == 2 &&
          !e.seeks && e.owner.data.currentFrame == 1 && mm_background_owner_camera(e.backgrounds[1])->current == 3);
    clean_edit(&e);
    init_edit(&e);
    existing_background(&e, 0);
    u = (Undo *)new_undo(&e, 1);
    e.active = u;
    u->back.background = 1;
    u->back.tag = tag(1);
    u->back.camera = 3;
    e.camera_fail = 2;
    CHECK(!mm_scene_background_undo(&u->back, &e.undo_position, &e.us) && !e.active && !e.undo_live && !e.seeks &&
          e.cleared_back.tag.number == 1 && e.cleared_back.camera == 3 &&
          e.owner.background == e.backgrounds[1]);
    clean_edit(&e);
    for (fail = 0; fail <= 1; ++fail)
    {
        init_edit(&e);
        prepare_undo_seek(&e);
        existing_background(&e, 0);
        mm_background_owner_camera(e.backgrounds[0])->current = 0;
        u = (Undo *)new_undo(&e, 1);
        e.active = u;
        u->back.camera = 2;
        e.seek_fail = fail;
        CHECK(mm_scene_background_undo(&u->back, &e.undo_position, &e.us) == !fail);
        CHECK(e.owner.data.currentFrame == 5 && e.seeks == 1 && e.flushes == 1 && e.edit_binds == !fail);
        if (fail)
        {
            CHECK(e.owner.runtime.publication.phase == MM_MOVIE_FRAME_PARTIAL && e.cleared_back.camera == 2 &&
                  !e.active && !e.undo_live && e.clears == 1 && !e.camera_calls);
            CHECK(e.log[e.used - 2] == 42 && e.log[e.used - 1] == 40);
        }
        else
            CHECK(u->back.camera == 0);
        CHECK(mm_background_owner_camera(e.backgrounds[0])->current == (fail ? 0 : 2));
        clean_edit(&e);
    }
}
typedef struct CameraFixture
{
    MMI32 at[6], kind[6], count, key;
    MMU32 camera;
    int opened, stored, dropped, prepared, applied, published, fail;
} CameraFixture;
static MMI32 count_camera_events(void *p) { return ((CameraFixture *)p)->count; }
static void camera_store_event(void *p, MMI32 i, MMI32 *frame, int *kind)
{
    CameraFixture *s = p;
    *frame = s->at[i];
    *kind = s->kind[i];
}
static void camera_store_erase(void *p, MMI32 i)
{
    CameraFixture *s = p;
    --s->count;
    for (; i < s->count; ++i)
    {
        s->at[i] = s->at[i + 1];
        s->kind[i] = s->kind[i + 1];
    }
}
static int camera_store_insert(void *p, MMI32 i, MMI32 frame, MMU32 camera)
{
    CameraFixture *s = p;
    MMI32 j;
    CHECK(s->count < 6);
    for (j = s->count++; j > i; --j)
    {
        s->at[j] = s->at[j - 1];
        s->kind[j] = s->kind[j - 1];
    }
    s->at[i] = frame;
    s->kind[i] = MM_SCENE_CHANGE_CAMERA;
    s->camera = camera;
    return 1;
}
static int camera_store_open(void *p) { ++((CameraFixture *)p)->opened; return 1; }
static int camera_store_write(void *p) { ++((CameraFixture *)p)->stored; return 1; }
static int camera_store_thumb(void *p) { ++((CameraFixture *)p)->dropped; return 1; }
static void camera_journal_position(void *p, MMI32 *first, MMI32 *frame, MMU32 *count)
{
    (void)p;
    *first = *frame = -5;
    *count = 4;
}
static int camera_journal_prepare(void *p, MMI32 key, MMU32 camera)
{
    CameraFixture *s = p;
    s->key = key;
    s->camera = camera;
    ++s->prepared;
    return 1;
}
static int camera_journal_apply(void *p)
{
    CameraFixture *s = p;
    ++s->applied;
    return !s->fail;
}
static void camera_journal_publish(void *p) { ++((CameraFixture *)p)->published; }
static void test_camera_journal(void)
{
    CameraFixture f = {{-5, -5, -5, -5, 13}, {MM_SCENE_CHANGE_CAMERA, MM_SCENE_PAUSE,
                       MM_SCENE_CHANGE_CAMERA, MM_SCENE_PLAY_SOUND, MM_SCENE_CHANGE_CAMERA},
                       5, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    MMSceneCameraJournalServices j = {NULL, camera_journal_position, camera_journal_prepare, camera_journal_apply,
                                     camera_journal_publish};
    MMSceneCameraStoreServices s = {{NULL, count_camera_events, camera_store_event, camera_store_erase,
                                     camera_store_insert}, camera_store_open, camera_store_write, camera_store_thumb};
    j.context = s.events.context = &f;
    CHECK(mm_scene_camera_journal(0, 4, &j) == MM_SCENE_CAMERA_INVALID && !f.prepared);
    f.fail = 1;
    CHECK(!mm_scene_camera_journal(0, 2, &j) && f.prepared == 1 && f.applied == 1 && !f.published);
    f.fail = 0;
    CHECK(mm_scene_camera_journal(0, 2, &j) == 1 && f.published == 1);
    CHECK(f.key == MM_SCENE_OPENING_CAMERA_FRAME && mm_scene_camera_frame(-7, f.key) == -7 && f.camera == 2);
    CHECK(mm_scene_camera_store(-5, f.key, 2, &s) && f.opened == 1 && f.stored == 1 && f.dropped == 1);
    CHECK(f.count == 4 && f.kind[0] == MM_SCENE_PAUSE && f.kind[1] == MM_SCENE_PLAY_SOUND &&
          f.kind[2] == MM_SCENE_CHANGE_CAMERA && f.at[2] == -5 && f.at[3] == 13);
    CHECK(mm_scene_camera_store(-5, 13, 1, &s) && f.dropped == 1 && f.camera == 1);
}
int main(void)
{
    test_pause();
    test_camera();
    test_camera_journal();
    test_background();
    test_public();
    test_undo();
    puts("C89 Scene edit checks passed");
    return 0;
}
