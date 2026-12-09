#ifndef MM_ENGINE_MOVIE_LISTING_H
#define MM_ENGINE_MOVIE_LISTING_H

#include "chunk_owner.h"
#include "movie_data.h"
#include "scene_data.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMMovieListingTable
{
    MM_MOVIE_LIST_SOURCES,
    MM_MOVIE_LIST_ROLLCALL
} MMMovieListingTable;

typedef struct MMMovieListingRow
{
    const void *name;
    MMU32 units;
    int has_extra;
    MMI32 source_id;
    MMMovieActor actor;
    MMU32 reserved;
} MMMovieListingRow;

/* Visit the authored dense GST in row order with native text. For legacy
 * listing compatibility, extras are interpreted in native order, independently
 * of the GST header. Row data is borrowed only for the callback. Returns a
 * chunk status. An absent link or payload returns MM_CHUNK_NOT_FOUND. */
int mm_movie_list_table(MMChunkOwnerRead *, MMU32 movie, MMMovieListingTable, const MMStringReadProfile *,
                        void (*row)(void *, const MMMovieListingRow *), void *context);

/* Read one validated SCEN header from a live archive, including packed data.
 * The result and the traversal result below use movie status codes. */
int mm_movie_list_scene_header(MMChunkOwnerRead *, MMU32 scene, MMSceneHeader *);

/* Visit the first SCEN at each successive authored slot, starting at zero.
 * An empty slot ends this listing. The receiver can read the archive during
 * the call and must preserve the graph being traversed. */
int mm_movie_list_scenes(MMChunkOwnerRead *, MMU32 movie,
                         void (*scene)(void *, MMU32 number, const MMSceneHeader *), void *context);

#ifdef __cplusplus
}
#endif
#endif
