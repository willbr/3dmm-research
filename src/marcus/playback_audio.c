/* Licensed under the MIT License. */
#include "playback_audio.h"
#include <string.h>

void marcus_playback_take_audio_error(MMSdlMovieAudio *audio, int prior_error, MarcusPlaybackAudioError *out)
{
    static const char budget[] = "A decoded movie sound exceeds the 256 MiB audio budget.";
    MMSdlPreviewAudioError *detail = &out->detail;
    if (!mm_sdl_movie_audio_take_preview_error(audio, detail))
        out->kind = MARCUS_PLAYBACK_AUDIO_OK;
    else if (detail->status == MM_MOVIE_AUDIO_CACHE_MEMORY)
        out->kind = MARCUS_PLAYBACK_AUDIO_MEMORY;
    else if (prior_error)
        out->kind = MARCUS_PLAYBACK_AUDIO_FAILED;
    else if (detail->status == MM_MOVIE_AUDIO_CACHE_LIMIT)
    {
        memcpy(detail->message, budget, sizeof(budget));
        out->kind = MARCUS_PLAYBACK_AUDIO_MESSAGE;
    }
    else if (detail->message[0])
        out->kind = MARCUS_PLAYBACK_AUDIO_MESSAGE;
    else if (detail->read_status <= 0)
        out->kind = MARCUS_PLAYBACK_AUDIO_RESOURCE;
    else
        out->kind = MARCUS_PLAYBACK_AUDIO_FAILED;
}

int marcus_playback_audition(MMPreviewSession *session, MMSdlMovieAudio *audio, const MMPreviewCue *cue,
                             int prior_error, MarcusPlaybackAudioError *out)
{
    const int played = mm_preview_session_audition_sound(session, cue);
    marcus_playback_take_audio_error(audio, prior_error, out);
    return played && out->kind == MARCUS_PLAYBACK_AUDIO_OK;
}
