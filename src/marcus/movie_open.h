#ifndef MARCUS_MOVIE_OPEN_H
#define MARCUS_MOVIE_OPEN_H

#include "archive_file.h"
#include "live_document.h"
#include "mm/movie_source_ids.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusMovieSource
{
    MMI32 id;
    size_t name_bytes;
    char *name;
} MarcusMovieSource;

typedef struct MarcusMovieOpen
{
    MMCollectionStorage sources;
    MMU32 source_count;
    MMI32 retail_source;
    int retail_prepared;
} MarcusMovieOpen;

typedef enum MarcusMovieOpenMode
{
    MARCUS_OPEN_MOVIE, MARCUS_RELOAD_MOVIE, MARCUS_RESTORE_BASE
} MarcusMovieOpenMode;

typedef struct MarcusMovieAdmission
{
    void *context;
    int (*mount)(void *, const MarcusMovieSource *);
    int (*mount_boards)(void *);
    int (*apply_edits)(void *);
    int (*select)(void *, MMI32 scene, unsigned flags);
} MarcusMovieAdmission;

/* Seed fresh staged cursors. Reopening an existing document keeps previously
 * issued IDs and the descending source allocation cursor. */
void marcus_movie_open_seed_ids(MarcusMovieOpenMode, const MMArchiveMovieIds *live_ids, MMI32 live_source_cursor,
                                MMArchiveMovieIds *staged_ids, MMMovieSourceIds *staged_sources);

/* Install required mounts on a private preview. Reload uses the live scene
 * selection; open and restore select the first scene if there is a movie.
 * The caller can publish only after this returns success. */
int marcus_movie_open_admit(const MarcusMovieOpen *, MarcusMovieOpenMode, MMI32 live_scene, int has_movie,
                            const MarcusMovieAdmission *);

void marcus_movie_open_init(MarcusMovieOpen *);
void marcus_movie_open_dispose(MarcusMovieOpen *);
const MarcusMovieSource *marcus_movie_open_sources(const MarcusMovieOpen *);

/* Read into fresh staging owners. Merge the authored IDs into the staged
 * edit cursors only after the complete read succeeds. A failure can leave
 * a staged prefix and returns a diagnostic. */
const char *marcus_movie_open_read(MarcusMovieOpen *, MMArchiveReader *, MMMovieSceneOrder *, MarcusSceneRows *,
                                   MMMovieSourceIds *, MMArchiveMovieIds *,
                                   const MMPrivateArchiveProfile *, const struct MMTextHost *, MarcusActorNames *);

#ifdef __cplusplus
}
const char *MarcusReadMovieOpen(MarcusMovieOpen &, MMArchiveReader *, MMMovieSceneOrder &, MarcusSceneRows &, MMMovieSourceIds &,
                                MMArchiveMovieIds &, MarcusActorNames &);
#endif
#endif
