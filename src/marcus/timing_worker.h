#ifndef MARCUS_TIMING_WORKER_H
#define MARCUS_TIMING_WORKER_H

#include "journal_owner.h"
#include "timing_request.h"
#include "mm/movie_publish.h"
#include "mm/movie_sound_schedule.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusTimingWorker MarcusTimingWorker;

typedef struct MarcusTimingInput
{
    const char *movie, *resources, *fonts;
    int rate, modifier;
    const MarcusFileLease *movie_file, *content_files;
} MarcusTimingInput;

typedef struct MarcusTimingFiles
{
    void *context;
    /* OK reserves a private directory and lends both UTF-8 paths until
     * discard. Callbacks run on the worker and must not unwind. */
    MMMovieStageResult (*reserve)(void *, const char *directory, const char *leaf,
                                  const char **output, const char **request);
    void (*discard)(void *);
} MarcusTimingFiles;

typedef struct MarcusTimingJournals
{
    MarcusSceneJournalOwner *scenes;
    MarcusMembershipJournalOwner *members;
    MarcusTrackJournalOwner *tracks;
    MarcusRangeJournalOwner *ranges;
    MarcusSceneArchiveOwner *sounds, *captions;
} MarcusTimingJournals;

/* Prepare the request, copy the effective scene order and expected ranges,
 * and retain the journal handles and file leases. Borrow mount rows, paths
 * and file services until close. Allocation failure leaves *failure null. */
MarcusTimingWorker *marcus_timing_worker_start(const MarcusTimingInput *, const MMMovieSceneOrder *,
                                               const MarcusTimingJournals *,
                                               const struct MarcusPreviewMountSnapshot *,
                                               const MarcusTimingFiles *,
                                               const char **failure);
/* The owner calls take once after completion. Success transfers the validated
 * schedule or reports a terminal diagnostic. Pending leaves both outputs alone. */
int marcus_timing_worker_take(MarcusTimingWorker *, MMMovieSoundSchedule **, const char **failure);
/* Cancel, reap the child and join the worker before releasing inputs. */
void marcus_timing_worker_close(MarcusTimingWorker *);

#ifdef __cplusplus
}
#endif
#endif
