#ifndef MARCUS_TIMING_RESULT_H
#define MARCUS_TIMING_RESULT_H

#include "player.h"
#include "mm/movie_sound_schedule.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMPreviewSession;
struct MMMovieSceneOrder;
struct MMMovieRangeJournal;
typedef struct MarcusTimingLive
{
    struct MMPreviewSession *session;
    const struct MMMovieSceneOrder *order;
    const struct MMMovieRangeJournal *ranges;
    size_t displayed_scenes;
    MMI32 selected;
    int running;
    int *failed;
} MarcusTimingLive;

typedef struct MarcusTimingResultHost
{
    void *context;
    int (*start)(void *);
    /* Pending leaves the output unset. Ready transfers schedule ownership. */
    int (*take)(void *, MMMovieSoundSchedule **);
    void (*close)(void *);
    int (*read_sheet)(void *, MMI32 scene);
    int (*read_time)(void *, MarcusMovieTime *);
} MarcusTimingResultHost;

enum
{
    MARCUS_TIMING_RESULT_MEMORY = -3, MARCUS_TIMING_RESULT_RANGES = -2, MARCUS_TIMING_RESULT_FAILED = -1,
    MARCUS_TIMING_RESULT_PENDING = 0, MARCUS_TIMING_RESULT_READY = 1
};

/* The owner polls synchronously. Only a longer valid prefix replaces the
 * current schedule. A terminal worker failure stays set until a reset. */
int marcus_timing_result_poll(const MarcusTimingLive *, MarcusMovieTime *, const MarcusTimingResultHost *);

#ifdef __cplusplus
}
#endif
#endif
