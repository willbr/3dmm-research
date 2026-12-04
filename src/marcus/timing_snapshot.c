#include "timing_snapshot.h"
#include "timing_request.h"
#include "movie_fonts.h"
#include "mm/preview_frame.h"
#include "mm/preview_session.h"
#include "sdl_wave.h"
#include <SDL3/SDL.h>
#include <stdlib.h>

static int mount_source(void *context, MMI32 source, const char *path)
{
    return mm_preview_frame_file_mount(context, source, path) == MM_PREVIEW_SESSION_OK;
}

typedef struct TimingOutput
{
    SDL_IOStream *file;
    size_t remaining;
} TimingOutput;

static int write_snapshot_bytes(void *context, const void *data, size_t bytes)
{
    TimingOutput *output = context;
    if (bytes > output->remaining || SDL_WriteIO(output->file, data, bytes) != bytes)
        return 0;
    output->remaining -= bytes;
    return 1;
}

static int write_schedule(const char *path, const MMMovieSoundSchedule *schedule)
{
    TimingOutput output;
    int written;
    output.file = SDL_IOFromFile(path, "wb");
    if (!output.file)
        return 0;
    output.remaining = MARCUS_TIMING_SNAPSHOT_LIMIT;
    written = mm_movie_sound_schedule_write_snapshot(schedule, &output, write_snapshot_bytes);
    return SDL_CloseIO(output.file) && written;
}

static int read_preference(const char *text, long maximum, int *out)
{
    char *end;
    const long value = strtol(text, &end, 10);
    if (end == text || *end || value < 0 || value > maximum)
        return 0;
    *out = (int)value;
    return 1;
}

int marcus_timing_snapshot_write(const char *movie, const char *resources, const char *request,
                                 const char *output, const char *rate, const char *modifier, const char *fonts)
{
    MarcusTimingSceneSnapshot snapshot = {0};
    const MMMovieRangeJournal ranges = {0};
    MMPreviewSeekAnalysis analysis = {0};
    MMCaptionFonts caption_services;
    MMPreviewSession *session = NULL;
    MarcusMovieFonts *font_owner = NULL;
    int rate_index, modifier_index, written = 0;

    if (!read_preference(rate, 4, &rate_index) || !read_preference(modifier, 2, &modifier_index) ||
        mm_preview_frame_file_open(movie, resources, &session) != MM_PREVIEW_SESSION_OK)
        return 0;
    if (!marcus_timing_request_read(request, &snapshot, session, mount_source) ||
        mm_preview_session_timing_actors(session, &snapshot.members, &snapshot.tracks) <= 0 ||
        mm_preview_session_scene_sounds(session, &snapshot.sounds) <= 0 ||
        mm_preview_session_scene_captions(session, &snapshot.captions) <= 0)
        goto done;
    font_owner = marcus_movie_fonts_open(fonts, &caption_services);
    if (!font_owner)
        goto done;

    mm_preview_session_seek_schedule_rate(session, mm_playback_fps(rate_index, modifier_index));
    analysis.order = &snapshot.order;
    analysis.ranges = &ranges;
    analysis.fonts = &caption_services;
    analysis.measure_wave = mm_sdl_wave_measure;
    analysis.added = &snapshot.added;
    if (mm_preview_session_extend_seek_schedule(session, NULL, snapshot.order.count, &analysis, NULL) == MM_SOUND_COLLECT_OK)
        written = write_schedule(output, mm_preview_session_seek_schedule(session));
done:
    marcus_movie_fonts_close(font_owner);
    marcus_timing_request_dispose(&snapshot);
    mm_preview_frame_file_close(session);
    return written;
}
