/* Movie content transaction ownership, failure prefixes and caption selection. */
#include "mm/movie_content.h"
#include "mm/frame_sound.h"
#include "mm/material_resource.h"
#include "mm/scene_content.h"
#include "mm/string_wire.h"
#include "template_writer_fixture.h"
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
enum
{
    ENSURE = 1,
    NEW_TEXT,
    VALID,
    TEMP,
    WRITE,
    TEXT_RELEASE,
    OPEN,
    CLOSE,
    TEMPLATE,
    SET_ID,
    ROLL_CHANGED,
    ACTOR_RELEASE,
    INSTALL_BODY,
    DIRTY,
    NEW_CAPTION,
    DEFAULT_FONT,
    FONT,
    ADD_CAPTION,
    SELECT_CAPTION,
    ATTACH,
    CAPTION_RELEASE
};
enum
{
    FAIL_ENSURE = 1,
    FAIL_TEXT,
    FAIL_VALID,
    FAIL_TEMP,
    FAIL_WRITE,
    FAIL_CACHE,
    FAIL_ACTOR,
    FAIL_ADD,
    FAIL_BODY,
    FAIL_TEMPLATE,
    FAIL_COSTUME,
    FAIL_APPEND,
    FAIL_HISTORY,
    FAIL_REGISTER,
    FAIL_REPLAY,
    FAIL_CAPTION,
    FAIL_CAPTION_ADD,
    FAIL_CAPTION_EDIT
};
typedef struct Test Test;
typedef struct Resource
{
    MMResourceCache cache;
    Test *test;
} Resource;
typedef struct Actor
{
    Test *test;
    int refs;
    MMActorOwner owner;
} Actor;
typedef struct Caption
{
    Test *test;
    int refs, visible, font;
} Caption;
typedef struct Body
{
    Test *test;
    int refs, shape;
} Body;
struct Test
{
    MMMovieContentServices s;
    MMTagServices tags;
    MMMovieState data;
    MMMovieScenes scenes;
    Resource before, after;
    MMStringValue name;
    unsigned char name_buffer[MM_STRING_MAX + 2];
    TemplateWriterFixture archive;
    MMTemplateOwnerHost text_host;
    MMStorageAllocator text_allocator;
    Actor actor, inserted;
    Body body, staged_body, replay_body;
    MMMovieUndoContext undo_base;
    MMActorUndoState undo;
    MMMovieScenes undo_scenes;
    MMSceneOwner undo_scene, seek_scene;
    MMFrameSoundQueue undo_sounds;
    int registered, replayed;
    int template_refs, costume_attempts, roll_changes;
    Caption captions[3], *selected;
    int fail, events[128], n, refs, opened, closed, textRefs, writes;
    int dirty, invalidates, bars, releases, installed, removeActor, nuked, cacheBegin, cacheEnd;
    int captionCount, attached, missing, hidden, removed, queries, query[8];
    void *writtenResources, *openedResources;
};
static void note(Test *t, int e)
{
    t->events[t->n++] = e;
}
static int ensure(void *p, MMResourceCache **out)
{
    Test *t = p;
    note(t, ENSURE);
    *out = &t->before.cache;
    return t->fail != FAIL_ENSURE;
}
static int valid(void *p)
{
    Test *t = p;
    note(t, VALID);
    return t->fail != FAIL_VALID;
}
static int temp(void *p)
{
    Test *t = p;
    note(t, TEMP);
    t->data.resources = &t->after;
    return t->fail != FAIL_TEMP;
}
static int material_extent(void *p, MMU32 bytes, MMChunkLocation *location)
{
    Test *t = ((ChunkIndexFixture *)p)->observer;
    assert(bytes == 20);
    location->file = &t->archive.archive;
    location->offset = 128;
    location->bytes = bytes;
    location->flags = 0;
    return 1;
}
static int material_write(void *p, void *file, MMU32 offset, const void *data, size_t size)
{
    const ChunkWriterFixture *fixture = p;
    Test *t = fixture->context;
    assert(file == p && offset == 128 && size == 20);
    if (t->fail == FAIL_WRITE)
        return 0;
    memcpy(t->archive.descriptor, data, size);
    return 1;
}
static MMArchiveWriter material_writer(void *p)
{
    Resource *resource = p;
    Test *t = resource->test;
    note(t, WRITE);
    ++t->writes;
    t->writtenResources = &resource->cache;
    return chunk_writer_fixture(&t->archive.archive, t, material_extent, material_write);
}
static void describe_material(void *p, void *handle, MMMaterialDescription *description)
{
    (void)p;
    (void)handle;
    memset(description, 0, sizeof(*description));
    description->colour = 0x123456;
    description->index_base = 32;
    description->index_range = 7;
}
static void invalidate_number(void *p, void *number, size_t bytes)
{
    (void)p;
    memset(number, 0xff, bytes);
}
static MMArchiveWriter text_writer(void *p)
{
    Resource *resource = p;
    Test *t = resource->test;
    MMArchiveWriter writer = writer_fixture(&t->archive, 0, MM_TEXT_WINDOWS);
    note(t, WRITE);
    ++t->writes;
    t->writtenResources = &resource->cache;
    fixture_chunk_add(&t->archive.archive.index, 0x4d564945UL, 0);
    writer.names.max_bytes = sizeof(t->archive.archive.name);
    if (t->fail == FAIL_WRITE)
        t->archive.fail = 6;
    return writer;
}
static void *allocate_text(void *p, void *value, MMU32 old_size, MMU32 bytes, int priority)
{
    Test *t = p;
    (void)value;
    (void)old_size;
    (void)priority;
    note(t, NEW_TEXT);
    if (t->fail == FAIL_TEXT)
        return NULL;
    ++t->textRefs;
    return malloc(bytes);
}
static void release_text(void *p, void *value, MMU32 bytes)
{
    Test *t = p;
    (void)bytes;
    note(t, TEXT_RELEASE);
    --t->textRefs;
    free(value);
}
static MMTextGenerated *text_state(void *context, void *owner)
{
    (void)context;
    return mm_template_owner_generated(owner);
}
static MMI32 text_length(void *context, void *owner)
{
    const MMStringValue name = mm_template_owner_name(owner);
    (void)context;
    return *(const unsigned char *)name.buffer;
}
static MMTemplateState *template_state(void *context, void *owner)
{
    (void)context;
    return mm_template_owner_state(owner);
}
static void *text_material(void *context)
{
    static const MMMaterialOwnerHost host = {0};
    (void)context;
    return mm_material_owner_create(&host, MM_MATERIAL);
}
static void retain_tag_cache(void *p)
{
    Resource *r = p;
    Test *t = r->test;
    note(t, OPEN);
    t->openedResources = p;
    ++t->refs;
    ++t->opened;
}
static void release_tag_cache(void *p)
{
    const Resource *r = p;
    Test *t = r->test;
    note(t, CLOSE);
    --t->refs;
    ++t->closed;
}
static MMActorOwner *actor_owner(void *p, void *actor)
{
    (void)p;
    return &((Actor *)actor)->owner;
}
static void release_actor(void *p, void *actor)
{
    Actor *a = actor;
    (void)p;
    note(a->test, ACTOR_RELEASE);
    if (!--a->refs)
    {
        mm_actor_track_dispose(&a->owner.track, NULL);
        mm_actor_sounds_dispose(&a->owner.sounds);
    }
    ++a->test->releases;
}
static void retain_template(void *p, void *object)
{
    Test *t = p;
    assert(object == &t->actor);
    ++t->template_refs;
}

static void release_template(void *p, void *object)
{
    Test *t = p;
    assert(object == &t->actor && t->template_refs > 1);
    --t->template_refs;
}

static void release_body(void *p, void *body) { (void)p; --((Body *)body)->refs; }

static void *clone_body(void *body)
{
    Body *live = body;
    Test *t = live->test;
    if (t->fail == FAIL_BODY)
        return NULL;
    t->staged_body = *live;
    t->staged_body.refs = 1;
    return &t->staged_body;
}

static void install_body(void *body, void *candidate)
{
    Body *live = body;
    Test *t = live->test;
    assert(candidate == &t->staged_body);
    live->shape = t->staged_body.shape;
    note(t, INSTALL_BODY);
    ++t->installed;
}

static MMActorUndoState *new_history(void *p, void **handle)
{
    Actor *actor = p;
    Test *t = actor->test;
    if (t->fail == FAIL_HISTORY)
        return NULL;
    *handle = t;
    return mm_actor_undo_init(&t->undo, &t->undo_base, 1) ? &t->undo : NULL;
}

static int register_history(void *p, void *handle)
{
    Test *t = handle;
    assert(p == &t->actor && t->actor.owner.runtime.actor == 10 && t->body.shape == 0);
    t->registered = t->fail != FAIL_REGISTER;
    return t->registered;
}

static void release_history(void *p, void *handle)
{
    Test *t = handle;
    assert(p == &t->actor);
    if (!t->registered)
        assert(!t->undo.text.template_object && !t->undo.text.events.track.events);
}

static MMActorUndoCreateServices bind_history(void *actor)
{
    MMActorUndoCreateServices undo = {0};
    undo.context = actor;
    undo.create = new_history;
    undo.add = register_history;
    undo.release = release_history;
    return undo;
}

static void *new_text_body(void *p)
{
    Test *t = ((Actor *)p)->test;
    Body *body = t->replay_body.refs ? &t->body : &t->replay_body;
    if (t->fail == FAIL_BODY)
        return NULL;
    assert(!body->refs);
    body->refs = 1;
    return body;
}

static void publish_text_body(void *p, void *previous, void *body)
{
    Test *t = p;
    assert(t->actor.owner.runtime.body == body && body != previous);
    assert(((Body *)body)->refs == 1 && ((Body *)previous)->refs == 1);
}

static void text_replayed(void *p, void *actor)
{
    Test *t = p;
    assert(actor == &t->actor);
    ++t->replayed;
}

static int reset_text_costume(void *p)
{
    return ((Actor *)p)->test->fail == FAIL_REPLAY ? -1 : 1;
}

static MMActorSubrouteEditServices bind_text_replay(void *p)
{
    MMActorSubrouteEditServices edit = {0};
    edit.timeline.motion = mm_actor_track_motion_services();
    edit.playback.context = p;
    edit.playback.reset_costume = reset_text_costume;
    return edit;
}

static int change(void *p, const MMTag *tag)
{
    Actor *a = p;
    Body *body = a->owner.runtime.body;
    assert(body == &a->test->staged_body);
    note(a->test, TEMPLATE);
    body->shape = 99;
    a->owner.runtime.state.cel = 99;
    if (a->test->fail == FAIL_TEMPLATE)
        return 0;
    a->owner.runtime.template_tag = *tag;
    mm_tag_dup(&a->owner.runtime.template_tag, &a->test->tags);
    return 1;
}

static void *current_costume(void *p, MMI32 set, int *custom)
{
    (void)p;
    (void)set;
    *custom = 0;
    return NULL;
}

static int apply_costume(void *p, MMActorState *state, MMI32 index)
{
    Actor *actor = p;
    MMActorEvent event;
    (void)state;
    assert(mm_actor_events_get_fixed(actor->owner.track.events, index, &event) && event.aet == MM_ACTOR_COSTUME);
    return ++actor->test->costume_attempts < 2;
}

static void text_range(void *p, MMActorEditRange *range)
{
    Actor *actor = p;
    range->first = range->last = actor->owner.runtime.state.frame;
}

static void costume_dirty(void *p)
{
    (void)p;
}

static MMActorCostumeEditServices bind_costume(void *p)
{
    Actor *actor = p;
    MMActorCostumeEditServices edit = {0};
    edit.context = edit.edits.context = p;
    edit.current = current_costume;
    edit.edits.apply_event = apply_costume;
    edit.edits.get_range = text_range;
    edit.edits.dirty = costume_dirty;
    edit.edits.tables = mm_actor_edit_tables(actor->owner.track.events, &actor->test->tags);
    return edit;
}

static int read_costume(void *p, MMI32 set, MMActorCostumeChange *change)
{
    (void)p;
    memset(change, 0, sizeof(*change));
    change->body_set = set;
    change->tag.sid = -1;
    return 1;
}
static MMI32 actor_id(void *p)
{
    return ((Actor *)p)->owner.runtime.actor;
}
static void set_id(void *p, MMI32 id)
{
    Actor *a = p;
    note(a->test, SET_ID);
    a->owner.runtime.actor = id;
}
static void actor_tag(void *p, MMTag *tag)
{
    *tag = ((Actor *)p)->owner.runtime.template_tag;
}
static int is_prop(void *p)
{
    (void)p;
    return 1;
}
static void *resize(void *p, void *data, MMU32 old_size, MMU32 size, int priority)
{
    (void)old_size;
    (void)priority;
    return p && ((Test *)p)->fail == FAIL_APPEND ? NULL : realloc(data, size);
}
static void release(void *p, void *data, MMU32 size)
{
    (void)p;
    (void)size;
    free(data);
}
static int seed_rollcall(Test *t)
{
    MMStorageAllocator allocator = {NULL, resize, release};
    MMRollCallActor row;
    allocator.context = t;
    memset(&row, 0, sizeof(row));
    row.data.actor_id = 7;
    row.data.reference_count = 2;
    return mm_rollcall_table_init(&t->data.actors, sizeof(row), 1, 0x0303, 0, &allocator) == MM_STORAGE_OK &&
           mm_rollcall_table_add(&t->data.actors, "Before", 6, &row);
}
static void roll_changed(void *p)
{
    Test *t = p;
    assert(!t->staged_body.refs);
    note(t, ROLL_CHANGED);
    ++t->roll_changes;
}
static void dirty(void *p)
{
    Test *t = p;
    note(t, DIRTY);
    ++t->dirty;
}
static void invalidate(void *p, int bars)
{
    Test *t = p;
    ++t->invalidates;
    t->bars = bars;
}
static int cache(void *p, const MMTag *tag, int background)
{
    Test *t = p;
    return !background && tag->type == 0x544d504cU && t->fail != FAIL_CACHE;
}
static void long_op(void *p, int begin)
{
    Test *t = p;
    if (begin)
        ++t->cacheBegin;
    else
        ++t->cacheEnd;
}
static void *new_actor(void *p, const MMTag *tag)
{
    Test *t = p;
    if (t->fail == FAIL_ACTOR)
        return 0;
    t->inserted.owner.runtime.template_tag = *tag;
    t->inserted.refs = 1;
    return &t->inserted;
}
static int add_actor(void *p, void *actor)
{
    Test *t = p;
    if (t->fail == FAIL_ADD)
        return 0;
    ++((Actor *)actor)->refs;
    return 1;
}
static void *selected_actor(void *p)
{
    return &((Test *)p)->actor;
}
static int remove_actor(void *p, MMI32 id)
{
    Test *t = p;
    ++t->removeActor;
    return id == 7 && t->fail != FAIL_ADD;
}
static void nuked(void *p)
{
    ++((Test *)p)->nuked;
}
static void *new_caption(void *p, const void *bounds, int story)
{
    Test *t = p;
    note(t, NEW_CAPTION);
    if (bounds != t || story != 1 || t->fail == FAIL_CAPTION)
        return 0;
    t->captions[0].refs = 1;
    return &t->captions[0];
}
static MMI32 default_font(void *p)
{
    note(p, DEFAULT_FONT);
    return 23;
}
static void caption_font(void *p, MMI32 value)
{
    Caption *c = p;
    note(c->test, FONT);
    c->font = value;
}
static int add_caption(void *p, void *q)
{
    Test *t = p;
    note(t, ADD_CAPTION);
    ++t->captionCount;
    if (t->fail == FAIL_CAPTION_ADD)
        return 0;
    ++((Caption *)q)->refs;
    return 1;
}
static void select_caption(void *p, void *q)
{
    Test *t = p;
    note(t, SELECT_CAPTION);
    t->selected = q;
}
static void attach(void *p)
{
    Caption *c = p;
    note(c->test, ATTACH);
    ++c->test->attached;
}
static void release_caption(void *p)
{
    Caption *c = p;
    note(c->test, CAPTION_RELEASE);
    --c->refs;
}
static void *selected_caption(void *p)
{
    return ((Test *)p)->selected;
}
static int remove_caption(void *p, void *q)
{
    Test *t = p;
    (void)q;
    ++t->removed;
    return t->fail != FAIL_CAPTION_EDIT;
}
static int hide_caption(void *p)
{
    Caption *c = p;
    ++c->test->hidden;
    return c->test->fail != FAIL_CAPTION_EDIT;
}
static int visible_caption(void *p)
{
    return ((Caption *)p)->visible;
}
static void *caption_at(void *p, MMI32 index)
{
    Test *t = p;
    t->query[t->queries++] = index;
    return index < 3 ? &t->captions[index] : 0;
}
static void missing(void *p)
{
    ++((Test *)p)->missing;
}
static void init(Test *t)
{
    MMMovieContentServices *s = &t->s;
    MMMovieEditServices *e = &s->edit;
    memset(t, 0, sizeof(*t));
    t->before.test = t;
    t->after.test = t;
    t->before.cache.file = &t->before;
    t->before.cache.services.live_writer = text_writer;
    t->name.buffer = t->name_buffer;
    t->name.unit = 1;
    mm_string_value_set(&t->name, " A", 2);
    t->actor.test = t;
    mm_actor_owner_init(&t->actor.owner);
    t->actor.owner.runtime.actor = 7;
    t->actor.owner.runtime.state.cel = 11;
    t->actor.owner.runtime.body = &t->body;
    t->actor.owner.runtime.scene = t;
    t->actor.owner.runtime.template_object = &t->actor;
    t->body.test = t;
    t->body.refs = t->template_refs = 1;
    t->actor.refs = 1;
    t->inserted.test = t;
    mm_actor_owner_init(&t->inserted.owner);
    t->data.resources = &t->before;
    t->data.actorIdLimit = 10;
    t->scenes.open = t;
    e->context = t;
    e->data = &t->data;
    e->scenes = &t->scenes;
    e->rollcall.context = t;
    e->rollcall.data = &t->data;
    e->rollcall.actor_id = actor_id;
    e->rollcall.set_actor_id = set_id;
    e->rollcall.actor_tag = actor_tag;
    e->rollcall.is_prop = is_prop;
    e->rollcall.is_text = is_prop;
    t->tags.retain = retain_tag_cache;
    t->tags.release = release_tag_cache;
    e->rollcall.tags = &t->tags;
    e->rollcall.changed = roll_changed;
    e->actors.context = t;
    e->actors.owner = actor_owner;
    e->actors.release = release_actor;
    e->actors.release_template = release_template;
    e->actors.retain_template = retain_template;
    e->actors.release_body = release_body;
    e->actors.tags = &t->tags;
    e->actor_undo = bind_history;
    e->subroute = bind_text_replay;
    e->costume = bind_costume;
    e->dirty = dirty;
    e->invalidate = invalidate;
    e->cache_tag = cache;
    e->long_op = long_op;
    e->new_actor = new_actor;
    e->add_actor = add_actor;
    e->selected_actor = selected_actor;
    e->remove_actor = remove_actor;
    e->actor_nuked = nuked;
    s->ensure = ensure;
    s->make_valid = valid;
    s->use_temp = temp;
    t->text_allocator.context = t;
    t->text_allocator.resize = allocate_text;
    t->text_allocator.release = release_text;
    t->text_host.allocator = &t->text_allocator;
    t->text_host.name_unit = 1;
    s->text_host = &t->text_host;
    s->text_generation.state = text_state;
    s->text_generation.length = text_length;
    s->text_generation.template_state = template_state;
    s->text_generation.table_allocator.resize = resize;
    s->text_generation.table_allocator.release = release;
    s->text_generation.material_new = text_material;
    s->tags = &t->tags;
    s->change_template = change;
    s->clone_text_body = clone_body;
    s->install_text_body = install_body;
    s->new_text_body = new_text_body;
    s->publish_text_body = publish_text_body;
    s->text_replayed = text_replayed;
    s->new_caption = new_caption;
    s->default_font = default_font;
    s->caption_font = caption_font;
    s->add_caption = add_caption;
    s->select_caption = select_caption;
    s->attach_caption = attach;
    s->release_caption = release_caption;
    s->selected_caption = selected_caption;
    s->caption_at = caption_at;
    s->hide_caption = hide_caption;
    s->remove_caption = remove_caption;
    s->visible_caption = visible_caption;
    s->missing_caption = missing;
    t->captions[0].test = t;
    t->captions[1].test = t;
    t->captions[2].test = t;
    t->captions[0].visible = t->captions[2].visible = 1;
}
static int material(void)
{
    Test t;
    MMTag output;
    MMMaterialServices services = {0};
    MMMaterialOwnerHost host = {0};
    MMMaterialOwner *owner;
    MMMaterialDescription stored;
    int written, fault;
    services.system = services.windows_system = MM_TEXT_WINDOWS;
    services.describe = describe_material;
    services.invalidate = invalidate_number;
    host.services = &services;
    owner = mm_material_owner_create(&host, MM_MATERIAL);
    CHECK(owner);
    for (fault = 0; fault < 3; ++fault)
    {
        init(&t);
        t.before.cache.services.live_writer = material_writer;
        t.fail = fault == 1 ? FAIL_ENSURE : fault == 2 ? FAIL_WRITE : 0;
        memset(&output, 0, sizeof(output));
        output.number = 999;
        CHECK(mm_movie_insert_material(owner, &output, &written, &t.s) == !fault);
        CHECK(written == !fault);
        CHECK(t.writes == (fault != 1) && t.archive.archive.index.count == (unsigned)!fault && !t.dirty && !t.invalidates);
        if (written)
        {
            CHECK(output.sid == 0 && output.type == MM_MATERIAL_CHUNK && output.number == 0);
            CHECK(mm_material_header_read(t.archive.descriptor, 0, MM_TEXT_WINDOWS, &stored));
            CHECK(stored.colour == 0x123456 && stored.index_base == 32 && stored.index_range == 7);
        }
        else
            CHECK(output.number == 999);
        if (!fault)
        {
            CHECK(t.refs == 1 && output.cache == &t.before);
            mm_tag_close(&output, &t.tags);
        }
        CHECK(!t.refs);
    }
    mm_material_owner_release(owner);
    return 0;
}
static int inserting(void)
{
    Test t;
    MMTag font;
    int fault;
    const int faults[] = {0, FAIL_TEXT, FAIL_VALID, FAIL_TEMP, FAIL_WRITE, FAIL_CACHE, FAIL_ACTOR, FAIL_ADD};
    memset(&font, 0, sizeof(font));
    font.sid = 123;
    for (fault = 0; fault < (int)(sizeof(faults) / sizeof(*faults)); ++fault)
    {
        init(&t);
        t.fail = faults[fault];
        CHECK(mm_movie_insert_text(&t.name, 4, &font, &t.s) == !fault);
        CHECK(!t.textRefs && !t.refs && t.opened == t.closed && t.dirty == !fault && t.invalidates == !fault);
        CHECK(t.inserted.refs == !fault && t.cacheBegin == t.cacheEnd);
        if (t.fail != FAIL_TEXT && t.fail != FAIL_VALID && t.fail != FAIL_TEMP)
            CHECK(t.writtenResources == &t.before);
        if (!fault || t.fail == FAIL_CACHE || t.fail == FAIL_ACTOR || t.fail == FAIL_ADD)
            CHECK(t.openedResources == &t.after);
        if (!fault)
        {
            const int prefix[] = {NEW_TEXT, VALID, TEMP, WRITE, TEXT_RELEASE, OPEN, ACTOR_RELEASE, DIRTY, CLOSE};
            MMTextDescriptor saved;
            CHECK(t.n == sizeof(prefix) / sizeof(prefix[0]) && !memcmp(t.events, prefix, sizeof(prefix)) && t.bars);
            CHECK(t.archive.archive.index.count == 3 && !t.archive.archive.file_refs &&
                  !memcmp(t.archive.archive.name, "\003\003\002 A", 6));
            CHECK(mm_text_decode_descriptor(t.archive.descriptor, 0, &saved) && saved.shape == 4 && saved.font.sid == 123);
            release_actor(&t, &t.inserted);
        }
    }
    return 0;
}
static int changing(void)
{
    Test t;
    MMTag font;
    MMRollCallActor row;
    char long_name[161];
    const void *name;
    MMU32 length;
    int fault;
    const MMActorCostumeBatch empty = {0};
    const MMActorCostumeBatch preview = {NULL, 2, read_costume};
    const int faults[] = {0, FAIL_TEXT, FAIL_VALID, FAIL_TEMP, FAIL_WRITE, FAIL_BODY, FAIL_TEMPLATE,
                          FAIL_COSTUME, FAIL_APPEND, FAIL_HISTORY, FAIL_REGISTER};
    memset(&font, 0, sizeof(font));
    memset(long_name, 'X', sizeof(long_name) - 1);
    long_name[sizeof(long_name) - 1] = 0;
    font.sid = 123;
    for (fault = 0; fault < (int)(sizeof(faults) / sizeof(*faults)); ++fault)
    {
        MMActorTrack original;
        const MMActorCostumeBatch *costumes = NULL;
        init(&t);
        CHECK(seed_rollcall(&t));
        CHECK(mm_actor_track_create(&t.actor.owner.track, NULL, 0, NULL));
        original = t.actor.owner.track;
        t.fail = faults[fault];
        if (t.fail == FAIL_APPEND)
            mm_string_value_set(&t.name, long_name, sizeof(long_name) - 1);
        if (t.fail == FAIL_HISTORY || t.fail == FAIL_REGISTER)
            costumes = &empty;
        if (t.fail == FAIL_COSTUME)
            costumes = &preview;
        CHECK(mm_movie_change_text(&t.actor, &t.name, 4, &font, costumes, &t.s) == !fault);
        CHECK(!t.textRefs && t.refs == (fault ? 0 : 2) && t.dirty == !fault && !t.invalidates);
        CHECK(!t.releases && t.installed == !fault);
        CHECK(t.roll_changes == !fault);
        CHECK(t.actor.owner.runtime.body == &t.body && t.body.refs == 1 && !t.staged_body.refs && t.template_refs == 1);
        CHECK(t.actor.owner.track.route == original.route && (t.actor.owner.track.events == original.events) == !!fault);
        CHECK(t.data.actors.count == (MMU32)(1 + !fault) &&
              t.data.actorIdLimit == (!fault || t.fail == FAIL_APPEND || t.fail == FAIL_HISTORY ||
                                      t.fail == FAIL_REGISTER ? 11 : 10));
        if (!fault)
        {
            const int suffix[] = {SET_ID, OPEN, INSTALL_BODY, ROLL_CHANGED, CLOSE, DIRTY};
            CHECK(mm_rollcall_table_extra(&t.data.actors, 0, &row));
            CHECK(t.actor.owner.runtime.actor == 10 && t.actor.owner.runtime.state.cel == 99 &&
                  t.body.shape == 99 && row.data.reference_count == 1);
            CHECK(t.n >= 6 && !memcmp(t.events + t.n - 6, suffix, sizeof(suffix)));
            CHECK(mm_rollcall_table_name(&t.data.actors, 1, &name, &length) && length == 2 && !memcmp(name, " A", length));
            CHECK(mm_rollcall_table_extra(&t.data.actors, 1, &row));
            font = mm_movie_rollcall_tag(&row);
            mm_tag_close(&font, &t.tags);
            font.sid = 123;
        }
        if (fault)
        {
            CHECK(mm_rollcall_table_extra(&t.data.actors, 0, &row));
            CHECK(t.actor.owner.runtime.actor == 7 && t.actor.owner.runtime.state.cel == 11 &&
                  !t.body.shape && row.data.reference_count == 2);
            CHECK(t.costume_attempts == (t.fail == FAIL_COSTUME ? 2 : 0) &&
                  mm_actor_events_count(t.actor.owner.track.events) == 0);
        }
        mm_tag_close(&t.actor.owner.runtime.template_tag, &t.tags);
        mm_actor_track_dispose(&t.actor.owner.track, NULL);
        CHECK(!t.refs && mm_rollcall_table_dispose(&t.data.actors) == MM_STORAGE_OK);
    }
    init(&t);
    mm_string_value_set(&t.name, "   ", 3);
    CHECK(mm_movie_change_text(&t.actor, &t.name, 4, NULL, NULL, &t.s) && t.removeActor == 1 && t.nuked == 1);
    CHECK(!t.writes && t.dirty == 1 && t.bars);
    init(&t);
    mm_string_value_clear(&t.name);
    t.fail = FAIL_ADD;
    CHECK(!mm_movie_change_text(&t.actor, &t.name, 4, NULL, NULL, &t.s) && !t.dirty && !t.nuked && !t.writes);
    init(&t);
    mm_string_value_set(&t.name, "\t", 1);
    CHECK(seed_rollcall(&t));
    CHECK(mm_actor_track_create(&t.actor.owner.track, NULL, 0, NULL));
    CHECK(mm_movie_change_text(&t.actor, &t.name, 4, &font, NULL, &t.s) && !t.removeActor && t.writes == 1);
    CHECK(mm_rollcall_table_extra(&t.data.actors, 1, &row));
    font = mm_movie_rollcall_tag(&row);
    mm_tag_close(&font, &t.tags);
    mm_tag_close(&t.actor.owner.runtime.template_tag, &t.tags);
    mm_actor_track_dispose(&t.actor.owner.track, NULL);
    CHECK(mm_rollcall_table_dispose(&t.data.actors) == MM_STORAGE_OK);
    return 0;
}
static void bind_undo_runtime(void *, MMSceneRuntimeServices *);
static void bind_undo_scene_content(void *, MMSceneContentServices *);
static int with_undo_scenes(void *p, MMMovieSceneOperation operation, void *request)
{
    MMMovieSceneServices services = {0};
    services.state = &((Test *)p)->undo_scenes;
    services.bind_runtime = bind_undo_runtime;
    services.bind_content = bind_undo_scene_content;
    return operation(request, &services);
}
static void undo_notice(void *p, int notice, int value)
{
    Test *t = p;
    (void)value;
    if (notice == MM_SCENE_INVALIDATE)
    {
        /* Replay must use the scene published by the seek. */
        t->undo_scenes.open = &t->undo_scene;
    }
    else
        assert(notice == MM_SCENE_RESET_PAUSE || notice == MM_SCENE_SOUND_INDICATOR);
}
static int undo_idle(void *p) { (void)p; return 0; }
static void bind_undo_actor_playback(void *actor, MMActorPlaybackServices *out)
{
    MMActorPlaybackServices playback = {0};
    playback.owner = &((Actor *)actor)->owner;
    playback.timeline.motion = mm_actor_track_motion_services();
    *out = playback;
}
static void bind_undo_runtime(void *scene, MMSceneRuntimeServices *out)
{
    MMSceneOwner *owner = scene;
    MMSceneRuntimeServices runtime = {0};
    runtime.context = owner->movie;
    runtime.events.owner = owner;
    runtime.events.bind_actor_playback = bind_undo_actor_playback;
    runtime.playing = runtime.recording = undo_idle;
    runtime.notice = undo_notice;
    *out = runtime;
}
static MMI32 undo_actor_id(void *p, void *actor) { (void)p; return actor_id(actor); }
static int undo_view_mode(void *p) { (void)p; return -1; }
static void bind_undo_scene_content(void *scene, MMSceneContentServices *out)
{
    MMSceneOwner *owner = scene;
    Test *t = owner->movie;
    MMSceneContentServices content = {0};
    assert(owner == &t->undo_scene);
    content.context = t;
    content.events.owner = owner;
    content.actor_id = undo_actor_id;
    content.selection.view_mode = undo_view_mode;
    *out = content;
}
static void bind_undo_movie_content(void *p, void *movie, MMMovieContentServices *out)
{
    assert(p == movie);
    *out = ((Test *)p)->s;
}
static MMFrameSoundQueue *undo_queue(void *p) { return &((Test *)p)->undo_sounds; }
static int text_history(void)
{
    Test t;
    const MMTag font = {123, NULL, 0, 0};
    const MMActorCostumeBatch preview = {NULL, 1, read_costume};
    MMActorUndoServices undo_services = {0};
    MMActorOwner *actor;
    MMActorTrack original;
    MMActorRuntime live;
    MMActorEventTable *events;
    void *member;
    MMRollCallActor row;
    MMTag prune;
    const void *name;
    MMU32 count;
    MMI32 frame = 4;
    int i;
    const int faults[] = {FAIL_BODY, FAIL_REPLAY};
    init(&t);
    undo_services.context = &t;
    undo_services.runtime.with_scenes = with_undo_scenes;
    undo_services.bind_movie_content = bind_undo_movie_content;
    undo_services.runtime.sound_queue = undo_queue;
    undo_services.actors = t.s.edit.actors;
    member = &t.actor;
    t.undo_scenes.open = &t.seek_scene;
    t.undo_scene.movie = t.seek_scene.movie = &t;
    t.undo_scene.members[MM_SCENE_ACTORS].count = 1;
    t.undo_scene.members[MM_SCENE_ACTORS].storage.buffers[0].data = (unsigned char *)&member;
    t.undo_scene.data.firstFrame = t.undo_scene.data.currentFrame = t.undo_scene.data.lastFrame = frame;
    t.undo_scene.runtime.disabled = MM_SCENE_EFFECT_ACTORS;
    t.seek_scene.data.firstFrame = t.seek_scene.data.currentFrame = 1;
    t.seek_scene.data.lastFrame = frame;
    t.seek_scene.runtime.disabled = MM_SCENE_EFFECT_ACTORS;
    actor = &t.actor.owner;
    CHECK(seed_rollcall(&t));
    CHECK(mm_actor_track_create(&actor->track, NULL, 0, NULL));
    original = actor->track;
    CHECK(mm_movie_change_text(&t.actor, &t.name, 4, &font, &preview, &t.s));
    t.undo_base.movie = &t;
    t.undo_base.scene = 0;
    t.undo_base.frame = frame;
    CHECK(t.registered && !t.undo.actor && t.undo.actor_id == 10 && t.undo.text.actor == 7 &&
          t.undo.text.events.track.events == original.events && !t.undo.text.events.track.route);
    CHECK(actor->track.route == original.route && actor->track.events != original.events &&
          mm_actor_events_count(actor->track.events) == 1 && t.template_refs == 2 && t.refs == 2);
    live = actor->runtime;
    events = actor->track.events;
    for (i = 0; i < (int)(sizeof(faults) / sizeof(*faults)); ++i)
    {
        t.fail = faults[i];
        CHECK(!mm_actor_undo_toggle(&t.undo, &undo_services) && t.undo.actor_id == 10);
        CHECK(t.undo_scenes.open == &t.undo_scene && t.seek_scene.data.currentFrame == frame);
        CHECK(actor->runtime.body == live.body && actor->runtime.actor == live.actor &&
              actor->runtime.state.cel == live.state.cel && actor->track.events == events &&
              t.undo.text.events.track.events == original.events && t.undo.text.actor == 7 &&
              t.template_refs == 2 && t.refs == 2 && !t.replayed && !t.replay_body.refs);
        CHECK(mm_movie_rollcall_find(&t.data.actors, 7, &row) == 0 && row.data.reference_count == 1);
        CHECK(mm_movie_rollcall_find(&t.data.actors, 10, &row) == 1 && row.data.reference_count == 1);
    }
    t.fail = 0;
    CHECK(mm_actor_undo_toggle(&t.undo, &undo_services) && t.undo.actor_id == 7);
    CHECK(t.replayed == 1 && actor->runtime.actor == 7 && t.undo.text.actor == 10 &&
          actor->runtime.state.frame == frame && actor->track.route == original.route &&
          mm_actor_events_count(actor->track.events) == 0 && t.undo.text.events.track.events == events);
    CHECK(mm_movie_rollcall_find(&t.data.actors, 7, &row) == 0 && row.data.reference_count == 2);
    CHECK(mm_movie_rollcall_find(&t.data.actors, 10, &row) == 1 && row.data.reference_count == 0);
    prune = mm_movie_rollcall_tag(&row);
    mm_tag_close(&prune, &t.tags);
    CHECK(mm_rollcall_table_delete(&t.data.actors, 1));
    CHECK(mm_actor_undo_toggle(&t.undo, &undo_services) && t.undo.actor_id == 10);
    CHECK(t.replayed == 2 && actor->runtime.actor == 10 && t.undo.text.actor == 7 &&
          actor->runtime.state.frame == frame && actor->track.route == original.route &&
          mm_actor_events_count(actor->track.events) == 1 && t.data.actorIdLimit == 11);
    CHECK(mm_movie_rollcall_find(&t.data.actors, 7, &row) == 0 && row.data.reference_count == 1);
    CHECK(mm_movie_rollcall_find(&t.data.actors, 10, &row) == 1 && row.data.reference_count == 1);
    CHECK(mm_movie_rollcall_name(&t.data.actors, 10, &name, &count) && count == 2 && !memcmp(name, " A", count));
    mm_actor_undo_dispose(&t.undo, &undo_services);
    CHECK(t.template_refs == 1 && !t.undo.text.template_object && !t.undo.text.events.track.events);
    prune = mm_movie_rollcall_tag(&row);
    mm_tag_close(&prune, &t.tags);
    mm_tag_close(&actor->runtime.template_tag, &t.tags);
    mm_actor_track_dispose(&actor->track, &t.tags);
    mm_actor_sounds_dispose(&actor->sounds);
    CHECK(!t.refs && mm_rollcall_table_dispose(&t.data.actors) == MM_STORAGE_OK);
    return 0;
}

static int captions(void)
{
    Test t;
    int fault, hide;
    for (fault = 0; fault < 3; ++fault)
    {
        init(&t);
        t.fail = fault == 1 ? FAIL_CAPTION : fault == 2 ? FAIL_CAPTION_ADD : 0;
        CHECK(mm_movie_insert_caption(&t, 1, &t.s) == !fault);
        CHECK(t.captions[0].refs == !fault && t.attached == !fault && !t.dirty);
        CHECK(t.captionCount == (fault != 1));
        if (!fault)
        {
            const int events[] = {NEW_CAPTION,    DEFAULT_FONT, FONT,           ADD_CAPTION,
                                  SELECT_CAPTION, ATTACH,       CAPTION_RELEASE};
            CHECK(t.captions[0].font == 23 && t.selected == &t.captions[0] && t.n == 7 &&
                  !memcmp(t.events, events, sizeof(events)));
        }
        else
            CHECK(!t.selected);
    }
    for (hide = 0; hide < 2; ++hide)
        for (fault = 0; fault < 3; ++fault)
        {
            init(&t);
            if (fault != 1)
                t.selected = &t.captions[2];
            t.fail = fault == 2 ? FAIL_CAPTION_EDIT : 0;
            CHECK(mm_movie_remove_caption(hide, &t.s) == !fault);
            CHECK(t.missing == (fault == 1) && t.hidden == (hide && fault != 1) && t.removed == (!hide && fault != 1));
        }
    init(&t);
    mm_movie_select_caption(-1, &t.s);
    CHECK(!t.queries && !t.selected);
    mm_movie_select_caption(1, &t.s);
    CHECK(t.queries == 3 && t.query[0] == 0 && t.query[1] == 1 && t.query[2] == 2 && t.selected == &t.captions[2]);
    t.queries = 0;
    mm_movie_select_caption(2, &t.s);
    CHECK(t.queries == 4 && t.query[3] == 3 && t.selected == &t.captions[2]);
    t.queries = 0;
    mm_movie_select_caption(0, &t.s);
    CHECK(t.queries == 1 && t.selected == &t.captions[0]);
    return 0;
}
int main(void)
{
    if (material() || inserting() || changing() || text_history() || captions())
        return 1;
    puts("Movie material/text/caption transactions and failure cleanup passed");
    return 0;
}
