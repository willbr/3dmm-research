#ifndef MARCUS_PLAYBACK_SERVICES_H
#define MARCUS_PLAYBACK_SERVICES_H

#include "player.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusPlaybackServices MarcusPlaybackServices;
struct MarcusBundledFonts;
struct MarcusPlaybackPollHost;
struct MarcusPlaybackSceneView;
struct MMCaptionFontHost;
struct MMPreviewSession;
struct MMSdlMovieAudio;

/* Creation binds the audio output. Preview carries the binding into a
 * replacement session. Pass the current session when destroying the services. */
MarcusPlaybackServices *marcus_playback_services_create(struct MMPreviewSession *);
void marcus_playback_services_destroy(MarcusPlaybackServices *, struct MMPreviewSession *);

/* The caller keeps the catalogue alive until it is replaced or services close. */
void marcus_playback_services_set_fonts(MarcusPlaybackServices *, struct MMPreviewSession *,
                                        const struct MarcusBundledFonts *);
struct MMCaptionFontHost *marcus_playback_services_fonts(const MarcusPlaybackServices *);
struct MMSdlMovieAudio *marcus_playback_services_audio(const MarcusPlaybackServices *);
int marcus_playback_services_font_sample(MarcusPlaybackServices *, const char *family, MarcusImage *);
int marcus_playback_services_poll(const MarcusPlaybackServices *, const struct MarcusPlaybackSceneView *,
                                  int playing, int loop, double elapsed, int click,
                                  const struct MarcusPlaybackPollHost *, MarcusPlaybackState *);

#ifdef __cplusplus
}
#endif
#endif
