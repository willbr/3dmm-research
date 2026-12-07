#include "playback.h"
#include "playback_audio.h"
#include "playback_scene.h"
#include "caption_playback.h"
#include "mm/playback.h"
#include "mm/frame_sound.h"
#include "mm/caption_layout.h"
#include "mm/caption_render.h"
#include "mm/preview_frame.h"
#include "mm/preview_playback.h"
#include "mm/preview_session.h"
#include "mm/scene_data.h"
#include "mm/caption_runs.h"
#include "mm/caption_scene.h"
#include "caption_sample.h"
#include "movie_fonts.h"
#include "studio_caption_fonts.h"
#include "mm/graphics_transition.h"
#include "mm/text_box_runtime.h"
#include <SDL3/SDL.h>
#include <cmath>
#include <new>
#include <stdexcept>
#include <utility>

namespace
{
using namespace MM;
bool Fail(Error &error, const std::string &message)
{
    error.code = ErrorCode::decode_failed;
    error.message = message;
    return false;
}
static_assert(static_cast<int>(MARCUS_TRANSITION_CUT) == MM_GRAPHICS_MOVIE_CUT &&
              static_cast<int>(MARCUS_TRANSITION_FADE_BLACK) == MM_GRAPHICS_MOVIE_FADE_BLACK &&
              static_cast<int>(MARCUS_TRANSITION_FADE_WHITE) == MM_GRAPHICS_MOVIE_FADE_WHITE &&
              static_cast<int>(MARCUS_TRANSITION_DISSOLVE) == MM_GRAPHICS_MOVIE_DISSOLVE &&
              static_cast<int>(MARCUS_TRANSITION_BLACK) == MM_GRAPHICS_MOVIE_BLACK, "Authored movie transition values");
static_assert(PreviewCaptionWidth == MM_CAPTION_WIDTH && PreviewCaptionHeight == MM_CAPTION_HEIGHT,
              "Caption workspace dimensions must agree.");
void CheckCaptionFonts(const MMCaptionFontHost *host)
{
    if (mm_caption_font_host_memory_failed(host))
        throw std::bad_alloc();
}

} // namespace
struct MarcusPlayback::Impl
{
    Preview &preview;
    std::shared_ptr<MarcusBundledFonts> fonts;
    std::unique_ptr<MMCaptionFontHost, decltype(&mm_caption_font_host_destroy)> captionFonts{
        mm_studio_caption_font_host_create(), mm_caption_font_host_destroy};
    MarcusCaptionSample captionSample{};
    std::unique_ptr<MMSdlMovieAudio, decltype(&mm_sdl_movie_audio_destroy)> audio{
        nullptr, mm_sdl_movie_audio_destroy};
    void ReportAudioError(const MarcusPlaybackAudioError &failure, Error &error)
    {
        if (failure.kind == MARCUS_PLAYBACK_AUDIO_MEMORY)
            throw std::bad_alloc();
        if (failure.kind == MARCUS_PLAYBACK_AUDIO_MESSAGE)
            Fail(error, failure.detail.message);
        if (failure.kind == MARCUS_PLAYBACK_AUDIO_RESOURCE)
            preview.ReportSoundCueFailure(failure.detail.read_status, {failure.detail.type, failure.detail.number}, error);
    }

    explicit Impl(Preview &owner) : preview(owner)
    {
        if (!captionFonts)
            throw std::bad_alloc();
    }
    ~Impl()
    {
        marcus_caption_sample_clear(&captionSample);
        preview.BindPlaybackAudio(nullptr);
    }
};
MarcusPlayback::MarcusPlayback(Preview &preview) : impl(new Impl(preview))
{
    impl->audio.reset(mm_sdl_movie_audio_create(MARCUS_MIDI_BANK));
    if (!impl->audio)
        throw std::bad_alloc();
    const auto binding = mm_sdl_movie_audio_preview(impl->audio.get());
    preview.BindPlaybackAudio(&binding);
}
MarcusPlayback::~MarcusPlayback() = default;
void MarcusPlayback::SetFonts(std::shared_ptr<MarcusBundledFonts> fonts)
{
    impl->preview.ClearCaptionRasters();
    mm_caption_font_host_catalog(impl->captionFonts.get(), marcus_bundled_fonts_sources(fonts.get()));
    impl->fonts = std::move(fonts);
}
MMCaptionFontHost *MarcusPlayback::CaptionFonts() const noexcept
{
    return impl->captionFonts.get();
}

bool MarcusPlayback::CheckCaptions(int status, Error &error)
{
    if (!status)
        return true;
    if (status == MM_CAPTION_RUNS_MEMORY)
        throw std::bad_alloc();
    if (const auto *message = marcus_caption_playback_error(status))
        return Fail(error, message);
    return false;
}

bool MarcusPlayback::CheckTiming(int status, int layoutStatus, Error &error)
{
    if (layoutStatus) return CheckCaptions(layoutStatus, error);
    if (status == MM_SOUND_COLLECT_MEMORY) throw std::bad_alloc();
    if (status == MM_SOUND_COLLECT_SOURCE) throw std::out_of_range("Movie sound cue is outside the native range.");
    return status == MM_SOUND_COLLECT_OK || Fail(error, "Cannot read scene timing.");
}

bool MarcusPlayback::Audition(const MMPreviewCue &cue, Error &error)
{
    MarcusPlaybackAudioError failure;
    const int played = marcus_playback_audition(&impl->preview.NativeSession(), impl->audio.get(), &cue,
                                               static_cast<bool>(error), &failure);
    impl->ReportAudioError(failure, error);
    return played != 0;
}
MMSdlMovieAudio *MarcusPlayback::AudioOutput() const noexcept
{
    return impl->audio.get();
}
void MarcusPlayback::InvalidateMovieFrame()
{
    mm_graphics_movie_frames_invalidate(&impl->preview.PlaybackState().frames);
}
int MarcusPlayback::PollMovie(const MarcusPlaybackSceneView &view, int playing, int loop, double elapsed, int click,
                              MarcusPlaybackPollHost services, MarcusPlaybackState *state)
{
    const auto fonts = mm_caption_font_host_services(impl->captionFonts.get());
    services.fonts = &fonts;
    services.ticks = []() -> MMU32 { return static_cast<MMU32>(SDL_GetTicks()); };
    return marcus_playback_poll(&view, playing, loop, elapsed, click, &services, state);
}
void MarcusPlayback::CheckPollDiagnostics(int status, int captionStatus, Error &error)
{
    MarcusPlaybackAudioError failure;
    marcus_playback_take_audio_error(impl->audio.get(), static_cast<bool>(error), &failure);
    impl->ReportAudioError(failure, error);
    CheckCaptionFonts(impl->captionFonts.get());
    if (captionStatus)
        CheckCaptions(captionStatus, error);
    if (status == MM_PREVIEW_PLAYBACK_MEMORY)
        throw std::bad_alloc();
}
bool MarcusPlayback::CaptionFontSample(const char *family, MarcusImage &image)
{
    const int status = marcus_caption_sample_font(&impl->captionSample, impl->captionFonts.get(), family, &image);
    if (status == MM_CAPTION_RASTER_MEMORY)
        throw std::bad_alloc();
    return status == MM_CAPTION_RASTER_OK;
}
