#ifndef MM_SDL_MOVIE_AUDIO_H
#define MM_SDL_MOVIE_AUDIO_H

#include "mm/audio_mixer.h"
#include "mm/movie_audio_cache.h"
#include "mm/preview_session.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMSdlMovieAudio MMSdlMovieAudio;

/* The fallback bank path is borrowed for the lifetime of the audio owner. */
MMSdlMovieAudio *mm_sdl_movie_audio_create(const char *fallback_bank);
void mm_sdl_movie_audio_destroy(MMSdlMovieAudio *);

/* Call on the player thread. The device callback shares only the locked mixer. */
void mm_sdl_movie_audio_clear(MMSdlMovieAudio *);
void mm_sdl_movie_audio_cut(MMSdlMovieAudio *);
void mm_sdl_movie_audio_suspend(MMSdlMovieAudio *, int suspended);
void mm_sdl_movie_audio_stop(MMSdlMovieAudio *);
void mm_sdl_movie_audio_update(MMSdlMovieAudio *, int playing);
int mm_sdl_movie_audio_pending(MMSdlMovieAudio *);
int mm_sdl_movie_audio_auditioning(MMSdlMovieAudio *);

int mm_sdl_movie_audio_set_mix(MMSdlMovieAudio *, MMAudioCounter lane, int muted, int solo);
void mm_sdl_movie_audio_track_mix(MMSdlMovieAudio *, MMAudioCounter lane, int *muted, int *solo, int *audible);
void mm_sdl_movie_audio_reset_mix(MMSdlMovieAudio *);
int mm_sdl_movie_audio_mix_active(MMSdlMovieAudio *);
void mm_sdl_movie_audio_mute(MMSdlMovieAudio *, int muted);
void mm_sdl_movie_audio_stats(MMSdlMovieAudio *, MMMovieAudioStats *);

enum { MM_SDL_MOVIE_AUDIO_DEVICE = MM_MOVIE_AUDIO_CACHE_LIMIT + 1 };
/* Bind the shared SDL output to a C Preview session. Unbind or dispose the
 * session before destroying the audio owner. */
MMPreviewPlaybackAudio mm_sdl_movie_audio_preview(MMSdlMovieAudio *);

typedef struct MMSdlPreviewAudioError
{
    int status, read_status;
    MMU32 type, number;
    char message[512];
} MMSdlPreviewAudioError;

/* Read and clear the first failure from the native playback or audition binding.
 * The error is owned by the player thread. */
int mm_sdl_movie_audio_take_preview_error(MMSdlMovieAudio *, MMSdlPreviewAudioError *);

#ifdef __cplusplus
}
#endif
#endif
