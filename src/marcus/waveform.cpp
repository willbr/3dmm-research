#include "waveform.h"
#include "mm/preview_media.h"
#include <cstdio>
#include <exception>
#include <new>
#include <stdexcept>

namespace
{
struct PreviewAudioHost
{
    MM::Preview &preview;
    std::exception_ptr failure{};

    static int Read(void *context, const MMPreviewCue *cue, MMPreviewOwnedAudio *audio, char *message,
                    std::size_t capacity)
    {
        auto &host = *static_cast<PreviewAudioHost *>(context);
        try
        {
            MM::Error error;
            if (host.preview.ReadSoundCueOwned(*cue, *audio, error))
                return 1;
            std::snprintf(message, capacity, "%s", error.message.c_str());
            return 0;
        }
        catch (...)
        {
            host.failure = std::current_exception();
            return -1;
        }
    }

    void Check(int status) const
    {
        if (failure)
            std::rethrow_exception(failure);
        if (status == MARCUS_WAVEFORM_OUT_OF_RANGE)
            throw std::out_of_range("Movie sound cue is outside the schedule.");
        if (status <= 0)
            throw std::bad_alloc();
    }
};
} // namespace

MarcusWaveformEnvelope::~MarcusWaveformEnvelope()
{
    marcus_waveform_dispose(&wave);
}
void MarcusWaveformEnvelope::Build(const float *stereo, std::size_t frameCount)
{
    if (!marcus_waveform_build(&wave, stereo, frameCount))
        throw std::bad_alloc();
}
void MarcusWaveformEnvelope::Read(double first, double step, int count, MarcusWaveformColumn *columns, bool repeat) const
{
    marcus_waveform_read(&wave, first, step, count, columns, repeat);
}
double MarcusWaveformEnvelope::Seconds() const
{
    return marcus_waveform_seconds(&wave);
}

MarcusWaveformCache::~MarcusWaveformCache()
{
    Clear();
}
void MarcusWaveformCache::Clear()
{
    marcus_waveform_cache_clear(&cache);
}
void MarcusWaveformCache::Load(MM::Preview &preview, const MM::PreviewSoundCue &cue, const MarcusWaveform **wave,
                               MarcusWaveformInfo &info)
{
    PreviewAudioHost reader{preview};
    const MarcusWaveformAudioHost host{&reader, PreviewAudioHost::Read};
    const auto native = cue.Native();
    reader.Check(marcus_waveform_read_cue(&cache, &native, &host, wave, &info));
}
MarcusWaveformInfo MarcusWaveformCache::Length(MM::Preview &preview, const MM::PreviewSoundCue &cue)
{
    MarcusWaveformInfo info;
    Load(preview, cue, nullptr, info);
    return info;
}
const MarcusWaveform *MarcusWaveformCache::Peaks(MM::Preview &preview, const MM::PreviewSoundCue &cue,
                                                 MarcusWaveformInfo &info)
{
    const MarcusWaveform *wave;
    Load(preview, cue, &wave, info);
    return wave;
}
void MarcusWaveformCache::Read(MM::Preview &preview, const MM::PreviewSoundCue &cue, double first,
                               double step, int count, MarcusWaveformColumn *columns, MarcusWaveformInfo &info)
{
    const auto wave = Peaks(preview, cue, info);
    marcus_waveform_read(wave, first, step, count, columns, cue.loop);
}
void MarcusWaveformCache::ReadFrames(MM::Preview &preview, const MMMovieSoundSchedule *schedule, std::size_t scene,
                                    std::size_t row, double first, double step, int count,
                                    MarcusWaveformColumn *columns, MarcusWaveformInfo &info)
{
    PreviewAudioHost reader{preview};
    const MarcusWaveformAudioHost host{&reader, PreviewAudioHost::Read};
    reader.Check(marcus_waveform_read_schedule(&cache, schedule, scene, row, &host, first, step, count, columns, &info));
}
