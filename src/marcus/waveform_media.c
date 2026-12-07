#include "waveform_core.h"
#include "sound_sheet.h"
#include "mm/preview_session.h"
#include "sdl_wave.h"
#include <SDL3/SDL_stdinc.h>
#include <math.h>

typedef struct WaveformAudio
{
    const MMPreviewCue *cue;
    MMPreviewSession *session;
    MMPreviewOwnedAudio audio;
    MMAudioSample *sample;
} WaveformAudio;

static void chunk_label(MMU32 type, char label[5])
{
    int i;
    unsigned c;
    for (i = 0; i < 4; ++i)
    {
        c = (type >> (24 - 8 * i)) & 255U;
        label[i] = c >= 32 && c < 127 ? (char)c : '.';
    }
    label[4] = 0;
}

static int read_audio(void *p, const MMPreviewOwnedAudio **audio, char *message, size_t capacity)
{
    WaveformAudio *input = p;
    MMU32 number;
    char type[5];
    const int status = mm_preview_session_sound_owned(input->session, input->cue, &input->audio, &number);
    *audio = &input->audio;
    if (status > 0)
        return 1;
    if (status == -1)
        SDL_snprintf(message, capacity, "Insufficient memory to decode movie audio.");
    else if (status == MM_PREVIEW_SOUND_NOT_READY)
        SDL_snprintf(message, capacity, "Select a scene before reading its sounds.");
    else if (status == MM_PREVIEW_SOUND_MISSING && input->session->has_missing_resource)
    {
        const MMTag *missing = &input->session->missing_resource;
        chunk_label(missing->type, type);
        SDL_snprintf(message, capacity, "Missing source %ld: %s / %08lx. Add the content archive for this source.",
                     (long)missing->sid, type, (unsigned long)missing->number);
    }
    else
    {
        chunk_label(input->cue->type, type);
        SDL_snprintf(message, capacity, "Cannot decode sound %s / %08lx.", type, (unsigned long)number);
    }
    return 0;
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

static int read_peaks(MarcusWaveformCacheState *cache, MMPreviewSession *session, const MMPreviewCue *cue,
                      const MarcusWaveform **envelope, MarcusWaveformInfo *info)
{
    WaveformAudio input = {0};
    MarcusWaveformServices services = {NULL, read_audio, decode_wave};
    int status;
    input.cue = cue;
    input.session = session;
    services.context = &input;
    status = marcus_waveform_cache_peaks(cache, cue, &services, envelope, info);
    mm_audio_sample_release(input.sample);
    mm_preview_owned_audio_dispose(&input.audio);
    return status;
}

int marcus_waveform_read_clip(MarcusWaveformCacheState *cache, MMPreviewSession *session, const MMPreviewCue *cue,
                              double first, double step, int count,
                              MarcusWaveformColumn *columns, MarcusWaveformInfo *info)
{
    const MarcusWaveform *envelope;
    int status = read_peaks(cache, session, cue, &envelope, info);
    if (status > 0)
        marcus_waveform_read(envelope, first, step, count, columns, cue->loop);
    return status;
}

int marcus_waveform_read_asset(MarcusWaveformCacheState *cache, MMPreviewSession *session, const MMPreviewCue *cue,
                               int count, MarcusWaveformColumn *columns,
                               MarcusWaveformInfo *info)
{
    MMMovieAudioTiming length;
    const int status = mm_preview_session_sound_timing(session, cue, session->playback.audio.context,
                                                       mm_sdl_wave_measure, &length);
    if (status == -2)
        return MARCUS_WAVEFORM_SOURCE_FAILURE;
    if (status <= 0)
        return 0;
    return marcus_waveform_read_clip(cache, session, cue, 0, length.seconds > 0 ? length.seconds / count : 1,
                                    count, columns, info);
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

int marcus_waveform_read_schedule(MarcusWaveformCacheState *cache, MMPreviewSession *session, size_t scene,
                                  size_t row, double first, double step,
                                  int count, MarcusWaveformColumn *columns, MarcusWaveformInfo *info)
{
    const MMMovieSoundSchedule *schedule = mm_preview_session_seek_schedule(session);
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
    status = read_peaks(cache, session, &cue, &envelope, info);
    if (status > 0)
    {
        clock.schedule = schedule;
        clock.scene = scene;
        marcus_waveform_read_timeline(envelope, span.start, span.end, first, step, count, columns, cue.loop,
                                      waveform_time, &clock);
    }
    return status;
}

static int valid_request(const MarcusWaveformLive *live, const MarcusWaveformRequest *request)
{
    return live->scene >= 0 && request->columns && request->info && request->count >= 1 && request->count <= 4096;
}

int marcus_waveform_query_clip(const MarcusWaveformLive *live, const MarcusWaveformRequest *request)
{
    const MMMovieSoundSheetCue *row = marcus_sound_sheet_cue(live->sheet, request->row);
    MMPreviewCue cue;

    if (!row || !valid_request(live, request) || !marcus_waveform_valid_window(request->first, request->step))
        return MARCUS_WAVEFORM_CLIP_REQUEST;
    cue = mm_preview_timing_native_cue(&row->source);
    return marcus_waveform_read_clip(live->cache, live->session, &cue, request->first, request->step,
                                     request->count, request->columns, request->info);
}

int marcus_waveform_query_frames(const MarcusWaveformLive *live, const MarcusWaveformRequest *request,
                                 MarcusWaveformRefresh *refresh, void *context)
{
    const MMMovieSoundSchedule *schedule;

    /* Timeline frame numbers may be negative. Clip offsets may not. */
    if (!valid_request(live, request) || !marcus_waveform_valid_window(fabs(request->first), request->step))
        return MARCUS_WAVEFORM_FRAME_REQUEST;
    schedule = mm_preview_session_seek_schedule(live->session);
    if (mm_movie_sound_schedule_size(schedule) <= (size_t)live->scene && !refresh(context, live->scene))
        return MARCUS_WAVEFORM_SHEET_FAILURE;
    if (!marcus_sound_sheet_cue(live->sheet, request->row))
        return MARCUS_WAVEFORM_FRAME_REQUEST;
    return marcus_waveform_read_schedule(live->cache, live->session, (size_t)live->scene, (size_t)request->row,
                                         request->first, request->step, request->count, request->columns, request->info);
}
