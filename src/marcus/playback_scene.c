#include "playback_scene.h"
#include "mm/movie_scene.h"
#include "mm/preview_frame.h"
#include "mm/preview_objects.h"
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

int marcus_playback_evaluate_frame(MMPreviewSession *session, MMI32 frame,
                                    const MMPreviewFrameActorDiagnostics *diagnostics)
{
    if (diagnostics && diagnostics->begin)
        diagnostics->begin(NULL);
    return mm_preview_frame_evaluate(session, frame);
}

static int prepare_schedule(const MarcusPlaybackSceneView *view, MMI32 scene, MarcusExtendSoundSchedule *extend,
                            void *context)
{
    MarcusSoundScheduleRead read;
    read.session = view->session;
    read.order = view->order;
    read.ranges = view->ranges;
    read.staged = NULL;
    return marcus_sound_schedule_prepare(&read, scene, extend, context);
}

static int prepare_movie(const MarcusPlaybackTimeView *view, const MarcusPlaybackTimeHost *host)
{
    const MMI32 selected = view->scene.session->playback.selected;
    if (selected < 0 || (size_t)selected >= view->displayed_scenes || view->displayed_scenes > INT_MAX)
        return 0;
    return prepare_schedule(&view->scene, (int)view->displayed_scenes - 1, host->extend, host->context);
}

int marcus_playback_movie_time(const MarcusPlaybackTimeView *view, MarcusMovieTime *time, const MarcusPlaybackTimeHost *host)
{
    const MarcusMovieTime empty = {0};
    const MMPreviewSessionPlayback *playback;
    const MMPreviewLiveStatus *status;
    if (!time)
        return 0;
    *time = empty;
    if (!view || !prepare_movie(view, host))
        return 0;
    playback = &view->scene.session->playback;
    status = mm_preview_frame_asset_status(view->scene.session);
    mm_movie_sound_schedule_movie_time(mm_preview_session_seek_schedule(view->scene.session), (size_t)playback->selected,
        status->frame, mm_polled_playback_frame_seconds(&playback->presentation.clock),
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
    if (!view || view->scene.session->playback.selected < 0 || scene < 0 || (size_t)scene >= view->displayed_scenes ||
        !prepare_schedule(&view->scene, scene, host->extend, host->context))
        return 0;
    mm_movie_sound_schedule_scene_time(mm_preview_session_seek_schedule(view->scene.session), (size_t)scene,
                                       &time->start_seconds, &time->end_seconds);
    return 1;
}

int marcus_playback_seek_time(const MarcusPlaybackTimeView *view, double seconds, const MarcusPlaybackTimeHost *host)
{
    MMMovieSoundPosition position;
    MMI32 scene;
    if (!view || !(seconds >= -DBL_MAX && seconds <= DBL_MAX) || !prepare_movie(view, host) ||
        !mm_movie_sound_schedule_locate(mm_preview_session_seek_schedule(view->scene.session), seconds, &position))
        return 0;
    scene = (MMI32)position.scene;
    if ((scene != view->scene.session->playback.selected && !host->select(host->context, scene)) ||
        !host->seek(host->context, position.frame))
        return MARCUS_PLAYBACK_TIME_SEEK_FAILED;
    view->scene.session->playback.presentation.cursor.finished = position.finished;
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

typedef struct MarcusPlaybackPoll
{
    const MarcusPlaybackSceneView *view;
    const MarcusPlaybackPollHost *host;
} MarcusPlaybackPoll;

static int poll_seek_frame(void *context, MMI32 frame)
{
    const MarcusPlaybackPoll *poll = context;
    MMPreviewSession *session = poll->view->session;
    const MarcusPlaybackPollHost *host = poll->host;
    const int status = marcus_playback_evaluate_frame(session, frame, host->diagnostics);
    const int objects = status == MM_PREVIEW_LIVE_OK ? mm_preview_object_rows_capture(host->objects, &session->live)
                                                     : MM_STORAGE_OK;
    return host->frame_result(host->context, status, objects);
}

static int poll_select_scene(void *context, MMI32 scene, MMU32 chunk, int continuing)
{
    const MarcusPlaybackPollHost *host = ((const MarcusPlaybackPoll *)context)->host;
    const unsigned flags = MM_MOVIE_SCENE_KEEP_FRAMING | (continuing ? MM_MOVIE_SCENE_KEEP_AUDIO : 0);
    (void)chunk;
    return host->select_scene(host->context, scene, flags) ? MM_PREVIEW_ADMIT_OK : MM_PREVIEW_ADMIT_EXTERNAL;
}

static int poll_cancel_previews(void *context)
{
    const MarcusPlaybackPollHost *host = ((const MarcusPlaybackPoll *)context)->host;
    return host->cancel_previews(host->context);
}

static int poll_prepare_audio(void *context, MMI32 scene)
{
    const MarcusPlaybackPoll *poll = context;
    const MarcusPlaybackPollHost *host = poll->host;
    if (!prepare_schedule(poll->view, scene, host->extend, host->context))
        return 0;
    host->suspend_audio(host->context);
    return 1;
}

int marcus_playback_poll(const MarcusPlaybackSceneView *view, int playing, int loop, double elapsed, int click,
                         const MarcusPlaybackPollHost *host, MarcusPlaybackState *state)
{
    const MarcusPlaybackState empty = {0};
    MarcusPlaybackPoll poll;
    MMPreviewPlaybackHost services = {0};
    MMPolledMovieResult result;
    int caption_status = 0;
    int status;
    if (state)
        *state = empty;
    if (!view)
        return MM_POLLED_MOVIE_INVALID;

    poll.view = view;
    poll.host = host;
    services.context = &poll;
    services.seek_frame = poll_seek_frame;
    services.select_scene = poll_select_scene;
    services.palette = mm_preview_frame_movie_palette(view->session);
    services.order = view->order;
    services.fonts = host->fonts;
    services.cancel_previews = poll_cancel_previews;
    services.prepare_audio = poll_prepare_audio;
    services.caption_layout_status = &caption_status;
    services.ticks = host->ticks;
    status = mm_preview_session_playback_update(view->session, playing, loop, elapsed, click, &services,
                                               state ? &result : NULL);
    if (!host->check_diagnostics(host->context, status, caption_status))
        return 0;
    if (status == 1)
    {
        state->playing = result.playing;
        state->changed = result.changed;
        state->scene_changed = result.scene_changed;
        state->wait = result.wait;
        state->scrolling = result.scrolling;
        state->transition = result.transition;
    }
    return status;
}

void marcus_playback_stop(MMPreviewSession *session)
{
    mm_preview_session_stop_playback(session);
    session->playback.presentation.cursor.restore_audio = 1;
}
