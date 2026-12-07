#include "timing_result.h"
#include "mm/movie_scene_journal.h"
#include "mm/preview_scene_sound.h"
#include "mm/preview_session.h"

int marcus_timing_result_poll(const MarcusTimingLive *live, MarcusMovieTime *time, const MarcusTimingResultHost *host)
{
    const MarcusMovieTime empty = {0};
    MMMovieSoundSchedule *result = NULL;
    size_t published;
    int status;

    if (!time)
        return MARCUS_TIMING_RESULT_FAILED;
    *time = empty;
    if (!live || live->selected < 0)
        return MARCUS_TIMING_RESULT_FAILED;
    published = mm_movie_sound_schedule_size(mm_preview_session_seek_schedule(live->session));
    if (published == live->displayed_scenes)
        return host->read_time(host->context, time) ? MARCUS_TIMING_RESULT_READY : MARCUS_TIMING_RESULT_FAILED;
    if (*live->failed)
        return MARCUS_TIMING_RESULT_FAILED;
    if (!live->running)
    {
        if (host->start(host->context))
            return MARCUS_TIMING_RESULT_PENDING;
        host->close(host->context);
        *live->failed = 1;
        return MARCUS_TIMING_RESULT_FAILED;
    }
    status = host->take(host->context, &result);
    if (status == MARCUS_TIMING_RESULT_PENDING)
        return status;
    host->close(host->context);
    if (status != MARCUS_TIMING_RESULT_READY || !result)
    {
        mm_movie_sound_schedule_destroy(result);
        *live->failed = 1;
        return MARCUS_TIMING_RESULT_FAILED;
    }

    status = mm_preview_sound_schedule_update(&result, live->order, live->ranges);
    if (status != MM_SOUND_REFRAME_OK)
    {
        mm_movie_sound_schedule_destroy(result);
        *live->failed = 1;
        return status == MM_SOUND_REFRAME_MEMORY ? MARCUS_TIMING_RESULT_MEMORY : MARCUS_TIMING_RESULT_RANGES;
    }
    if (mm_movie_sound_schedule_size(result) > published)
    {
        published = mm_movie_sound_schedule_size(result);
        mm_preview_session_install_seek_schedule(live->session, result);
    }
    else
        mm_movie_sound_schedule_destroy(result);
    if (published < live->order->count)
        return MARCUS_TIMING_RESULT_PENDING;
    if (!host->read_sheet(host->context, live->selected))
    {
        *live->failed = 1;
        return MARCUS_TIMING_RESULT_FAILED;
    }
    return host->read_time(host->context, time) ? MARCUS_TIMING_RESULT_READY : MARCUS_TIMING_RESULT_FAILED;
}
