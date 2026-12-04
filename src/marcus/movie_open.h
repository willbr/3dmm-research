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

typedef struct MarcusMovieState
{
    MMArchiveMovieIds edit_ids;
    MMI32 retail_source;
    int resources_ready, retail_prepared;
    int modified, inspection_matched, orbit_object;
    unsigned long document;
} MarcusMovieState;

struct MMPreviewObjectRows;
struct MarcusSoundSheet;
typedef struct MarcusMovieDocumentView
{
    MarcusMovieState *state;
    MMMovieSourceIds *sources;
    MarcusSceneRows *scenes, *base_scenes;
    MMMovieSceneOrder *base_order;
    struct MMPreviewObjectRows *objects;
    MarcusActorNames *names, *base_names;
    struct MarcusSoundSheet *sound_sheet;
} MarcusMovieDocumentView;

struct MMPreviewSession;
struct MarcusWaveformCacheState;
struct MMPreviewOwnedFrame;
struct MMMovieSnapshotStack;
typedef struct MarcusMoviePublication
{
    void *context;
    void (*retire_workers)(void *);
    void (*swap_host_document)(void *);
    void (*clear_animations)(void *);
    void (*bind_fonts)(void *);
    void (*reset_mix)(void *);
    struct MMPreviewSession *preview;
    struct MarcusWaveformCacheState *waveforms;
    MMMoviePlacementDrafts *placements;
    struct MMPreviewOwnedFrame *frame, *camera_thumbnail;
    struct MMMovieSnapshotStack *undo;
    void (*release_undo)(void *);
} MarcusMoviePublication;

void marcus_movie_state_init(MarcusMovieState *);
int marcus_movie_open_keep_framing(MarcusMovieOpenMode);

/* Publish after Preview has admitted the replacement. Staging receives the
 * displaced owners for cleanup. The synchronous host callbacks cannot fail
 * or reenter. The document revision is advanced after all resets. */
void marcus_movie_open_publish(MarcusMovieOpenMode, const MarcusMovieDocumentView *live,
                               const MarcusMovieDocumentView *staged, const MarcusMoviePublication *);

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
