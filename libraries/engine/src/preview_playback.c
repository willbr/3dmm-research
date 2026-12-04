#include "mm/preview_playback.h"

void mm_preview_playback_init(MMPreviewPlayback *state, double fps)
{
    mm_polled_playback_reset(&state->clock, fps, 0);
    mm_polled_movie_reset(&state->cursor, 0);
    mm_graphics_movie_frames_init(&state->frames);
}

void mm_preview_playback_dispose(MMPreviewPlayback *state)
{
    mm_graphics_movie_frames_dispose(&state->frames);
}

void mm_preview_playback_reset(MMPreviewPlayback *state, MMCaptionScene *captions, int playing)
{
    mm_polled_playback_reset(&state->clock, state->clock.pacer.fps, playing);
    mm_graphics_movie_frames_clear(&state->frames);
    mm_caption_presentation_rewind(&captions->presentation);
}

int mm_preview_playback_restore_audio(MMPreviewPlayback *state, const MMMovieSoundSchedule *schedule, size_t scene,
                                      double frame, void *context, MMPreviewSoundPlay *play)
{
    const int status = mm_preview_sound_resume(schedule, scene, frame, context, play);
    if (status > 0)
        state->clock.restore_music = 0;
    return status;
}

typedef struct FramePoll
{
    MMPreviewPlayback *state;
    MMCaptionScene *captions;
    const MMPreviewFramePollServices *host;
    MMI32 frame;
} FramePoll;

static int enter_frame(void *context, int restore_music, double fps, MMPolledFrameWait *wait)
{
    const FramePoll *poll = context;
    return poll->host->enter_frame(poll->host->context, poll->frame, restore_music, fps, wait);
}

static int measure_scroll(void *context, int *scroll)
{
    const FramePoll *poll = context;
    const MMPreviewFramePollServices *host = poll->host;
    int status;
    *scroll = 0;
    status = host->fonts ? mm_caption_scene_measure_scroll(poll->captions, poll->frame, host->fonts, scroll) : 0;
    return host->caption_status ? host->caption_status(host->context, status) : status == 0;
}

static int sound_pending(void *context, int *active)
{
    const FramePoll *poll = context;
    *active = poll->host->sound_pending && poll->host->sound_pending(poll->host->context);
    return 1;
}

static void transition_ended(void *context)
{
    const FramePoll *poll = context;
    mm_graphics_movie_frames_clear(&poll->state->frames);
}

int mm_preview_playback_poll_frame(MMPreviewPlayback *state, MMCaptionScene *captions, MMI32 frame, int playing,
                                   double elapsed, int click, const MMPreviewFramePollServices *host,
                                   MMPolledPlaybackUpdate *update)
{
    FramePoll poll;
    MMPolledPlaybackServices services = {0, enter_frame, measure_scroll, sound_pending, transition_ended};
    int status;
    poll.state = state;
    poll.captions = captions;
    poll.host = host;
    poll.frame = frame;
    services.context = &poll;
    mm_caption_presentation_observe(&captions->presentation, frame);
    if (host->update_audio)
        host->update_audio(host->context, playing);
    status = mm_polled_playback_update(&state->clock, playing, elapsed, click, &services, update);
    if (status && update->scroll_step)
        mm_caption_presentation_scroll(&captions->presentation, frame);
    return status;
}

typedef struct MoviePoll
{
    MMPreviewPlayback *state;
    const MMPreviewMoviePollServices *host;
    MMGraphicsMovieCapture outgoing;
    MMI32 transition;
    int memory;
} MoviePoll;

static int poll_frame(void *context, int playing, double elapsed, int click, int *advance)
{
    const MoviePoll *poll = context;
    const MMPolledMovieServices *movie = &poll->host->movie;
    return movie->poll(movie->context, playing, elapsed, click, advance);
}

static void movie_position(void *context, MMPlaybackPosition *position, MMI32 *first)
{
    MoviePoll *poll = context;
    const MMPolledMovieServices *movie = &poll->host->movie;
    movie->position(movie->context, position, first);
    poll->transition = position->transition;
}

static int movie_effect(void *context, MMPolledMovieEffect effect, MMI32 value)
{
    MoviePoll *poll = context;
    MMPreviewPlayback *state = poll->state;
    const MMPreviewMoviePollServices *host = poll->host;
    int status;
    if (effect == MM_POLLED_MOVIE_CAPTURE_OUTGOING)
    {
        if (!mm_graphics_movie_transition(poll->transition).duration_ms)
        {
            mm_graphics_movie_frames_invalidate(&state->frames);
            return 1;
        }
        if (host->prepare_outgoing && !host->prepare_outgoing(host->movie.context, value))
            return 0;
        mm_graphics_movie_frames_capture(&state->frames, value, &poll->outgoing, &host->palette);
        return poll->outgoing.surface.pixels != NULL || !host->prepare_outgoing;
    }
    if (effect == MM_POLLED_MOVIE_START_TRANSITION)
    {
        if (!poll->outgoing.surface.pixels)
            return 1;
        status = mm_graphics_movie_frames_begin(&state->frames, &state->clock, value, &poll->outgoing, &host->palette,
                                                host->ticks);
        poll->memory = status < 0;
        return status == 1 || (status == 0 && !host->prepare_outgoing);
    }
    return host->movie.effect(host->movie.context, effect, value);
}

int mm_preview_playback_poll_movie(MMPreviewPlayback *state, MMI32 selected, int playing, int loop_scene, double elapsed,
                                   int click, const MMPreviewMoviePollServices *host, MMPolledMovieResult *result)
{
    MoviePoll poll = {0};
    MMPolledMovieServices services = {0, poll_frame, movie_position, movie_effect};
    int status;
    poll.state = state;
    poll.host = host;
    services.context = &poll;
    status = mm_polled_movie_update(&state->cursor, &state->clock, selected, playing, loop_scene, elapsed, click,
                                    &services, result);
    mm_graphics_movie_capture_dispose(&poll.outgoing);
    return poll.memory ? MM_PREVIEW_PLAYBACK_MEMORY : status;
}
