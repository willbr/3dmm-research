#include "playback.h"
#include "playback_audio.h"
#include "playback_services.h"
#include "caption_playback.h"
#include "mm/caption_raster.h"
#include "mm/caption_render.h"
#include "mm/caption_runs.h"
#include "mm/freetype_caption.h"
#include "mm/graphics_transition.h"
#include "mm/movie_sound_schedule.h"
#include "mm/preview_playback.h"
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
void ReportAudioError(Preview &preview, const MarcusPlaybackAudioError &failure, Error &error)
{
    if (failure.kind == MARCUS_PLAYBACK_AUDIO_MEMORY)
        throw std::bad_alloc();
    if (failure.kind == MARCUS_PLAYBACK_AUDIO_MESSAGE)
        Fail(error, failure.detail.message);
    if (failure.kind == MARCUS_PLAYBACK_AUDIO_RESOURCE)
        preview.ReportSoundCueFailure(failure.detail.read_status, {failure.detail.type, failure.detail.number}, error);
}

} // namespace
MarcusPlayback::MarcusPlayback(Preview &owner)
    : preview(owner), services(marcus_playback_services_create(&owner.NativeSession()))
{
    if (!services)
        throw std::bad_alloc();
}
MarcusPlayback::~MarcusPlayback()
{
    marcus_playback_services_destroy(services, &preview.NativeSession());
}
void MarcusPlayback::SetFonts(std::shared_ptr<MarcusBundledFonts> catalogue)
{
    marcus_playback_services_set_fonts(services, &preview.NativeSession(), catalogue.get());
    fonts = std::move(catalogue);
}
MMCaptionFontHost *MarcusPlayback::CaptionFonts() const noexcept
{
    return marcus_playback_services_fonts(services);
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
    const int played = marcus_playback_audition(&preview.NativeSession(), AudioOutput(), &cue,
                                               static_cast<bool>(error), &failure);
    ReportAudioError(preview, failure, error);
    return played != 0;
}
MMSdlMovieAudio *MarcusPlayback::AudioOutput() const noexcept
{
    return marcus_playback_services_audio(services);
}
void MarcusPlayback::InvalidateMovieFrame()
{
    mm_graphics_movie_frames_invalidate(&preview.PlaybackState().frames);
}
int MarcusPlayback::PollMovie(const MarcusPlaybackSceneView &view, int playing, int loop, double elapsed, int click,
                              const MarcusPlaybackPollHost &host, MarcusPlaybackState *state)
{
    return marcus_playback_services_poll(services, &view, playing, loop, elapsed, click, &host, state);
}
void MarcusPlayback::CheckPollDiagnostics(int status, int captionStatus, Error &error)
{
    MarcusPlaybackAudioError failure;
    marcus_playback_take_audio_error(AudioOutput(), static_cast<bool>(error), &failure);
    ReportAudioError(preview, failure, error);
    if (mm_caption_font_host_memory_failed(CaptionFonts()))
        throw std::bad_alloc();
    if (captionStatus)
        CheckCaptions(captionStatus, error);
    if (status == MM_PREVIEW_PLAYBACK_MEMORY)
        throw std::bad_alloc();
}
bool MarcusPlayback::CaptionFontSample(const char *family, MarcusImage &image)
{
    const int status = marcus_playback_services_font_sample(services, family, &image);
    if (status == MM_CAPTION_RASTER_MEMORY)
        throw std::bad_alloc();
    return status == MM_CAPTION_RASTER_OK;
}
