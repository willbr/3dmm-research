#include "mm/preview_session.h"
#include "mm/native_archive_file.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct Host Host;
typedef struct Cache
{
    int alive;
} Cache;
typedef struct Owner
{
    MMPreviewSession state;
    Host *host;
    int alive, assets;
    Cache cache;
    unsigned char palette[1024];
} Owner;
struct Host
{
    Owner owners[8], *current;
    unsigned char bytes[1024], palette_wire[1036];
    MMMemoryStream palette_stream, shade_stream;
    int calls, fail_at, failure, input, taken, candidates, published;
    int missing_palette, malformed_palette, short_palette, missing_shade, other_order, unhealthy;
    int begins, depths, ends, depth_ends, opened_content, releases, report, report_failure;
    int begin_calls, palette_outputs, fail_alloc;
    char log[256];
    unsigned logged;
};
static void log_event(Host *h, char c)
{
    assert(h->logged < sizeof(h->log));
    h->log[h->logged++] = c;
}
static int step(Host *h)
{
    return ++h->calls == h->fail_at ? h->failure : 1;
}
static Host *host(void *v)
{
    return ((Owner *)v)->host;
}
static MMPreviewSessionServices services(Owner *);
static void init_owner(Host *h, Owner *o)
{
    memset(o, 0, sizeof(*o));
    o->host = h;
    o->alive = 1;
    assert(mm_preview_session_init(&o->state, 0));
}
static void begin(void *v)
{
    ++host(v)->begin_calls;
}
static int healthy(void *v)
{
    return !host(v)->unhealthy;
}
static int report(void *v, int result)
{
    Host *h = host(v);
    h->report = result;
    log_event(h, 'E');
    return h->report_failure ? h->report_failure : 1;
}
static int present(void *v)
{
    return host(v)->input;
}
static int new_candidate(void *v, void **out)
{
    Host *h = host(v);
    int i, r = step(h);
    if (r <= 0)
        return r;
    for (i = 0; i < 8; ++i)
        if (!h->owners[i].alive)
        {
            init_owner(h, h->owners + i);
            *out = h->owners + i;
            ++h->candidates;
            return 1;
        }
    assert(0);
    return 0;
}
static MMPreviewSession *state(void *v, void *candidate)
{
    (void)v;
    return &((Owner *)candidate)->state;
}
static void take(void *v, void *p)
{
    Host *h = host(v);
    ++h->taken;
    ((Owner *)p)->assets = h->input;
}
static int open_resource(void *v, void *p, const void *path)
{
    (void)p;
    assert(path);
    return step(host(v));
}
static int has_assets(void *v, void *p)
{
    (void)v;
    return ((Owner *)p)->assets;
}
static int budget(void *v, void *p, int resources)
{
    (void)p;
    assert(resources == 0 || resources == 1);
    return step(host(v));
}
static int resource(void *v, void *p, MMU32 type, MMU32 number, MMReadStream *out)
{
    Host *h = host(v);
    const unsigned short order = 1;
    MMCollectionHeader header = {0};
    int r;
    (void)p;
    assert(number == 0);
    if (type == 0x544d4150UL)
    {
        static const unsigned char shade[] = {1, 2, 3, 4};
        if (h->missing_shade)
            return MM_PREVIEW_RESOURCE_MISSING;
        if (out)
        {
            assert(mm_memory_stream_init(&h->shade_stream, shade, sizeof(shade)));
            *out = h->shade_stream.stream;
        }
        return 1;
    }
    assert(type == 0x474c4352UL && out);
    if (h->missing_palette)
        return MM_PREVIEW_RESOURCE_MISSING;
    r = step(h);
    if (r <= 0)
        return r;
    header.kind = MM_COLLECTION_ARRAY;
    header.big_endian = (*(const unsigned char *)&order == 0) ^ h->other_order;
    header.width = h->malformed_palette ? 8 : 4;
    header.count = h->malformed_palette ? 128 : 256;
    assert(mm_collection_header_write(&header, h->palette_wire, sizeof(h->palette_wire)) == MM_STORAGE_OK);
    memcpy(h->palette_wire + 12, h->bytes, sizeof(h->bytes));
    assert(mm_memory_stream_init(&h->palette_stream, h->palette_wire, sizeof(h->palette_wire) - h->short_palette));
    *out = h->palette_stream.stream;
    return 1;
}
static unsigned char *palette_output(void *v, void *p)
{
    ++host(v)->palette_outputs;
    return ((Owner *)p)->palette;
}
static int shade_load(void *v, const MMReadStream *stream)
{
    assert(stream->context == host(v)->shade_stream.stream.context);
    return step(host(v));
}
static int runtime_begin(void *v)
{
    Host *h = host(v);
    ++h->begins;
    return step(h);
}
static int depth_begin(void *v)
{
    Host *h = host(v);
    ++h->depths;
    return step(h);
}
static int cache_new(void *v, void *p, MMResourceCache **out)
{
    Host *h = host(v);
    Owner *o = (Owner *)p;
    int r = step(h);
    if (r > 0)
    {
        o->cache.alive = 1;
        *out = (MMResourceCache *)&o->cache;
    }
    return r;
}
static void publish(void *v, void **candidate)
{
    Owner *old = (Owner *)v;
    Host *h = old->host;
    assert(old->alive);
    h->current = (Owner *)*candidate;
    *candidate = old;
    ++h->published;
}
static void candidate_release(void *v, void *p)
{
    Owner *o = (Owner *)p;
    MMPreviewSessionServices s = services(o);
    (void)v;
    assert(o->alive);
    mm_preview_session_dispose(&o->state, &s);
    o->alive = 0;
    ++o->host->releases;
}
static int open_stored(void *v, MMNativeArchiveSource *out)
{
    return mm_native_archive_source_open(out, (const MMNativePathChar *)v, 0, 255);
}
static int open_content(void *v, const char *path, size_t length, MMNativeArchiveInput *out)
{
    Host *h = host(v);
    MMNativeArchiveInputHost opener = {0};
    MMArchiveReaderOptions options = {0};
    int r = step(h);
    ++h->opened_content;
    if (r <= 0)
        return r;
    assert(strlen(path) == length);
    opener.context = (void *)path;
    opener.open_stored = open_stored;
    options.max_packed_bytes = 64UL * 1024 * 1024;
    options.max_string_bytes = 64UL * 1024 * 1024;
    if (mm_native_archive_input_open(out, MM_NATIVE_ARCHIVE_PREVIEW, &options, &opener) != MM_NATIVE_ARCHIVE_INPUT_OK)
        return 0;
    return step(h);
}
static void clear(void *v)
{
    Owner *o = (Owner *)v;
    log_event(o->host, 'A');
    mm_preview_orbit_reset(&o->state.orbit);
}
static void dispose_live(void *v)
{
    log_event(host(v), 'L');
}
static void release_cache(void *v, MMResourceCache *p)
{
    Cache *c = (Cache *)p;
    assert(c->alive);
    c->alive = 0;
    log_event(host(v), 'C');
}
static void release_material(void *v)
{
    log_event(host(v), 'M');
}
static void release_shade(void *v)
{
    log_event(host(v), 'H');
}
static void depth_end(void *v)
{
    Host *h = host(v);
    ++h->depth_ends;
    log_event(h, 'D');
}
static void runtime_end(void *v)
{
    Host *h = host(v);
    ++h->ends;
    log_event(h, 'B');
}
static MMPreviewSessionServices services(Owner *o)
{
    MMPreviewSessionServices s;
    memset(&s, 0, sizeof(s));
    s.context = o;
    s.begin = begin;
    s.healthy = healthy;
    s.report = report;
    s.input_present = present;
    s.candidate_new = new_candidate;
    s.state = state;
    s.take_assets = take;
    s.open_resources = open_resource;
    s.has_assets = has_assets;
    s.budget = budget;
    s.resource = resource;
    s.palette_output = palette_output;
    s.shade_load = shade_load;
    s.runtime_begin = runtime_begin;
    s.depth_begin = depth_begin;
    s.cache_new = cache_new;
    s.publish = publish;
    s.candidate_release = candidate_release;
    s.content_open = open_content;
    s.clear_asset = clear;
    s.dispose_live = dispose_live;
    s.cache_release = release_cache;
    s.shared_material_release = release_material;
    s.shade_release = release_shade;
    s.depth_end = depth_end;
    s.runtime_end = runtime_end;
    return s;
}
static void setup(Host *h)
{
    unsigned i;
    memset(h, 0, sizeof(*h));
    h->input = 1;
    init_owner(h, h->owners);
    h->current = h->owners;
    for (i = 0; i < 1024; ++i)
        h->bytes[i] = (unsigned char)i;
}
static int open_session(Host *h, int require, int preserve)
{
    MMPreviewSessionServices s = services(h->current);
    return mm_preview_session_open(&h->current->state, h, require, preserve, &s);
}
static void dispose(Host *h)
{
    unsigned i;
    candidate_release(h->current, h->current);
    for (i = 0; i < 8; ++i)
        assert(!h->owners[i].alive && !h->owners[i].cache.alive);
}
static void open_tests(void)
{
    Host h;
    Owner *old;
    MMPreviewOrbit orbit;
    MMPreviewSessionServices s;
    int n, i, f, r;
    setup(&h);
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_OK);
    n = h.calls;
    assert(h.current->state.running && h.begins == 1 && h.depths == 1 && h.published == 1 && h.taken == 1);
    assert(h.palette_outputs == 1 && h.current->palette[0] == 0 && h.current->palette[1020] == 255 &&
           h.current->palette[40] == 40 && h.current->palette[41] == 41 &&
           h.current->palette[42] == 42 && h.current->palette[43] == 0);
    dispose(&h);
    assert(h.ends == 1 && h.depth_ends == 1 && !memcmp(h.log + h.logged - 7, "ALCMHDB", 7));
    for (f = -2; f <= 0; ++f)
        for (i = 1; i <= n; ++i)
        {
            setup(&h);
            old = h.current;
            h.fail_at = i;
            h.failure = f;
            r = open_session(&h, 1, 0);
            assert(r != MM_PREVIEW_SESSION_OK && h.current == old && !h.published);
            if (f < 0)
                assert(r == (f == -1 ? MM_PREVIEW_SESSION_MEMORY : MM_PREVIEW_SESSION_EXCEPTION));
            dispose(&h);
        }
    setup(&h);
    h.input = 0;
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_TRANSFER && !h.begin_calls && !h.candidates);
    assert(open_session(&h, 0, 0) == MM_PREVIEW_SESSION_OK && !h.current->state.cache);
    dispose(&h);
    setup(&h);
    h.missing_palette = 1;
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_PALETTE_MISSING && !h.begins);
    assert(h.logged == 3 && !memcmp(h.log, "EAL", 3));
    dispose(&h);
    setup(&h);
    h.malformed_palette = 1;
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_PALETTE && !h.palette_outputs);
    assert(h.logged == 3 && !memcmp(h.log, "EAL", 3));
    dispose(&h);
    setup(&h);
    h.short_palette = 1;
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_PALETTE && !h.palette_outputs);
    dispose(&h);
    setup(&h);
    h.missing_shade = 1;
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_PALETTE && h.palette_outputs == 1);
    dispose(&h);
    setup(&h);
    h.other_order = 1;
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_OK && h.current->palette[40] == 43 &&
           h.current->palette[41] == 42 && h.current->palette[42] == 41 && h.current->palette[43] == 0);
    dispose(&h);
    setup(&h);
    h.unhealthy = 1;
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_CACHE && h.ends == 1);
    dispose(&h);
    setup(&h);
    h.missing_palette = 1;
    h.report_failure = -1;
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_MEMORY);
    dispose(&h);
    setup(&h);
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_OK);
    old = h.current;
    old->state.orbit.framed = 1;
    old->state.orbit.object = 3;
    old->state.orbit.center[1] = 12;
    orbit = old->state.orbit;
    h.calls = 0;
    assert(open_session(&h, 1, 1) == MM_PREVIEW_SESSION_OK && h.current != old && h.begins == 1 && !h.ends);
    assert(!memcmp(&h.current->state.orbit, &orbit, sizeof(orbit)));
    n = h.calls;
    dispose(&h);
    for (f = -2; f <= 0; ++f)
        for (i = 1; i <= n; ++i)
        {
            setup(&h);
            assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_OK);
            old = h.current;
            h.calls = 0;
            h.fail_at = i;
            h.failure = f;
            assert(open_session(&h, 1, 1) != MM_PREVIEW_SESSION_OK && h.current == old && old->state.running &&
                   !h.ends);
            dispose(&h);
        }
    setup(&h);
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_OK);
    old = h.current;
    init_owner(&h, h.owners + 7);
    s = services(h.owners + 7);
    assert(mm_preview_session_open(&h.owners[7].state, &h, 1, 0, &s) == MM_PREVIEW_SESSION_RUNTIME && !h.ends &&
           old->state.running);
    candidate_release(h.owners + 7, h.owners + 7);
    dispose(&h);
}
static void *resize(void *v, void *p, MMU32 old, MMU32 bytes, int priority)
{
    Host *h = (Host *)v;
    (void)old;
    (void)priority;
    return h->fail_alloc ? 0 : realloc(p, bytes);
}
static void release_storage(void *v, void *p, MMU32 bytes)
{
    (void)v;
    (void)bytes;
    free(p);
}
static MMChunkEntry fixture_key(const char *path, MMU32 type)
{
    MMNativeArchiveInput input = {0};
    MMArchiveReaderOptions options = {0};
    MMChunkAccess access;
    MMChunkEntry entry;
    MMU32 i;
    assert(mm_native_archive_input_open_utf8(&input, path, 0, 255, &options) == MM_ARCHIVE_READ_OK);
    access = mm_archive_reader_access(input.reader);
    for (i = 0; i < access.count; ++i)
    {
        assert(mm_chunk_at(&access, i, &entry) == MM_CHUNK_OK);
        if (entry.type == type)
            break;
    }
    assert(i < access.count);
    mm_native_archive_input_close(&input);
    return entry;
}
static int mount(Host *h, MMI32 id, const char *path)
{
    MMResourceServices profile = {0};
    MMPreviewSessionServices s = services(h->current);
    return mm_preview_session_add(&h->current->state, id, path, strlen(path), &profile, NULL, &s);
}
static void source_tests(const char *path, const char *other)
{
    Host h;
    MMStorageAllocator a;
    MMNativeArchiveInput root = {0};
    MMResourceServices profile = {0};
    MMMovieSessionGraph graph, root_graph;
    MMChunkEntry background, actor;
    MMResourceCache *first, *second, *saved_cache;
    MMPreviewSession *session;
    void *resolved;
    int f, i, r;
    background = fixture_key(path, 0x424b4744UL);
    actor = fixture_key(other, 0x544d504cUL);
    setup(&h);
    assert(mount(&h, 1, path) == MM_PREVIEW_SESSION_CONTENT_ARGUMENT);
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_OK);
    session = &h.current->state;
    assert(mount(&h, 0, path) == MM_PREVIEW_SESSION_CONTENT_ARGUMENT);
    assert(mount(&h, 5, "missing-preview-content.3cn") == MM_PREVIEW_SESSION_EXTERNAL);
    assert(mount(&h, 5, path) == MM_PREVIEW_SESSION_OK);
    assert(mount(&h, 5, path) == MM_PREVIEW_SESSION_OK && h.opened_content == 2 && session->source_count == 1);
    assert(mount(&h, 5, other) == MM_PREVIEW_SESSION_OK && session->source_count == 2);
    assert(mount(&h, 6, path) == MM_PREVIEW_SESSION_OK && session->source_count == 3);
    first = mm_preview_session_resolve_cache(session, 5, background.type, background.number);
    second = mm_preview_session_resolve_cache(session, 5, actor.type, actor.number);
    assert(first && second && first != second);
    assert(mm_preview_session_resolve_cache(session, 6, background.type, background.number) != first);
    assert(!mm_preview_session_resolve_cache(session, 7, background.type, background.number));
    assert(mm_preview_session_resolve_graph(session, 5, actor.type, actor.number, NULL, &graph));
    resolved = graph.context;
    assert(!mm_preview_session_resolve_graph(session, 7, actor.type, actor.number, NULL, &graph) &&
           graph.context == resolved);
    assert(mm_preview_session_resolve_graph(session, 5, background.type, background.number, NULL, &graph) &&
           graph.context != resolved);
    assert(open_content(h.current, path, strlen(path), &root) == 1);
    saved_cache = session->cache;
    session->cache = mm_native_archive_input_cache(&root, 1024, &profile);
    assert(session->cache && session->cache != first);
    assert(mm_preview_session_resolve_cache(session, 0, background.type, background.number) == session->cache);
    assert(!mm_preview_session_resolve_cache(session, 0, actor.type, actor.number));
    root_graph = mm_native_archive_input_graph(&root);
    assert(mm_preview_session_resolve_graph(session, 0, background.type, background.number, &root_graph, &graph) &&
           graph.context == root_graph.context);
    assert(!mm_preview_session_resolve_graph(session, 0, actor.type, actor.number, &root_graph, &graph));
    mm_resource_cache_release(session->cache);
    session->cache = saved_cache;
    mm_native_archive_input_close(&root);
    for (f = -2; f <= 0; ++f)
        for (i = 1; i <= 2; ++i)
        {
            h.calls = 0;
            h.fail_at = i;
            h.failure = f;
            r = mount(&h, 8, path);
            assert(r == (f == -2 ? MM_PREVIEW_SESSION_EXCEPTION :
                         f == -1 ? MM_PREVIEW_SESSION_MEMORY : MM_PREVIEW_SESSION_EXTERNAL));
            assert(session->source_count == 3 && session->running);
        }
    h.fail_at = 0;
    h.unhealthy = 1;
    assert(mount(&h, 8, path) == MM_PREVIEW_SESSION_CONTENT_CACHE && session->source_count == 3);
    h.unhealthy = 0;
    assert(mm_preview_session_resolve_cache(session, 5, background.type, background.number) == first);
    dispose(&h);
    setup(&h);
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_OK);
    session = &h.current->state;
    assert(mm_storage_dispose(&session->sources) == MM_STORAGE_OK);
    a.context = &h;
    a.resize = resize;
    a.release = release_storage;
    assert(mm_storage_init(&session->sources, &a) == MM_STORAGE_OK);
    h.fail_alloc = 1;
    assert(mount(&h, 5, path) == MM_PREVIEW_SESSION_MEMORY && !session->source_count);
    h.fail_alloc = 0;
    assert(mount(&h, 5, path) == MM_PREVIEW_SESSION_OK);
    assert(mm_preview_session_resolve_cache(session, 5, background.type, background.number));
    dispose(&h);
}
int main(int argc, char **argv)
{
    if (argc != 3)
        return 2;
    open_tests();
    source_tests(argv[1], argv[2]);
    puts("Preview session: replacement ownership, runtime lease, palettes, archive mounts, source lookup and fault "
         "cleanup passed.");
    return 0;
}
