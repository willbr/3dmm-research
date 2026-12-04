#ifndef MM_ENGINE_MOVIE_SCENE_JOURNAL_H
#define MM_ENGINE_MOVIE_SCENE_JOURNAL_H
#include "actor_membership.h"

#include "preview_live.h"
#include "preview_actor.h"
#include "text_resource.h"
#include "document_undo.h"
#include "movie_session.h"

#ifdef __cplusplus
extern "C"
{
#endif

typedef struct MMMovieSceneDefinitions
{
    MMCollectionStorage storage;
    MMU32 count;
} MMMovieSceneDefinitions;

typedef struct MMMovieCameraEdit
{
    MMU32 scene;
    MMI32 frame;
    MMU32 camera;
} MMMovieCameraEdit;

typedef struct MMMovieCameraJournal
{
    MMCollectionStorage storage;
    MMU32 count;
} MMMovieCameraJournal;

/* These owners are initialized once and explicitly copied into an initialized
 * destination. Borrowed views last until mutation or disposal. Mutations
 * return 1/0; a failed allocation preserves existing records. */
int mm_movie_scene_definitions_init(MMMovieSceneDefinitions *, const MMStorageAllocator *);
void mm_movie_scene_definitions_dispose(MMMovieSceneDefinitions *);
int mm_movie_scene_definitions_copy(MMMovieSceneDefinitions *, const MMMovieSceneDefinitions *);
const MMPreviewLiveScene *mm_movie_scene_definitions_data(const MMMovieSceneDefinitions *);
int mm_movie_scene_definitions_uses_source(const MMMovieSceneDefinitions *, MMI32 source);
int mm_movie_scene_definitions_append(MMMovieSceneDefinitions *, const MMPreviewLiveScene *);
const MMPreviewLiveScene *mm_movie_scene_definitions_find(const MMMovieSceneDefinitions *, MMU32 scene);
/* Preserve scene order and retarget all matching records. Existing movie scenes
 * can have no added-scene definition, so zero matches is valid. */
void mm_movie_scene_definitions_retarget(MMMovieSceneDefinitions *, const MMPreviewLiveScene *);

typedef struct MMMovieSceneRange
{
    MMU32 scene;
    MMI32 first, last;
} MMMovieSceneRange;

typedef struct MMMovieRangeJournal
{
    MMCollectionStorage storage;
    MMU32 count;
} MMMovieRangeJournal;

/* Store one authored frame range per scene, in scene-number order. */
int mm_movie_range_journal_init(MMMovieRangeJournal *, const MMStorageAllocator *);
void mm_movie_range_journal_dispose(MMMovieRangeJournal *);
int mm_movie_range_journal_copy(MMMovieRangeJournal *, const MMMovieRangeJournal *);
const MMMovieSceneRange *mm_movie_range_journal_data(const MMMovieRangeJournal *);
const MMMovieSceneRange *mm_movie_range_journal_find(const MMMovieRangeJournal *, MMU32 scene);
int mm_movie_range_journal_set(MMMovieRangeJournal *, const MMMovieSceneRange *);
struct MMMovieArchiveEditor;
int mm_movie_range_journal_store(const MMMovieRangeJournal *, const struct MMMovieArchiveEditor *);

int mm_movie_camera_journal_init(MMMovieCameraJournal *, const MMStorageAllocator *);
void mm_movie_camera_journal_dispose(MMMovieCameraJournal *);
int mm_movie_camera_journal_copy(MMMovieCameraJournal *, const MMMovieCameraJournal *);
const MMMovieCameraEdit *mm_movie_camera_journal_data(const MMMovieCameraJournal *);
/* Sort by scene and signed frame. Repeated keys replace the previous camera;
 * INT32_MIN remains the first-frame sentinel until the scene range is known. */
int mm_movie_camera_journal_set(MMMovieCameraJournal *, const MMMovieCameraEdit *);
const MMMovieCameraEdit *mm_movie_camera_journal_find(const MMMovieCameraJournal *, MMU32 scene, MMU32 *count);
MMPreviewLiveCameraEdits mm_movie_camera_journal_preview(const MMMovieCameraJournal *, MMU32 scene);
/* Apply the journal to a private movie. Return a scene archive edit status. */
int mm_movie_camera_journal_store(const MMMovieCameraJournal *, const struct MMMovieArchiveEditor *);

typedef struct MMMovieEditFileServices
{
    void (*retain)(void *file);
    void (*release)(void *file);
} MMMovieEditFileServices;

typedef struct MMMovieSceneArchiveEdit
{
    MMU32 scene, chunk;
    MMI32 source;
    void *file;
} MMMovieSceneArchiveEdit;

typedef struct MMMovieSceneArchiveJournal
{
    MMCollectionStorage storage;
    MMU32 count;
    const MMMovieEditFileServices *files;
} MMMovieSceneArchiveJournal;

int mm_movie_scene_archive_journal_init(MMMovieSceneArchiveJournal *, const MMStorageAllocator *, const MMMovieEditFileServices *);
void mm_movie_scene_archive_journal_dispose(MMMovieSceneArchiveJournal *);
/* Applications retain the draft files. A mounted view can copy just their keys. */
int mm_movie_scene_archive_journal_copy(MMMovieSceneArchiveJournal *, const MMMovieSceneArchiveJournal *);
int mm_movie_scene_archive_journal_set(MMMovieSceneArchiveJournal *, const MMMovieSceneArchiveEdit *);
const MMMovieSceneArchiveEdit *mm_movie_scene_archive_journal_data(const MMMovieSceneArchiveJournal *);
const MMMovieSceneArchiveEdit *mm_movie_scene_archive_journal_find(const MMMovieSceneArchiveJournal *, MMU32 scene);

typedef struct MMMovieActorTrackEdit
{
    MMU32 scene, actor;
    MMI32 source;
    void *file;
    int with_route;
    MMI32 last;
} MMMovieActorTrackEdit;

typedef struct MMMovieActorTrackJournal
{
    MMCollectionStorage storage;
    MMU32 count;
    const MMMovieEditFileServices *files;
} MMMovieActorTrackJournal;

typedef struct MMMoviePoseJournal
{
    MMCollectionStorage storage;
    MMU32 count;
} MMMoviePoseJournal;

enum { MM_MOVIE_ACTOR_NAME_UNITS = 255, MM_MOVIE_ACTOR_NAME_BYTES = 192 };
enum { MM_MOVIE_ACTOR_CAPTURED, MM_MOVIE_ACTOR_SOURCE, MM_MOVIE_ACTOR_PASTED };
typedef struct MMMovieActorMembership
{
    MMPreviewLiveProp actor;
    MMU32 index;
    MMActorMembership membership;
    int kind;
    union
    {
        struct
        {
            MMU32 flags, name_units;
            unsigned short angles[3], name[MM_MOVIE_ACTOR_NAME_UNITS];
        } captured;
        struct
        {
            char name[MM_MOVIE_ACTOR_NAME_BYTES];
            void *file;
            MMU32 browser_flags;
        } source;
    } draft;
} MMMovieActorMembership;

typedef struct MMMovieActorMembershipJournal
{
    MMCollectionStorage storage;
    MMU32 count, additions;
    const MMMovieEditFileServices *files;
} MMMovieActorMembershipJournal;

/* Keep scene/actor identities in insertion order. Copies hold independent
 * references to any generated template used by a source draft. */
int mm_movie_membership_journal_init(MMMovieActorMembershipJournal *, const MMStorageAllocator *,
                                    const MMMovieEditFileServices *);
void mm_movie_membership_journal_dispose(MMMovieActorMembershipJournal *);
int mm_movie_membership_journal_copy(MMMovieActorMembershipJournal *, const MMMovieActorMembershipJournal *);
const MMMovieActorMembership *mm_movie_membership_journal_data(const MMMovieActorMembershipJournal *);
const MMMovieActorMembership *mm_movie_membership_journal_find(const MMMovieActorMembershipJournal *, MMU32 scene, MMU32 actor);
int mm_movie_membership_journal_set(MMMovieActorMembershipJournal *, const MMMovieActorMembership *);
int mm_movie_membership_journal_add_source(MMMovieActorMembershipJournal *, const MMPreviewLiveProp *,
                                           const char *name, void *file);
int mm_movie_membership_journal_add_paste(MMMovieActorMembershipJournal *, const MMPreviewLiveProp *,
                                          const char *name, MMU32 browser_flags, void *file);
int mm_movie_membership_journal_started(const MMMovieActorMembershipJournal *, MMU32 scene, MMI32 frame);

typedef struct MMMovieActorTextEdit MMMovieActorTextEdit;
struct MMPrivateArchive;
typedef struct MMMovieTextJournal
{
    MMCollectionStorage storage;
    MMU32 count;
    const MMMovieEditFileServices *files;
} MMMovieTextJournal;

typedef struct MMMovieSceneSlot
{
    MMMovieSessionScene scene;
    MMU32 slot; /* Original MVIE child slot. Newly authored scenes have no original link. */
} MMMovieSceneSlot;

typedef struct MMMovieSceneOrder
{
    MMCollectionStorage storage;
    MMU32 count;
    int ready;
} MMMovieSceneOrder;

int mm_movie_scene_order_init(MMMovieSceneOrder *, const MMStorageAllocator *);
void mm_movie_scene_order_dispose(MMMovieSceneOrder *);
int mm_movie_scene_order_copy(MMMovieSceneOrder *, const MMMovieSceneOrder *);
int mm_movie_scene_order_append(MMMovieSceneOrder *, const MMMovieSceneSlot *);
/* Insert a one-frame scene and its definition together. Return 1, 0 if
 * rejected, or -1 on allocation failure. */
int mm_movie_scene_order_insert(MMMovieSceneOrder *, MMMovieSceneDefinitions *, MMU32 before,
                                const MMPreviewLiveScene *);
const MMMovieSceneSlot *mm_movie_scene_order_data(const MMMovieSceneOrder *);
/* Read a scene with current range overrides. Leave output untouched for an invalid index. */
int mm_movie_scene_order_at(const MMMovieSceneOrder *, const MMMovieRangeJournal *, MMU32 index, MMMovieSessionScene *);
const MMMovieSceneOrder *mm_movie_scene_order_view(const MMMovieSceneOrder *edited, const MMMovieSceneOrder *original);
MMU32 mm_movie_scene_order_index(const MMMovieSceneOrder *, const MMMovieSceneSlot *);
int mm_movie_scene_order_has(const MMMovieSceneOrder *, MMU32 scene);

typedef struct MMMovieSceneJournal
{
    MMMovieRangeJournal ranges;
    MMMovieCameraJournal cameras;
    MMMoviePoseJournal poses;
    MMMovieActorTrackJournal actor_tracks;
    MMMovieTextJournal texts;
    MMMovieSceneOrder order;
    MMMovieSceneDefinitions added_scenes;
    MMMovieActorMembershipJournal members;
} MMMovieSceneJournal;

typedef struct MMMovieSceneEdits
{
    MMMovieSceneJournal journal;
    MMDocumentUndo history;
} MMMovieSceneEdits;
/* Actor edits supply the original ACTR chunk number. Scene-list edits publish
 * the prospective order independently of the current scene's property edits. */
typedef int MMMovieSceneApply(void *, MMU32 scene, const MMU32 *actor, int scene_list, const MMMovieSceneJournal *);
/* Use one document lifetime. The synchronous view callback sees a staged
 * journal and returns 1 on success, 0 on failure or -1 on allocation failure.
 * A failed callback preserves the active journal and undo cursor. */
int mm_movie_scene_edits_init(MMMovieSceneEdits *, const MMStorageAllocator *);
void mm_movie_scene_edits_dispose(MMMovieSceneEdits *);
int mm_movie_scene_edits_camera(MMMovieSceneEdits *, const MMMovieCameraEdit *, void *, MMMovieSceneApply *);
int mm_movie_scene_edits_range(MMMovieSceneEdits *, const MMMovieSceneRange *, void *, MMMovieSceneApply *);
int mm_movie_scene_edits_place(MMMovieSceneEdits *, MMU32 scene, MMU32 actor, const float delta[3],
                               const MMPreviewActorShape *, void *, MMMovieSceneApply *);
struct MMActorAnimationRange;
/* Takes the private track on every path. Stage its lifetime and any scene
 * extension in the same history entry. */
int mm_movie_scene_edits_animate(MMMovieSceneEdits *, const MMMovieSceneRange *, MMU32 actor,
                                 MMActorTrack *, const MMTagServices *, MMI32 actor_first, MMI32 previous_actor_last,
                                 const struct MMActorAnimationRange *, void *, MMMovieSceneApply *);
/* Takes the complete private track. Save may reuse the original route when
 * neither this edit nor an earlier edit changed it. */
int mm_movie_scene_edits_costumes(MMMovieSceneEdits *, MMU32 scene, MMU32 actor, MMActorTrack *,
                                  const MMTagServices *, MMI32 actor_first, MMI32 actor_last, void *, MMMovieSceneApply *);
const MMActorTrack *mm_movie_scene_actor_track(const MMMovieSceneJournal *, MMU32 scene, MMU32 actor, MMI32 *last);
typedef int MMMovieReadMountedTrack(void *, const MMMovieActorTrackEdit *, MMActorTrack *);
typedef int MMMovieApplyTimingActors(void *, const MMMovieActorTrackJournal *);
/* Import membership and mounted actor drafts into the shared journal.
 * Source IDs identify immutable mounted drafts. The reader transfers the
 * track on success. Return 2 if timing changes, 1 if timing still matches,
 * 0 for an unreadable draft or -1 for allocation failure. The optional effect
 * sees the staged tracks before publication and can reject the change. */
int mm_movie_scene_journal_timing_actors(MMMovieSceneJournal *, const MMMovieActorMembershipJournal *,
                                        const MMMovieActorTrackJournal *, void *, MMMovieReadMountedTrack *,
                                        MMMovieApplyTimingActors *);
typedef int MMMovieSceneWriteText(void *, const MMMovieActorTextEdit *, MMU32 actor, int inserted);
int mm_movie_scene_actor_edits_store(const MMMovieSceneJournal *, const struct MMMovieArchiveEditor *,
                                     void *, MMMovieSceneWriteText *);
const MMMovieActorMembership *mm_movie_scene_member(const MMMovieSceneJournal *, MMU32 scene, MMU32 actor);
int mm_movie_scene_edits_membership(MMMovieSceneEdits *, const MMMovieActorMembership *, void *, MMMovieSceneApply *);
/* An optional membership adds the template and the actor in the same undo entry. */
int mm_movie_scene_edits_text(MMMovieSceneEdits *, const MMMovieActorTextEdit *, const MMMovieActorMembership *,
                              void *, MMMovieSceneApply *);
enum MMMovieSceneOrderAction { MM_MOVIE_SCENE_INSERT, MM_MOVIE_SCENE_REMOVE, MM_MOVIE_SCENE_MOVE };
typedef struct MMMovieSceneOrderEdit
{
    int action;
    MMU32 index, before;
    const MMPreviewLiveScene *definition;
} MMMovieSceneOrderEdit;
int mm_movie_scene_edits_order(MMMovieSceneEdits *, const MMMovieSceneOrder *original, const MMMovieSceneOrderEdit *,
                               void *, MMMovieSceneApply *);
const MMPreviewLiveScene *mm_movie_scene_added(const MMMovieSceneJournal *, MMU32 scene);
enum MMMovieSceneStoreResult
{
    MM_MOVIE_SCENES_STORED, MM_MOVIE_SCENES_ARCHIVE, MM_MOVIE_SCENES_SOURCE, MM_MOVIE_SCENES_MEMORY
};
/* Apply the complete edited order to a private archive. A newly rooted
 * archive uses legacy_retail as its default retail ID. Detail reports the
 * underlying scene or source status. */
int mm_movie_scene_order_store(const MMMovieSceneOrder *, const MMMovieSceneDefinitions *,
                               struct MMPrivateArchive *, const MMTextHost *, MMI32 legacy_retail, int *detail);
int mm_movie_scene_ranges_store(const MMMovieSceneJournal *, const struct MMMovieArchiveEditor *);
int mm_movie_scene_cameras_store(const MMMovieSceneJournal *, const struct MMMovieArchiveEditor *);
int mm_movie_scene_members_store(const MMMovieSceneJournal *, struct MMPrivateArchive *, const MMTextHost *);
typedef struct MMMovieActorMembershipSource
{
    void *context;
    /* Returns an owned read archive. A null file requests the retail library. */
    struct MMPrivateArchive *(*open)(void *, const void *file);
    int (*paste)(void *, struct MMPrivateArchive *, const MMMovieActorMembership *);
} MMMovieActorMembershipSource;
/* Write a single sourced insertion with the same template and entrance
 * rules as the membership journal writer. Both archives are borrowed. */
int mm_movie_actor_store_source(struct MMPrivateArchive *, struct MMPrivateArchive *library,
                               const MMTextHost *, const MMMovieActorMembership *, int *status, int *detail);
enum
{
    MM_MOVIE_ACTORS_STORED, MM_MOVIE_ACTORS_LIBRARY, MM_MOVIE_ACTORS_DRAFT,
    MM_MOVIE_ACTORS_NAME, MM_MOVIE_ACTORS_INSERT, MM_MOVIE_ACTORS_REMOVE, MM_MOVIE_ACTORS_PASTE
};
/* Apply membership before pose and costume edits. Discard the private
 * archive if the edit fails. Status/detail describe the native writer result. */
int mm_movie_membership_journal_store(const MMMovieActorMembershipJournal *, const MMMovieSceneOrder *,
                                      const MMMovieTextJournal *, struct MMPrivateArchive *, const MMTextHost *,
                                      const MMMovieActorMembershipSource *, int *status, int *detail);
int mm_movie_scene_text_store(struct MMPrivateArchive *, const MMTextHost *, const MMMovieActorTextEdit *,
                               MMU32 actor, int inserted);
int mm_movie_scene_edits_replay(MMMovieSceneEdits *, int redo, void *, MMMovieSceneApply *);

int mm_movie_prop_placement_valid(const float point[3]);

typedef struct MMMovieLiveDefinitions
{
    const MMMovieSceneDefinitions *scenes;
    const MMMovieActorMembershipJournal *members;
} MMMovieLiveDefinitions;

/* The definitions and journals must remain alive and unchanged while Preview
 * reads this view. */
MMPreviewLiveDefinitions mm_movie_definitions_preview(MMMovieLiveDefinitions *);

/* Own one reference per immutable track draft, in scene/actor order.
 * Copies use the same services and retain independent references for undo.
 * Failed copies or insertions preserve the destination and all references.
 * Callbacks are synchronous and do not reenter the journal. */
int mm_movie_track_journal_init(MMMovieActorTrackJournal *, const MMStorageAllocator *,
                               const MMMovieEditFileServices *);
void mm_movie_track_journal_dispose(MMMovieActorTrackJournal *);
int mm_movie_track_journal_copy(MMMovieActorTrackJournal *, const MMMovieActorTrackJournal *);
int mm_movie_track_journal_set(MMMovieActorTrackJournal *, const MMMovieActorTrackEdit *);
const MMMovieActorTrackEdit *mm_movie_track_journal_data(const MMMovieActorTrackJournal *);
const MMMovieActorTrackEdit *mm_movie_track_journal_find(const MMMovieActorTrackJournal *, MMU32 scene, MMU32 actor);
int mm_movie_track_journal_has_scene(const MMMovieActorTrackJournal *, MMU32 scene);

struct MMMovieActorTextEdit
{
    MMU32 scene, actor;
    MMI32 source;
    void *file;
    MMTextAuthorName name;
    int retail_font, custom_material;
};

/* Store one generated text draft per scene and actor. Undo copies keep the
 * validated name and a reference to the completed draft. A journal without
 * file services stores only already-mounted draft identities. */
int mm_movie_text_journal_init(MMMovieTextJournal *, const MMStorageAllocator *, const MMMovieEditFileServices *);
void mm_movie_text_journal_dispose(MMMovieTextJournal *);
int mm_movie_text_journal_copy(MMMovieTextJournal *, const MMMovieTextJournal *);
const MMMovieActorTextEdit *mm_movie_text_journal_data(const MMMovieTextJournal *);
const MMMovieActorTextEdit *mm_movie_text_journal_find(const MMMovieTextJournal *, MMU32 scene, MMU32 actor);
int mm_movie_text_journal_set(MMMovieTextJournal *, const MMMovieActorTextEdit *);

typedef struct MMMovieTextDescription
{
    const char *utf8;
    size_t bytes;
    MMI32 font_source, shape;
    MMU32 font;
} MMMovieTextDescription;

enum { MM_MOVIE_TEXT_KEEP_FONT, MM_MOVIE_TEXT_RETAIL_FONT, MM_MOVIE_TEXT_UNAVAILABLE_FONT };
int mm_movie_text_font_change(const MMMovieTextDescription *before, const MMMovieTextDescription *after,
                              MMI32 retail_source);
enum { MM_MOVIE_TEXT_CHANGED = 1, MM_MOVIE_TEXT_WRITE_MATERIAL = 2 };
struct MMMaterialAppearance;
/* A NULL requested material preserves the current appearance. A preset is a
 * change even if its numeric appearance equals the current material. On any
 * edit, an existing draft material must be carried over to the new template. */
int mm_movie_text_change(const MMMovieTextDescription *before, const MMMovieTextDescription *after,
                         const struct MMMaterialAppearance *current, const struct MMMaterialAppearance *requested,
                         int preset, const MMMovieActorTextEdit *previous);

typedef struct MMMovieActorPoseEdit
{
    MMU32 scene, actor;
    float offset[3];
    MMPreviewActorShape shape;
    int has_shape;
} MMMovieActorPoseEdit;

/* Maintain scene/actor order. Undo copies keep their own storage. A missing
 * pose has zero offset and identity shape. Returning to zero removes an
 * offset-only row. Explicit shape edits, including identity, retain a row. */
int mm_movie_pose_journal_init(MMMoviePoseJournal *, const MMStorageAllocator *);
void mm_movie_pose_journal_dispose(MMMoviePoseJournal *);
int mm_movie_pose_journal_copy(MMMoviePoseJournal *, const MMMoviePoseJournal *);
const MMMovieActorPoseEdit *mm_movie_pose_journal_data(const MMMoviePoseJournal *);
const MMMovieActorPoseEdit *mm_movie_pose_journal_find(const MMMoviePoseJournal *, MMU32 scene, MMU32 actor);
int mm_movie_pose_journal_has_scene(const MMMoviePoseJournal *, MMU32 scene);
int mm_movie_pose_journal_move(MMMoviePoseJournal *, MMU32 scene, MMU32 actor, const float delta[3], float offset[3]);
int mm_movie_pose_journal_shape(MMMoviePoseJournal *, MMU32 scene, MMU32 actor, const MMPreviewActorShape *);
/* Clear a shape baked into the track and keep any independent translation. */
int mm_movie_pose_journal_clear_shape(MMMoviePoseJournal *, MMU32 scene, MMU32 actor);
/* Write a pose to a private movie, optionally modifying the copied actor's appearance. */
int mm_movie_actor_pose_store(const MMMovieActorPoseEdit *, const struct MMMovieArchiveEditor *,
                              void *, int (*appearance)(void *, MMU32 actor));
/* Include an actor with an appearance edit in a private export journal.
 * A preexisting row retains both its offset and its shape. */
int mm_movie_pose_journal_include(MMMoviePoseJournal *, MMU32 scene, MMU32 actor);
/* Export a sorted union of pose and appearance keys. The result keeps all
 * transforms and the initialized destination survives allocation failure. */
int mm_movie_pose_journal_export(MMMoviePoseJournal *, const MMMoviePoseJournal *,
                                 const MMMovieTextJournal *, const MMMovieActorTrackJournal *);

typedef struct MMMovieActorEdits
{
    MMU32 scene;
    const MMMovieActorTrackJournal *tracks;
    const MMMovieTextJournal *texts;
    const MMMoviePoseJournal *poses;
} MMMovieActorEdits;

typedef struct MMMovieActorPlacement
{
    MMI32 object;
    float offset[3];
    MMPreviewActorShape shape;
} MMMovieActorPlacement;

typedef int MMMovieActorNamePublish(void *, MMI32 actor, const char *utf8);
typedef struct MMMovieActorReplayServices
{
    void *context;
    int (*track)(void *, MMI32 object, MMI32 source);
    int (*text)(void *, MMI32 object, MMI32 source);
    MMMovieActorNamePublish *name;
    int (*material)(void *, MMI32 object, MMI32 source);
    int (*offset)(void *, MMI32 object, const float value[3]);
    int (*shape)(void *, MMI32 object, const MMPreviewActorShape *);
} MMMovieActorReplayServices;

enum { MM_MOVIE_REPLAY_BAD_PLACEMENTS = -1, MM_MOVIE_REPLAY_FAILED, MM_MOVIE_REPLAY_OK };
/* Traverse the current C actor list in scene order. Apply costume, text
 * template, roll-call name and material before placing each actor with a
 * lifetime. Reset missing poses to the authored offset and identity shape.
 * The synchronous effects must not reorder the live actors, mutate the
 * journals or unwind through C. Stop on failure, retaining completed effects. */
int mm_movie_actor_replay(const MMPreviewLive *, const MMMovieActorEdits *, const MMMovieActorReplayServices *);
/* Republish the names of edited text in the selected scene without applying
 * templates or poses. */
int mm_movie_actor_replay_names(const MMPreviewLive *, const MMMovieTextJournal *, void *, MMMovieActorNamePublish *);
/* Validate the whole placement list for increasing, live object indices
 * before any effects. Unlisted actors with lifetimes get the default pose. */
int mm_movie_actor_replay_placements(const MMPreviewLive *, const MMMovieActorPlacement *, size_t count,
                                     const MMMovieActorReplayServices *);

typedef struct MMMoviePlacementDrafts
{
    MMCollectionStorage storage;
    MMU32 count;
} MMMoviePlacementDrafts;

typedef struct MMMoviePlacementServices
{
    void *context;
    int (*read_position)(void *, MMI32 object, float position[3]);
    int (*apply_position)(void *, MMI32 object, const float value[3], int absolute, float result[3]);
    int (*apply_shape)(void *, MMI32 object, const MMPreviewActorShape *);
    void (*invalidate_frame)(void *);
    MMMoviePoseJournal *(*prepare_commit)(void *);
    void (*publish_commit)(void *, int moved);
} MMMoviePlacementServices;

enum { MM_MOVIE_PLACEMENT_FAILED, MM_MOVIE_PLACEMENT_OK, MM_MOVIE_PLACEMENT_MEMORY };
/* Drafts retain the original transforms for one open scene. Object indices
 * stay stable until cancellation or clear. Effects are synchronous and do
 * not reenter or unwind through C. apply_position returns the evaluated
 * position when result is supplied. prepare_commit borrows a private
 * journal copy which the caller releases or publishes with the undo record. */
int mm_movie_placement_init(MMMoviePlacementDrafts *, const MMStorageAllocator *);
void mm_movie_placement_dispose(MMMoviePlacementDrafts *);
void mm_movie_placement_clear(MMMoviePlacementDrafts *);
int mm_movie_placement_valid_position(const float position[3]);
int mm_movie_placement_preview_position(MMMoviePlacementDrafts *, MMI32 object, const float current[3],
                                        const float requested[3], const MMMoviePlacementServices *);
int mm_movie_placement_preview_shape(MMMoviePlacementDrafts *, MMI32 object, const MMPreviewActorShape *current,
                                     const MMPreviewActorShape *requested, const MMMoviePlacementServices *);
int mm_movie_placement_commit_position(MMMoviePlacementDrafts *, MMI32 object, MMU32 scene, MMU32 actor,
                                       const float current[3], const float requested[3],
                                       const MMMoviePlacementServices *);
int mm_movie_placement_commit_shape(MMMoviePlacementDrafts *, MMI32 object, MMU32 scene, MMU32 actor,
                                    const MMPreviewActorShape *current, const MMPreviewActorShape *requested,
                                    const MMMoviePlacementServices *);
/* Restore shapes first, then positions, in object order. Successful
 * restores are retired even if a later effect fails. */
int mm_movie_placement_cancel(MMMoviePlacementDrafts *, const MMMoviePlacementServices *);
/* Combine the committed offset with the live position delta for the
 * source-movie worker. shape indicates whether it needs the evaluated shape. */
int mm_movie_placement_worker(const MMMoviePlacementDrafts *, MMI32 object, const float current[3],
                              const MMMovieActorPoseEdit *, float offset[3], int *shape);

#ifdef __cplusplus
}
#endif
#endif
