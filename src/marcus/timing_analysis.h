#ifndef MARCUS_TIMING_ANALYSIS_H
#define MARCUS_TIMING_ANALYSIS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

struct MarcusBundledFonts;
struct MarcusPlayer;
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

/* Write the published schedule for a complete scene directory. */
int marcus_timing_write_file(const struct MMPreviewSession *, size_t scenes, const char *path, size_t limit);
int marcus_movie_timing_write(const struct MarcusPlayer *, const char *path);

#ifdef __cplusplus
}
#endif
#endif
