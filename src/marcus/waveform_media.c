#include "waveform_core.h"
#include "mm/preview_media.h"
#include "mm/preview_scene_sound.h"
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

static int read_cue(MarcusWaveformCacheState *cache, const MMPreviewCue *cue, const MarcusWaveformAudioHost *host,
                    const MarcusWaveform **envelope, MarcusWaveformInfo *info)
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

int marcus_waveform_length(MarcusWaveformCacheState *cache, const MMPreviewCue *cue,
                           const MarcusWaveformAudioHost *host, MarcusWaveformInfo *info)
{
    return read_cue(cache, cue, host, NULL, info);
}

int marcus_waveform_read_clip(MarcusWaveformCacheState *cache, const MMPreviewCue *cue,
                              const MarcusWaveformAudioHost *host, double first, double step, int count,
                              MarcusWaveformColumn *columns, MarcusWaveformInfo *info)
{
    const MarcusWaveform *envelope;
    int status = read_cue(cache, cue, host, &envelope, info);
    if (status > 0)
        marcus_waveform_read(envelope, first, step, count, columns, cue->loop);
    return status;
}

int marcus_waveform_read_asset(MarcusWaveformCacheState *cache, const MMPreviewCue *cue,
                               const MarcusWaveformAudioHost *host, int count, MarcusWaveformColumn *columns,
                               MarcusWaveformInfo *info)
{
    MarcusWaveformInfo length;
    int status = marcus_waveform_length(cache, cue, host, &length);
    if (status <= 0)
        return status;
    return marcus_waveform_read_clip(cache, cue, host, 0, length.seconds > 0 ? length.seconds / count : 1,
                                    count, columns, info);
}

typedef char WaveformTimingKinds[(int)MARCUS_WAVEFORM_SAMPLED == MM_SOUND_CLIP_SAMPLED &&
                                 (int)MARCUS_WAVEFORM_MIDI == MM_SOUND_CLIP_MIDI ? 1 : -1];

int marcus_waveform_timing_cue(const MMPreviewCue *cue, const MarcusWaveformInfo *info, MMMovieTimingCue *out)
{
    if (info->resolved_type > 0xffffffffUL || info->resolved_chunk > 0xffffffffUL ||
        info->resolved_source < (-2147483647L - 1) || info->resolved_source > 2147483647L)
        return 0;
    mm_preview_timing_cue(out, cue);
    out->audio_kind = info->kind;
    out->resolved_type = (MMU32)info->resolved_type;
    out->resolved_chunk = (MMU32)info->resolved_chunk;
    out->resolved_source = (MMI32)info->resolved_source;
    out->seconds = info->seconds;
    return 1;
}

typedef struct WaveformClock
{
    const MMMovieSoundSchedule *schedule;
    size_t scene;
} WaveformClock;

static double waveform_time(const void *p, double frame)
{
    const WaveformClock *clock = p;
    return mm_movie_sound_schedule_time_at(clock->schedule, clock->scene, frame);
}

int marcus_waveform_read_schedule(MarcusWaveformCacheState *cache, const MMMovieSoundSchedule *schedule, size_t scene,
                                  size_t row, const MarcusWaveformAudioHost *host, double first, double step,
                                  int count, MarcusWaveformColumn *columns, MarcusWaveformInfo *info)
{
    MMScheduledSound span;
    MMMovieTimingScene source;
    WaveformClock clock;
    MMPreviewCue cue;
    const MarcusWaveform *envelope;
    int status;
    if (!schedule || scene >= mm_movie_sound_schedule_size(schedule) ||
        row >= mm_movie_sound_schedule_sound_count(schedule, scene))
        return MARCUS_WAVEFORM_OUT_OF_RANGE;
    span = mm_movie_sound_schedule_sound(schedule, scene, row);
    mm_movie_sound_schedule_source(schedule, span.scene, &source);
    cue = mm_preview_timing_native_cue(source.cues + span.source_row);
    status = read_cue(cache, &cue, host, &envelope, info);
    if (status > 0)
    {
        clock.schedule = schedule;
        clock.scene = scene;
        marcus_waveform_read_timeline(envelope, span.start, span.end, first, step, count, columns, cue.loop,
                                      waveform_time, &clock);
    }
    return status;
}
