#include "mm/actor_sound.h"
#include "mm/frame_sound.h"
#include "engine_sound_lookup_fixture.h"
#include "chunk_seed_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void check(int ok, int line)
{
    if (!ok) { fprintf(stderr, "actor sound failed at %d\n", line); exit(1); }
}
#define CHECK(x) check((x), __LINE__)
enum { COUNT = 1, RESOLVE, FETCH, DIAGNOSTIC, CUE };
typedef struct Allocator { int fail, live; } Allocator;
typedef struct CacheProbe { struct Host *host; int references; } CacheProbe;
typedef struct Host
{
    int log[128], calls, count, bad_count, missing, bad_resolve, bad_cue;
    SoundLookupFixture resources;
    ChunkIndexFixture archive;
    CacheProbe old, current;
    MMTagServices tags;
    MMFrameSoundQueue queue;
    MMStorageAllocator queue_memory;
    Allocator allocation;
    MMActorEventTable *events;
    MMActorSounds *moving_list;
    void *stale[4];
    int moves, move_resolve, move_lookup, move_queue;
    MMActorSound saved;
} Host;
static void log_call(Host *h, int op) { CHECK(h->calls < 128); h->log[h->calls++] = op; }
static int cel_count(void *p, MMI32 action, MMI32 *count)
{
    Host *h = (Host *)p;
    CHECK(action == 4); log_call(h, COUNT); *count = h->count; return !h->bad_count;
}
static void move_motion(Host *h)
{
    MMCollectionStorage *storage = &h->moving_list->storage;
    CHECK(mm_storage_resize_exact(storage, 0, storage->buffers[0].capacity + 32,
                                  MM_STORAGE_NORMAL) == MM_STORAGE_OK);
}
static void read_movie(void *p, MMMovieSoundState *state)
{
    Host *h = p;
    log_call(h, RESOLVE);
    if (h->move_resolve)
    {
        h->move_resolve = 0;
        move_motion(h);
    }
    state->cache = &h->current;
    state->movie = 10;
    state->scene = h->bad_resolve ? 1 : 0;
}
static MMChunkEdit edit_movie(void *p)
{
    return fixture_chunk_edit(&((CacheProbe *)p)->host->archive);
}
static void retain_cache(void *p) { ++((CacheProbe *)p)->references; }
static void release_cache(void *p) { CHECK(--((CacheProbe *)p)->references >= 0); }
static MMMovieSoundServices movie_sound(void *p)
{
    Host *h = p;
    MMMovieSoundServices s = {0};
    s.context = p;
    s.read = read_movie;
    s.edit = edit_movie;
    s.tags = &h->tags;
    return s;
}
static MMResourceCache *resource_cache(void *p)
{
    CacheProbe *probe = p;
    CHECK(probe == &probe->host->current && probe->references == 1);
    return probe->host->resources.cache;
}
static void diagnostic(void *p) { log_call((Host *)p, DIAGNOSTIC); }
static int fetch(void *p, const MMTag *tag)
{
    (void)p;
    return tag->sid == 2;
}
static int locate(void *p, MMU32 type, MMU32 number, MMBlockFile *extent, int *packed)
{
    Host *h = ((SoundLookupFixture *)p)->context;
    MMActorSound stored;
    if (h->events)
    {
        CHECK(mm_actor_events_get_payload(h->events, 1, &stored));
        CHECK(stored.tag.number == number && (stored.tag.sid || stored.tag.cache == &h->current));
    }
    log_call(h, FETCH);
    if (h->move_lookup)
    {
        h->move_lookup = 0;
        move_motion(h);
    }
    return (int)number != h->missing && lookup_sound_locate(p, type, number, extent, packed);
}
static void describe(void *p, MMU32 number, MMSoundState *state)
{
    (void)p;
    state->resource.style = number % 1000 == 21 ? MM_SOUND_STYLE_EFFECT : MM_SOUND_STYLE_SPEECH;
}
static int cue(void *p, const MMActorSound *sound)
{
    Host *h = (Host *)p; log_call(h, CUE); h->saved = *sound;
    return (int)sound->tag.number != h->bad_cue;
}
static MMActorSoundServices services(Host *h)
{
    MMActorSoundServices s;
    memset(h, 0, sizeof(*h)); h->count = 4; h->missing = h->bad_cue = -1;
    h->current.host = h->old.host = h;
    h->tags.retain = retain_cache;
    h->tags.release = release_cache;
    fixture_chunk_seed_link(&h->archive, MM_SOUND_MOVIE, 10, MM_SOUND_SCENE, 20, 0);
    fixture_chunk_seed_link(&h->archive, MM_SOUND_SCENE, 20, MM_SOUND_CHUNK, 1021, 89);
    fixture_chunk_seed_link(&h->archive, MM_SOUND_SCENE, 20, MM_SOUND_CHUNK, 1022, 90);
    memset(&s, 0, sizeof(s)); s.context = h; s.cel_count = cel_count; s.movie_sound = movie_sound;
    s.resolution_failed = diagnostic; s.cue = cue;
    return s;
}
static MMActorSound sound(int cel, int style, int number)
{
    MMActorSound s;
    memset(&s, 0, sizeof(s)); s.cel = cel; s.style = style; s.tag.sid = 2;
    s.tag.type = MM_SOUND_TYPE; s.tag.number = number; s.child = 89; s.volume = 765; s.queue = -1; return s;
}
static MMActorEvent event(void)
{
    MMActorEvent e;
    memset(&e, 0, sizeof(e)); e.aet = MM_ACTOR_SOUND; e.nfrm = 17; return e;
}
static void expect(Host *h, const int *ops, int n)
{
    CHECK(h->calls == n && memcmp(h->log, ops, (size_t)n * sizeof(int)) == 0);
}
static void *resize(void *context, void *old, MMU32 old_bytes, MMU32 bytes, int pri)
{
    Allocator *a = (Allocator *)context; void *out;
    (void)old_bytes; (void)pri;
    if (a->fail) return NULL;
    out = realloc(old, bytes); if (out && !old) ++a->live; return out;
}
static void free_block(void *context, void *p, MMU32 bytes)
{
    Allocator *a = (Allocator *)context; (void)bytes; CHECK(a->live > 0); --a->live; free(p);
}
static void retain_sound(void *p) { mm_sound_owner_retain(p); }
static void release_sound(void *p) { mm_sound_owner_release(p); }
static void *resize_queue(void *p, void *old, MMU32 old_bytes, MMU32 bytes, int priority)
{
    Host *h = p;
    if (h->move_queue)
    {
        h->move_queue = 0;
        move_motion(h);
    }
    return resize(&h->allocation, old, old_bytes, bytes, priority);
}
static void release_queue(void *p, void *data, MMU32 bytes)
{
    free_block(&((Host *)p)->allocation, data, bytes);
}
static void start_playback(Host *h, MMActorSoundServices *s, int block_enqueue)
{
    h->queue_memory.context = h;
    h->queue_memory.resize = resize_queue;
    h->queue_memory.release = release_queue;
    mm_frame_sound_queue_prepare(&h->queue);
    CHECK(mm_frame_sound_queue_init(&h->queue, &h->queue_memory, retain_sound, release_sound, 0));
    if (block_enqueue)
    {
        CHECK(mm_storage_resize_exact(&h->queue.storage, 0, 0, MM_STORAGE_NORMAL) == MM_STORAGE_OK);
        h->allocation.fail = 1;
    }
    s->queue = &h->queue;
    s->actor = 97;
    s->lookup = lookup_sound_open(&h->resources, h, fetch, describe);
    s->lookup.tags.cache = resource_cache;
    h->resources.cache->services.locate = locate;
}
static void stop_playback(Host *h, int destroyed)
{
    mm_frame_sound_queue_dispose(&h->queue);
    CHECK(h->resources.destroyed == destroyed && !h->allocation.live);
    lookup_sound_close(&h->resources);
}
static void check_request(const Host *h, MMU32 index, int number, int loop, int queued, int priority)
{
    const MMFrameSoundRequest *request = mm_frame_sound_queue_at(&h->queue, index);
    CHECK(request && request->actor && request->object == 97 && request->volume == 765 && !request->offset);
    CHECK(request->style == (number % 1000 == 21 ? MM_SOUND_STYLE_EFFECT : MM_SOUND_STYLE_SPEECH));
    CHECK(request->queued == queued && request->loop == loop && request->priority == priority);
    CHECK(mm_sound_owner_references(request->sound) == 1 && mm_sound_owner_binding(request->sound)->number == (MMU32)number);
}
static void storage_tests(void)
{
    MMActorSounds a, b;
    MMActorMotionSound record;
    MMActorSound s;
    MMActorEvent e = event();
    MMStorageAllocator allocator;
    Allocator memory = {0, 0};
    unsigned i;
    allocator.context = &memory; allocator.resize = resize; allocator.release = free_block;
    CHECK(mm_actor_sounds_init(&a, &allocator) && mm_actor_sounds_init(&b, &allocator));
    memory.fail = 1; s = sound(2, 1, 21);
    CHECK(!mm_actor_sounds_insert(&a, &e, &s) && a.count == 0 && memory.live == 0);
    memory.fail = 0;
    for (i = 0; i < 32; ++i)
    {
        s = sound(2, (int)i, (int)i); CHECK(mm_actor_sounds_insert(&a, &e, &s));
        if (!i) CHECK(a.storage.buffers[0].capacity == 2 * sizeof(MMActorMotionSound));
    }
    memory.fail = 1; s = sound(3, 4, 19);
    CHECK(!mm_actor_sounds_insert(&a, &e, &s) && a.count == 32);
    s = sound(2, 4, 91); e.nfrm = 101;
    CHECK(mm_actor_sounds_insert(&a, &e, &s) && a.count == 32);
    CHECK(mm_actor_sounds_get(&a, 4, &record) && record.event.nfrm == 101 && record.sound.tag.number == 91);
    CHECK(!mm_actor_sounds_get(&a, 32, &record) && !mm_actor_sounds_delete(&a, 32));
    CHECK(!mm_actor_sounds_clone(&b, &a) && b.count == 0);
    memory.fail = 0; s = sound(1, 0, 99); CHECK(mm_actor_sounds_insert(&b, &e, &s));
    memory.fail = 1;
    CHECK(!mm_actor_sounds_clone(&b, &a) && b.count == 1);
    CHECK(mm_actor_sounds_get(&b, 0, &record) && record.sound.tag.number == 99);
    memory.fail = 0;
    CHECK(mm_actor_sounds_clone(&b, &a) && b.count == 32 && mm_actor_sounds_clone(&b, &b));
    CHECK(mm_actor_sounds_delete(&a, 0) && a.count == 31);
    CHECK(mm_actor_sounds_get(&a, 0, &record) && record.sound.style == 1);
    CHECK(mm_actor_sounds_get(&b, 0, &record) && record.sound.style == 0);
    s = sound(4, 80, 77); CHECK(mm_actor_sounds_insert(&a, &e, &s));
    CHECK(mm_actor_sounds_put(&a, 0, &record));
    CHECK(mm_actor_sounds_insert(&a, &((MMActorMotionSound *)a.storage.buffers[0].data)[0].event,
                                      &((MMActorMotionSound *)a.storage.buffers[0].data)[0].sound));
    mm_actor_sounds_clear(&a); CHECK(a.count == 0 && a.storage.buffers[0].capacity > 0);
    mm_actor_sounds_swap(&a, &b); CHECK(a.count == 32 && b.count == 0);
    CHECK(!mm_actor_sounds_reserve(&a, 0xffffffffUL) && a.count == 32);
    mm_actor_sounds_dispose(&a); mm_actor_sounds_dispose(&b);
    CHECK(memory.live == 0);
}
static void ordinary_tests(void)
{
    MMActorSounds list;
    MMActorEventTable *events = mm_actor_events_create(NULL, 0, 0);
    MMActorEvent e = event();
    MMActorSound s = sound(-1, 1, 21), stored;
    MMI32 step = 0;
    MMActorSoundServices callbacks;
    Host h;
    int imported, loop, failure, ok;
    const int direct[] = {FETCH};
    const int resolved[] = {RESOLVE, FETCH};
    const int bad_resolution[] = {RESOLVE, DIAGNOSTIC};
    CHECK(events && mm_actor_sounds_init(&list, NULL));
    e.aet = MM_ACTOR_STEP;
    CHECK(mm_actor_events_insert(events, 0, sizeof(step), &step, &e));
    e.aet = MM_ACTOR_SOUND;
    CHECK(mm_actor_events_insert(events, 1, sizeof(s), &s, &e));
    CHECK(mm_actor_events_insert(events, 2, sizeof(step), &step, &e));
    callbacks = services(&h);
    CHECK(!mm_actor_sound_event(&list, events, -1, &callbacks));
    CHECK(!mm_actor_sound_event(&list, events, 0, &callbacks));
    CHECK(!mm_actor_sound_event(&list, events, 2, &callbacks));
    CHECK(!mm_actor_sound_event(&list, events, 3, &callbacks) && h.calls == 0 && list.count == 0);
    for (imported = 0; imported < 2; ++imported)
        for (loop = -1; loop < 2; ++loop)
            for (failure = 0; failure < 4; ++failure)
            {
                callbacks = services(&h); s = sound(-1, 1, 21); s.loop = loop; s.tag.sid = imported ? 0 : 2;
                if (imported)
                {
                    s.tag.cache = &h.old;
                    h.old.references = 1;
                }
                h.events = events;
                CHECK(mm_actor_events_set_payload(events, 1, &s));
                if (failure == 1) h.bad_resolve = 1;
                if (failure == 2) h.missing = imported ? 1021 : 21;
                start_playback(&h, &callbacks, failure == 3);
                ok = mm_actor_sound_event(&list, events, 1, &callbacks);
                CHECK(ok == (failure == 0 || (failure == 1 && !imported)) && list.count == 0);
                if (imported && failure == 1) expect(&h, bad_resolution, 2);
                else expect(&h, imported ? resolved : direct, imported ? 2 : 1);
                CHECK(h.queue.count == (MMU32)ok);
                if (ok)
                    check_request(&h, 0, imported ? 1021 : 21, loop != 0, 1, loop ? 4 : 2);
                stop_playback(&h, ok || failure == 3);
                CHECK(mm_actor_events_get_payload(events, 1, &stored));
                if (imported && failure != 1)
                {
                    CHECK(!stored.tag.sid && stored.tag.number == 1021 && stored.tag.cache == &h.current);
                    CHECK(!h.old.references && h.current.references == 1);
                }
                else
                {
                    CHECK(stored.tag.sid == s.tag.sid && stored.tag.number == s.tag.number);
                    CHECK(stored.tag.cache == s.tag.cache && h.old.references == imported && !h.current.references);
                }
                mm_tag_close(&stored.tag, &h.tags);
                CHECK(!h.old.references && !h.current.references);
            }
    callbacks = services(&h); callbacks.cues_only = 1;
    callbacks.movie_sound = NULL;
    s = sound(-1, 1, 21); s.tag.sid = 0;
    CHECK(mm_actor_events_set_payload(events, 1, &s));
    CHECK(mm_actor_sound_event(&list, events, 1, &callbacks) && h.calls == 1 && h.log[0] == CUE && h.saved.tag.sid == 0);
    h.bad_cue = 21; CHECK(!mm_actor_sound_event(&list, events, 1, &callbacks));
    CHECK(mm_actor_events_get_payload(events, 1, &stored) && stored.tag.sid == 0 && stored.tag.number == 21);
    mm_actor_sounds_dispose(&list);
    mm_actor_events_release(events);
}
static void motion_tests(void)
{
    MMActorSounds list;
    MMActorEventTable *events = mm_actor_events_create(NULL, 0, 0);
    MMActorEvent e = event();
    MMActorSound s = sound(2, 1, 21), stored;
    MMActorMotionSound record;
    MMActorSoundServices callbacks;
    Host h;
    int failure, imported, ok;
    const int success[] = {COUNT, FETCH, FETCH};
    const int resolving[] = {COUNT, RESOLVE, FETCH, RESOLVE, FETCH};
    CHECK(events && mm_actor_events_insert(events, 0, sizeof(s), &s, &e));
    for (imported = 0; imported < 2; ++imported)
        for (failure = 0; failure < 4; ++failure)
        {
            CHECK(mm_actor_sounds_init(&list, NULL)); callbacks = services(&h);
            s = sound(2, 1, 21); s.tag.sid = imported ? 0 : 2;
            if (imported)
            {
                s.tag.cache = &h.old;
                h.old.references = 1;
            }
            CHECK(mm_actor_events_set_payload(events, 0, &s));
            CHECK(mm_actor_sound_event(&list, events, 0, &callbacks));
            s.style = 2; s.tag.number = 22; s.child = 90;
            CHECK(mm_actor_events_set_payload(events, 0, &s));
            CHECK(mm_actor_sound_event(&list, events, 0, &callbacks) && h.calls == 0 && list.count == 2);
            if (failure == 1) h.missing = imported ? 1021 : 21;
            if (failure == 2) h.bad_resolve = 1;
            start_playback(&h, &callbacks, failure == 3);
            ok = mm_actor_sound_motion(&list, 4, 10, &callbacks);
            CHECK(ok == (failure == 0 || (failure == 2 && !imported)));
            if (failure == 2 && imported)
            {
                const int failed[] = {COUNT, RESOLVE, DIAGNOSTIC}; expect(&h, failed, 3);
            }
            else if (failure == 3) expect(&h, imported ? resolving : success, imported ? 3 : 2);
            else expect(&h, imported ? resolving : success, imported ? 5 : 3);
            CHECK(mm_actor_events_get_payload(events, 0, &stored));
            CHECK(stored.tag.sid == s.tag.sid && stored.tag.number == s.tag.number);
            CHECK(mm_actor_sounds_get(&list, 0, &record) && record.sound.tag.sid == s.tag.sid &&
                  record.sound.tag.number == 21 && record.sound.tag.cache == s.tag.cache);
            CHECK(h.old.references == imported && !h.current.references);
            CHECK(h.queue.count == (MMU32)(ok ? 2 : failure == 1 ? 1 : 0));
            if (ok)
                check_request(&h, 0, imported ? 1021 : 21, 0, 1, 6);
            if (ok || failure == 1)
                check_request(&h, ok ? 1 : 0, imported ? 1022 : 22, 0, 1, 5);
            stop_playback(&h, ok ? 2 : failure == 1 || failure == 3);
            mm_tag_close(&stored.tag, &h.tags);
            mm_actor_sounds_dispose(&list);
        }
    CHECK(mm_actor_sounds_init(&list, NULL)); callbacks = services(&h);
    CHECK(mm_actor_sound_motion(&list, 4, 10, &callbacks) && h.calls == 1 && h.log[0] == COUNT);
    callbacks = services(&h); h.count = 0; CHECK(!mm_actor_sound_motion(&list, 4, 10, &callbacks));
    callbacks = services(&h); h.bad_count = 1; CHECK(!mm_actor_sound_motion(&list, 4, 10, &callbacks));
    s = sound(-2, 1, 21); CHECK(mm_actor_sounds_insert(&list, &e, &s));
    callbacks = services(&h); callbacks.cues_only = 1;
    CHECK(mm_actor_sound_motion(&list, 4, -10, &callbacks) && h.calls == 2 && h.saved.cel == -2);
    callbacks = services(&h); callbacks.cues_only = 1; h.count = 3;
    CHECK(mm_actor_sound_motion(&list, 4, (-2147483647L - 1), &callbacks) && h.calls == 2);
    callbacks = services(&h); callbacks.cues_only = 1;
    CHECK(mm_actor_sound_motion(&list, 4, 10, &callbacks) && h.calls == 1);
    mm_actor_sounds_clear(&list);
    callbacks = services(&h);
    start_playback(&h, &callbacks, 0);
    s = sound(-1, 1, 21);
    s.queue = 0;
    CHECK(mm_actor_events_set_payload(events, 0, &s));
    CHECK(mm_actor_sound_event(&list, events, 0, &callbacks));
    s.cel = 2;
    s.loop = 1;
    CHECK(mm_actor_sounds_insert(&list, &e, &s));
    CHECK(mm_actor_sound_motion(&list, 4, 10, &callbacks) && h.queue.count == 1);
    check_request(&h, 0, 21, 0, 0, 2);
    stop_playback(&h, 1);
    mm_actor_sounds_dispose(&list);
    mm_actor_events_release(events);
}

static void *resize_motion(void *p, void *old, MMU32 before, MMU32 bytes, int priority)
{
    Host *h = p;
    void *data = malloc(bytes);
    (void)priority;
    CHECK(data != NULL);
    if (old)
    {
        CHECK(before < bytes && h->moves < 4);
        memcpy(data, old, before);
        memset(old, 0xa5, before);
        h->stale[h->moves++] = old;
    }
    return data;
}
static void release_motion(void *p, void *data, MMU32 bytes)
{
    (void)p;
    (void)bytes;
    free(data);
}
static void moving_motion_rows(void)
{
    Host h;
    MMActorSounds list;
    MMActorSoundServices s = services(&h);
    MMActorEventTable *events = mm_actor_events_create(NULL, 0, 0);
    MMActorSound cue = sound(2, 1, 21), stored;
    MMActorEvent e = event();
    MMActorMotionSound row;
    MMStorageAllocator allocator = {NULL, resize_motion, release_motion};
    int i;
    allocator.context = &h;
    CHECK(events && mm_actor_sounds_init(&list, &allocator));
    cue.tag.sid = 0;
    cue.tag.cache = &h.old;
    h.old.references = 2;
    CHECK(mm_actor_events_insert(events, 0, sizeof(cue), &cue, &e));
    CHECK(mm_actor_sound_event(&list, events, 0, &s));
    cue.style = 2;
    cue.child = 90;
    cue.tag.number = 22;
    CHECK(mm_actor_events_insert(events, 1, sizeof(cue), &cue, &e));
    CHECK(mm_actor_sound_event(&list, events, 1, &s));
    start_playback(&h, &s, 0);
    CHECK(mm_storage_resize_exact(&h.queue.storage, 0, 0, MM_STORAGE_NORMAL) == MM_STORAGE_OK);
    h.moving_list = &list;
    h.move_resolve = h.move_lookup = h.move_queue = 1;
    CHECK(mm_actor_sound_motion(&list, 4, 10, &s));
    CHECK(h.moves == 3 && h.queue.count == 2 && h.old.references == 2 && h.current.references == 0);
    check_request(&h, 0, 1021, 0, 1, 6);
    check_request(&h, 1, 1022, 0, 1, 5);
    stop_playback(&h, 2);
    for (i = 0; i < 2; ++i)
    {
        CHECK(mm_actor_events_get_payload(events, (MMU32)i, &stored));
        CHECK(mm_actor_sounds_get(&list, (MMU32)i, &row));
        CHECK(stored.tag.cache == &h.old && stored.tag.number == (MMU32)(21 + i));
        CHECK(row.sound.tag.cache == stored.tag.cache && row.sound.tag.number == stored.tag.number);
        mm_tag_close(&stored.tag, &h.tags);
    }
    CHECK(!h.old.references);
    mm_actor_sounds_dispose(&list);
    mm_actor_events_release(events);
    for (i = 0; i < h.moves; ++i)
        free(h.stale[i]);
}
int main(void)
{
    storage_tests(); ordinary_tests(); motion_tests(); moving_motion_rows();
    puts("actor sound storage and policy passed"); return 0;
}
