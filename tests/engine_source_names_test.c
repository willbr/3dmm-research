#include "mm/source_names.h"
#include "mm/source_discovery.h"
#include "mm/movie_session.h"
#include "mm/tag.h"
#include "mm/text.h"
#include "chunk_edit_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
static void check(int ok, int line)
{
    if (!ok)
    {
        fprintf(stderr, "source names failed at %d\n", line);
        exit(1);
    }
}
#define CHECK(x) check((x), __LINE__)
typedef struct Memory
{
    int fail, live;
} Memory;
static void *resize(void *c, void *p, MMU32 old, MMU32 bytes, int priority)
{
    Memory *m = (Memory *)c;
    void *result;
    (void)old;
    (void)priority;
    if (m->fail)
        return NULL;
    result = realloc(p, bytes);
    if (result && !p)
        ++m->live;
    return result;
}
static void release(void *c, void *p, MMU32 bytes)
{
    (void)bytes;
    --((Memory *)c)->live;
    free(p);
}
static int equal(void *c, const void *a, MMU32 ac, const void *b, MMU32 bc)
{
    MMU32 i;
    (void)c;
    if (ac != bc)
        return 0;
    for (i = 0; i < ac; ++i)
        if (toupper(((const unsigned char *)a)[i]) != toupper(((const unsigned char *)b)[i]))
            return 0;
    return 1;
}
typedef struct Output
{
    unsigned char bytes[4096];
    int calls, fail;
} Output;
static int write_at(void *c, MMU32 offset, const void *data, size_t size)
{
    Output *o = (Output *)c;
    ++o->calls;
    if (o->calls == o->fail)
        return 0;
    CHECK(offset + size <= sizeof(o->bytes));
    memcpy(o->bytes + offset, data, size);
    return 1;
}
static int provider(void *c, const void *long_name, MMU32 lc, const void *short_name, MMU32 sc,
                    const MMFilenameValue *path)
{
    MMSourceNames *n = (MMSourceNames *)c;
    int i;
    char large[255];
    CHECK(lc == 4 && sc == 5 && path && path->state->type == MM_FILENAME_NIL);
    memset(large, 'x', sizeof(large));
    for (i = 10; i < 100; ++i)
        CHECK(mm_source_names_add(n, i, large, 255));
    CHECK(memcmp(long_name, "Long", 4) == 0 && memcmp(short_name, "SHORT", 5) == 0);
    mm_filename_owned_set_path(path, "/Long/", 6, NULL);
    path->state->type = MM_FILENAME_DIRECTORY;
    return MM_SOURCE_AVAILABLE;
}
typedef struct Input
{
    Memory *memory;
    int calls, diagnostics, swapped;
} Input;
static void get(void *c, MMU32 i, const void **text, MMU32 *count, MMI32 *sid)
{
    static const char large[255] = {0};
    Input *in = (Input *)c;
    ++in->calls;
    *text = "Merged";
    *count = 6;
    *sid = in->swapped ? 0x03000000 : (MMI32)(20 + i);
    if (i == 1 && in->memory)
    {
        in->memory->fail = 1;
        *count = 255;
        *text = large;
    }
}
static void diagnostic(void *c, MMI32 sid)
{
    CHECK(sid < 0);
    ++((Input *)c)->diagnostics;
}
static void names(void)
{
    MMSourceNames n, wide;
    Memory m = {0, 0};
    MMStorageAllocator allocator = {NULL, resize, release};
    MMU32 count, position;
    MMI32 sid;
    const void *text;
    MMSourceNameParts p;
    Output output;
    MMStorageWriter writer;
    unsigned char before[64];
    unsigned short word[] = {'A', '/', 'B', 0, 'C'};
    Input input;
    MMSourceNameInput merge;
    MMFilenameOwned8 path_storage;
    const MMFilenameValue path = mm_filename_owned8_view(&path_storage, NULL);
    allocator.context = &m;
    CHECK(mm_source_names_init(&n, 1, 1, 1, &allocator) == MM_STORAGE_OK);
    text = (void *)1;
    count = 99;
    CHECK(!mm_source_names_merged(&n, 1, &text, &count) && text == (void *)1 && count == 99);
    CHECK(mm_source_names_add(&n, 1, "Long/SHORT", 10));
    CHECK(mm_source_names_add(&n, 2, "Other/SHORT", 11));
    CHECK(mm_source_names_add(&n, 1, "ignored", 7) && n.count == 2);
    sid = 99;
    CHECK(mm_source_names_find_name(&n, "short", 5, equal, NULL, &sid) && sid == 1);
    CHECK(mm_source_names_find_name(&n, "OTHER/SHORT", 11, equal, NULL, &sid) && sid == 2);
    sid = 99;
    CHECK(!mm_source_names_find_name(&n, "missing", 7, equal, NULL, &sid) && sid == 99);
    position = 99;
    CHECK(!mm_source_names_find_id(&n, 99, &position) && position == 99);
    CHECK(!mm_source_names_merged(&n, 99, &text, &count) && count == 11 && memcmp(text, "Other/SHORT", 11) == 0);
    p = mm_source_name_split("A\0/B", 4, 1);
    CHECK(p.long_count == 4 && p.short_offset == 0 && p.short_count == 4);
    p = mm_source_name_split("A/B\0C", 5, 1);
    CHECK(p.long_count == 1 && p.short_offset == 2 && p.short_count == 1);
    p = mm_source_name_split("/Tail", 5, 1);
    CHECK(p.long_count == 0 && p.short_count == 4);
    p = mm_source_name_split("Head/", 5, 1);
    CHECK(p.long_count == 4 && p.short_count == 0);
    CHECK(mm_source_names_init(&wide, 2, 1, 0, NULL) == MM_STORAGE_OK);
    CHECK(mm_source_names_add(&wide, 8, word, 5));
    p = mm_source_name_split(word, 5, 2);
    CHECK(p.long_count == 1 && p.short_count == 1 && p.short_offset == 2);
    CHECK(mm_source_names_at(&wide, 0, &text, &count, &sid) && sid == 8 && count == 5 && !memcmp(text, word, 10));
    CHECK(mm_source_names_dispose(&wide) == MM_STORAGE_OK);
    memset(&output, 0, sizeof(output));
    writer.context = &output;
    writer.length = mm_source_names_wire_size(&n);
    writer.write_at = write_at;
    CHECK(n.count * 8 <= sizeof(before));
    memcpy(before, n.storage.buffers[1].data, n.count * 8);
    CHECK(mm_source_names_write(&n, &writer, 1) == MM_STORAGE_OK);
    CHECK(!memcmp(before, n.storage.buffers[1].data, n.count * 8));
    output.calls = 0;
    output.fail = 3;
    CHECK(mm_source_names_write(&n, &writer, 1) == MM_STORAGE_IO);
    CHECK(!memcmp(before, n.storage.buffers[1].data, n.count * 8) && n.storage.buffers[1].locks == 0);
    --writer.length;
    CHECK(mm_source_names_write(&n, &writer, 0) == MM_STORAGE_ARGUMENT);
    memset(&input, 0, sizeof(input));
    input.swapped = 1;
    merge.context = &input;
    merge.count = 1;
    merge.get = get;
    merge.invalid_sid = diagnostic;
    CHECK(mm_source_names_merge(&n, &merge, 1) && mm_source_names_find_id(&n, 3, NULL));
    CHECK(mm_source_names_resolve(&n, 99, NULL, provider, &n) == MM_SOURCE_LEGACY);
    mm_filename_owned_init(&path, NULL);
    CHECK(mm_source_names_resolve(&n, 1, &path, provider, &n) == MM_SOURCE_AVAILABLE);
    CHECK(path.state->type == MM_FILENAME_DIRECTORY && mm_string_value_equal(&path.path, "/Long/", 6));
    CHECK(mm_source_names_dispose(&n) == MM_STORAGE_OK && m.live == 0);
    CHECK(mm_source_names_init(&n, 1, 1, 0, &allocator) == MM_STORAGE_OK);
    input.swapped = 0;
    input.memory = &m;
    merge.count = 2;
    /* Force the second row to need a fresh payload allocation. Earlier merge rows remain. */
    CHECK(!mm_source_names_merge(&n, &merge, 0) && n.count == 1 && mm_source_names_find_id(&n, 20, NULL));
    m.fail = 0;
    CHECK(mm_source_names_dispose(&n) == MM_STORAGE_OK && m.live == 0);
}

typedef struct SourceMovie
{
    ChunkIndexFixture index;
    Output output;
    MMU32 length;
    int reads, conversions, diagnostics, truncated;
} SourceMovie;

static void source_access(void *p, MMChunkAccess *access)
{
    *access = fixture_chunk_access(&((SourceMovie *)p)->index);
}

static int source_root(void *p, void *request, MMU32 position, const MMChunkEntry *entry, void *out, MMU32 bytes)
{
    static const unsigned char header[] = {1, 0, 3, 3, 2, 0, 2, 0};
    (void)p;
    (void)request;
    (void)position;
    CHECK(entry->type == MM_MOVIE_CHUNK && entry->number == 7 && bytes == sizeof(header));
    memcpy(out, header, sizeof(header));
    return MM_MOVIE_OK;
}

static int source_payload(void *p, const MMChunkEntry *entry, MMMovieReceiveBytes receive, void *out)
{
    SourceMovie *movie = p;
    MMMemoryStream memory;
    const unsigned char rollcall = (unsigned char)entry->number;
    CHECK(entry->type == MM_ROLLCALL_CHUNK);
    if (entry->number != 4)
    {
        CHECK(mm_memory_stream_init(&memory, &rollcall, sizeof(rollcall)));
        return receive(out, &memory.stream);
    }
    ++movie->reads;
    CHECK(mm_memory_stream_init(&memory, movie->output.bytes, movie->length - movie->truncated));
    return receive(out, &memory.stream);
}

static int capture_rollcall(void *p, const MMReadStream *stream)
{
    unsigned char number;
    MMI32 *output = p;
    CHECK(stream->length == 1 && mm_read_exact(stream, 0, &number, sizeof(number)));
    if (*output < 0)
        return MM_MOVIE_IO;
    *output = number;
    return MM_MOVIE_OK;
}

static size_t widen_name(void *p, const void *input, size_t bytes, int encoding, void *text, size_t capacity)
{
    SourceMovie *movie = p;
    const unsigned char *source = input;
    unsigned short *out = text;
    size_t i;
    CHECK(encoding == MM_TEXT_MAC && bytes <= capacity);
    ++movie->conversions;
    for (i = 0; i < bytes; ++i)
        out[i] = source[i] == 0x8e ? 0xe9 : source[i];
    return bytes;
}

static void invalid_movie_sid(void *p, MMI32 sid)
{
    CHECK(sid == -3);
    ++((SourceMovie *)p)->diagnostics;
}

static void movie_names(void)
{
    const unsigned char accent[] = {'C', 'a', 'f', 0x8e};
    const unsigned char ansi[] = {'C', 'a', 'f', 0xe9};
    const unsigned short wide[] = {'C', 'a', 'f', 0xe9};
    const unsigned short one = 1;
    SourceMovie movie;
    MMMovieSessionGraph graph = {NULL, source_access, source_root, source_payload, NULL, NULL};
    MMMovieSession *session;
    MMChunkEdit edit;
    MMChunkChild link = {0x47535420UL, 0, 0};
    MMSourceNames wire, names;
    MMStorageWriter writer = {NULL, 0, write_at};
    char resolved[MM_MOVIE_SOURCE_NAME_BYTES];
    const void *text;
    MMU32 count, cursor;
    MMI32 sid, rollcall;
    memset(&movie, 0, sizeof(movie));
    graph.context = &movie;
    edit = fixture_chunk_edit(&movie.index);
    fixture_chunk_add(&movie.index, MM_MOVIE_CHUNK, 7);
    fixture_chunk_add(&movie.index, link.type, 0);
    fixture_chunk_add(&movie.index, link.type, 3);
    fixture_chunk_add(&movie.index, link.type, 4);
    CHECK(mm_chunk_adopt(&edit, MM_MOVIE_CHUNK, 7, &link, 1) == MM_CHUNK_OK);
    CHECK(mm_source_names_init(&names, 1, MM_TEXT_WINDOWS, 0, NULL) == MM_STORAGE_OK);
    CHECK(mm_movie_session_open_graph(&graph, NULL, NULL, &session) == MM_MOVIE_OK);
    CHECK(mm_movie_session_source_name(session, MM_MOVIE_RETAIL_SOURCE_ID, resolved) == MM_MOVIE_OK &&
          !strcmp(resolved, MM_MOVIE_RETAIL_SOURCE_NAME));
    CHECK(mm_source_names_merge_movie(&names, session, NULL, &movie, invalid_movie_sid) && !movie.reads);

    CHECK(mm_source_names_init(&wire, 1, MM_TEXT_MAC, 0, NULL) == MM_STORAGE_OK);
    CHECK(mm_source_names_add(&wire, 2, "Later", 5) && mm_source_names_add(&wire, 9, accent, 4) &&
          mm_source_names_add(&wire, -3, "", 0));
    writer.context = &movie.output;
    writer.length = movie.length = mm_source_names_wire_size(&wire);
    CHECK(mm_source_names_write(&wire, &writer, *(const unsigned char *)&one == 0) == MM_STORAGE_OK);
    CHECK(mm_source_names_dispose(&wire) == MM_STORAGE_OK);
    link.slot = 1;
    link.number = 4;
    CHECK(mm_chunk_adopt(&edit, MM_MOVIE_CHUNK, 7, &link, 1) == MM_CHUNK_OK);
    link.slot = MM_ROLLCALL_SLOT;
    link.number = 3;
    CHECK(mm_chunk_adopt(&edit, MM_MOVIE_CHUNK, 7, &link, 1) == MM_CHUNK_OK);
    cursor = 0;
    rollcall = -1;
    CHECK(mm_movie_session_visit_rollcall(session, &cursor, &rollcall, NULL, capture_rollcall) == MM_MOVIE_IO &&
          !cursor && rollcall == -1);
    rollcall = 99;
    CHECK(mm_movie_session_visit_rollcall(session, &cursor, &rollcall, NULL, capture_rollcall) == MM_MOVIE_OK &&
          rollcall == 0 && cursor == 1);
    CHECK(mm_movie_session_visit_rollcall(session, &cursor, &rollcall, NULL, capture_rollcall) == MM_MOVIE_OK &&
          rollcall == 3 && cursor == 2);
    CHECK(mm_movie_session_visit_rollcall(session, &cursor, &rollcall, NULL, capture_rollcall) ==
              MM_MOVIE_ASSET_NOT_FOUND && rollcall == 3 && cursor == 2);
    CHECK(mm_source_names_add(&names, 2, "First", 5));
    movie.truncated = 1;
    CHECK(!mm_source_names_merge_movie(&names, session, NULL, &movie, invalid_movie_sid) && names.count == 1);
    movie.truncated = 0;
    CHECK(mm_source_names_merge_movie(&names, session, NULL, &movie, invalid_movie_sid));
    CHECK(names.count == 3 && movie.reads == 2 && movie.diagnostics == 1 && !movie.conversions);
    CHECK(mm_source_names_at(&names, 0, &text, &count, &sid) && sid == 2 && count == 5 && !memcmp(text, "First", 5));
    CHECK(mm_source_names_at(&names, 1, &text, &count, &sid) && sid == 9 && count == 4 && !memcmp(text, ansi, 4));
    CHECK(mm_source_names_at(&names, 2, &text, &count, &sid) && sid == -3 && !count);
    CHECK(mm_source_names_dispose(&names) == MM_STORAGE_OK);

    CHECK(mm_source_names_init(&names, 2, MM_TEXT_UTF16_LE, 0, NULL) == MM_STORAGE_OK);
    CHECK(mm_source_names_merge_movie(&names, session, widen_name, &movie, invalid_movie_sid));
    CHECK(movie.conversions == 3 && movie.diagnostics == 2);
    CHECK(mm_source_names_at(&names, 1, &text, &count, &sid) && sid == 9 && count == 4 && !memcmp(text, wide, sizeof(wide)));
    CHECK(mm_source_names_dispose(&names) == MM_STORAGE_OK);
    CHECK(mm_movie_session_source_name(session, 9, resolved) == MM_MOVIE_OK && !strcmp(resolved, "Caf\xc3\xa9"));
    CHECK(mm_movie_session_source_name(session, MM_MOVIE_RETAIL_SOURCE_ID, resolved) == MM_MOVIE_OK &&
          !strcmp(resolved, "Later"));
    CHECK(mm_movie_session_source_name(session, 1234, resolved) == MM_MOVIE_ASSET_NOT_FOUND && !strcmp(resolved, "Later"));
    mm_movie_session_close(session);
}
typedef struct Discovery
{
    char log[128];
    unsigned unit;
    MMU32 drives;
    char drive, floppy, unreadable_drive;
    int used, access, supplied, ensure, long_ok, short_ok, media, suppressed;
} Discovery;

#define FLOPPY_KIND 4UL

static void event(Discovery *h, char c)
{
    CHECK(h->used < 127);
    h->log[h->used++] = c;
    h->log[h->used] = 0;
}

static void directory(const MMFilenameValue *path, const char *text)
{
    unsigned short wide[32];
    size_t count = strlen(text), i;
    CHECK(count < sizeof(wide) / sizeof(*wide));
    for (i = 0; i < count; ++i)
        wide[i] = (unsigned char)text[i];
    mm_filename_owned_set_path(path, path->path.unit == 1 ? (const void *)text : (const void *)wide,
                              (MMI32)count, NULL);
    path->state->type = MM_FILENAME_DIRECTORY;
}

static void native_path(char *text, const void *path, unsigned unit)
{
    size_t i;
    for (i = 0; i < 32; ++i)
    {
        unsigned ch = unit == 1 ? ((const unsigned char *)path)[i] : ((const unsigned short *)path)[i];
        CHECK(ch <= 0x7f);
        text[i] = (char)ch;
        if (!ch)
            return;
    }
    CHECK(0);
}

static void check_directory(const MMFilenameValue *path, const char *expected)
{
    char text[32];
    CHECK(path->state->type == MM_FILENAME_DIRECTORY);
    native_path(text, (const unsigned char *)path->path.buffer + path->path.unit, path->path.unit);
    CHECK(!strcmp(text, expected));
}

static int access_source(void *context, MMI32 sid, const MMFilenameValue *path)
{
    Discovery *h = context;
    CHECK(sid == 1 || sid == 2);
    event(h, 'a');
    if (h->supplied)
        directory(path, "P:\\Provider\\");
    return h->access;
}

static int is_separator(void *context, unsigned ch)
{
    (void)context;
    return ch == '\\';
}

static unsigned separator(void *context)
{
    (void)context;
    return '\\';
}

static int directory_info(void *context, const void *path, MMFilenameInfo *out)
{
    Discovery *h = context;
    char text[32];
    native_path(text, path, h->unit);
    CHECK(h->media == h->suppressed);
    CHECK(text[1] == ':');
    out->directory = 1;
    out->hidden = out->system = 0;
    if (!strcmp(text, "K:"))
    {
        event(h, 'e');
        return h->ensure ? MM_FILENAME_FOUND : MM_FILENAME_INFO_ERROR;
    }
    CHECK(text[2] == '\\' && text[0] == (h->media ? h->drive : 'L'));
    if (!strcmp(text + 3, "Short"))
    {
        event(h, 's');
        return h->short_ok ? MM_FILENAME_FOUND : MM_FILENAME_MISSING;
    }
    CHECK(!strcmp(text + 3, "Long"));
    event(h, 'l');
    return h->long_ok ? MM_FILENAME_FOUND : MM_FILENAME_MISSING;
}

static MMU32 available_drives(void *context)
{
    Discovery *h = context;
    CHECK(!h->suppressed);
    event(h, 'b');
    return h->drives;
}

static int drive_path(void *context, unsigned index, void *output, MMI32 capacity)
{
    Discovery *h = context;
    char root[] = "A:\\";
    unsigned short wide[4];
    unsigned i;
    CHECK(!h->suppressed && index < 26 && capacity >= 4);
    h->drive = root[0] = (char)('A' + index);
    event(h, 'd');
    if (h->drive == h->unreadable_drive)
        return 0;
    for (i = 0; i < 4; ++i)
        wide[i] = (unsigned char)root[i];
    memcpy(output, h->unit == 1 ? (const void *)root : (const void *)wide, 4 * h->unit);
    return 1;
}

static MMI32 drive_full_path(void *context, const void *input, void *output, MMI32 capacity)
{
    Discovery *h = context;
    char text[32];
    native_path(text, input, h->unit);
    CHECK(!h->suppressed && capacity >= 4 && text[0] == h->drive && !strcmp(text + 1, ":\\"));
    event(h, 'f');
    memcpy(output, input, 4 * h->unit);
    return 3;
}

static MMU32 drive_volume(void *context, const void *path)
{
    Discovery *h = context;
    char text[32];
    native_path(text, path, h->unit);
    CHECK(!h->suppressed && text[0] == h->drive && !strcmp(text + 1, ":\\"));
    event(h, 'v');
    return h->drive == h->floppy ? FLOPPY_KIND : 0;
}

static void media_errors(void *context, int suppress)
{
    Discovery *h = context;
    CHECK(h->suppressed != suppress);
    event(h, suppress ? '(' : ')');
    h->suppressed = suppress;
}

static void reset_discovery(Discovery *h, unsigned unit, int media)
{
    memset(h, 0, sizeof(*h));
    h->unit = unit;
    h->media = media;
}

static void discovery(unsigned unit)
{
    static const char narrow[] = "Long/Short";
    static const unsigned short wide[] = {'L','o','n','g','/','S','h','o','r','t'};
    Discovery h;
    MMSourceNames names;
    MMSourcePath path_buffer, root_buffer;
    MMFilenameValue output = mm_source_path_view(&path_buffer, unit);
    MMFilenameValue root = mm_source_path_view(&root_buffer, unit);
    MMFilenameEnumHost filesystem = {0};
    MMSourceDiscovery s = {NULL, NULL, FLOPPY_KIND, access_source, media_errors};
    int result;

    s.context = filesystem.context = filesystem.path.context = &h;
    s.filesystem = &filesystem;
    filesystem.roots = available_drives;
    filesystem.root_path = drive_path;
    filesystem.path.value.separator = is_separator;
    filesystem.path.separator = separator;
    filesystem.path.info = directory_info;
    filesystem.path.full_path = drive_full_path;
    filesystem.path.volume_kinds = drive_volume;
    mm_filename_owned_init(&output, NULL);
    mm_filename_owned_init(&root, NULL);
    directory(&root, "L:\\");
    CHECK(mm_source_names_init(&names, unit, unit == 1 ? MM_TEXT_WINDOWS : MM_TEXT_UTF16_LE, 0, NULL) ==
          MM_STORAGE_OK);
    CHECK(mm_source_names_add(&names, 1, unit == 1 ? (const void *)narrow : (const void *)wide, 10));

    reset_discovery(&h, unit, 0);
    h.short_ok = 1;
    CHECK(mm_source_discover_local(&names, 1, &root, &output, &s, &result) && result && !strcmp(h.log, "als"));
    check_directory(&output, "L:\\Short\\");
    check_directory(&root, "L:\\");
    reset_discovery(&h, unit, 0);
    CHECK(mm_source_discover_local(&names, 1, &root, &output, &s, &result) && !result && !strcmp(h.log, "als"));
    check_directory(&output, "L:\\Short\\");
    reset_discovery(&h, unit, 0);
    CHECK(!mm_source_discover_local(&names, 2, &root, &output, &s, &result) && !result && !strcmp(h.log, "a"));
    reset_discovery(&h, unit, 0);
    h.access = MM_SOURCE_AVAILABLE;
    h.supplied = 1;
    CHECK(mm_source_discover_local(&names, 1, &root, &output, &s, &result) && result && !strcmp(h.log, "a"));
    check_directory(&output, "P:\\Provider\\");

    reset_discovery(&h, unit, 1);
    h.access = MM_SOURCE_DISABLED;
    h.supplied = 1;
    mm_filename_owned_init(&output, NULL);
    CHECK(!mm_source_discover_media(&names, 1, &output, &s, &result) && !result && !strcmp(h.log, "a"));
    CHECK(output.state->type == MM_FILENAME_NIL);
    reset_discovery(&h, unit, 1);
    h.access = MM_SOURCE_AVAILABLE;
    h.supplied = 1;
    CHECK(mm_source_discover_media(&names, 1, &output, &s, &result) && result && !strcmp(h.log, "a"));
    check_directory(&output, "P:\\Provider\\");

    directory(&output, "K:\\");
    reset_discovery(&h, unit, 1);
    h.drives = h.short_ok = 1;
    CHECK(!mm_source_discover_media(&names, 1, &output, &s, &result) && !result && !strcmp(h.log, "a(e)") &&
          !h.suppressed);
    check_directory(&output, "K:\\");
    reset_discovery(&h, unit, 1);
    h.ensure = 1;
    CHECK(mm_source_discover_media(&names, 1, &output, &s, &result) && !result && !strcmp(h.log, "a(e)") &&
          !h.suppressed);
    check_directory(&output, "K:\\");

    mm_filename_owned_init(&output, NULL);
    reset_discovery(&h, unit, 1);
    h.long_ok = 1;
    h.drives = 5; /* A and C. */
    h.floppy = 'A';
    CHECK(mm_source_discover_media(&names, 1, &output, &s, &result) && result && !strcmp(h.log, "abdfvdfv(s)(l)") &&
          !h.suppressed);
    check_directory(&output, "C:\\Long\\");
    mm_filename_owned_init(&output, NULL);
    reset_discovery(&h, unit, 1);
    h.drives = 18; /* B and E. */
    CHECK(!mm_source_discover_media(&names, 1, &output, &s, &result) && !result &&
          !strcmp(h.log, "abdfv(s)(l)dfv(s)(l)") && !h.suppressed && h.drive == 'E');
    CHECK(output.state->type == MM_FILENAME_NIL);
    reset_discovery(&h, unit, 1);
    h.drives = 5;
    h.unreadable_drive = 'A';
    CHECK(!mm_source_discover_media(&names, 1, &output, &s, &result) && !result && !strcmp(h.log, "abd"));
    CHECK(output.state->type == MM_FILENAME_NIL && !h.suppressed);
    reset_discovery(&h, unit, 1);
    CHECK(!mm_source_discover_media(&names, 2, &output, &s, &result) && !result && !strcmp(h.log, "a"));
    reset_discovery(&h, unit, 1);
    CHECK(!mm_source_discover_media(&names, 1, &output, &s, &result) && !result && !strcmp(h.log, "ab"));
    CHECK(mm_source_names_dispose(&names) == MM_STORAGE_OK);
}

typedef struct PromptFixture
{
    MMSourceNames *names;
    const MMFilenameValue *root;
    const MMTag *asset;
    int queries, prompts, disabled;
} PromptFixture;

static int prompt_access(void *context, MMI32 sid)
{
    PromptFixture *fixture = context;
    unsigned short large[255] = {0};
    MMI32 i;
    CHECK(sid == 1);
    ++fixture->queries;
    /* Access providers can register sources and relocate the alias table. */
    for (i = 10; i < 100; ++i)
        CHECK(mm_source_names_add(fixture->names, i, large, 255));
    return fixture->disabled ? MM_SOURCE_DISABLED : MM_SOURCE_MISSING;
}

static int verify_prompt(void *context, const MMMissingSourceRequest *request)
{
    PromptFixture *fixture = context;
    unsigned unit = fixture->names->unit;
    char text[32];
    unsigned short title[5], folder[6];
    unsigned i;
    static const char expected_title[] = "Long";
    static const char expected_folder[] = "Short";
    CHECK(request->sid == 1 && request->asset == fixture->asset &&
          request->content_root == fixture->root && request->disabled == fixture->disabled);
    CHECK(request->title_count == 4 && request->folder_count == 5 && fixture->queries == fixture->prompts + 1);
    for (i = 0; i < 4; ++i)
        title[i] = (unsigned char)expected_title[i];
    for (i = 0; i < 5; ++i)
        folder[i] = (unsigned char)expected_folder[i];
    CHECK(!memcmp(request->title, unit == 1 ? (const void *)expected_title : (const void *)title, 4 * unit));
    CHECK(!memcmp(request->folder, unit == 1 ? (const void *)expected_folder : (const void *)folder, 5 * unit));
    native_path(text, (const unsigned char *)request->content_root->path.buffer + unit, unit);
    CHECK(!strcmp(text, "L:\\"));
    ++fixture->prompts;
    return !request->disabled;
}

static void prompt(unsigned unit)
{
    static const char narrow[] = "Long/Short";
    static const unsigned short wide[] = {'L','o','n','g','/','S','h','o','r','t'};
    MMSourceNames names;
    MMSourcePath storage;
    const MMFilenameValue root = mm_source_path_view(&storage, unit);
    const MMTag asset = {1, NULL, 0x544d504cUL, 17};
    PromptFixture fixture = {0};
    fixture.names = &names;
    fixture.root = &root;
    fixture.asset = &asset;
    directory(&root, "L:\\");
    CHECK(mm_source_names_init(&names, unit, unit == 1 ? MM_TEXT_WINDOWS : MM_TEXT_UTF16_LE, 0, NULL) ==
          MM_STORAGE_OK);
    CHECK(mm_source_names_add(&names, 1, unit == 1 ? (const void *)narrow : (const void *)wide, 10));
    CHECK(mm_source_prompt(&names, 2, &root, &asset, prompt_access, verify_prompt, &fixture) ==
          MM_SOURCE_PROMPT_NO_NAME);
    CHECK(!fixture.queries && !fixture.prompts);
    CHECK(mm_source_prompt(&names, 1, &root, &asset, prompt_access, verify_prompt, &fixture) == MM_SOURCE_PROMPT_RETRY);
    fixture.asset = NULL;
    fixture.disabled = 1;
    CHECK(mm_source_prompt(&names, 1, &root, NULL, prompt_access, verify_prompt, &fixture) == MM_SOURCE_PROMPT_CANCEL);
    CHECK(fixture.queries == 2 && fixture.prompts == 2 && mm_source_names_dispose(&names) == MM_STORAGE_OK);
}

typedef struct ProductFixture
{
    MMSourceNames *names;
    unsigned unit;
    int requested_match, fallback, bad, negative, requested, probes;
    unsigned short id[32], title[32];
} ProductFixture;

static const void *product_text(const char *ascii, unsigned unit, unsigned short *buffer)
{
    size_t i;
    if (unit == 1)
        return ascii;
    for (i = 0; i <= strlen(ascii); ++i)
        buffer[i] = (unsigned char)ascii[i];
    return buffer;
}

static void product_at(void *context, size_t index, const void **id, const void **title)
{
    static const char *const ids[] = {"invalid", "  +0x12", "022", "-4"};
    static const char *const titles[] = {"Skipped", "First/Folder1", "Second/Folder2", "Negative"};
    ProductFixture *test = context;
    CHECK(index < sizeof(ids) / sizeof(ids[0]));
    *id = product_text(ids[index], test->unit, test->id);
    *title = product_text(titles[index], test->unit, test->title);
}

static void bad_product_id(void *context)
{
    ++((ProductFixture *)context)->bad;
}

static void negative_product_id(void *context, MMI32 sid)
{
    ProductFixture *test = context;
    CHECK(sid == -4 && test->bad == 1 && !test->requested);
    ++test->negative;
}

static int requested_product(void *context)
{
    ProductFixture *test = context;
    CHECK(test->bad == 1 && !test->probes);
    CHECK(test->names->count == (test->fallback ? 1 : 2) && test->negative == !test->fallback);
    ++test->requested;
    return test->requested_match;
}

static int probe_product(void *context, const void *name, MMU32 count, const void *folder, MMU32 folder_count)
{
    ProductFixture *test = context;
    const char *label = test->fallback ? "3D Movie Maker" : test->probes ? "Second" : "First";
    const char *leaf = test->fallback ? "3DMovie" : test->probes ? "Folder2" : "Folder1";
    CHECK(test->requested == 1 && count == strlen(label) && folder_count == strlen(leaf));
    CHECK(!memcmp(name, product_text(label, test->unit, test->title), count * test->unit));
    CHECK(!memcmp(folder, product_text(leaf, test->unit, test->title), folder_count * test->unit));
    return ++test->probes == (test->fallback ? 1 : 2);
}

static void product_sources(unsigned unit, int fallback, int requested_match)
{
    MMSourceNames names;
    const void *title;
    MMU32 count;
    MMI32 sid;
    ProductFixture test = {0};
    MMSourceProductInput input = {NULL, 4, product_at, bad_product_id, negative_product_id};
    MMSourceProductSearch search = {NULL, requested_product, probe_product};
    const char *label = fallback ? "3D Movie Maker/3DMovie" : "First/Folder1";
    test.names = &names;
    test.unit = unit;
    test.fallback = fallback;
    test.requested_match = requested_match;
    input.context = search.context = &test;
    if (fallback)
        input.count = 1;
    CHECK(mm_source_names_init(&names, unit, unit == 1 ? MM_TEXT_WINDOWS : MM_TEXT_UTF16_LE, 0, NULL) ==
          MM_STORAGE_OK);
    CHECK(mm_source_names_publish_products(&names, &input, &search) == MM_SOURCE_PRODUCTS_OK);
    CHECK(test.requested == 1 && test.probes == (requested_match ? 0 : fallback ? 1 : 2));
    CHECK(mm_source_names_at(&names, 0, &title, &count, &sid) && sid == (fallback ? 1 : 18));
    CHECK(count == strlen(label) && !memcmp(title, product_text(label, unit, test.title), count * unit));
    CHECK(mm_source_names_dispose(&names) == MM_STORAGE_OK);
}

typedef struct ProductPaths
{
    unsigned unit, present;
    char probes[8];
    unsigned used;
} ProductPaths;

static int product_path_info(void *context, const void *path, MMFilenameInfo *info)
{
    static const char *const paths[] = {"L:\\Long", "L:\\Short", "L:\\Long\\Long.CHK",
        "L:\\Long\\Short.CHK", "L:\\Short\\Long.CHK", "L:\\Long\\BLDGDATA.CHK", "L:\\Short\\Short.CHK"};
    ProductPaths *test = context;
    char name[32];
    unsigned i;
    native_path(name, path, test->unit);
    for (i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i)
        if (!strcmp(name, paths[i]))
        {
            CHECK(test->used + 1 < sizeof(test->probes));
            test->probes[test->used++] = (char)('0' + i);
            test->probes[test->used] = 0;
            info->directory = i < 2;
            info->hidden = info->system = 0;
            return (test->present & (1u << i)) ? MM_FILENAME_FOUND : MM_FILENAME_MISSING;
        }
    CHECK(0);
    return MM_FILENAME_INFO_ERROR;
}

static unsigned product_upper(void *context, unsigned ch)
{
    (void)context;
    return (unsigned)toupper((int)ch);
}

static MMStringValue product_leaf(unsigned short *buffer, unsigned unit, const char *ascii)
{
    MMStringValue value = {NULL, 0, NULL, NULL};
    unsigned short wide[32];
    value.buffer = buffer;
    value.unit = unit;
    mm_string_value_set(&value, product_text(ascii, unit, wide), (MMI32)strlen(ascii));
    return value;
}

static void product_paths(unsigned unit)
{
    MMSourcePath root_buffer, folder_buffer, file_buffer;
    unsigned short long_buffer[257], short_buffer[257], marker_buffer[257];
    const MMFilenameValue root = mm_source_path_view(&root_buffer, unit);
    const MMFilenameValue folder = mm_source_path_view(&folder_buffer, unit);
    const MMFilenameValue file = mm_source_path_view(&file_buffer, unit);
    const MMStringValue title = product_leaf(long_buffer, unit, "Long");
    const MMStringValue short_name = product_leaf(short_buffer, unit, "Short");
    const MMStringValue marker = product_leaf(marker_buffer, unit, "BLDGDATA.CHK");
    const MMI32 chunky = 0x43484bL;
    ProductPaths test = {0};
    MMFilenameCaseHost host = {0};
    char filename[32];
    test.unit = unit;
    host.path.context = &test;
    host.path.info = product_path_info;
    host.path.separator = separator;
    host.path.value.separator = is_separator;
    host.path.value.upper = product_upper;
    directory(&root, "L:\\");
    mm_filename_owned_init(&folder, NULL);
    mm_filename_owned_init(&file, NULL);

    test.present = 1u | 2u | (1u << 3);
    CHECK(mm_source_discover_product(&root, &title, &short_name, chunky, NULL, &host, &folder) ==
          MM_SOURCE_PRODUCT_FOUND);
    CHECK(!strcmp(test.probes, "023"));
    check_directory(&folder, "L:\\Long\\");
    check_directory(&root, "L:\\");
    test.used = 0;
    CHECK(mm_source_product_chunk(&folder, &title, &short_name, chunky, &host, &file));
    native_path(filename, (const unsigned char *)file.path.buffer + unit, unit);
    CHECK(!strcmp(test.probes, "23") && !strcmp(filename, "L:\\Long\\Short.CHK"));

    test.present = 1u | 2u | (1u << 6);
    test.used = 0;
    CHECK(!mm_source_product_chunk(&folder, &title, &short_name, chunky, &host, &file));
    native_path(filename, (const unsigned char *)file.path.buffer + unit, unit);
    CHECK(!strcmp(test.probes, "23") && !strcmp(filename, "L:\\Long\\Short.CHK"));
    test.used = 0;
    CHECK(mm_source_discover_product(&root, &title, &short_name, chunky, NULL, &host, &folder) ==
          MM_SOURCE_PRODUCT_NO_CHUNK);
    CHECK(!strcmp(test.probes, "023") && folder.state->type == MM_FILENAME_NIL);

    test.present = 2u | (1u << 4);
    test.used = 0;
    CHECK(mm_source_discover_product(&root, &title, &short_name, chunky, NULL, &host, &folder) ==
          MM_SOURCE_PRODUCT_FOUND);
    CHECK(!strcmp(test.probes, "014"));
    check_directory(&folder, "L:\\Short\\");
    test.present = 0;
    test.used = 0;
    CHECK(mm_source_discover_product(&root, &title, &short_name, chunky, NULL, &host, &folder) ==
          MM_SOURCE_PRODUCT_NO_DIRECTORY);
    CHECK(!strcmp(test.probes, "01"));
    check_directory(&folder, "L:\\");
    test.present = 1u | (1u << 5);
    test.used = 0;
    CHECK(mm_source_discover_product(&root, &title, &short_name, chunky, &marker, &host, &folder) ==
          MM_SOURCE_PRODUCT_FOUND);
    CHECK(!strcmp(test.probes, "05"));
}

typedef struct RootFixture
{
    unsigned unit;
    const char *const *entries;
    MMStringValue iso, configured;
    int requested, iso_status, configured_status, iso_calls, configured_calls, info_calls;
} RootFixture;

static void root_text(char *out, size_t capacity, const void *text, unsigned unit)
{
    size_t i;
    for (i = 0; i < capacity; ++i)
    {
        unsigned ch = unit == 1 ? ((const unsigned char *)text)[i] : ((const unsigned short *)text)[i];
        CHECK(ch <= 127);
        out[i] = (char)ch;
        if (!ch)
            return;
    }
    CHECK(0);
}

static MMI32 root_full_path(void *context, const void *text, void *out, MMI32 capacity)
{
    RootFixture *test = context;
    char path[128];
    unsigned short wide[128];
    size_t length;
    root_text(path, sizeof(path), text, test->unit);
    length = strlen(path);
    if (length >= 3 && !strcmp(path + length - 3, "\\.."))
    {
        char *separator;
        path[length - 3] = 0;
        separator = strrchr(path, '\\');
        if (separator)
            *separator = 0;
        else
            memcpy(path + 2, "\\", 2);
    }
    length = strlen(path);
    CHECK(length < (size_t)capacity);
    memcpy(out, product_text(path, test->unit, wide), (length + 1) * test->unit);
    return (MMI32)length;
}

static int root_info(void *context, const void *text, MMFilenameInfo *info)
{
    RootFixture *test = context;
    char path[128];
    size_t i;
    ++test->info_calls;
    root_text(path, sizeof(path), text, test->unit);
    for (i = 0; test->entries && test->entries[i]; ++i)
        if (!strcmp(path, test->entries[i]))
        {
            info->directory = !strstr(path, ".CHK");
            info->hidden = info->system = 0;
            return MM_FILENAME_FOUND;
        }
    return MM_FILENAME_MISSING;
}

static int requested_iso(void *context)
{
    return ((RootFixture *)context)->requested;
}

static int read_iso(void *context, int automatic, const MMStringValue *output)
{
    RootFixture *test = context;
    CHECK(automatic == !test->requested);
    ++test->iso_calls;
    CHECK(output->unit == test->iso.unit);
    if (test->iso_status > 0)
        mm_string_value_copy(output, test->iso.buffer);
    return test->iso_status;
}

static int configured_root(void *context, const MMStringValue *output)
{
    RootFixture *test = context;
    ++test->configured_calls;
    CHECK(output->unit == test->configured.unit);
    if (test->configured_status > 0)
        mm_string_value_copy(output, test->configured.buffer);
    return test->configured_status;
}

static void content_root_search(unsigned unit)
{
    static const char *const configured[] = {"K:\\Prod", "K:\\Prod\\BLDGDATA.CHK", NULL};
    static const char *const loose[] = {"W:\\Loose\\Microsoft Kids", "W:\\Loose\\Microsoft Kids\\Prod",
        "W:\\Loose\\Microsoft Kids\\Prod\\BLDGDATA.CHK", NULL};
    static const char *const installed[] = {"P:", "N:", "E:\\Bin\\Microsoft Kids", "P:\\MSKIDS",
        "P:\\MSKIDS\\Prod", "P:\\MSKIDS\\Prod\\BLDGDATA.CHK", NULL};
    static const char *const incomplete[] = {"E:\\Bin\\Microsoft Kids", "W:\\Loose\\Child\\MSKIDS", NULL};
    MMSourcePath current_buffer, executable_buffer, output_buffer;
    unsigned short title_buffer[257], folder_buffer[257], iso_buffer[257], configured_buffer[257];
    unsigned short x86_buffer[257], native_buffer[257];
    const MMFilenameValue current = mm_source_path_view(&current_buffer, unit);
    const MMFilenameValue executable = mm_source_path_view(&executable_buffer, unit);
    const MMFilenameValue output = mm_source_path_view(&output_buffer, unit);
    const MMStringValue title = product_leaf(title_buffer, unit, "Prod");
    const MMStringValue folder = product_leaf(folder_buffer, unit, "Alt");
    const MMStringValue x86 = product_leaf(x86_buffer, unit, "P:\\");
    const MMStringValue native = product_leaf(native_buffer, unit, "N:\\");
    MMSourceRootSearch search = {NULL, NULL, NULL, NULL, {NULL, NULL}};
    MMSourceRootMedia media = {NULL, requested_iso, read_iso, configured_root};
    MMFilenameCaseHost host = {0};
    RootFixture test = {0};
    test.unit = unit;
    test.iso = product_leaf(iso_buffer, unit, "I:\\");
    test.configured = product_leaf(configured_buffer, unit, "K:\\");
    media.context = host.path.context = &test;
    host.path.full_path = root_full_path;
    host.path.info = root_info;
    host.path.separator = separator;
    host.path.value.separator = is_separator;
    host.path.value.upper = product_upper;
    search.current = &current;
    search.executable = &executable;
    search.product_title = &title;
    search.product_folder = &folder;
    search.installed[0] = &x86;
    search.installed[1] = &native;
    directory(&current, "W:\\Loose\\Child\\");
    directory(&executable, "E:\\Bin\\studio.exe");
    executable.state->type = 0x455845L;
    mm_filename_owned_init(&output, NULL);

    test.requested = test.iso_status = 1;
    test.configured_status = -1;
    CHECK(mm_source_discover_root(&search, &media, &host, &output) == MM_SOURCE_ROOT_FOUND);
    check_directory(&output, "I:\\");
    CHECK(test.iso_calls == 1 && !test.configured_calls && !test.info_calls);
    test.iso_status = 0;
    CHECK(mm_source_discover_root(&search, &media, &host, &output) == MM_SOURCE_ROOT_ISO_FAILED);

    test.requested = 0;
    test.iso_status = 1;
    CHECK(mm_source_discover_root(&search, &media, &host, &output) == MM_SOURCE_ROOT_CONFIG_INVALID);
    check_directory(&output, "I:\\");
    CHECK(test.iso_calls == 2 && test.configured_calls == 1 && !test.info_calls);
    test.configured_status = 1;
    CHECK(mm_source_discover_root(&search, &media, &host, &output) == MM_SOURCE_ROOT_CONFIG_INCOMPLETE);
    test.entries = configured;
    CHECK(mm_source_discover_root(&search, &media, &host, &output) == MM_SOURCE_ROOT_FOUND);
    check_directory(&output, "K:\\");
    CHECK(test.iso_calls == 2);

    test.configured_status = 0;
    test.entries = loose;
    CHECK(mm_source_discover_root(&search, &media, &host, &output) == MM_SOURCE_ROOT_FOUND);
    check_directory(&output, "W:\\Loose\\Microsoft Kids\\");
    CHECK(test.iso_calls == 2);
    test.entries = installed;
    CHECK(mm_source_discover_root(&search, &media, &host, &output) == MM_SOURCE_ROOT_FOUND);
    check_directory(&output, "I:\\");
    test.iso_status = 0;
    CHECK(mm_source_discover_root(&search, &media, &host, &output) == MM_SOURCE_ROOT_FOUND);
    check_directory(&output, "P:\\MSKIDS\\");
    test.entries = incomplete;
    CHECK(mm_source_discover_root(&search, NULL, &host, &output) == MM_SOURCE_ROOT_FOUND);
    check_directory(&output, "E:\\Bin\\Microsoft Kids\\");
    test.entries = NULL;
    CHECK(mm_source_discover_root(&search, NULL, &host, &output) == MM_SOURCE_ROOT_NOT_FOUND);
    check_directory(&output, "E:\\Bin\\Microsoft Kids\\");
}

typedef struct IsoEnvironment
{
    const char *path;
    int reads;
} IsoEnvironment;

static const char *iso_environment(void *context, const char *name)
{
    IsoEnvironment *test = context;
    CHECK(!strcmp(name, "THREEDMM_ISO"));
    ++test->reads;
    return test->path;
}

static void iso_input(void)
{
    static const char configured[] = "retail image.iso";
    IsoEnvironment environment = {configured, 0};
    MMSourceIsoInput input = mm_source_select_iso_input(1, 1, iso_environment, &environment);
    CHECK(input.kind == MM_SOURCE_ISO_INPUT_COMMAND_LINE && !input.environment_path && !environment.reads);
    input = mm_source_select_iso_input(1, 0, iso_environment, &environment);
    CHECK(input.kind == MM_SOURCE_ISO_INPUT_COMMAND_LINE && !input.environment_path && !environment.reads);
    input = mm_source_select_iso_input(0, 0, iso_environment, &environment);
    CHECK(input.kind == MM_SOURCE_ISO_INPUT_ENVIRONMENT && input.environment_path == configured && environment.reads == 1);
    input = mm_source_select_iso_input(0, 1, iso_environment, &environment);
    CHECK(input.kind == MM_SOURCE_ISO_INPUT_ENVIRONMENT && input.environment_path == configured && environment.reads == 2);

    environment.path = "";
    input = mm_source_select_iso_input(0, 0, iso_environment, &environment);
    CHECK(input.kind == MM_SOURCE_ISO_INPUT_NONE && !input.environment_path && environment.reads == 3);
    input = mm_source_select_iso_input(0, 1, iso_environment, &environment);
    CHECK(input.kind == MM_SOURCE_ISO_INPUT_DISCOVERY && !input.environment_path && environment.reads == 4);
    environment.path = NULL;
    input = mm_source_select_iso_input(0, 1, iso_environment, &environment);
    CHECK(input.kind == MM_SOURCE_ISO_INPUT_DISCOVERY && !input.environment_path && environment.reads == 5);
    input = mm_source_select_iso_input(0, 0, iso_environment, &environment);
    CHECK(input.kind == MM_SOURCE_ISO_INPUT_NONE && !input.environment_path && environment.reads == 6);
}

typedef struct IsoBootstrapFixture
{
    const char *image, *cache, *soundfont, *fonts;
    MMSourceIsoInputKind expect_input;
    int selected;
    char failure, calls[24];
    size_t count;
} IsoBootstrapFixture;

static int iso_step(void *context, char step)
{
    IsoBootstrapFixture *test = context;
    CHECK(test->count + 1 < sizeof(test->calls));
    test->calls[test->count++] = step;
    test->calls[test->count] = 0;
    return step != test->failure;
}

static const char *bootstrap_environment(void *context, const char *name)
{
    IsoBootstrapFixture *test = context;
    if (!strcmp(name, "THREEDMM_ISO"))
    {
        iso_step(test, 'I');
        return test->image;
    }
    if (!strcmp(name, "THREEDMM_CACHE_DIR"))
    {
        iso_step(test, 'C');
        return test->cache;
    }
    if (!strcmp(name, "KAUAI_SOUNDFONT"))
    {
        iso_step(test, 'S');
        return test->soundfont;
    }
    CHECK(!strcmp(name, "KAUAI_FONT_PATH"));
    iso_step(test, 'F');
    return test->fonts;
}

static int bootstrap_image(void *context, const MMSourceIsoInput *input)
{
    IsoBootstrapFixture *test = context;
    CHECK(input->kind == test->expect_input);
    CHECK(input->environment_path == (input->kind == MM_SOURCE_ISO_INPUT_ENVIRONMENT ? test->image : NULL));
    iso_step(test, 'A');
    return test->selected;
}

static int bootstrap_cache(void *context, const char *path)
{
    IsoBootstrapFixture *test = context;
    CHECK(path == test->cache);
    return iso_step(test, 'c');
}

static int bootstrap_preferences(void *context, const char *leaf)
{
    CHECK(!strcmp(leaf, "iso-cache"));
    return iso_step(context, 'd');
}

static int bootstrap_prepare(void *context) { return iso_step(context, 'P'); }
static int bootstrap_root(void *context) { return iso_step(context, 'R'); }
static int bootstrap_publish(void *context) { return iso_step(context, 'X'); }

static int bootstrap_asset(void *context, const char *variable, const char *relative_path)
{
    if (!strcmp(variable, "KAUAI_SOUNDFONT"))
    {
        CHECK(!strcmp(relative_path, "assets/GeneralUserGS.sf2"));
        return iso_step(context, 's');
    }
    CHECK(!strcmp(variable, "KAUAI_FONT_PATH") && !strcmp(relative_path, "fonts"));
    return iso_step(context, 'f');
}

static void iso_bootstrap(void)
{
    static const char complete[] = "ACcPRSsFfX";
    static const char failures[] = "cPRsfX";
    IsoBootstrapFixture test = {0};
    MMSourceIsoBootstrap host = {NULL, bootstrap_environment, bootstrap_image, bootstrap_cache, bootstrap_preferences,
                                 bootstrap_prepare, bootstrap_root, bootstrap_asset, bootstrap_publish};
    size_t i;
    host.context = &test;
    CHECK(mm_source_bootstrap_iso(0, 0, &host) == 0 && !strcmp(test.calls, "I"));
    test.count = 0;
    test.expect_input = MM_SOURCE_ISO_INPUT_DISCOVERY;
    CHECK(mm_source_bootstrap_iso(0, 1, &host) == 0 && !strcmp(test.calls, "IA"));
    test.count = 0;
    test.expect_input = MM_SOURCE_ISO_INPUT_ENVIRONMENT;
    test.image = "invalid.iso";
    test.selected = -1;
    CHECK(mm_source_bootstrap_iso(0, 1, &host) == -1 && !strcmp(test.calls, "IA"));

    test.count = 0;
    test.selected = 1;
    test.cache = "";
    test.soundfont = "custom.sf2";
    test.fonts = "custom-fonts";
    CHECK(mm_source_bootstrap_iso(0, 0, &host) == 1 && !strcmp(test.calls, "IACdPRSFX"));
    test.count = 0;
    test.failure = 'd';
    test.cache = NULL;
    CHECK(mm_source_bootstrap_iso(0, 0, &host) == -1 && !strcmp(test.calls, "IACd"));

    test.expect_input = MM_SOURCE_ISO_INPUT_COMMAND_LINE;
    test.cache = "/cache override";
    test.soundfont = "";
    test.fonts = NULL;
    for (i = 0; i < sizeof(failures) - 1; ++i)
    {
        const size_t count = (size_t)(strchr(complete, failures[i]) - complete) + 1;
        test.count = 0;
        test.failure = failures[i];
        CHECK(mm_source_bootstrap_iso(1, 1, &host) == -1);
        CHECK(test.count == count && !memcmp(test.calls, complete, count));
    }
    test.count = 0;
    test.failure = 0;
    CHECK(mm_source_bootstrap_iso(1, 1, &host) == 1 && !strcmp(test.calls, complete));
}

typedef struct IsoCandidate
{
    const char *extension;
    int regular;
} IsoCandidate;

typedef struct IsoScan
{
    const IsoCandidate *entries[2];
    const IsoCandidate *retained;
    int scanned[2], checked, failed;
} IsoScan;

typedef struct IsoEntry
{
    IsoScan *scan;
    const IsoCandidate *file;
} IsoEntry;

static int iso_candidate(void *context, int retain)
{
    IsoEntry *entry = context;
    ++entry->scan->checked;
    if (entry->file->regular > 0 && retain)
    {
        CHECK(!entry->scan->retained);
        entry->scan->retained = entry->file;
    }
    return entry->file->regular;
}

static int scan_iso(void *context, MMSourceIsoDirectory directory, MMSourceIsoVisit *visit, void *receiver)
{
    IsoScan *test = context;
    IsoEntry entry;
    ++test->scanned[directory];
    if (test->failed)
        return 0;
    entry.scan = test;
    for (entry.file = test->entries[directory]; entry.file && entry.file->extension; ++entry.file)
        if (!visit(receiver, entry.file->extension, iso_candidate, &entry))
            return 0;
    return 1;
}

static void automatic_iso(void)
{
    static const IsoCandidate single[] = {
        {"", -1}, {".i", -1}, {".isox", -1}, {".iso", 0}, {".IsO", 1}, {NULL, 0}
    };
    static const IsoCandidate double_image[] = {{".ISO", 1}, {".iso", 1}, {".bin", -1}, {NULL, 0}};
    static const IsoCandidate failure[] = {{".iso", 1}, {".ISO", 1}, {".iso", -1}, {NULL, 0}};
    IsoScan test = {0};
    test.entries[0] = single;
    test.entries[1] = double_image;
    CHECK(mm_source_discover_iso(scan_iso, &test) == MM_SOURCE_ISO_FOUND);
    CHECK(test.scanned[0] == 1 && !test.scanned[1] && test.checked == 2 && test.retained == single + 4);

    memset(&test, 0, sizeof(test));
    test.entries[1] = single;
    CHECK(mm_source_discover_iso(scan_iso, &test) == MM_SOURCE_ISO_FOUND);
    CHECK(test.scanned[0] == 1 && test.scanned[1] == 1 && test.retained == single + 4);

    memset(&test, 0, sizeof(test));
    test.entries[0] = double_image;
    test.entries[1] = single;
    CHECK(mm_source_discover_iso(scan_iso, &test) == MM_SOURCE_ISO_AMBIGUOUS);
    CHECK(test.scanned[0] == 1 && !test.scanned[1] && test.checked == 2 && test.retained == double_image);

    memset(&test, 0, sizeof(test));
    test.entries[0] = failure;
    CHECK(mm_source_discover_iso(scan_iso, &test) == MM_SOURCE_ISO_ERROR);
    CHECK(test.scanned[0] == 1 && !test.scanned[1] && test.checked == 3 && test.retained == failure);

    memset(&test, 0, sizeof(test));
    CHECK(mm_source_discover_iso(scan_iso, &test) == MM_SOURCE_ISO_NONE);
    CHECK(test.scanned[0] == 1 && test.scanned[1] == 1 && !test.retained);
    test.failed = 1;
    CHECK(mm_source_discover_iso(scan_iso, &test) == MM_SOURCE_ISO_ERROR);
    CHECK(test.scanned[0] == 2 && test.scanned[1] == 1);
}

int main(void)
{
    names();
    movie_names();
    discovery(1);
    discovery(2);
    prompt(1);
    prompt(2);
    product_sources(1, 0, 0);
    product_sources(2, 0, 1);
    product_sources(2, 1, 0);
    product_paths(1);
    product_paths(2);
    content_root_search(1);
    content_root_search(2);
    iso_input();
    iso_bootstrap();
    automatic_iso();
    puts("source names/discovery passed");
    return 0;
}
