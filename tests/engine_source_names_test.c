#include "mm/source_names.h"
#include "mm/source_discovery.h"
#include "mm/movie_session.h"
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
static int provider(void *c, const void *long_name, MMU32 lc, const void *short_name, MMU32 sc, void *path)
{
    MMSourceNames *n = (MMSourceNames *)c;
    int i;
    char large[255];
    CHECK(lc == 4 && sc == 5 && path == n);
    memset(large, 'x', sizeof(large));
    for (i = 10; i < 100; ++i)
        CHECK(mm_source_names_add(n, i, large, 255));
    CHECK(memcmp(long_name, "Long", 4) == 0 && memcmp(short_name, "SHORT", 5) == 0);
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
    CHECK(mm_source_names_resolve(&n, 1, &n, provider, &n) == MM_SOURCE_AVAILABLE);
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
    int used, access, names, known, ensure, begin, drives, drive, floppy, long_ok, short_ok, candidate, output;
} Discovery;
static void event(Discovery *h, char c)
{
    CHECK(h->used < 127);
    h->log[h->used++] = c;
    h->log[h->used] = 0;
}
static int access_source(void *c, MMI32 sid)
{
    Discovery *h = (Discovery *)c;
    CHECK(sid == 1);
    event(h, 'a');
    return h->access;
}
static int source_names(void *c, MMI32 sid)
{
    Discovery *h = (Discovery *)c;
    CHECK(sid == 1);
    event(h, 'n');
    return h->names;
}
static void root(void *c)
{
    Discovery *h = (Discovery *)c;
    event(h, 'r');
    h->candidate = 10;
}
static int descend(void *c, int short_name)
{
    Discovery *h = (Discovery *)c;
    event(h, short_name ? 's' : 'l');
    ++h->candidate;
    return short_name ? h->short_ok : h->long_ok;
}
static void publish(void *c)
{
    Discovery *h = (Discovery *)c;
    event(h, 'o');
    h->output = h->candidate;
}
static int known(void *c)
{
    Discovery *h = (Discovery *)c;
    event(h, 'k');
    return h->known;
}
static int ensure(void *c)
{
    Discovery *h = (Discovery *)c;
    event(h, 'e');
    return h->ensure;
}
static int begin(void *c)
{
    Discovery *h = (Discovery *)c;
    event(h, 'b');
    return h->begin;
}
static int next(void *c)
{
    Discovery *h = (Discovery *)c;
    event(h, 'd');
    return ++h->drive <= h->drives;
}
static int floppy(void *c)
{
    Discovery *h = (Discovery *)c;
    event(h, 'f');
    return h->drive == h->floppy;
}
static void candidate(void *c)
{
    Discovery *h = (Discovery *)c;
    event(h, 'c');
    h->candidate = 20 * h->drive;
}
static void discovery(void)
{
    Discovery h;
    MMSourceDiscovery s = {NULL,  access_source, source_names, root, descend, publish,
                                known, ensure,        begin,        next, floppy,  candidate};
    int value;
    s.context = &h;
    memset(&h, 0, sizeof(h));
    h.names = h.begin = 1;
    h.output = 99;
    h.short_ok = 1;
    CHECK(mm_source_discover_local(1, &s, &value) && value && !strcmp(h.log, "anrlso") && h.output == 12);
    memset(&h, 0, sizeof(h));
    h.names = 1;
    h.output = 99;
    CHECK(mm_source_discover_local(1, &s, &value) && !value && !strcmp(h.log, "anrls") && h.output == 99);
    memset(&h, 0, sizeof(h));
    h.access = MM_SOURCE_DISABLED;
    CHECK(mm_source_discover_local(1, &s, &value) && !value && !strcmp(h.log, "a"));
    CHECK(!mm_source_discover_media(1, &s, &value) && !value && !strcmp(h.log, "aa"));
    memset(&h, 0, sizeof(h));
    h.access = MM_SOURCE_AVAILABLE;
    CHECK(mm_source_discover_media(1, &s, &value) && value && !strcmp(h.log, "a"));
    memset(&h, 0, sizeof(h));
    h.known = 1;
    CHECK(!mm_source_discover_media(1, &s, &value) && !value && !strcmp(h.log, "ake"));
    h.used = 0;
    h.ensure = 1;
    CHECK(mm_source_discover_media(1, &s, &value) && !value && !strcmp(h.log, "ake"));
    memset(&h, 0, sizeof(h));
    h.names = h.begin = 1;
    h.drives = 2;
    h.floppy = 1;
    h.long_ok = 1;
    CHECK(mm_source_discover_media(1, &s, &value) && value && !strcmp(h.log, "aknbdfdfcslo") && h.output == 42);
    memset(&h, 0, sizeof(h));
    h.names = h.begin = 1;
    h.drives = 1;
    h.output = 99;
    CHECK(!mm_source_discover_media(1, &s, &value) && !value && !strcmp(h.log, "aknbdfcsld") && h.output == 99);
    memset(&h, 0, sizeof(h));
    CHECK(!mm_source_discover_local(1, &s, &value) && !value && !strcmp(h.log, "an"));
    memset(&h, 0, sizeof(h));
    h.names = 1;
    CHECK(!mm_source_discover_media(1, &s, &value) && !value && !strcmp(h.log, "aknb"));
}
int main(void)
{
    names();
    movie_names();
    discovery();
    puts("source names/discovery passed");
    return 0;
}
