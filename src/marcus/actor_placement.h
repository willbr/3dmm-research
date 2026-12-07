#ifndef MARCUS_ACTOR_PLACEMENT_H
#define MARCUS_ACTOR_PLACEMENT_H

#include "player.h"
#include "mm/movie_scene_journal.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MarcusAnimationCache;
struct MMPreviewFrameActorDiagnostics;
struct MMPreviewObjectRows;
struct MMPreviewSession;

typedef struct MarcusActorPlacement
{
    struct MMPreviewSession *session;
    struct MMPreviewObjectRows *objects;
    MMMoviePlacementDrafts *drafts;
    const struct MMPreviewFrameActorDiagnostics *diagnostics;
    MMU32 scene;
} MarcusActorPlacement;

/* The host stages a writable pose journal and undo record together, then
 * publishes both after the live change succeeds. Callbacks must not unwind. */
typedef struct MarcusActorPlacementHost
{
    void *context;
    MMMoviePoseJournal *(*prepare)(void *, MMU32 actor);
    void (*publish)(void *);
} MarcusActorPlacementHost;

typedef enum MarcusActorPlacementEffect
{
    MARCUS_PLACEMENT_NONE,
    MARCUS_PLACEMENT_MOVE,
    MARCUS_PLACEMENT_OFFSET,
    MARCUS_PLACEMENT_READ_SHAPE,
    MARCUS_PLACEMENT_WRITE_SHAPE
} MarcusActorPlacementEffect;

typedef struct MarcusActorPlacementResult
{
    MarcusActorPlacementEffect effect;
    int detail;
    int status;
} MarcusActorPlacementResult;

/* A null host previews the change. A supplied host commits it. */
MarcusActorPlacementResult marcus_actor_position(const MarcusActorPlacement *, MMI32 object, const float position[3],
                                                 const MarcusActorPlacementHost *);
MarcusActorPlacementResult marcus_actor_shape_edit(const MarcusActorPlacement *, MMI32 object,
                                                   const MarcusObjectShape *, const MarcusActorPlacementHost *);
MarcusActorPlacementResult marcus_actor_placement_cancel(const MarcusActorPlacement *);
int marcus_actor_shape_read(struct MMPreviewSession *, MMI32 object, MarcusObjectShape *, float left[9], float right[9],
                            const struct MMPreviewFrameActorDiagnostics *);

typedef struct MarcusActorReplayResult
{
    int frame;
    int camera;
    int objects;
} MarcusActorReplayResult;

/* A null actor replays the whole scene. Publish the rows and invalidate the
 * dependent caches only after frame replay and row capture succeed. */
MarcusActorReplayResult marcus_actor_replay(const MarcusActorPlacement *, const MMU32 *actor,
                                          const MMMovieSceneJournal *, int replace, struct MarcusAnimationCache *);

#ifdef __cplusplus
}
#endif
#endif
