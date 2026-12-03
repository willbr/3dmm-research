#include "mm/preview_session.h"
#include "mm/indexed_display.h"
#include "mm/native_archive_file.h"
#include "mm/preview_admission.h"
#include "mm/resource_lookup.h"
#include <stdlib.h>
#include <string.h>
#define PALETTE_TYPE 0x474c4352UL
#define SHADE_TYPE 0x544d4150UL
#define CONTENT_CACHE_BUDGET (32L << 20)

typedef struct PreviewSource
{
    MMI32 id;
    char *path;
    size_t path_bytes;
    MMNativeArchiveInput input;
    MMResourceCache *cache;
} PreviewSource;

static void close_source(PreviewSource *source)
{
    if (source->cache)
        mm_resource_cache_release(source->cache);
    mm_native_archive_input_close(&source->input);
    free(source->path);
}

int mm_preview_archive_resource(MMArchiveReader *reader, MMU32 type, MMU32 number, MMReadStream *out)
{
    const MMChunkAccess access = mm_archive_reader_access(reader);
    MMU32 position;
    const int status = mm_chunk_find(&access, type, number, &position);
    if (status == MM_CHUNK_NOT_FOUND)
        return MM_PREVIEW_RESOURCE_MISSING;
    return status == MM_CHUNK_OK &&
           (!out || mm_archive_reader_payload(reader, position, out) == MM_ARCHIVE_READ_OK);
}

static int runtime_owned;
static int failure(int r)
{
    return r == -1 ? MM_PREVIEW_SESSION_MEMORY : r == -2 ? MM_PREVIEW_SESSION_EXCEPTION : MM_PREVIEW_SESSION_EXTERNAL;
}
static int report(int result, const MMPreviewSessionServices *s)
{
    int r;
    if (result == MM_PREVIEW_SESSION_MEMORY || result == MM_PREVIEW_SESSION_EXCEPTION)
        return result;
    r = s->report(s->context, result);
    return r < 0 ? failure(r) : result;
}
int mm_preview_session_init(MMPreviewSession *p, const MMStorageAllocator *a)
{
    memset(p, 0, sizeof(*p));
    mm_preview_orbit_reset(&p->orbit);
    return mm_storage_init(&p->sources, a) == MM_STORAGE_OK;
}
void mm_preview_session_dispose(MMPreviewSession *p, const MMPreviewSessionServices *s)
{
    MMU32 i;
    PreviewSource *sources = (PreviewSource *)p->sources.buffers[0].data;
    s->clear_asset(s->context);
    s->dispose_live(s->context);
    for (i = 0; i < p->source_count; ++i)
        close_source(&sources[i]);
    p->source_count = 0;
    mm_storage_dispose(&p->sources);
    if (p->cache)
        s->cache_release(s->context, p->cache);
    p->cache = 0;
    if (p->running)
    {
        s->shared_material_release(s->context);
        s->shade_release(s->context);
        s->depth_end(s->context);
        s->runtime_end(s->context);
        p->running = runtime_owned = 0;
    }
}
static int palette(void *candidate, const MMPreviewSessionServices *s)
{
    MMReadStream stream;
    unsigned char bytes[1024];
    int r = s->resource(s->context, candidate, PALETTE_TYPE, 0, &stream);
    if (r == MM_PREVIEW_RESOURCE_MISSING)
        return MM_PREVIEW_SESSION_PALETTE_MISSING;
    if (r < 0)
        return failure(r);
    if (!r || !mm_palette_read_256(&stream, bytes))
        return MM_PREVIEW_SESSION_PALETTE;
    mm_display_palette_resolve_identity(bytes);
    memcpy(s->palette_output(s->context, candidate), bytes, sizeof(bytes));
    r = s->resource(s->context, candidate, SHADE_TYPE, 0, NULL);
    if (r < 0)
        return failure(r);
    return r == 1 ? MM_PREVIEW_SESSION_OK : MM_PREVIEW_SESSION_PALETTE;
}
int mm_preview_session_open(MMPreviewSession *p, const void *path, int require_asset, int preserve,
                            const MMPreviewSessionServices *s)
{
    void *candidate = 0;
    MMPreviewSession *next;
    MMReadStream shade;
    int r, assets, result;
    if (require_asset && !s->input_present(s->context))
        return report(MM_PREVIEW_SESSION_TRANSFER, s);
    s->begin(s->context);
    r = s->candidate_new(s->context, &candidate);
    if (r <= 0)
    {
        result = r == 0 ? MM_PREVIEW_SESSION_MEMORY : failure(r);
        goto done;
    }
    next = s->state(s->context, candidate);
    s->take_assets(s->context, candidate);
    r = s->open_resources(s->context, candidate, path);
    if (r <= 0)
    {
        result = failure(r);
        goto done;
    }
    assets = s->has_assets(s->context, candidate);
    if (assets)
    {
        r = s->budget(s->context, candidate, 0);
        if (r <= 0)
        {
            result = failure(r);
            goto done;
        }
    }
    r = s->budget(s->context, candidate, 1);
    if (r <= 0)
    {
        result = failure(r);
        goto done;
    }
    result = palette(candidate, s);
    if (result != MM_PREVIEW_SESSION_OK)
        goto done;
    if (runtime_owned && !p->running)
    {
        result = MM_PREVIEW_SESSION_RUNTIME;
        goto done;
    }
    if (!p->running)
    {
        r = s->runtime_begin(s->context);
        if (r <= 0)
        {
            result = failure(r);
            goto done;
        }
        r = s->depth_begin(s->context);
        if (r <= 0)
        {
            result = failure(r);
            goto done;
        }
        next->running = runtime_owned = 1;
    }
    if (assets)
    {
        r = s->cache_new(s->context, candidate, &next->cache);
        if (r < 0)
        {
            result = failure(r);
            goto done;
        }
        if (!r || !next->cache)
        {
            result = MM_PREVIEW_SESSION_CACHE;
            goto done;
        }
    }
    if (!s->healthy(s->context))
    {
        result = MM_PREVIEW_SESSION_CACHE;
        goto done;
    }
    r = s->resource(s->context, candidate, SHADE_TYPE, 0, &shade);
    if (r == 1)
        r = s->shade_load(s->context, &shade);
    else if (r == MM_PREVIEW_RESOURCE_MISSING)
        r = 0;
    if (r <= 0)
    {
        result = r < 0 ? failure(r) : MM_PREVIEW_SESSION_SHADE;
        goto done;
    }
    p->running = 0;
    next->running = 1;
    if (preserve)
        next->orbit = p->orbit;
    s->publish(s->context, &candidate);
    result = MM_PREVIEW_SESSION_OK;
done:
    if (result != MM_PREVIEW_SESSION_OK)
        result = report(result, s);
    if (candidate)
        s->candidate_release(s->context, candidate);
    return result;
}
int mm_preview_session_add(MMPreviewSession *p, MMI32 id, const char *path, size_t path_bytes,
                            const MMResourceServices *profile, MMChunkEntry *failed, const MMPreviewSessionServices *s)
{
    PreviewSource entry = {0};
    const PreviewSource *sources = (const PreviewSource *)p->sources.buffers[0].data;
    MMChunkEntry exceeded;
    MMArray array;
    MMU32 i;
    int r, result;
    s->begin(s->context);
    if (!p->running || id <= 0)
        return report(MM_PREVIEW_SESSION_CONTENT_ARGUMENT, s);
    for (i = 0; i < p->source_count; ++i)
        if (sources[i].id == id && sources[i].path_bytes == path_bytes && !memcmp(sources[i].path, path, path_bytes))
            return MM_PREVIEW_SESSION_OK;
    r = s->content_open(s->context, path, path_bytes, &entry.input);
    if (r <= 0)
    {
        result = failure(r);
        goto done;
    }
    r = mm_preview_archive_budget(entry.input.reader, &exceeded);
    if (r != MM_PREVIEW_BUDGET_OK)
    {
        if (r == MM_PREVIEW_BUDGET_LIMIT && failed)
            *failed = exceeded;
        close_source(&entry);
        return r == MM_PREVIEW_BUDGET_LIMIT ? MM_PREVIEW_SESSION_CONTENT_LIMIT : MM_PREVIEW_SESSION_CONTENT_HEADER;
    }
    entry.cache = mm_native_archive_input_cache(&entry.input, CONTENT_CACHE_BUDGET, profile);
    if (!entry.cache || !s->healthy(s->context))
    {
        result = MM_PREVIEW_SESSION_CONTENT_CACHE;
        goto done;
    }
    entry.path = (char *)malloc(path_bytes ? path_bytes : 1);
    if (!entry.path)
    {
        result = MM_PREVIEW_SESSION_MEMORY;
        goto done;
    }
    memcpy(entry.path, path, path_bytes);
    entry.path_bytes = path_bytes;
    entry.id = id;
    memset(&array, 0, sizeof(array));
    array.storage = &p->sources;
    array.width = sizeof(entry);
    array.count = p->source_count;
    array.free_count = -1;
    if (mm_array_add(&array, &entry, 0) != MM_STORAGE_OK)
    {
        result = MM_PREVIEW_SESSION_MEMORY;
        goto done;
    }
    p->source_count = array.count;
    return MM_PREVIEW_SESSION_OK;
done:
    result = report(result, s);
    close_source(&entry);
    return result;
}
typedef struct PreviewLookup
{
    const MMPreviewSession *session;
    const MMMovieSessionGraph *root;
    MMMovieSessionGraph *graph;
    MMI32 id;
    MMU32 type, number;
} PreviewLookup;

static int next_source(void *context, size_t *cursor, void **out)
{
    const PreviewLookup *search = (const PreviewLookup *)context;
    const MMPreviewSession *p = search->session;
    PreviewSource *sources = (PreviewSource *)p->sources.buffers[0].data;
    PreviewSource *source;
    if (search->id == 0)
    {
        if (*cursor != 0 || !p->cache)
            return MM_RESOURCE_LOOKUP_MISSING;
        ++*cursor;
        *out = NULL;
        return MM_RESOURCE_LOOKUP_OK;
    }
    while (*cursor < p->source_count)
    {
        source = &sources[*cursor];
        ++*cursor;
        if (source->id == search->id)
        {
            *out = source;
            return MM_RESOURCE_LOOKUP_OK;
        }
    }
    return MM_RESOURCE_LOOKUP_MISSING;
}

static int probe_source(void *context, void *source, void **out)
{
    const PreviewLookup *search = (const PreviewLookup *)context;
    PreviewSource *mounted = (PreviewSource *)source;
    MMResourceCache *cache = mounted ? mounted->cache : search->session->cache;
    if (!mm_resource_cache_contains(cache, search->type, search->number, 0))
        return MM_RESOURCE_LOOKUP_MISSING;
    *out = cache;
    return MM_RESOURCE_LOOKUP_OK;
}

static int probe_graph(void *context, void *source, void **out)
{
    const PreviewLookup *search = (const PreviewLookup *)context;
    PreviewSource *mounted = (PreviewSource *)source;
    const MMMovieSessionGraph graph = mounted ? mm_native_archive_input_graph(&mounted->input) : *search->root;
    MMChunkAccess access;
    MMU32 position;
    graph.access(graph.context, &access);
    if (mm_chunk_find(&access, search->type, search->number, &position) != MM_CHUNK_OK)
        return MM_RESOURCE_LOOKUP_MISSING;
    *search->graph = graph;
    *out = source;
    return MM_RESOURCE_LOOKUP_OK;
}

static int resolve(PreviewLookup *search, const MMPreviewSession *p, MMI32 id, MMU32 type, MMU32 number,
                   int (*probe)(void *, void *, void **), void **out)
{
    MMResourceLookup lookup;
    search->session = p;
    search->id = id;
    search->type = type;
    search->number = number;
    lookup.context = search;
    lookup.next = next_source;
    lookup.probe = probe;
    return mm_resource_lookup(&lookup, out) == MM_RESOURCE_LOOKUP_OK;
}

MMResourceCache *mm_preview_session_resolve_cache(const MMPreviewSession *p, MMI32 id, MMU32 type, MMU32 number)
{
    PreviewLookup search;
    void *cache;
    return resolve(&search, p, id, type, number, probe_source, &cache) ? (MMResourceCache *)cache : NULL;
}

int mm_preview_session_resolve_graph(const MMPreviewSession *p, MMI32 id, MMU32 type, MMU32 number,
                                     const MMMovieSessionGraph *root, MMMovieSessionGraph *out)
{
    PreviewLookup search;
    void *source;
    if (id == 0 && (!root || !root->access))
        return 0;
    search.root = root;
    search.graph = out;
    return resolve(&search, p, id, type, number, probe_graph, &source);
}
