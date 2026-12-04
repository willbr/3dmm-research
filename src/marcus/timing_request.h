#ifndef MARCUS_TIMING_REQUEST_H
#define MARCUS_TIMING_REQUEST_H

#include "mm/movie_scene_journal.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusTimingMount
{
    MMI32 source;
    const char *path;
} MarcusTimingMount;

struct MarcusBoardStore;
typedef struct MarcusPreviewSceneEdits
{
    const MMMovieCameraJournal *cameras;
    const MMMoviePoseJournal *poses;
    const MMMovieTextJournal *texts;
    const struct MarcusBoardStore *boards;
} MarcusPreviewSceneEdits;

typedef struct MarcusWorkerScene
{
    const MMMovieSceneOrder *base_order, *edited_order;
    const MMMovieRangeJournal *ranges;
    const MMMovieSceneDefinitions *added;
    const MMMovieActorMembershipJournal *members;
    const MMMovieActorTrackJournal *tracks;
    const MMMovieSceneArchiveJournal *sounds, *captions;
    MarcusPreviewSceneEdits visual;
} MarcusWorkerScene;

typedef struct MarcusTimingRequest
{
    const MMMovieSceneOrder *order;
    const MMMovieRangeJournal *ranges;
    const MMMovieSceneDefinitions *added;
    const MMMovieActorMembershipJournal *members;
    const MMMovieActorTrackJournal *tracks;
    const MMMovieSceneArchiveJournal *sounds;
    const MMMovieSceneArchiveJournal *captions;
    const MarcusTimingMount *mounts;
    MMU32 mount_count;
    const MarcusPreviewSceneEdits *preview; /* Omitted for timing-only requests. */
} MarcusTimingRequest;

typedef struct MarcusTimingSceneSnapshot
{
    MMMovieSceneOrder order;
    MMMovieSceneDefinitions added;
    MMMovieActorMembershipJournal members;
    MMMovieActorTrackJournal tracks;
    MMMovieSceneArchiveJournal sounds;
    MMMovieSceneArchiveJournal captions;
    MMMovieRangeJournal ranges;
    MMMovieCameraJournal cameras;
    MMMoviePoseJournal poses;
    MMMovieTextJournal texts;
    MMMovieSceneDefinitions backgrounds;
} MarcusTimingSceneSnapshot;

struct MarcusPreviewMountSnapshot;
/* Borrow the effective scene order, journals and mount rows. A timing
 * request carries sound and caption inputs without the preview fields. */
void marcus_timing_request_init(MarcusTimingRequest *, const MarcusWorkerScene *, const struct MarcusPreviewMountSnapshot *);
int marcus_timing_request_write(const char *path, const MarcusTimingRequest *);
/* Write a render request synchronously from the same worker inputs. An
 * assembly geometry request leaves absolute poses and presentation events
 * to the live host. */
int marcus_preview_scene_request_write(const char *path, const MarcusWorkerScene *, const struct MarcusPreviewMountSnapshot *,
                                        int geometry_only);
/* Initialize output to zero. Mount paths are UTF-8 and borrowed during the call.
 * A failed read leaves output empty. The helper discards any partial mounts. */
int marcus_timing_request_read(const char *path, MarcusTimingSceneSnapshot *, void *,
                               int (*mount)(void *, MMI32 source, const char *path));
int marcus_preview_scene_request_read(const char *path, MarcusTimingSceneSnapshot *, void *,
                                      int (*mount)(void *, MMI32 source, const char *path));
void marcus_timing_request_dispose(MarcusTimingSceneSnapshot *);

#ifdef __cplusplus
}
#endif
#endif
