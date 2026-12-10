#ifndef MARCUS_MOVIE_OPEN_H
#define MARCUS_MOVIE_OPEN_H

#include "archive_file.h"
#include "live_document.h"
#include "view_camera.h"
#include "mm/movie_content_resolver.h"
#include "mm/movie_source_ids.h"
#include "mm/vmm_work.h"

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

typedef struct MarcusMovieOpenInput
{
    MarcusFileLease *selected, *archive;
    struct MMVmmDependencyList *dependencies;
    int bundled;
} MarcusMovieOpenInput;

typedef struct MarcusMovieInputServices
{
    void *context;
    const char *(*temporary_directory)(void *);
    MMVmmResult (*mount_packages)(void *, const MMVmmDependencyList *, MMVmmWork *);
} MarcusMovieInputServices;

/* Resolve a plain input or a retained VMM and mount its authored packages
 * in staging. An edited movie can borrow the original VMM's dependencies.
 * Zero-initialize the output before first use. Replace its owned leases only
 * on success. A null selected lease opens resources. */
MMVmmResult marcus_movie_open_input(MarcusMovieOpenInput *, const MarcusFileLease *, const MarcusMovieInputServices *);
void marcus_movie_open_input_close(MarcusMovieOpenInput *);

struct MarcusBoardWire;
typedef struct MarcusMoviePreparation
{
    void *context;
    int (*prepare_source)(void *, const MarcusMovieSource *);
    int (*rebuild_board)(void *, MMU32 scene, MMI32 source, const struct MarcusBoardWire *);
    int (*attach_boards)(void *);
} MarcusMoviePreparation;

struct MMPreviewSession;
struct MMPreviewSessionServices;
struct MarcusWaveformCacheState;

typedef struct MarcusPreviewArchiveMount
{
    struct MMPreviewSession **session;
    const struct MMPreviewSessionServices *services;
    int status;
} MarcusPreviewArchiveMount;

/* Install one UTF-8 archive in the current session and report whether it was new. */
int marcus_movie_mount_archive(void *, MMI32 source, const char *path, int *added);

typedef struct MarcusMovieSources
{
    void *context;
    const MMVfs *(*content)(void *);
    int (*prepare_source)(void *, const char *);
    int (*same_file)(const void *, const void *);
    void (*retire_timing)(void *);
    struct MarcusWaveformCacheState *waveforms;
    MMMovieArchiveMount *archive;
    void *archive_context;
} MarcusMovieSources;

MMMovieMountResult marcus_movie_mount_generated(MarcusMovieSources *, MMMovieSourceIds *, MMI32 source, void *lease);

typedef struct MarcusMovieAdmission
{
    void *context;
    const MarcusMovieSources *sources;
    int (*mount_boards)(void *);
    int (*apply_edits)(void *);
    int (*select)(void *, MMI32 scene, unsigned flags);
} MarcusMovieAdmission;

typedef struct MarcusMovieState
{
    MMArchiveMovieIds edit_ids;
    MMI32 retail_source;
    int resources_ready, retail_prepared;
    int modified, orbit_object;
    MarcusInspectionLens inspection_lens;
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
    struct MMPreviewOwnedFrame *frame, *camera_thumbnail, *scene_thumbnail, *storyboard_frame, *actor_preview;
    struct MMMovieSnapshotStack *undo;
} MarcusMoviePublication;

void marcus_movie_state_init(MarcusMovieState *);
int marcus_movie_read_info(const struct MMPreviewSession *, const MarcusSceneRows *,
                            const struct MMPreviewObjectRows *, const struct MarcusSoundSheet *, MarcusInfo *);

typedef struct MarcusRetailServices
{
    MarcusMovieSources *sources;
    int (*open_resources)(void *);
} MarcusRetailServices;

int marcus_movie_ensure_resources(MarcusMovieState *, int (*open_resources)(void *), void *context);
/* Preserve readiness after a successful mount. A missing source or a
 * failed archive leaves the retail source eligible for a retry. */
MMMovieMountResult marcus_movie_ensure_retail(MarcusMovieState *, const MarcusRetailServices *);

/* Publish after Preview has admitted the replacement. Staging receives the
 * displaced owners for cleanup. The synchronous host callbacks cannot fail
 * or reenter. The document revision is advanced after all resets. */
void marcus_movie_open_publish(MarcusMovieOpenMode, const MarcusMovieDocumentView *live,
                               const MarcusMovieDocumentView *staged, const MarcusMoviePublication *);

/* Initialize staging even without a movie reader. Reload retains journals.
 * Reload and restore keep issued IDs. Return whether to keep edit framing. */
int marcus_movie_open_begin(MarcusMovieOpenMode, const MMArchiveMovieIds *live_ids, MMI32 live_source_cursor,
                            const MarcusMovieDocumentView *staged, void *context, void (*retain_journals)(void *));

/* Read the directory and resolve content in staging with the native profile.
 * Open and restore regenerate boards from editable planes and attach them only after the
 * full scan succeeds. Callbacks borrow their arguments for the call.
 * Return NULL on success or a diagnostic; discard staging on failure. */
const char *marcus_movie_open_prepare(MarcusMovieOpen *, MMArchiveReader *, MarcusMovieOpenMode,
                                     const MarcusMovieDocumentView *, const MarcusMoviePreparation *);

enum { MARCUS_MOVIE_ADMIT_MEMORY = -1, MARCUS_MOVIE_ADMIT_FAILED, MARCUS_MOVIE_ADMIT_OK };
/* Mount the authored sources from the VFS on the private preview. Reload
 * uses the live scene selection. Open and restore select the first scene
 * if there is a movie. Publish only on MARCUS_MOVIE_ADMIT_OK. */
int marcus_movie_open_admit(const MarcusMovieOpen *, MarcusMovieState *, MarcusMovieOpenMode, MMI32 live_scene, int has_movie,
                            const MarcusMovieAdmission *);

void marcus_movie_open_init(MarcusMovieOpen *);
void marcus_movie_open_dispose(MarcusMovieOpen *);

#ifdef __cplusplus
}
#endif
#endif
