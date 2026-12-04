#include "playback.h"
#include "sdl_movie_audio.h"
#include "playback_scene.h"
#include "sound_timeline.h"
#include "waveform.h"
#include "mm/playback.h"
#include "mm/frame_sound.h"
#include "mm/caption_layout.h"
#include "mm/caption_render.h"
#include "mm/preview_frame.h"
#include "mm/preview_playback.h"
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
MMGraphicsMoviePaletteSource TransitionPalettes(const Preview &preview)
{
    return {&preview,
        [](const void *p, unsigned char *colours) {
            return int(static_cast<const Preview *>(p)->CopyPresentationPalette(colours));
        },
        [](const void *p, unsigned char *colours) {
            static_cast<const Preview *>(p)->OverlayTransitionPalette(colours);
        }};
}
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

struct PlaybackSoundHost
{
    Preview &preview;
    MMSdlMovieAudio *audio;
    Error &error;
    std::exception_ptr failure;

    static int Play(void *p, const MMPreviewCue *cue, MMAudioCounter offset)
    {
        auto &host = *static_cast<PlaybackSoundHost *>(p);
        try { return PlayAudio(host.audio, host.preview, *cue, offset, host.error); }
        catch (...) { host.failure = std::current_exception(); return 0; }
    }

    void Check() const
    {
        if (failure)
            std::rethrow_exception(failure);
    }
};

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
    MMPreviewPlayback state{};
    explicit Impl(Preview &owner) : preview(owner)
    {
        if (!captionFonts)
            throw std::bad_alloc();
        mm_preview_playback_init(&state, -1);
    }
    ~Impl()
    {
        mm_caption_raster_clear(&captionRasters);
        marcus_caption_sample_clear(&captionSample);
        mm_preview_playback_dispose(&state);
    }
    bool EnterFrame(MMI32 frame, int restoreMusic, double fps, MMPolledFrameWait &wait, Error &error);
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

bool MarcusPlayback::ExtendTiming(MMMovieSoundSchedule *staged, Preview &preview, const MarcusScene *scenes,
                                  std::size_t count, MarcusWaveformCache &waveforms, KauaiFonts::FontCatalog *fonts,
                                  Error &error)
{
    const auto timingFonts = OpenTimingFonts(fonts);
    const auto captionServices = mm_caption_font_host_services(timingFonts.get());
    struct Context
    {
        Preview &preview;
        const MarcusScene *scenes;
        MarcusWaveformCache &waveforms;
        Error &error;
        std::exception_ptr failure;
    } context{preview, scenes, waveforms, error, {}};
    const MMPreviewSoundAnalysis input{&context, &captionServices,
        [](void *p, std::size_t index, MMMovieTimingRange *range, const MMPreviewOwnedPresentationOutput *output) -> int {
            auto &host = *static_cast<Context *>(p);
            try
            {
                if (!marcus_playback_scene_timing_range(host.scenes + index, range))
                    throw std::out_of_range("Movie sound scene is outside the native range.");
                return host.preview.ReadTimingPresentation({MM_SCENE_CHUNK, range->chunk}, *output, host.error);
            }
            catch (...) { host.failure = std::current_exception(); return 0; }
        },
        [](void *p, const MMPreviewCue *cue, MMMovieAudioTiming *out) -> int {
            auto &host = *static_cast<Context *>(p);
            try
            {
                *out = host.waveforms.Length(host.preview, *cue);
                return 1;
            }
            catch (...) { host.failure = std::current_exception(); return 0; }
        }};
    int layoutStatus;
    const int status = staged ? mm_preview_sound_schedule_extend(staged, count, &input, &layoutStatus) :
                                preview.ExtendSeekSchedule(count, input, layoutStatus);
    mm_caption_font_host_check(timingFonts.get());
    if (context.failure) std::rethrow_exception(context.failure);
    if (layoutStatus) return Impl::CaptionStatus(layoutStatus, error);
    if (status == MM_SOUND_COLLECT_MEMORY) throw std::bad_alloc();
    if (status == MM_SOUND_COLLECT_SOURCE) throw std::out_of_range("Movie sound cue is outside the native range.");
    return status == MM_SOUND_COLLECT_OK;
}

bool MarcusPlayback::RestoreAudio(std::size_t scene, Error &error)
{
    mm_sdl_movie_audio_suspend(impl->audio.get(), 1);
    auto &preview = impl->preview;
    PlaybackSoundHost host{preview, impl->audio.get(), error, {}};
    const int status = mm_preview_playback_restore_audio(&impl->state, preview.SeekSchedule(), scene, preview.Info().currentFrame,
                                                         &host, PlaybackSoundHost::Play);
    host.Check();
    if (status < 0)
        throw std::bad_alloc();
    return status > 0;
}
bool MarcusPlayback::Select(Error &error, bool preserveAudio)
{
    if (preserveAudio)
    {
        mm_sdl_movie_audio_cut(impl->audio.get());
        mm_preview_playback_reset(&impl->state, &impl->preview.PlaybackCaptions(), 1);
    }
    else
        Stop();
    mm_caption_raster_clear(&impl->captionRasters);
    return impl->preview.LoadPlaybackPresentation(error);
}
void MarcusPlayback::Stop()
{
    mm_sdl_movie_audio_stop(impl->audio.get());
    mm_preview_playback_reset(&impl->state, &impl->preview.PlaybackCaptions(), 0);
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
void MarcusPlayback::SetRate(double fps)
{
    mm_polled_playback_set_rate(&impl->state.clock, fps);
}
void MarcusPlayback::Seek()
{
    auto &preview = impl->preview;
    auto &captions = preview.PlaybackCaptions();
    mm_sdl_movie_audio_clear(impl->audio.get());
    mm_preview_playback_reset(&impl->state, &captions, impl->state.clock.was_playing);
    mm_caption_presentation_observe(&captions.presentation, preview.Info().currentFrame);
}
MMPolledMovie &MarcusPlayback::Cursor()
{
    return impl->state.cursor;
}
int MarcusPlayback::Transition() const
{
    return impl->preview.PlaybackTransition();
}
bool MarcusPlayback::Transitioning() const
{
    return impl->state.clock.transition != 0;
}
bool MarcusPlayback::PaletteAnimating() const
{
    return mm_graphics_movie_frames_has_palette(&impl->state.frames) != 0;
}
double MarcusPlayback::FrameSeconds() const
{
    return mm_polled_playback_frame_seconds(&impl->state.clock);
}
void MarcusPlayback::PresentMovieFrame(int scene, MMPreviewOwnedFrame &frame)
{
    auto &image = frame.image;
    const MMPixelSurface surface{image.rgba, static_cast<MMI32>(image.width), static_cast<MMI32>(image.height),
                                 static_cast<MMI32>(image.width * 4), 32};
    const auto indices = frame.indices ? std::size_t(image.width) * image.height : 0;
    if (!mm_graphics_movie_frames_present(&impl->state.frames, &impl->state.clock, scene, &surface,
                                          frame.indices, indices))
        throw std::bad_alloc();
}
void MarcusPlayback::InvalidateMovieFrame()
{
    mm_graphics_movie_frames_invalidate(&impl->state.frames);
}
void MarcusPlayback::ForgetMovieFrame()
{
    mm_graphics_movie_frames_forget(&impl->state.frames);
}

int MarcusPlayback::PollMovie(int scene, int playing, int loop, double elapsed, int click,
                              const MMPolledMovieServices &movie, MMPolledMovieResult *result)
{
    const MMPreviewMoviePollServices services{movie, TransitionPalettes(impl->preview), nullptr,
        []() -> MMU32 { return static_cast<MMU32>(SDL_GetTicks()); }};
    const int status = mm_preview_playback_poll_movie(&impl->state, scene, playing, loop, elapsed, click, &services, result);
    if (status == MM_PREVIEW_PLAYBACK_MEMORY)
        throw std::bad_alloc();
    return status;
}
bool MarcusPlayback::Impl::EnterFrame(MMI32 frame, int restoreMusic, double fps, MMPolledFrameWait &wait, Error &error)
{
    PlaybackSoundHost context{preview, audio.get(), error, {}};
    const int status = preview.EnterPlaybackFrame(frame, restoreMusic, fps, &context, PlaybackSoundHost::Play, wait);
    context.Check();
    if (status < 0)
        throw std::bad_alloc();
    return status > 0;
}
bool MarcusPlayback::PollFrame(int playing, double elapsed, int click, int &advance, Error &error)
{
    struct Services
    {
        Impl &host;
        Error &error;
        std::exception_ptr failure;
    } context{*impl, error, {}};
    const auto fonts = mm_caption_font_host_services(impl->captionFonts.get());
    const MMPreviewFramePollServices services{
        &context, &fonts,
        [](void *data, int playing) { mm_sdl_movie_audio_update(static_cast<Services *>(data)->host.audio.get(), playing); },
        [](void *data, MMI32 frame, int restoreMusic, double fps, MMPolledFrameWait *wait) -> int {
            auto &ctx = *static_cast<Services *>(data);
            try { return ctx.host.EnterFrame(frame, restoreMusic, fps, *wait, ctx.error); }
            catch (...) { ctx.failure = std::current_exception(); return 0; }
        },
        [](void *data, int status) -> int {
            auto &ctx = *static_cast<Services *>(data);
            try
            {
                mm_caption_font_host_check(ctx.host.captionFonts.get());
                return Impl::CaptionStatus(status, ctx.error);
            }
            catch (...) { ctx.failure = std::current_exception(); return false; }
        },
        [](void *data) { return mm_sdl_movie_audio_pending(static_cast<Services *>(data)->host.audio.get()); }
    };
    MMPolledPlaybackUpdate update;
    auto &preview = impl->preview;
    const int status = mm_preview_playback_poll_frame(&impl->state, &preview.PlaybackCaptions(), preview.Info().currentFrame,
                                                      playing, elapsed, click, &services, &update);
    if (context.failure)
        std::rethrow_exception(context.failure);
    advance = update.advance;
    return status != 0;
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
