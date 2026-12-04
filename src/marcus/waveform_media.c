#include "waveform_core.h"
#include "mm/preview_media.h"
#include "sdl_wave.h"

typedef struct WaveformAudio
{
    const MMPreviewCue *cue;
    const MarcusWaveformAudioHost *host;
    MMPreviewOwnedAudio audio;
    MMAudioSample *sample;
} WaveformAudio;

static int read_audio(void *p, MarcusWaveformMedia *media, char *message, size_t capacity)
{
    WaveformAudio *input = p;
    const MarcusWaveformAudioHost *host = input->host;
    const int status = host->read(host->context, input->cue, &input->audio, message, capacity);
    if (status < 0)
        return status;
    media->source = input->audio.source;
    media->type = input->audio.type;
    media->number = input->audio.number;
    media->last_midi_ms = mm_preview_owned_audio_midi_end(&input->audio);
    media->midi = input->audio.midi;
    media->silent = input->audio.silent;
    return status;
}

static int measure_wave(void *p, double *seconds)
{
    const WaveformAudio *input = p;
    return mm_sdl_wave_seconds(input->audio.payload.data, input->audio.wave_bytes, seconds);
}

static int decode_wave(void *p, const float **stereo, size_t *frames)
{
    WaveformAudio *input = p;
    MMAudioSample *sample;
    if (!mm_sdl_wave_decode(input->audio.payload.data, input->audio.wave_bytes, &sample))
        return 0;
    mm_audio_sample_release(input->sample);
    input->sample = sample;
    *stereo = mm_audio_sample_data(sample);
    *frames = mm_audio_sample_frames(sample);
    return 1;
}

int marcus_waveform_read_cue(MarcusWaveformCacheState *cache, const MMPreviewCue *cue,
                             const MarcusWaveformAudioHost *host, const MarcusWaveform **envelope,
                             MarcusWaveformInfo *info)
{
    WaveformAudio input = {0};
    MarcusWaveformServices services = {NULL, read_audio, measure_wave, decode_wave};
    int status;
    input.cue = cue;
    input.host = host;
    services.context = &input;
    status = envelope ? marcus_waveform_cache_peaks(cache, cue, &services, envelope, info) :
                        marcus_waveform_cache_length(cache, cue, &services, info);
    mm_audio_sample_release(input.sample);
    mm_preview_owned_audio_dispose(&input.audio);
    return status;
}
