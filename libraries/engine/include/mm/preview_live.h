/* Live Preview definitions, actor ownership and timeline control. */
#ifndef MM_ENGINE_PREVIEW_LIVE_H
#define MM_ENGINE_PREVIEW_LIVE_H
#include "collections.h"
#include "movie_frame.h"
#include "wide.h"
#ifdef __cplusplus
extern "C"
{
#endif
    typedef struct MMPreviewLiveScene
    {
        MMU32 number, background;
        MMI32 source;
    } MMPreviewLiveScene;
    typedef struct MMPreviewLiveProp
    {
        MMU32 scene, number, template_number;
        MMI32 source, actor_id, first, last;
        float point[3];
    } MMPreviewLiveProp;
    typedef struct MMPreviewLiveCamera
    {
        MMI32 frame;
        MMU32 camera;
    } MMPreviewLiveCamera;
    typedef struct MMPreviewLiveAction
    {
        MMU32 cels, chunk_number;
        int has_chunk;
    } MMPreviewLiveAction;
    typedef int MMPreviewActionPublish(void *, MMU32 action, const MMPreviewLiveAction *);
    typedef struct MMPreviewLiveArray
    {
        MMCollectionStorage storage;
        MMU32 width, count;
    } MMPreviewLiveArray;
    typedef struct MMPreviewLiveStatus
    {
        int ready, scene, timeline, background, prop;
        MMU32 asset_type, asset_number, camera_count, current_camera, reported_actors;
        MMU32 parts, triangles;
        MMI32 first, last, frame;
    } MMPreviewLiveStatus;
    struct MMPreviewActor;
    struct MMBackgroundPreviewOwner;
    struct MMBackgroundPreviewServices;
    struct MMMovieSessionGraph;
    struct MMBodyOwner;
    struct MMModelOwner;
    struct MMTemplateOwner;
    typedef const struct MMPreviewActor *MMPreviewActorView(const void *);
    struct MMPreviewCue;
    typedef int MMPreviewFrameCueVisitor(void *, const struct MMPreviewCue *);
    typedef struct MMPreviewAssets
    {
        struct MMBackgroundPreviewOwner *background;
        struct MMBodyOwner *body;
        struct MMTemplateOwner *tmpl;
        struct MMModelOwner *model;
    } MMPreviewAssets;
    typedef struct MMPreviewLive
    {
        MMPreviewLiveArray scenes, props, actors, cameras, original_cameras, actions;
        MMPreviewLiveStatus status;
        MMPreviewAssets assets;
        MMPreviewActorView *actor_view;
        MMU32 (*model_faces)(const void *);
        MMMovieLiveFrame publication;
        MMWide draw_clock;
        MMU32 original_actors, initial_camera;
        MMI32 original_first, original_last;
        int virtual_scene;
    } MMPreviewLive;
    typedef struct MMPreviewLiveDefinitions
    {
        void *context;
        MMU32 scene_count, prop_count;
        void (*scene)(void *, MMU32, MMPreviewLiveScene *);
        void (*prop)(void *, MMU32, MMPreviewLiveProp *);
    } MMPreviewLiveDefinitions;
    typedef struct MMPreviewLiveCameraEdits
    {
        void *context;
        MMU32 count;
        void (*get)(void *, MMU32, MMPreviewLiveCamera *);
    } MMPreviewLiveCameraEdits;
    struct MMCaptionPresentation;
    typedef struct MMPreviewLiveServices
    {
        void *context;
        struct MMMovieSession *movie;
        void *(*actor_new)(void *);
        int (*actor_create)(void *, void *, const MMPreviewLiveProp *);
        int (*actor_seek)(void *, void *, MMI32);
        MMU32 (*actor_number)(void *, void *);
        void (*actor_release)(void *, void *);
        int (*camera)(void *, MMU32);
        void (*begin_seek)(void *);
        int (*healthy)(void *);
        void (*publish)(void *, const MMPreviewLive *), (*stats)(void *), (*clear_asset)(void *);
        /* Borrowed for observing the frame after a successful seek. */
        struct MMCaptionPresentation *captions;
    } MMPreviewLiveServices;
    /* A camera effect can distinguish an out-of-range camera from a read failure. */
    enum { MM_PREVIEW_CAMERA_EFFECT_INVALID = -3 };
    enum
    {
        MM_PREVIEW_LIVE_OK,
        MM_PREVIEW_LIVE_MEMORY,
        MM_PREVIEW_LIVE_CREATE,
        MM_PREVIEW_LIVE_FRAME,
        MM_PREVIEW_LIVE_SEEK,
        MM_PREVIEW_LIVE_CAMERA,
        MM_PREVIEW_LIVE_RANGE,
        MM_PREVIEW_LIVE_SCENE,
        MM_PREVIEW_LIVE_CAMERA_INDEX,
        MM_PREVIEW_LIVE_EXCEPTION,
        MM_PREVIEW_LIVE_SEEK_MEMORY,
        MM_PREVIEW_LIVE_BACKGROUND,
        MM_PREVIEW_LIVE_BACKGROUND_MISSING
    };
    /* Unique C owner, never copied. Services are synchronous, non-reentrant and
     * never throw; effects return 1, 0, -1 (allocation exception), -2 (other exception).
     * actor_new returns NULL on allocation failure. The owner releases actors in
     * forward order. Adopting transfers ownership only on success. Borrowed actors
     * and scene records remain valid until mutation/clear. Clear retains definitions
     * and storage capacity while releasing the adopted actors and selected assets.
     * The actor view and model face-count bindings survive clear. clear_asset
     * lets the host clear its presentation after the C live state is cleared.
     * Optional publish and stats callbacks marshal state. The camera callback
     * publishes its own camera index/error and ready.
     * Input getters are immutable and do not alias owner storage. Snapshot
     * preparation failure leaves old records. Assignment publishes scenes before
     * props; allocation failure retains that completed prefix. Ordinary reconciliation
     * failure restores definitions and retains live actors. Exceptions after definition
     * publication retain new definitions, as before. Created/seek effects and clocks
     * are not rolled back. Matching prop numbers retain the existing added prefix;
     * other definition fields do not edit retained actor instances. */
    int mm_preview_live_init(MMPreviewLive *, const MMStorageAllocator *);
    void mm_preview_live_clear(MMPreviewLive *, const MMPreviewLiveServices *);
    void mm_preview_live_dispose(MMPreviewLive *, const MMPreviewLiveServices *);
    void *mm_preview_live_actor(const MMPreviewLive *, MMU32);
    /* Exchange an existing actor with an owned replacement. Return the previous
     * owner, or NULL if the index is invalid and no exchange took place. */
    void *mm_preview_live_exchange_actor(MMPreviewLive *, MMU32, void *replacement);
    /* Insert into or take from the document prefix, leaving preview-only actors
     * behind it. A failed insert preserves ownership and order. */
    struct MMPreviewOrbit;
    typedef int MMPreviewLoadActor(void *, MMU32 number, void **);
    /* Match the ordered document prefix by actor number. Stage missing actors
     * before publishing, retaining supplemental actors and remapping targets.
     * Return 2 for a change, 1 for an identical list, or 0/-1/-2 on failure. */
    int mm_preview_live_reconcile_actors(MMPreviewLive *, const MMU32 *, MMU32 count, struct MMPreviewOrbit *,
                                         MMI32 *target, const MMPreviewLiveServices *, void *, MMPreviewLoadActor *);
    const struct MMPreviewActor *mm_preview_live_actor_view(const MMPreviewLive *, MMU32);
    /* Borrow the frame cues in actor and emission order. A rejected cue stops
     * the visit. The callback must not mutate the live session or unwind. */
    int mm_preview_live_visit_cues(const MMPreviewLive *, void *, MMPreviewFrameCueVisitor *);
    const MMPreviewLiveAction *mm_preview_live_action(const MMPreviewLive *, MMU32);
    /* Publish after staging the action. A failed presentation discards that
     * action and retains the preceding prefix. Allocation failure returns -1. */
    int mm_preview_live_action_add(MMPreviewLive *, const MMPreviewLiveAction *, void *, MMPreviewActionPublish *);
    void mm_preview_live_refresh_geometry(MMPreviewLive *);
    const MMPreviewLiveScene *mm_preview_live_scene(const MMPreviewLive *, MMU32 number);
    int mm_preview_live_adopt(MMPreviewLive *, void *actor);
    int mm_preview_live_camera_add(MMPreviewLive *, MMI32 frame, MMU32 camera);
    int mm_preview_live_seal(MMPreviewLive *);
    /* Install a background with camera zero selected. Replacing a live scene
     * preserves its camera index when possible and clamps to the last camera
     * otherwise. The live record owns the candidate on success and keeps the
     * previous background and camera state on failure. */
    int mm_preview_live_set_background(MMPreviewLive *, const struct MMMovieSessionGraph *, MMU32 number,
                                       const unsigned char palette[1024], const struct MMBackgroundPreviewServices *,
                                       int replace);
    /* Temporary camera inspection preserves the placement cursor. */
    int mm_preview_live_select_camera(MMPreviewLive *, MMU32 camera, int temporary, void *context,
                                      int (*healthy)(void *));
    int mm_preview_live_sync(MMPreviewLive *, const MMPreviewLiveServices *);
    int mm_preview_live_definitions(MMPreviewLive *, const MMPreviewLiveDefinitions *, const MMPreviewLiveServices *);
    int mm_preview_live_range(MMPreviewLive *, MMI32 first, MMI32 last);
    /* Camera edits replace equal-frame cues in input order; last edit wins. MIN_I32
     * denotes the current first frame. Stable sorting retains remaining equal ties;
     * scratch allocation failure uses an allocation-free stable fallback. */
    /* Recovery services preserve the first evaluation error while replaying
     * the previous camera track. */
    int mm_preview_live_cameras(MMPreviewLive *, const MMPreviewLiveCameraEdits *, const MMPreviewLiveServices *,
                                const MMPreviewLiveServices *recovery);
    /* Apply bounds and camera edits together and clamp the requested frame
     * to the resulting range. A failed seek restores the previous bounds. */
    int mm_preview_live_scene_edits(MMPreviewLive *, MMI32 first, MMI32 last, MMI32 frame,
                                    const MMPreviewLiveCameraEdits *, const MMPreviewLiveServices *,
                                    const MMPreviewLiveServices *recovery);
    /* If evaluation fails, roll back the actor owners before seeking the
     * previous frame. The recovery seek leaves the caption stack in place.
     * Preparation failures leave recovery to the caller. */
    int mm_preview_live_scene_edits_with_rollback(MMPreviewLive *, MMI32 first, MMI32 last, MMI32 frame,
                                                  const MMPreviewLiveCameraEdits *, const MMPreviewLiveServices *,
                                                  const MMPreviewLiveServices *recovery, void *context,
                                                  void (*rollback)(void *));
    /* Seek retains completed actor prefixes after failure. Actor read/allocation
     * failure clears ready; camera errors preserve the camera service's ready state.
     * Frame publication and stats occur only after all effects succeed. */
    int mm_preview_live_seek(MMPreviewLive *, MMI32 frame, const MMPreviewLiveServices *);
#ifdef __cplusplus
}
#endif
#endif
