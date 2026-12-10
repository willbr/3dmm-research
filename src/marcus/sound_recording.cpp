// Narrow C bridge to the shared Studio microphone recorder and private files.
#include "sound_recording.h"
#include "movie_input.h"
#include "sdl_recording.h"
#include "sdl_wave.h"
#include "waveform_core.h"
#include <SDL3/SDL.h>
#include <exception>
#include <string>

struct MarcusSoundRecording
{
    std::unique_ptr<MMSdlRecorder, decltype(&mm_sdl_recorder_destroy)> recorder{nullptr, mm_sdl_recorder_destroy};
    MarcusFileRef file{nullptr, marcus_file_lease_release};
    std::string path, error;
};
namespace {
int Fail(MarcusSoundRecording *r, const char *message)
{ if (r) r->error = message; return 0; }
int Finish(MarcusSoundRecording *r)
{
    if (!r) return 0;
    if (!r->recorder) return !r->path.empty();
    if (!mm_sdl_recorder_stop(r->recorder.get()))
    { r->recorder.reset(); return Fail(r, "Microphone recording failed. Check your input device and try again."); }
    MMU32 bytes;
    const auto wave = mm_sdl_recorder_wave(r->recorder.get(), &bytes);
    if (!wave)
    { r->recorder.reset(); return Fail(r, "No audio was captured. Record for longer and check your microphone."); }
    try
    {
        auto file = MarcusCreateWorkingFile(MARCUS_WORKING_RECORDING);
        const auto path = marcus_file_lease_path(file.get());
        if (!SDL_SaveFile(path, wave, bytes))
        { r->recorder.reset(); return Fail(r, SDL_GetError()); }
        r->recorder.reset(); r->file = std::move(file); r->path = path; r->error.clear(); return 1;
    }
    catch (const std::exception &e) { r->recorder.reset(); return Fail(r, e.what()); }
}
}
extern "C" {
MarcusSoundRecording *sound_recording_create()
{ try { return new MarcusSoundRecording; } catch (...) { return nullptr; } }
void sound_recording_destroy(MarcusSoundRecording *r) { delete r; }
int sound_recording_start(MarcusSoundRecording *r, unsigned long maxMs)
{
    if (!r || r->recorder || !maxMs || maxMs > 180000) return Fail(r, "Choose a recording length between 1 ms and 3 minutes.");
    try
    {
        SDL_ClearError();
        MMSdlRecorder *opened = nullptr;
        mm_sdl_recorder_open(&opened, 48000, 1, 16, static_cast<MMU32>(maxMs));
        decltype(r->recorder) next(opened, mm_sdl_recorder_destroy);
        if (!mm_sdl_recorder_start(next.get()))
            return Fail(r, *SDL_GetError() ? SDL_GetError() : "Cannot start the default microphone. Check your input device and microphone access.");
        r->recorder = std::move(next); r->file.reset(); r->path.clear(); r->error.clear(); return 1;
    }
    catch (const std::exception &e) { return Fail(r, e.what()); }
}
int sound_recording_poll(MarcusSoundRecording *r)
{
    if (!r) return -1;
    if (!r->recorder) return r->error.empty() ? 0 : -1;
    try { if (mm_sdl_recorder_recording(r->recorder.get())) return 1; return Finish(r) ? 0 : -1; }
    catch (const std::exception &e) { r->recorder.reset(); Fail(r, e.what()); return -1; }
}
int sound_recording_stop(MarcusSoundRecording *r) { return Finish(r); }
const char *sound_recording_error(const MarcusSoundRecording *r) { return r ? r->error.c_str() : "Cannot allocate the sound recorder."; }
const char *sound_recording_path(const MarcusSoundRecording *r) { return r ? r->path.c_str() : ""; }
int sound_recording_waveform(MarcusSoundRecording *r, int count, MarcusWaveformColumn *columns, double *seconds)
{
    if (!r || r->path.empty() || !columns || !seconds || count < 1 || count > 4096) return 0;
    try
    {
        std::size_t bytes; auto data = SDL_LoadFile(r->path.c_str(), &bytes);
        if (!data) return Fail(r, SDL_GetError());
        std::unique_ptr<void, decltype(&SDL_free)> owned(data, SDL_free);
        MMAudioSample *sample;
        if (!mm_sdl_wave_decode(data, bytes, &sample)) return Fail(r, "Cannot read the recorded audio.");
        const std::unique_ptr<MMAudioSample, decltype(&mm_audio_sample_release)> sound(sample, mm_audio_sample_release);
        MarcusWaveform peaks{};
        const std::unique_ptr<MarcusWaveform, decltype(&marcus_waveform_dispose)> owner(&peaks, marcus_waveform_dispose);
        if (!marcus_waveform_build(&peaks, mm_audio_sample_data(sound.get()), mm_audio_sample_frames(sound.get())))
            throw std::bad_alloc();
        *seconds = marcus_waveform_seconds(&peaks);
        marcus_waveform_read(&peaks, 0, *seconds / count, count, columns, 0);
        return 1;
    }
    catch (const std::exception &e) { return Fail(r, e.what()); }
}
}
