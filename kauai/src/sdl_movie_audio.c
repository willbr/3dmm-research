#include "sdl_movie_audio.h"
#include "midi_synth.h"
#include "sdl_audio_output.h"
#include "sdl_wave.h"
#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

struct MMSdlMovieAudio
{
    MMMovieAudio *mixer;
    MMMovieAudioCache *clips;
    SDL_Mutex *mutex;
    MMSdlAudioOutput *output;
    const char *fallback_bank;
    void *bank;
    size_t bank_bytes;
    int auditioning;
    MMSdlPreviewAudioError preview_error;
};

static void render_output(void *p, float *buffer, size_t frames)
{
    MMSdlMovieAudio *audio = p;
    SDL_LockMutex(audio->mutex);
    mm_movie_audio_render(audio->mixer, buffer, frames);
    SDL_UnlockMutex(audio->mutex);
}

typedef struct AudioDeviceError
{
    char *message;
    size_t capacity;
} AudioDeviceError;

static void report_device_error(void *p, int initializing, const char *detail)
{
    AudioDeviceError *error = p;
    SDL_snprintf(error->message, error->capacity, initializing ? "Cannot initialize movie audio: %s"
                                                                : "Cannot open movie audio output: %s", detail);
}
static int open_device(MMSdlMovieAudio *audio, char *error, size_t capacity)
{
    AudioDeviceError report;
    report.message = error;
    report.capacity = capacity;
    return mm_sdl_audio_output_open(audio->output, &report, report_device_error);
}

MMSdlMovieAudio *mm_sdl_movie_audio_create(const char *fallback_bank)
{
    MMSdlMovieAudio *audio = SDL_calloc(1, sizeof(*audio));
    if (!audio)
        return NULL;
    audio->fallback_bank = fallback_bank;
    audio->mutex = SDL_CreateMutex();
    audio->mixer = mm_movie_audio_create();
    audio->clips = mm_movie_audio_cache_create(256UL * 1024UL * 1024UL);
    audio->output = mm_sdl_audio_output_create(audio, render_output, MM_MOVIE_AUDIO_BLOCK_FRAMES);
    if (!audio->mutex || !audio->mixer || !audio->clips || !audio->output)
    {
        mm_sdl_movie_audio_destroy(audio);
        return NULL;
    }
    return audio;
}

void mm_sdl_movie_audio_destroy(MMSdlMovieAudio *audio)
{
    if (!audio)
        return;
    mm_sdl_audio_output_destroy(audio->output);
    mm_movie_audio_destroy(audio->mixer);
    mm_movie_audio_cache_destroy(audio->clips);
    SDL_free(audio->bank);
    SDL_DestroyMutex(audio->mutex);
    SDL_free(audio);
}

void mm_sdl_movie_audio_clear(MMSdlMovieAudio *audio)
{
    SDL_LockMutex(audio->mutex);
    mm_movie_audio_clear(audio->mixer);
    SDL_UnlockMutex(audio->mutex);
    /* SDL can hold the stream lock while calling feed. */
    mm_sdl_audio_output_clear(audio->output);
    mm_movie_audio_cache_clear(audio->clips);
}

void mm_sdl_movie_audio_cut(MMSdlMovieAudio *audio)
{
    SDL_LockMutex(audio->mutex);
    mm_movie_audio_cut(audio->mixer);
    SDL_UnlockMutex(audio->mutex);
}

void mm_sdl_movie_audio_suspend(MMSdlMovieAudio *audio, int suspended)
{
    SDL_LockMutex(audio->mutex);
    mm_movie_audio_suspend(audio->mixer, suspended);
    SDL_UnlockMutex(audio->mutex);
}

void mm_sdl_movie_audio_stop(MMSdlMovieAudio *audio)
{
    audio->auditioning = 0;
    mm_sdl_movie_audio_suspend(audio, 1);
    mm_sdl_movie_audio_clear(audio);
}

void mm_sdl_movie_audio_update(MMSdlMovieAudio *audio, int playing)
{
    if (playing && audio->auditioning)
    {
        mm_sdl_movie_audio_clear(audio);
        audio->auditioning = 0;
    }
    SDL_LockMutex(audio->mutex);
    mm_movie_audio_collect(audio->mixer);
    if (audio->auditioning && !mm_movie_audio_pending(audio->mixer))
        audio->auditioning = 0;
    mm_movie_audio_suspend(audio->mixer, !playing && !audio->auditioning);
    SDL_UnlockMutex(audio->mutex);
}

int mm_sdl_movie_audio_pending(MMSdlMovieAudio *audio)
{
    int result;
    SDL_LockMutex(audio->mutex);
    result = mm_movie_audio_pending(audio->mixer);
    SDL_UnlockMutex(audio->mutex);
    return result;
}

int mm_sdl_movie_audio_auditioning(MMSdlMovieAudio *audio)
{
    return audio->auditioning && mm_sdl_movie_audio_pending(audio);
}

int mm_sdl_movie_audio_set_mix(MMSdlMovieAudio *audio, MMAudioCounter lane, int muted, int solo)
{
    int result;
    SDL_LockMutex(audio->mutex);
    result = mm_movie_audio_set_mix(audio->mixer, lane, muted, solo);
    SDL_UnlockMutex(audio->mutex);
    return result;
}

void mm_sdl_movie_audio_track_mix(MMSdlMovieAudio *audio, MMAudioCounter lane, int *muted, int *solo, int *audible)
{
    SDL_LockMutex(audio->mutex);
    mm_movie_audio_track_mix(audio->mixer, lane, muted, solo, audible);
    SDL_UnlockMutex(audio->mutex);
}

void mm_sdl_movie_audio_reset_mix(MMSdlMovieAudio *audio)
{
    SDL_LockMutex(audio->mutex);
    mm_movie_audio_reset_mix(audio->mixer);
    SDL_UnlockMutex(audio->mutex);
}

int mm_sdl_movie_audio_mix_active(MMSdlMovieAudio *audio)
{
    int result;
    SDL_LockMutex(audio->mutex);
    result = mm_movie_audio_mix_active(audio->mixer);
    SDL_UnlockMutex(audio->mutex);
    return result;
}

void mm_sdl_movie_audio_mute(MMSdlMovieAudio *audio, int muted)
{
    SDL_LockMutex(audio->mutex);
    mm_movie_audio_mute(audio->mixer, muted);
    SDL_UnlockMutex(audio->mutex);
}

void mm_sdl_movie_audio_stats(MMSdlMovieAudio *audio, MMMovieAudioStats *stats)
{
    SDL_LockMutex(audio->mutex);
    mm_movie_audio_stats(audio->mixer, stats);
    SDL_UnlockMutex(audio->mutex);
}

static const void *instrument_bank(MMSdlMovieAudio *audio, size_t *bytes)
{
    const char *base;
    char *path;
    if (!audio->bank)
    {
        base = SDL_GetBasePath();
        if (SDL_asprintf(&path, "%sassets/GeneralUserGS.sf2", base ? base : "") >= 0)
        {
            audio->bank = SDL_LoadFile(path, &audio->bank_bytes);
            SDL_free(path);
        }
        if (!audio->bank && audio->fallback_bank)
            audio->bank = SDL_LoadFile(audio->fallback_bank, &audio->bank_bytes);
        if (!audio->bank_bytes)
        {
            SDL_free(audio->bank);
            audio->bank = NULL;
        }
    }
    *bytes = audio->bank_bytes;
    return audio->bank;
}

typedef struct AudioLoad
{
    MMSdlMovieAudio *audio;
    MMPreviewSession *session;
    const MMPreviewCue *cue;
    MMSdlPreviewAudioError *error;
} AudioLoad;

static void release_sample(void *p)
{
    mm_audio_sample_release(p);
}

static int load_media(void *p, MMMovieAudioMedia *out)
{
    AudioLoad *load = p;
    MMPreviewOwnedAudio input = {0};
    MMAudioSample *sample = NULL;
    int ok;
    load->error->read_status = mm_preview_session_sound_owned(load->session, load->cue, &input, &load->error->number);
    ok = load->error->read_status > 0;
    if (!ok)
        goto done;
    out->clip.source = input.source;
    out->clip.type = input.type;
    out->clip.number = input.number;
    if (!input.silent && input.midi)
    {
        out->clip.midi_events = input.event_count;
        out->events = (const MMMovieAudioEvent *)input.payload.data;
        /* The preview receiver uses the default C heap. Hand its rows to the cache. */
        out->owner = input.payload.data;
        out->release = free;
        input.payload.data = NULL;
    }
    else
    {
        if (!input.silent && !mm_sdl_wave_decode(input.payload.data, input.wave_bytes, &sample))
        {
            SDL_snprintf(load->error->message, sizeof(load->error->message), "Cannot decode movie WAVE audio: %s", SDL_GetError());
            ok = 0;
            goto done;
        }
        if (sample)
        {
            out->clip.stereo = mm_audio_sample_data(sample);
            out->clip.sample_frames = mm_audio_sample_frames(sample);
        }
        out->owner = sample;
        out->release = release_sample;
    }
done:
    mm_preview_owned_audio_dispose(&input);
    return ok;
}

static int load_synth(void *p, MMMovieAudioSynth *out)
{
    AudioLoad *load = p;
    size_t bytes;
    const void *bank = instrument_bank(load->audio, &bytes);
    MMMidiSynth *synth = mm_midi_synth_load(bank, bytes, MM_AUDIO_MIX_RATE);
    if (!synth)
    {
        SDL_snprintf(load->error->message, sizeof(load->error->message), "%s", "Cannot load the General MIDI instrument bank (assets/GeneralUserGS.sf2).");
        return 0;
    }
    out->owner = synth;
    out->release = mm_midi_synth_destroy;
    out->message = mm_midi_synth_message;
    out->render = mm_midi_synth_render;
    out->reset = mm_midi_synth_reset;
    return 1;
}

static int submit_preview_audio(MMSdlMovieAudio *audio, MMPreviewSession *session, const MMPreviewCue *sound,
                                MMAudioCounter offset, int audition, MMSdlPreviewAudioError *error)
{
    MMMovieAudioKey key;
    MMMovieAudioVoice *voice;
    AudioLoad load;
    MMMovieAudioDecode decode = {NULL, load_media, load_synth};
    int submitted, status;
    load.audio = audio;
    load.session = session;
    load.cue = sound;
    load.error = error;
    decode.context = &load;
    key.source = sound->source;
    key.type = sound->type;
    key.number = sound->number;
    key.scene = sound->source == 0 ? (sound->scene_type ? sound->scene_number : session->live.status.asset_number) : 0;
    key.child = sound->child;
    status = mm_movie_audio_cache_voice(audio->clips, sound->silent ? NULL : &key, &decode, offset, sound->volume,
                                       sound->loop && !audition, &voice);
    if (status != MM_MOVIE_AUDIO_CACHE_OK)
        return status;
    if (voice && !open_device(audio, error->message, sizeof(error->message)))
    {
        mm_movie_audio_voice_destroy(voice);
        return MM_SDL_MOVIE_AUDIO_DEVICE;
    }
    SDL_LockMutex(audio->mutex);
    submitted = mm_movie_audio_submit(audio->mixer, mm_movie_audio_lane(sound->actor_sound, sound->actor, sound->style),
                                      sound->queue && !audition, voice);
    if (submitted && audition)
    {
        audio->auditioning = 1;
        mm_movie_audio_suspend(audio->mixer, 0);
    }
    SDL_UnlockMutex(audio->mutex);
    return submitted ? MM_MOVIE_AUDIO_CACHE_OK : MM_MOVIE_AUDIO_CACHE_MEMORY;
}

static int preview_audio(MMSdlMovieAudio *audio, MMPreviewSession *session, const MMPreviewCue *cue,
                          MMAudioCounter offset, int audition)
{
    MMSdlPreviewAudioError error = {0};
    error.type = cue->type;
    error.number = cue->number;
    error.read_status = 1;
    error.status = submit_preview_audio(audio, session, cue, offset, audition, &error);
    if (error.status != MM_MOVIE_AUDIO_CACHE_OK && audio->preview_error.status == MM_MOVIE_AUDIO_CACHE_OK)
        audio->preview_error = error;
    return error.status == MM_MOVIE_AUDIO_CACHE_OK;
}

static int play_preview_audio(void *context, MMPreviewSession *session, const MMPreviewCue *cue, MMAudioCounter offset)
{
    return preview_audio(context, session, cue, offset, 0);
}

static int audition_preview_audio(void *context, MMPreviewSession *session, const MMPreviewCue *cue)
{
    const MMAudioCounter offset = {0};
    return preview_audio(context, session, cue, offset, 1);
}

int mm_sdl_movie_audio_take_preview_error(MMSdlMovieAudio *audio, MMSdlPreviewAudioError *error)
{
    *error = audio->preview_error;
    memset(&audio->preview_error, 0, sizeof(audio->preview_error));
    return error->status != MM_MOVIE_AUDIO_CACHE_OK;
}

static void update_preview_audio(void *context, int playing) { mm_sdl_movie_audio_update(context, playing); }
static int pending_preview_audio(void *context) { return mm_sdl_movie_audio_pending(context); }
static void cut_preview_audio(void *context) { mm_sdl_movie_audio_cut(context); }
static void stop_preview_audio(void *context) { mm_sdl_movie_audio_stop(context); }
static void clear_preview_audio(void *context) { mm_sdl_movie_audio_clear(context); }

static int measure_preview_wave(void *context, const unsigned char *data, size_t bytes, double *seconds)
{
    (void)context;
    return mm_sdl_wave_seconds(data, bytes, seconds);
}

MMPreviewPlaybackAudio mm_sdl_movie_audio_preview(MMSdlMovieAudio *audio)
{
    MMPreviewPlaybackAudio binding = {NULL, play_preview_audio, update_preview_audio, pending_preview_audio,
                                      cut_preview_audio, stop_preview_audio, measure_preview_wave, clear_preview_audio,
                                      audition_preview_audio};
    binding.context = audio;
    return binding;
}
