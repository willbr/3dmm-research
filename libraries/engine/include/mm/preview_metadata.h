/* Preview metadata replay and presentation cue traversal. */
#ifndef MM_ENGINE_PREVIEW_METADATA_H
#define MM_ENGINE_PREVIEW_METADATA_H
#include "preview_actor.h"
#include "actor_track.h"
#include "collections.h"
#include "wide.h"
#ifdef __cplusplus
extern "C"
{
#endif
    enum
    {
        MM_PREVIEW_MARK_ENTRANCE,
        MM_PREVIEW_MARK_EXIT,
        MM_PREVIEW_MARK_ACTION,
        MM_PREVIEW_MARK_ROTATION,
        MM_PREVIEW_MARK_SCALE,
        MM_PREVIEW_MARK_STRETCH,
        MM_PREVIEW_MARK_MOVE,
        MM_PREVIEW_MARK_PATH,
        MM_PREVIEW_MARK_COSTUME,
        MM_PREVIEW_MARK_STEP,
        MM_PREVIEW_MARK_FREEZE
    };
    typedef struct MMPreviewMarker
    {
        MMI32 frame, kind, values[4];
        MMU32 number;
    } MMPreviewMarker;
    typedef struct MMPreviewSpan
    {
        MMWide first, end;
        MMI32 action;
        int frozen;
    } MMPreviewSpan;
    typedef struct MMPreviewTimelineServices
    {
        void *context;
        MMActorTimelineServices timeline;
        const MMTagServices *tags;
        const MMActorEffectRenderer *renderer;
        void (*reset)(void *);
        /* Alternate effect for caller-supplied metadata evaluators. */
        int (*apply)(void *, MMActorState *, const MMActorTrack *, MMI32 index);
        int (*marker)(void *, const MMPreviewMarker *), (*span)(void *, const MMPreviewSpan *);
        void (*extend)(void *, MMWide end);
        int (*fault)(void *);
    } MMPreviewTimelineServices;
    typedef struct MMPreviewCue
    {
        MMI32 frame, source, actor, style, volume, motion_cel;
        MMU32 type, number, scene_type, scene_number, child;
        int actor_sound, loop, queue, silent, motion;
    } MMPreviewCue;
    void mm_preview_actor_cue(MMPreviewCue *, const MMActorSound *, MMI32 frame, MMI32 actor, MMI32 local_source);
    struct MMMovieSceneEvent;
    /* Decode one authored sound event and emit its tags in queue order. */
    int mm_preview_scene_sound_event(const struct MMMovieSceneEvent *, void *, int (*)(void *, const MMPreviewCue *));
    /* Dispatch an authored pause or sound event. Other events leave the sink untouched. */
    int mm_preview_presentation_sound_event(const struct MMMovieSceneEvent *, void *,
                                            int (*pause)(void *, MMI32, MMI32, MMI32),
                                            int (*cue)(void *, const MMPreviewCue *));
    struct MMMovieSessionGraph;
    typedef struct MMPreviewActorEventEdits
    {
        const void *context;
        /* Borrow the replacement events for this scene link, or use the saved track on NULL. */
        const MMActorEventTable *(*find)(const void *, MMU32 scene, MMU32 actor);
        int (*actor_in_scene)(const void *, MMU32 scene, MMU32 actor);
    } MMPreviewActorEventEdits;
    int mm_preview_actor_track_cues(const MMActorEventTable *, MMI32 actor, MMI32 local_source, void *,
                                    int (*emit)(void *, const MMPreviewCue *));
    typedef struct MMPreviewPresentationServices
    {
        void *context;
        void (*reset)(void *), (*transition)(void *, MMI32);
        int (*caption)(void *, MMU32);
        int (*pause)(void *, MMI32 frame, MMI32 kind, MMI32 milliseconds);
        int (*cue)(void *, const MMPreviewCue *);
        const MMPreviewActorEventEdits *actor_events;
    } MMPreviewPresentationServices;
    typedef struct MMPreviewCueOrder
    {
        void *context;
        MMU32 count;
        const MMStorageAllocator *allocator;
        void (*get)(void *, MMU32, MMPreviewCue *);
        void (*put)(void *, MMU32, const MMPreviewCue *);
    } MMPreviewCueOrder;
    /* Synchronous borrowed services never throw; effects return 1/0, -1 allocation,
     * -2 other exception. Completed output prefixes survive failure. C always releases
     * private track/group owners, including exceptions. Metadata replay never mutates
     * the live actor; shared evaluators mutate only the clone's event frame caches.
     * The replay budget is last-actor_first <=100000. Marker budget is checked before
     * classification, including ignored sound rows once 100000 markers exist. Span
     * ends use two-word integers so INT32_MAX+1 remains representable. Label/font and
     * numeric display formatting are typed output services. Cue sorting sets scene
     * identity first, is stable by frame then scene-before-actor, and falls back to
     * allocation-free stable merging after scratch failure. Getters cannot mutate/reenter.
     * Presentation reads the borrowed live graph using the movie's validated
     * scene and actor readers. Output callbacks must not mutate the graph. */
    int mm_preview_actor_timeline(const MMPreviewActor *, const MMActorTrack *, MMI32 first, MMI32 last,
                                  const MMPreviewTimelineServices *);
    int mm_preview_presentation(const struct MMMovieSessionGraph *, MMU32 scene, int sound_sheet, int include_captions,
                                const MMPreviewPresentationServices *);
    int mm_preview_presentation_frames(const struct MMMovieSessionGraph *, MMU32 scene, int sound_sheet, int include_captions,
        const struct MMMovieSessionGraph *frames, MMU32 group, const MMPreviewPresentationServices *);
    int mm_preview_frame_sounds(const struct MMMovieSessionGraph *, MMU32 number, int detached,
                                void *, int (*emit)(void *, const MMPreviewCue *));
    void mm_preview_cues_sort(MMU32 scene_type, MMU32 scene_number, const MMPreviewCueOrder *);
#ifdef __cplusplus
}
#endif
#endif
