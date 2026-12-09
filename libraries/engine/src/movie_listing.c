#include "mm/movie_listing.h"
#include "mm/rollcall_storage.h"
#include "mm/wide.h"
#include <string.h>

typedef struct MovieListing
{
    MMMovieListingTable kind;
    const MMStringReadProfile *text;
    void (*row)(void *, const MMMovieListingRow *);
    void *context;
} MovieListing;

static int list_rows(const MovieListing *listing, const MMRollCallTable *table)
{
    const unsigned short native_order = 1;
    const int native_big = *(const unsigned char *)&native_order == 0;
    const MMU32 extra_bytes = table->stride - 4;
    MMU32 index;
    if (extra_bytes && (extra_bytes < 4 ||
        (listing->kind == MM_MOVIE_LIST_ROLLCALL && extra_bytes != MM_MOVIE_ACTOR_BYTES)))
        return MM_CHUNK_BAD_FILE;
    for (index = 0; index < table->count; ++index)
    {
        MMMovieListingRow row = {0};
        const unsigned char *extra = mm_rollcall_table_extra_bytes(table, index);
        if (!mm_rollcall_table_name(table, index, &row.name, &row.units))
            return MM_CHUNK_BAD_FILE;
        row.has_extra = extra != NULL;
        if (extra && listing->kind == MM_MOVIE_LIST_ROLLCALL)
            mm_movie_actor_fields(extra, native_big, &row.actor, &row.reserved);
        else if (extra)
        {
            MMU32 id;
            memcpy(&id, extra, sizeof(id));
            row.source_id = mm_signed_word(id);
        }
        listing->row(listing->context, &row);
    }
    return MM_CHUNK_OK;
}

static int read_table(void *context, const MMReadStream *stream)
{
    const MovieListing *listing = context;
    const MMStringReadProfile *text = listing->text;
    MMRollCallTable table;
    int result = MM_CHUNK_BAD_FILE;
    if (mm_rollcall_table_init(&table, 0, text->unit, text->system, 0, NULL) != MM_STORAGE_OK)
        return result;
    if (mm_rollcall_table_read(&table, stream, text->convert, text->context, NULL) == MM_STORAGE_OK)
        result = list_rows(listing, &table);
    mm_rollcall_table_dispose(&table);
    return result;
}

int mm_movie_list_table(MMChunkOwnerRead *reader, MMU32 movie, MMMovieListingTable kind,
                        const MMStringReadProfile *text, void (*row)(void *, const MMMovieListingRow *), void *context)
{
    enum { GST = 0x47535420 };
    MovieListing listing;
    MMChunkAccess chunks;
    MMU32 number;
    int status, result;
    if (!reader || !text || !row || (kind != MM_MOVIE_LIST_SOURCES && kind != MM_MOVIE_LIST_ROLLCALL))
        return MM_CHUNK_BAD_FILE;
    chunks = mm_chunk_owner_access(reader->storage);
    status = mm_chunk_link_number(&chunks, MM_MOVIE_CHUNK, movie, kind == MM_MOVIE_LIST_SOURCES ? 1 : 0, GST, &number);
    if (status != MM_CHUNK_OK)
        return status;
    listing.kind = kind;
    listing.text = text;
    listing.row = row;
    listing.context = context;
    status = mm_chunk_read_payload(&reader->payloads, reader, GST, number, read_table, &listing, &result);
    return status == MM_CHUNK_OK ? result : status;
}

static int read_scene_header(void *context, const MMReadStream *stream)
{
    return mm_scene_read_header_fields(stream, context) ? MM_MOVIE_OK : MM_MOVIE_BAD_FILE;
}

int mm_movie_list_scene_header(MMChunkOwnerRead *reader, MMU32 scene, MMSceneHeader *out)
{
    int result;
    if (!reader || !out ||
        mm_chunk_read_payload(&reader->payloads, reader, MM_SCENE_CHUNK, scene, read_scene_header, out, &result) !=
            MM_CHUNK_OK)
        return MM_MOVIE_BAD_FILE;
    return result;
}

int mm_movie_list_scenes(MMChunkOwnerRead *reader, MMU32 movie,
                         void (*scene)(void *, MMU32 number, const MMSceneHeader *), void *context)
{
    MMChunkAccess access;
    MMSceneHeader header;
    MMU32 slot, number;
    int status;
    if (!reader || !scene)
        return MM_MOVIE_BAD_FILE;
    access = mm_chunk_owner_access(reader->storage);
    for (slot = 0; ; ++slot)
    {
        status = mm_movie_view_scene_number(&access, movie, slot, &number);
        if (status == MM_MOVIE_SCENE_NOT_FOUND)
            return MM_MOVIE_OK;
        if (status == MM_MOVIE_OK)
            status = mm_movie_list_scene_header(reader, number, &header);
        if (status != MM_MOVIE_OK)
            return status;
        scene(context, number, &header);
    }
}

static int list_event_chunk(MMMovieSceneSource *source, MMU32 number, int start, const MMMovieEventListing *listing)
{
    const MMMovieSceneReader reader = mm_movie_scene_reader(source);
    MMMovieSceneGroup group;
    MMU32 index;
    int status = mm_movie_scene_event_chunk(&source->graph, number, start, &group);
    if (status != MM_MOVIE_OK)
        return status;
    if (listing->group)
        listing->group(listing->context, group.count);
    for (index = 0; index < group.count; ++index)
    {
        MMMovieSceneEvent event;
        reader.event(reader.context, &group, index, &event);
        listing->event(listing->context, &event);
    }
    reader.close(reader.context, &group);
    return MM_MOVIE_OK;
}

int mm_movie_list_event_chunk(MMChunkOwnerRead *reader, MMU32 group, int start, const MMMovieEventListing *listing)
{
    MMMovieSceneSource source = {0};
    if (!reader || !listing || !listing->event)
        return MM_MOVIE_BAD_FILE;
    source.graph = mm_movie_owner_graph(reader);
    return list_event_chunk(&source, group, start, listing);
}

int mm_movie_list_scene_events(MMChunkOwnerRead *reader, MMU32 scene, int start, const MMMovieEventListing *listing)
{
    MMMovieSceneSource source = {0};
    MMChunkAccess access;
    MMChunkChild child;
    MMU32 slot, position;
    MMU32 type = start ? MM_SCENE_START_GROUP : MM_SCENE_FRAME_GROUP;
    int status;
    if (!reader || !listing || !listing->event)
        return MM_MOVIE_BAD_FILE;
    source.graph = mm_movie_owner_graph(reader);
    source.graph.access(source.graph.context, &access);
    status = mm_chunk_find(&access, MM_SCENE_CHUNK, scene, &position);
    if (status != MM_CHUNK_OK)
        return status == MM_CHUNK_NOT_FOUND ? MM_MOVIE_SCENE_NOT_FOUND : MM_MOVIE_BAD_FILE;
    for (slot = 0; ; ++slot)
    {
        status = mm_chunk_child_exact(&access, position, slot, type, &child);
        if (status == MM_CHUNK_NOT_FOUND && start && slot == 0)
            continue;
        if (status == MM_CHUNK_NOT_FOUND)
            return MM_MOVIE_OK;
        if (status != MM_CHUNK_OK)
            return MM_MOVIE_BAD_FILE;
        status = list_event_chunk(&source, child.number, start, listing);
        if (status != MM_MOVIE_OK)
            return status;
    }
}

int mm_movie_list_scene_actors(MMChunkOwnerRead *reader, MMU32 scene, void (*actor)(void *, MMU32), void *context)
{
    MMChunkAccess access;
    MMChunkChild child;
    MMU32 slot, position;
    int status;
    if (!reader || !actor)
        return MM_MOVIE_BAD_FILE;
    access = mm_chunk_owner_access(reader->storage);
    status = mm_chunk_find(&access, MM_SCENE_CHUNK, scene, &position);
    if (status != MM_CHUNK_OK)
        return status == MM_CHUNK_NOT_FOUND ? MM_MOVIE_SCENE_NOT_FOUND : MM_MOVIE_BAD_FILE;
    for (slot = 0; ; ++slot)
    {
        status = mm_chunk_child_exact(&access, position, slot, MM_ACTOR_CHUNK, &child);
        if (status == MM_CHUNK_NOT_FOUND)
            return MM_MOVIE_OK;
        if (status != MM_CHUNK_OK)
            return MM_MOVIE_BAD_FILE;
        actor(context, child.number);
    }
}

int mm_movie_list_actor_path(MMChunkOwnerRead *reader, MMU32 number, int detached,
                             void (*path)(void *, const MMActorPath *), void *context)
{
    const MMActorPathFactory factory = {0};
    const MMActorRouteReader route = mm_actor_path_reader(&factory);
    MMMovieSessionGraph graph;
    void *rows;
    int status;
    if (!reader || !path)
        return MM_MOVIE_BAD_FILE;
    graph = mm_movie_owner_graph(reader);
    status = detached ? mm_movie_actor_route_chunk(&graph, number, &route, &rows)
                      : mm_movie_actor_route(&graph, number, &route, &rows);
    if (status == MM_MOVIE_OK)
    {
        path(context, rows);
        route.release(rows);
    }
    return status;
}

static int list_actor_event_chunk(const MMMovieSessionGraph *graph, MMU32 number,
                                  void (*events)(void *, const MMActorEventTable *), void *context)
{
    const MMActorEventServices services = mm_actor_events_services(NULL);
    void *group;
    int status = mm_movie_actor_event_chunk(graph, number, &services, &group);
    if (status == MM_MOVIE_OK)
    {
        events(context, group);
        services.release(group);
    }
    return status;
}

int mm_movie_list_actor_event_chunk(MMChunkOwnerRead *reader, MMU32 group,
                                    void (*events)(void *, const MMActorEventTable *), void *context)
{
    MMMovieSessionGraph graph;
    if (!reader || !events)
        return MM_MOVIE_BAD_FILE;
    graph = mm_movie_owner_graph(reader);
    return list_actor_event_chunk(&graph, group, events, context);
}

int mm_movie_list_actor_events(MMChunkOwnerRead *reader, MMU32 actor,
                               void (*events)(void *, const MMActorEventTable *), void *context)
{
    MMMovieSessionGraph graph;
    MMChunkAccess access;
    MMChunkChild child;
    MMU32 slot, position;
    int status;
    if (!reader || !events)
        return MM_MOVIE_BAD_FILE;
    graph = mm_movie_owner_graph(reader);
    graph.access(graph.context, &access);
    status = mm_chunk_find(&access, MM_ACTOR_CHUNK, actor, &position);
    if (status != MM_CHUNK_OK)
        return status == MM_CHUNK_NOT_FOUND ? MM_MOVIE_ACTOR_NOT_FOUND : MM_MOVIE_BAD_FILE;
    for (slot = 0; ; ++slot)
    {
        status = mm_chunk_child_exact(&access, position, slot, MM_ACTOR_EVENTS_CHUNK, &child);
        if (status == MM_CHUNK_NOT_FOUND)
            return MM_MOVIE_OK;
        if (status != MM_CHUNK_OK)
            return MM_MOVIE_BAD_FILE;
        status = list_actor_event_chunk(&graph, child.number, events, context);
        if (status != MM_MOVIE_OK)
            return status;
    }
}
