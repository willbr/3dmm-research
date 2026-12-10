#include "mm/preview_session.h"
#include "mm/movie_scene.h"
#include "mm/native_named_file.h"
#include "mm/native_text.h"
#include "mm/preview_admission.h"
#include "mm/preview_objects.h"
#include "mm/private_archive_cache.h"
#include "mm/scene_data.h"
#include "mm/scene_edit.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct Host
{
    MMPreviewSession *current, *candidate_view;
    const char *asset_path;
    MMNativeArchiveInput prepared;
    MMArchiveReader *path_reader;
    MMChunkEntry rejected;
    MMStorageAllocator cache_allocator;
    MMResourceTypedHost cache_host;
    int calls, fail_at, failure, input, taken, candidates;
    int missing_palette, malformed_palette, short_palette, missing_shade, other_order, unhealthy;
    int begins, ends, runtime_busy, opened_content, releases, report, report_failure;
    int begin_calls, fail_alloc, fail_cache, bad_budget;
    int path_preparations, path_result;
    void *active_shade;
    char shade_tables[2];
    int releases_at_stage, expect_actor_release, shade_commits, shade_restores, reject_admission;
    char log[256];
    unsigned logged;
} Host;
static void log_event(Host *h, char c)
{
    assert(h->logged < sizeof(h->log));
    h->log[h->logged++] = c;
}
static int step(Host *h)
{
    return ++h->calls == h->fail_at ? h->failure : 1;
}
static void begin(void *v)
{
    Host *h = v;
    ++h->begin_calls;
}
static int healthy(void *v)
{
    const Host *h = v;
    return !h->unhealthy;
}
static int report(void *v, int result, const MMChunkEntry *failed)
{
    Host *h = v;
    h->report = result;
    if (failed)
        h->rejected = *failed;
    log_event(h, 'E');
    return h->report_failure ? h->report_failure : 1;
}
static int prepare_candidate(void *v, MMPreviewSession *candidate)
{
    Host *h = v;
    h->candidate_view = candidate;
    ++h->candidates;
    return step(h);
}
static void assets_taken(void *v)
{
    Host *h = v;
    assert(!h->prepared.reader && !h->prepared.stored.file && !h->prepared.live);
    ++h->taken;
}
static int shade_stage(void *v, const MMReadStream *stream, void **previous)
{
    Host *h = v;
    unsigned char shade[4];
    int result;
    assert(stream->length == sizeof(shade) && mm_read_exact(stream, 0, shade, sizeof(shade)));
    assert(shade[0] == 1 && shade[1] == 2 && shade[2] == 3 && shade[3] == 4);
    result = step(h);
    if (result <= 0)
        return result;
    assert((previous != NULL) == (h->active_shade != NULL));
    if (previous)
    {
        *previous = h->active_shade;
        h->releases_at_stage = h->releases;
    }
    h->active_shade = (h->active_shade == &h->shade_tables[0]) ? &h->shade_tables[1] : &h->shade_tables[0];
    return 1;
}
static void shade_finish(void *v, void *previous, int published)
{
    Host *h = v;
    assert(previous && h->active_shade != previous);
    assert(h->releases == h->releases_at_stage + h->expect_actor_release);
    if (published)
    {
        assert(h->current == h->candidate_view);
        ++h->shade_commits;
    }
    else
    {
        h->active_shade = previous;
        ++h->shade_restores;
    }
}
static int reject_admission(void *v, MMPreviewSession *next)
{
    Host *h = v;
    assert(h->active_shade == &h->shade_tables[1] && next->running);
    assert(mm_preview_live_adopt(&next->live, h) == MM_PREVIEW_LIVE_OK);
    return 0;
}
static int runtime_begin(void *v)
{
    Host *h = v;
    ++h->begins;
    return h->runtime_busy ? 0 : step(h);
}
static int resource_fixture(void *v, void (*lookup)(MMNativeArchiveLookup *), MMNativeArchiveLookup *request)
{
    Host *h = (Host *)v;
    MMPrivateArchiveProfile profile = mm_native_archive_profile(MM_TEXT_WINDOWS, 0, 0, 0);
    MMPrivateArchive *archive = mm_native_private_archive_temporary(&profile);
    MMArchiveWriter writer;
    MMCollectionHeader header = {0};
    MMResourceCache *cache;
    unsigned char wire[1036];
    const unsigned short order = 1;
    static const unsigned char shade[] = {1, 2, 3, 4};
    static const unsigned char packed[] = {'K', 'C', 'D', 'C', 4, 0, 0, 1};
    MMU32 number;
    unsigned i;
    MMNativePathChar expected[MM_STRING_MAX + 1];
    (void)lookup;
    assert(mm_native_archive_filename("resources", expected, NULL));
    assert(mm_native_paths_equal(mm_native_filename_path(request->name), expected));
    assert(archive);
    writer = mm_private_archive_writer(archive);
    if (!h->missing_palette)
    {
        header.kind = MM_COLLECTION_ARRAY;
        header.big_endian = (*(const unsigned char *)&order == 0) ^ h->other_order;
        header.width = h->malformed_palette ? 8 : 4;
        header.count = h->malformed_palette ? 128 : 256;
        assert(mm_collection_header_write(&header, wire, sizeof(wire)) == MM_STORAGE_OK);
        for (i = 0; i < 1024; ++i)
            wire[12 + i] = (unsigned char)i;
        assert(mm_chunk_add_bytes(&writer.edit, writer.payloads->files, 0x474c4352UL, wire,
                                  sizeof(wire) - h->short_palette, &number) == MM_CHUNK_OK && number == 0);
    }
    if (!h->missing_shade)
    {
        assert(mm_chunk_add_bytes(&writer.edit, writer.payloads->files, 0x544d4150UL,
                                  h->bad_budget == 2 ? packed : shade,
                                  h->bad_budget == 2 ? sizeof(packed) : sizeof(shade), &number) == MM_CHUNK_OK &&
               number == 0);
        if (h->bad_budget)
            assert(mm_chunk_set_flag(&writer.edit, 0x544d4150UL, number, MM_CHUNK_PACKED, 1) == MM_CHUNK_OK);
    }
    request->selected = 1;
    cache = mm_private_archive_cache_create(archive, 0, NULL, NULL, NULL);
    assert(cache);
    mm_private_archive_close(archive);
    request->cache = cache;
    return MM_ARCHIVE_READ_OK;
}
static int open_input(Host *h, const char *path, MMNativeArchiveInput *out)
{
    MMArchiveReaderOptions options = {0};
    MMNativeArchiveOpenOptions open_options = {NULL, 255, MM_NATIVE_ARCHIVE_PREVIEW, 0, 0};
    MMNativeArchivePathHost opener = {NULL, NULL, 0, NULL, resource_fixture};
    options.max_packed_bytes = 64UL * 1024 * 1024;
    options.max_string_bytes = 64UL * 1024 * 1024;
    open_options.reader = &options;
    opener.context = h;
    return mm_native_archive_input_open_path(out, path, strlen(path), &open_options,
                                             !strcmp(path, "resources") ? &opener : NULL, NULL) == MM_ARCHIVE_READ_OK;
}
static int open_archive(void *v, const char *path, size_t length, MMNativeArchiveInput *out)
{
    Host *h = v;
    int r = step(h);
    if (strcmp(path, "resources"))
        ++h->opened_content;
    if (r <= 0)
        return r;
    assert(strlen(path) == length);
    return open_input(h, path, out) ? step(h) : 0;
}
static void release_actor(void *v, void *actor)
{
    Host *h = v;
    assert(v == actor);
    ++h->releases;
    log_event(h, 'A');
}
static void runtime_end(void *v)
{
    Host *h = v;
    h->active_shade = NULL;
    ++h->ends;
    log_event(h, 'B');
}
static MMPreviewSessionServices services(Host *h)
{
    MMPreviewSessionServices s;
    memset(&s, 0, sizeof(s));
    s.context = h;
    s.begin = begin;
    s.healthy = healthy;
    s.report = report;
    s.prepare_candidate = prepare_candidate;
    s.assets_taken = assets_taken;
    s.archives.context = h;
    s.archives.open = open_archive;
    s.shade_stage = shade_stage;
    s.shade_finish = shade_finish;
    s.runtime_begin = runtime_begin;
    s.actor_release = release_actor;
    s.runtime_end = runtime_end;
    if (h->reject_admission)
        s.admit = reject_admission;
    return s;
}
static void *resize_cache(void *v, void *p, MMU32 old, MMU32 bytes, int priority)
{
    Host *h = (Host *)v;
    (void)old;
    (void)priority;
    return h->fail_cache ? NULL : realloc(p, bytes);
}
static void release_storage(void *v, void *p, MMU32 bytes)
{
    (void)v;
    (void)bytes;
    free(p);
}
static void setup(Host *h, const char *path)
{
    memset(h, 0, sizeof(*h));
    h->input = 1;
    h->asset_path = path;
    h->cache_allocator.context = h;
    h->cache_allocator.resize = resize_cache;
    h->cache_allocator.release = release_storage;
    h->cache_host.owner = &h->cache_allocator;
    h->current = mm_preview_session_create();
    assert(h->current);
}
static int open_on(Host *h, MMPreviewSession **slot, int require, int preserve)
{
    MMPreviewSessionServices s = services(h);
    const char path[] = "resources";
    const int taken = h->taken;
    MMArchiveReader *prepared;
    int result;
    if (h->input)
        assert(open_input(h, h->asset_path, &h->prepared));
    prepared = h->prepared.reader;
    s.archives.cache.typed = &h->cache_host;
    result = mm_preview_session_open(slot, h->input ? &h->prepared : NULL, path, sizeof(path) - 1, require,
                                     preserve, &s);
    if (result == MM_PREVIEW_SESSION_OK)
        assert(*slot == h->candidate_view);
    if (h->taken == taken)
        assert(h->prepared.reader == prepared);
    mm_native_archive_input_close(&h->prepared);
    return result;
}
static int open_session(Host *h, int require, int preserve)
{
    return open_on(h, &h->current, require, preserve);
}
static void dispose(Host *h)
{
    const MMPreviewSessionServices s = services(h);
    mm_preview_session_destroy(h->current, &s);
    h->current = NULL;
}
static void open_tests(const char *path)
{
    Host h;
    MMPreviewSession *old, *other = NULL;
    MMPreviewOrbit orbit;
    MMArchiveReader *old_assets, *old_resources;
    MMPreviewLiveServices live = {0};
    int n, i, f, r;
    setup(&h, path);
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_OK);
    n = h.calls;
    assert(h.current->running && h.begins == 1 && h.taken == 1);
    assert(h.current->palette[0] == 0 && h.current->palette[1020] == 255 &&
           h.current->palette[40] == 40 && h.current->palette[41] == 41 &&
           h.current->palette[42] == 42 && h.current->palette[43] == 0);
    live.context = &h;
    live.actor_release = release_actor;
    h.current->orbit.framed = 1;
    assert(!mm_preview_session_resolve_cache(h.current, 12, 0, 5) &&
           h.current->has_missing_resource);
    assert(mm_preview_live_adopt(&h.current->live, &h) == MM_PREVIEW_LIVE_OK);
    mm_preview_session_clear(h.current, 1, &live);
    assert(h.current->orbit.framed && !h.current->live.actors.count &&
           !h.current->has_missing_resource);
    mm_preview_session_clear(h.current, 0, &live);
    assert(!h.current->orbit.framed);
    assert(mm_preview_live_adopt(&h.current->live, &h) == MM_PREVIEW_LIVE_OK);
    dispose(&h);
    assert(h.ends == 1 && h.logged == 3 && !memcmp(h.log, "AAB", 3));
    for (f = -2; f <= 0; ++f)
        for (i = 1; i <= n; ++i)
        {
            setup(&h, path);
            old = h.current;
            h.fail_at = i;
            h.failure = f;
            r = open_session(&h, 1, 0);
            assert(r != MM_PREVIEW_SESSION_OK && h.current == old);
            if (f < 0)
                assert(r == (f == -1 ? MM_PREVIEW_SESSION_MEMORY : MM_PREVIEW_SESSION_EXCEPTION));
            dispose(&h);
        }
    setup(&h, path);
    h.input = 0;
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_TRANSFER && !h.begin_calls && !h.candidates);
    assert(open_session(&h, 0, 0) == MM_PREVIEW_SESSION_OK && !h.current->cache);
    dispose(&h);
    setup(&h, path);
    h.missing_palette = 1;
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_PALETTE_MISSING && !h.begins);
    assert(h.logged == 1 && h.log[0] == 'E');
    dispose(&h);
    setup(&h, path);
    h.malformed_palette = 1;
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_PALETTE);
    assert(h.logged == 1 && h.log[0] == 'E');
    dispose(&h);
    setup(&h, path);
    h.short_palette = 1;
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_PALETTE);
    dispose(&h);
    setup(&h, path);
    h.missing_shade = 1;
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_PALETTE);
    dispose(&h);
    setup(&h, path);
    h.bad_budget = 1;
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_BUDGET_HEADER && !h.begins);
    h.bad_budget = 2;
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_BUDGET_LIMIT && !h.begins);
    assert(h.rejected.type == 0x544d4150UL && h.rejected.number == 0);
    dispose(&h);
    setup(&h, path);
    h.other_order = 1;
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_OK && h.current->palette[40] == 43 &&
           h.current->palette[41] == 42 && h.current->palette[42] == 41 && h.current->palette[43] == 0);
    dispose(&h);
    setup(&h, path);
    h.unhealthy = 1;
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_CACHE && h.ends == 1);
    dispose(&h);
    setup(&h, path);
    h.fail_cache = 1;
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_CACHE && h.ends == 1);
    dispose(&h);
    setup(&h, path);
    h.missing_palette = 1;
    h.report_failure = -1;
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_MEMORY);
    dispose(&h);
    setup(&h, path);
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_OK);
    old = h.current;
    old->orbit.framed = 1;
    old->orbit.object = 3;
    old->orbit.center[1] = 12;
    orbit = old->orbit;
    h.calls = 0;
    assert(mm_preview_live_adopt(&old->live, &h) == MM_PREVIEW_LIVE_OK);
    h.expect_actor_release = 1;
    assert(open_session(&h, 1, 1) == MM_PREVIEW_SESSION_OK && h.begins == 1 && !h.ends);
    assert(!memcmp(&h.current->orbit, &orbit, sizeof(orbit)));
    assert(h.shade_commits == 1 && !h.shade_restores && h.active_shade == &h.shade_tables[1]);
    n = h.calls;
    dispose(&h);
    for (f = -2; f <= 0; ++f)
        for (i = 1; i <= n; ++i)
        {
            setup(&h, path);
            assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_OK);
            old = h.current;
            old_assets = old->assets.reader;
            old_resources = old->resources.reader;
            h.calls = 0;
            h.fail_at = i;
            h.failure = f;
            assert(open_session(&h, 1, 1) != MM_PREVIEW_SESSION_OK && h.current == old && old->running &&
                   !h.ends);
            assert(old->assets.reader == old_assets && old->resources.reader == old_resources);
            assert(h.active_shade == &h.shade_tables[0] && !h.shade_commits && !h.shade_restores);
            dispose(&h);
        }
    setup(&h, path);
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_OK);
    old = h.current;
    h.reject_admission = 1;
    h.expect_actor_release = 1;
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_EXTERNAL && h.current == old);
    assert(old->running && !h.ends && !h.shade_commits && h.shade_restores == 1 &&
           h.active_shade == &h.shade_tables[0]);
    dispose(&h);
    setup(&h, path);
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_OK);
    old = h.current;
    assert(open_on(&h, &other, 1, 0) == MM_PREVIEW_SESSION_RUNTIME && !other && !h.ends && old->running);
    dispose(&h);

    setup(&h, path);
    h.runtime_busy = 1;
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_RUNTIME && !h.current->running && !h.ends);
    h.runtime_busy = 0;
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_OK);
    dispose(&h);
}

static int prepare_path_reader(void *v, MMArchiveReader *reader)
{
    Host *h = v;
    assert(reader && mm_archive_reader_access(reader).count > 0);
    assert(h->calls == 2 && !h->candidates && !h->begins);
    ++h->path_preparations;
    if (h->path_result > 0)
        h->path_reader = reader;
    return h->path_result;
}

static void open_file_tests(const char *path)
{
    const char resources[] = "resources";
    const int failures[] = {MM_PREVIEW_SESSION_EXCEPTION, MM_PREVIEW_SESSION_MEMORY, MM_PREVIEW_SESSION_EXTERNAL};
    Host h;
    MMPreviewSession *previous;
    MMPreviewSessionServices s;
    int r, status;
    for (r = -2; r <= 0; ++r)
    {
        setup(&h, path);
        previous = h.current;
        h.path_result = r;
        s = services(&h);
        s.prepare_archive = prepare_path_reader;
        status = mm_preview_session_open_file(&h.current, path, strlen(path), resources, sizeof(resources) - 1, 0, &s);
        assert(status == failures[r + 2]);
        assert(h.current == previous && h.path_preparations == 1 && h.begin_calls == 1 && !h.candidates &&
               !h.begins && !h.logged);
        dispose(&h);
    }
    setup(&h, path);
    previous = h.current;
    s = services(&h);
    s.prepare_archive = prepare_path_reader;
    h.fail_at = 2;
    assert(mm_preview_session_open_file(&h.current, path, strlen(path), resources, sizeof(resources) - 1, 0, &s) ==
           MM_PREVIEW_SESSION_EXTERNAL);
    assert(h.current == previous && !h.path_preparations && !h.candidates && !h.begins && h.logged == 1);
    h.fail_at = h.calls = 0;
    h.path_result = 1;
    assert(mm_preview_session_open_file(&h.current, path, strlen(path), resources, sizeof(resources) - 1, 0, &s) ==
           MM_PREVIEW_SESSION_OK);
    assert(h.path_preparations == 1 && h.current == h.candidate_view && h.current->assets.reader == h.path_reader &&
           h.begins == 1 && h.current->running);
    dispose(&h);
}

static void *resize(void *v, void *p, MMU32 old, MMU32 bytes, int priority)
{
    Host *h = (Host *)v;
    (void)old;
    (void)priority;
    return h->fail_alloc ? 0 : realloc(p, bytes);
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
    MMPreviewSessionServices s = services(h);
    return mm_preview_session_add(h->current, id, path, strlen(path), &s);
}

static char *alias_path(const char *path)
{
    const size_t length = strlen(path);
    const char *leaf = path + length;
    char *alias = malloc(length + 3);
    size_t prefix;
    assert(alias);
    while (leaf != path && leaf[-1] != '/' && leaf[-1] != '\\')
        --leaf;
    prefix = (size_t)(leaf - path);
    memcpy(alias, path, prefix);
    memcpy(alias + prefix, "./", 2);
    memcpy(alias + prefix + 2, leaf, length - prefix + 1);
    return alias;
}

static int header_prefix(void *context, const MMReadStream *stream)
{
    return mm_read_exact(stream, 0, context, 4) ? MM_MOVIE_OK : MM_MOVIE_IO;
}

static void source_tests(const char *path, const char *other)
{
    Host h;
    MMStorageAllocator a;
    MMMovieSessionGraph graph, root_graph;
    MMChunkEntry background, actor;
    MMResourceCache *first, *second, *sibling;
    MMPreviewSession *session;
    MMTagServices tags;
    MMTag tag = {0};
    char *alias;
    unsigned char mounted_bytes[4], stored_bytes[4], retained_bytes[4];
    void *resolved;
    int f, i, r;
    background = fixture_key(path, 0x424b4744UL);
    actor = fixture_key(other, 0x544d504cUL);
    setup(&h, path);
    assert(mount(&h, 1, path) == MM_PREVIEW_SESSION_CONTENT_ARGUMENT);
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_OK);
    session = h.current;
    assert(mount(&h, 0, path) == MM_PREVIEW_SESSION_CONTENT_ARGUMENT);
    assert(mount(&h, 5, "missing-preview-content.3cn") == MM_PREVIEW_SESSION_EXTERNAL);
    assert(mount(&h, 5, path) == MM_PREVIEW_SESSION_OK);
    assert(mount(&h, 5, path) == MM_PREVIEW_SESSION_OK && h.opened_content == 2 && session->mount_count == 1);
    assert(mount(&h, 5, other) == MM_PREVIEW_SESSION_OK && session->mount_count == 2);
    assert(mount(&h, 6, path) == MM_PREVIEW_SESSION_OK && session->mount_count == 3);
    first = mm_preview_session_resolve_cache(session, 5, background.type, background.number);
    second = mm_preview_session_resolve_cache(session, 5, actor.type, actor.number);
    assert(first && second && first != second);
    assert(mm_preview_session_resolve_cache(session, 6, background.type, background.number) != first);
    assert(!mm_preview_session_resolve_cache(session, 7, background.type, background.number));
    assert(session->has_missing_resource && session->missing_resource.sid == 7 &&
           session->missing_resource.type == background.type && session->missing_resource.number == background.number);
    assert(mm_preview_session_resolve_graph(session, 5, actor.type, actor.number, &graph));
    assert(session->missing_resource.sid == 7);
    resolved = graph.context;
    assert(!mm_preview_session_resolve_graph(session, 7, actor.type, actor.number, &graph) &&
           graph.context == resolved);
    assert(mm_preview_session_resolve_graph(session, 5, background.type, background.number, &graph) &&
           graph.context != resolved);
    assert(session->cache && session->cache != first);
    assert(mm_preview_session_resolve_cache(session, 0, background.type, background.number) == session->cache);
    assert(!mm_preview_session_resolve_cache(session, 0, actor.type, actor.number));
    tags = mm_preview_session_tag_services(session);
    tag.sid = 5;
    tag.type = actor.type;
    tag.number = actor.number;
    assert(mm_tag_resource_access(&tag, 0, &tags).cache == second);
    tag.sid = 0;
    assert(!mm_tag_resource_access(&tag, 0, &tags).cache);
    assert(session->has_missing_resource && session->missing_resource.sid == 0);
    tag.cache = second;
    assert(mm_tag_resource_access(&tag, 0, &tags).cache == second);
    tag.cache = NULL;
    tag.type = background.type;
    tag.number = background.number;
    assert(mm_tag_resource_access(&tag, 0, &tags).cache == session->cache);
    root_graph = mm_native_archive_input_graph(&session->assets);
    assert(mm_preview_session_resolve_graph(session, 0, background.type, background.number, &graph) &&
           graph.context == root_graph.context);
    assert(!mm_preview_session_resolve_graph(session, 0, actor.type, actor.number, &graph));
    for (f = -2; f <= 0; ++f)
        for (i = 1; i <= 2; ++i)
        {
            h.calls = 0;
            h.fail_at = i;
            h.failure = f;
            r = mount(&h, 8, path);
            assert(r == (f == -2 ? MM_PREVIEW_SESSION_EXCEPTION :
                         f == -1 ? MM_PREVIEW_SESSION_MEMORY : MM_PREVIEW_SESSION_EXTERNAL));
            assert(session->mount_count == 3 && session->sources.count == 2 && session->running);
        }
    h.fail_at = 0;
    h.unhealthy = 1;
    assert(mount(&h, 8, path) == MM_PREVIEW_SESSION_CONTENT_CACHE && session->mount_count == 3);
    h.unhealthy = 0;
    assert(mm_preview_session_resolve_cache(session, 5, background.type, background.number) == first);
    assert(mm_preview_session_resolve_graph(session, 5, background.type, background.number, &root_graph));
    alias = alias_path(path);
    assert(mount(&h, 5, alias) == MM_PREVIEW_SESSION_OK && session->mount_count == 4);
    free(alias);
    assert(session->sources.count == 2);
    assert(mm_preview_session_resolve_cache(session, 5, background.type, background.number) == first);
    assert(mm_preview_session_resolve_graph(session, 5, background.type, background.number, &graph) &&
           graph.context == root_graph.context);
    tag.cache = second;
    tag.type = actor.type;
    tag.number = actor.number;
    mm_tag_dup(&tag, &tags);
    assert(mm_preview_session_resolve_graph(session, 5, actor.type, actor.number, &graph));
    assert(graph.payload(graph.context, &actor, header_prefix, mounted_bytes) == MM_MOVIE_OK);
    assert(graph.stored(graph.context, &actor, header_prefix, stored_bytes) == MM_MOVIE_OK);
    dispose(&h);
    assert(mm_resource_cache_contains(second, actor.type, actor.number, 0));
    graph = mm_movie_cache_graph(second);
    assert(graph.payload(graph.context, &actor, header_prefix, retained_bytes) == MM_MOVIE_OK);
    assert(!memcmp(mounted_bytes, retained_bytes, sizeof(mounted_bytes)));
    sibling = mm_resource_cache_typed_sibling(second, 0);
    assert(sibling);
    mm_tag_close(&tag, &tags);
    graph = mm_movie_cache_graph(sibling);
    assert(graph.payload(graph.context, &actor, header_prefix, retained_bytes) == MM_MOVIE_OK);
    assert(!memcmp(mounted_bytes, retained_bytes, sizeof(mounted_bytes)));
    assert(graph.stored(graph.context, &actor, header_prefix, retained_bytes) == MM_MOVIE_OK);
    assert(!memcmp(stored_bytes, retained_bytes, sizeof(stored_bytes)));
    mm_resource_cache_release(sibling);
    setup(&h, path);
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_OK);
    session = h.current;
    assert(mm_storage_dispose(&session->mounts) == MM_STORAGE_OK);
    a.context = &h;
    a.resize = resize;
    a.release = release_storage;
    assert(mm_storage_init(&session->mounts, &a) == MM_STORAGE_OK);
    h.fail_alloc = 1;
    assert(mount(&h, 5, path) == MM_PREVIEW_SESSION_MEMORY && !session->mount_count);
    assert(mm_storage_dispose(&session->mounts) == MM_STORAGE_OK);
    assert(mm_storage_init(&session->mounts, NULL) == MM_STORAGE_OK);
    assert(mm_source_dispose(&session->sources) == MM_STORAGE_OK);
    assert(mm_source_init(&session->sources, 0, &a) == MM_STORAGE_OK);
    assert(mount(&h, 5, path) == MM_PREVIEW_SESSION_MEMORY && !session->mount_count && !session->sources.count);
    assert(!mm_preview_session_resolve_cache(session, 5, background.type, background.number));
    h.fail_alloc = 0;
    assert(mount(&h, 5, path) == MM_PREVIEW_SESSION_OK);
    assert(mm_preview_session_resolve_cache(session, 5, background.type, background.number));
    dispose(&h);
}
static int apply_seek_edit(void *context, MMU32 scene, const MMU32 *actor, int list,
                          const MMMovieSceneJournal *next)
{
    mm_preview_session_scene_edit_applied(context, scene, actor, list, next);
    return 1;
}

static int unused_cue(void *context, MMPreviewSession *session, const MMPreviewCue *cue, MMAudioCounter offset)
{
    (void)context;
    (void)session;
    (void)cue;
    (void)offset;
    assert(0);
    return 0;
}

static int unused_wave(void *context, const unsigned char *bytes, size_t size, double *duration)
{
    (void)context;
    (void)bytes;
    (void)size;
    (void)duration;
    assert(0);
    return 0;
}

static void record_stop(void *context)
{
    ++*(int *)context;
}

typedef struct CursorSeekFixture
{
    MMPreviewSession *session;
    MMPreviewObjectRows *objects;
    MMI32 evaluated_frame;
    int cancellations, evaluations, clears, reject_cancel;
} CursorSeekFixture;

static int cancel_cursor_preview(void *context)
{
    CursorSeekFixture *fixture = context;
    ++fixture->cancellations;
    return !fixture->reject_cancel;
}

static const MMPreviewActor *cursor_actor_view(const void *actor)
{
    return actor;
}

static int evaluate_cursor_actor(void *context, void *object, MMI32 frame)
{
    CursorSeekFixture *fixture = context;
    MMPreviewActor *actor = object;
    assert(fixture->cancellations > fixture->evaluations);
    fixture->evaluated_frame = frame;
    actor->number = (MMU32)(frame + 20);
    ++fixture->evaluations;
    return 1;
}

static void clear_cursor_audio(void *context)
{
    CursorSeekFixture *fixture = context;
    assert(fixture->session->live.status.frame == fixture->evaluated_frame);
    assert(fixture->session->playback.presentation.cursor.finished && !fixture->objects->count);
    ++fixture->clears;
}

static void dispose_cursor_actor(void *context, void *actor)
{
    (void)context;
    (void)actor;
}

static void cursor_seek_tests(void)
{
    MMPreviewSession p;
    MMPreviewSessionServices dispose = {0};
    MMPreviewLiveServices seek = {0};
    MMPreviewObjectRows objects;
    MMPreviewActor actor = {0};
    CursorSeekFixture fixture = {0};
    MMPreviewCursorSeek cursor = {NULL, cancel_cursor_preview, NULL};
    Host storage = {0};
    MMStorageAllocator allocator = {NULL, resize, release_storage};
    int detail = 99;
    allocator.context = &storage;
    assert(mm_preview_session_init(&p, NULL) && mm_preview_object_rows_init(&objects, &allocator));
    dispose.actor_release = dispose_cursor_actor;
    fixture.session = &p;
    fixture.objects = cursor.objects = &objects;
    seek.context = cursor.context = p.playback.audio.context = &fixture;
    seek.actor_seek = evaluate_cursor_actor;
    p.playback.audio.clear = clear_cursor_audio;
    p.live.actor_view = cursor_actor_view;
    assert(mm_preview_live_adopt(&p.live, &actor) == MM_PREVIEW_LIVE_OK);
    p.live.status.ready = p.live.status.scene = p.live.status.timeline = 1;
    p.live.status.first = -3;
    p.live.status.last = 5;
    p.live.status.frame = p.live.publication.frame = 1;
    p.playback.presentation.cursor.finished = 1;

    p.playback.selected = 0;
    fixture.reject_cancel = 1;
    assert(mm_preview_session_seek_cursor(&p, -2, &seek, &cursor, &detail) == MM_PREVIEW_CURSOR_SEEK_REJECTED);
    fixture.reject_cancel = 0;
    p.playback.selected = -1;
    assert(mm_preview_session_seek_cursor(&p, -2, &seek, &cursor, &detail) == MM_PREVIEW_CURSOR_SEEK_REJECTED);
    assert(fixture.cancellations == 2 && !fixture.evaluations && detail == 99);
    p.playback.selected = 0;
#if LONG_MAX > 2147483647L
    assert(mm_preview_session_seek_cursor(&p, 2147483648L, &seek, &cursor, &detail) == MM_PREVIEW_CURSOR_SEEK_REJECTED);
    assert(fixture.cancellations == 3 && detail == 99);
#endif
    assert(mm_preview_session_seek_cursor(&p, 6, &seek, &cursor, &detail) == MM_PREVIEW_CURSOR_SEEK_EVALUATION);
    assert(detail == MM_PREVIEW_LIVE_FRAME && !fixture.evaluations && !fixture.clears);
    assert(p.live.status.frame == 1 && p.playback.presentation.cursor.finished);

    storage.fail_alloc = 1;
    assert(mm_preview_session_seek_cursor(&p, -2, &seek, &cursor, &detail) == MM_PREVIEW_CURSOR_SEEK_CAPTURE);
    assert(detail == MM_STORAGE_MEMORY && !objects.count && fixture.evaluations == 1 && fixture.clears == 1);
    assert(p.live.publication.frame == -2 && !p.playback.presentation.cursor.finished &&
           p.playback.presentation.cursor.restore_audio);
    storage.fail_alloc = 0;
    p.playback.presentation.cursor.finished = 1;
    assert(mm_preview_session_seek_cursor(&p, -1, &seek, &cursor, &detail) == MM_PREVIEW_CURSOR_SEEK_OK);
    assert(fixture.evaluations == 2 && fixture.clears == 2 && p.live.status.frame == -1);
    assert(objects.count == 1 && mm_preview_object_rows_data(&objects)->number == 19);
    mm_preview_object_rows_dispose(&objects);
    mm_preview_session_dispose(&p, &dispose);
}

static void camera_edit_tests(void)
{
    MMPreviewSession p = {0};
    MMMovieCameraEdit edit;
    p.live.status.asset_number = 10;
    p.live.status.first = p.live.status.frame = -5;
    p.live.status.camera_count = 4;
    assert(mm_preview_session_prepare_camera_edit(&p, 11, 2, &edit));
    assert(edit.scene == 11 && edit.frame == MM_SCENE_OPENING_CAMERA_FRAME && edit.camera == 2);
    p.live.status.frame = -2;
    assert(!mm_preview_session_prepare_camera_edit(&p, 10, 4, &edit));
    assert(edit.scene == 11 && edit.frame == MM_SCENE_OPENING_CAMERA_FRAME && edit.camera == 2);
    assert(mm_preview_session_prepare_camera_edit(&p, 10, 0, &edit));
    assert(edit.scene == 10 && edit.frame == -2 && edit.camera == 0);
}

typedef struct SceneViewFixture
{
    MMU32 camera;
    int seeks, reject_opening;
} SceneViewFixture;

static int seek_view_camera(void *context, MMU32 camera)
{
    SceneViewFixture *fixture = context;
    ++fixture->seeks;
    fixture->camera = camera;
    return camera != 1 || !fixture->reject_opening;
}

static void restore_scene_view_tests(void)
{
    const MMPreviewSessionServices dispose = {0};
    const MMMovieCameraEdit opening = {12, MM_SCENE_OPENING_CAMERA_FRAME, 1};
    const MMMovieCameraEdit later = {12, 3, 2}, other = {13, MM_SCENE_OPENING_CAMERA_FRAME, 99};
    MMMovieSceneRange range = {12, -1, 6};
    SceneViewFixture fixture = {0};
    MMPreviewLiveServices seek = {0};
    MMMovieCameraJournal cameras;
    MMPreviewSession p;
    const MMPreviewLiveCamera *track;
    int stops = 0;
    assert(mm_preview_session_init(&p, NULL) && mm_movie_camera_journal_init(&cameras, NULL));
    seek.context = &fixture;
    seek.camera = seek_view_camera;
    p.live.status.ready = p.live.status.scene = p.live.status.timeline = p.live.status.background = 1;
    p.live.status.asset_number = 12;
    p.live.status.camera_count = 3;
    p.live.original_first = p.live.status.first = 1;
    p.live.original_last = p.live.status.last = 5;
    assert(mm_preview_live_camera_add(&p.live, 1, 0) == MM_PREVIEW_LIVE_OK &&
           mm_preview_live_camera_add(&p.live, 4, 2) == MM_PREVIEW_LIVE_OK);
    assert(mm_preview_live_seal(&p.live) == MM_PREVIEW_LIVE_OK);
    assert(mm_preview_live_range(&p.live, -2, 8) == MM_PREVIEW_LIVE_OK);
    p.live.status.frame = p.live.publication.frame = -2;
    p.playback.presentation.cursor.finished = 1;
    p.playback.presentation.frames.presented_scene = 0;
    p.playback.audio.context = &stops;
    p.playback.audio.stop = record_stop;
    assert(mm_movie_camera_journal_set(&cameras, &other) && mm_movie_camera_journal_set(&cameras, &later) &&
           mm_movie_camera_journal_set(&cameras, &opening));

    range.scene = 13;
    assert(mm_preview_session_restore_scene_view(&p, &range, &cameras, &seek) == MM_PREVIEW_LIVE_SCENE && !fixture.seeks);
    range.scene = 12;
    fixture.reject_opening = 1;
    assert(mm_preview_session_restore_scene_view(&p, &range, &cameras, &seek) == MM_PREVIEW_LIVE_CAMERA);
    assert(fixture.seeks == 2 && !fixture.camera && p.live.publication.frame == -2);
    assert(p.live.status.ready && p.live.status.first == -2 && p.live.status.last == 8 && p.live.status.frame == -2);
    track = (const MMPreviewLiveCamera *)p.live.cameras.storage.buffers[0].data;
    assert(p.live.cameras.count == 2 && track[0].frame == -2 && track[1].frame == 4);
    assert(p.playback.presentation.frames.presented_scene == 0);

    fixture.reject_opening = 0;
    assert(mm_preview_session_restore_scene_view(&p, &range, &cameras, &seek) == MM_PREVIEW_LIVE_OK);
    assert(fixture.seeks == 3 && fixture.camera == 1 && p.live.status.current_camera == 1);
    assert(p.live.status.first == -1 && p.live.status.last == 6 && p.live.status.frame == -1);
    track = (const MMPreviewLiveCamera *)p.live.cameras.storage.buffers[0].data;
    assert(p.live.cameras.count == 3 && track[0].frame == -1 && track[1].frame == 3 && track[2].frame == 4);
    assert(!stops && p.playback.presentation.cursor.finished && p.playback.presentation.frames.presented_scene == -1);

    assert(mm_preview_session_restore_scene_view(&p, &range, NULL, &seek) == MM_PREVIEW_LIVE_OK);
    assert(!fixture.camera && p.live.cameras.count == 2 && !stops);
    mm_movie_camera_journal_dispose(&cameras);
    mm_preview_session_dispose(&p, &dispose);
}

typedef struct SceneOrderRecoveryFixture
{
    MMPreviewSession *session;
    MMPreviewSceneOrderServices services;
    int target_status, seek_camera, attempts, restores, seeks;
} SceneOrderRecoveryFixture;

static int admit_recovery_fixture(void *context, MMU32 scene, const MMMovieSceneJournal *journal)
{
    SceneOrderRecoveryFixture *fixture = context;
    MMPreviewSession *session = fixture->session;
    MMPreviewLiveStatus *live = &session->live.status;
    const int restoring = journal == &session->scene_edits.journal;
    const int result = restoring ? MM_PREVIEW_ADMIT_OK : fixture->target_status;
    assert(scene == (restoring ? 10U : 12U));
    ++fixture->attempts;
    fixture->restores += restoring;
    session->playback.selected = -1;
    live->ready = result == MM_PREVIEW_ADMIT_OK;
    if (live->ready)
    {
        live->asset_number = scene;
        live->first = live->frame = session->live.publication.frame = 1;
        session->live.publication.phase = MM_MOVIE_FRAME_COMMITTED;
    }
    return result;
}

static int seek_recovery_camera(void *context, MMU32 index)
{
    SceneOrderRecoveryFixture *fixture = context;
    assert(index == 0 && fixture->session->live.status.asset_number == 10);
    ++fixture->seeks;
    return fixture->seek_camera;
}

static int apply_recovery_order(void *context, MMU32 scene, const MMU32 *actor, int scene_list,
                               const MMMovieSceneJournal *journal)
{
    SceneOrderRecoveryFixture *fixture = context;
    (void)scene;
    assert(scene_list && !actor);
    return mm_preview_session_apply_scene_order(fixture->session, journal, &fixture->services);
}

static void scene_order_recovery_tests(void)
{
    const MMPreviewSessionServices dispose = {0};
    const MMMovieSceneOrderEdit remove = {MM_MOVIE_SCENE_REMOVE, 0, 0, NULL};
    const MMMovieSceneSlot first = {{10, 1, 10, 0}, 0}, second = {{12, 1, 10, 0}, 1};
    MMPreviewSession p;
    MMPreviewLiveServices seek = {0};
    SceneOrderRecoveryFixture fixture = {0};
    int stops = 0;
    assert(mm_preview_session_init(&p, NULL));
    seek.context = fixture.services.context = &fixture;
    seek.camera = seek_recovery_camera;
    fixture.session = &p;
    fixture.services.actor_view = p.live.actor_view = cursor_actor_view;
    fixture.services.live = &seek;
    fixture.services.admit = admit_recovery_fixture;
    p.live.status.ready = p.live.status.scene = p.live.status.timeline = p.live.status.background = 1;
    p.live.status.asset_number = 10;
    p.live.status.camera_count = 1;
    p.live.status.first = 1;
    p.live.status.last = 10;
    p.live.status.frame = p.live.publication.frame = 7;
    p.live.publication.phase = MM_MOVIE_FRAME_COMMITTED;
    p.playback.selected = 0;
    p.playback.audio.context = &stops;
    p.playback.audio.stop = record_stop;
    p.playback.directory.ready = 1;
    assert(mm_movie_scene_order_append(&p.playback.directory, &first) &&
           mm_movie_scene_order_append(&p.playback.directory, &second));

    fixture.target_status = MM_PREVIEW_ADMIT_MEMORY;
    fixture.seek_camera = 1;
    assert(mm_movie_scene_edits_order(&p.scene_edits, &p.playback.directory, &remove,
                                      &fixture, apply_recovery_order) == -1);
    assert(fixture.attempts == 2 && fixture.restores == 1 && fixture.seeks == 1 && !stops);
    assert(p.live.status.asset_number == 10 && p.live.status.frame == 7 && p.playback.selected == 0);
    assert(mm_preview_session_playback_order(&p)->count == 2);

    fixture.target_status = MM_PREVIEW_ADMIT_DEPENDENCIES;
    fixture.seek_camera = 0;
    assert(!mm_movie_scene_edits_order(&p.scene_edits, &p.playback.directory, &remove,
                                       &fixture, apply_recovery_order));
    assert(fixture.attempts == 4 && fixture.restores == 2 && fixture.seeks == 2 && !stops);
    assert(p.live.status.asset_number == 10 && p.live.status.frame == 1 && p.playback.selected == -1);
    assert(mm_preview_session_playback_order(&p)->count == 2);

    fixture.target_status = MM_PREVIEW_ADMIT_OK;
    assert(mm_movie_scene_edits_order(&p.scene_edits, &p.playback.directory, &remove,
                                      &fixture, apply_recovery_order) == 1);
    assert(fixture.attempts == 5 && fixture.restores == 2 && fixture.seeks == 2 && stops == 1);
    assert(p.live.status.asset_number == 12 && p.live.status.frame == 1 && p.playback.selected == 0);
    assert(mm_preview_session_playback_order(&p)->count == 1);
    mm_preview_session_dispose(&p, &dispose);
}

typedef struct RangeExtensionFixture
{
    MMPreviewSession *session;
    MMMovieRangeEdit prepared;
    int cancelled, seeks, finished, cleared, published, abandoned, status;
    int reject_prepare, reject_capture, camera_error;
    MMI32 reject_first;
} RangeExtensionFixture;

static int cancel_range_previews(void *context)
{
    ++((RangeExtensionFixture *)context)->cancelled;
    return 1;
}

static int prepare_range(void *context, const MMMovieRangeEdit *edit)
{
    RangeExtensionFixture *fixture = context;
    fixture->prepared = *edit;
    return !fixture->reject_prepare;
}

static int seek_range_camera(void *context, MMU32 camera)
{
    RangeExtensionFixture *fixture = context;
    ++fixture->seeks;
    assert(camera == 1);
    return fixture->session->live.status.first == fixture->reject_first ? fixture->camera_error : 1;
}

static int finish_range(void *context, int status)
{
    RangeExtensionFixture *fixture = context;
    ++fixture->finished;
    fixture->status = status;
    return status == MM_PREVIEW_LIVE_OK && !fixture->reject_capture;
}

static void publish_range(void *context)
{
    RangeExtensionFixture *fixture = context;
    assert(fixture->session->live.status.frame == fixture->prepared.frame);
    assert(!fixture->session->playback.presentation.cursor.finished && fixture->cleared == 1);
    ++fixture->published;
}

static void clear_range_audio(void *context)
{
    RangeExtensionFixture *fixture = context;
    assert(fixture->status == MM_PREVIEW_LIVE_OK && !fixture->reject_capture && !fixture->published);
    ++fixture->cleared;
}

static void abandon_range(void *context)
{
    RangeExtensionFixture *fixture = context;
    assert(fixture->session->playback.selected == -1);
    ++fixture->abandoned;
}

static void range_extension_tests(void)
{
    MMPreviewSession p;
    const MMPreviewSessionServices dispose = {0};
    RangeExtensionFixture fixture = {0};
    MMPreviewLiveServices seek = {0};
    MMPreviewRangeExtension edit = {NULL, cancel_range_previews, prepare_range, finish_range, abandon_range, publish_range};
    const MMPreviewLiveCamera *cameras;
    assert(mm_preview_session_init(&p, NULL));
    fixture.session = &p;
    fixture.reject_first = 9;
    seek.context = edit.context = &fixture;
    seek.camera = seek_range_camera;
    p.playback.audio.context = &fixture;
    p.playback.audio.clear = clear_range_audio;
    p.live.status.ready = p.live.status.scene = p.live.status.timeline = p.live.status.background = 1;
    p.live.status.camera_count = 3;
    p.live.original_first = p.live.status.first = p.live.status.frame = 1;
    p.live.original_last = p.live.status.last = 3;
    p.playback.selected = 0;
    p.playback.presentation.cursor.finished = 1;
    assert(mm_preview_live_camera_add(&p.live, 1, 1) == MM_PREVIEW_LIVE_OK);
    assert(mm_preview_live_camera_add(&p.live, 3, 2) == MM_PREVIEW_LIVE_OK);
    cameras = (const MMPreviewLiveCamera *)p.live.cameras.storage.buffers[0].data;

    assert(mm_preview_session_extend_range(&p, 0, &seek, &edit) == MM_PREVIEW_RANGE_DIRECTION && !fixture.cancelled);
    assert(mm_preview_session_extend_range(&p, 1, &seek, &edit) == MM_PREVIEW_RANGE_BOUNDARY && fixture.cancelled == 1);
    fixture.reject_prepare = 1;
    assert(!mm_preview_session_extend_range(&p, -1, &seek, &edit) && !fixture.seeks && !fixture.finished);
    fixture.reject_prepare = 0;
    fixture.reject_capture = 1;
    assert(!mm_preview_session_extend_range(&p, -1, &seek, &edit) && fixture.seeks == 2);
    assert(p.live.status.first == 1 && p.live.status.frame == 1 && p.live.status.current_camera == 1);
    assert(cameras[0].frame == 1 && cameras[1].frame == 3 && p.playback.presentation.cursor.finished);
    assert(fixture.finished == 1 && !fixture.cleared && !fixture.published && !fixture.abandoned);
    fixture.reject_capture = 0;
    fixture.reject_first = 0;
    assert(!mm_preview_session_extend_range(&p, -1, &seek, &edit));
    assert(fixture.status == MM_PREVIEW_LIVE_CAMERA && fixture.seeks == 4 && !fixture.abandoned);
    assert(p.live.status.first == 1 && p.live.status.frame == 1);

    fixture.reject_first = 9;
    assert(mm_preview_session_extend_range(&p, -1, &seek, &edit) == 1 && fixture.published == 1);
    assert(p.live.status.first == 0 && p.live.status.frame == 0 && p.live.status.last == 3);
    assert(cameras[0].frame == 0 && cameras[1].frame == 3 && p.playback.presentation.cursor.restore_audio);
    fixture.reject_capture = 1;
    fixture.reject_first = 0;
    assert(!mm_preview_session_extend_range(&p, -1, &seek, &edit));
    assert(fixture.abandoned == 1 && fixture.published == 1 && p.live.status.first == 0);

    p.playback.selected = 0;
    p.live.status.frame = 0;
    fixture.reject_first = -1;
    fixture.camera_error = -1;
    assert(!mm_preview_session_extend_range(&p, -1, &seek, &edit));
    assert(fixture.status == MM_PREVIEW_LIVE_SEEK_MEMORY && fixture.abandoned == 2 && fixture.published == 1);
    mm_preview_session_dispose(&p, &dispose);
}

static void seek_schedule_tests(void)
{
    MMPreviewSession p;
    const MMPreviewSessionServices services = {0};
    MMPreviewPlaybackAudio audio = {NULL, unused_cue, NULL, NULL, NULL, record_stop, unused_wave, NULL, NULL};
    const MMPreviewLiveScene first = {10, 0, 0}, second = {11, 0, 0}, third = {12, 0, 0};
    const MMMovieCameraEdit camera = {11, 1, 2};
    const MMMovieSceneRange edit = {11, 1, 5}, invalid = {11, 5, 1}, prior = {11, 1, 3}, other = {12, -1, 2};
    const MMMovieSceneOrderEdit move = {MM_MOVIE_SCENE_MOVE, 1, 0, NULL};
    const MMCaptionFonts invalid_fonts = {0};
    MMMovieSceneOrderEdit append = {MM_MOVIE_SCENE_INSERT, 0, 2, NULL};
    Host storage = {0};
    MMStorageAllocator allocator;
    MMMovieRangeJournal ranges, draft;
    MMMovieTimingRange range;
    const MMMovieSoundSchedule *schedule;
    MMMovieSoundSchedule *candidate = NULL;
    int stops = 0;
    assert(mm_preview_session_init(&p, NULL));
    audio.context = &stops;
    assert(mm_preview_session_restore_audio(&p) && !p.playback.schedule);
    mm_preview_session_playback_audio(&p, &audio);
    assert(!mm_preview_session_restore_audio(&p) && !p.playback.schedule);
    p.scene_edits.journal.order.ready = 1;
    assert(mm_movie_scene_order_insert(&p.scene_edits.journal.order, &p.scene_edits.journal.added_scenes, 0, &first) == 1);
    assert(mm_movie_scene_order_insert(&p.scene_edits.journal.order, &p.scene_edits.journal.added_scenes, 1, &second) == 1);
    p.live.status.ready = 1;
    p.live.status.scene = 1;
    p.live.status.asset_number = first.number;
    p.live.status.first = p.live.publication.frame = 1;
    p.live.publication.phase = MM_MOVIE_FRAME_COMMITTED;
    p.playback.selected = 0;
    assert(mm_preview_session_restore_audio(&p) && !p.playback.schedule);
    p.playback.selected = 1;
    p.live.status.asset_number = second.number;
    p.missing_resource.number = 7;
    p.has_missing_resource = 1;
    assert(mm_preview_session_restore_audio(&p));
    schedule = mm_preview_session_seek_schedule(&p);
    assert(schedule && mm_movie_sound_schedule_size(schedule) == 2);
    assert(p.has_missing_resource && p.missing_resource.number == 7 && !p.playback.presentation.clock.restore_music);

    assert(mm_movie_scene_edits_camera(&p.scene_edits, &camera, &p, apply_seek_edit) == 1);
    assert(mm_preview_session_seek_schedule(&p) == schedule && mm_movie_sound_schedule_size(schedule) == 2);
    append.definition = &third;
    assert(mm_movie_scene_edits_order(&p.scene_edits, &p.playback.directory, &append, &p, apply_seek_edit) == 1);
    assert(mm_preview_session_seek_schedule(&p) == schedule && mm_movie_sound_schedule_size(schedule) == 2);

    allocator.context = &storage;
    allocator.resize = resize;
    allocator.release = release_storage;
    assert(mm_movie_range_journal_init(&ranges, NULL) && mm_movie_range_journal_set(&ranges, &other));
    assert(mm_movie_range_journal_init(&draft, &allocator) && mm_movie_range_journal_set(&draft, &prior));
    assert(mm_preview_session_stage_range_edit(&p, mm_preview_session_playback_order(&p), &ranges, &invalid,
                                              &draft, &candidate) == MM_SOUND_REFRAME_MISMATCH);
    assert(!candidate && draft.count == 1 && mm_movie_range_journal_find(&draft, prior.scene)->last == prior.last);
    storage.fail_alloc = 1;
    assert(mm_preview_session_stage_range_edit(&p, mm_preview_session_playback_order(&p), &ranges, &edit,
                                              &draft, &candidate) == MM_SOUND_REFRAME_MEMORY);
    assert(!candidate && draft.count == 1 && mm_movie_range_journal_find(&draft, prior.scene)->last == prior.last);
    storage.fail_alloc = 0;
    assert(mm_preview_session_stage_range_edit(&p, mm_preview_session_playback_order(&p), &ranges, &edit,
                                              &draft, &candidate) == MM_SOUND_REFRAME_OK);
    assert(ranges.count == 1 && !mm_movie_range_journal_find(&ranges, edit.scene));
    assert(draft.count == 2 && mm_movie_range_journal_find(&draft, other.scene)->first == other.first &&
           mm_movie_range_journal_find(&draft, edit.scene)->last == edit.last);
    assert(mm_movie_sound_schedule_range(candidate, 1, &range) && range.chunk == 11 && range.last == 5);
    assert(mm_movie_sound_schedule_range(schedule, 1, &range) && range.last == 1);
    mm_movie_sound_schedule_destroy(candidate);
    mm_movie_range_journal_dispose(&ranges);
    mm_movie_range_journal_dispose(&draft);

    assert(mm_movie_scene_edits_range(&p.scene_edits, &edit, &p, apply_seek_edit) == 1);
    schedule = mm_preview_session_seek_schedule(&p);
    assert(mm_movie_sound_schedule_size(schedule) == 2);
    assert(mm_movie_sound_schedule_range(schedule, 1, &range) && range.chunk == 11 && range.last == 5);
    assert(mm_movie_scene_edits_order(&p.scene_edits, &p.playback.directory, &move, &p, apply_seek_edit) == 1);
    schedule = mm_preview_session_seek_schedule(&p);
    p.live.status.asset_number = first.number;
    assert(!mm_movie_sound_schedule_size(schedule) && mm_preview_session_restore_audio(&p));
    assert(mm_movie_sound_schedule_range(schedule, 0, &range) && range.chunk == 11 && range.last == 5);

    assert(!mm_preview_session_caption_fonts(&p, &invalid_fonts) && mm_movie_sound_schedule_size(schedule) == 2);
    assert(mm_preview_session_caption_fonts(&p, NULL) && !mm_movie_sound_schedule_size(schedule));
    assert(mm_preview_session_restore_audio(&p) && mm_movie_sound_schedule_size(schedule) == 2);
    mm_preview_session_seek_schedule_rate(&p, 24);
    assert(!mm_movie_sound_schedule_size(schedule) && mm_preview_session_restore_audio(&p));
    assert(mm_movie_sound_schedule_frame_seconds(schedule) == 1.0 / 24);
    mm_preview_session_playback_audio(&p, NULL);
    assert(stops == 1 && !mm_movie_sound_schedule_size(schedule));
    mm_preview_session_dispose(&p, &services);
}

static int commit_test_frame(void *context, MMI32 frame)
{
    MMPreviewSession *p = context;
    p->live.publication.frame = p->live.status.frame = frame;
    return 1;
}

typedef struct DocumentSelectionFixture
{
    MMPreviewSession *session;
    MMPreviewObjectRows *objects;
    MMPreviewActor *actor;
    int admit_status, read_status, keep_framing, used;
    char trace[16];
} DocumentSelectionFixture;

static void selection_step(DocumentSelectionFixture *fixture, char step)
{
    assert(fixture->used < (int)sizeof(fixture->trace) - 1);
    fixture->trace[fixture->used++] = step;
    fixture->trace[fixture->used] = 0;
}

static void clear_selection(void *context)
{
    DocumentSelectionFixture *fixture = context;
    assert(fixture->session->playback.selected == -1 && !fixture->objects->count);
    selection_step(fixture, 'C');
}

static int admit_selection(void *context, MMU32 scene, int keep_framing)
{
    DocumentSelectionFixture *fixture = context;
    MMPreviewSession *p = fixture->session;
    selection_step(fixture, 'L');
    fixture->keep_framing = keep_framing;
    if (fixture->admit_status <= 0)
        return fixture->admit_status;
    p->live.status.ready = p->live.status.scene = p->live.status.timeline = 1;
    p->live.status.asset_number = fixture->actor->number = scene;
    p->live.status.first = p->live.status.last = scene == 10 ? 1 : -5;
    commit_test_frame(p, p->live.status.first);
    p->live.publication.phase = MM_MOVIE_FRAME_COMMITTED;
    return 1;
}

static void reset_selection_framing(void *context) { selection_step(context, 'I'); }
static void cut_selection_audio(void *context) { selection_step(context, 'T'); }
static void stop_selection_audio(void *context) { selection_step(context, 'S'); }

static int play_selection_audio(void *context, MMPreviewSession *session, const MMPreviewCue *cue, MMAudioCounter offset)
{
    DocumentSelectionFixture *fixture = context;
    assert(fixture->session == session && session->playback.selected == 1);
    assert(cue->number == 20 && cue->frame == -5 && session->live.publication.frame == -5);
    assert(!offset.low && !offset.high);
    selection_step(fixture, 'P');
    return 1;
}

static void selection_capture_failed(void *context, int status)
{
    assert(status == MM_STORAGE_MEMORY);
    selection_step(context, 'A');
}

static int read_selection_sounds(void *context, MMI32 index)
{
    DocumentSelectionFixture *fixture = context;
    const MMU32 scene = index == 0 ? 10 : 12;
    assert(fixture->session->playback.selected == -1 && fixture->objects->count == 1);
    assert(mm_preview_object_rows_data(fixture->objects)->number == scene);
    selection_step(fixture, 'W');
    return fixture->read_status;
}

static void document_selection_tests(void)
{
    MMPreviewSession p;
    MMPreviewSessionServices dispose = {0};
    const MMPreviewLiveScene first = {10, 0, 0}, second = {12, 0, 0};
    const unsigned keep = MM_MOVIE_SCENE_KEEP_AUDIO | MM_MOVIE_SCENE_KEEP_FRAMING;
    MMPreviewObjectRows objects;
    MMPreviewActor actor = {0};
    DocumentSelectionFixture fixture = {0};
    MMPreviewDocumentSelection selection = {NULL, NULL, clear_selection, admit_selection, reset_selection_framing,
                                            selection_capture_failed, read_selection_sounds};
    MMPreviewPlaybackHost host = {0};
    MMPolledMovieResult update;
    MMPreviewCue opening_cue = {0};
    MMMovieSceneOrder *order;
    Host storage = {0};
    MMStorageAllocator allocation = {NULL, resize, release_storage};
    assert(mm_preview_session_init(&p, NULL) && mm_preview_object_rows_init(&objects, NULL));
    order = &p.scene_edits.journal.order;
    order->ready = 1;
    assert(mm_movie_scene_order_insert(order, &p.scene_edits.journal.added_scenes, 0, &first));
    assert(mm_movie_scene_order_insert(order, &p.scene_edits.journal.added_scenes, 1, &second));
    p.live.actor_view = cursor_actor_view;
    assert(mm_preview_live_adopt(&p.live, &actor) == MM_PREVIEW_LIVE_OK);
    dispose.actor_release = dispose_cursor_actor;
    fixture.session = &p;
    fixture.objects = selection.objects = &objects;
    fixture.actor = &actor;
    fixture.admit_status = fixture.read_status = 1;
    selection.context = p.playback.audio.context = &fixture;
    p.playback.audio.stop = stop_selection_audio;
    p.playback.audio.cut = cut_selection_audio;
    host.context = &p;
    host.seek_frame = commit_test_frame;
    host.order = order;
    host.document_selection = &selection;

    assert(!mm_preview_session_select_document_scene(&p, order, 2, 0, &selection) && !fixture.used);
    assert(mm_preview_session_select_document_scene(&p, order, 0, MM_MOVIE_SCENE_INITIAL | keep, &selection) == 1);
    assert(!strcmp(fixture.trace, "LSW") && fixture.keep_framing && p.playback.selected == 0);
    assert(p.playback.presentation.cursor.restore_audio && p.live.status.frame == 1);
    fixture.used = 0;
    assert(mm_preview_session_select_document_scene(&p, order, 1, keep, &selection) == 1);
    assert(!strcmp(fixture.trace, "CLTW") && fixture.keep_framing && p.playback.selected == 1);
    assert(!p.playback.presentation.cursor.restore_audio && p.live.status.frame == -5);
    fixture.used = 0;
    assert(mm_preview_session_select_document_scene(&p, order, 0, 0, &selection) == 1);
    assert(!strcmp(fixture.trace, "CSLISW") && !fixture.keep_framing && p.playback.selected == 0);

    opening_cue.frame = -5;
    opening_cue.number = 20;
    assert(mm_preview_scene_sound_cue(&p.playback.sound, &opening_cue));
    assert(mm_preview_scene_sound_pause(&p.playback.sound, -5, MM_PLAYBACK_WAIT_CLICK, 0));
    p.playback.audio.play = play_selection_audio;
    fixture.used = 0;
    assert(mm_preview_session_playback_update(&p, 1, 0, 0, 0, &host, &update) == 1);
    assert(!fixture.used);
    assert(mm_preview_session_playback_update(&p, 1, 0, 167, 0, &host, &update) == 1);
    assert(!strcmp(fixture.trace, "TCLW") && fixture.keep_framing && p.playback.selected == 1);
    assert(update.scene_changed && p.live.status.frame == -5 && !p.playback.presentation.cursor.restore_audio);
    assert(mm_preview_session_playback_update(&p, 1, 0, 0, 0, &host, &update) == 1);
    assert(!strcmp(fixture.trace, "TCLWP") && update.wait == MM_PLAYBACK_WAIT_CLICK);
    assert(mm_preview_session_playback_update(&p, 1, 0, 10000, 0, &host, &update) == 1);
    assert(!strcmp(fixture.trace, "TCLWP") && p.live.status.frame == -5 && update.wait == MM_PLAYBACK_WAIT_CLICK);
    p.playback.audio.play = NULL;

    fixture.used = 0;
    assert(mm_preview_session_select_document_scene(&p, order, 0, 0, &selection) == 1);
    fixture.used = 0;
    fixture.read_status = 0;
    assert(mm_preview_session_playback_update(&p, 1, 0, 0, 0, &host, &update) == 1);
    assert(!mm_preview_session_playback_update(&p, 1, 0, 167, 0, &host, &update));
    assert(!strcmp(fixture.trace, "TCLWSS") && p.playback.selected == -1);
    assert(!update.scene_changed && !update.playing && p.playback.presentation.cursor.restore_audio);

    fixture.used = 0;
    fixture.read_status = 0;
    p.playback.presentation.cursor.finished = 1;
    assert(!mm_preview_session_select_document_scene(&p, order, 0, keep, &selection));
    assert(!strcmp(fixture.trace, "CLTWS") && p.playback.selected == -1 && p.playback.presentation.cursor.finished);
    fixture.used = 0;
    fixture.admit_status = -7;
    assert(mm_preview_session_select_document_scene(&p, order, 0, keep, &selection) == -7);
    assert(!strcmp(fixture.trace, "CL"));

    fixture.used = 0;
    fixture.admit_status = fixture.read_status = 1;
    mm_preview_object_rows_dispose(&objects);
    allocation.context = &storage;
    assert(mm_preview_object_rows_init(&objects, &allocation));
    storage.fail_alloc = 1;
    assert(mm_preview_session_select_document_scene(&p, order, 0, keep, &selection) == -1);
    assert(!strcmp(fixture.trace, "CLTA") && p.playback.selected == -1 && !objects.count);
    mm_preview_object_rows_dispose(&objects);
    mm_preview_session_dispose(&p, &dispose);
}

static void playback_poll_tests(void)
{
    MMPreviewSession p;
    const MMPreviewSessionServices services = {0};
    const MMPreviewLiveScene scene = {10, 0, 0};
    MMPreviewPlaybackHost host = {0};
    MMPolledMovieResult update;
    assert(mm_preview_session_init(&p, NULL));
    host.context = &p;
    host.seek_frame = commit_test_frame;
    p.scene_edits.journal.order.ready = 1;
    assert(mm_movie_scene_order_insert(&p.scene_edits.journal.order, &p.scene_edits.journal.added_scenes, 0, &scene));
    p.live.status.ready = p.live.status.scene = 1;
    p.live.status.asset_number = scene.number;
    p.live.status.first = p.live.status.frame = p.live.publication.frame = 1;
    p.live.status.last = 2;
    p.live.publication.phase = MM_MOVIE_FRAME_COMMITTED;
    assert(mm_preview_scene_sound_pause(&p.playback.sound, 1, MM_PLAYBACK_WAIT_CLICK, 0));
    assert(mm_preview_scene_sound_pause(&p.playback.sound, 2, MM_PLAYBACK_WAIT_TIME, 250));

    assert(mm_preview_session_playback_update(&p, 1, 1, -1, 0, &host, &update) == MM_POLLED_MOVIE_INVALID);
    assert(p.playback.selected == -1);
    assert(mm_preview_session_playback_update(&p, 1, 1, 0, 0, &host, &update) == 1);
    assert(p.playback.selected == 0 && update.wait == MM_PLAYBACK_WAIT_CLICK);
    assert(mm_preview_session_playback_update(&p, 1, 1, 10000, 0, &host, &update) == 1);
    assert(p.live.status.frame == 1 && update.wait == MM_PLAYBACK_WAIT_CLICK);
    assert(mm_preview_session_playback_update(&p, 1, 1, 0, 1, &host, &update) == 1);
    assert(p.live.status.frame == 1 && update.wait == MM_PLAYBACK_WAIT_NONE);
    assert(mm_preview_session_playback_update(&p, 1, 1, 167, 0, &host, &update) == 1);
    assert(p.live.status.frame == 2 && update.wait == MM_PLAYBACK_WAIT_TIME);
    assert(mm_preview_session_playback_update(&p, 1, 1, 4166, 0, &host, &update) == 1);
    assert(p.live.status.frame == 2 && update.wait == MM_PLAYBACK_WAIT_TIME);
    assert(mm_preview_session_playback_update(&p, 1, 1, 1, 0, &host, &update) == 1);
    assert(p.live.status.frame == 2 && update.wait == MM_PLAYBACK_WAIT_NONE);
    assert(mm_preview_session_playback_update(&p, 1, 1, 167, 0, &host, &update) == 1);
    assert(p.live.status.frame == 1 && update.playing && update.changed);
    assert(mm_preview_session_playback_update(&p, 1, 1, 0, 0, &host, &update) == 1);
    assert(update.wait == MM_PLAYBACK_WAIT_CLICK);
    mm_preview_session_dispose(&p, &services);
}

static void playback_directory_tests(const char *content, const char *movie)
{
    Host h;
    MMPreviewSession *p;
    MMStorageAllocator allocator = {0};
    MMMovieSessionScene expected, actual;
    MMU32 cursor = 0, slot;
    setup(&h, content);
    assert(mm_preview_session_load_playback_order(h.current) == MM_PREVIEW_ADMIT_CACHE);
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_OK);
    p = h.current;
    assert(mm_preview_session_load_playback_order(p) == MM_PREVIEW_ADMIT_SCENE_HEADER);
    assert(!p->playback.directory.ready && !p->playback.directory.count);
    dispose(&h);

    setup(&h, movie);
    assert(open_session(&h, 1, 0) == MM_PREVIEW_SESSION_OK);
    p = h.current;
    allocator.context = &h;
    allocator.resize = resize;
    allocator.release = release_storage;
    mm_movie_scene_order_dispose(&p->playback.directory);
    assert(mm_movie_scene_order_init(&p->playback.directory, &allocator));
    h.fail_alloc = 1;
    assert(mm_preview_session_load_playback_order(p) == MM_PREVIEW_ADMIT_MEMORY);
    assert(!p->playback.directory.ready && !p->playback.directory.count);
    h.fail_alloc = 0;
    assert(mm_preview_session_scene_at(p, 0, &actual) == MM_PREVIEW_ADMIT_OK);
    assert(mm_movie_session_next_scene(mm_archive_reader_movie(p->assets.reader), NULL, &cursor, &expected, &slot) ==
           MM_MOVIE_OK);
    assert(actual.number == expected.number && actual.first_frame == expected.first_frame &&
           actual.last_frame == expected.last_frame && actual.transition == expected.transition);
    assert(mm_movie_scene_order_data(mm_preview_session_playback_order(p))[0].slot == slot);
    h.fail_alloc = 1;
    assert(mm_preview_session_load_playback_order(p) == MM_PREVIEW_ADMIT_OK);
    assert(mm_preview_session_scene_at(p, p->playback.directory.count, &actual) == MM_PREVIEW_ADMIT_SCENE_HEADER);
    h.fail_alloc = 0;
    p->live.status.ready = p->live.status.scene = 1;
    p->live.status.asset_type = MM_SCENE_CHUNK;
    p->live.status.asset_number = expected.number;
    p->live.status.frame = expected.first_frame;
    assert(mm_preview_session_load_playback_presentation(p, NULL) == 1);
    assert(p->captions.count && p->captions.presentation.count == p->captions.count);
    assert(p->playback.sound.transition == expected.transition);
    p->live.status.asset_number = 0xffffffffUL;
    assert(mm_preview_session_load_playback_presentation(p, NULL) == 0);
    assert(!p->captions.count && !p->captions.presentation.count && !p->playback.sound.cue_count &&
           !p->playback.sound.pause_count);
    p->live.status.asset_number = expected.number;
    assert(mm_preview_session_load_playback_presentation(p, NULL) == 1 && p->captions.count);
    dispose(&h);
}

typedef struct ActorEditFixture
{
    MMPreviewLive *live;
    const MMPreviewActor *original;
    MMPreviewActor replacement[2];
    void *released[4];
    unsigned release_count, camera_calls;
    MMU32 failed;
    int reject_camera;
} ActorEditFixture;

static const MMPreviewActor *edit_actor_view(const void *actor) { return actor; }

static int load_edit_actor(void *context, MMU32 scene, MMU32 number, const MMMovieSceneJournal *edits, void **out)
{
    ActorEditFixture *fixture = context;
    (void)edits;
    assert(scene == 10 && number >= 4 && number <= 5);
    *out = fixture->replacement + number - 4;
    return 1;
}

static int seek_edit_actor(void *context, void *actor, MMI32 frame)
{
    ActorEditFixture *fixture = context;
    const MMPreviewActor *candidate = actor;
    assert(frame == 6);
    assert(candidate == fixture->replacement || candidate == fixture->replacement + 1 || candidate == fixture->original + 1);
    fixture->live->draw_clock = mm_wide_i32(8);
    if (fixture->reject_camera && fixture->camera_calls && candidate == fixture->replacement + 1)
        return 0;
    return candidate->number == fixture->failed ? -1 : 1;
}

static int select_edit_camera(void *context, MMU32 camera)
{
    ActorEditFixture *fixture = context;
    ++fixture->camera_calls;
    if (fixture->reject_camera && camera == 1)
    {
        fixture->live->status.ready = 0;
        return 0;
    }
    return 1;
}

static void release_edit_actor(void *context, void *actor)
{
    ActorEditFixture *fixture = context;
    assert(fixture->release_count < sizeof(fixture->released) / sizeof(*fixture->released));
    fixture->released[fixture->release_count++] = actor;
}

static void staged_actor_edit_test(void)
{
    const MMMovieSceneRange range = {10, 0, 10};
    const MMMovieCameraEdit camera = {10, 6, 1};
    MMPreviewSession session;
    MMPreviewSessionServices dispose = {0};
    MMPreviewLiveServices live = {0};
    MMPreviewSceneHost host = {0};
    MMPreviewActor original[2] = {{0}};
    ActorEditFixture fixture = {0};
    assert(mm_preview_session_init(&session, NULL));
    fixture.live = &session.live;
    fixture.original = original;
    host.live = &live;
    host.actor_view = session.live.actor_view = edit_actor_view;
    host.load_actor = load_edit_actor;
    live.context = dispose.context = &fixture;
    live.actor_release = dispose.actor_release = release_edit_actor;
    live.actor_seek = seek_edit_actor;
    live.camera = select_edit_camera;
    original[0].number = fixture.replacement[0].number = 4;
    original[1].number = fixture.replacement[1].number = 5;
    original[0].state.onStage = fixture.replacement[0].state.onStage = 1;
    original[1].state.onStage = fixture.replacement[1].state.onStage = 1;
    original[0].draw_order = mm_wide_i32(3);
    original[1].draw_order = session.live.draw_clock = mm_wide_i32(4);
    session.live.status.ready = session.live.status.scene = 1;
    session.live.status.asset_number = 10;
    session.live.original_first = session.live.status.first = 1;
    session.live.original_last = session.live.status.last = 10;
    session.live.status.frame = 6;
    session.playback.selected = 2;
    session.orbit.object = 0;
    assert(mm_preview_live_adopt(&session.live, original) == MM_PREVIEW_LIVE_OK);
    assert(mm_preview_live_adopt(&session.live, original + 1) == MM_PREVIEW_LIVE_OK);
    session.live.original_actors = 2;

    fixture.failed = 5;
    assert(mm_preview_session_replace_scene_actors(&session, 10, &session.scene_edits.journal, &host) == -1);
    assert(mm_preview_live_actor(&session.live, 0) == original && mm_preview_live_actor(&session.live, 1) == original + 1 &&
           fixture.release_count == 2 && fixture.released[0] == fixture.replacement &&
           fixture.released[1] == fixture.replacement + 1 && session.live.status.frame == 6 &&
           session.orbit.object == 0 && !mm_wide_compare(session.live.draw_clock, original[1].draw_order));
    fixture.release_count = 0;
    fixture.failed = 4;
    assert(mm_preview_session_edit_actor(&session, 10, 4, &session.scene_edits.journal, 1, &host) == -1);
    assert(mm_preview_live_actor(&session.live, 0) == original && fixture.release_count == 1 &&
           fixture.released[0] == fixture.replacement);
    assert(!mm_wide_compare(session.live.draw_clock, original[1].draw_order));
    fixture.failed = 0;
    assert(mm_preview_session_edit_actor(&session, 10, 4, &session.scene_edits.journal, 1, &host) == 1);
    assert(mm_preview_live_actor(&session.live, 0) == fixture.replacement && fixture.release_count == 2 &&
           fixture.released[1] == original);
    assert(!mm_wide_compare(fixture.replacement[0].draw_order, original[0].draw_order) && session.live.status.frame == 6 &&
           session.playback.selected == 2 && session.orbit.object == 0);

    session.live.status.timeline = session.live.status.background = 1;
    session.live.status.camera_count = 2;
    session.live.publication.frame = 6;
    assert(mm_preview_live_camera_add(&session.live, 1, 0) == MM_PREVIEW_LIVE_OK &&
           mm_preview_live_seal(&session.live) == MM_PREVIEW_LIVE_OK);
    assert(mm_movie_range_journal_set(&session.scene_edits.journal.ranges, &range) &&
           mm_movie_camera_journal_set(&session.scene_edits.journal.cameras, &camera));
    fixture.release_count = 0;
    fixture.reject_camera = 1;
    assert(mm_preview_session_edit_actor(&session, 10, 5, &session.scene_edits.journal, 1, &host) == 0);
    assert(mm_preview_live_actor(&session.live, 1) == original + 1 && fixture.release_count == 1 &&
           fixture.released[0] == fixture.replacement + 1 && fixture.camera_calls == 2);
    assert(session.live.status.ready && session.live.status.first == 1 && session.live.status.frame == 6 &&
           session.live.publication.frame == 6 && session.live.status.current_camera == 0 &&
           !mm_wide_compare(session.live.draw_clock, original[1].draw_order));

    fixture.reject_camera = 0;
    assert(mm_preview_session_edit_actor(&session, 10, 5, &session.scene_edits.journal, 1, &host) == 1);
    assert(mm_preview_live_actor(&session.live, 1) == fixture.replacement + 1 && fixture.release_count == 2 &&
           fixture.released[1] == original + 1 && session.live.status.first == 0 && session.live.status.current_camera == 1);
    mm_preview_session_dispose(&session, &dispose);
}

typedef struct MembershipFixture
{
    MMPreviewSession session;
    MMPreviewActor actors[4];
    MMU32 failed, released;
} MembershipFixture;

static int load_member(void *context, MMU32 scene, MMU32 number, const MMMovieSceneJournal *journal, void **out)
{
    MembershipFixture *fixture = context;
    (void)journal;
    assert(scene == 7 && number >= 2 && number <= 3);
    *out = fixture->actors + number - 1;
    return 1;
}

static int seek_member(void *context, void *actor, MMI32 frame)
{
    MembershipFixture *fixture = context;
    const MMPreviewActor *staged = actor;
    assert(frame == 5);
    fixture->session.live.draw_clock = mm_wide_i32(8);
    return staged->number == fixture->failed ? -1 : 1;
}

static void release_member(void *context, void *actor)
{
    MembershipFixture *fixture = context;
    const MMPreviewActor *released = actor;
    fixture->released |= (MMU32)1 << released->number;
}

static void staged_membership_test(void)
{
    const MMPreviewLiveScene scene = {7, 0, 0};
    MembershipFixture fixture = {0};
    MMPreviewSession *session = &fixture.session;
    MMPreviewSessionServices dispose = {0};
    MMPreviewLiveServices live = {0};
    MMPreviewSceneHost host = {0};
    MMMovieSceneJournal journal = {0};
    MMMovieActorTrackJournal tracks = {0};
    MMMovieActorMembership member = {0};
    MMI32 target = 0;
    assert(mm_preview_session_init(session, NULL));
    assert(mm_movie_scene_order_init(&journal.order, NULL));
    assert(mm_movie_scene_definitions_init(&journal.added_scenes, NULL));
    assert(mm_movie_membership_journal_init(&journal.members, NULL, NULL));
    journal.order.ready = 1;
    assert(mm_movie_scene_order_insert(&journal.order, &journal.added_scenes, 0, &scene));
    member.actor.scene = 7;
    member.membership = MM_ACTOR_MEMBERSHIP_ADDED;
    member.actor.number = 2;
    assert(mm_movie_membership_journal_set(&journal.members, &member));
    member.actor.number = 3;
    assert(mm_movie_membership_journal_set(&journal.members, &member));

    host.live = &live;
    host.load_actor = load_member;
    host.actor_view = session->live.actor_view = edit_actor_view;
    live.context = dispose.context = &fixture;
    live.actor_release = dispose.actor_release = release_member;
    live.actor_seek = seek_member;
    fixture.actors[0].number = 1;
    fixture.actors[1].number = 2;
    fixture.actors[2].number = 3;
    fixture.actors[3].number = 9;
    assert(mm_preview_live_adopt(&session->live, fixture.actors) == MM_PREVIEW_LIVE_OK);
    session->live.original_actors = 1;
    assert(mm_preview_live_adopt(&session->live, fixture.actors + 3) == MM_PREVIEW_LIVE_OK);
    session->live.status.ready = session->live.status.scene = session->live.virtual_scene = 1;
    session->live.status.asset_number = 7;
    session->live.status.frame = 5;
    session->live.draw_clock = mm_wide_i32(4);
    session->orbit.object = 0;

    fixture.failed = 3;
    assert(mm_preview_session_apply_actor_membership(session, &journal, &tracks, &target, &host) == -1);
    assert(fixture.released == ((1U << 2) | (1U << 3)) && mm_preview_live_actor(&session->live, 0) == fixture.actors);
    assert(!session->scene_edits.journal.members.count && !session->scene_edits.journal.added_scenes.count);
    assert(target == 0 && session->orbit.object == 0 && !mm_wide_compare(session->live.draw_clock, mm_wide_i32(4)));

    fixture.failed = fixture.released = 0;
    assert(mm_preview_session_apply_actor_membership(session, &journal, &tracks, &target, &host) == 1);
    assert(fixture.released == (1U << 1) && target == -1 && session->orbit.object == -1);
    assert(session->scene_edits.journal.members.count == 2 && session->scene_edits.journal.added_scenes.count == 1);
    assert(session->live.original_actors == 2 && mm_preview_live_actor(&session->live, 2) == fixture.actors + 3);

    member.actor.number = 2;
    member.membership = MM_ACTOR_MEMBERSHIP_DISCARDED;
    assert(mm_movie_membership_journal_set(&journal.members, &member));
    fixture.released = 0;
    target = session->orbit.object = 1;
    assert(mm_preview_session_apply_actor_membership(session, &journal, &tracks, &target, &host) == 2);
    assert(fixture.released == (1U << 2) && target == 0 && session->orbit.object == 0);
    assert(mm_preview_live_actor(&session->live, 0) == fixture.actors + 2 &&
           mm_preview_live_actor(&session->live, 1) == fixture.actors + 3 && session->live.status.frame == 5);
    mm_movie_membership_journal_dispose(&journal.members);
    mm_movie_scene_definitions_dispose(&journal.added_scenes);
    mm_movie_scene_order_dispose(&journal.order);
    mm_preview_session_dispose(session, &dispose);
}

int main(int argc, char **argv)
{
    if (argc != 4)
        return 2;
    open_tests(argv[1]);
    open_file_tests(argv[1]);
    source_tests(argv[1], argv[2]);
    cursor_seek_tests();
    camera_edit_tests();
    restore_scene_view_tests();
    scene_order_recovery_tests();
    range_extension_tests();
    seek_schedule_tests();
    document_selection_tests();
    playback_poll_tests();
    playback_directory_tests(argv[1], argv[3]);
    staged_actor_edit_test();
    staged_membership_test();
    puts("Preview session: replacement ownership, runtime lease, palettes, archive mounts, source lookup and fault "
         "cleanup passed.");
    return 0;
}
