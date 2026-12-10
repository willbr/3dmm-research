#ifndef MARCUS_TIMING_WORKER_H
#define MARCUS_TIMING_WORKER_H

#include "journal_owner.h"
#include "timing_request.h"
#include "mm/movie_sound_schedule.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusTimingWorker MarcusTimingWorker;
struct MMMovieSourceIds;
struct MMPreviewSession;

typedef struct MarcusTimingInput
{
    const char *resources, *temporary_parent; /* NULL uses the native temporary directory. */
    int rate, modifier;
    const MarcusFileLease *movie_file, *content_files;
} MarcusTimingInput;

typedef struct MarcusTimingJournals
{
    MarcusSceneJournalOwner *scenes;
    MarcusMembershipJournalOwner *members;
    MarcusTrackJournalOwner *tracks;
    MarcusRangeJournalOwner *ranges;
    MarcusSceneArchiveOwner *sounds, *captions;
} MarcusTimingJournals;

/* Copy the paths, mount rows, effective scene order and expected ranges, and
 * retain the journal handles and file leases before launching the worker.
 * The session and source registry are borrowed during startup only.
 * Allocation failure leaves *failure null. */
MarcusTimingWorker *marcus_timing_worker_start(const MarcusTimingInput *, const MMMovieSceneOrder *,
                                               const MarcusTimingJournals *,
                                               const struct MMPreviewSession *, const struct MMMovieSourceIds *,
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
