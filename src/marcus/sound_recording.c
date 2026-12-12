#include "sound_recording.h"
#include "journal_owner.h"
#include "movie_stage.h"
#include "sdl_recording.h"
#include "sdl_wave.h"
#include "waveform_core.h"
#include <SDL3/SDL.h>
#include <stdlib.h>

struct MarcusSoundRecording
{
    MMSdlRecorder *recorder;
    MarcusFileLease *file;
    char *owned_error;
    const char *error;
};

static void clear_error(MarcusSoundRecording *recording)
{
    SDL_free(recording->owned_error);
    recording->owned_error = NULL;
    recording->error = NULL;
}

static int fail(MarcusSoundRecording *recording, const char *message)
{
    if (recording)
    {
        clear_error(recording);
        recording->owned_error = SDL_strdup(message);
        recording->error = recording->owned_error ? recording->owned_error : "Out of memory.";
    }
    return 0;
}

static int save_take(MarcusSoundRecording *recording)
{
    MMU32 bytes;
    const void *wave = mm_sdl_recorder_wave(recording->recorder, &bytes);
    MarcusFileLease *file;
    MMVmmResult staged;

    if (!wave)
        return fail(recording, "No audio was captured. Record for longer and check your microphone.");
    staged = marcus_stage_lease(MARCUS_WORKING_RECORDING, NULL, NULL, NULL, &file);
    if (staged != MM_VMM_OK)
        return fail(recording, staged == MM_VMM_NO_MEMORY ? "Out of memory." :
                    "Cannot prepare a new movie working file.");
    if (!SDL_SaveFile(marcus_file_lease_path(file), wave, bytes))
    {
        fail(recording, SDL_GetError());
        marcus_file_lease_release(file);
        return 0;
    }
    marcus_file_lease_release(recording->file);
    recording->file = file;
    clear_error(recording);
    return 1;
}

MarcusSoundRecording *sound_recording_create(void)
{
    return calloc(1, sizeof(MarcusSoundRecording));
}

void sound_recording_destroy(MarcusSoundRecording *recording)
{
    if (recording)
    {
        mm_sdl_recorder_destroy(recording->recorder);
        marcus_file_lease_release(recording->file);
        SDL_free(recording->owned_error);
        free(recording);
    }
}

int sound_recording_start(MarcusSoundRecording *recording, unsigned long max_ms)
{
    MMSdlRecorder *next = NULL;
    const char *message;

    if (!recording || recording->recorder || !max_ms || max_ms > 180000)
        return fail(recording, "Choose a recording length between 1 ms and 3 minutes.");
    SDL_ClearError();
    if (!mm_sdl_recorder_open(&next, 48000, 1, 16, (MMU32)max_ms) || !mm_sdl_recorder_start(next))
    {
        message = SDL_GetError();
        fail(recording, *message ? message :
             "Cannot start the default microphone. Check your input device and microphone access.");
        mm_sdl_recorder_destroy(next);
        return 0;
    }
    recording->recorder = next;
    marcus_file_lease_release(recording->file);
    recording->file = NULL;
    clear_error(recording);
    return 1;
}

int sound_recording_stop(MarcusSoundRecording *recording)
{
    int saved;
    if (!recording)
        return 0;
    if (!recording->recorder)
        return recording->file != NULL;

    if (mm_sdl_recorder_stop(recording->recorder))
        saved = save_take(recording);
    else
        saved = fail(recording, "Microphone recording failed. Check your input device and try again.");
    mm_sdl_recorder_destroy(recording->recorder);
    recording->recorder = NULL;
    return saved;
}

int sound_recording_poll(MarcusSoundRecording *recording)
{
    if (!recording)
        return -1;
    if (!recording->recorder)
        return recording->error ? -1 : 0;
    if (mm_sdl_recorder_recording(recording->recorder))
        return 1;
    return sound_recording_stop(recording) ? 0 : -1;
}

const char *sound_recording_error(const MarcusSoundRecording *recording)
{
    if (!recording)
        return "Cannot allocate the sound recorder.";
    return recording->error ? recording->error : "";
}

const char *sound_recording_path(const MarcusSoundRecording *recording)
{
    return recording && recording->file ? marcus_file_lease_path(recording->file) : "";
}

int sound_recording_waveform(MarcusSoundRecording *recording, int count, MarcusWaveformColumn *columns, double *seconds)
{
    size_t bytes;
    void *data;
    MMAudioSample *sample;
    MarcusWaveform peaks = {0};
    int decoded, built;

    if (!recording || !recording->file || !columns || !seconds || count < 1 || count > 4096)
        return 0;
    data = SDL_LoadFile(sound_recording_path(recording), &bytes);
    if (!data)
        return fail(recording, SDL_GetError());
    decoded = mm_sdl_wave_decode(data, bytes, &sample);
    SDL_free(data);
    if (!decoded)
        return fail(recording, "Cannot read the recorded audio.");
    built = marcus_waveform_build(&peaks, mm_audio_sample_data(sample), mm_audio_sample_frames(sample));
    mm_audio_sample_release(sample);
    if (!built)
        return fail(recording, "Out of memory.");
    *seconds = marcus_waveform_seconds(&peaks);
    marcus_waveform_read(&peaks, 0, *seconds / count, count, columns, 0);
    marcus_waveform_dispose(&peaks);
    return 1;
}
