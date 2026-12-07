#ifndef MARCUS_PLAYBACK_AUDIO_H
#define MARCUS_PLAYBACK_AUDIO_H

#include "sdl_movie_audio.h"

#ifdef __cplusplus
extern "C" {
#endif

enum
{
    MARCUS_PLAYBACK_AUDIO_OK,
    MARCUS_PLAYBACK_AUDIO_FAILED,
    MARCUS_PLAYBACK_AUDIO_MEMORY,
    MARCUS_PLAYBACK_AUDIO_MESSAGE,
    MARCUS_PLAYBACK_AUDIO_RESOURCE
};

typedef struct MarcusPlaybackAudioError
{
    int kind;
    MMSdlPreviewAudioError detail;
} MarcusPlaybackAudioError;

/* Consume the first pending device or decode error. An existing player error
 * takes precedence over further audio diagnostics, except for mixer memory. */
void marcus_playback_take_audio_error(MMSdlMovieAudio *, int prior_error, MarcusPlaybackAudioError *);
int marcus_playback_audition(MMPreviewSession *, MMSdlMovieAudio *, const MMPreviewCue *, int prior_error,
                             MarcusPlaybackAudioError *);
struct MarcusAudioStats;
int marcus_playback_audio_stats(MMSdlMovieAudio *, struct MarcusAudioStats *);

#ifdef __cplusplus
}
#endif
#endif
