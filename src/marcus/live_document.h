#ifndef MARCUS_LIVE_DOCUMENT_H
#define MARCUS_LIVE_DOCUMENT_H

#include "actor_names.h"
#include "asset_catalog.h"
#include "journal_owner.h"
#include "mm/movie_undo.h"
#include "player.h"
#include "storyboard_store.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusSceneRows
{
    MMCollectionStorage storage; /* Public scene names and ranges for display and analysis. */
    size_t count;
} MarcusSceneRows;

int marcus_scene_rows_init(MarcusSceneRows *, const MMStorageAllocator *);
void marcus_scene_rows_dispose(MarcusSceneRows *);
/* Newly added rows must be initialized by the caller. Failed growth
 * preserves the rows and count. */
int marcus_scene_rows_resize(MarcusSceneRows *, size_t);
int marcus_scene_rows_copy(MarcusSceneRows *, const MarcusSceneRows *);
/* An in-range row can reuse a saved thumbnail while its first frame is
 * still represented by the archive image. */
int marcus_scene_rows_saved_thumbnail(const MarcusSceneRows *, const MarcusSceneRows *base, size_t index,
                                       const MMMoviePoseJournal *, const MMMovieActorTrackJournal *,
                                       const MMMovieActorMembershipJournal *, const MMMovieCameraJournal *);
/* Start the document order from the archive on the first insertion. */
int marcus_scene_order_append(MMMovieSceneOrder *, MMMovieSceneDefinitions *, const MMMovieSceneOrder *base,
                               const MMPreviewLiveScene *);

struct MMMovieSourceIds;

typedef struct MarcusSceneEditRequest
{
    const MarcusScene *scenes;
    size_t count;
    MMI32 selected, first_frame, frame;
    const MMMovieSceneOrder *original;
    MarcusAssetCatalog *backgrounds;
    const MarcusBoardStore *storyboards;
    MMArchiveMovieIds *ids;
    struct MMMovieSourceIds *sources;
    const MMI32 *retail_source;
} MarcusSceneEditRequest;

typedef struct MarcusSceneEditDraft
{
    MMMovieSceneOrder *order;
    MMMovieSceneDefinitions *definitions;
    MarcusBoardStore *storyboards;
    MMMovieCameraJournal *cameras;
} MarcusSceneEditDraft;

typedef struct MarcusSceneEditHost
{
    void *context;
    MarcusAssetCatalogAccess *catalogue;
    int (*prepare)(void *, const char *resources, const char *content, int retail);
    int (*generate_board)(void *, const MarcusBoardWire *, MMU32 *background, void **file);
    int (*begin)(void *, int storyboard, MarcusSceneEditDraft *);
    int (*publish)(void *, MMI32 selected, MMI32 frame, int keep_framing, int seek_frame);
} MarcusSceneEditHost;

enum
{
    MARCUS_SCENE_EDIT_FAILED, MARCUS_SCENE_EDIT_OK, MARCUS_SCENE_EDIT_BACKGROUND,
    MARCUS_SCENE_EDIT_BOARD, MARCUS_SCENE_EDIT_ID, MARCUS_SCENE_EDIT_SOURCE,
    MARCUS_SCENE_EDIT_ORDER, MARCUS_SCENE_EDIT_MEMORY
};

/* The host owns unpublished drafts and the generated file lease throughout
 * the synchronous call. Only a successful publish installs the scene edit. */
int marcus_scene_add_background(const MarcusSceneEditRequest *, unsigned long background,
                                 const char *resources, const char *content, const MarcusSceneEditHost *);
int marcus_scene_apply_board(const MarcusSceneEditRequest *, const MarcusBoardWire *, int new_scene,
                              unsigned long camera, const char *resources, const char *content,
                              const MarcusSceneEditHost *);

typedef struct MarcusSceneArchiveHost
{
    void *context;
    MMMovieSceneArchiveJournal *(*begin)(void *);
    int (*publish)(void *);
    int (*refresh_playback)(void *);
} MarcusSceneArchiveHost;

typedef struct MarcusSceneArchiveSource
{
    const MMMovieSceneArchiveEdit *mounted;
    int authored;
} MarcusSceneArchiveSource;

struct MMPrivateArchive;
struct MMPrivateArchiveProfile;
typedef struct MarcusSceneArchiveFiles
{
    void *context;
    /* A null file requests the authored movie. The host lends paths and
     * retains each candidate lease until the edit is finished. */
    const char *(*path)(void *, const void *file);
    const char *(*stage)(void *, const void *copy, void **candidate);
    const struct MMPrivateArchiveProfile *profile;
} MarcusSceneArchiveFiles;

MarcusSceneArchiveSource marcus_scene_archive_source(const MMMovieSceneArchiveJournal *,
    const MMMovieSceneDefinitions *, MMU32 scene);
/* Empty means the scene has no archive. Null reports a host failure. */
const char *marcus_scene_archive_path(const MarcusSceneArchiveSource *, const MarcusSceneArchiveFiles *);
/* Open a copy of a mounted edit or a fresh candidate. Return the borrowed
 * candidate token only once the archive opens. */
struct MMPrivateArchive *marcus_scene_archive_stage(const MarcusSceneArchiveSource *,
    const MarcusSceneArchiveFiles *, void **candidate);

/* The host retains the file and staged journal until the synchronous
 * snapshot transaction succeeds or the draft is discarded. */
int marcus_publish_scene_archive(const MMMovieSceneArchiveEdit *, const MarcusSceneArchiveHost *);

/* Publish the document order with archive labels and current range overrides.
 * The destination and base must be distinct owners. */
int marcus_scene_rows_rebuild(MarcusSceneRows *destination, const MarcusSceneRows *base,
                              const MMMovieSceneOrder *original, const MMMovieSceneOrder *edited,
                              const MMMovieRangeJournal *);

typedef struct MarcusLiveDocument
{
    MMI32 retail_source;
    MMMovieLiveDefinitions definitions;
    const MMMovieSceneOrder *order;
    const MarcusBoardStore *boards;
    const MMMovieTextJournal *texts;
    const MMMovieActorTrackJournal *tracks;
    const MMMovieRangeJournal *ranges;
    const MMMovieSceneArchiveJournal *sounds;
    const MMMovieSceneArchiveJournal *captions;
} MarcusLiveDocument;

struct MMPreviewSession;
struct MMPreviewFrameActorDiagnostics;
struct MMPreviewSessionPresentationHost;
struct MMPreviewAdmission;
struct MMMovieRangeEdit;
struct MMMovieSoundSchedule;

typedef struct MarcusSceneRangeDraft
{
    MMMovieRangeJournal *ranges;
    MarcusSceneRows *scenes;
    struct MMMovieSoundSchedule *schedule;
} MarcusSceneRangeDraft;

/* Use initialized draft owners distinct from the inputs and a null schedule.
 * Results use MM_SOUND_REFRAME_*. Only success sets the owned schedule. The
 * caller disposes or publishes the draft and prepares the sound sheet from it. */
int marcus_scene_range_stage(const struct MMPreviewSession *, const MMMovieSceneOrder *, const MMMovieRangeJournal *,
                              const MarcusSceneRows *, const struct MMMovieRangeEdit *, MarcusSceneRangeDraft *);

struct MarcusSoundSheet;
struct MMPreviewObjectRows;
struct MarcusAnimationCache;
struct MarcusMovieState;
struct MarcusSnapshotRecord;

typedef struct MarcusSceneRangeView
{
    MarcusSceneRows *scenes;
    struct MarcusSoundSheet *sound_sheet;
    struct MMPreviewObjectRows *objects;
} MarcusSceneRangeView;

typedef struct MarcusSceneRangePublication
{
    void *context;
    void (*publish_ranges)(void *);
    struct MarcusMovieState *movie;
    struct MMPreviewSession *session;
    struct MarcusAnimationCache *animations;
    struct MMMovieSnapshotStack *undo;
    struct MarcusSnapshotRecord *undo_record;
} MarcusSceneRangePublication;

/* Commit a prepared edit. The staged view receives the former live owners.
 * Takes ownership of the schedule and undo record. The host synchronously
 * installs its shared range journal without failure, reentry or exceptions. */
void marcus_scene_range_publish(const MarcusSceneRangeView *live, const MarcusSceneRangeView *staged,
                                 struct MMMovieSoundSchedule *, const MarcusSceneRangePublication *);

/* Capture the edited frame's object rows before resetting playback. Return
 * MM_STORAGE_* and preserve playback when capture fails. */
int marcus_scene_range_prepare_frame(struct MMPreviewSession *, struct MMPreviewObjectRows *);
/* Dismiss the live scene before stopping its audio. Range rollback supplies
 * the animation cache. Snapshot dismissal leaves it for the timing step. */
void marcus_live_document_dismiss_scene(struct MMPreviewSession *, struct MMPreviewObjectRows *,
                                        struct MarcusSoundSheet *, struct MarcusAnimationCache *);
/* Reconcile the cached seek schedule with the restored snapshot's scene
 * order and ranges. Clear animation data only on MM_SOUND_REFRAME_OK. */
int marcus_snapshot_restore_timing(struct MMPreviewSession *, const MMMovieSceneOrder *,
                                    const MMMovieRangeJournal *, struct MarcusAnimationCache *);

typedef struct MarcusSnapshotPosition
{
    MMI32 scene, frame;
    int modified;
} MarcusSnapshotPosition;

/* Record frame zero when there is no selected scene. A live match requires
 * the selected row to still describe the installed scene asset. */
MarcusSnapshotPosition marcus_snapshot_position(const struct MarcusMovieState *, const struct MMPreviewSession *);
int marcus_snapshot_matches_scene(const struct MMPreviewSession *, const MarcusSceneRows *, MMI32 scene);
/* Advance the document revision and invalidate the rendered frame. A null
 * position means recovery abandoned the view and the movie is still dirty. */
void marcus_snapshot_publish(struct MarcusMovieState *, struct MMPreviewSession *, const MarcusSnapshotPosition *);

typedef enum MarcusSnapshotActorKind
{
    MARCUS_SNAPSHOT_ACTOR_POSE,
    MARCUS_SNAPSHOT_ACTOR_APPEARANCE,
    MARCUS_SNAPSHOT_ACTOR_MEMBERSHIP,
    MARCUS_SNAPSHOT_ACTOR_SCENE_TRACKS
} MarcusSnapshotActorKind;

typedef struct MarcusSnapshotActorEdit
{
    MMU32 number;
    MarcusSnapshotActorKind kind;
    MMU32 scene;
    int scene_scoped;
} MarcusSnapshotActorEdit;

typedef struct MarcusSnapshotSource
{
    const void *owners, *file;
    const MarcusBoardStore *boards;
    const MMMovieSceneArchiveJournal *sounds, *captions;
    MarcusRangeJournalOwner *ranges;
    MarcusPoseJournalOwner *poses;
    MarcusCameraJournalOwner *cameras;
    MarcusSceneJournalOwner *scenes;
    MarcusMembershipJournalOwner *members;
    MarcusTrackJournalOwner *tracks;
    MarcusTextJournalOwner *texts;
} MarcusSnapshotSource;

typedef struct MarcusSnapshotRecord
{
    MarcusSnapshotSource source;
    MarcusSnapshotPosition position;
    MarcusSnapshotActorEdit actor_edit;
    int has_actor_edit;
} MarcusSnapshotRecord;

typedef struct MarcusSnapshotSceneEdit
{
    MMI32 scene, frame;
    int keep_framing, seek_frame;
} MarcusSnapshotSceneEdit;

typedef struct MarcusSnapshotLive
{
    MarcusSnapshotSource source;
    struct MarcusMovieState *movie;
    struct MMPreviewSession *session;
    const MarcusSceneRows *scenes;
} MarcusSnapshotLive;

typedef struct MarcusSnapshotServices
{
    void *context;
    void (*read_live)(void *, MarcusSnapshotLive *);
    int (*same_file)(const void *, const void *);
    int (*effect)(void *, MMMovieSnapshotEffect, const MarcusSnapshotRecord *, int recovering);
} MarcusSnapshotServices;

/* Capture takes the native owners even on allocation failure. On success
 * it also retains the supplied journal handles. The release
 * callback must not unwind. A null record is safe to release. */
MarcusSnapshotRecord *marcus_snapshot_capture(const struct MarcusMovieState *, const struct MMPreviewSession *,
    const MarcusSnapshotActorEdit *, const MarcusSnapshotSource *, void (*release_owners)(const void *));
void marcus_snapshot_release(void *);
void marcus_snapshot_clear(MMMovieSnapshotStack *);
/* Takes the prepared record. The caller has already published the edit. */
void marcus_snapshot_commit(MMMovieSnapshotStack *, struct MarcusMovieState *, MarcusSnapshotRecord *);
/* Publish a camera edit after the host has installed its staged journal. */
void marcus_camera_edit_publish(MMMovieSnapshotStack *, struct MarcusMovieState *, struct MMPreviewSession *,
                                MarcusSnapshotRecord *);
/* Takes the prior record. During the transaction it borrows the replacement
 * native owners and retains the replacement journal handles. Scene
 * edits supply an admission request. Other edits verify the live view. */
int marcus_snapshot_edit(MMMovieSnapshotStack *, MarcusSnapshotRecord *, const MarcusSnapshotSource *replacement,
                         const MarcusSnapshotSceneEdit *, const MarcusSnapshotServices *);
/* Borrow the current native owners and retain the current journal handles
 * until undo and any recovery finish. */
int marcus_snapshot_undo(MMMovieSnapshotStack *, const void *owners, const MarcusSnapshotServices *);

typedef struct MarcusSnapshotViewServices
{
    void *context;
    int (*range)(void *, MMI32 first, MMI32 last);
    int (*cameras)(void *, MMI32 scene_index);
    int (*replay_actor)(void *, MMU32 scene, const MMU32 *actor, int replace);
} MarcusSnapshotViewServices;

/* Membership is restored with the document definitions. A scoped edit on
 * another scene also succeeds without replay. Callbacks run synchronously. */
int marcus_snapshot_replay_actor(const MarcusSceneRows *, MMI32 selected, const MarcusSnapshotActorEdit *,
                                  const MarcusSnapshotViewServices *);
/* An actor snapshot uses replay. A scene snapshot applies the saved range
 * before its camera changes, stopping if the range could not be applied. */
int marcus_snapshot_apply_view(const MarcusSceneRows *, MMI32 selected, MMI32 scene, const MarcusSnapshotActorEdit *,
                                const MarcusSnapshotViewServices *);

typedef struct MarcusSnapshotObjectMatch
{
    MMI32 actor, row;
    int capture_status;
} MarcusSnapshotObjectMatch;

enum
{
    MARCUS_SNAPSHOT_VERIFY_REPLAY_FAILED,
    MARCUS_SNAPSHOT_VERIFY_OK,
    MARCUS_SNAPSHOT_VERIFY_CAPTURE_FAILED,
    MARCUS_SNAPSHOT_VERIFY_MISSING_OBJECT
};

/* Replay the edit before verifying an inserted actor. A null match skips
 * object capture. Otherwise capture live rows and select the last match by
 * actor identity. A failed replay or capture leaves the matched row intact. */
int marcus_snapshot_verify(const struct MMPreviewSession *, const MarcusSceneRows *, const MarcusSnapshotActorEdit *,
                            const MarcusSnapshotViewServices *, struct MMPreviewObjectRows *, MarcusSnapshotObjectMatch *);

typedef struct MarcusSnapshotEffectState
{
    struct MMPreviewSession *session;
    MarcusSceneRows *scenes;
    const MarcusSceneRows *base_scenes;
    const MMMovieSceneOrder *base_order, *edited_order;
    const MMMovieRangeJournal *ranges;
    struct MMPreviewObjectRows *objects;
    struct MarcusSoundSheet *sound_sheet;
    struct MarcusAnimationCache *animations;
    MarcusSnapshotObjectMatch *match;
} MarcusSnapshotEffectState;

typedef struct MarcusSnapshotEffectServices
{
    void *context;
    MarcusSnapshotViewServices view;
    int (*cancel)(void *);
    int (*open)(void *, const void *owner);
    void (*install)(void *, const MarcusSnapshotSource *);
    int (*definitions)(void *);
    int (*select)(void *, MMI32 scene, int keep_framing);
    int (*sounds)(void *, MMI32 scene);
    int (*seek)(void *, MMI32 frame);
} MarcusSnapshotEffectServices;

typedef enum MarcusSnapshotEffectResult
{
    MARCUS_SNAPSHOT_EFFECT_FAILED,
    MARCUS_SNAPSHOT_EFFECT_OK,
    MARCUS_SNAPSHOT_EFFECT_MEMORY,
    MARCUS_SNAPSHOT_EFFECT_CAPTURE_FAILED,
    MARCUS_SNAPSHOT_EFFECT_MISSING_OBJECT
} MarcusSnapshotEffectResult;

/* Dispatch one shared undo effect against the current live state. Recall with
 * fresh borrowed state after an open or install. Callbacks are synchronous and
 * do not unwind. The record is required only for effects consuming its fields. */
MarcusSnapshotEffectResult marcus_snapshot_effect(MMMovieSnapshotEffect, const MarcusSnapshotEffectState *,
    const MarcusSnapshotRecord *, const MarcusSnapshotEffectServices *);

typedef struct MarcusLiveDocumentInstallStatus
{
    int actors, sounds, captions;
} MarcusLiveDocumentInstallStatus;

typedef struct MarcusLiveDocumentServices
{
    void *context;
    int (*resources)(void *);
    int (*retail)(void *);
    int (*mount)(void *, MMI32 source, void *file);
    int (*install)(void *, const MarcusLiveDocument *, MarcusLiveDocumentInstallStatus *);
    void (*reset_timing)(void *);
    int (*reload_sound_sheet)(void *, MMI32 scene);
} MarcusLiveDocumentServices;

/* Install mounted actors, sound and captions in document order. A failed
 * step leaves prior steps available for the enclosing edit's recovery. */
void marcus_live_document_install_preview(struct MMPreviewSession *, const MarcusLiveDocument *,
                                          const MMMovieSceneJournal *, int *selection,
                                          const struct MMPreviewFrameActorDiagnostics *, MarcusLiveDocumentInstallStatus *);

typedef struct MarcusLiveSceneSelection
{
    struct MMPreviewSession *session;
    const MMMovieSceneJournal *journal;
    const MarcusBoardStore *boards;
    MarcusActorNames *names;
    const struct MMPreviewSessionPresentationHost *presentation;
} MarcusLiveSceneSelection;

/* Admit the indexed scene, then publish its edited text actor names. The
 * result describes admission and name_status describes name publication. */
int marcus_live_document_select_scene(const MarcusLiveSceneSelection *, MMI32 index, int keep_framing,
                                       struct MMPreviewAdmission *, int *name_status);

enum { MARCUS_LIVE_DOCUMENT_FAILED, MARCUS_LIVE_DOCUMENT_OK, MARCUS_LIVE_DOCUMENT_MEMORY };
/* Effects run synchronously without reentry or exceptions. Publish scene rows
 * and actor names before updating the seek schedule. A later playback failure
 * leaves the published state and prior effects for the caller's edit recovery. */
int marcus_live_document_apply(const MarcusLiveDocument *, const MarcusLiveDocumentServices *, struct MMPreviewSession *,
                               MarcusSceneRows *scenes, const MarcusSceneRows *base, const MMMovieSceneOrder *original,
                               MarcusActorNames *names, const MarcusActorNames *base_names);
/* The archive open path mounts regenerated boards before selecting the first
 * scene. It uses the same order and source rules as edit restoration. */
int marcus_live_document_mount_boards(const MarcusBoardStore *, const MarcusLiveDocumentServices *);

#ifdef __cplusplus
}
#endif
#endif
