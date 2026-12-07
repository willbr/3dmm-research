#include "actor_placement.h"
#include "animation_timeline.h"
#include "mm/preview_frame.h"
#include "mm/preview_objects.h"
#include "mm/preview_session.h"
#include <string.h>

typedef struct Placement
{
    const MarcusActorPlacement *live;
    const MarcusActorPlacementHost *host;
    MarcusActorPlacementResult *result;
    MMU32 actor;
} Placement;

static const MMPreviewActorInfo *object_row(const MMPreviewObjectRows *rows, MMI32 object)
{
    if (object < 0 || (MMU32)object >= rows->count)
        return NULL;
    return mm_preview_object_rows_data(rows) + object;
}

static int read_position(void *context, MMI32 object, float position[3])
{
    const Placement *placement = context;
    const MMPreviewActorInfo *row = object_row(placement->live->objects, object);
    if (!row)
        return 0;
    mm_preview_object_position(row, position);
    return 1;
}

static int apply_position(void *context, MMI32 object, const float value[3], int absolute, float position[3])
{
    const Placement *placement = context;
    const MarcusActorPlacement *live = placement->live;
    MMPreviewActorInfo updated;
    placement->result->effect = absolute ? MARCUS_PLACEMENT_OFFSET : MARCUS_PLACEMENT_MOVE;
    placement->result->detail = mm_preview_frame_move_actor(live->session, object, value, absolute,
                                                           live->diagnostics->timeline);
    if (placement->result->detail <= 0 || !mm_preview_object_at(&live->session->live, object, &updated) ||
        !mm_preview_object_rows_replace(live->objects, object, &updated))
        return 0;
    if (position)
        mm_preview_object_position(&updated, position);
    return 1;
}

static int apply_shape(void *context, MMI32 object, const MMPreviewActorShape *shape)
{
    const Placement *placement = context;
    const MarcusActorPlacement *live = placement->live;
    placement->result->effect = MARCUS_PLACEMENT_WRITE_SHAPE;
    placement->result->detail = mm_preview_frame_set_actor_shape(live->session, object, shape, live->diagnostics->timeline);
    return placement->result->detail == MM_PREVIEW_SHAPE_OK;
}

static void invalidate_frame(void *context)
{
    const Placement *placement = context;
    mm_graphics_movie_frames_invalidate(&placement->live->session->playback.presentation.frames);
}

static MMMoviePoseJournal *prepare_commit(void *context)
{
    const Placement *placement = context;
    return placement->host->prepare(placement->host->context, placement->actor);
}

static void publish_commit(void *context, int moved)
{
    const Placement *placement = context;
    placement->host->publish(placement->host->context);
    if (moved)
        mm_preview_frame_reuse_placement(placement->live->session);
}

static MMMoviePlacementServices bind_placement(Placement *placement, const MarcusActorPlacement *live,
                                               const MarcusActorPlacementHost *host, MarcusActorPlacementResult *result)
{
    MMMoviePlacementServices services = {NULL, read_position, apply_position, apply_shape,
                                         invalidate_frame, prepare_commit, publish_commit};
    placement->live = live;
    placement->host = host;
    placement->result = result;
    placement->actor = 0;
    services.context = placement;
    return services;
}

MarcusActorPlacementResult marcus_actor_position(const MarcusActorPlacement *live, MMI32 object,
                                                 const float requested[3], const MarcusActorPlacementHost *host)
{
    MarcusActorPlacementResult result = {MARCUS_PLACEMENT_NONE, 0, MM_MOVIE_PLACEMENT_FAILED};
    Placement placement;
    const MMMoviePlacementServices services = bind_placement(&placement, live, host, &result);
    const MMPreviewActorInfo *row = object_row(live->objects, object);
    float current[3];
    if (!row || !row->visible || !mm_movie_placement_valid_position(requested))
    {
        result.effect = MARCUS_PLACEMENT_MOVE;
        return result;
    }
    placement.actor = row->number;
    mm_preview_object_position(row, current);
    result.status = host ? mm_movie_placement_commit_position(live->drafts, object, live->scene, placement.actor,
                                                             current, requested, &services) :
                           mm_movie_placement_preview_position(live->drafts, object, current, requested, &services);
    return result;
}

MarcusActorPlacementResult marcus_actor_shape_edit(const MarcusActorPlacement *live, MMI32 object,
                                                   const MarcusObjectShape *requested, const MarcusActorPlacementHost *host)
{
    MarcusActorPlacementResult result = {MARCUS_PLACEMENT_NONE, 0, MM_MOVIE_PLACEMENT_FAILED};
    Placement placement;
    const MMMoviePlacementServices services = bind_placement(&placement, live, host, &result);
    const MMPreviewActorInfo *row = object_row(live->objects, object);
    MMPreviewActorShape current, desired;
    if (!requested || !row || !row->visible)
        return result;
    result.effect = MARCUS_PLACEMENT_READ_SHAPE;
    result.detail = mm_preview_frame_actor_shape(live->session, object, &current, NULL, NULL, live->diagnostics->timeline);
    if (!result.detail)
        return result;
    memcpy(desired.rotation, requested->rotation, sizeof(desired.rotation));
    memcpy(desired.scale, requested->scale, sizeof(desired.scale));
    placement.actor = row->number;
    result.status = host ? mm_movie_placement_commit_shape(live->drafts, object, live->scene, placement.actor,
                                                          &current, &desired, &services) :
                           mm_movie_placement_preview_shape(live->drafts, object, &current, &desired, &services);
    return result;
}

MarcusActorPlacementResult marcus_actor_placement_cancel(const MarcusActorPlacement *live)
{
    MarcusActorPlacementResult result = {MARCUS_PLACEMENT_NONE, 0, MM_MOVIE_PLACEMENT_FAILED};
    Placement placement;
    const MMMoviePlacementServices services = bind_placement(&placement, live, NULL, &result);
    result.status = mm_movie_placement_cancel(live->drafts, &services) ? MM_MOVIE_PLACEMENT_OK :
                                                                       MM_MOVIE_PLACEMENT_FAILED;
    return result;
}

int marcus_actor_shape_read(MMPreviewSession *session, MMI32 object, MarcusObjectShape *out, float left[9],
                           float right[9], const MMPreviewFrameActorDiagnostics *diagnostics)
{
    MMPreviewActorShape value;
    if (!out || !mm_preview_frame_actor_shape(session, object, &value, left, right, diagnostics->timeline))
        return 0;
    memcpy(out->rotation, value.rotation, sizeof(out->rotation));
    memcpy(out->scale, value.scale, sizeof(out->scale));
    return 1;
}

MarcusActorReplayResult marcus_actor_replay(const MarcusActorPlacement *live, const MMU32 *actor,
                                          const MMMovieSceneJournal *journal, int replace,
                                          MarcusAnimationCache *animations)
{
    MarcusActorReplayResult result;
    result.frame = mm_preview_frame_edit_movie_actors(live->session, live->scene, actor, journal, replace,
                                                      live->diagnostics, &result.camera);
    result.objects = MM_STORAGE_OK;
    if (result.frame > 0)
    {
        result.objects = mm_preview_object_rows_capture(live->objects, &live->session->live);
        if (result.objects == MM_STORAGE_OK)
        {
            marcus_animation_cache_clear(animations);
            mm_graphics_movie_frames_invalidate(&live->session->playback.presentation.frames);
        }
    }
    return result;
}
