#ifndef MARCUS_PLAYBACK_SCENE_H
#define MARCUS_PLAYBACK_SCENE_H

#include "mm/preview_scene_sound.h"
#include "mm/preview_media.h"
#include "mm/movie_sound_schedule.h"
#include "mm/caption_scene.h"
#include "player.h"
#include "sound_sheet.h"

#ifdef __cplusplus
extern "C" {
#endif

int marcus_playback_scene_timing_range(const MarcusScene *, MMMovieTimingRange *);

struct MMPreviewFrameActorDiagnostics;
struct MMPreviewObjectRows;

/* Evaluate a frame while the caller controls transport and sound reset. */
int marcus_playback_evaluate_frame(struct MMPreviewSession *, MMI32 frame,
                                    const struct MMPreviewFrameActorDiagnostics *);

typedef struct MarcusPlaybackSceneView
{
    struct MMPreviewSession *session;
    const struct MMMovieSceneOrder *order;
    const struct MMMovieRangeJournal *ranges;
} MarcusPlaybackSceneView;

typedef struct MarcusPlaybackTimeView
{
    MarcusPlaybackSceneView scene;
    size_t displayed_scenes;
} MarcusPlaybackTimeView;

typedef struct MarcusPlaybackTimeHost
{
    void *context;
    MarcusExtendSoundSchedule *extend;
    int (*select)(void *, MMI32 scene); /* Preserve inspection framing. */
    int (*seek)(void *, MMI32 frame); /* Seek silently. */
} MarcusPlaybackTimeHost;

enum { MARCUS_PLAYBACK_TIME_SEEK_FAILED = -1 };
int marcus_playback_movie_time(const MarcusPlaybackTimeView *, MarcusMovieTime *, const MarcusPlaybackTimeHost *);
int marcus_playback_scene_time(const MarcusPlaybackTimeView *, int scene, MarcusSceneTime *, const MarcusPlaybackTimeHost *);
int marcus_playback_seek_time(const MarcusPlaybackTimeView *, double seconds, const MarcusPlaybackTimeHost *);

typedef struct MarcusPlaybackRate
{
    int rate, modifier;
} MarcusPlaybackRate;

typedef struct MarcusPlaybackRateHost
{
    void *context;
    void (*reset_timing)(void *);
    int (*refresh_sheet)(void *, MMI32 scene);
} MarcusPlaybackRateHost;

enum { MARCUS_PLAYBACK_RATE_INVALID = -1, MARCUS_PLAYBACK_RATE_FAILED, MARCUS_PLAYBACK_RATE_OK };
/* Apply saved settings when opening a preview session. */
void marcus_playback_apply_rate(struct MMPreviewSession *, const MarcusPlaybackRate *);
/* The new rate takes effect before refreshing the selected sound sheet. */
int marcus_playback_set_rate(struct MMPreviewSession *, MarcusSoundSheet *, MarcusPlaybackRate *current,
                             MarcusPlaybackRate requested, const MarcusPlaybackRateHost *);

typedef struct MarcusPlaybackPollHost
{
    void *context;
    struct MMPreviewObjectRows *objects;
    const struct MMPreviewFrameActorDiagnostics *diagnostics;
    int (*frame_result)(void *, int evaluate_status, int object_status);
    int (*select_scene)(void *, MMI32 scene, unsigned flags);
    int (*cancel_previews)(void *);
    MarcusExtendSoundSchedule *extend;
    void (*suspend_audio)(void *);
    int (*check_diagnostics)(void *, int poll_status, int caption_status);
    const MMCaptionFonts *fonts;
    MMU32 (*ticks)(void);
} MarcusPlaybackPollHost;

/* Return the shared playback status and publish transport state on success. */
int marcus_playback_poll(const MarcusPlaybackSceneView *, int playing, int loop, double elapsed, int click,
                         const MarcusPlaybackPollHost *, MarcusPlaybackState *);
/* Stop the current voices and request audio restoration when playback resumes. */
void marcus_playback_stop(struct MMPreviewSession *);

#ifdef __cplusplus
}
#endif
#endif
