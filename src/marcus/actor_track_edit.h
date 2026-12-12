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
struct MarcusFileLease;
struct MarcusRangeJournalOwner;
struct MarcusTrackJournalOwner;
struct MMPrivateArchiveProfile;
struct MMPreviewTrackDraftArchive;

/* The controller owns the drafts through the synchronous commit. The
 * callback retains the journals it installs and returns positive on success. */
typedef struct MarcusActorTrackHost
{
    void *context;
    int (*cancel_previews)(void *);
    int (*commit)(void *, MMU32 scene, MMU32 actor, struct MarcusTrackJournalOwner *, struct MarcusRangeJournalOwner *);
    const struct MMMovieActorTrackJournal *tracks;
    const struct MMMovieRangeJournal *ranges;
    const char *temporary_parent;
    void (*diagnostic)(void *, int issue);
} MarcusActorTrackHost;

enum
{
    MARCUS_TRACK_FAILED, MARCUS_TRACK_OK,
    MARCUS_TRACK_SOURCE = -4, MARCUS_TRACK_MEMORY = -5, MARCUS_TRACK_WRITE = -7
};

/* Return an owned file lease and lend its path and the profile to Preview.
 * If staging fails the archive output is unchanged. */
struct MarcusFileLease *marcus_stage_actor_track(const char *temporary_parent,
    const struct MMPrivateArchiveProfile *, struct MMPreviewTrackDraftArchive *);
int marcus_publish_actor_track(struct MMMovieSourceIds *, MMI32 retail, struct MMMovieActorTrackEdit *,
                              const struct MMMovieSceneRange *, const MarcusActorTrackHost *);

#ifdef __cplusplus
}
#endif
#endif
