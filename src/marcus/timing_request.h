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
} MarcusTimingRequest;

typedef struct MarcusTimingSceneSnapshot
{
    MMMovieSceneOrder order;
    MMMovieSceneDefinitions added;
    MMMovieActorMembershipJournal members;
    MMMovieActorTrackJournal tracks;
    MMMovieSceneArchiveJournal sounds;
    MMMovieSceneArchiveJournal captions;
} MarcusTimingSceneSnapshot;

int marcus_timing_request_write(const char *path, const MarcusTimingRequest *);
/* Initialize output to zero. Mount paths are UTF-8 and borrowed during the call.
 * A failed read leaves output empty. The helper discards any partial mounts. */
int marcus_timing_request_read(const char *path, MarcusTimingSceneSnapshot *, void *,
                               int (*mount)(void *, MMI32 source, const char *path));
void marcus_timing_request_dispose(MarcusTimingSceneSnapshot *);

#ifdef __cplusplus
}
#endif
#endif
