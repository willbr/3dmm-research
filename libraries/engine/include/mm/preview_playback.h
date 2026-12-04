/* Playback state shared by the Preview presentation hosts. */
#ifndef MM_ENGINE_PREVIEW_PLAYBACK_H
#define MM_ENGINE_PREVIEW_PLAYBACK_H
#include "caption_scene.h"
#include "graphics_transition.h"
#include "playback.h"
#include "preview_scene_sound.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMPreviewPlayback
{
    MMPolledPlayback clock;
    MMPolledMovie cursor;
    MMGraphicsMovieFrames frames;
} MMPreviewPlayback;

typedef struct MMPreviewFramePollServices
{
    void *context;
    const MMCaptionFonts *fonts;
    void (*update_audio)(void *, int playing);
    int (*enter_frame)(void *, MMI32 frame, int restore_music, double fps, MMPolledFrameWait *);
    int (*caption_status)(void *, int layout_status);
    int (*sound_pending)(void *);
} MMPreviewFramePollServices;

typedef struct MMPreviewMoviePollServices
{
    MMPolledMovieServices movie;
    MMGraphicsMoviePaletteSource palette;
    int (*prepare_outgoing)(void *, MMI32 scene);
    MMU32 (*ticks)(void);
} MMPreviewMoviePollServices;

void mm_preview_playback_init(MMPreviewPlayback *, double fps);
void mm_preview_playback_dispose(MMPreviewPlayback *);
/* Reset timing, active transitions and caption scrolling. The caller owns
 * audio reset and the movie cursor's restart policy. */
void mm_preview_playback_reset(MMPreviewPlayback *, MMCaptionScene *, int playing);
/* Restore scheduled voices before entering the frame. On success the
 * schedule has handled music restoration for this entry. */
int mm_preview_playback_restore_audio(MMPreviewPlayback *, const MMMovieSoundSchedule *, size_t scene, double frame,
                                      void *, MMPreviewSoundPlay *);
int mm_preview_playback_poll_frame(MMPreviewPlayback *, MMCaptionScene *, MMI32 frame, int playing,
                                   double elapsed, int click, const MMPreviewFramePollServices *, MMPolledPlaybackUpdate *);
/* The driver handles capture and transition effects. If prepare_outgoing is
 * supplied it must ensure the old frame is available for animated transitions.
 * A host without it can advance when no outgoing frame has been presented.
 * Return the movie poll status or MM_PREVIEW_PLAYBACK_MEMORY. */
enum { MM_PREVIEW_PLAYBACK_MEMORY = -2 };
int mm_preview_playback_poll_movie(MMPreviewPlayback *, MMI32 selected, int playing, int loop_scene, double elapsed,
                                   int click, const MMPreviewMoviePollServices *, MMPolledMovieResult *);

#ifdef __cplusplus
}
#endif
#endif
