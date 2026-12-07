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
struct MarcusEventFiles;
struct MMPreviewTrackDraftArchive;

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
    const struct MarcusEventFiles *files;
    void (*diagnostic)(void *, int issue);
} MarcusActorTrackHost;

enum
{
    MARCUS_TRACK_FAILED, MARCUS_TRACK_OK,
    MARCUS_TRACK_SOURCE = -4, MARCUS_TRACK_MEMORY = -5, MARCUS_TRACK_WRITE = -7
};

/* Lend the prepared archive path and file through the native track write. */
int marcus_stage_actor_track(const struct MarcusEventFiles *, struct MMPreviewTrackDraftArchive *, void **file);
int marcus_publish_actor_track(struct MMMovieSourceIds *, MMI32 retail, struct MMMovieActorTrackEdit *,
                              const struct MMMovieSceneRange *, const MarcusActorTrackHost *);

#ifdef __cplusplus
}
#endif
#endif
