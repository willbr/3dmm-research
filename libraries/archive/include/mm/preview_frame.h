#ifndef MM_PREVIEW_FRAME_H
#define MM_PREVIEW_FRAME_H

#include "mm/graphics_transition.h"
#include "mm/playback.h"
#include "mm/preview_actor.h"
#include "mm/preview_admission.h"
#include "mm/preview_camera.h"
#include "mm/preview_render.h"
#include "mm/string_wire.h"

#ifdef __cplusplus
extern "C" {
#endif

struct BrRasterTriangle;
struct MMActorAnimation;
struct MMActorAnimationRange;
struct MMPrivateArchiveProfile;
struct MMArchiveNameProfile;
struct MMSceneReframeTransform;
struct MMPreviewSession;
struct MMPreviewSessionPresentationHost;
struct MMPreviewSessionServices;
struct MMPreviewCursorSeek;
struct MMPreviewLiveDefinitions;
struct MMPreviewLiveStatus;
struct MMMovieCameraJournal;
struct MMMovieSceneJournal;
struct MMMovieSceneRange;
struct MMMovieTextDescription;
struct MMMovieActorTrackJournal;
struct MMMovieActorPlacement;
struct MMPreviewMarker;
struct MMPreviewSpan;
struct MMCaptionFonts;
struct MMTag;
struct MMPreviewPlaybackAudio;

/* Supply BRender startup, shutdown, shade loading, actor binding and disposal.
 * A zeroed archive provider uses stored UTF-8 files and native C caches. */
void mm_preview_frame_session_services(struct MMPreviewSessionServices *);
/* Own a fresh Preview session backed by UTF-8 files. An empty movie path
 * opens only the common resources. Open leaves the output untouched on
 * failure. Open and mount return MM_PREVIEW_SESSION results. */
int mm_preview_frame_file_open(const char *movie, const char *resources, struct MMPreviewSession **out);
/* Replace an existing file session, or open one if *session is null.
 * A failed open leaves the caller's previous session owned and available. */
int mm_preview_frame_file_replace(struct MMPreviewSession **session, const char *archive, const char *resources);
int mm_preview_frame_file_mount(struct MMPreviewSession *, MMI32 source, const char *path);
void mm_preview_frame_file_close(struct MMPreviewSession *);
/* Inspect a TMPL, BMDL, ACTR, SCEN or BKGD by chunk number in the retained
 * archive. Selection replaces the previous asset. Returns MM_PREVIEW_ADMIT and
 * optionally reports diagnostics. */
int mm_preview_frame_select_asset(struct MMPreviewSession *, MMU32 type, MMU32 number, int preserve_framing,
                                  MMPreviewAdmission *diagnostic);
void mm_preview_frame_clear_asset(struct MMPreviewSession *, int preserve_framing);
/* Borrow the live frame and asset metadata until the session is replaced. */
const struct MMPreviewLiveStatus *mm_preview_frame_asset_status(const struct MMPreviewSession *);
/* Pose the selected template using its admitted action/cel table. Returns MM_PREVIEW_ADMIT. */
int mm_preview_frame_pose_asset(struct MMPreviewSession *, MMU32 action, MMU32 cel);
/* Apply MTRL 0 to a selected text template. Return 1 on success, 0 without
 * a text template, or -1 if the material could not be loaded. */
int mm_preview_frame_text_preview_material(struct MMPreviewSession *);
/* The optional font provider enables caption painting and scrolling. The
 * session copies the services and borrows their context through replacement. */
int mm_preview_frame_caption_fonts(struct MMPreviewSession *, const struct MMCaptionFonts *);
MMU32 mm_preview_frame_presentation_colour(const struct MMPreviewSession *, MMU32 colour);
/* Supply the active display palette and the authored background overlay. */
MMGraphicsMoviePaletteSource mm_preview_frame_movie_palette(const struct MMPreviewSession *);
/* Select a saved SCEN by chunk number, load its actors and background, and
 * seek its first frame. Once selection starts, failure clears the scene and
 * retains the missing-resource key. Returns an MM_PREVIEW_ADMIT status. */
int mm_preview_frame_select_scene(struct MMPreviewSession *, MMU32 number, int preserve_framing);
/* Admit a scene from an effective journal, optionally replacing its background.
 * With no journal, inspect a SCEN chunk or live definition directly.
 * All inputs are borrowed. Diagnostics describe the failed admission when supplied. */
int mm_preview_frame_admit_scene(struct MMPreviewSession *, MMU32 number, int preserve_framing,
                                 const struct MMMovieSceneJournal *, const struct MMTag *background_override,
                                 const struct MMPreviewSessionPresentationHost *, MMPreviewAdmission *diagnostic);
/* Admit an edited document scene using the mounted actor tracks retained
 * by the session. Diagnostics are initialized even if admission cannot start. */
int mm_preview_frame_admit_document_scene(struct MMPreviewSession *, MMU32 number, int preserve_framing,
                                          const struct MMMovieSceneJournal *, const struct MMTag *background_override,
                                          const struct MMPreviewSessionPresentationHost *, MMPreviewAdmission *diagnostic);
/* Share the binding and actor loader with callers that replace individual
 * actors in an admitted scene. The caller takes ownership of the output. */
const MMPreviewActor *mm_preview_frame_file_actor_view(const void *);
int mm_preview_frame_open_scene_actor(struct MMPreviewSession *, MMU32 scene, MMU32 actor,
                                       const struct MMMovieSceneJournal *, MMPreviewActor **);
typedef struct MMPreviewFrameActorDiagnostics
{
    void (*begin)(void *);
    int (*healthy)(void *);
    void (*timeline)(void *, int issue);
} MMPreviewFrameActorDiagnostics;
/* Replace live scene and prop definitions using the scene renderer's actor
 * services. Return MM_PREVIEW_LIVE and report when a deleted virtual scene
 * cleared session state, if cleared is supplied. */
int mm_preview_frame_set_definitions(struct MMPreviewSession *, const struct MMPreviewLiveDefinitions *,
                                     const MMPreviewFrameActorDiagnostics *, int *cleared);
/* Install scene definitions, membership and mounted tracks. Reconcile the live
 * actors at the current frame and remap the optional selection. Diagnostics
 * are optional and receive the session as context. Return 2 when actor timing
 * changes, 1 on success, 0 on decode failure, or -1 on allocation failure. */
int mm_preview_frame_apply_actor_membership(struct MMPreviewSession *, const struct MMMovieSceneJournal *,
                                            const struct MMMovieActorTrackJournal *, MMI32 *selection,
                                            const MMPreviewFrameActorDiagnostics *);
/* Apply the journal pose to one actor or replace it from the journal and the
 * retained mounted tracks. With no actor, replace the scene's document actors.
 * The result is 1 on success, 0 on decode failure, or -1 on allocation failure.
 * If supplied, camera receives the last MM_PREVIEW_CAMERA result, including
 * any recovery seek, or MM_PREVIEW_CAMERA_OK if no selection was needed. */
int mm_preview_frame_edit_movie_actors(struct MMPreviewSession *, MMU32 scene, const MMU32 *actor,
                                       const struct MMMovieSceneJournal *, int replace,
                                       const MMPreviewFrameActorDiagnostics *, int *camera);
/* Evaluate live actors and the authored camera while preserving the host's
 * playback state. Seek also resets the standalone playback clock and audio.
 * Both return an MM_PREVIEW_LIVE status. */
int mm_preview_frame_evaluate(struct MMPreviewSession *, MMI32 frame);
int mm_preview_frame_seek(struct MMPreviewSession *, MMI32 frame);
/* Seek an attached playback scene. Returns an MM_PREVIEW_CURSOR_SEEK result
 * and writes the native evaluation or capture status on failure. */
int mm_preview_frame_seek_cursor(struct MMPreviewSession *, long frame, const struct MMPreviewCursorSeek *, int *detail);
/* Stage the live range and move the opening camera key with its first frame.
 * The caller evaluates the target frame and commits or restores the range. */
int mm_preview_frame_stage_range(struct MMPreviewSession *, MMI32 first, MMI32 last);
struct MMPreviewRangeExtension;
/* Extend an attached file scene and evaluate its new boundary frame. */
int mm_preview_frame_extend_range(struct MMPreviewSession *, int direction, const struct MMPreviewRangeExtension *);
/* Change the displayed camera. A temporary selection retains placement state.
 * Returns an MM_PREVIEW_CAMERA status. */
int mm_preview_frame_select_camera(struct MMPreviewSession *, MMU32 camera, int temporary);
/* Run a synchronous visitor with a temporary camera and then reselect the
 * previous camera. The visitor runs only after a successful selection,
 * may read or render the frame, and must not replace the scene or unwind.
 * Returns the initial MM_PREVIEW_CAMERA status. */
int mm_preview_frame_with_camera(struct MMPreviewSession *, MMU32 camera, void *, void (*visit)(void *));
/* Read the guide without switching the displayed camera or placement.
 * Returns an MM_PREVIEW_CAMERA status and clears out on invalid selection. */
int mm_preview_frame_camera_projection(const struct MMPreviewSession *, MMU32 camera, MMPreviewProjection *out);
/* Apply a staged camera track, recovering the previous view on failure.
 * Returns an MM_PREVIEW_LIVE status. */
int mm_preview_frame_apply_camera_edits(struct MMPreviewSession *, const MMPreviewLiveCameraEdits *);
/* Restore an attached file scene's range and camera track in one operation.
 * Returns an MM_PREVIEW_LIVE status. */
int mm_preview_frame_restore_scene_view(struct MMPreviewSession *, const struct MMMovieSceneRange *,
                                        const struct MMMovieCameraJournal *);
/* Author a camera at the current frame of the selected saved scene. */
int mm_preview_frame_set_camera(struct MMPreviewSession *, MMU32 camera);
/* Set the selected scene's bounds, retaining the original frames and any
 * explicit cuts. The opening camera follows the first frame. */
int mm_preview_frame_set_scene_range(struct MMPreviewSession *, MMI32 first, MMI32 last);
/* Read the current document order. Scene indices are zero-based. A move
 * inserts at the boundary in the old order, so count moves to the end. */
int mm_preview_frame_scene_count(struct MMPreviewSession *, MMU32 *count);
int mm_preview_frame_scene_at(struct MMPreviewSession *, MMU32 index, MMMovieSessionScene *);
int mm_preview_frame_insert_scene(struct MMPreviewSession *, MMU32 before, const MMTag *background, MMU32 *number);
int mm_preview_frame_remove_scene(struct MMPreviewSession *, MMU32 index);
int mm_preview_frame_move_scene(struct MMPreviewSession *, MMU32 from, MMU32 before);
/* Move a saved actor by a world-space delta and optionally replace its
 * rotation and scale overlay. Both changes form one scene history entry. */
int mm_preview_frame_place_actor(struct MMPreviewSession *, MMU32 index, const float delta[3],
                                 const MMPreviewActorShape *);
/* Apply a live placement for preview. Move relative to the current position,
 * or apply an absolute offset from the authored origin, and update the orbit
 * anchor. Return 1 on success, 0 on rejection or a negative renderer status. */
int mm_preview_frame_move_actor(struct MMPreviewSession *, MMI32 object, const float value[3], int absolute,
                                void (*diagnostic)(void *, int issue));
enum { MM_PREVIEW_FRAME_SHAPE_NO_OBJECT = -3 };
/* Apply a live shape and update orbit framing. Return an MMPreviewShapeResult,
 * MM_PREVIEW_FRAME_SHAPE_NO_OBJECT, or a negative renderer status. */
int mm_preview_frame_set_actor_shape(struct MMPreviewSession *, MMI32 object, const MMPreviewActorShape *,
                                     void (*diagnostic)(void *, int issue));
/* Read the live shape and optional rotation matrices, or read the posed
 * track cursor. Both return 1 on success and 0 when the state is unavailable.
 * Track pose retains the evaluated prefix if scale recovery fails. */
int mm_preview_frame_actor_shape(struct MMPreviewSession *, MMI32 object, MMPreviewActorShape *, float left[9],
                                 float right[9], void (*diagnostic)(void *, int issue));
int mm_preview_frame_actor_track_pose(struct MMPreviewSession *, MMI32 object, MMPreviewTrackPose *,
                                      void (*diagnostic)(void *, int issue));
/* Replay absolute positions and shapes for a worker frame. The batch is
 * validated before applying any live actor effects. Returns MM_MOVIE_REPLAY. */
int mm_preview_frame_replay_placements(struct MMPreviewSession *, const struct MMMovieActorPlacement *, size_t count);
/* Commit an action, recorded route or position tweak at the current frame.
 * The request and its point reader are borrowed for this call. */
int mm_preview_frame_edit_actor_animation(struct MMPreviewSession *, MMU32 index, const struct MMActorAnimation *);
typedef struct MMPreviewTrackDraftArchive
{
    const char *path;
    const struct MMPrivateArchiveProfile *profile;
    MMU32 creator;
} MMPreviewTrackDraftArchive;
/* Evaluate a private edit and save its track to the borrowed UTF-8 archive
 * path. All inputs and callbacks are synchronous. The animation range is
 * published after a successful write. Animation and costume return 1, 0 on
 * failure, or a negative actor-edit status. Reframe returns MM_SCENE_REFRAME. */
int mm_preview_frame_write_actor_animation(struct MMPreviewSession *, MMU32 index, const struct MMActorAnimation *,
                                           const MMPreviewTrackDraftArchive *, struct MMActorAnimationRange *,
                                           void (*diagnostic)(void *, int issue));
int mm_preview_frame_write_actor_costumes(struct MMPreviewSession *, MMU32 index, const MMPreviewCostumeEdits *,
                                          const MMPreviewTrackDraftArchive *, int with_route,
                                          void (*diagnostic)(void *, int issue));
int mm_preview_frame_write_reframed_actor(struct MMPreviewSession *, MMU32 index, const struct MMSceneReframeTransform *,
                                          const MMPreviewTrackDraftArchive *, void (*diagnostic)(void *, int issue));
/* Author an action at the committed frame, optionally freezing the selected cel. */
int mm_preview_frame_set_actor_action(struct MMPreviewSession *, MMU32 index, MMI32 action, MMI32 cel, int freeze);
/* The live action catalogue uses authored order. A missing actor or template
 * returns -1 from the count query. The visitor borrows counted UTF-8 for the
 * duration of each call and must preserve the session. Pass the archive's
 * native name width (1 or 2 bytes). Visiting returns 1 on success, 0 on
 * rejection or -1 for bad text. */
typedef int MMPreviewFrameActionVisit(void *, const char *, size_t, MMI32 cels);
/* Visit the selected template's action rows in authored order, including a
 * loaded prefix after failed admission. NULL names uses the session cache's
 * native codec. Labels include the action number. The visitor borrows UTF-8
 * and returns 1 to continue. Return 1, 0 on rejection, or -1 for bad text. */
int mm_preview_frame_asset_actions(const struct MMPreviewSession *, const struct MMArchiveNameProfile *names,
                                   void *, MMPreviewFrameActionVisit *);
MMI32 mm_preview_frame_actor_action_count(const struct MMPreviewSession *, MMI32 object);
int mm_preview_frame_actor_actions(const struct MMPreviewSession *, MMI32 object, unsigned text_unit, void *,
                                   MMPreviewFrameActionVisit *);
/* A valid actor gets a numbered label when the action has no available name,
 * including an action ID outside the catalogue. Returns the same status as
 * the catalogue visitor and supplies counted UTF-8 on success. */
int mm_preview_frame_actor_action_name(const struct MMPreviewSession *, MMI32 object, MMI32 action,
                                        unsigned text_unit, char name[MM_STRING_UTF8_MAX], size_t *bytes);
/* Read a borrowed native 3D-text descriptor or apply a mounted edit directly
 * to this actor. Mounted edits return 1, 0 on rejection or a renderer error. */
int mm_preview_frame_actor_text(const struct MMPreviewSession *, MMI32 object, MMPreviewActorText *);
/* Decode the counted name into the caller's buffer. The description borrows
 * those bytes on success. Return 0 for a missing or unreadable descriptor,
 * or -1 if UTF-8 output fails. The count excludes any terminator. */
int mm_preview_frame_actor_text_utf8(const struct MMPreviewSession *, MMI32 object, char *utf8, size_t capacity,
                                     struct MMMovieTextDescription *);
int mm_preview_frame_actor_event_track(struct MMPreviewSession *, MMI32 object, MMI32 source,
                                       void (*diagnostic)(void *, int issue));
int mm_preview_frame_actor_text_template(struct MMPreviewSession *, MMI32 object, MMI32 source, MMU32 number,
                                         void (*diagnostic)(void *, int issue));
int mm_preview_frame_actor_text_material(struct MMPreviewSession *, MMI32 object, MMI32 source, MMU32 number,
                                         void (*diagnostic)(void *, int issue));
typedef struct MMPreviewFrameTimelineOutput
{
    void *context;
    void (*reset)(void *);
    int (*marker)(void *, const struct MMPreviewMarker *);
    int (*span)(void *, const struct MMPreviewSpan *);
    void (*extend)(void *, MMWide end);
    int (*fault)(void *);
} MMPreviewFrameTimelineOutput;
enum { MM_PREVIEW_FRAME_TIMELINE_NO_OBJECT = -3 };
/* Replay the actor's cloned track over the live scene range. The required
 * output functions are synchronous and may read the session. They must
 * preserve it and must not throw. Return 1 on success, 0 on evaluation failure,
 * -1/-2 on output errors, or MM_PREVIEW_FRAME_TIMELINE_NO_OBJECT for a missing actor. */
int mm_preview_frame_actor_timeline(struct MMPreviewSession *, MMI32 object, const MMPreviewFrameTimelineOutput *,
                                    void (*diagnostic)(void *, int issue));
/* Read the actor's available body-set choices and their selection at the current frame. */
int mm_preview_frame_actor_costumes(const struct MMPreviewSession *, MMU32 index, void *, MMPreviewCostumeVisit *);
/* Check one available choice per part and return only changed choices. The
 * output array must have room for count entries. */
int mm_preview_frame_prepare_actor_costumes(const struct MMPreviewSession *, MMU32 index,
                                           const MMPreviewCostumeChoice *, size_t count,
                                           MMPreviewCostumeChoice *, size_t *changed);
/* Commit the requested clothing and accessories as one history entry. */
int mm_preview_frame_edit_actor_costumes(struct MMPreviewSession *, MMU32 index,
                                        const MMPreviewCostumeChoice *, size_t count);
/* Place a retail template at the committed frame. Return the document actor
 * index on success when index is supplied. The name is UTF-8. */
int mm_preview_frame_add_actor(struct MMPreviewSession *, MMU32 template_number, const char *name,
                               const float point[3], MMU32 *index);
typedef struct MMPreviewTextActorEdit
{
    const char *utf8;
    MMI32 shape;
    const MMTag *font, *material;
    const struct MMMaterialAppearance *appearance;
} MMPreviewTextActorEdit;
/* Add text with a retail font. Replacing existing text can keep its font by
 * supplying NULL. An optional material selects a preset before applying any
 * supplied appearance changes. */
int mm_preview_frame_add_text_actor(struct MMPreviewSession *, const MMPreviewTextActorEdit *,
                                    const float point[3], MMU32 *index);
int mm_preview_frame_replace_actor_text(struct MMPreviewSession *, MMU32 index, const MMPreviewTextActorEdit *);
/* Remove the actor's membership from the selected scene for its whole span. */
int mm_preview_frame_remove_actor(struct MMPreviewSession *, MMU32 index);
/* Undo or redo the latest available scene edit. These edit and history
 * operations return 1 for success, 0 for rejection or -1 on allocation failure. */
int mm_preview_frame_scene_history(struct MMPreviewSession *, int redo);
/* Compatibility entry point for the scene edit history. */
int mm_preview_frame_camera_history(struct MMPreviewSession *, int redo);
/* Save a complete movie at a new UTF-8 path with the current authored edits.
 * Returns an MM_NATIVE_ARCHIVE_SAVE status. */
int mm_preview_frame_save_as(const struct MMPreviewSession *, const char *destination);
/* Select a scene by its zero-based order under the saved movie root. Returns
 * an MM_PREVIEW_ADMIT status and commits the scene's first frame on success. */
int mm_preview_frame_playback_select(struct MMPreviewSession *, MMI32 scene);
/* Optional synchronous audio services. The session copies the binding and
 * borrows its context through replacement until unbound or disposed. */
void mm_preview_frame_playback_audio(struct MMPreviewSession *, const struct MMPreviewPlaybackAudio *);
/* Poll original-rate playback from the committed frame of a rooted movie.
 * Each update commits at most one frame. Authored waits and transition timing
 * use the shared clock. A seek, selection or explicit loop request rearms
 * playback after its end. Returns 1, 0 on effect failure,
 * MM_POLLED_MOVIE_INVALID or MM_PREVIEW_PLAYBACK_MEMORY. */
int mm_preview_frame_playback_update(struct MMPreviewSession *, int playing, int loop_scene, double elapsed_ms,
                                     int click, MMPolledMovieResult *);
/* Use the session's background resolution and camera selection with BRender. */
int mm_preview_frame_background(struct MMPreviewSession *, const struct MMTag *, int replace);
/* Admit a saved ACTR from the active movie into the C session's live scene.
 * Supports resource-backed TMPL actors. On success, index identifies the
 * session-owned actor. Failure leaves the existing actors and index intact.
 * Return 1 for success, 0 for a missing or unusable actor, -1 for allocation failure. */
int mm_preview_frame_load_actor(struct MMPreviewSession *, MMU32 number, MMU32 *index);
/* Replay one adopted actor through its saved path, events and template. */
int mm_preview_frame_seek_actor(struct MMPreviewSession *, MMU32 index, MMI32 frame);

/* Callbacks are synchronous, non-reentrant and report failures without
 * unwinding. A view requesting a rasterizer requires all raster callbacks. */
typedef struct MMPreviewFrameHost
{
    void *context;
    void (*begin)(void *);
    int (*healthy)(void *);
    int (*raster_begin)(void *, const MMPreviewProjection *, const unsigned char *, int opaque, MMU32, MMU32);
    void (*triangle)(void *, const struct BrRasterTriangle *);
    int (*raster_end)(void *, const MMPreviewBuffer *);
    const unsigned char *(*raster_rgba)(void *);
    /* The host composites its captions and presents the finished frame. */
    int defer_presentation;
} MMPreviewFrameHost;

typedef struct MMPreviewFrameOutput
{
    const MMPreviewFrameHost *host;
    void *context;
    void (*begin)(void *);
    int (*pixels)(void *, MMU32 width, MMU32 height, int depth, unsigned char **rgba, float **distances);
    unsigned char *(*indices)(void *, MMU32 width, MMU32 height);
} MMPreviewFrameOutput;

/* Initialize to zero. The frame owns its planes until clear or replacement. */
typedef struct MMPreviewOwnedFrame
{
    MMPreviewImage image;
    unsigned char *indices;
} MMPreviewOwnedFrame;

typedef struct MMPreviewFrameLights
{
    const MMPreviewLightValues *values;
    size_t count;
} MMPreviewFrameLights;

typedef struct MMPreviewFrameOptions
{
    MMI32 only_object;
    const float *object_corners;
    int object_corners_valid;
    MMI32 isolated_object;
    const float *isolated_bounds;
    int crop;
    int *content_rect;
    const MMPreviewFrameLights *lights;
} MMPreviewFrameOptions;

/* Frame operations borrow an initialized session on its renderer thread.
 * An authored playback view composites the transition into RGBA after captions.
 * Depth, projection and any requested index plane describe the incoming scene. */
int mm_preview_frame_render(struct MMPreviewSession *, const MMPreviewView *, const MMPreviewFrameOptions *,
                            MMPreviewImage *, const MMPreviewFrameOutput *);

typedef struct MMPreviewIsolatedFrame
{
    const MMPreviewView *view;
    const MMPreviewFrameOptions *options;
    MMPreviewImage *image;
    const MMPreviewFrameOutput *output;
    int render_status;
} MMPreviewIsolatedFrame;
enum { MM_PREVIEW_ISOLATED_NO_ACTOR = -1 };
/* Frame an on-stage actor with the requested action cel or costume.
 * Temporarily apply the pose and restore it before returning. The frame
 * borrows its inputs and sets render_status to MM_PREVIEW_OK when no frame
 * was rendered. Return MM_PREVIEW_ACTION or MM_PREVIEW_COSTUME, or
 * MM_PREVIEW_ISOLATED_NO_ACTOR. An optional clip requires clip_valid. */
int mm_preview_frame_render_actor_action(struct MMPreviewSession *, MMI32 object, MMI32 action, MMI32 cel,
                                         float clip[24], int *clip_valid, MMPreviewIsolatedFrame *,
                                         void (*diagnostic)(void *, int issue));
int mm_preview_frame_render_actor_costumes(struct MMPreviewSession *, MMI32 object, MMI32 set,
                                           const MMPreviewCostumeEdits *, MMPreviewIsolatedFrame *,
                                           void (*diagnostic)(void *, int issue));

typedef struct MMPreviewOwnedIsolatedFrame
{
    MMPreviewOwnedFrame *frame;
    const MMPreviewView *view;
    const MMPreviewFrameHost *host;
    void (*diagnostic)(void *, int issue);
    int render_status;
    int content_rect[4];
} MMPreviewOwnedIsolatedFrame;

/* Owned-frame variants of the isolated renders. The previous image is
 * released on entry. A successful body-part preview also supplies its crop. */
int mm_preview_frame_render_owned_action(struct MMPreviewSession *, MMI32 object, MMI32 action, MMI32 cel,
                                         float clip[24], int *clip_valid, MMPreviewOwnedIsolatedFrame *);
int mm_preview_frame_render_owned_costumes(struct MMPreviewSession *, MMI32 object, MMI32 set,
                                           const MMPreviewCostumeEdits *, MMPreviewOwnedIsolatedFrame *);

void mm_preview_owned_frame_clear(MMPreviewOwnedFrame *);
/* On allocation failure the current frame remains available. */
int mm_preview_owned_frame_allocate(MMPreviewOwnedFrame *, MMU32 width, MMU32 height, int depth);
/* Downsamples in place and drops the indexed plane on success. */
int mm_preview_owned_frame_reduce(MMPreviewOwnedFrame *, MMU32 width, MMU32 height, MMU32 scale);
/* Replaces the current frame. On render failure the frame is empty. */
int mm_preview_frame_render_owned(struct MMPreviewSession *, const MMPreviewView *, MMPreviewOwnedFrame *,
                                  int include_indices, const MMPreviewFrameHost *);
int mm_preview_frame_render_owned_lights(struct MMPreviewSession *, const MMPreviewView *, MMPreviewOwnedFrame *,
                                         const MMPreviewFrameLights *, const MMPreviewFrameHost *);
/* Read a saved scene thumbnail as RGBA. Missing or virtual scenes can
 * succeed with an empty frame. Returns an MM_SCENE_THUMBNAIL status. */
int mm_preview_frame_scene_thumbnail(const struct MMPreviewSession *, MMU32 type, MMU32 number,
                                     MMPreviewOwnedFrame *, void (*begin)(void));
int mm_preview_frame_present_movie(struct MMPreviewSession *, MMPreviewImage *, const unsigned char *indices);
/* Composite the active caption scene, including an optional editor draft.
 * NULL fonts use the session's binding. Returns a caption layout status. */
int mm_preview_frame_paint_captions(struct MMPreviewSession *, MMPreviewImage *, int authored,
                                    const MMU32 *hidden, int edit_draft, const struct MMCaptionFonts *);
typedef struct MMPreviewFrameBounds
{
    int valid;
    float corners[24];
    MMU32 colour;
} MMPreviewFrameBounds;
/* Read evaluated bounds and the normal selection colour in the active
 * palette. Off-stage objects return 1 with an empty box; a missing object
 * returns 0. The query does not change the frame or orbit. */
int mm_preview_frame_actor_bounds(const struct MMPreviewSession *, MMI32 object, MMPreviewFrameBounds *);
int mm_preview_frame_pick(const struct MMPreviewSession *, const MMPreviewProjection *, int authored,
                          int output_resolution, MMU32 width, MMU32 height, MMI32 x, MMI32 y, MMI32 *object,
                          float *distance, void *context, int (*healthy)(void *));
int mm_preview_frame_match_camera(struct MMPreviewSession *, float aspect, MMPreviewCameraPose *);
int mm_preview_frame_pan(struct MMPreviewSession *, const MMPreviewView *, float right, float up);
int mm_preview_frame_placement(const struct MMPreviewSession *, float point[3]);
int mm_preview_frame_next_placement(struct MMPreviewSession *, float point[3]);
void mm_preview_frame_reuse_placement(struct MMPreviewSession *);

#ifdef __cplusplus
}
#endif
#endif
