#ifndef MARCUS_PLAYBACK_SCENE_H
#define MARCUS_PLAYBACK_SCENE_H

#include "mm/preview_scene_sound.h"
#include "mm/preview_media.h"
#include "mm/movie_sound_schedule.h"
#include "mm/caption_scene.h"
#include "player.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusPlaybackPresentation
{
    MMPreviewSceneSound *sound;
    MMCaptionScene *captions;
} MarcusPlaybackPresentation;

void marcus_playback_presentation_clear(MarcusPlaybackPresentation *);
MMPreviewOwnedPresentationOutput marcus_playback_presentation_output(MarcusPlaybackPresentation *);
int marcus_playback_scene_timing_range(const MarcusScene *, MMMovieTimingRange *);
int marcus_playback_presentation_timing(const MarcusPlaybackPresentation *, const MMCaptionFonts *, MMMovieTimingHolds *);

#ifdef __cplusplus
}
#endif
#endif
