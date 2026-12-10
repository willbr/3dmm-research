/* Licensed under the MIT License. */
#include "timing_analysis.h"
#include "movie_fonts.h"
#include "mm/preview_session.h"
#include "sdl_wave.h"
#include "studio_caption_fonts.h"
#include <SDL3/SDL_iostream.h>

int marcus_timing_analyze(MMPreviewSession *session, MMMovieSoundSchedule *schedule, size_t scene_count,
                          const MarcusTimingAnalysis *input, int *layout_status)
{
    MMCaptionFontHost *provider;
    MMCaptionFonts services;
    MMPreviewSeekAnalysis analysis;
    int status;

    if (layout_status)
        *layout_status = 0;
    provider = mm_studio_caption_font_host_create();
    if (!provider)
        return MM_SOUND_COLLECT_MEMORY;
    mm_caption_font_host_catalog(provider, marcus_bundled_fonts_sources(input->fonts));
    services = mm_caption_font_host_services(provider);
    analysis.order = input->order;
    analysis.ranges = input->ranges;
    analysis.fonts = &services;
    analysis.context = NULL;
    analysis.measure_wave = mm_sdl_wave_measure;
    analysis.added = input->added;
    status = mm_preview_session_extend_seek_schedule(session, schedule, scene_count, &analysis, layout_status);
    if (mm_caption_font_host_memory_failed(provider))
    {
        status = MM_SOUND_COLLECT_MEMORY;
        if (layout_status)
            *layout_status = 0;
    }
    mm_caption_font_host_destroy(provider);
    return status;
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

int marcus_timing_write_file(const MMPreviewSession *session, size_t scenes, const char *path, size_t limit)
{
    const MMMovieSoundSchedule *schedule = mm_preview_session_seek_schedule(session);
    TimingOutput output;
    int written;
    output.file = SDL_IOFromFile(path, "wb");
    if (!output.file)
        return 0;
    output.remaining = limit;
    written = schedule && mm_movie_sound_schedule_size(schedule) == scenes &&
              mm_movie_sound_schedule_write_snapshot(schedule, &output, write_snapshot_bytes);
    return SDL_CloseIO(output.file) && written;
}
