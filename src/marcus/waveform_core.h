#ifndef MARCUS_WAVEFORM_CORE_H
#define MARCUS_WAVEFORM_CORE_H
#include "player.h"
#include "mm/preview_media.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusWaveform
{
    MarcusWaveformColumn *tree;
    size_t leaves, frames;
} MarcusWaveform;

/* Initialize owners to zero. Build borrows interleaved 48 kHz stereo for the
 * call and preserves the previous envelope on failure. */
int marcus_waveform_build(MarcusWaveform *, const float *stereo, size_t frames);
void marcus_waveform_dispose(MarcusWaveform *);
double marcus_waveform_seconds(const MarcusWaveform *);
/* Nonnegative start and positive step, both finite. */
int marcus_waveform_valid_window(double first, double step);
void marcus_waveform_read(const MarcusWaveform *, double first, double step, int count,
                          MarcusWaveformColumn *, int repeat);
void marcus_waveform_read_timeline(const MarcusWaveform *, double start, double end, double first, double step,
                                   int count, MarcusWaveformColumn *, int repeat,
                                   double (*time_at)(const void *, double), const void *context);

struct MMMovieSoundSchedule;
struct MMPreviewSession;
typedef struct MarcusWaveformServices
{
    void *context;
    /* Publish a borrowed descriptor on success or unavailable media. */
    int (*open)(void *, const MMPreviewOwnedAudio **, char *message, size_t capacity);
    int (*decode)(void *, const float **stereo, size_t *frames);
} MarcusWaveformServices;
typedef struct MarcusWaveformCacheState
{
    struct MarcusWaveformPeak *peaks;
    size_t peak_count, peak_bytes;
} MarcusWaveformCacheState;

/* Services are synchronous and never reenter. They return 1 for success, 0
 * for unavailable media, or -1 for a host exception. Audio descriptors and
 * decoded samples are borrowed until the call returns. Cache calls return 1
 * for a published result (including unavailable media), 0 for allocation
 * failure, or -1 for a host exception. A borrowed envelope lasts until the
 * next mutation. */
void marcus_waveform_cache_clear(MarcusWaveformCacheState *);
int marcus_waveform_cache_peaks(MarcusWaveformCacheState *, const struct MMPreviewCue *,
                                const MarcusWaveformServices *, const MarcusWaveform **, MarcusWaveformInfo *);

/* Read waveform columns with the session's sound source. Temporary audio and
 * decoded samples are disposed before return. An asset spans one clip iteration. */
int marcus_waveform_read_clip(MarcusWaveformCacheState *, struct MMPreviewSession *, const struct MMPreviewCue *,
                              double first, double step, int count, MarcusWaveformColumn *, MarcusWaveformInfo *);
int marcus_waveform_read_asset(MarcusWaveformCacheState *, struct MMPreviewSession *, const struct MMPreviewCue *,
                               int count, MarcusWaveformColumn *, MarcusWaveformInfo *);
enum
{
    MARCUS_WAVEFORM_OUT_OF_RANGE = -2, MARCUS_WAVEFORM_SOURCE_FAILURE = -3,
    MARCUS_WAVEFORM_CLIP_REQUEST = -4, MARCUS_WAVEFORM_FRAME_REQUEST = -5, MARCUS_WAVEFORM_SHEET_FAILURE = -6
};
/* Read columns from a schedule row in the displayed scene's frame range.
 * A carried row uses its origin scene to resolve the sound and the displayed
 * scene to map column boundaries. An invalid scene or row leaves outputs intact. */
int marcus_waveform_read_schedule(MarcusWaveformCacheState *, struct MMPreviewSession *, size_t scene,
                                  size_t row, double first, double step,
                                  int count, MarcusWaveformColumn *, MarcusWaveformInfo *);

struct MarcusSoundSheet;
typedef struct MarcusWaveformLive
{
    MarcusWaveformCacheState *cache;
    struct MMPreviewSession *session;
    const struct MarcusSoundSheet *sheet;
    int scene;
} MarcusWaveformLive;

typedef struct MarcusWaveformRequest
{
    int row;
    double first, step;
    int count;
    MarcusWaveformColumn *columns;
    MarcusWaveformInfo *info;
} MarcusWaveformRequest;

/* The refresh may replace the session's schedule and the sheet's rows. It
 * runs synchronously and returns success only after the sheet is readable. */
typedef int MarcusWaveformRefresh(void *, int scene);
int marcus_waveform_query_clip(const MarcusWaveformLive *, const MarcusWaveformRequest *);
int marcus_waveform_query_frames(const MarcusWaveformLive *, const MarcusWaveformRequest *,
                                 MarcusWaveformRefresh *, void *context);

#ifdef __cplusplus
}
#endif
#endif
