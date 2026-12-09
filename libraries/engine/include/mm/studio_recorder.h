#ifndef MM_ENGINE_STUDIO_RECORDER_H
#define MM_ENGINE_STUDIO_RECORDER_H

#include "clock.h"
#include "movie_sound.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMStudioRecorderDevice
{
    MM_STUDIO_RECORDER_START, MM_STUDIO_RECORDER_STOP, MM_STUDIO_RECORDER_PLAY,
    MM_STUDIO_RECORDER_RECORDING, MM_STUDIO_RECORDER_PLAYING, MM_STUDIO_RECORDER_HAVE_SOUND
} MMStudioRecorderDevice;

typedef enum MMStudioRecorderEffect
{
    MM_STUDIO_RECORDER_START_CLOCK, MM_STUDIO_RECORDER_ALARM, MM_STUDIO_RECORDER_METER,
    MM_STUDIO_RECORDER_RECORD_BUTTON, MM_STUDIO_RECORDER_PLAY_BUTTON,
    MM_STUDIO_RECORDER_BUSY, MM_STUDIO_RECORDER_MISSING_NAME
} MMStudioRecorderEffect;

typedef enum MMStudioRecordingFileEffect
{
    MM_STUDIO_RECORDING_READ_NAME, MM_STUDIO_RECORDING_TEMP_PATH, MM_STUDIO_RECORDING_WRITE_WAVE,
    MM_STUDIO_RECORDING_SELECT_SOUND, MM_STUDIO_RECORDING_CLOSE_WAVE, MM_STUDIO_RECORDING_DELETE_WAVE
} MMStudioRecordingFileEffect;

typedef struct MMStudioRecorder
{
    MMU32 started_at;
    int recording, playing;
    MMI32 style;
} MMStudioRecorder;

typedef struct MMStudioRecorderServices
{
    void *context;
    int (*open)(void *, MMI32 rate, MMI32 channels, MMI32 bytes_per_sample, MMU32 duration_ms);
    int (*device)(void *, MMStudioRecorderDevice);
    int (*time)(void *, MMU32 *milliseconds);
    int (*effect)(void *, MMStudioRecorderEffect, MMI32 value);
} MMStudioRecorderServices;

typedef struct MMStudioRecordingFileServices
{
    void *context;
    int (*effect)(void *, MMStudioRecordingFileEffect, MMI32 style, MMU32 *chunk);
    int (*open_wave)(void *, struct MMSoundFileImport *);
    MMMovieSoundScope with_sound_save;
} MMStudioRecordingFileServices;

/* Services return positive on success or true, zero on refusal or false,
 * and negative on fatal error. READ_NAME returns whether a name was entered.
 * A successful open_wave lends its input until CLOSE_WAVE. On failure it
 * releases any reader itself. After obtaining a temporary path, the importer
 * deletes any WAVE created there on every exit.
 * An empty name reports an error and clears dismiss so the take can be retried. */
int mm_studio_recorder_init(MMStudioRecorder *, int speech, const MMStudioRecorderServices *);
int mm_studio_recorder_record(MMStudioRecorder *, const MMStudioRecorderServices *);
int mm_studio_recorder_preview(MMStudioRecorder *, const MMStudioRecorderServices *);
int mm_studio_recorder_alarm(MMStudioRecorder *, const MMStudioRecorderServices *);
int mm_studio_recorder_accept(MMStudioRecorder *, int *dismiss, const MMStudioRecorderServices *,
                              const MMStudioRecordingFileServices *);

#ifdef __cplusplus
}
#endif
#endif
