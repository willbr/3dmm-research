/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "video_sdl.h"
#include <SDL3/SDL.h>
#include "mm/video_playback.h"
#include <atomic>
namespace KauaiVideo
{
namespace
{
std::atomic<std::uint64_t> opened{0}, started{0}, completed{0}, decoded{0}, queuedAudio{0}, consumedAudio{0};
std::atomic<std::uint64_t> presented{0}, audible{0};
void SDLCALL Postmix(void *, const SDL_AudioSpec *spec, float *buffer, int bytes)
{
    std::uint64_t frames = 0;
    const int count = bytes / static_cast<int>(sizeof(float));
    for (int i = 0; i + spec->channels <= count; i += spec->channels)
        for (int c = 0; c < spec->channels; ++c)
            if (buffer[i + c] > 0.00001f || buffer[i + c] < -0.00001f)
            {
                ++frames;
                break;
            }
    audible += frames;
}
} // namespace
SDLVideoStatistics SDLVideoStats()
{
    return {opened.load(),    started.load(),     completed.load(),     decoded.load(),
            presented.load(), queuedAudio.load(), consumedAudio.load(), audible.load()};
}
void SDLVideoFramePresented()
{
    ++presented;
}
struct SDLPlayback::Impl
{
    AviMovie movie;
    bool initialized = false, audio = false;
    MMVideoDevicePlayback playback;
    static SDL_AudioStream *Device(void *handle)
    {
        return static_cast<SDL_AudioStream *>(handle);
    }
    const MMVideoDeviceServices services{
        this,
        [](void *) {
            const auto ticks = SDL_GetTicksNS();
            return mm_audio_counter(static_cast<MMU32>(ticks), static_cast<MMU32>(ticks >> 32));
        },
        [](void *context, MMI32 time) { return static_cast<Impl *>(context)->movie.FrameForTime(time); },
        [](void *context) -> int {
            auto &initialized = static_cast<Impl *>(context)->initialized;
            if (!initialized)
                initialized = SDL_InitSubSystem(SDL_INIT_AUDIO);
            return initialized;
        },
        [](void *, const MMAviAudio *source) -> void * {
            const SDL_AudioSpec spec{source->bits == 8 ? SDL_AUDIO_U8 : SDL_AUDIO_S16LE,
                                     static_cast<int>(source->channels), static_cast<int>(source->rate)};
            return SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
        },
        [](void *handle, const void *data, MMU32 bytes) -> int {
            return SDL_PutAudioStreamData(Device(handle), data, static_cast<int>(bytes));
        },
        [](void *handle) -> int { return SDL_FlushAudioStream(Device(handle)); },
        [](void *handle) -> int {
            return SDL_SetAudioPostmixCallback(SDL_GetAudioStreamDevice(Device(handle)), Postmix, nullptr);
        },
        [](void *handle, MMI32 *frames, MMI32 *frequency) -> int {
            SDL_AudioSpec spec{};
            int deviceFrames = 0;
            if (!SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(Device(handle)), &spec, &deviceFrames))
                return 0;
            *frames = deviceFrames;
            *frequency = spec.freq;
            return 1;
        },
        [](void *handle, float gain) -> int { return SDL_SetAudioStreamGain(Device(handle), gain); },
        [](void *handle) -> int { return SDL_ResumeAudioStreamDevice(Device(handle)); },
        [](void *handle) -> MMI32 { return SDL_GetAudioStreamQueued(Device(handle)); },
        [](void *handle) { SDL_DestroyAudioStream(Device(handle)); }};
    Impl()
    {
        mm_video_playback_init(&playback);
    }
    ~Impl()
    {
        Stop();
        if (initialized)
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }
    static void Report(const MMVideoDeviceProgress &progress)
    {
        if (progress.consumed)
            consumedAudio += progress.consumed;
        if (progress.status == MM_VIDEO_FINISHED)
            ++completed;
    }
    void Update()
    {
        Report(mm_video_playback_update(&playback, &services));
    }
    void Stop()
    {
        Report(mm_video_playback_stop(&playback, &services));
    }
    bool Play(std::int32_t frame)
    {
        const auto info = movie.Info();
        const auto source = movie.Audio();
        MMVideoDeviceProgress prior;
        const bool success = mm_video_playback_start(&playback, &services, frame, info.frames, movie.TimeForFrame(frame),
                                                     movie.TimeForFrame(info.frames), audio ? &source : nullptr, &prior);
        Report(prior);
        if (!success)
            return false;
        if (playback.clock.queued)
            queuedAudio += playback.clock.queued;
        ++started;
        return true;
    }
};
SDLPlayback::SDLPlayback() : impl(new Impl)
{
}
SDLPlayback::~SDLPlayback() = default;
bool SDLPlayback::Open(const void *data, std::size_t bytes, bool withAudio)
{
    MMMemoryStream source;
    if (mm_memory_stream_init(&source, data, bytes))
        return OpenStream(source.stream, withAudio);
    Close();
    return false;
}
bool SDLPlayback::OpenStream(const MMReadStream &source, bool withAudio)
{
    impl->Stop();
    impl->playback.clock.position = 0;
    if (!impl->movie.OpenPlayback(source))
        return false;
    impl->audio = withAudio;
    ++opened;
    return true;
}
void SDLPlayback::Close()
{
    impl->Stop();
    impl->movie.Reset();
    impl->playback.clock.position = 0;
}
AviInfo SDLPlayback::Info() const
{
    return impl->movie.Info();
}
std::int32_t SDLPlayback::TimeForFrame(std::int32_t frame) const
{
    return impl->movie.TimeForFrame(frame);
}
std::int32_t SDLPlayback::FrameForTime(std::int32_t time) const
{
    return impl->movie.FrameForTime(time);
}
bool SDLPlayback::DecodeFrame(std::int32_t frame, KauaiPixels::DibFrame &out)
{
    if (!impl->movie.DecodeFrame(frame, out))
        return false;
    ++decoded;
    return true;
}
const MMDibFrame *SDLPlayback::CachedFrame(std::int32_t frame)
{
    int refreshed;
    const auto image = impl->movie.CachedFrame(frame, refreshed);
    if (image && refreshed)
        ++decoded;
    return image;
}
bool SDLPlayback::Play(std::int32_t frame)
{
    return impl->Play(frame);
}
bool SDLPlayback::SetGain(float gain)
{
    return mm_video_playback_gain(&impl->playback, &impl->services, gain) != 0;
}
void SDLPlayback::Stop()
{
    impl->Stop();
}
bool SDLPlayback::Playing()
{
    impl->Update();
    return impl->playback.clock.playing;
}
std::int32_t SDLPlayback::Position()
{
    impl->Update();
    return impl->playback.clock.position;
}
} // namespace KauaiVideo
