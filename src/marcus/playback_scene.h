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

typedef struct MarcusPlaybackTimeView
{
    struct MMPreviewSession *session;
    const struct MMMovieSceneOrder *order;
    const struct MMMovieRangeJournal *ranges;
    size_t displayed_scenes;
    const MMI32 *displayed_frame;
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

#ifdef __cplusplus
}
#endif
#endif
