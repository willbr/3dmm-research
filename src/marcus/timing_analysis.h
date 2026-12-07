#ifndef MARCUS_TIMING_ANALYSIS_H
#define MARCUS_TIMING_ANALYSIS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

struct MarcusBundledFonts;
struct MMMovieRangeJournal;
struct MMMovieSceneDefinitions;
struct MMMovieSceneOrder;
struct MMMovieSoundSchedule;
struct MMPreviewSession;

typedef struct MarcusTimingAnalysis
{
    const struct MMMovieSceneOrder *order;
    const struct MMMovieRangeJournal *ranges;
    const struct MMMovieSceneDefinitions *added;
    const struct MarcusBundledFonts *fonts;
} MarcusTimingAnalysis;

/* Borrow the analysis inputs for one extension. A null schedule extends the
 * session's own schedule. Return an MM_SOUND_COLLECT status and optionally
 * report a caption layout failure. */
int marcus_timing_analyze(struct MMPreviewSession *, struct MMMovieSoundSchedule *, size_t scene_count,
                          const MarcusTimingAnalysis *, int *layout_status);

#ifdef __cplusplus
}
#endif
#endif
