#include "scene_sound_fixture.h"
#include "mm/actor_owner.h"
#include "mm/frame_sound.h"
#include "mm/movie_undo.h"
#include "mm/scene_sound_edit.h"
#include "mm/movie_save.h"
#include "chunk_seed_fixture.h"
typedef struct Undo
{
    MMSceneSoundUndo state;
    int refs;
} Undo;
typedef struct Editor
{
    Fixture base; /* Packet fixture context is the initial member. */
    MMSceneOwner owner;
    MMMovieSaveState save_state;
    MMSceneSoundEditServices s;
    MMMovieUndoRuntimeServices us;
    MMMovieUndoContext undo_position;
    MMMovieScenes scenes;
    MMFrameSoundQueue sounds;
    MMFrameSoundRequest pending;
    MMSceneTrack *frames;
    ChunkIndexFixture archive;
    MMTagServices movie_tags;
    int indicator, indicators, actor_calls;
    const MMActorOwner *last_actor;
    MMTag tags[3];
    Undo *active;
    int alloc_calls, fail_at, grow_attempts, fail_grow, grow_failures, relocate_at, relocations;
    int fail_child, fail_new_undo, fail_commit;
    int undo_live, commits, clears, issues[MM_SCENE_SOUND_UNDO_MISSING + 1], event_plays, child_changes_frame;
    int background_overflows;
    int input_resolve_fail, input_fetch_fail, input_mutate, packet_fetch_fail, closes, releases;
    int input_graph_changed, input_refs;
    MMSoundQuery *query_during_packet_release;
    int fail_switch, flushes, queue_plays, switched, seeks, edit_binds, in_undo, played_cue, history_notices;
    void *caption_member;
} Editor;
static void *edit_allocate(void *p, MMI32 bytes)
{
    Editor *e = (Editor *)p;
    void *out;
    e->base.fail = ++e->alloc_calls == e->fail_at;
    out = allocate(p, bytes);
    e->base.fail = 0;
    if (out && e->alloc_calls == e->relocate_at)
    {
        MMCollectionStorage *storage = &e->frames->storage;
        CHECK(storage->buffers[0].data);
        CHECK(mm_storage_resize_exact(storage, 0, storage->buffers[0].capacity + 32, MM_STORAGE_NORMAL) ==
              MM_STORAGE_OK);
        ++e->relocations;
    }
    return out;
}
static void close_tag(void *p, MMSceneSoundTag *r)
{
    Editor *e = (Editor *)p;
    ++e->closes;
    if (!r->tag.sid && r->tag.cache)
    {
        CHECK(e->base.refs[r->tag.number] > 0);
        --e->base.refs[r->tag.number];
        r->tag.cache = NULL;
    }
}
static void release_packet(void *p, MMSceneSound *packet)
{
    Editor *e = (Editor *)p;
    int i;
    CHECK(packet);
    if (e->query_during_packet_release)
    {
        CHECK(e->query_during_packet_release->tags.count == (MMU32)packet->ctagc);
        CHECK(e->query_during_packet_release->volume == packet->vlm);
        CHECK(e->query_during_packet_release->loop == 1);
        e->query_during_packet_release = NULL;
    }
    ++e->releases;
    for (i = 0; i < packet->ctagc; ++i)
        close_tag(e, at(packet, i));
    raw_free(&e->base, packet);
}
static void *resource(Editor *e, MMU32 number)
{
    CHECK(number > 0 && number <= 3);
    ++e->base.resources;
    return e->base.input + number - 1;
}
static int packet_resolve(void *p, MMSceneSoundTag *record)
{
    (void)p;
    (void)record;
    return 1;
}
static void *packet_fetch(void *p, const MMSceneSoundTag *r)
{
    Editor *e = (Editor *)p;
    return e->packet_fetch_fail == (int)r->tag.number ? NULL : resource(e, r->tag.number);
}
static void *resize_track(void *p, void *data, MMU32 old_bytes, MMU32 bytes, int priority)
{
    Editor *e = (Editor *)p;
    void *copy;
    (void)priority;
    if (++e->grow_attempts == e->fail_grow)
    {
        ++e->grow_failures;
        return NULL;
    }
    copy = malloc((size_t)bytes);
    CHECK(copy);
    if (data)
        memcpy(copy, data, old_bytes < bytes ? old_bytes : bytes);
    free(data);
    return copy;
}
static void release_track(void *p, void *data, MMU32 bytes)
{
    (void)p;
    (void)bytes;
    free(data);
}
static void *allocate_records(void *p, MMI32 bytes)
{
    void *out = edit_allocate(p, bytes);
    if (out)
        memset(out, 0, (size_t)bytes);
    return out;
}
static void free_raw(void *p, void *value)
{
    raw_free(&((Editor *)p)->base, value);
}
static void read_movie(void *p, MMMovieSoundState *state)
{
    Editor *e = p;
    if (e->child_changes_frame)
        e->owner.data.currentFrame = 7;
    /* Exercise a changed or removed link after packet installation. */
    if (e->save_state.autosaveDirty && !e->input_graph_changed && (e->input_resolve_fail || e->input_mutate))
    {
        const MMChunkEdit edit = fixture_chunk_edit(&e->archive);
        const MMChunkChild link = {MM_SOUND_CHUNK, 1, 1};
        CHECK(mm_chunk_unlink(&edit, MM_SOUND_SCENE, 20, &link) == MM_CHUNK_OK);
        if (e->input_mutate)
            fixture_chunk_seed_link(&e->archive, MM_SOUND_SCENE, 20, MM_SOUND_CHUNK, 3, 1);
        e->input_graph_changed = 1;
    }
    state->cache = &e->base;
    state->movie = 10;
    state->scene = e->fail_child ? 99 : 0;
}
static MMChunkEdit edit_archive(void *p)
{
    return fixture_chunk_edit(&((Editor *)p)->archive);
}
static void retain_input(void *p) { ++((Editor *)p)->input_refs; }
static void release_input(void *p) { CHECK(--((Editor *)p)->input_refs >= 0); }
static MMMovieSoundServices movie_sound(void *p)
{
    Editor *e = p;
    MMMovieSoundServices s = {0};
    s.context = e;
    s.read = read_movie;
    s.tags = &e->movie_tags;
    s.edit = edit_archive;
    return s;
}
static MMU32 unused_child(void *p)
{
    (void)p;
    return 0xccccccccU;
}
static void *fetch_input(void *p, const MMTag *tag)
{
    Editor *e = (Editor *)p;
    int index = (int)(tag - e->tags);
    return e->input_fetch_fail == index + 1 ? NULL : resource(e, tag->number);
}
static const MMActorOwner *actor_owner(void *p, void *actor)
{
    Editor *e = (Editor *)p;
    ++e->actor_calls;
    e->last_actor = actor;
    return e->last_actor;
}
static void indicator(void *p, int value)
{
    Editor *e = (Editor *)p;
    e->indicator = value;
    ++e->indicators;
}
static void indicator_notice(void *p, int notice, int value)
{
    CHECK(notice == MM_SCENE_SOUND_INDICATOR);
    indicator(p, value);
}
static void diagnostic(void *p, int issue)
{
    Editor *e = (Editor *)p;
    CHECK(issue >= 0 && issue <= MM_SCENE_SOUND_UNDO_MISSING);
    ++e->issues[issue];
}
static void undo_release(void *p, void *value)
{
    Editor *e = (Editor *)p;
    Undo *u = (Undo *)value;
    CHECK(u->refs > 0);
    if (!--u->refs)
    {
        mm_scene_sound_undo_dispose(&u->state, &e->s.values);
        --e->undo_live;
        free(u);
    }
}
static void *new_undo(void *p)
{
    Editor *e = (Editor *)p;
    Undo *u;
    if (e->fail_new_undo)
        return NULL;
    u = (Undo *)calloc(1, sizeof(*u));
    CHECK(u);
    u->refs = 1;
    ++e->undo_live;
    return u;
}
static MMSceneSoundUndo *undo_state(void *p, void *u)
{
    (void)p;
    return &((Undo *)u)->state;
}
static int commit_undo(void *p, void *u)
{
    Editor *e = (Editor *)p;
    ++e->commits;
    if (e->fail_commit)
        return 0;
    if (e->active)
        undo_release(e, e->active);
    e->active = (Undo *)u;
    ++e->active->refs;
    return 1;
}
static void clear_undo(void *p)
{
    Editor *e = (Editor *)p;
    Undo *u = e->active;
    ++e->clears;
    e->active = NULL;
    if (u)
        undo_release(e, u);
}
static void packet_free(void *p, void *value)
{
    free_raw(p, value);
}
static void *event_duplicate(void *p, void *value)
{
    Editor *e = (Editor *)p;
    return mm_scene_sound_duplicate((MMSceneSound *)value, &e->base.s);
}
static void event_play(void *p, MMSceneSound *packet, MMU32 start)
{
    Editor *e = (Editor *)p;
    ++e->event_plays;
    e->base.packet = packet;
    mm_scene_sound_play(packet, start, &e->base.s);
    if (e->in_undo && !e->sounds.count)
    {
        CHECK(e->edit_binds && !e->played_cue);
        e->pending.style = packet->sty;
        e->sounds.count = 1;
    }
}
static void playback_issue(void *p, int issue)
{
    Editor *e = p;
    CHECK(issue == MM_SCENE_EVENT_SOUND_OFFSET_OVERFLOW);
    ++e->background_overflows;
}
static int refuse_switch(void *p)
{
    Editor *e = p;
    CHECK(e->fail_switch);
    return 0;
}
static int caption_seek_failure(void *caption, MMTextBoxRuntimeApply apply, void *context)
{
    Editor *e = caption;
    (void)apply;
    CHECK(*(const MMI32 *)context == e->owner.data.currentFrame);
    CHECK(e->owner.runtime.publication.phase == MM_MOVIE_FRAME_PREPARED && !e->flushes);
    return -2;
}
static int idle(void *p)
{
    (void)p;
    return 0;
}
static void seek_notice(void *p, int kind, int value)
{
    (void)p;
    (void)kind;
    (void)value;
}
static void bind_undo_runtime(void *p, MMSceneRuntimeServices *out)
{
    Editor *e = p;
    MMSceneRuntimeServices runtime = {0};
    ++e->seeks;
    CHECK(e->switched == e->seeks && !e->fail_switch);
    runtime.context = e;
    runtime.events = e->s.events;
    runtime.events.with_caption = caption_seek_failure;
    runtime.playing = runtime.recording = idle;
    runtime.notice = seek_notice;
    *out = runtime;
}
static void release_cue(void *p)
{
    Editor *e = p;
    CHECK(!e->sounds.count);
    if (e->in_undo)
    {
        CHECK(e->owner.runtime.publication.phase == MM_MOVIE_FRAME_COMMITTED);
        if (e->pending.style < 0)
            ++e->flushes;
        else
            CHECK(e->played_cue);
    }
}
static void begin_queue(void *p)
{
    Editor *e = p;
    CHECK(e->sounds.count == 1 && e->pending.style >= 0 && !e->played_cue);
}
static void play_cue(void *p, const MMFrameSoundRequest *cue)
{
    Editor *e = p;
    CHECK(cue->sound == e && cue->style == e->pending.style && cue->style >= 0 && !e->played_cue);
    e->played_cue = 1;
    ++e->queue_plays;
}
static void end_queue(void *p)
{
    Editor *e = p;
    CHECK(e->played_cue && !e->sounds.count);
    e->played_cue = 0;
}
static void bind_undo_edit(void *p, MMSceneEditServices *out)
{
    Editor *e = p;
    CHECK(e->flushes == e->seeks && e->owner.runtime.publication.phase == MM_MOVIE_FRAME_COMMITTED);
    ++e->edit_binds;
    memset(out, 0, sizeof(*out));
    out->sound = e->s;
}
static void history_notice(void *p, int mode)
{
    Editor *e = p;
    CHECK(mode == MM_MOVIE_UNDO_DISABLED && !e->active && e->clears);
    ++e->history_notices;
}
static void bind_history(void *p, MMMovieUndoServices *out)
{
    MMMovieUndoServices history = {0};
    history.context = p;
    history.clear = clear_undo;
    history.notify = history_notice;
    *out = history;
}
static MMFrameSoundQueue *sound_queue(void *p)
{
    return &((Editor *)p)->sounds;
}
static int with_scenes(void *p, MMMovieSceneOperation apply, void *record)
{
    Editor *e = p;
    MMMovieSceneServices s = {0};
    int result;
    ++e->switched;
    CHECK(!e->sounds.count);
    e->pending.style = -1;
    e->sounds.count = 1;
    e->scenes.index = e->fail_switch ? 1 : 0;
    s.context = e;
    s.state = &e->scenes;
    s.autosave = refuse_switch;
    s.bind_runtime = bind_undo_runtime;
    s.bind_edit = bind_undo_edit;
    e->in_undo = 1;
    result = apply(record, &s);
    e->in_undo = 0;
    return result;
}
static void editor_init(Editor *e)
{
    int i;
    MMSceneSoundEditServices *s;
    MMSceneEventServices *v;
    MMStorageAllocator allocator = {NULL, resize_track, release_track};
    memset(e, 0, sizeof(*e));
    init(&e->base);
    e->base.s.allocate = edit_allocate;
    e->base.s.resolve = packet_resolve;
    e->base.s.fetch = packet_fetch;
    allocator.context = e;
    CHECK(mm_scene_owner_init(&e->owner, NULL, 1, &allocator));
    mm_scene_owner_set_movie(&e->owner, e, &e->save_state);
    e->frames = &e->owner.tracks[MM_SCENE_FRAMES];
    e->frames->storage.min_grow[0] = e->frames->storage.min_grow[1] = 0;
    e->owner.data.firstFrame = e->owner.data.currentFrame = 1;
    e->owner.data.lastFrame = 10;
    for (i = 0; i < 3; ++i)
        e->tags[i] = e->base.input[i].tag;
    e->input_refs = 2;
    e->movie_tags.retain = retain_input;
    e->movie_tags.release = release_input;
    fixture_chunk_seed_link(&e->archive, MM_SOUND_MOVIE, 10, MM_SOUND_SCENE, 20, 0);
    fixture_chunk_seed_link(&e->archive, MM_SOUND_SCENE, 20, MM_SOUND_CHUNK, 7, 0);
    fixture_chunk_seed_link(&e->archive, MM_SOUND_SCENE, 20, MM_SOUND_CHUNK, 8, 2);
    fixture_chunk_add(&e->archive, MM_SOUND_CHUNK, 1);
    fixture_chunk_add(&e->archive, MM_SOUND_CHUNK, 3);
    s = &e->s;
    s->context = e;
    s->values.context = e;
    s->values.packets = e->base.s;
    s->values.release = release_packet;
    s->allocate_records = allocate_records;
    s->free_raw = free_raw;
    s->movie_sound = movie_sound;
    s->unused_child = unused_child;
    s->fetch_input = fetch_input;
    s->sound_frame = indicator;
    s->new_undo = new_undo;
    s->undo_state = undo_state;
    s->commit_undo = commit_undo;
    s->release_undo = undo_release;
    s->clear_undo = clear_undo;
    s->diagnostic = diagnostic;
    v = &s->events;
    v->context = e;
    v->owner = &e->owner;
    v->actor_owner = actor_owner;
    v->duplicate_sound = event_duplicate;
    v->play_sound = event_play;
    v->diagnostic = playback_issue;
    v->owners.context = e;
    v->owners.sound.context = e;
    v->owners.sound.close = close_tag;
    v->owners.sound.free = packet_free;
    e->undo_position.movie = e;
    e->scenes.open = e;
    e->pending.sound = e;
    e->sounds.release = release_cue;
    e->sounds.storage.buffers[0].data = (unsigned char *)&e->pending;
    e->sounds.storage.buffers[0].capacity = sizeof(e->pending);
    e->sounds.duration = MM_FRAME_SOUND_LONG;
    e->sounds.output.context = e;
    e->sounds.output.begin = begin_queue;
    e->sounds.output.play = play_cue;
    e->sounds.output.end = end_queue;
    e->us.with_scenes = with_scenes;
    e->us.bind_history = bind_history;
    e->us.sound_queue = sound_queue;
}
static MMSceneTrackEvent frame_row(const Editor *e, int index)
{
    MMSceneTrackEvent row;
    CHECK(mm_scene_track_get(e->frames, index, &row));
    return row;
}
static MMSceneSound *frame_packet(Editor *e, int index)
{
    CHECK(frame_row(e, index).kind == MM_SCENE_PLAY_SOUND);
    return (MMSceneSound *)mm_scene_track_payload(e->frames, index, NULL);
}
static void seed_at(Editor *e, int style, MMI32 frame)
{
    MMSceneTrackEvent event;
    MMSceneSound *p = make(&e->base, 1);
    event.frame = frame;
    event.kind = MM_SCENE_PLAY_SOUND;
    p->sty = style;
    p->fLoop = 0;
    if (frame <= e->owner.data.currentFrame)
        ++e->owner.runtime.next_event;
    CHECK(mm_scene_track_insert(e->frames, e->frames->rows.count, mm_scene_sound_size(1), p, &event));
    if (style == 4)
    {
        e->owner.owned[MM_SCENE_BACKGROUND_SOUND] = mm_scene_sound_duplicate(p, &e->base.s);
        e->owner.runtime.background_frame = frame;
    }
    raw_free(&e->base, p);
    e->alloc_calls = e->base.used = e->base.plays = 0;
}
static void seed(Editor *e, int style)
{
    seed_at(e, style, 1);
}
static void editor_clean(Editor *e)
{
    mm_frame_sound_queue_clear(&e->sounds);
    clear_undo(e);
    mm_scene_owner_drop(&e->owner, MM_SCENE_BACKGROUND_SOUND, &e->s.events.owners);
    while (e->frames->rows.count)
        CHECK(mm_scene_owner_erase_frame(&e->owner, e->frames->rows.count - 1, &e->s.events.owners));
    mm_scene_track_dispose(e->frames);
    CHECK(!e->undo_live);
    clean(&e->base);
}
static void additions(void)
{
    Editor e;
    MMSceneSound *p;
    MMSceneSoundTag tag;
    int failure;
    editor_init(&e);
    CHECK(mm_scene_sound_add(0, 0, 83, 2, 3, e.tags, &e.s));
    p = frame_packet(&e, 0);
    CHECK(p->ctagc == 3 && p->vlm == 83 && e.base.plays == 3 && e.save_state.autosaveDirty && e.owner.runtime.next_event == 1);
    CHECK(e.base.refs[1] == 1 && e.base.refs[3] == 1 && !e.base.starts[1] && !e.base.queues[1] && e.base.queues[2]);
    e.relocate_at = e.alloc_calls + 1;
    CHECK(mm_scene_sound_add(0, 1, 29, 2, 1, e.tags, &e.s));
    CHECK(e.relocations == 1);
    p = frame_packet(&e, 0);
    CHECK(p->ctagc == 4 && p->vlm == 83 && e.base.volumes[1] == 29 && e.base.refs[1] == 2 && e.owner.runtime.next_event == 1);
    CHECK(mm_scene_sound_add(1, 0, 56, 2, 1, e.tags, &e.s));
    p = frame_packet(&e, 0);
    CHECK(p->ctagc == 1 && p->fLoop == 1 && e.base.refs[1] == 1 && !e.base.refs[3]);
    editor_clean(&e);
    for (failure = 1; failure <= 2; ++failure)
    {
        editor_init(&e);
        seed(&e, 2);
        e.fail_at = failure;
        CHECK(!mm_scene_sound_add(0, 0, 70, 2, 1, e.tags, &e.s));
        CHECK(e.frames->rows.count == 1 && e.base.refs[1] == 1 && !e.save_state.autosaveDirty);
        editor_clean(&e);
        editor_init(&e);
        seed(&e, 2);
        e.fail_at = failure;
        CHECK(!mm_scene_sound_add(0, 1, 70, 2, 1, e.tags, &e.s));
        CHECK(e.frames->rows.count == 1 && e.base.refs[1] == 1 && !e.save_state.autosaveDirty);
        editor_clean(&e);
    }
    editor_init(&e);
    seed(&e, 2);
    e.fail_grow = e.grow_attempts + 1;
    CHECK(!mm_scene_sound_add(0, 1, 70, 2, 1, e.tags, &e.s));
    CHECK(e.grow_failures && e.base.refs[1] == 1 && e.base.live == 0 && frame_packet(&e, 0)->ctagc == 1);
    editor_clean(&e);
    for (failure = 1; failure <= 2; ++failure)
    {
        editor_init(&e);
        seed(&e, 2);
        e.fail_grow = e.grow_attempts + failure;
        CHECK(!mm_scene_sound_add(0, 0, 70, 2, 1, e.tags, &e.s));
        CHECK(e.grow_failures == 1 && e.save_state.autosaveDirty && e.base.refs[1] == 1 && e.owner.runtime.next_event == 1);
        CHECK(e.frames->rows.count == 1 && frame_packet(&e, 0)->vlm == 80);
        editor_clean(&e);
    }
    editor_init(&e);
    seed(&e, 2);
    e.fail_child = 1;
    CHECK(!mm_scene_sound_add(0, 0, 70, 2, 1, e.tags, &e.s));
    CHECK(!e.save_state.autosaveDirty && e.base.refs[1] == 1);
    CHECK(!mm_scene_sound_add(0, 1, 70, 2, 1, e.tags, &e.s));
    CHECK(e.base.refs[1] == 1 && !e.base.live);
    editor_clean(&e);
    editor_init(&e);
    e.input_resolve_fail = 1;
    e.input_fetch_fail = 2;
    CHECK(mm_scene_sound_add(0, 0, 30, 2, 3, e.tags, &e.s));
    CHECK(e.base.plays == 1 && e.base.queues[3] && !e.base.starts[3]);
    editor_clean(&e);
    editor_init(&e);
    e.input_mutate = 1;
    CHECK(mm_scene_sound_add(0, 0, 30, 2, 1, e.tags, &e.s));
    mm_scene_sound_get_tag(frame_packet(&e, 0), 0, &tag);
    CHECK(e.tags[0].number == 3 && tag.tag.number == 1 && tag.child == 1 && e.base.volumes[3] == 30 &&
          e.input_refs == 2);
    editor_clean(&e);
    editor_init(&e);
    e.child_changes_frame = 1;
    CHECK(mm_scene_sound_add(0, 0, 30, 4, 1, e.tags, &e.s));
    CHECK(frame_row(&e, 0).frame == 1 && e.owner.runtime.background_frame == 1 && e.owner.data.currentFrame == 7);
    editor_clean(&e);
    editor_init(&e);
    e.fail_at = 3; /* MIDI cache duplicate fails after array+packet allocation. */
    CHECK(mm_scene_sound_add(0, 0, 30, 4, 1, e.tags, &e.s));
    CHECK(e.frames->rows.count == 1 && !e.owner.owned[MM_SCENE_BACKGROUND_SOUND] && e.indicator);
    editor_clean(&e);
    editor_init(&e);
    CHECK(!mm_scene_sound_add(0, 1, 30, 2, 3, e.tags, &e.s) && !e.alloc_calls);
    editor_clean(&e);
}
static void queries(void)
{
    Editor e;
    MMSceneSound *p;
    MMSoundQuery out = {0};
    MMTagServices tags = {0};
    MMStorageAllocator allocator = {NULL, resize_track, release_track};
    int found;
    editor_init(&e);
    tags.retain = retain_input;
    tags.release = release_input;
    allocator.context = &e;
    CHECK(mm_sound_tags_init(&out.tags, &allocator, &tags));
    p = (MMSceneSound *)&e;
    found = 1;
    CHECK(mm_scene_sound_get(2, &found, &p, &e.s) && !found && p == (MMSceneSound *)&e);
    out.volume = -17;
    out.loop = 7;
    CHECK(mm_scene_sound_query(2, &out, &e.s) && !out.tags.count && out.volume == -17 && out.loop == 7);
    seed(&e, 2);
    frame_packet(&e, 0)->fLoop = 0x01000000;
    e.query_during_packet_release = &out;
    CHECK(mm_scene_sound_query(2, &out, &e.s));
    CHECK(!e.query_during_packet_release && out.tags.count == 1 && out.volume == 80 && out.loop == 1);
    CHECK(mm_sound_tags_at(&out.tags, 0)->cache == &e.base && e.base.refs[1] == 1 && e.input_refs == 3);
    mm_sound_tags_dispose(&out.tags);
    CHECK(e.input_refs == 2);
    e.fail_at = e.alloc_calls + 1;
    p = (MMSceneSound *)&e;
    CHECK(!mm_scene_sound_get(2, &found, &p, &e.s) && !found && !p);
    e.fail_at = 0;
    e.fail_grow = e.grow_attempts + 1;
    out.tags.storage.min_grow[0] = 0; /* Fail the exact allocation without a speculative retry. */
    out.volume = -17;
    out.loop = 7;
    CHECK(!mm_scene_sound_query(2, &out, &e.s) && !out.tags.count && out.volume == -17 && out.loop == 7);
    CHECK(e.base.refs[1] == 1 && e.input_refs == 2 && e.grow_failures == 1);
    mm_sound_tags_dispose(&out.tags);
    editor_clean(&e);
}
static void indicators_and_restore(void)
{
    Editor e;
    MMActorOwner actors[3];
    MMSceneRuntimeServices runtime = {0};
    MMActorEvent sound_event = {0};
    MMActorEvent freeze_event = {0};
    MMActorSound sound = {0};
    const MMI32 frozen = 1;
    int i, missing;
    editor_init(&e);
    runtime.context = &e;
    runtime.events = e.s.events;
    runtime.notice = indicator_notice;
    memset(actors, 0, sizeof(actors));
    for (i = 0; i < 3; ++i)
        CHECK(mm_scene_member_append(&e.owner, MM_SCENE_ACTORS, &actors[i]));
    for (i = 0; i < 2; ++i)
    {
        actors[i].track.events = mm_actor_events_create(NULL, 0, 0);
        CHECK(actors[i].track.events);
    }
    freeze_event.aet = MM_ACTOR_FREEZE;
    freeze_event.nfrm = sound_event.nfrm = 1;
    sound_event.aet = MM_ACTOR_SOUND;
    sound.cel = -1;
    CHECK(mm_actor_events_insert(actors[0].track.events, 0, sizeof(sound), &sound, &sound_event));
    CHECK(mm_actor_events_insert(actors[1].track.events, 0, sizeof(frozen), &frozen, &freeze_event));
    CHECK(mm_actor_events_insert(actors[1].track.events, 1, sizeof(sound), &sound, &sound_event));
    actors[0].runtime.state.nextEvent = 1;
    actors[1].runtime.state.frame = 1;
    actors[1].runtime.state.nextEvent = 2;
    e.owner.runtime.disabled = 65535;
    mm_scene_refresh_sound_indicator(&runtime);
    CHECK(e.indicator && e.actor_calls == 2 && e.last_actor == &actors[1]);
    seed(&e, 4);
    e.actor_calls = 0;
    mm_scene_refresh_sound_indicator(&runtime);
    CHECK(e.indicator && !e.actor_calls);
    mm_scene_sound_volume(4, 45, &e.s);
    CHECK(frame_packet(&e, 0)->vlm == 45 &&
          ((MMSceneSound *)e.owner.owned[MM_SCENE_BACKGROUND_SOUND])->vlm == 80);
    mm_scene_sound_remove(4, &e.s);
    CHECK(!e.frames->rows.count && !e.owner.owned[MM_SCENE_BACKGROUND_SOUND] && e.indicator &&
          e.owner.runtime.background_frame == 1);
    e.actor_calls = 0;
    actors[1].runtime.state.nextEvent = 1;
    mm_scene_refresh_sound_indicator(&runtime);
    CHECK(!e.indicator && e.actor_calls == 3 && e.last_actor == &actors[2]);
    e.actor_calls = 0;
    actors[1].runtime.state.nextEvent = 2;
    mm_scene_member_move(&e.owner, MM_SCENE_ACTORS, 1, 0);
    mm_scene_refresh_sound_indicator(&runtime);
    CHECK(e.indicator && e.actor_calls == 1 && e.last_actor == &actors[1]);
    mm_scene_member_clear(&e.owner, MM_SCENE_ACTORS);
    mm_storage_dispose(&e.owner.members[MM_SCENE_ACTORS].storage);
    for (i = 0; i < 2; ++i)
        mm_actor_events_release(actors[i].track.events);
    editor_clean(&e);
    editor_init(&e);
    seed(&e, 2);
    e.owner.data.currentFrame = 2;
    missing = e.issues[MM_SCENE_SOUND_MISSING];
    mm_scene_sound_volume(2, 20, &e.s);
    CHECK(e.issues[MM_SCENE_SOUND_MISSING] == missing + 2 && frame_packet(&e, 0)->vlm == 80);
    mm_scene_sound_remove(2, &e.s);
    CHECK(e.frames->rows.count == 1 && e.issues[MM_SCENE_SOUND_STYLE_MISSING] == 1);
    editor_clean(&e);
    editor_init(&e);
    e.packet_fetch_fail = 2;
    CHECK(mm_scene_sound_restore(0, 0, 66, 2, 3, e.base.input, &e.s));
    CHECK(e.event_plays == 1 && e.base.plays == 1 && e.frames->rows.count == 1);
    CHECK(!mm_scene_sound_restore(0, 1, 66, 2, 1, e.base.input, &e.s) &&
          e.issues[MM_SCENE_SOUND_QUEUE_RESTORE] == 1);
    e.owner.runtime.disabled |= 1;
    CHECK(mm_scene_sound_restore(0, 0, 20, 4, 1, e.base.input, &e.s));
    CHECK(e.owner.owned[MM_SCENE_BACKGROUND_SOUND]);
    editor_clean(&e);
}
static void listener_levels(void)
{
    const MMSoundLevelEdit edits[] = {{2, 24576, 0, 0}, {4, -1, 0, 1}};
    const MMSoundLevelEdit repeated[] = {{2, 24576, 0, 0}, {2, -1, 0, 1}};
    Editor e;
    editor_init(&e);
    seed(&e, 2);
    CHECK(!mm_scene_sound_apply_levels(edits, 2, &e.s));
    CHECK(!mm_scene_sound_apply_levels(repeated, 2, &e.s));
    CHECK(e.frames->rows.count == 1 && frame_packet(&e, 0)->vlm == 80 && !e.save_state.autosaveDirty && !e.indicators);
    seed(&e, 4);
    CHECK(mm_scene_sound_apply_levels(edits, 2, &e.s));
    CHECK(e.frames->rows.count == 1 && e.owner.runtime.next_event == 1 && frame_packet(&e, 0)->vlm == 24576);
    CHECK(!e.owner.owned[MM_SCENE_BACKGROUND_SOUND] && e.save_state.autosaveDirty && e.indicators == 1 && e.indicator);
    CHECK(!e.alloc_calls);
    editor_clean(&e);
}

static void transactions(void)
{
    Editor e;
    int failure;
    for (failure = 1; failure <= 4; ++failure)
    {
        editor_init(&e);
        seed(&e, 2);
        e.fail_at = failure;
        CHECK(!mm_scene_sound_add_undo(0, 0, 60, 2, e.tags, &e.s));
        CHECK(e.base.refs[1] == 1 && !e.undo_live && e.frames->rows.count == 1);
        CHECK(e.clears == (failure > 2));
        editor_clean(&e);
    }
    editor_init(&e);
    seed(&e, 2);
    e.fail_new_undo = 1;
    CHECK(!mm_scene_sound_add_undo(0, 0, 60, 2, e.tags, &e.s) && !e.undo_live && !e.commits);
    editor_clean(&e);
    editor_init(&e);
    seed(&e, 2);
    e.fail_commit = 1;
    CHECK(!mm_scene_sound_add_undo(0, 0, 60, 2, e.tags, &e.s) && !e.undo_live && !e.clears &&
          frame_packet(&e, 0)->vlm == 80);
    editor_clean(&e);
    editor_init(&e);
    CHECK(mm_scene_sound_add_undo(0, 0, 60, 2, e.tags, &e.s));
    CHECK(e.active && !e.active->state.sound && e.active->state.style == 2);
    editor_clean(&e);
    editor_init(&e);
    seed(&e, 2);
    e.owner.data.currentFrame = 2;
    CHECK(mm_scene_sound_add(0, 0, 60, 2, 1, e.tags, &e.s));
    CHECK(e.frames->rows.count == 2);
    CHECK(mm_scene_sound_remove_undo(2, &e.s) && e.frames->rows.count == 1 && e.active->state.sound && frame_row(&e, 0).frame == 1);
    editor_clean(&e);
    editor_init(&e);
    CHECK(!mm_scene_sound_remove_undo(2, &e.s) && !e.undo_live && !e.commits);
    editor_clean(&e);
    for (failure = 1; failure <= 2; ++failure)
    {
        editor_init(&e);
        seed(&e, 2);
        e.fail_at = failure;
        CHECK(!mm_scene_sound_remove_undo(2, &e.s) && !e.undo_live && e.frames->rows.count == 1 && e.base.refs[1] == 1);
        editor_clean(&e);
    }
}
static int swap_at(Editor *e, Undo *u, MMI32 frame)
{
    e->undo_position.frame = frame;
    return mm_scene_sound_undo_swap(&u->state, &e->undo_position, &e->us);
}
static void swaps(void)
{
    Editor e;
    Undo *u;
    MMSceneSound *p;
    int i, mode;
    editor_init(&e);
    seed_at(&e, 2, 5);
    u = (Undo *)new_undo(&e);
    u->state.style = 2;
    e.active = u;
    for (i = 0; i < 4; ++i)
    {
        CHECK(swap_at(&e, u, 5));
        CHECK(e.owner.data.currentFrame == 5);
        CHECK((e.frames->rows.count == 0) == (u->state.sound != NULL));
        if (!e.frames->rows.count)
            e.owner.data.currentFrame = 7;
        else
            CHECK(frame_row(&e, 0).frame == 5);
    }
    CHECK(e.queue_plays == 2 && e.flushes == 4 && !e.sounds.count);
    editor_clean(&e);
    editor_init(&e);
    seed(&e, 2);
    u = (Undo *)new_undo(&e);
    e.active = u;
    CHECK(mm_scene_sound_undo_set(&u->state, frame_packet(&e, 0), &e.s.values));
    frame_packet(&e, 0)->vlm = 31;
    CHECK(swap_at(&e, u, 1));
    CHECK(frame_packet(&e, 0)->vlm == 80 && u->state.sound->vlm == 31);
    CHECK(swap_at(&e, u, 1));
    CHECK(frame_packet(&e, 0)->vlm == 31 && u->state.sound->vlm == 80);
    editor_clean(&e);
    for (mode = 0; mode < 5; ++mode)
    {
        editor_init(&e);
        seed_at(&e, 2, 5);
        u = (Undo *)new_undo(&e);
        e.active = u;
        u->state.style = 2;
        e.fail_switch = mode == 0;
        if (mode == 1)
        {
            e.caption_member = &e;
            e.owner.members[MM_SCENE_TEXTS].count = 1;
            e.owner.members[MM_SCENE_TEXTS].storage.buffers[0].data = (unsigned char *)&e.caption_member;
        }
        if (mode == 2)
            e.fail_at = e.alloc_calls + 1;
        if (mode == 3)
        {
            CHECK(mm_scene_sound_undo_set(&u->state, frame_packet(&e, 0), &e.s.values));
            e.fail_at = e.alloc_calls + 2; /* The current clone succeeds, then restore allocation fails. */
        }
        if (mode == 4)
        {
            e.alloc_calls = 0;
            e.fail_at = 2;
        } /* current clone succeeds, saved clone fails */
        CHECK(!swap_at(&e, u, 5)); /* History clear destroys u. */
        CHECK(!e.active && !e.undo_live && e.clears == 1 && e.history_notices == 1 && !e.queue_plays);
        CHECK(e.flushes == (mode >= 2) && e.seeks == (mode != 0));
        CHECK(e.sounds.count == (mode < 2));
        CHECK(e.owner.data.currentFrame == (mode == 0 ? 1 : 5));
        if (mode == 1)
            CHECK(e.owner.runtime.publication.phase == MM_MOVIE_FRAME_PARTIAL && !e.edit_binds && e.event_plays == 1);
        CHECK(e.frames->rows.count == (mode == 3 ? 0 : 1));
        editor_clean(&e);
    }
    editor_init(&e);
    u = (Undo *)new_undo(&e);
    e.active = u;
    u->state.style = 2;
    CHECK(!swap_at(&e, u, 1) && e.active && !e.clears && !e.history_notices &&
          e.issues[MM_SCENE_SOUND_UNDO_MISSING] == 1 && !e.sounds.count);
    editor_clean(&e);
    editor_init(&e);
    seed(&e, 2);
    u = (Undo *)new_undo(&e);
    e.active = u;
    CHECK(mm_scene_sound_undo_set(&u->state, frame_packet(&e, 0), &e.s.values));
    p = u->state.sound;
    e.fail_at = e.alloc_calls + 1;
    CHECK(!mm_scene_sound_undo_set(&u->state, frame_packet(&e, 0), &e.s.values) && u->state.sound == p);
    editor_clean(&e);
}
static void background(void)
{
    Editor e;
    int overflow;
    MMU32 offset;
    editor_init(&e);
    mm_scene_sound_background_play(&e.s.events);
    CHECK(!e.base.plays);
    seed(&e, 4);
    e.owner.data.currentFrame = 3;
    mm_scene_sound_background_play(&e.s.events);
    CHECK(e.base.starts[1] == 333);
    CHECK(mm_scene_sound_background_offset(2, 1, &overflow) == 166 && !overflow);
    CHECK(mm_scene_sound_background_offset(1, 2, &overflow) == (MMU32)(0U - 166U) && !overflow);
    offset = mm_scene_sound_background_offset(2147483647, 0, &overflow);
    CHECK(overflow && offset == 1431655598U);
    CHECK(mm_scene_sound_background_offset((-2147483647 - 1), 2147483647, &overflow) == 166 && !overflow);
    e.owner.data.currentFrame = 2147483647;
    e.owner.runtime.background_frame = 0;
    mm_scene_sound_background_play(&e.s.events);
    CHECK(e.background_overflows == 1 && e.base.starts[1] == offset);
    editor_clean(&e);
}
int main(void)
{
    Fixture f;
    MMSceneSound *p;
    init(&f);
    p = make(&f, 1);
    drop(&f, p);
    clean(&f);
    additions();
    queries();
    indicators_and_restore();
    listener_levels();
    transactions();
    swaps();
    background();
    puts("C89 Scene sound editing/undo: event commits, reference rollback, queries, preview, swaps and clocks passed.");
    return 0;
}
