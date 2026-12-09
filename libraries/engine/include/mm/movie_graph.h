#ifndef MM_ENGINE_MOVIE_GRAPH_H
#define MM_ENGINE_MOVIE_GRAPH_H

#include "chunk_storage.h"

#ifdef __cplusplus
extern "C" {
#endif

/* On success the provider calls the receiver once, synchronously, with a
 * decoded chunk or serialized chunk name and returns its status. The stream
 * only has to live through the call. */
typedef MMReadReceiver MMMovieReceiveBytes;
typedef int (*MMMovieGraphBytes)(void *, const MMChunkEntry *, MMMovieReceiveBytes, void *);

typedef struct MMMovieSessionGraph
{
    void *context;
    void (*access)(void *, MMChunkAccess *);
    int (*read)(void *, void *request, MMU32 position, const MMChunkEntry *, void *bytes, MMU32 size);
    MMMovieGraphBytes payload, name;
    /* Optional undecoded extent. Its receiver may read other chunks through
     * this graph while the extent is borrowed. */
    MMMovieGraphBytes stored;
} MMMovieSessionGraph;

struct MMChunkOwnerRead;
struct MMResourceCache;

/* Borrow the owner reader for the graph's lifetime. Each operation resolves
 * the current table or extent through the storage binding. */
MMMovieSessionGraph mm_movie_owner_graph(struct MMChunkOwnerRead *);
/* Borrow the live resource cache and its handle decoder, or the stored reader
 * with its admission limits. Unsupported caches return an empty graph. */
MMMovieSessionGraph mm_movie_cache_graph(const struct MMResourceCache *);
/* Visit a decoded chunk by key. Returns MM_CHUNK status and publishes the
 * receiver's result only after the graph read succeeds. */
int mm_movie_graph_chunk_payload(const MMMovieSessionGraph *, MMU32 type, MMU32 number,
                                 MMReadReceiver, void *, int *result);

#ifdef __cplusplus
}
#endif
#endif
