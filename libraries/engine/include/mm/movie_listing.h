#ifndef MM_ENGINE_MOVIE_LISTING_H
#define MM_ENGINE_MOVIE_LISTING_H

#include "actor_events.h"
#include "actor_path.h"
#include "chunk_owner.h"
#include "movie_data.h"
#include "movie_session.h"
#include "movie_title.h"
#include "scene_data.h"
#include <stdarg.h>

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

typedef struct MMMovieEventListing
{
    void *context;
    void (*group)(void *, MMU32 count);
    void (*event)(void *, const MMMovieSceneEvent *);
} MMMovieEventListing;

/* Visit decoded, validated rows in a group. Each group callback precedes its
 * rows, whose data is borrowed only during the event callback. Returns movie
 * statuses. The scene traversal preserves the first-gap rule, with slot one
 * accepted as the first start group when slot zero has no start group. */
int mm_movie_list_event_chunk(MMChunkOwnerRead *, MMU32 group, int start, const MMMovieEventListing *);
int mm_movie_list_scene_events(MMChunkOwnerRead *, MMU32 scene, int start, const MMMovieEventListing *);

/* Visit actors in consecutive authored scene slots until the first gap. */
int mm_movie_list_scene_actors(MMChunkOwnerRead *, MMU32 scene, void (*actor)(void *, MMU32), void *context);

/* Read the PATH linked at ACTR slot zero, or the given PATH itself when
 * detached. The callback borrows the decoded path for the call only. */
int mm_movie_list_actor_path(MMChunkOwnerRead *, MMU32 number, int detached,
                             void (*path)(void *, const MMActorPath *), void *context);

/* Visit GGAE groups in consecutive authored ACTR slots until the first gap.
 * A detached read visits one GGAE. Decoded rows are borrowed during each
 * group callback. All three actor readers return movie statuses. */
int mm_movie_list_actor_events(MMChunkOwnerRead *, MMU32 actor,
                               void (*events)(void *, const MMActorEventTable *), void *context);
int mm_movie_list_actor_event_chunk(MMChunkOwnerRead *, MMU32 group,
                                    void (*events)(void *, const MMActorEventTable *), void *context);

typedef struct MMMovieListingWriter
{
    void *context;
    /* Write one fragment with standard printf formats and LF line endings.
     * Return zero on failure. The callback borrows the arguments. */
    int (*format)(void *, const char *, va_list);
    void (*diagnostic)(void *, const char *);
    const MMChunkTitleIO *titles;
    MMStringReadProfile text;
    const MMTextHost *native_text;
    int windows_is_native;
} MMMovieListingWriter;

/* Borrow the same writer for the movie summary and the specialized chunky
 * listing. A read or write failure can leave partial output. */
int mm_movie_write_summary(MMChunkOwnerRead *, const MMMovieListingWriter *);
int mm_movie_write_chunks(MMChunkOwnerRead *, const MMMovieListingWriter *);

#ifdef __cplusplus
}
#endif
#endif
