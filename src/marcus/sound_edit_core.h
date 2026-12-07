#ifndef MARCUS_SOUND_EDIT_CORE_H
#define MARCUS_SOUND_EDIT_CORE_H

#include "actor_track_edit.h"
#include "live_document.h"
#include "sound_sheet.h"
#include "mm/movie_sound_archive.h"
#include "mm/private_archive.h"
#include "mm/sound_resource.h"

#ifdef __cplusplus
extern "C" {
#endif

enum
{
    MARCUS_SOUND_EDIT_FAILED, MARCUS_SOUND_EDIT_READY, MARCUS_SOUND_EDIT_UNCHANGED,
    MARCUS_SOUND_EDIT_APPLIED, MARCUS_SOUND_EDIT_MEMORY
};

typedef struct MarcusSoundEditPlan
{
    MMU32 scene;
    MMMovieSoundArchiveCue cue;
    MMMovieSoundArchiveEdit values; /* Pointers are bound by the writer. */
    MMMovieTimingCue selected_actor_sound;
    size_t occurrence;
    int existing;
} MarcusSoundEditPlan;

typedef struct MarcusSoundEditLive
{
    const MarcusScene *scenes;
    size_t count;
    int selected;
    const MarcusSoundSheet *sheet;
    const MMMovieSoundSchedule *schedule;
    const MMMovieSceneArchiveJournal *archives;
    struct MMMovieSourceIds *sources;
    MMI32 retail_source;
} MarcusSoundEditLive;

typedef struct MarcusSoundChange
{
    const MarcusSoundOptions *options;
    const char *path;
    const MarcusSoundAsset *asset;
    int row, remove;
} MarcusSoundChange;

struct MMPreviewActorSoundDraft;
typedef struct MarcusSoundEditHost
{
    void *context;
    int (*write_actor)(void *, MMU32 scene, const MMMovieSoundArchiveEdit *, const MMMovieTimingCue *,
                       size_t occurrence, struct MMPreviewActorSoundDraft *, void **file);
    int (*write_scene)(void *, const MarcusSoundEditPlan *, const MMMovieSceneArchiveEdit *prior,
                       MMMovieSceneArchiveEdit *, const char *path, const MarcusSoundAsset *);
    MarcusActorTrackHost track;
    MarcusSceneArchiveHost archive;
} MarcusSoundEditHost;

/* Draft effects borrow their inputs for the call. The host retains the
 * candidate archive until publication succeeds or the draft is discarded. */
int marcus_apply_sound_edit(const MarcusSoundEditLive *, const MarcusSoundChange *, const MarcusSoundEditHost *,
                            int *added_row, const char **message);

struct MarcusSoundCatalog;
typedef struct MarcusSoundPreviewHost
{
    void *context;
    int (*load_catalogue)(void *);
    int (*mount_retail)(void *);
    int (*prepare_file)(void *, const char *path, int style, void **file);
    int (*mount_file)(void *, MMI32 source, void *file);
    int (*play)(void *, const struct MMPreviewCue *);
} MarcusSoundPreviewHost;

enum
{
    MARCUS_SOUND_PREVIEW_FAILED, MARCUS_SOUND_PREVIEW_OK,
    MARCUS_SOUND_PREVIEW_ASSET, MARCUS_SOUND_PREVIEW_SOURCE
};

/* Read the retail source ID after mounting. The host owns the prepared
 * file through the call and the mounted source retains it for playback. */
int marcus_sound_asset_cue(const struct MarcusSoundCatalog *, int index, long volume, const MMI32 *retail_source,
                           struct MMPreviewCue *, const MarcusSoundPreviewHost *);
int marcus_sound_preview_asset(const struct MarcusSoundCatalog *, int index, long volume, const MMI32 *retail_source,
                                const MarcusSoundPreviewHost *);
int marcus_sound_preview_row(const MarcusSoundSheet *, int index, long volume, const MarcusSoundPreviewHost *);
int marcus_sound_preview_file(const char *path, int style, long volume, struct MMMovieSourceIds *, MMI32 retail_source,
                               const MarcusSoundPreviewHost *);

typedef struct MarcusSoundImport
{
    const char *path, *extension;
    MMChunkNameValue title;
    MMSoundWaveImport wave;
} MarcusSoundImport;

/* The caller owns the candidate and discards it on failure. NULL means success. */
struct MMMovieSceneArchiveEdit;
const char *marcus_scene_sound_draft_write(const char *candidate, const char *base, const MMPrivateArchiveProfile *,
    const struct MMMovieSceneArchiveEdit *prior, struct MMMovieSceneArchiveEdit *draft, const MarcusSoundEditPlan *,
    const MarcusSoundImport *, const char *library, MMU32 library_chunk);
const char *marcus_sound_edit_error(int status);
const char *marcus_sound_preview_write(const char *candidate, const MMPrivateArchiveProfile *,
                                       const MarcusSoundImport *, int style);

#ifdef __cplusplus
}
#endif
#endif
