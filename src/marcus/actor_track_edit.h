#ifndef MARCUS_ACTOR_TRACK_EDIT_H
#define MARCUS_ACTOR_TRACK_EDIT_H

#include "mm/types.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMMovieActorTrackEdit;
struct MMMovieActorTrackJournal;
struct MMMovieRangeJournal;
struct MMMovieSceneRange;
struct MMMovieSourceIds;

typedef struct MarcusActorTrackDraft
{
    struct MMMovieActorTrackJournal *tracks;
    struct MMMovieRangeJournal *ranges;
} MarcusActorTrackDraft;

/* The host owns the unpublished journals and file lease. The callbacks
 * run synchronously and report success with a positive result. */
typedef struct MarcusActorTrackHost
{
    void *context;
    int (*cancel_previews)(void *);
    int (*begin)(void *, int with_range, MarcusActorTrackDraft *);
    int (*commit)(void *, MMU32 scene, MMU32 actor);
} MarcusActorTrackHost;

enum { MARCUS_TRACK_FAILED, MARCUS_TRACK_OK, MARCUS_TRACK_SOURCE = -4, MARCUS_TRACK_MEMORY = -5 };

int marcus_publish_actor_track(struct MMMovieSourceIds *, MMI32 retail, struct MMMovieActorTrackEdit *,
                              const struct MMMovieSceneRange *, const MarcusActorTrackHost *);

#ifdef __cplusplus
}
#endif
#endif
