/* Studio recording easel policy converted from esl.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/studio_recorder.h"
#include "mm/sound_resource.h"

enum
{
    RECORD_DURATION = 10 * MM_CLOCK_MILLISECONDS_PER_SECOND,
    METER_INTERVAL = MM_CLOCK_TICKS_PER_SECOND / 10
};

#define DEVICE(action) s->device(s->context, MM_STUDIO_RECORDER_##action)
#define EFFECT(action, value) s->effect(s->context, MM_STUDIO_RECORDER_##action, value)

int mm_studio_recorder_init(MMStudioRecorder *recorder, int speech, const MMStudioRecorderServices *s)
{
    int status;
    recorder->started_at = 0;
    recorder->recording = recorder->playing = 0;
    recorder->style = speech ? MM_SOUND_STYLE_SPEECH : MM_SOUND_STYLE_EFFECT;
    status = s->open(s->context, 11025, 1, 1, RECORD_DURATION);
    if (status == 0)
    {
        status = EFFECT(BUSY, 0);
        return status < 0 ? status : 0;
    }
    if (status > 0)
        status = EFFECT(START_CLOCK, 0);
    if (status > 0)
        status = EFFECT(METER, 0);
    return status;
}

static int update_meter(const MMStudioRecorder *recorder, const MMStudioRecorderServices *s)
{
    MMU32 now, elapsed;
    int status = s->time(s->context, &now);
    if (status <= 0)
        return status;
    elapsed = now - recorder->started_at;
    if (elapsed > 0x7fffffffUL)
        elapsed = 0;
    /* The original meter uses an exclusive upper bound of 100. */
    return EFFECT(METER, elapsed >= RECORD_DURATION ? 99 : (MMI32)(elapsed * 100 / RECORD_DURATION));
}

static int stop(int *active, MMStudioRecorderEffect button, const MMStudioRecorderServices *s)
{
    int status = DEVICE(STOP);
    if (status > 0)
    {
        *active = 0;
        status = s->effect(s->context, button, 0);
    }
    return status;
}

int mm_studio_recorder_record(MMStudioRecorder *recorder, const MMStudioRecorderServices *s)
{
    int status;
    if (recorder->recording)
    {
        status = stop(&recorder->recording, MM_STUDIO_RECORDER_RECORD_BUTTON, s);
        return status < 0 ? status : 1;
    }
    status = DEVICE(START);
    if (status == 0)
    {
        status = EFFECT(RECORD_BUTTON, 0);
        if (status >= 0)
            status = EFFECT(BUSY, 0);
        return status < 0 ? status : 0;
    }
    if (status > 0)
        status = s->time(s->context, &recorder->started_at);
    if (status <= 0)
        return status;
    recorder->recording = 1;
    return EFFECT(ALARM, 0);
}

int mm_studio_recorder_preview(MMStudioRecorder *recorder, const MMStudioRecorderServices *s)
{
    int status;
    if (recorder->recording)
    {
        status = stop(&recorder->recording, MM_STUDIO_RECORDER_RECORD_BUTTON, s);
        if (status < 0)
            return status;
        if (recorder->recording)
        {
            status = EFFECT(RECORD_BUTTON, 1);
            if (status < 0)
                return status;
        }
    }
    status = recorder->recording ? 0 : DEVICE(HAVE_SOUND);
    if (status == 0)
        status = EFFECT(PLAY_BUTTON, 0);
    else if (status > 0 && recorder->playing)
        status = stop(&recorder->playing, MM_STUDIO_RECORDER_PLAY_BUTTON, s);
    else if (status > 0)
    {
        status = DEVICE(PLAY);
        if (status > 0)
        {
            recorder->playing = 1;
            return EFFECT(ALARM, 0);
        }
    }
    return status < 0 ? status : 1;
}

int mm_studio_recorder_alarm(MMStudioRecorder *recorder, const MMStudioRecorderServices *s)
{
    int was_recording = recorder->recording, was_playing = recorder->playing;
    int status = was_recording ? update_meter(recorder, s) : 1;
    if (status >= 0)
        status = DEVICE(RECORDING);
    if (status < 0)
        return status;
    recorder->recording = status != 0;
    status = DEVICE(PLAYING);
    if (status < 0)
        return status;
    recorder->playing = status != 0;
    if (was_recording && !recorder->recording)
        status = EFFECT(RECORD_BUTTON, 0);
    if (status >= 0 && was_playing && !recorder->playing)
        status = EFFECT(PLAY_BUTTON, 0);
    if (status >= 0 && (recorder->recording || recorder->playing))
        status = EFFECT(ALARM, METER_INTERVAL);
    return status < 0 ? status : 1;
}

static int import_recording(MMI32 style, const MMStudioRecordingFileServices *file)
{
    MMSoundFileImport input = {0};
    MMMovieSoundImportRequest import = {0};
    MMU32 chunk = 0;
    int status, cleanup;
#define FILE_EFFECT(action) file->effect(file->context, MM_STUDIO_RECORDING_##action, style, &chunk)
    status = FILE_EFFECT(TEMP_PATH);
    if (status <= 0)
        return status;

    status = FILE_EFFECT(WRITE_WAVE);
    if (status > 0)
        status = file->open_wave(file->context, &input);
    if (status > 0)
    {
        import.file = &input;
        import.style = style;
        import.output = &chunk;
        status = file->with_sound_save(file->context, mm_movie_sound_import_scoped, &import);
        if (status > 0)
            status = FILE_EFFECT(SELECT_SOUND);
        cleanup = FILE_EFFECT(CLOSE_WAVE);
        if (status >= 0 && cleanup < 0)
            status = cleanup;
    }
    cleanup = FILE_EFFECT(DELETE_WAVE);
    return status >= 0 && cleanup < 0 ? cleanup : status;
#undef FILE_EFFECT
}

int mm_studio_recorder_accept(MMStudioRecorder *recorder, int *dismiss, const MMStudioRecorderServices *s,
                              const MMStudioRecordingFileServices *file)
{
    MMU32 chunk = 0;
    int status = DEVICE(RECORDING);
    if (status > 0)
        status = stop(&recorder->recording, MM_STUDIO_RECORDER_RECORD_BUTTON, s);
    if (status >= 0)
        status = DEVICE(PLAYING);
    if (status > 0)
        status = stop(&recorder->playing, MM_STUDIO_RECORDER_PLAY_BUTTON, s);
    if (status >= 0)
        status = DEVICE(HAVE_SOUND);
    if (status <= 0)
        return status == 0 ? 1 : status;

    status = file->effect(file->context, MM_STUDIO_RECORDING_READ_NAME, recorder->style, &chunk);
    if (status == 0)
    {
        status = EFFECT(MISSING_NAME, 0);
        if (status >= 0)
            *dismiss = 0;
        return status < 0 ? status : 1;
    }
    return status < 0 ? status : import_recording(recorder->style, file);
}

#undef EFFECT
#undef DEVICE
