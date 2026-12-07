#include "playback_scene.h"
#include "mm/preview_session.h"
#include <float.h>
#include <limits.h>

int marcus_playback_scene_timing_range(const MarcusScene *scene, MMMovieTimingRange *range)
{
#if ULONG_MAX > 0xffffffffUL
    if (scene->chunk > 0xffffffffUL || scene->first_frame < (-2147483647L - 1) ||
        scene->first_frame > 2147483647L || scene->last_frame < (-2147483647L - 1) ||
        scene->last_frame > 2147483647L)
        return 0;
#endif
    range->chunk = (MMU32)scene->chunk;
    range->first = (MMI32)scene->first_frame;
    range->last = (MMI32)scene->last_frame;
    return 1;
}

static int prepare_schedule(const MarcusPlaybackTimeView *view, int scene, const MarcusPlaybackTimeHost *host)
{
    MarcusSoundScheduleRead read;
    read.session = view->session;
    read.order = view->order;
    read.ranges = view->ranges;
    read.staged = NULL;
    return marcus_sound_schedule_prepare(&read, scene, host->extend, host->context);
}

static int prepare_movie(const MarcusPlaybackTimeView *view, const MarcusPlaybackTimeHost *host)
{
    const MMI32 selected = view->session->playback.selected;
    if (selected < 0 || (size_t)selected >= view->displayed_scenes || view->displayed_scenes > INT_MAX)
        return 0;
    return prepare_schedule(view, (int)view->displayed_scenes - 1, host);
}

int marcus_playback_movie_time(const MarcusPlaybackTimeView *view, MarcusMovieTime *time, const MarcusPlaybackTimeHost *host)
{
    const MarcusMovieTime empty = {0};
    const MMPreviewSessionPlayback *playback;
    if (!time)
        return 0;
    *time = empty;
    if (!view || !prepare_movie(view, host))
        return 0;
    playback = &view->session->playback;
    mm_movie_sound_schedule_movie_time(mm_preview_session_seek_schedule(view->session), (size_t)playback->selected,
        *view->displayed_frame, mm_polled_playback_frame_seconds(&playback->presentation.clock),
        playback->presentation.cursor.finished, &time->duration_seconds, &time->position_seconds);
    return 1;
}

int marcus_playback_scene_time(const MarcusPlaybackTimeView *view, int scene, MarcusSceneTime *time,
                              const MarcusPlaybackTimeHost *host)
{
    const MarcusSceneTime empty = {0};
    if (!time)
        return 0;
    *time = empty;
    if (!view || view->session->playback.selected < 0 || scene < 0 || (size_t)scene >= view->displayed_scenes ||
        !prepare_schedule(view, scene, host))
        return 0;
    mm_movie_sound_schedule_scene_time(mm_preview_session_seek_schedule(view->session), (size_t)scene,
                                       &time->start_seconds, &time->end_seconds);
    return 1;
}

int marcus_playback_seek_time(const MarcusPlaybackTimeView *view, double seconds, const MarcusPlaybackTimeHost *host)
{
    MMMovieSoundPosition position;
    MMI32 scene;
    if (!view || !(seconds >= -DBL_MAX && seconds <= DBL_MAX) || !prepare_movie(view, host) ||
        !mm_movie_sound_schedule_locate(mm_preview_session_seek_schedule(view->session), seconds, &position))
        return 0;
    scene = (MMI32)position.scene;
    if ((scene != view->session->playback.selected && !host->select(host->context, scene)) ||
        !host->seek(host->context, position.frame))
        return MARCUS_PLAYBACK_TIME_SEEK_FAILED;
    view->session->playback.presentation.cursor.finished = position.finished;
    return 1;
}

void marcus_playback_apply_rate(MMPreviewSession *session, const MarcusPlaybackRate *settings)
{
    mm_preview_session_seek_schedule_rate(session, mm_playback_fps(settings->rate, settings->modifier));
}

int marcus_playback_set_rate(MMPreviewSession *session, MarcusSoundSheet *sheet, MarcusPlaybackRate *current,
                             MarcusPlaybackRate requested, const MarcusPlaybackRateHost *host)
{
    MMI32 selected;
    if (requested.rate < 0 || requested.rate > 4 || requested.modifier < 0 || requested.modifier > 2)
        return MARCUS_PLAYBACK_RATE_INVALID;
    if (requested.rate == current->rate && requested.modifier == current->modifier)
        return MARCUS_PLAYBACK_RATE_OK;

    host->reset_timing(host->context);
    *current = requested;
    marcus_playback_apply_rate(session, current);
    selected = session->playback.selected;
    if (selected < 0)
        marcus_sound_sheet_clear(sheet);
    else if (!host->refresh_sheet(host->context, selected))
        return MARCUS_PLAYBACK_RATE_FAILED;
    return MARCUS_PLAYBACK_RATE_OK;
}
