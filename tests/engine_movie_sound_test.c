#include "mm/movie_sound.h"
#include "mm/filename_owned.h"
#include "mm/sound_resource.h"
#include "mm/studio_sound_browser.h"
#include "mm/text.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "chunk_seed_fixture.h"
#include "engine_sound_lookup_fixture.h"
#include "tag_copy_fixture.h"
#define CHECK(c) do { if (!(c)) { fprintf(stderr,"movie sound check %d: %s\n",__LINE__,#c); exit(1); } } while (0)
#define M MM_SOUND_MOVIE
#define S MM_SOUND_SCENE
#define A MM_SOUND_CHUNK
typedef struct Fixture Fixture;
/* Graph observers and payload I/O share the archive's address. */
typedef struct File { TagCopyFile archive; Fixture *f; int refs,midi; } File;
struct Fixture
{
    File a,b,source,*current,*last_destination; MMMovieSoundServices s; MMTagServices tags; MMTag *original;
    int reads,views,enums,scene_rows,adopts,opens,closes,source_bindings,ensures,temps,copies,waves,deleted,flushed,gc,kinds;
    int fail_entry,fail_enum,fail_scene,fail_adopt,fail_tag,fail_ensure,fail_copy,fail_temp,fail_save,bad_sound,move_cache;
    int missing_copy;
    MMU32 fault_parent;
    const char *expected_title;
    MMU32 last_slot,deleted_number; MMI32 style; int diagnostic[MM_SOUND_DELETE_FAILED + 1];
};
static void edge(File *file, MMU32 type, MMU32 number, MMU32 child_type, MMU32 child, MMU32 slot)
{
    fixture_chunk_seed_link(&file->archive.index, type, number, child_type, child, slot);
}
static void read_state(void *p,MMMovieSoundState *state)
{ Fixture *f=(Fixture *)p; ++f->reads; state->cache=f->current; state->movie=10; state->scene=0; }
static int graph_entry(void *p, MMU32 position, MMChunkEntry *entry)
{
    const ChunkIndexFixture *index = p;
    const File *file = index->observer;
    return !file->f->fail_entry && fixture_chunk_entry(p, position, entry);
}
static int graph_child(void *p, MMU32 parent, MMU32 position, MMChunkChild *out)
{
    const ChunkIndexFixture *index = p;
    const File *file = index->observer;
    Fixture *f = file->f;
    MMU32 parent_type;
    CHECK(parent < index->count);
    parent_type = index->rows[parent].entry.type;
    if ((!f->fault_parent || f->fault_parent == parent_type) && ++f->enums == f->fail_enum)
        return 0;
    if (!fixture_chunk_child(p, parent, position, out))
        return 0;
    if (parent_type == M && out->type == S)
    {
        ++f->scene_rows;
        if (f->reads == f->fail_scene)
            return 0;
    }
    return 1;
}
static int insert_child(void *p, MMU32 parent, MMU32 position, const MMChunkChild *child)
{
    const ChunkIndexFixture *index = p;
    File *file = index->observer;
    Fixture *f = file->f;
    ++f->adopts;
    f->last_slot = child->slot;
    f->last_destination = file;
    return !f->fail_adopt && fixture_chunk_insert_link(p, parent, position, child);
}
static MMChunkEdit edit_index(void *p)
{
    File *file = p;
    MMChunkEdit edit = fixture_chunk_edit(&file->archive.index);
    ++file->f->views;
    edit.entry = graph_entry;
    edit.child = graph_child;
    edit.insert_child = insert_child;
    return edit;
}
static void retain_cache(void *p)
{
    File *cache = p;
    Fixture *f = cache->f;
    if (f->original)
        CHECK(f->original->cache == &f->a && f->original->number == 999);
    ++f->opens;
    ++cache->refs;
}
static void release_cache(void *p)
{
    File *cache = p;
    Fixture *f = cache->f;
    if (f->original)
        CHECK(f->opens == 1 && f->b.refs == 2 && cache == &f->a && f->original->cache == cache);
    ++f->closes;
    --cache->refs;
}
static MMChunkEndpoint bind_target(void *p, MMChunkFileCopy *binding)
{
    File *file = p;
    file->f->last_destination = file;
    return tag_copy_file_endpoint(&file->archive, binding);
}
static MMChunkEndpoint bind_cache(void *p, MMResourceChunkCopy *binding)
{
    const MMChunkEndpoint denied = {0};
    File *file = p;
    ++file->f->source_bindings;
    return file->f->fail_tag || file->f->fail_copy ? denied : tag_copy_file_endpoint(&file->archive, &binding->live);
}
static void missing_copy(void *p) { ++((Fixture *)p)->missing_copy; }
static void invalidate_number(MMU32 *out) { *out = 400; }
static int ensure(void *p)
{ Fixture *f=(Fixture *)p; ++f->ensures; if (f->fail_ensure) return 0; if (f->move_cache) f->current=&f->b; return 1; }
static int temp(void *p)
{ Fixture *f=(Fixture *)p; ++f->temps; if (f->fail_temp) return 0; if (f->move_cache) f->current=&f->b; return 1; }
static void erase_chunk(void *p, const MMChunkEntry *entry)
{
    Fixture *f = ((File *)p)->f;
    CHECK(entry->type == A);
    ++f->deleted;
    f->deleted_number = entry->number;
}
static int save_file(void *p,MMU32 creator)
{ Fixture *f=((File *)p)->f; CHECK(creator==MM_SOUND_CREATOR && f->adopts==1); ++f->flushed; return !f->fail_save; }
static int path_separator(void *context, unsigned c)
{
    (void)context;
    return c == '/';
}
static MMReadStream read_import(void *p, MMFilenameValue *filename)
{
    File *file = p;
    Fixture *f = file->f;
    const char *path = file->midi ? "dir/theme.mid" : "dir/voice.wav";
    MMReadStream stream = {0};
    CHECK(file == &f->source && f->temps == 1);
    ++f->kinds;
    filename->state->type = file->midi ? 1 : 2;
    mm_string_value_set(&filename->path, path, (MMI32)strlen(path));
    return stream;
}
static MMArchiveWriter import_writer(void *p)
{
    File *file = p;
    MMArchiveWriter writer = {0};
    writer.edit.context = &file->archive.index;
    writer.big_endian = 1;
    return writer;
}
static int import_wave(void *p, const MMReadStream *stream, MMI32 style, const MMChunkNameValue *name,
                       MMU32 *out, const MMArchiveWriter *writer)
{
    const MMFilenameValue *filename = p;
    ChunkIndexFixture *index = writer->edit.context;
    File *file = index->observer;
    Fixture *f = file->f;
    const size_t count = strlen(f->expected_title);
    CHECK(filename->state->type == 2 && mm_string_value_equal(&filename->path, "dir/voice.wav", 13));
    CHECK(!writer->big_endian && !stream->length && name->characters == count);
    if (count)
        CHECK(name->bytes == count + 4 && !memcmp((const unsigned char *)name->wire + 3, f->expected_title, count + 1));
    else
        CHECK(!name->bytes && !name->wire);
    ++f->waves;
    ++f->copies;
    f->style = style;
    f->last_destination = file;
    *out = 400;
    if (f->fail_copy)
        return 0;
    fixture_chunk_add(index, A, *out);
    return 1;
}
static void bad_import(void *p) { ((Fixture *)p)->bad_sound = 1; }
static MMSoundFileImport sound_file(Fixture *f, const MMStringValue *title)
{
    static const MMFilenameValueHost paths = {NULL, NULL, path_separator, NULL, NULL, NULL};
    MMSoundFileImport source = {NULL, read_import, &paths, NULL, 1, MM_TEXT_WINDOWS,
                                MM_SOUND_FILE_AUTO, 1, import_wave};
    source.file = &f->source;
    source.title = title;
    return source;
}
static int import_file(Fixture *f, MMU32 *out, const MMStringValue *title)
{
    const MMSoundFileImport source = sound_file(f, title);
    return mm_movie_sound_import(&source, 34, out, &f->s);
}
static int has_bad(void *p) { return ((Fixture *)p)->bad_sound; }
static void mark_gc(void *p) { Fixture *f=(Fixture *)p; CHECK(f->flushed==1 && !f->fail_save); ++f->gc; }
static void diagnostic(void *p,int which) { Fixture *f=(Fixture *)p; CHECK(which>=0 && which<=MM_SOUND_DELETE_FAILED); ++f->diagnostic[which]; }
static void init(Fixture *f)
{
    MMMovieSoundServices *s;
    memset(f,0,sizeof(*f)); f->a.f=f->b.f=f->source.f=f; f->a.refs=f->b.refs=f->source.refs=1; f->current=&f->a;
    tag_copy_file_init(&f->a.archive);
    tag_copy_file_init(&f->b.archive);
    tag_copy_file_init(&f->source.archive);
    fixture_chunk_add(&f->source.archive.index, A, 123);
    edge(&f->a,M,10,S,20,0); edge(&f->a,S,20,A,100,0); edge(&f->a,S,20,99,999,1); edge(&f->a,S,20,A,101,2); edge(&f->a,M,10,A,100,0);
    edge(&f->b,M,10,S,20,0); edge(&f->b,S,20,A,102,3); edge(&f->b,M,10,A,101,0); edge(&f->b,M,10,A,102,1);
    fixture_chunk_add(&f->a.archive.index, A, 102);
    fixture_chunk_add(&f->b.archive.index, A, 100);
    f->a.archive.index.observer = &f->a;
    f->b.archive.index.observer = &f->b;
    f->a.archive.index.before_delete = f->b.archive.index.before_delete = erase_chunk;
    f->tags.context=f; f->tags.retain=retain_cache; f->tags.release=release_cache;
    f->tags.bind_target=bind_target; f->tags.bind_cache=bind_cache; f->tags.missing_chunk=missing_copy;
    s=&f->s; s->context=f; s->read=read_state; s->tags=&f->tags; s->edit=edit_index;
    s->ensure_autosave=ensure; s->use_temp=temp;
    s->invalidate_number=invalidate_number; s->save_cache=save_file;
    s->import_writer=import_writer; s->bad_import=bad_import; s->has_bad_sound_error=has_bad; s->mark_gc=mark_gc;
    f->expected_title = "voice.wav";
    s->diagnostic=diagnostic;
}
typedef struct SoundBrowserProbe
{
    char trace[24];
    size_t count;
    Fixture *movie;
    SoundLookupFixture resources;
    MMTag tag;
    int buttons[3], busy, begin_status, save_scope_failure, open_failure, tool_status, lookup_failure;
    int mounted, fetched;
    MMU32 sound_number;
    MMI32 style;
} SoundBrowserProbe;

static void browser_log(SoundBrowserProbe *probe, char event)
{
    CHECK(probe->count + 1 < sizeof(probe->trace));
    probe->trace[probe->count++] = event;
    probe->trace[probe->count] = 0;
}

static int browser_sound_save(void *context, MMMovieSoundOperation operation, void *args)
{
    SoundBrowserProbe *probe = context;
    CHECK(probe->busy == 1);
    browser_log(probe, 'D');
    return probe->save_scope_failure ? probe->save_scope_failure : operation(args, &probe->movie->s);
}

static int browser_open_sound(void *context, MMSoundFileImport *out)
{
    SoundBrowserProbe *probe = context;
    CHECK(probe->busy == 1);
    browser_log(probe, 'F');
    if (probe->open_failure)
        return probe->open_failure;
    *out = sound_file(probe->movie, NULL);
    return 1;
}

static int sound_browser_effect(void *context, MMStudioSoundBrowserEffect effect, MMStudioSoundBrowserRequest *request)
{
    static const char events[] = "VEBQTSWIAO!NL";
    SoundBrowserProbe *probe = context;
    CHECK((unsigned)effect < sizeof(events) - 1);
    browser_log(probe, events[effect]);
    switch (effect)
    {
    case MM_STUDIO_SOUND_BROWSER_ENSURE_CACHE:
        request->resources = (MMResourceCache *)&probe->movie->b;
        break;
    case MM_STUDIO_SOUND_BROWSER_READ_BUTTON:
        request->button = &probe->buttons[request->value];
        return probe->buttons[request->value];
    case MM_STUDIO_SOUND_BROWSER_QUEUE_PLAY_ONCE:
        CHECK(request->button == &probe->buttons[MM_STUDIO_SOUND_ONCE_BUTTON]);
        break;
    case MM_STUDIO_SOUND_BROWSER_SET_TOOL_TAG:
        probe->tag = request->tag;
        if (!request->tag.sid)
            CHECK(probe->movie->b.refs == 2);
        return probe->tool_status;
    case MM_STUDIO_SOUND_BROWSER_PLAY_PREVIEW:
        CHECK(mm_sound_owner_references(request->preview.sound) == 1 && request->preview.style == MM_SOUND_STYLE_EFFECT);
        CHECK(mm_sound_owner_binding(request->preview.sound)->cache == probe->resources.cache &&
              mm_sound_owner_binding(request->preview.sound)->number == probe->sound_number);
        CHECK(request->preview.volume == 23 && request->preview.priority == 1 && !request->preview.object);
        CHECK(!request->preview.loop && !request->preview.queued && !request->preview.actor && !request->preview.offset);
        break;
    case MM_STUDIO_SOUND_BROWSER_BUSY:
        probe->busy += request->value ? 1 : -1;
        return request->value ? probe->begin_status : 1;
    case MM_STUDIO_SOUND_BROWSER_HIGHLIGHT_COPY:
        CHECK(!probe->busy && probe->movie->flushed == 1);
        probe->tag = request->tag;
        probe->style = request->style;
        break;
    case MM_STUDIO_SOUND_BROWSER_ADD_FILE_ENTRY:
        CHECK(request->name && request->name->unit == 1 &&
              mm_string_value_equal(request->name, "voice.wav", 9));
        CHECK(probe->busy == 1 && probe->movie->flushed == 1 && probe->movie->gc == 1);
        CHECK(request->tag.number == 400 && !request->tag.sid && request->tag.type == MM_SOUND_TYPE);
        probe->style = request->style;
        break;
    default: break;
    }
    return 1;
}

static int sound_browser_mount(void *context, const MMTag *tag)
{
    SoundBrowserProbe *probe = context;
    CHECK(tag->sid == 6 && !tag->cache && tag->type == MM_SOUND_TYPE && tag->number == 0x80000315UL);
    ++probe->mounted;
    return 1;
}

static void sound_browser_describe(void *context, MMU32 number, MMSoundState *state)
{
    SoundBrowserProbe *probe = context;
    ++probe->fetched;
    probe->sound_number = number;
    state->resource.style = MM_SOUND_STYLE_EFFECT;
    state->resource.volume = 23;
}

static int sound_browser_guard(void *context, int (*operation)(void *), void *args)
{
    SoundBrowserProbe *probe = context;
    const int status = operation(args);
    return probe->lookup_failure ? probe->lookup_failure : status;
}

static void studio_sound_browser(void)
{
    Fixture fixture;
    SoundBrowserProbe probe = {0};
    MMStudioSoundBrowserServices services = {
        NULL, NULL, sound_browser_effect, 1, {0}, browser_sound_save, browser_open_sound
    };
    const MMFilenameValueHost filenames = {NULL, NULL, path_separator, NULL, NULL, NULL};
    MMFilenameOwned8 storage;
    const MMFilenameValue file = mm_filename_owned8_view(&storage, NULL);
    MMResourceCache *cache, *source;
    const char *selected_path = "dir/voice.wav";
    init(&fixture);
    probe.movie = &fixture;
    services.context = &probe;
    services.tags = &fixture.tags;
    cache = (MMResourceCache *)&fixture.a;
    source = (MMResourceCache *)&fixture.source;

    services.lookup = lookup_sound_open(&probe.resources, &probe, sound_browser_mount, sound_browser_describe);
    services.lookup.guard = sound_browser_guard;
    services.lookup.guard_context = &probe;
    CHECK(mm_studio_sound_preview(6, 0x80000315UL, probe.resources.cache, &services) == 1 && !strcmp(probe.trace, "S"));
    CHECK(probe.mounted == 1 && probe.fetched == 1 && probe.sound_number == 0x80000315UL);
    probe.count = 0;
    CHECK(mm_studio_sound_preview(0, 123, probe.resources.cache, &services) == 1 && !strcmp(probe.trace, "S"));
    CHECK(probe.mounted == 1 && probe.fetched == 2 && probe.sound_number == 123);
    probe.lookup_failure = -2;
    probe.count = 0;
    CHECK(mm_studio_sound_preview(0, 123, probe.resources.cache, &services) == -2 && !probe.count);
    CHECK(probe.fetched == 3 && probe.resources.destroyed == 3);
    lookup_sound_close(&probe.resources);

    probe.count = 0;
    probe.tool_status = -2;
    probe.buttons[MM_STUDIO_SOUND_ATTACH_BUTTON] = MM_STUDIO_SOUND_BUTTON_SELECTED;
    probe.buttons[MM_STUDIO_SOUND_ONCE_BUTTON] = MM_STUDIO_SOUND_BUTTON_IDLE;
    CHECK(mm_studio_sound_choose(MM_SOUND_STYLE_EFFECT, 0, 987, &cache, &services) == -2);
    CHECK(!strcmp(probe.trace, "VEBBT") && cache == (MMResourceCache *)&fixture.b && probe.tag.cache == cache);
    CHECK(fixture.b.refs == 1 && fixture.opens == 1 && fixture.closes == 1);
    probe.count = 0;
    probe.tool_status = 1;
    CHECK(mm_studio_sound_choose(MM_SOUND_STYLE_MUSIC, 6, 987, &cache, &services) == 1);
    CHECK(!strcmp(probe.trace, "VBBBQT") && probe.tag.sid == 6 && !probe.tag.cache);
    probe.count = 0;
    probe.buttons[MM_STUDIO_SOUND_LOOP_BUTTON] = MM_STUDIO_SOUND_BUTTON_SELECTED;
    CHECK(mm_studio_sound_choose(MM_SOUND_STYLE_MUSIC, 6, 987, &cache, &services) == 1 && !strcmp(probe.trace, "VBBT"));

    probe.count = 0;
    probe.begin_status = -3;
    CHECK(mm_studio_sound_copy_choice(MM_SOUND_STYLE_SPEECH, 0, 123, source, &services) == -3);
    CHECK(!strcmp(probe.trace, "WW") && !probe.busy);
    probe.count = 0;
    probe.begin_status = 1;
    probe.save_scope_failure = -2;
    CHECK(mm_studio_sound_copy_choice(MM_SOUND_STYLE_EFFECT, 0, 123, source, &services) == -2);
    CHECK(!strcmp(probe.trace, "WDW") && !probe.busy && !fixture.ensures);
    probe.count = 0;
    probe.save_scope_failure = 0;
    fixture.fail_save = 1;
    CHECK(mm_studio_sound_copy_choice(MM_SOUND_STYLE_EFFECT, 0, 123, source, &services) == 0);
    CHECK(!strcmp(probe.trace, "WDW") && !probe.busy && fixture.flushed == 1 && fixture.adopts == 1);
    probe.count = 0;
    init(&fixture);
    fixture.move_cache = 1;
    fixture_chunk_add(&fixture.b.archive.index, A, 123);
    CHECK(mm_studio_sound_copy_choice(MM_SOUND_STYLE_SPEECH, 0, 123, source, &services) == 1);
    CHECK(!strcmp(probe.trace, "WDWI") && !probe.busy && probe.tag.number == 0 && probe.style == MM_SOUND_STYLE_SPEECH);
    CHECK(fixture.last_destination == &fixture.b && fixture.last_slot == 2 && !fixture.gc);

    probe.count = 0;
    init(&fixture);
    file.state->type = 2;
    mm_string_value_set(&file.path, selected_path, (MMI32)strlen(selected_path));
    CHECK(mm_studio_sound_choose_file(MM_SOUND_STYLE_MUSIC, MM_STUDIO_SOUND_FILE_WAVE, &file, &filenames, &services) == 0);
    CHECK(!strcmp(probe.trace, "WW") && !probe.busy);
    probe.count = 0;
    probe.open_failure = -2;
    CHECK(mm_studio_sound_choose_file(MM_SOUND_STYLE_SPEECH, MM_STUDIO_SOUND_FILE_WAVE, &file, &filenames, &services) == -2);
    CHECK(!strcmp(probe.trace, "WFW") && !probe.busy && !fixture.temps);
    probe.count = 0;
    probe.open_failure = 0;
    fixture.fail_adopt = 1;
    CHECK(mm_studio_sound_choose_file(MM_SOUND_STYLE_SPEECH, MM_STUDIO_SOUND_FILE_WAVE, &file, &filenames, &services) == 0);
    CHECK(!strcmp(probe.trace, "WFDW") && !probe.busy && fixture.deleted == 1 && !fixture.gc);
    probe.count = 0;
    init(&fixture);
    CHECK(mm_studio_sound_choose_file(MM_SOUND_STYLE_SPEECH, MM_STUDIO_SOUND_FILE_WAVE, &file, &filenames, &services) == 1);
    CHECK(!strcmp(probe.trace, "WFDAW") && !probe.busy && probe.style == MM_SOUND_STYLE_SPEECH);
    CHECK(fixture.temps == 1 && fixture.waves == 1 && fixture.last_destination == &fixture.a);
}

typedef struct SoundListRow
{
    MMU32 number;
    long name_index;
} SoundListRow;

typedef struct SoundListProbe
{
    SoundLookupFixture resources;
    ChunkIndexFixture index;
    SoundListRow rows[8];
    long count;
    MMTag tool;
    MMU32 last_fetched;
    int invalid[7], confirmations, want_delete, invalidations, redraws, cleared, closed, fail_refresh;
} SoundListProbe;

static MMChunkAccess sound_list_access(void *context)
{
    SoundListProbe *probe = ((SoundLookupFixture *)context)->context;
    MMChunkAccess unavailable = {0};
    unavailable.count = 1;
    return probe->fail_refresh ? unavailable : fixture_chunk_access(&probe->index);
}

static int sound_list_name(void *context, MMU32 type, MMU32 number, void *wire, MMU32 capacity, MMU32 *bytes)
{
    static const unsigned char first[] = {3, 3, 3, 'A', 0xe9, 'z', 0};
    static const unsigned char last[] = {3, 3, 5, 'M', 'i', 'X', 'e', 'D', 0};
    static const unsigned char empty[] = {3, 3, 0, 0};
    const unsigned char *title;
    (void)context;
    CHECK(type == A);
    switch (number)
    {
    case 101: title = first; *bytes = sizeof(first); break;
    case 105: title = empty; *bytes = sizeof(empty); break;
    case 106: title = last; *bytes = sizeof(last); break;
    default: return 0;
    }
    CHECK(capacity >= *bytes);
    memcpy(wire, title, *bytes);
    return 1;
}

static int sound_list_external(void *context, const MMTag *tag)
{
    (void)context;
    (void)tag;
    return 0;
}

static int sound_list_locate(void *context, MMU32 type, MMU32 number, MMBlockFile *file, int *packed)
{
    SoundListProbe *probe = ((SoundLookupFixture *)context)->context;
    CHECK(number >= 100 && number <= 106);
    probe->last_fetched = number;
    return number != 100 && lookup_sound_locate(context, type, number, file, packed);
}

static void sound_list_describe(void *context, MMU32 number, MMSoundState *state)
{
    SoundListProbe *probe = context;
    state->resource.style = number == 102 ? MM_SOUND_STYLE_SPEECH : MM_SOUND_STYLE_EFFECT;
    state->invalid = (unsigned char)probe->invalid[number - 100];
}

static int sound_list_effect(void *context, MMStudioSoundBrowserEffect effect, MMStudioSoundBrowserRequest *request)
{
    SoundListProbe *probe = context;
    long index = request->index;
    switch (effect)
    {
    case MM_STUDIO_SOUND_BROWSER_FIND_VIEW: break;
    case MM_STUDIO_SOUND_BROWSER_LIST_COUNT: request->index = probe->count; break;
    case MM_STUDIO_SOUND_BROWSER_READ_ROW:
        CHECK(index >= 1 && index < probe->count);
        request->row_number = probe->rows[index].number;
        request->name_index = probe->rows[index].name_index;
        break;
    case MM_STUDIO_SOUND_BROWSER_REMOVE_ROW:
        CHECK(index >= 1 && index < probe->count);
        --probe->count;
        memmove(probe->rows + index, probe->rows + index + 1, (probe->count - index) * sizeof(probe->rows[0]));
        break;
    case MM_STUDIO_SOUND_BROWSER_SET_NAME_INDEX:
        CHECK(index >= 1 && index < probe->count);
        probe->rows[index].name_index = request->name_index;
        break;
    case MM_STUDIO_SOUND_BROWSER_ADD_ARCHIVE_ENTRY:
        CHECK(probe->count < 8 && request->name && request->name->unit == 1);
        if (request->tag.number == 101)
            CHECK(mm_string_value_equal(request->name, "A\xe9z", 3));
        else
            CHECK(request->tag.number == 106 && mm_string_value_equal(request->name, "MiXeD", 5));
        probe->rows[probe->count].number = request->tag.number;
        probe->rows[probe->count].name_index = probe->count;
        ++probe->count;
        break;
    case MM_STUDIO_SOUND_BROWSER_CONFIRM_DELETE:
        ++probe->confirmations;
        return probe->want_delete;
    case MM_STUDIO_SOUND_BROWSER_INVALIDATE:
        CHECK(mm_sound_owner_references(request->preview.sound) == 1 && request->tag.number == probe->last_fetched);
        CHECK(mm_sound_owner_binding(request->preview.sound)->number == request->tag.number);
        probe->invalid[request->tag.number - 100] = 1;
        ++probe->invalidations;
        break;
    case MM_STUDIO_SOUND_BROWSER_READ_TOOL_TAG: request->tag = probe->tool; break;
    case MM_STUDIO_SOUND_BROWSER_SET_TOOL_TAG:
        CHECK(request->tag.sid == -1);
        probe->tool = request->tag;
        ++probe->cleared;
        break;
    case MM_STUDIO_SOUND_BROWSER_FIND_TOOL_ROW:
        CHECK(request->tag.sid == 6 && request->tag.number == 101);
        request->index = 0;
        break;
    case MM_STUDIO_SOUND_BROWSER_REDRAW_AFTER_DELETE: ++probe->redraws; break;
    case MM_STUDIO_SOUND_BROWSER_CLOSE: ++probe->closed; break;
    default: return -1;
    }
    return 1;
}

static void studio_sound_browser_lists(void)
{
    SoundListProbe probe = {0};
    MMStudioSoundBrowserServices services = {NULL, NULL, sound_list_effect, 1, {0}, NULL, NULL};
    MMResourceCopyServices codec = {0};
    MMResourceCache *cache;
    long first = 3, selected = 0, i;
    services.context = &probe;
    services.lookup = lookup_sound_open(&probe.resources, &probe, sound_list_external, sound_list_describe);
    cache = probe.resources.cache;
    cache->services.live_chunks = sound_list_access;
    cache->services.live_name = sound_list_name;
    cache->services.locate = sound_list_locate;
    codec.text_unit = 1;
    codec.titles.encoding = MM_TEXT_WINDOWS;
    cache->services.copy = &codec;
    /* The stock row shares the same chunk number as a new local sound. */
    probe.count = 3;
    probe.rows[0].number = 101;
    probe.rows[1].number = 103;
    probe.rows[2].number = 104;
    for (i = 0; i < probe.count; ++i)
        probe.rows[i].name_index = i;
    for (i = 100; i <= 106; ++i)
        fixture_chunk_add(&probe.index, A, (MMU32)i);
    probe.invalid[3] = 1;
    CHECK(mm_studio_sound_refresh(MM_SOUND_STYLE_EFFECT, cache, 1, &services) == 1);
    CHECK(probe.count == 4 && probe.rows[0].number == 101 && probe.rows[1].number == 104 &&
          probe.rows[2].number == 101 && probe.rows[3].number == 106);
    for (i = 0; i < probe.count; ++i)
        CHECK(probe.rows[i].name_index == i);
    CHECK(mm_studio_sound_refresh(MM_SOUND_STYLE_EFFECT, cache, 1, &services) == 1 && probe.count == 4);

    CHECK(mm_studio_sound_delete(MM_SOUND_STYLE_EFFECT, cache, 1, &selected, &first, &services) == 0);
    CHECK(!probe.confirmations && !probe.invalidations);
    selected = 3;
    CHECK(mm_studio_sound_delete(MM_SOUND_STYLE_EFFECT, cache, 1, &selected, &first, &services) == 0);
    CHECK(probe.confirmations == 1 && !probe.invalidations && selected == 3 && first == 3);
    probe.want_delete = 1;
    probe.tool.number = 106;
    CHECK(mm_studio_sound_delete(MM_SOUND_STYLE_EFFECT, cache, 1, &selected, &first, &services) == 1);
    CHECK(probe.count == 3 && first == 2 && selected == -1 && probe.cleared == 1 && probe.redraws == 1);

    selected = 2;
    probe.tool.sid = 6;
    probe.tool.number = 101;
    CHECK(mm_studio_sound_delete(MM_SOUND_STYLE_EFFECT, cache, 1, &selected, &first, &services) == 1);
    CHECK(probe.count == 2 && first == 1 && selected == 0 && probe.cleared == 1 && probe.redraws == 2);

    selected = 1;
    probe.fail_refresh = 1;
    CHECK(mm_studio_sound_delete(MM_SOUND_STYLE_EFFECT, cache, 1, &selected, &first, &services) == 1);
    CHECK(probe.invalidations == 3 && probe.redraws == 2 && probe.closed == 1);
    lookup_sound_close(&probe.resources);
}

int main(void)
{
    Fixture f; MMTag tag; MMChunkEdit edit; MMChunkAccess graph; MMU32 out,parent; int valid,mode,result;
    init(&f); CHECK(mm_movie_sound_next_scene(&f.s)==1 && mm_movie_sound_next_movie(&f.s)==1);
    init(&f); f.fail_scene=1; CHECK(!mm_movie_sound_next_scene(&f.s));
    init(&f);
    edge(&f.a, S, 20, A, 102, 0); /* Two sounds at one slot occupy it once. */
    edit = edit_index(&f.a);
    graph = mm_chunk_edit_access(&edit);
    out = 777;
    CHECK(mm_movie_sound_free_slot(&graph, S, 20, &out) == MM_CHUNK_OK && out == 1);
    CHECK(mm_movie_sound_free_slot(&graph, S, 999, &out) == MM_CHUNK_NOT_FOUND && out == 1);
    f.fail_enum = f.enums + 1;
    CHECK(mm_movie_sound_free_slot(&graph, S, 20, &out) == MM_CHUNK_IO && out == 1);
    init(&f); edit=edit_index(&f.a); CHECK(mm_movie_sound_is_child(&edit,A,100,&f.s)); CHECK(!mm_movie_sound_is_child(&edit,A,102,&f.s));
    init(&f); edit=edit_index(&f.a); f.fail_enum=1; CHECK(!mm_movie_sound_is_child(&edit,A,100,&f.s) && f.diagnostic[0]==1);
    init(&f); edit=edit_index(&f.a); f.fail_enum=1; CHECK(mm_movie_sound_adopt(&edit,20,&f.s) && !f.adopts && f.diagnostic[0]==1);
    init(&f); edit=edit_index(&f.a); edge(&f.a,S,20,A,102,4); CHECK(mm_movie_sound_adopt(&edit,20,&f.s)); CHECK(f.adopts==2 && f.last_slot==2);
    init(&f); edit=edit_index(&f.a); f.fail_adopt=1; CHECK(!mm_movie_sound_adopt(&edit,20,&f.s) && f.adopts==1);
    /* An external graph still takes its candidate ID from the working file. */
    init(&f); edit=edit_index(&f.b); edge(&f.b,S,20,A,103,5); CHECK(mm_movie_sound_adopt(&edit,20,&f.s)); CHECK(f.last_slot==1 && f.last_destination==&f.b);
    graph = fixture_chunk_access(&f.b.archive.index);
    CHECK(mm_chunk_find(&graph, M, 10, &parent) == MM_CHUNK_OK);
    CHECK(mm_chunk_find_child(&graph, parent, 1, A, 102, &out) == MM_CHUNK_OK);
    CHECK(mm_chunk_find_child(&graph, parent, 1, A, 103, &out) == MM_CHUNK_OK);
    for (mode=0;mode<3;++mode)
    {
        init(&f); tag.sid=0; tag.cache=&f.a; tag.type=A; tag.number=mode==2?102:999; f.a.refs=2; f.original=&tag;
        result=mm_movie_sound_resolve(&tag,mode==1?4:3,MM_SOUND_NO_SCENE,&f.b,&f.s); CHECK(result==(mode!=1));
        if (mode==0) CHECK(tag.number==102 && tag.cache==&f.b && f.opens==1 && f.closes==1 && f.a.refs==1 && f.b.refs==2);
        else CHECK(tag.cache==&f.a && f.a.refs==2 && f.b.refs==1 && !f.opens && !f.closes);
    }
    init(&f); tag.sid=-1; tag.cache=&f.a; tag.number=999; CHECK(mm_movie_sound_resolve(&tag,999,MM_SOUND_NO_SCENE,&f.b,&f.s)); CHECK(!f.views);
    init(&f); tag.sid=0; f.fail_scene=1; CHECK(!mm_movie_sound_resolve(&tag,3,MM_SOUND_NO_SCENE,NULL,&f.s) && !f.opens);
    init(&f); tag.sid=0; tag.cache=&f.a; tag.type=A; tag.number=999; f.fail_scene=1;
    CHECK(!mm_movie_sound_resolve(&tag,999,20,NULL,&f.s) && !f.scene_rows && !f.opens);
    init(&f); tag.cache=&f.source; tag.number=123; f.source.refs=2; f.fail_tag=1;
    CHECK(!mm_movie_sound_save(&tag,&f.s) && tag.cache==&f.source && f.source.refs==2 && f.a.refs==1);
    f.fail_tag=0;
    CHECK(mm_movie_sound_save(&tag,&f.s) && f.source_bindings==2 && tag.cache==&f.a && tag.number==123 &&
          f.source.refs==1 && f.a.refs==2);
    init(&f); out=777; CHECK(mm_movie_sound_child(100,&out,&f.s) && out==0 && !f.adopts);
    init(&f); out=777; CHECK(mm_movie_sound_child(102,&out,&f.s) && out==1 && f.views==2 && f.adopts==1);
    init(&f); out=777; f.fail_adopt=1; CHECK(!mm_movie_sound_child(102,&out,&f.s) && out==1 && f.adopts==1);
    init(&f); out=777;
    CHECK(!mm_movie_sound_child(999,&out,&f.s) && out==1 && !f.adopts && f.diagnostic[MM_SOUND_MISSING_CHUNK]==1);
    init(&f); out=777; f.fail_enum=1; f.fault_parent=S; CHECK(!mm_movie_sound_child(102,&out,&f.s) && out==777 && !f.adopts);
    init(&f); out=777; f.fail_scene=2; CHECK(mm_movie_sound_child(102,&out,&f.s) && out==0 && f.adopts==1 && f.last_slot==0);
    init(&f); out=777; f.fail_ensure=1; CHECK(!mm_movie_sound_copy(&f.source,123,&out,&f.s) && out==777 && !f.reads && !f.source_bindings);
    init(&f); out=777; f.fail_copy=1; CHECK(!mm_movie_sound_copy(&f.source,123,&out,&f.s) && out==400 && !f.adopts && !f.deleted);
    init(&f); out=777; CHECK(!mm_movie_sound_copy(&f.source,124,&out,&f.s) && out==400 && f.missing_copy==1 && !f.adopts);
    init(&f); out=777; f.fail_adopt=1; CHECK(!mm_movie_sound_copy(&f.source,123,&out,&f.s) && out==123 && f.deleted==1 && f.deleted_number==123 && !f.flushed);
    init(&f); out=777; f.fail_save=1; CHECK(!mm_movie_sound_copy(&f.source,123,&out,&f.s) && out==123 && f.adopts==1 && !f.deleted && !f.gc);
    init(&f); out=777; f.move_cache=1; fixture_chunk_add(&f.b.archive.index,A,123);
    CHECK(mm_movie_sound_copy(&f.source,123,&out,&f.s) && out==0 && f.last_destination==&f.b && f.last_slot==2 && !f.gc && f.source_bindings==1);
    init(&f); out=777; f.fail_scene=2; CHECK(mm_movie_sound_copy(&f.source,123,&out,&f.s) && f.diagnostic[MM_SOUND_NO_CURRENT_SCENE]==1);
    for (mode = 0; mode < 3; ++mode)
    {
        unsigned char counted[257];
        MMStringValue title = {NULL, 1, NULL, NULL};
        title.buffer = counted;
        init(&f);
        if (mode)
        {
            f.expected_title = mode == 1 ? "Named sound" : "";
            mm_string_value_set(&title, f.expected_title, (MMI32)strlen(f.expected_title));
        }
        out = 777;
        CHECK(import_file(&f, &out, mode ? &title : NULL));
        CHECK(out == 400 && f.gc == 1 && f.waves == 1 && f.style == 34);
        CHECK(!f.ensures && f.temps == 1 && f.kinds == 1 && !f.source_bindings);
    }
    init(&f); f.source.midi=1; out=777;
    CHECK(!import_file(&f,&out,NULL) && out==777 && f.kinds==1 && f.bad_sound && !f.waves);
    CHECK(!f.diagnostic[MM_SOUND_CANNOT_COPY] && !f.adopts && !f.gc);
    init(&f); f.fail_temp=1; out=777;
    CHECK(!import_file(&f,&out,NULL) && out==777 && !f.copies && !f.kinds);
    for (mode=0;mode<2;++mode)
    {
        init(&f); f.fail_copy=1; f.bad_sound=mode; out=777;
        CHECK(!import_file(&f,&out,NULL));
        CHECK(out==400 && f.diagnostic[MM_SOUND_CANNOT_COPY]==!mode && !f.adopts && !f.gc);
    }
    init(&f); f.move_cache=1; out=777; CHECK(import_file(&f,&out,NULL));
    CHECK(f.last_destination==&f.a && f.current==&f.b && f.last_slot==2); /* Captured destination, refreshed slot source. */
    init(&f); f.fail_adopt=1; out=777; CHECK(!import_file(&f,&out,NULL) && f.deleted==1 && !f.gc);
    init(&f); f.fail_save=1; out=777; CHECK(!import_file(&f,&out,NULL) && f.flushed==1 && !f.deleted && !f.gc);
    init(&f); valid=1; CHECK(mm_movie_sound_unused(&valid,&f.s) && !valid && mm_movie_sound_unused(NULL,&f.s));
    edge(&f.a,A,102,99,500,0); CHECK(mm_movie_sound_unused(&valid,&f.s) && valid);
    init(&f); f.fail_entry=1; valid=1;
    CHECK(!mm_movie_sound_unused(&valid,&f.s) && !valid && f.diagnostic[MM_SOUND_BAD_CHUNK_ENUM]==1);
    init(&f); f.current=NULL; valid=1; CHECK(!mm_movie_sound_unused(&valid,&f.s) && !valid && !f.views);
    studio_sound_browser();
    studio_sound_browser_lists();
    puts("C89 movie sound integration checks passed"); return 0;
}
