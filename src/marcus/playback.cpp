#include "playback.h"
#include "sdl_movie_audio.h"
#include "waveform.h"
#include "mm/playback.h"
#include "mm/frame_sound.h"
#include "mm/caption_layout.h"
#include "mm/caption_render.h"
#include "mm/preview_frame.h"
#include "mm/preview_playback.h"
#include "mm/preview_session.h"
#include "mm/scene_data.h"
#include "mm/caption_raster.h"
#include "mm/caption_runs.h"
#include "mm/caption_scene.h"
#include "caption_sample.h"
#include "caption_catalog.h"
#include "caption_font_host.h"
#include "font_catalog.h"
#include "mm/graphics_transition.h"
#include "mm/text_box_runtime.h"
#include <SDL3/SDL.h>
#include <cmath>
#include <exception>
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
struct AudioDecodeContext
{
    Preview &preview;
    const MMPreviewCue &cue;
    Error &error;
    std::exception_ptr failure;
};

int ReadAudioMedia(void *p, MMPreviewOwnedAudio *out)
{
    auto &ctx = *static_cast<AudioDecodeContext *>(p);
    try { return ctx.preview.ReadSoundCueOwned(ctx.cue, *out, ctx.error); }
    catch (...) { ctx.failure = std::current_exception(); return 0; }
}

bool PlayAudio(MMSdlMovieAudio *audio, Preview &preview, const MMPreviewCue &cue, MMAudioCounter offset,
               Error &error, bool audition = false)
{
    AudioDecodeContext ctx{preview, cue, error, {}};
    char message[512];
    const int status = mm_sdl_movie_audio_play(audio, &cue, preview.Info().asset.number, offset,
                                                  &ctx, ReadAudioMedia, audition, message, sizeof(message));
    if (ctx.failure)
        std::rethrow_exception(ctx.failure);
    if (status == MM_MOVIE_AUDIO_CACHE_LIMIT)
        return Fail(error, "A decoded movie sound exceeds the 256 MiB audio budget.");
    if (status == MM_MOVIE_AUDIO_CACHE_MEMORY)
        throw std::bad_alloc();
    if (status == MM_SDL_MOVIE_AUDIO_DEVICE || (status == MM_MOVIE_AUDIO_CACHE_SOURCE && message[0]))
        return Fail(error, message);
    return status == MM_MOVIE_AUDIO_CACHE_OK;
}

auto OpenTimingFonts(KauaiFonts::FontCatalog *catalog)
{
    std::unique_ptr<MMCaptionFontHost, decltype(&mm_caption_font_host_destroy)> fonts{
        mm_caption_font_host_create(), mm_caption_font_host_destroy};
    if (!fonts)
        throw std::bad_alloc();
    mm_caption_font_host_catalog(fonts.get(), catalog);
    return fonts;
}

MMCaptionSource CaptionSource(const PreviewCaption &caption)
{
    return {{ {caption.left, caption.top, caption.right, caption.bottom}, caption.text.data(), caption.text.size(),
              caption.fontSize, {caption.font.data(), caption.font.size()}, caption.properties.size(), &caption,
              [](const void *p, std::size_t index, MMCaptionProperty *out) {
                  const auto &property = static_cast<const PreviewCaption *>(p)->properties[index];
                  *out = {property.position, property.kind, property.value, {property.font.data(), property.font.size()}};
              }},
            caption.firstFrame, caption.endFrame, caption.chunk, caption.background, caption.story};
}
} // namespace
struct MarcusPlayback::Impl
{
    Preview &preview;
    std::shared_ptr<KauaiFonts::FontCatalog> fonts;
    std::unique_ptr<MMCaptionFontHost, decltype(&mm_caption_font_host_destroy)> captionFonts{
        mm_caption_font_host_create(), mm_caption_font_host_destroy};
    MMCaptionRasterCache captionRasters{};
    MarcusCaptionSample captionSample{};
    std::unique_ptr<MMSdlMovieAudio, decltype(&mm_sdl_movie_audio_destroy)> audio{
        nullptr, mm_sdl_movie_audio_destroy};
    Error audioError;
    std::exception_ptr audioFailure;

    void BindAudio()
    {
        const MMPreviewPlaybackAudio binding{
            this,
            [](void *context, MMPreviewSession *, const MMPreviewCue *cue, MMAudioCounter offset) -> int {
                auto &host = *static_cast<Impl *>(context);
                try { return PlayAudio(host.audio.get(), host.preview, *cue, offset, host.audioError); }
                catch (...) { host.audioFailure = std::current_exception(); return 0; }
            },
            [](void *context, int playing) { mm_sdl_movie_audio_update(static_cast<Impl *>(context)->audio.get(), playing); },
            [](void *context) { return mm_sdl_movie_audio_pending(static_cast<Impl *>(context)->audio.get()); },
            [](void *context) { mm_sdl_movie_audio_cut(static_cast<Impl *>(context)->audio.get()); },
            [](void *context) { mm_sdl_movie_audio_stop(static_cast<Impl *>(context)->audio.get()); },
            nullptr,
            [](void *context) { mm_sdl_movie_audio_clear(static_cast<Impl *>(context)->audio.get()); }};
        preview.BindPlaybackAudio(&binding);
    }

    explicit Impl(Preview &owner) : preview(owner)
    {
        if (!captionFonts)
            throw std::bad_alloc();
    }
    ~Impl()
    {
        mm_caption_raster_clear(&captionRasters);
        marcus_caption_sample_clear(&captionSample);
        preview.BindPlaybackAudio(nullptr);
    }
    static bool CaptionStatus(int status, Error &error)
    {
        switch (status)
        {
        case 0: return true;
        case MM_CAPTION_RUNS_MEMORY: throw std::bad_alloc();
        case MM_CAPTION_RUNS_BOUNDS: return Fail(error, "Caption bounds or text exceed the playback layout limits.");
        case MM_CAPTION_RUNS_FONT: return Fail(error, "Cannot open a movie caption font.");
        case MM_CAPTION_RUNS_MEASURE: return Fail(error, "Cannot measure a movie caption run.");
        case MM_CAPTION_RUNS_RASTER: return Fail(error, "Cannot rasterize a movie caption run.");
        case MM_CAPTION_RUNS_CARET: return Fail(error, "Cannot measure a movie caption caret.");
        case MM_CAPTION_RUNS_BUDGET: return Fail(error, "Movie caption runs exceed the 128 MiB scene budget.");
        case MM_CAPTION_SCENE_RASTER_METRICS: return Fail(error, "Cannot render a high-resolution caption glyph.");
        case MM_CAPTION_SCENE_RASTER_SOURCE: return Fail(error, "Cannot render a high-resolution caption run.");
        case MM_CAPTION_LAYOUT_STALLED: return Fail(error, "Caption layout did not advance.");
        default: return false;
        }
    }
};
MarcusPlayback::MarcusPlayback(Preview &preview) : impl(new Impl(preview))
{
    impl->audio.reset(mm_sdl_movie_audio_create(MARCUS_MIDI_BANK));
    if (!impl->audio)
        throw std::bad_alloc();
    impl->BindAudio();
}
MarcusPlayback::~MarcusPlayback() = default;
void MarcusPlayback::SetFonts(std::shared_ptr<KauaiFonts::FontCatalog> fonts)
{
    mm_caption_raster_clear(&impl->captionRasters);
    mm_caption_font_host_catalog(impl->captionFonts.get(), fonts.get());
    impl->fonts = std::move(fonts);
}
bool MarcusPlayback::ReadTiming(const PreviewPresentation &presentation, MMMovieTimingHolds &timing, Error &error,
                                const std::shared_ptr<KauaiFonts::FontCatalog> &fonts)
{
    const auto timingFonts = OpenTimingFonts(fonts.get());
    struct Context
    {
        const PreviewPresentation &presentation;
        MMCaptionFontHost *fonts;
        Error &error;
        std::exception_ptr failure;
    } context{presentation, timingFonts.get(), error, {}};
    // Supply the playback layout's actual font metrics and wrapping.
    const MMMovieTimingPresentation input{&context, presentation.transition,
        presentation.captions.size(), presentation.pauses.size(),
        [](void *p, std::size_t row, MMMovieTimingCaption *out) {
            const auto &caption = static_cast<Context *>(p)->presentation.captions[row];
            *out = {caption.firstFrame, caption.top, caption.bottom, caption.story};
        },
        [](void *p, std::size_t row, MMI32 *height) -> int {
            auto &h = *static_cast<Context *>(p);
            try
            {
                const auto source = CaptionSource(h.presentation.captions[row]);
                const auto services = mm_caption_font_host_services(h.fonts);
                const auto status = mm_caption_scene_measure(&source, &services, height);
                mm_caption_font_host_check(h.fonts);
                return Impl::CaptionStatus(status, h.error);
            }
            catch (...) { h.failure = std::current_exception(); return 0; }
        },
        [](void *p, std::size_t row, MMMovieTimingPause *out) {
            const auto &pause = static_cast<Context *>(p)->presentation.pauses[row];
            *out = {pause.frame, pause.kind, pause.milliseconds};
        }};
    const int status = mm_movie_timing_holds_collect(&timing, &input);
    if (context.failure) std::rethrow_exception(context.failure);
    if (status == MM_SOUND_COLLECT_MEMORY) throw std::bad_alloc();
    return status == MM_SOUND_COLLECT_OK;
}

bool MarcusPlayback::ExtendTiming(MMMovieSoundSchedule *staged, Preview &preview, const MMMovieSceneOrder &order,
                                  const MMMovieRangeJournal &ranges, std::size_t count, MarcusWaveformCache &waveforms,
                                  KauaiFonts::FontCatalog *fonts, Error &error, const MMMovieSceneDefinitions *added)
{
    const auto timingFonts = OpenTimingFonts(fonts);
    const auto captionServices = mm_caption_font_host_services(timingFonts.get());
    struct Context
    {
        Preview &preview;
        MarcusWaveformCache &waveforms;
        std::exception_ptr failure;
    } context{preview, waveforms, {}};
    const MMPreviewSeekAnalysis input{&order, &ranges, &captionServices, &context,
        [](void *p, const MMPreviewCue *cue, MMMovieAudioTiming *out) -> int {
            auto &host = *static_cast<Context *>(p);
            try
            {
                *out = host.waveforms.Length(host.preview, *cue);
                return 1;
            }
            catch (...) { host.failure = std::current_exception(); return 0; }
        }, added};
    int layoutStatus;
    const int status = preview.ExtendSeekSchedule(staged, count, input, layoutStatus);
    mm_caption_font_host_check(timingFonts.get());
    if (context.failure) std::rethrow_exception(context.failure);
    if (layoutStatus) return Impl::CaptionStatus(layoutStatus, error);
    if (status == MM_SOUND_COLLECT_MEMORY) throw std::bad_alloc();
    if (status == MM_SOUND_COLLECT_SOURCE) throw std::out_of_range("Movie sound cue is outside the native range.");
    return status == MM_SOUND_COLLECT_OK || Fail(error, "Cannot read scene timing.");
}

void MarcusPlayback::SuspendAudio()
{
    mm_sdl_movie_audio_suspend(impl->audio.get(), 1);
}
void MarcusPlayback::Select(bool preserveAudio)
{
    impl->preview.SelectPlaybackView(preserveAudio);
    ClearSceneRasters();
}
void MarcusPlayback::ClearSceneRasters()
{
    mm_caption_raster_clear(&impl->captionRasters);
}
void MarcusPlayback::Stop()
{
    impl->preview.StopPlayback();
}
bool MarcusPlayback::Audition(const MMPreviewCue &cue, Error &error)
{
    Stop();
    return PlayAudio(impl->audio.get(), impl->preview, cue, {}, error, true);
}
bool MarcusPlayback::Auditioning() const
{
    return mm_sdl_movie_audio_auditioning(impl->audio.get()) != 0;
}
void MarcusPlayback::Statistics(MarcusAudioStats &out)
{
    MMMovieAudioStats stats;
    mm_sdl_movie_audio_stats(impl->audio.get(), &stats);
    out = {stats.wave_sounds, stats.midi_sounds, stats.rendered_frames, stats.audible_frames};
}
void MarcusPlayback::Mute(bool muted)
{
    mm_sdl_movie_audio_mute(impl->audio.get(), muted);
}
void MarcusPlayback::SetTrackMix(bool actorSound, long actor, long style, bool muted, bool solo)
{
    const auto lane = mm_movie_audio_lane(actorSound, static_cast<MMI32>(actor), static_cast<MMI32>(style));
    if (!mm_sdl_movie_audio_set_mix(impl->audio.get(), lane, muted, solo))
        throw std::bad_alloc();
}
void MarcusPlayback::TrackMix(bool actorSound, long actor, long style, int &muted, int &solo, int &audible) const
{
    const auto lane = mm_movie_audio_lane(actorSound, static_cast<MMI32>(actor), static_cast<MMI32>(style));
    mm_sdl_movie_audio_track_mix(impl->audio.get(), lane, &muted, &solo, &audible);
}
void MarcusPlayback::ResetMix()
{
    mm_sdl_movie_audio_reset_mix(impl->audio.get());
}
bool MarcusPlayback::MixActive() const
{
    return mm_sdl_movie_audio_mix_active(impl->audio.get()) != 0;
}
void MarcusPlayback::Seek()
{
    impl->preview.SeekPlayback();
}
MMPolledMovie &MarcusPlayback::Cursor()
{
    return impl->preview.PlaybackState().cursor;
}
bool MarcusPlayback::Transitioning() const
{
    return impl->preview.PlaybackState().clock.transition != 0;
}
bool MarcusPlayback::PaletteAnimating() const
{
    return mm_graphics_movie_frames_has_palette(&impl->preview.PlaybackState().frames) != 0;
}
double MarcusPlayback::FrameSeconds() const
{
    return mm_polled_playback_frame_seconds(&impl->preview.PlaybackState().clock);
}
void MarcusPlayback::PresentMovieFrame(MMPreviewOwnedFrame &frame)
{
    if (impl->preview.PresentPlaybackFrame(frame) != MM_PREVIEW_OK)
        throw std::bad_alloc();
}
void MarcusPlayback::InvalidateMovieFrame()
{
    mm_graphics_movie_frames_invalidate(&impl->preview.PlaybackState().frames);
}
void MarcusPlayback::ForgetMovieFrame()
{
    mm_graphics_movie_frames_forget(&impl->preview.PlaybackState().frames);
}

int MarcusPlayback::PollMovie(int playing, int loop, double elapsed, int click,
                              const MMPreviewPlaybackHost &editor, MMPolledMovieResult *result, Error &error)
{
    impl->audioError = {};
    impl->audioFailure = {};
    int captionStatus = 0;
    const auto fonts = mm_caption_font_host_services(impl->captionFonts.get());
    auto services = editor;
    services.fonts = &fonts;
    services.caption_layout_status = &captionStatus;
    services.ticks = []() -> MMU32 { return static_cast<MMU32>(SDL_GetTicks()); };
    const int status = impl->preview.PollPlayback(playing, loop, elapsed, click, services, result);
    if (impl->audioFailure)
        std::rethrow_exception(impl->audioFailure);
    if (!error && impl->audioError)
        error = std::move(impl->audioError);
    mm_caption_font_host_check(impl->captionFonts.get());
    if (captionStatus)
        Impl::CaptionStatus(captionStatus, error);
    if (status == MM_PREVIEW_PLAYBACK_MEMORY)
        throw std::bad_alloc();
    return status;
}
int MarcusPlayback::CaptionAt(const MarcusCaptionList *list, int x, int y, const std::uint32_t *hiddenCaption) const
{
    return marcus_caption_catalog_hit(list, &impl->preview.PlaybackCaptions().presentation, x, y, hiddenCaption);
}

void MarcusPlayback::ClearCaptionDraft()
{
    mm_caption_scene_clear_draft(&impl->preview.PlaybackCaptions());
}

bool MarcusPlayback::CaptionDraft(MMPreviewOwnedCaption &data, Error &error)
{
    const auto services = mm_caption_font_host_services(impl->captionFonts.get());
    const int status = mm_caption_scene_draft_owned(&impl->preview.PlaybackCaptions(), &data, &services);
    mm_caption_font_host_check(impl->captionFonts.get());
    return Impl::CaptionStatus(status, error);
}

const MarcusCaptionStop *MarcusPlayback::CaptionPositions(int &count, int &scroll) const
{
    return mm_caption_scene_stops(&impl->preview.PlaybackCaptions(), &count, &scroll);
}

bool MarcusPlayback::CaptionCaret(int offset)
{
    return mm_caption_scene_caret(&impl->preview.PlaybackCaptions(), offset) != 0;
}

bool MarcusPlayback::CaptionFontSample(const char *family, MarcusImage &image)
{
    struct SampleHost
    {
        Impl &playback;
        KauaiFonts::Mask mask;
        std::exception_ptr failure;
    } host{*impl, {}, {}};
    const int status = marcus_caption_sample(&impl->captionSample, family, &host,
        [](void *p, const MMCaptionStyle *style, const char *text, std::size_t length, MarcusCaptionSampleMask *out) -> int {
            auto &host = *static_cast<SampleHost *>(p);
            try
            {
                auto *face = mm_caption_font_host_face(host.playback.captionFonts.get(), *style);
                auto &mask = host.mask;
                if (!face || !face->Rasterize({text, length}, mask))
                    return false;
                *out = {mask.coverage.data(), mask.coverage.size(), mask.width, mask.height, mask.pitch};
                return true;
            }
            catch (...) { host.failure = std::current_exception(); return false; }
        }, &image);
    if (host.failure)
        std::rethrow_exception(host.failure);
    if (status == MM_CAPTION_RASTER_MEMORY)
        throw std::bad_alloc();
    return status == MM_CAPTION_RASTER_OK;
}

bool MarcusPlayback::Composite(bool authored, MMPreviewImage &image,
                               MM::Error &error, const std::uint32_t *hiddenCaption, bool editDraft)
{
    static_assert(PreviewCaptionWidth == MM_CAPTION_WIDTH && PreviewCaptionHeight == MM_CAPTION_HEIGHT,
                  "Caption workspace dimensions must agree.");
    const auto pixels = std::size_t(image.width) * image.height;
    auto &preview = impl->preview;
    auto covered = image.covered;
    const MMCaptionOutput output{image.rgba, pixels * 4, image.width, image.height, &image.scene_camera,
                                 &image.projection, image.depth, image.depth ? pixels : 0, &covered, authored};
    const auto services = mm_caption_font_host_services(impl->captionFonts.get());
    const MMCaptionScenePaint paint{&services, &impl->captionRasters, &preview,
        [](const void *p, MMU32 colour) -> MMU32 { return static_cast<const Preview *>(p)->PresentationColour(colour); }};
    const int status = mm_caption_scene_paint(&preview.PlaybackCaptions(), preview.Info().currentFrame, hiddenCaption,
                                                  editDraft, &output, &paint);
    mm_caption_font_host_check(impl->captionFonts.get());
    if (!authored && !status)
        image.covered = covered;
    return Impl::CaptionStatus(status, error);
}
