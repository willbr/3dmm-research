#include "mm/actor_sound_edit.h"
#include "mm/movie_save.h"
#include "chunk_seed_fixture.h"
#include "engine_sound_lookup_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void check(int ok, int line) { if (!ok) { fprintf(stderr,"sound edit failed at %d\n",line); exit(1); } }
#define CHECK(x) check((x),__LINE__)
typedef union Payload { MMActorSound sound; MMI32 action[2]; } Payload;
typedef struct QueryCache { ChunkIndexFixture *archive; int references; } QueryCache;
typedef struct Fixture
{
    MMSceneOwner scene_owner;
    MMMovieSaveState save_state;
    MMActorState state, view;
    MMActorSounds list;
    MMActorEvent event[20]; Payload data[20]; int count;
    int calls, fail_count, closed, deleted, indicator, query_live, query_fail;
    int resolve_fail, fetches, fetch_fail, reserve_fail, insert_fail, suppressed, set_frame, midi;
    QueryCache resolved_cache;
    MMSoundTags *query_output;
    void *query_stale;
    int query_move_at;
    MMActorSound inserted;
    MMActorSoundInfo info;
    SoundLookupFixture resources;
    MMTagServices movie_tags;
    ChunkIndexFixture archive;
    int movie_reads, tag_refs;
} Fixture;
static MMU32 width(void *p) { (void)p; return 20; }
static MMI32 count(void *p) { return ((Fixture *)p)->count; }
static void event(void *p, MMI32 i, MMActorEvent *out)
{ Fixture *f=(Fixture *)p; CHECK(i>=0 && i<f->count); *out=f->event[i]; }
static void payload(void *p, MMI32 i, void *out)
{
    Fixture *f=(Fixture *)p; CHECK(i>=0 && i<f->count);
    memcpy(out,&f->data[i],f->event[i].aet==MM_ACTOR_ACTION ? 8 : sizeof(MMActorSound));
}
static const MMActorMotionServices tables={0,0,0,width,count,event,0,payload};
static void close_tag(void *p, MMI32 i, const MMTagServices *tags) { Fixture *f=(Fixture *)p; (void)tags; CHECK(i>=0 && i<f->count); ++f->closed; }
static int scene(void *p, MMI32 *out) { (void)p; *out=4; return 1; }
static void delete_event(void *p, MMI32 i)
{
    Fixture *f=(Fixture *)p; ++f->deleted;
    CHECK(i>=0 && i<f->count);
    memmove(f->event+i,f->event+i+1,(size_t)(f->count-i-1)*sizeof(f->event[0]));
    memmove(f->data+i,f->data+i+1,(size_t)(f->count-i-1)*sizeof(f->data[0])); --f->count;
}
static void publish(void *p, const MMActorState *state) { ((Fixture *)p)->view=*state; }
static void indicator(void *p)
{ Fixture *f=(Fixture *)p; ++f->indicator; CHECK(f->view.nextEvent==f->state.nextEvent); }
static int cel_count(void *p, MMI32 action, MMI32 *out)
{ Fixture *f=(Fixture *)p; (void)action; *out=4; return ++f->calls!=f->fail_count; }
static void *resize_query(void *p, void *data, MMU32 old_bytes, MMU32 bytes, int priority)
{
    Fixture *f = p;
    void *result;
    (void)priority;
    if ((f->query_fail == 1 && !old_bytes) || (f->query_fail == 2 && old_bytes))
        return NULL;
    if (data && f->query_move_at && f->query_move_at == f->movie_reads)
    {
        CHECK(!f->query_stale && old_bytes < bytes);
        result = malloc(bytes);
        CHECK(result != NULL);
        memcpy(result, data, old_bytes);
        memset(data, 0xa5, old_bytes);
        f->query_stale = data;
        return result;
    }
    result = realloc(data, bytes);
    if (result && !old_bytes)
        ++f->query_live;
    return result;
}
static void free_query(void *p, void *data, MMU32 bytes)
{
    Fixture *f = p;
    (void)bytes;
    CHECK(f->query_live == 1);
    --f->query_live;
    free(data);
}
static void retain_query_tag(void *p) { ++((QueryCache *)p)->references; }
static void release_query_tag(void *p) { CHECK(--((QueryCache *)p)->references >= 0); }
static void read_query_movie(void *p, MMMovieSoundState *state)
{
    Fixture *f = p;
    ++f->movie_reads;
    if (f->movie_reads == f->query_move_at)
    {
        MMCollectionStorage *storage = &f->query_output->storage;
        CHECK(mm_storage_resize_exact(storage, 0, storage->buffers[0].capacity + 32,
                                      MM_STORAGE_NORMAL) == MM_STORAGE_OK);
    }
    state->cache = &f->resolved_cache;
    state->movie = 10;
    state->scene = f->movie_reads == f->resolve_fail ? 1 : 0;
}
static MMChunkEdit edit_query_movie(void *p)
{
    return fixture_chunk_edit(((QueryCache *)p)->archive);
}
static MMMovieSoundServices query_movie(void *p)
{
    Fixture *f = p;
    MMMovieSoundServices s = {0};
    s.context = p;
    s.read = read_query_movie;
    s.edit = edit_query_movie;
    s.tags = &f->movie_tags;
    return s;
}
static void read_movie(void *p, MMMovieSoundState *state)
{
    Fixture *f = p;
    ++f->movie_reads;
    state->cache = f;
    state->movie = 10;
    state->scene = 0;
}
static MMChunkEdit edit_movie(void *p)
{
    return fixture_chunk_edit(&((Fixture *)p)->archive);
}
static void retain_tag(void *p) { ++((Fixture *)p)->tag_refs; }
static void release_tag(void *p) { CHECK(--((Fixture *)p)->tag_refs >= 0); }
static MMMovieSoundServices movie_sound(void *p)
{
    Fixture *f = p;
    MMMovieSoundServices s = {0};
    s.context = f;
    s.tags = &f->movie_tags;
    s.read = read_movie;
    s.edit = edit_movie;
    return s;
}
static int fetch(void *p, const MMTag *tag)
{
    Fixture *f = p;
    CHECK(tag->type == MM_SOUND_TYPE);
    ++f->fetches;
    return !f->fetch_fail;
}
static MMResourceCache *embedded(void *p) { return ((Fixture *)p)->resources.cache; }
static void describe(void *p, MMU32 number, MMSoundState *out)
{
    Fixture *f = p;
    (void)number;
    out->resource.style = f->info.style;
    out->resource.volume = f->info.volume;
    out->silent = f->info.no_sound;
}
static void start_lookup(Fixture *f, MMActorSoundEditServices *s)
{
    s->runtime.lookup = lookup_sound_open(&f->resources, f, fetch, describe);
    s->runtime.lookup.tags.cache = embedded;
}
static int reserve(void *p, MMU32 entries, MMU32 bytes)
{ CHECK(entries==2 && bytes==4+sizeof(MMActorSound)); return !((Fixture *)p)->reserve_fail; }
static int insert_event(void *p, MMI32 index, MMU32 bytes, const void *payload, const MMActorEvent *event)
{
    Fixture *f=(Fixture *)p;
    if (f->insert_fail) return 0;
    CHECK(index>=0 && index<=f->count && bytes<=sizeof(Payload));
    memmove(f->event+index+1,f->event+index,(size_t)(f->count-index)*sizeof(f->event[0]));
    memmove(f->data+index+1,f->data+index,(size_t)(f->count-index)*sizeof(f->data[0]));
    f->event[index]=*event; memset(&f->data[index],0,sizeof(Payload));
    if (payload) memcpy(&f->data[index],payload,bytes);
    ++f->count; return 1;
}
static void duplicate_tag(void *p, MMI32 index, const MMTagServices *tags) { (void)tags; (void)p; (void)index; }
static void write_payload(void *p, MMI32 index, const void *value)
{ ((Fixture *)p)->data[index].sound=*(const MMActorSound *)value; }
static void copy_payload(void *p, MMI32 destination, MMI32 source)
{ Fixture *f=(Fixture *)p; f->data[destination]=f->data[source]; }
static int apply_event(void *p, MMActorState *state, MMI32 index)
{ Fixture *f=(Fixture *)p; (void)state; f->inserted=f->data[index].sound; return 1; }
static void get_range(void *p, MMActorEditRange *range) { (void)p; range->first=1; range->last=30; }
static void invalidate(void *p) { (void)p; }
static int suppressed(void *p) { return ((Fixture *)p)->suppressed; }
static void set_frame(void *p) { ++((Fixture *)p)->set_frame; }
static void midi(void *p) { ++((Fixture *)p)->midi; }
static int default_sound(void *p, MMI32 action, MMI32 cel, int *exists, MMTag *tag)
{ (void)p; (void)action; memset(tag,0,sizeof(*tag)); tag->sid=2; tag->type=MM_SOUND_TYPE; *exists=cel==1; return 1; }
static MMActorSoundEditServices init(Fixture *f)
{
    MMActorSoundEditServices s;
    memset(f,0,sizeof(*f)); memset(&s,0,sizeof(s));
    mm_scene_owner_set_movie(&f->scene_owner, f, &f->save_state);
    mm_actor_state_init(&f->state); CHECK(mm_actor_sounds_init(&f->list,NULL));
    f->state.action=0; f->state.cel=5; f->state.frame=4; f->state.actionEvent=0;
    f->info.style=2; f->info.volume=222; f->suppressed=1;
    f->movie_tags.retain = retain_tag;
    f->movie_tags.release = release_tag;
    fixture_chunk_seed_link(&f->archive, MM_SOUND_MOVIE, 10, MM_SOUND_SCENE, 88, 0);
    fixture_chunk_seed_link(&f->archive, MM_SOUND_SCENE, 88, MM_SOUND_CHUNK, 111, 2);
    fixture_chunk_add(&f->archive, MM_SOUND_CHUNK, 112);
    s.context=f; s.runtime.context=f; s.runtime.cel_count=cel_count; s.runtime.movie_sound=movie_sound;
    s.edits.context=f; s.edits.tables.context=f; s.edits.tables.close_event_tag=close_tag; s.edits.tables.delete_event=delete_event;
    s.edits.scene_frame=scene; s.edits.publish=publish; s.edits.update_sound_frame=indicator;
    s.edits.tables.insert_event=insert_event; s.edits.tables.duplicate_event_tag=duplicate_tag;
    s.edits.tables.write_payload=write_payload; s.edits.tables.copy_payload=copy_payload; s.edits.apply_event=apply_event;
    s.edits.scene_owner=&f->scene_owner; s.edits.get_range=get_range; s.edits.invalidate_range=invalidate;
    s.edits.tables.reserve_events=reserve;
    s.sounds_suppressed=suppressed; s.set_sound_frame=set_frame; s.midi_error=midi;
    s.default_sound=default_sound;
    return s;
}
static void append(Fixture *f, int kind, int frame, int cel, int style)
{
    int i=f->count++;
    f->event[i].aet=kind; f->event[i].nfrm=frame;
    f->data[i].sound.cel=cel; f->data[i].sound.style=style;
    f->data[i].sound.volume=100+i; f->data[i].sound.loop=i;
    f->data[i].sound.tag.sid=2; f->data[i].sound.tag.number=10+i;
}
static void query_tests(void)
{
    Fixture f;
    MMActorSoundEditServices s;
    MMSoundQuery out = {0};
    MMStorageAllocator allocator = {NULL, resize_query, free_query};
    MMTagServices tags = {0};
    QueryCache original = {0};
    int fail;
    allocator.context = &f;
    tags.retain = retain_query_tag;
    tags.release = release_query_tag;
    for (fail = 0; fail < 3; ++fail)
    {
        s = init(&f);
        append(&f, MM_ACTOR_SOUND, 4, -1, 2);
        append(&f, MM_ACTOR_SOUND, 4, -1, 2);
        append(&f, MM_ACTOR_SOUND, 4, -1, 2);
        f.state.nextEvent = 3;
        f.query_fail = fail;
        out.volume = -7;
        CHECK(mm_sound_tags_init(&out.tags, &allocator, &tags));
        CHECK(mm_actor_sound_query(&f.state, &f.list, &f, 2, 0, &out, &tables, &s) == !fail);
        CHECK(!f.calls && out.volume == (fail == 1 ? -7 : fail == 2 ? 101 : 102));
        CHECK(out.tags.count == (fail ? 0U : 3U) && f.query_live == !fail);
        if (!fail)
        {
            CHECK(mm_sound_tags_at(&out.tags, 0)->number == 10);
            CHECK(mm_sound_tags_at(&out.tags, 1)->number == 11);
            CHECK(mm_sound_tags_at(&out.tags, 2)->number == 12);
        }
        mm_sound_tags_dispose(&out.tags);
        CHECK(!f.query_live);
        mm_actor_sounds_dispose(&f.list);
    }
    s = init(&f);
    f.query_fail = 1;
    CHECK(mm_sound_tags_init(&out.tags, &allocator, &tags));
    CHECK(!mm_actor_sound_query(&f.state, &f.list, &f, 2, 1, &out, &tables, &s) && !f.calls);
    f.query_fail = 0;
    f.fail_count = 1;
    CHECK(!mm_actor_sound_query(&f.state, &f.list, &f, 2, 1, &out, &tables, &s) && !f.query_live);
    f.fail_count = 0;
    CHECK(mm_actor_sound_query(&f.state, &f.list, &f, 2, 1, &out, &tables, &s) && !out.tags.count && !f.query_live);
    mm_actor_sounds_dispose(&f.list);

    s = init(&f);
    append(&f, MM_ACTOR_SOUND, 4, -1, 2);
    append(&f, MM_ACTOR_SOUND, 4, -1, 2);
    f.state.nextEvent = 2;
    f.data[0].sound.tag.sid = f.data[1].sound.tag.sid = 0;
    original.references = 2;
    f.data[0].sound.tag.cache = f.data[1].sound.tag.cache = &original;
    f.data[0].sound.child = 1;
    f.data[1].sound.child = 2;
    fixture_chunk_seed_link(&f.archive, MM_SOUND_SCENE, 88, MM_SOUND_CHUNK, 110, 1);
    f.resolved_cache.archive = &f.archive;
    f.movie_tags = tags;
    s.runtime.movie_sound = query_movie;
    f.resolve_fail = 2;
    out.volume = -7;
    CHECK(mm_sound_tags_init(&out.tags, &allocator, &tags));
    CHECK(!mm_actor_sound_query(&f.state, &f.list, &f, 2, 0, &out, &tables, &s));
    CHECK(f.movie_reads == 2 && !f.query_live && !out.tags.count && out.volume == 100);
    CHECK(original.references == 2 && !f.resolved_cache.references);
    f.resolve_fail = 0;
    f.query_output = &out.tags;
    f.query_move_at = 4;
    CHECK(mm_actor_sound_query(&f.state, &f.list, &f, 2, 0, &out, &tables, &s));
    CHECK(f.query_stale && out.tags.count == 2 && original.references == 2 && f.resolved_cache.references == 2);
    CHECK(mm_sound_tags_at(&out.tags, 0)->number == 110 && mm_sound_tags_at(&out.tags, 1)->number == 111);
    CHECK(f.data[0].sound.tag.number == 10 && f.data[1].sound.tag.number == 11);
    mm_sound_tags_dispose(&out.tags);
    CHECK(original.references == 2 && !f.resolved_cache.references);
    free(f.query_stale);
    mm_actor_sounds_dispose(&f.list);
}
static void edit_tests(void)
{
    Fixture f; MMActorSoundEditServices s=init(&f); MMActorMotionSound record;
    append(&f,MM_ACTOR_ACTION,1,0,0); append(&f,MM_ACTOR_SOUND,2,1,2);
    append(&f,MM_ACTOR_SOUND,3,1,2); append(&f,MM_ACTOR_SOUND,4,-1,2);
    f.state.firstEventInFrame=3; f.state.nextEvent=4;
    CHECK(mm_actor_sounds_insert(&f.list,&f.event[1],&f.data[1].sound));
    CHECK(mm_actor_sound_volume(&f.state,&f.list,&f,2,1,333,&tables,&s));
    CHECK(f.data[1].sound.volume==101 && f.data[2].sound.volume==333 && f.data[3].sound.volume==103);
    CHECK(mm_actor_sounds_get(&f.list,0,&record) && record.sound.volume==333);
    f.fail_count=f.calls+2;
    CHECK(!mm_actor_sound_delete(&f.state,&f.list,&f,2,1,&tables,&s));
    CHECK(f.count==3 && f.deleted==1 && f.list.count==1 && f.save_state.autosaveDirty==1 && f.state.nextEvent==3);
    f.state.frame=4; f.state.firstEventInFrame=2;
    CHECK(mm_actor_sound_in_frame(&f.state,&f,4,&tables));
    CHECK(!mm_actor_sound_in_frame(&f.state,&f,5,&tables));
    mm_actor_edit_remove(&f.state,&f,2,1,&tables,&s.edits);
    CHECK(f.indicator==1 && f.state.nextEvent==2 && f.state.firstEventInFrame==2);
    mm_actor_sounds_dispose(&f.list);
    s=init(&f); append(&f,MM_ACTOR_SOUND,1,-1,2); append(&f,MM_ACTOR_SOUND,2,-1,2);
    f.data[0].sound.tag.sid=f.data[1].sound.tag.sid=0;
    f.data[0].sound.tag.cache=f.data[1].sound.tag.cache=&f;
    f.data[0].sound.child=1;
    f.data[1].sound.child=2;
    f.tag_refs=2;
    CHECK(!mm_actor_sound_resolve_all(&f,88,&tables,&s));
    CHECK(f.movie_reads==2 && f.tag_refs==2 && f.data[0].sound.tag.number==10 && f.data[1].sound.tag.number==111);
    mm_actor_sounds_dispose(&f.list);
}
static void set_tests(void)
{
    Fixture f; MMActorSoundEditServices s; MMTag tag; MMChunkAccess chunks; MMU32 number; int fail,ok;
    memset(&tag,0,sizeof(tag)); tag.sid=2; tag.type=MM_SOUND_TYPE;
    for (fail=0; fail<5; ++fail)
    {
        s=init(&f); f.fetch_fail=fail==1; f.reserve_fail=fail==2; f.insert_fail=fail==3;
        start_lookup(&f, &s);
        if (fail==4) f.info.style=4;
        ok=mm_actor_sound_set(&f.state,&f.list,&f,7,&tag,1,0,1,-1,0,0,&tables,&s);
        CHECK(ok==(fail==0) && f.fetches==1 && f.resources.destroyed==(fail!=1));
        CHECK(f.midi==(fail==4) && f.set_frame==(fail==0));
        if (ok) CHECK(f.inserted.cel==1 && f.inserted.style==2 && f.inserted.volume==222);
        lookup_sound_close(&f.resources);
        mm_actor_sounds_dispose(&f.list);
    }
    s=init(&f);
    start_lookup(&f, &s);
    CHECK(mm_actor_sound_defaults(&f.state,&f.list,&f,7,0,0,&tables,&s));
    CHECK(f.inserted.queue==222 && f.inserted.cel==-1 && f.inserted.volume==2 && f.inserted.style==1);
    CHECK(f.fetches==2 && f.resources.destroyed==1);
    lookup_sound_close(&f.resources);
    mm_actor_sounds_dispose(&f.list);
    s=init(&f); append(&f,MM_ACTOR_SOUND,4,-1,3); append(&f,MM_ACTOR_SOUND,4,-1,2);
    start_lookup(&f, &s);
    append(&f,MM_ACTOR_SOUND,5,-1,2); append(&f,MM_ACTOR_SOUND,6,-1,2);
    f.data[0].sound.no_sound=f.data[1].sound.no_sound=f.data[3].sound.no_sound=1;
    CHECK(mm_actor_sound_set(&f.state,&f.list,&f,32768,&tag,0,0,0,100,2,0,&tables,&s));
    CHECK(f.deleted==2 && f.count==3 && f.data[1].sound.no_sound==0 && f.data[2].sound.no_sound==1);
    lookup_sound_close(&f.resources);
    mm_actor_sounds_dispose(&f.list);
    s=init(&f);
    start_lookup(&f, &s);
    tag.sid=0; tag.cache=&f; tag.type=MM_SOUND_CHUNK; tag.number=112;
    CHECK(mm_actor_sound_set(&f.state,&f.list,&f,7,&tag,0,0,0,100,2,55,&tables,&s));
    chunks=fixture_chunk_access(&f.archive);
    CHECK(f.inserted.child==0 && mm_chunk_link_number(&chunks,MM_SOUND_SCENE,88,0,MM_SOUND_CHUNK,&number)==MM_CHUNK_OK &&
          number==112);
    lookup_sound_close(&f.resources);
    mm_actor_sounds_dispose(&f.list);
    CHECK(mm_sound_queue_number(2,32768,1)==mm_sound_queue_number(3,32768,1));
    CHECK(mm_sound_queue_number(2,7,1)!=mm_sound_queue_number(3,7,1));
}
int main(void) { query_tests(); edit_tests(); set_tests(); puts("actor sound editing passed"); return 0; }
