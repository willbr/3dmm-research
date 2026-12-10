/* Movie ownership and persistence converted from engine movie_data.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/movie_owner.h"
#include "mm/movie_rollcall.h"
#include "mm/movie_root.h"
#include "mm/movie_session.h"
#include "mm/movie_working_archive.h"
#include "mm/private_archive_cache.h"
#include <string.h>

enum { MOVIE_DOCUMENT_RESOURCES, MOVIE_SESSION_RESOURCES, MOVIE_HOST_RESOURCES };

void mm_movie_working_archive_close(MMMovieWorkingArchive *archive)
{
    const MMMovieWorkingArchive previous = *archive;
    memset(archive, 0, sizeof(*archive));
    if (previous.release)
        previous.release(previous.owner);
}

void mm_movie_working_archive_take(MMMovieWorkingArchive *destination, MMMovieWorkingArchive *source)
{
    MMMovieWorkingArchive previous;
    if (destination == source)
        return;
    previous = *destination;
    *destination = *source;
    memset(source, 0, sizeof(*source));
    mm_movie_working_archive_close(&previous);
}

void mm_movie_state_init(MMMovieState *m, unsigned title_unit)
{
    memset(m, 0, sizeof(*m));
    m->movieNumber = 0xffffffffUL;
    mm_movie_title_init(&m->title, title_unit == 2 ? 2 : 1);
}
static void close_rows(MMRollCallTable *table, const MMTagServices *tags)
{
    MMU32 i;
    MMRollCallActor actor;
    for (i = 0; i < table->count; ++i)
        if (mm_rollcall_table_extra(table, i, &actor))
        {
            MMTag tag = mm_movie_rollcall_tag(&actor);
            mm_tag_close(&tag, tags);
        }
}
int mm_movie_init_actors(MMMovieState *m, const MMMovieOwnerServices *s)
{
    const MMStorageAllocator *allocator = &s->actor_allocator;
    if (!allocator->resize && !allocator->release)
        allocator = NULL;
    return m->actors.stride || mm_rollcall_table_init(&m->actors, sizeof(MMRollCallActor), m->title.unit,
               s->actor_encoding, s->actor_trash, allocator) == MM_STORAGE_OK;
}
void mm_movie_clear_actors(MMMovieState *m, const MMMovieOwnerServices *s)
{
    if (!m->actors.stride)
        return;
    close_rows(&m->actors, s->rollcall.reader.tags);
    mm_rollcall_table_dispose(&m->actors);
    memset(&m->actors, 0, sizeof(m->actors));
}
void mm_movie_release_resources(MMMovieState *m, const MMMovieOwnerServices *s)
{
    void *resources = m->resources;
    const int session_owns_resources = m->resource_owner == MOVIE_SESSION_RESOURCES;
    m->resources = NULL;
    m->resource_owner = MOVIE_DOCUMENT_RESOURCES;
    mm_movie_session_unbind(&m->session);
    if (resources && !session_owns_resources)
    {
        if (s->release_resources)
            s->release_resources(resources);
        else
            mm_resource_cache_release(resources);
    }
}
void mm_movie_state_dispose(MMMovieState *m, const MMMovieOwnerServices *s)
{
    mm_movie_clear_actors(m, s);
    mm_movie_release_resources(m, s);
}
static void replace(MMMovieState *m, const MMMovieState *fresh, const MMMovieOwnerServices *s)
{
    mm_movie_state_dispose(m, s);
    *m = *fresh;
}
void mm_movie_bound_graph(void *resources, MMMovieSessionGraph *out, const MMMovieSessionBinding *binding)
{
    if (binding->graph)
        binding->graph(resources, out);
    else
        *out = mm_movie_cache_graph(resources);
}

static int bind_session(MMMovieState *m, MMU32 *number, const MMMovieSessionBinding *s,
                        const MMMovieSessionAdmission *admission)
{
    MMMovieSessionGraph graph;
    MMMovieSessionAdmission request = {0};
    int status;
    if (admission)
        request = *admission;
    mm_movie_bound_graph(m->resources, &graph, s);
    if (m->resource_owner == MOVIE_SESSION_RESOURCES || (!s->graph && m->resource_owner != MOVIE_HOST_RESOURCES))
        request.backing = mm_archive_backing_cache(m->resources);
    status = mm_movie_session_bind_graph(&m->session, &graph, NULL, number, &request);
    if (status == MM_MOVIE_OK && request.backing.owner && m->resource_owner == MOVIE_DOCUMENT_RESOURCES)
    {
        m->resource_owner = MOVIE_SESSION_RESOURCES;
        mm_resource_cache_release(m->resources);
    }
    if (status != MM_MOVIE_OK && status != MM_MOVIE_SESSION_REJECTED && s->open_failed)
        s->open_failed(m->resources, status);
    return status == MM_MOVIE_OK;
}

typedef struct MovieLoad
{
    MMMovieState *movie;
    const MMMovieOwnerServices *services;
} MovieLoad;

static int load_session_rollcall(MMMovieState *, const MMMovieSession *, const MMMovieOwnerServices *);

static int prepare_movie(void *context, const MMMovieSession *session)
{
    const MovieLoad *load = context;
    return mm_movie_init_actors(load->movie, load->services) &&
           load_session_rollcall(load->movie, session, load->services);
}

static MMArchiveWriter movie_archive(void *resources, const MMMovieOwnerServices *s)
{
    return s->archive ? s->archive(resources) : mm_resource_cache_writer(resources);
}

int mm_movie_init_empty(MMMovieState *m, const MMMovieOwnerServices *s)
{
    MMMovieState fresh;
    MMArchiveWriter archive;
    mm_movie_state_init(&fresh, m->title.unit);
    if (s->release_resources)
        fresh.resource_owner = MOVIE_HOST_RESOURCES;
    fresh.resources = s->create_resources(s->context);
    if (!fresh.resources || !mm_movie_init_actors(&fresh, s))
        goto fail;
    archive = movie_archive(fresh.resources, s);
    if (!mm_movie_create_root(&archive, &fresh.movieNumber))
        goto fail;
    replace(m, &fresh, s);
    return 1;
fail:
    mm_movie_state_dispose(&fresh, s);
    return 0;
}
int mm_movie_load(MMMovieState *m, void *path, MMU32 number, const MMMovieOwnerServices *s)
{
    MMMovieState loaded;
    MovieLoad load;
    MMMovieSessionAdmission admission = {NULL, prepare_movie, 0, {0}};
    MMU32 scene_number;
    mm_movie_state_init(&loaded, m->title.unit);
    if (s->release_resources)
        loaded.resource_owner = MOVIE_HOST_RESOURCES;
    loaded.resources = s->working_cache ? mm_private_archive_open_named_cache(s->working_cache, path, 0, 0)
                                        : s->open_resources(s->context, path);
    if (!loaded.resources)
        return 0;
    loaded.movieNumber = number;
    load.movie = &loaded;
    load.services = s;
    admission.context = &load;
    if (!bind_session(&loaded, &loaded.movieNumber, &s->session, &admission))
    {
        mm_movie_state_dispose(&loaded, s);
        return 0;
    }
    mm_chunk_title_read(&loaded.title, loaded.resources, MM_MOVIE_CHUNK, loaded.movieNumber, &s->titles);
    while (mm_movie_session_scene_number(loaded.session, (MMU32)loaded.sceneCount, &scene_number) == MM_MOVIE_OK)
        ++loaded.sceneCount;
    replace(m, &loaded, s);
    return 1;
}
int mm_movie_state_scene_number(MMMovieState *m, MMU32 slot, MMU32 *number, const MMMovieSessionBinding *binding)
{
    MMU32 requested = m->movieNumber;
    if (!m->resources || !bind_session(m, &requested, binding, NULL))
        return 0;
    m->movieNumber = requested;
    return mm_movie_session_scene_number(m->session, slot, number) == MM_MOVIE_OK;
}
int mm_movie_save(MMMovieState *m, const MMMovieOwnerServices *s)
{
    MMArchiveWriter archive;
    MMChunkAccess chunks;
    MMChunkChild previous = {MM_ROLLCALL_CHUNK, 0, MM_ROLLCALL_SLOT};
    MMU32 written;
    int had;
    if (!m->resources || !m->actors.stride)
        return 0;
    archive = movie_archive(m->resources, s);
    chunks = mm_chunk_edit_access(&archive.edit);
    had = mm_chunk_link_number(&chunks, MM_MOVIE_CHUNK, m->movieNumber, previous.slot, previous.type,
                               &previous.number) == MM_CHUNK_OK;
    if (!mm_movie_write_rollcall(&archive, m->movieNumber, &m->actors, &written))
        return 0;
    if (had && mm_chunk_unlink(&archive.edit, MM_MOVIE_CHUNK, m->movieNumber, &previous) != MM_CHUNK_OK &&
        s->unlink_failed)
        s->unlink_failed(s->context);
    if (!mm_chunk_title_write(&m->title, m->resources, MM_MOVIE_CHUNK, m->movieNumber, &s->titles) ||
        !s->save(s->context, m->resources))
        return 0;
    s->make_persistent(m->resources);
    return 1;
}
int mm_movie_read_rollcall(const MMReadStream *stream, void *resources, MMRollCallTable *actors, MMI32 *limit,
                                 const MMRollCallReader *s)
{
    MMRollCallTable wire;
    int big;
    MMU32 i, count;
    MMI32 next = limit ? *limit : 0;
    const void *name;
    MMRollCallActor actor;
    MMTag tag;
    if (!actors || actors->count || actors->bytes || actors->stride != sizeof(actor) + 4 ||
        mm_rollcall_table_init(&wire, 0, actors->unit, actors->encoding, actors->trash_unused,
                               &actors->storage.allocator) != MM_STORAGE_OK)
        return 0;
    if (mm_rollcall_table_read(&wire, stream, s->convert, s->context, &big) != MM_STORAGE_OK ||
        wire.stride != MM_MOVIE_ACTOR_BYTES + 4)
        goto fail;
    for (i = 0; i < wire.count; ++i)
    {
        if (!mm_rollcall_table_name(&wire, i, &name, &count) ||
            mm_movie_decode_actor_row(mm_rollcall_table_extra_bytes(&wire, i), MM_MOVIE_ACTOR_BYTES,
                                      big, &actor.data, &next) != MM_MOVIE_OK)
            goto fail;
        actor.cache = NULL;
        tag = mm_movie_rollcall_tag(&actor);
        if (!mm_tag_open(&tag, resources, NULL, s->tags))
            goto fail;
        actor.cache = tag.cache;
        if (!mm_rollcall_table_add(actors, name, count, &actor))
        {
            mm_tag_close(&tag, s->tags);
            goto fail;
        }
    }
    mm_rollcall_table_dispose(&wire);
    if (limit)
        *limit = next;
    return 1;
fail:
    mm_rollcall_table_dispose(&wire);
    close_rows(actors, s->tags);
    mm_rollcall_table_dispose(actors);
    return 0;
}
typedef struct RollCallLoad
{
    MMResourceCache *cache;
    void *resources;
    MMRollCallTable *actors;
    MMI32 *limit;
    const MMRollCallReader *reader;
} RollCallLoad;

static int read_rollcall_payload(void *context, const MMReadStream *stream)
{
    const RollCallLoad *load = context;
    return mm_movie_read_rollcall(stream, load->resources, load->actors, load->limit, load->reader) ?
               MM_MOVIE_OK : MM_MOVIE_BAD_FILE;
}

static int read_cache_rollcall(void *context, MMU32 position, const MMChunkEntry *entry, MMMovieReceiveBytes receive)
{
    const RollCallLoad *load = context;
    int status, read;
    (void)position;
    status = mm_resource_cache_visit_payload(load->cache, entry->type, entry->number, NULL, NULL,
                                             receive, context, &read);
    if (status == MM_CHUNK_NOT_FOUND)
        return MM_MOVIE_ROLLCALL_NOT_FOUND;
    return status == MM_CHUNK_OK && read == MM_MOVIE_OK ? MM_MOVIE_OK : MM_MOVIE_IO;
}

static void rollcall_cache_access(void *context, MMChunkAccess *access)
{
    *access = mm_resource_cache_chunks(context);
}

static int rollcall_chunk_status(int status)
{
    if (status == MM_MOVIE_OK)
        return MM_CHUNK_OK;
    return status == MM_MOVIE_IO || status == MM_MOVIE_MEMORY ? MM_CHUNK_BAD_FILE : MM_CHUNK_NOT_FOUND;
}

int mm_movie_load_rollcall(MMResourceCache *cache, MMU32 movie, void *resources, MMRollCallTable *actors,
                           MMI32 *limit, const MMRollCallReader *reader)
{
    MMMovieSessionGraph graph = mm_movie_cache_graph(cache);
    MMMovieRollCallRead read = NULL;
    RollCallLoad load;
    MMU32 cursor = 0;
    if (!graph.access)
    {
        graph.context = cache;
        graph.access = rollcall_cache_access;
        read = read_cache_rollcall;
    }
    load.cache = cache;
    load.resources = resources;
    load.actors = actors;
    load.limit = limit;
    load.reader = reader;
    return rollcall_chunk_status(mm_movie_graph_visit_rollcall(&graph, movie, &cursor, &load, read,
                                                                read_rollcall_payload));
}

static int rollcall_result(int status, const MMRollCallBinding *binding)
{
    if (status == MM_CHUNK_NOT_FOUND && binding->missing)
        binding->missing(binding->reader.context);
    return status == MM_CHUNK_OK;
}

static int load_session_rollcall(MMMovieState *movie, const MMMovieSession *session, const MMMovieOwnerServices *services)
{
    const MMRollCallBinding *binding = &services->rollcall;
    MMMovieRollCallRead read = services->session.graph || binding->cache ? read_cache_rollcall : NULL;
    RollCallLoad load;
    MMU32 cursor = 0;
    int status;
    load.resources = movie->resources;
    load.cache = binding->cache ? binding->cache(load.resources) : load.resources;
    load.actors = &movie->actors;
    load.limit = &movie->actorIdLimit;
    load.reader = &binding->reader;
    status = mm_movie_session_visit_rollcall(session, &cursor, &load, read, read_rollcall_payload);
    return rollcall_result(rollcall_chunk_status(status), binding);
}

int mm_movie_load_bound_rollcall(void *resources, MMU32 movie, MMRollCallTable *actors, MMI32 *limit,
                                const MMRollCallBinding *binding)
{
    MMResourceCache *cache = binding->cache ? binding->cache(resources) : resources;
    const int status = mm_movie_load_rollcall(cache, movie, resources, actors, limit, &binding->reader);
    return rollcall_result(status, binding);
}

int mm_movie_write_rollcall(const MMArchiveWriter *archive, MMU32 movie, MMRollCallTable *actors, MMU32 *written)
{
    MMChunkChild child = {MM_ROLLCALL_CHUNK, 0, MM_ROLLCALL_SLOT};
    MMRollCallTable wire;
    MMOwnedBlock block;
    MMBlockIO io;
    MMStorageWriter writer;
    const void *name;
    MMU32 i, count, size;
    MMRollCallActor actor;
    unsigned char bytes[MM_MOVIE_ACTOR_BYTES];
    int added = 0, ok = 0;
    if (!archive || !archive->payloads || !written || !actors || actors->stride != sizeof(actor) + 4 ||
        mm_owned_block_init(&block, archive->payloads->handles, archive->payloads->files) != MM_DATA_OK)
        return 0;
    if (mm_rollcall_table_init(&wire, sizeof(bytes), actors->unit, actors->encoding, actors->trash_unused,
                               &actors->storage.allocator) != MM_STORAGE_OK)
        return 0;
    for (i = 0; i < actors->count; ++i)
    {
        if (!mm_rollcall_table_name(actors, i, &name, &count) || !mm_rollcall_table_extra(actors, i, &actor))
            goto done;
        mm_movie_write_actor(&actor.data, bytes, archive->big_endian);
        if (!mm_rollcall_table_add(&wire, name, count, bytes))
            goto done;
    }
    size = mm_rollcall_table_wire_size(&wire);
    if (!size)
        goto done;
    if (mm_archive_add_block(archive, child.type, size, written, &block) != MM_CHUNK_OK)
        goto done;
    added = 1;
    child.number = *written;
    ok = mm_owned_block_io(&block, &io) == MM_DATA_OK && mm_block_io_writer(&io, &writer) == MM_DATA_OK &&
         mm_rollcall_table_write(&wire, &writer, archive->big_endian) == MM_STORAGE_OK &&
         mm_chunk_adopt(&archive->edit, MM_MOVIE_CHUNK, movie, &child, 1) == MM_CHUNK_OK;
done:
    mm_owned_block_clear(&block);
    mm_rollcall_table_dispose(&wire);
    if (added && !ok)
        mm_chunk_delete(&archive->edit, child.type, child.number);
    return ok;
}
