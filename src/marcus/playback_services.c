#include "playback_services.h"
#include "caption_sample.h"
#include "movie_fonts.h"
#include "playback_scene.h"
#include "sdl_movie_audio.h"
#include "studio_caption_fonts.h"
#include <SDL3/SDL.h>
#include <stdlib.h>

struct MarcusPlaybackServices
{
    MMCaptionFontHost *fonts;
    MMSdlMovieAudio *audio;
    MarcusCaptionSample sample;
};

MarcusPlaybackServices *marcus_playback_services_create(MMPreviewSession *session)
{
    MarcusPlaybackServices *services = calloc(1, sizeof(*services));
    MMPreviewPlaybackAudio binding;

    if (!services)
        return NULL;
    services->fonts = mm_studio_caption_font_host_create();
    if (services->fonts)
        services->audio = mm_sdl_movie_audio_create(MARCUS_MIDI_BANK);
    if (!services->audio)
    {
        mm_caption_font_host_destroy(services->fonts);
        free(services);
        return NULL;
    }
    binding = mm_sdl_movie_audio_preview(services->audio);
    mm_preview_session_playback_audio(session, &binding);
    return services;
}

void marcus_playback_services_destroy(MarcusPlaybackServices *services, MMPreviewSession *session)
{
    marcus_caption_sample_clear(&services->sample);
    mm_preview_session_playback_audio(session, NULL);
    mm_sdl_movie_audio_destroy(services->audio);
    mm_caption_font_host_destroy(services->fonts);
    free(services);
}

void marcus_playback_services_set_fonts(MarcusPlaybackServices *services, MMPreviewSession *session,
                                        const MarcusBundledFonts *fonts)
{
    mm_caption_raster_clear(&session->caption_rasters);
    mm_caption_font_host_catalog(services->fonts, marcus_bundled_fonts_sources(fonts));
}

MMCaptionFontHost *marcus_playback_services_fonts(const MarcusPlaybackServices *services)
{
    return services->fonts;
}

MMSdlMovieAudio *marcus_playback_services_audio(const MarcusPlaybackServices *services)
{
    return services->audio;
}

int marcus_playback_services_font_sample(MarcusPlaybackServices *services, const char *family, MarcusImage *image)
{
    return marcus_caption_sample_font(&services->sample, services->fonts, family, image);
}

static MMU32 playback_ticks(void)
{
    return (MMU32)SDL_GetTicks();
}

int marcus_playback_services_poll(const MarcusPlaybackServices *services, const MarcusPlaybackSceneView *view,
                                  int playing, int loop, double elapsed, int click,
                                  const MarcusPlaybackPollHost *host, MarcusPlaybackState *state)
{
    MMCaptionFonts fonts = mm_caption_font_host_services(services->fonts);
    MarcusPlaybackPollHost bound = *host;

    bound.fonts = &fonts;
    bound.ticks = playback_ticks;
    return marcus_playback_poll(view, playing, loop, elapsed, click, &bound, state);
}
