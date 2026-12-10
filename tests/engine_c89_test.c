#include "mm/playback.h"
#include "mm/frame_sound.h"
#include "mm/caption_render.h"
#include "mm/caption_runs.h"
#include "mm/movie_timing_snapshot.h"
#include "mm/movie_sound_schedule.h"
#include "mm/movie_runtime.h"
#include "mm/movie_edit.h"
#include "mm/document_views.h"
#include "mm/graphics_transition.h"
#include "mm/graphics_damage.h"
#include "mm/preview_playback.h"
#include "mm/preview_scene_sound.h"
#include "mm/scene_control.h"
#include "mm/actor_owner.h"
#include "mm/body_runtime.h"
#include "mm/scene_data.h"
#include "mm/scene_runtime.h"
#include "mm/scene_selection.h"
#include "movie_scene_session_fixture.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void check(int condition, int line)
{
    if (!condition)
    {
        fprintf(stderr, "C89 engine check failed at line %d\n", line);
        exit(1);
    }
}
#define CHECK(condition) check((condition), __LINE__)

#include "scene_world_fixture.h"

typedef struct PolledHost
{
    MMPolledFrameWait wait;
    int entered, ended, needs_scroll, sound_pending, queried_sound, fail;
    int restored_music;
} PolledHost;

static int enter_frame(void *context, int restore_music, double fps, MMPolledFrameWait *wait)
{
    PolledHost *host = (PolledHost *)context;
    CHECK(fps == -1 || fps == 24 || fps == 0);
    ++host->entered;
    host->restored_music = restore_music;
    *wait = host->wait;
    return !host->fail;
}
static int measure_scroll(void *context, int *needs_scroll)
{
    *needs_scroll = ((PolledHost *)context)->needs_scroll;
    return 1;
}
static int sound_pending(void *context, int *pending)
{
    PolledHost *host = (PolledHost *)context;
    ++host->queried_sound;
    *pending = host->sound_pending;
    return !host->fail;
}
static void transition_ended(void *context)
{
    PolledHost *host = (PolledHost *)context;
    CHECK(host->entered == 0);
    ++host->ended;
}

static void check_polled_playback(void)
{
    MMPlaybackPosition position = {0, 2, 1, 2, MM_GRAPHICS_MOVIE_DISSOLVE};
    PolledHost host = {{MM_PLAYBACK_WAIT_SOUND, 0}, 0, 0, 1, 1, 0, 0, 0};
    MMPolledPlaybackServices services = {NULL, enter_frame, measure_scroll, sound_pending, transition_ended};
    MMPolledPlayback state;
    MMPolledPlaybackUpdate update;

    services.context = &host;
    CHECK(mm_playback_after_frame(&position, 1) == MM_PLAYBACK_ADVANCE_FRAME);
    position.frame = position.lastFrame;
    CHECK(mm_playback_after_frame(&position, 1) == MM_PLAYBACK_REPLAY_SCENE);
    CHECK(mm_playback_after_frame(&position, 0) == MM_PLAYBACK_SWITCH_SCENE);
    position.scene = 1;
    CHECK(mm_playback_after_frame(&position, 0) == MM_PLAYBACK_FINISHED);

    mm_polled_playback_reset(&state, -1, 0);
    mm_polled_playback_begin_transition(&state, MM_GRAPHICS_MOVIE_DISSOLVE);
    CHECK(mm_polled_playback_frame_seconds(&state) == -4);
    CHECK(mm_polled_playback_update(&state, 1, 3000, 0, &services, &update));
    CHECK(mm_polled_playback_frame_seconds(&state) == -1 && !host.entered && !update.advance);
    CHECK(mm_polled_playback_update(&state, 0, 2000, 0, &services, &update));
    CHECK(mm_polled_playback_update(&state, 1, 2000, 0, &services, &update));
    CHECK(mm_polled_playback_frame_seconds(&state) == -1 && !host.ended);
    CHECK(mm_polled_playback_update(&state, 1, 1100, 0, &services, &update));
    CHECK(host.ended == 1 && host.entered == 1 && host.restored_music);
    CHECK(mm_polled_playback_frame_seconds(&state) == 0 && state.scroll.holding && !update.scroll_step);
    CHECK(mm_polled_playback_update(&state, 1, 84, 0, &services, &update));
    CHECK(update.scroll_step && state.scroll.holding && !host.queried_sound);
    host.needs_scroll = 0;
    CHECK(mm_polled_playback_update(&state, 1, 84, 0, &services, &update));
    CHECK(!state.scroll.holding && host.queried_sound == 1 && !update.advance);
    host.fail = 1;
    CHECK(!mm_polled_playback_update(&state, 1, 600, 0, &services, &update));
    CHECK(!update.advance && state.wait == MM_PLAYBACK_WAIT_SOUND);
    host.fail = host.sound_pending = 0;
    CHECK(mm_polled_playback_update(&state, 1, 600, 0, &services, &update));
    CHECK(state.wait == MM_PLAYBACK_WAIT_NONE && !update.advance);
    CHECK(mm_polled_playback_update(&state, 1, 170, 0, &services, &update) && update.advance);

    host.wait.kind = MM_PLAYBACK_WAIT_CLICK;
    mm_polled_playback_set_rate(&state, 24);
    CHECK(mm_polled_playback_update(&state, 1, 0, 0, &services, &update));
    CHECK(host.entered == 2 && !host.restored_music);
    CHECK(mm_polled_playback_update(&state, 1, 500, 0, &services, &update));
    CHECK(mm_polled_playback_frame_seconds(&state) == 0 && !update.advance);
    CHECK(mm_polled_playback_update(&state, 1, 500, 1, &services, &update) && !update.advance);
    CHECK(mm_polled_playback_update(&state, 1, 40, 0, &services, &update) && !update.advance);
    CHECK(mm_polled_playback_update(&state, 1, 5, 0, &services, &update) && update.advance);

    host.wait.kind = MM_PLAYBACK_WAIT_TIME;
    host.wait.milliseconds = 50;
    mm_polled_playback_set_rate(&state, 0);
    CHECK(mm_polled_playback_update(&state, 1, 0, 0, &services, &update) && !update.advance);
    CHECK(mm_polled_playback_update(&state, 1, 49, 0, &services, &update) && !update.advance);
    CHECK(state.wait == MM_PLAYBACK_WAIT_TIME);
    CHECK(mm_polled_playback_update(&state, 1, 2, 0, &services, &update) && !update.advance);
    CHECK(state.wait == MM_PLAYBACK_WAIT_NONE);
    CHECK(mm_polled_playback_update(&state, 1, 0, 0, &services, &update) && update.advance);
}

typedef struct PolledMovieHost
{
    MMPolledMovie movie;
    MMPolledPlayback clock;
    MMPlaybackPosition position;
    char trace[16];
    MMI32 values[16];
    int count, polls, fail_poll, advance, fail_effect;
} PolledMovieHost;

static void movie_trace(PolledMovieHost *host, char step, MMI32 value)
{
    CHECK(host->count < (int)sizeof(host->trace) - 1);
    host->values[host->count] = value;
    host->trace[host->count++] = step;
    host->trace[host->count] = 0;
}

static int movie_poll(void *context, int playing, double elapsed, int click, int *advance)
{
    PolledMovieHost *host = (PolledMovieHost *)context;
    movie_trace(host, 'P', playing);
    CHECK(elapsed == (host->polls ? 0 : 200));
    CHECK(click == !host->polls);
    *advance = !host->polls && host->advance;
    return ++host->polls != host->fail_poll;
}

static void movie_position(void *context, MMPlaybackPosition *position, MMI32 *first_frame)
{
    PolledMovieHost *host = (PolledMovieHost *)context;
    movie_trace(host, '?', 0);
    *position = host->position;
    *first_frame = -7;
}

static int movie_effect(void *context, MMPolledMovieEffect effect, MMI32 value)
{
    static const char steps[] = "CAFRBSTX";
    PolledMovieHost *host = (PolledMovieHost *)context;
    movie_trace(host, steps[effect], value);
    if (host->fail_effect == steps[effect])
        return 0;
    switch (effect)
    {
    case MM_POLLED_MOVIE_SET_FRAME:
        host->clock.wait = MM_PLAYBACK_WAIT_CLICK;
        break;
    case MM_POLLED_MOVIE_REWIND:
        mm_polled_movie_reset(&host->movie, 0);
        break;
    case MM_POLLED_MOVIE_SELECT_SCENE:
        mm_polled_movie_reset(&host->movie, 1);
        break;
    case MM_POLLED_MOVIE_START_TRANSITION:
        mm_polled_playback_begin_transition(&host->clock, value);
        break;
    case MM_POLLED_MOVIE_STOP:
        mm_polled_playback_reset(&host->clock, -1, 0);
        break;
    default:
        break;
    }
    return 1;
}

static int run_polled_movie(PolledMovieHost *host, int playing, int loop, MMPolledMovieResult *result)
{
    MMPolledMovieServices services = {NULL, movie_poll, movie_position, movie_effect};
    services.context = host;
    host->trace[0] = 0;
    host->count = host->polls = 0;
    return mm_polled_movie_update(&host->movie, &host->clock, host->position.scene, playing, loop, 200, -1,
                                  &services, result);
}

static void check_polled_movie(void)
{
    PolledMovieHost host;
    MMPolledMovieResult result;
    memset(&host, 0, sizeof(host));
    host.position.sceneCount = 2;
    host.position.frame = 1;
    host.position.lastFrame = 2;
    host.position.transition = MM_GRAPHICS_MOVIE_DISSOLVE;
    mm_polled_movie_reset(&host.movie, 0);
    mm_polled_playback_reset(&host.clock, -1, 0);
    host.clock.scroll.holding = 1;
    CHECK(run_polled_movie(&host, 0, 0, &result) == 1 && !strcmp(host.trace, "P"));
    CHECK(!result.playing && !result.changed && result.scrolling && host.movie.restore_audio);
    CHECK(run_polled_movie(&host, -1, 0, &result) == 1 && !strcmp(host.trace, "CAP"));
    CHECK(result.playing && result.changed && result.scrolling && !host.movie.restore_audio);
    host.clock.scroll.holding = 0;
    host.advance = 1;
    CHECK(run_polled_movie(&host, 1, 1, &result) == 1 && !strcmp(host.trace, "CP?FP"));
    CHECK(host.values[3] == 2 && result.changed && result.wait == MM_PLAYBACK_WAIT_CLICK);
    host.position.frame = 2;
    CHECK(run_polled_movie(&host, 1, 1, &result) == 1 && !strcmp(host.trace, "CP?R"));
    CHECK(host.values[3] == -7 && host.movie.restore_audio && !result.scene_changed);
    CHECK(run_polled_movie(&host, 1, 0, &result) == 1 && !strcmp(host.trace, "CAP?BST"));
    CHECK(host.values[4] == 0 && host.values[5] == 1 && host.values[6] == MM_GRAPHICS_MOVIE_DISSOLVE);
    CHECK(result.changed && result.scene_changed && result.transition && !host.movie.restore_audio);
    host.fail_effect = 'S';
    CHECK(!run_polled_movie(&host, 1, 0, &result) && !strcmp(host.trace, "CP?BSX"));
    CHECK(!result.playing && !result.changed && !result.scene_changed && !result.wait &&
          !result.scrolling && !result.transition && host.movie.restore_audio && !host.movie.finished);
    host.fail_effect = 0;
    host.position.frame = 1;
    host.fail_poll = 2;
    CHECK(!run_polled_movie(&host, 1, 0, &result) && !strcmp(host.trace, "CAP?FPX"));
    CHECK(host.movie.restore_audio && !result.playing && !result.changed);
    host.fail_poll = 0;
    host.position.frame = 2;
    host.position.scene = 1;
    CHECK(run_polled_movie(&host, 1, 0, &result) == 1 && !strcmp(host.trace, "CAP?X"));
    CHECK(!result.playing && result.changed && host.movie.finished && !host.movie.restore_audio);
    CHECK(run_polled_movie(&host, 1, 0, NULL) == MM_POLLED_MOVIE_INVALID && !strcmp(host.trace, "X"));
    CHECK(host.movie.finished && host.movie.restore_audio);
}

static int prepare_movie_frame(void *context, MMI32 scene)
{
    movie_trace(context, 'O', scene);
    return 1;
}

static MMU32 movie_ticks(void)
{
    return 17;
}

static void check_preview_movie(void)
{
    MMPreviewPlayback state;
    PolledMovieHost host = {0};
    MMPreviewMoviePollServices services = {{NULL, movie_poll, movie_position, movie_effect}, {0}, NULL, movie_ticks};
    MMPolledMovieResult result;
    unsigned char pixel[4] = {0, 0, 0, 255};
    MMPixelSurface frame = {NULL, 1, 1, 4, 32};
    frame.pixels = pixel;
    services.movie.context = &host;
    host.advance = 1;
    host.position.sceneCount = 2;
    host.position.frame = host.position.lastFrame = 1;
    host.position.transition = MM_GRAPHICS_MOVIE_DISSOLVE;
    mm_preview_playback_init(&state, -1);

    CHECK(mm_preview_playback_poll_movie(&state, 0, 1, 0, 200, 1, &services, &result) == 1);
    CHECK(result.scene_changed && !result.transition && !strcmp(host.trace, "CAP?S"));
    host.count = host.polls = 0;
    services.prepare_outgoing = prepare_movie_frame;
    CHECK(mm_preview_playback_poll_movie(&state, 0, 1, 0, 200, 1, &services, &result) == 0);
    CHECK(!result.playing && !result.scene_changed && !strcmp(host.trace, "CP?OX"));

    host.count = host.polls = 0;
    CHECK(mm_graphics_movie_frames_present(&state.frames, &state.clock, 0, &frame, NULL, 0));
    CHECK(mm_preview_playback_poll_movie(&state, 0, 1, 0, 200, 1, &services, &result) == 1);
    CHECK(result.scene_changed && result.transition && !strcmp(host.trace, "CAP?OS"));
    CHECK(state.frames.seed == 17 && state.frames.outgoing.pixels && !state.frames.presented.pixels);
    mm_preview_playback_dispose(&state);
}

typedef struct FrameSoundHost
{
    size_t played_count, fail_at;
    struct
    {
        int actor;
        size_t index;
        MMAudioCounter offset;
    } played[16];
    int actor_reads, pause_reads, fail_actor_read;
} FrameSoundHost;

static const MMFrameSoundCue scene_cues[] = {
    {-8, 4, 0, 0, 0}, {7, 4, 0, 0, 0}, {6, 2, 0, 0, 0}, {9, 2, 0, 0, 0},
    {7, 4, 0, 1, 0}, {11, 4, 0, 0, 0}, {9, 4, 0, 0, 0}, {3, 4, 0, 0, 0}
};
static const MMFrameSoundCue actor_cues[] = {
    {9, 2, 12, 0, 1}, {9, 3, 12, 0, 1}, {9, 2, 12, 1, 0}, {9, 2, 15, 0, 1}, {9, 3, 15, 0, 0}
};

static int frame_actor_cues(void *p, size_t *count)
{
    FrameSoundHost *host = (FrameSoundHost *)p;
    ++host->actor_reads;
    *count = sizeof(actor_cues) / sizeof(*actor_cues);
    return !host->fail_actor_read;
}

static void frame_cue(void *p, int actor, size_t i, MMFrameSoundCue *out)
{
    (void)p;
    *out = actor ? actor_cues[i] : scene_cues[i];
}

static int play_cue(void *p, int actor, size_t i, MMAudioCounter offset)
{
    FrameSoundHost *host = (FrameSoundHost *)p;
    size_t at = host->played_count++;
    CHECK(at < sizeof(host->played) / sizeof(*host->played));
    host->played[at].actor = actor;
    host->played[at].index = i;
    host->played[at].offset = offset;
    return host->played_count != host->fail_at;
}

static void frame_pause(void *p, size_t i, MMI32 *frame, MMPolledFrameWait *out)
{
    FrameSoundHost *host = (FrameSoundHost *)p;
    ++host->pause_reads;
    *frame = i == 1 ? 8 : 9;
    out->kind = i != 2 ? MM_PLAYBACK_WAIT_TIME : MM_PLAYBACK_WAIT_CLICK;
    out->milliseconds = i != 2 ? 375 : 0;
}

static void check_frame_sound(void)
{
    FrameSoundHost host = {0};
    const FrameSoundHost empty = {0};
    MMFrameSoundServices services = {
        NULL, sizeof(scene_cues) / sizeof(*scene_cues), 3, frame_actor_cues, frame_cue, play_cue, frame_pause};
    MMPolledFrameWait wait = {MM_PLAYBACK_WAIT_NONE, 0};
    MMAudioCounter offset;
    size_t i;
    static const size_t expected[] = {1, 4, 3, 6, 1, 2, 3, 4};
    services.context = &host;
    CHECK(mm_frame_sound_enter(9, 1, 12, &services, &wait));
    CHECK(host.played_count == sizeof(expected) / sizeof(*expected));
    CHECK(host.actor_reads == 1 && host.pause_reads == 3);
    CHECK(wait.kind == MM_PLAYBACK_WAIT_CLICK && wait.milliseconds == 0);
    for (i = 0; i < host.played_count; ++i)
    {
        CHECK(host.played[i].actor == (i >= 4) && host.played[i].index == expected[i]);
        CHECK(host.played[i].offset.low == (i == 0 ? 8000U : 0U) && host.played[i].offset.high == 0);
    }
    host = empty;
    host.fail_at = 3;
    wait.kind = MM_PLAYBACK_WAIT_SOUND;
    CHECK(!mm_frame_sound_enter(9, 1, 0, &services, &wait));
    CHECK(host.played_count == 3 && host.played[0].offset.low == 16000);
    CHECK(host.actor_reads == 0 && host.pause_reads == 0 && wait.kind == MM_PLAYBACK_WAIT_SOUND);
    host = empty;
    host.fail_actor_read = 1;
    CHECK(!mm_frame_sound_enter(9, 0, -1, &services, &wait));
    CHECK(host.played_count == 2 && host.played[0].index == 3 && host.pause_reads == 0);
    host = empty;
    host.fail_at = 4;
    CHECK(!mm_frame_sound_enter(9, 0, -1, &services, &wait));
    CHECK(host.played_count == 4 && host.played[3].index == 2 && host.pause_reads == 0);
    offset = mm_frame_sound_resume_samples(100000);
    CHECK(offset.high == 1 && offset.low == 505032704);
    offset = mm_frame_sound_cue_offset(offset, 0);
    CHECK(offset.high == 1 && offset.low == 505032704);
    offset = mm_frame_sound_cue_offset(offset, 1);
    CHECK(!offset.high && !offset.low);
    offset = mm_frame_sound_resume_samples(.75 / 48000);
    CHECK(offset.high == 0 && offset.low == 1);
}

typedef struct CaptionPresentation
{
    size_t rows[4], count, fail_at;
    MMI32 scrolls[4];
} CaptionPresentation;

static int caption_draw(void *context, size_t row, MMI32 scroll)
{
    CaptionPresentation *calls = (CaptionPresentation *)context;
    size_t at = calls->count++;
    CHECK(at < 4);
    calls->rows[at] = row;
    calls->scrolls[at] = scroll;
    return calls->count != calls->fail_at;
}

static int caption_height(void *context, size_t row, MMI32 *height)
{
    *height = row == 1 ? 32 : 30;
    return caption_draw(context, row, *height);
}

static MMU32 caption_test_colour(void *context, MMU32 colour)
{
    (void)context;
    return colour == 0xfe000000UL ? MM_BOX_RGB_BLACK : colour;
}

static void check_caption_render(void)
{
    static unsigned char rgba[MM_CAPTION_WIDTH * MM_CAPTION_HEIGHT * 4];
    static const unsigned char source[] = {40, 80, 120, 160};
    static const unsigned char ink[] = {128};
    static const unsigned char solid_ink[] = {255};
    static const MMCaptionPaintServices paint = {NULL, caption_test_colour, NULL};
    MMCaptionRow rows[3] = {
        {0, 12, 0, 0, 0, 0, {0, 0, 40, 40}, 21, 0, 0},
        {4, 7, 2, 0, 0, 0, {0, 0, 40, 40}, 21, 0, 0},
        {3, 10, 0, 0, 0, 0, {0, 0, 40, 40}, 22, 1, 0}
    };
    const MMTextBoxBounds box = {0, 0, 40, 40};
    const MMCaptionMask from = {-1, -1, 2, 2, 2};
    MMCaptionGlyph glyph = {{0, 0, 1, 1, 1}, ink, NULL, 0, 0, 0, 0, 1, 0, 0xff000000UL, 0xffffffffUL};
    MMCaptionStack stack = {0, 0};
    MMCaptionCanvas canvas;
    MMCaptionMask to;
    MMCaptionRun authored[2];
    MMCaptionRuns runs = {0};
    unsigned char reduced[4];
    unsigned char *pixel;
    MMU32 hit, hidden;
    CaptionPresentation calls = {0};
    int needs;

    mm_caption_observe(&stack, rows, 3, 5);
    CHECK(stack.first == 1 && stack.last == 3 && rows[0].next == 2 && rows[1].next == 3);
    CHECK(mm_caption_hit(&stack, rows, 3, 8, NULL, &hit) && hit == 22);
    hidden = 22;
    CHECK(mm_caption_hit(&stack, rows, 3, 8, &hidden, &hit) && hit == 21);
    CHECK(!mm_caption_hit(&stack, rows, 40, 8, &hidden, &hit) && hit == 21);
    hidden = 21;
    CHECK(mm_caption_draw_stack(&stack, rows, &hidden, 1, 9, &calls, caption_draw));
    CHECK(calls.count == 2 && !calls.rows[0] && calls.scrolls[0] == 9 && calls.rows[1] == 3);
    calls.count = 0;
    CHECK(mm_caption_draw_stack(&stack, rows, NULL, 1, 9, &calls, caption_draw));
    CHECK(calls.count == 4 && calls.rows[0] == 1 && calls.rows[1] == 2 && calls.scrolls[1] == 2 &&
          calls.rows[2] == 3 && !calls.rows[3]);
    calls.count = 0;
    calls.fail_at = 2;
    CHECK(!mm_caption_draw_stack(&stack, rows, NULL, 1, 9, &calls, caption_draw) && calls.count == 2);

    mm_caption_observe(&stack, rows, 3, 8);
    CHECK(stack.first == 1 && stack.last == 3 && rows[0].next == 3 && rows[2].previous == 1);
    mm_caption_observe(&stack, rows, 3, 5);
    CHECK(stack.first == 1 && stack.last == 2 && rows[2].next == 2 && rows[1].previous == 3);
    mm_caption_observe(&stack, rows, 3, 12);
    CHECK(!stack.first && !stack.last);
    mm_caption_reset_scroll(rows, 3);
    CHECK(!rows[1].scroll);
    rows[1].first = rows[2].first = 0;
    calls.count = 0;
    needs = -1;
    CHECK(!mm_caption_measure_scroll(rows, 3, 0, &needs, &calls, caption_height) && needs == -1);
    CHECK(calls.count == 2 && calls.rows[0] == 1 && calls.rows[1] == 2);
    calls.count = calls.fail_at = 0;
    CHECK(mm_caption_measure_scroll(rows, 3, 0, &needs, &calls, caption_height) && needs && calls.count == 2);
    mm_caption_step_scroll(rows, 3, 0);
    CHECK(rows[0].scroll == 1 && !rows[1].scroll && !rows[2].scroll);
    mm_caption_step_scroll(rows, 3, 1);
    CHECK(rows[0].scroll == 1);
    mm_caption_step_scroll(rows, 3, 0);
    mm_caption_step_scroll(rows, 3, 0);
    CHECK(rows[0].scroll == 2);

    CHECK(mm_caption_canvas(&canvas, rgba, sizeof(rgba), MM_CAPTION_WIDTH, MM_CAPTION_HEIGHT,
                            (float)MM_CAPTION_WIDTH / MM_CAPTION_HEIGHT));
    CHECK(mm_caption_box_visible(&box) && mm_caption_scroll_overflow(40, 0, 40) == 10);
    mm_caption_box(&canvas, &box, 0x01200080UL);
    mm_caption_glyph(&canvas, &box, 0, &glyph);
    pixel = rgba + 5 * canvas.stride + 14 * 4;
    CHECK(pixel[0] == (32 * 127 + 223 * 128) / 255);
    CHECK(pixel[1] == 128 && pixel[2] == 127 && pixel[3] == 255);
    CHECK(rgba[4 * canvas.stride + 14 * 4 + 3] == 0);

    mm_caption_mask_half_size(&from, &to);
    CHECK(to.left == -1 && to.top == -1 && to.width == 2 && to.height == 2);
    mm_caption_mask_half(&from, source, &to, reduced);
    CHECK(reduced[0] == 10 && reduced[1] == 20 && reduced[2] == 30 && reduced[3] == 40);

    memset(rgba, 0, sizeof(rgba));
    memset(authored, 0, sizeof(authored));
    authored[0].mask.raster.geometry = glyph.mask;
    authored[0].mask.raster.ink = solid_ink;
    authored[0].mask.raster.density = 1;
    authored[0].style.pixels = 16;
    authored[0].style.foreground = MM_BOX_RGB_BLACK;
    authored[0].style.background = 0xffffffffUL;
    authored[1] = authored[0];
    authored[1].x = 2;
    authored[1].style.foreground = 0xfe000000UL;
    runs.count = 2;
    runs.storage.buffers[0].data = (unsigned char *)authored;
    CHECK(mm_caption_runs_paint(&runs, &canvas, &box, 0, 0xffffffffUL, &paint));
    pixel = rgba + 5 * canvas.stride + MM_CAPTION_INDENT * 4;
    CHECK(pixel[0] == 255 && pixel[1] == 255 && pixel[2] == 0 && pixel[3] == 255);
    pixel += 2 * 4;
    CHECK(pixel[0] == 0 && pixel[1] == 0 && pixel[2] == 0 && pixel[3] == 255);
}

typedef struct CaptionOwnerFixture
{
    CaptionPresentation calls;
    unsigned char *layer;
    int deny, first_byte;
} CaptionOwnerFixture;

static void *caption_resize(void *context, void *old, MMU32 before, MMU32 bytes, int priority)
{
    (void)before;
    (void)priority;
    return ((CaptionOwnerFixture *)context)->deny ? NULL : realloc(old, bytes);
}

static void caption_release(void *context, void *bytes, MMU32 size)
{
    (void)context;
    (void)size;
    free(bytes);
}

static void caption_read_row(void *context, size_t index, MMCaptionRowInput *out)
{
    const MMCaptionRowInput *rows = (const MMCaptionRowInput *)context;
    *out = rows[index];
}

static void caption_read_stop(void *context, size_t index, MMCaptionCaretStop *out)
{
    const MMCaptionCaretStop *stops = (const MMCaptionCaretStop *)context;
    *out = stops[index];
}

static int caption_paint_row(void *context, size_t row, MMI32 scroll, MMCaptionCanvas *canvas)
{
    CaptionOwnerFixture *fixture = (CaptionOwnerFixture *)context;
    if (!fixture->calls.count)
    {
        fixture->first_byte = canvas->rgba[0];
        fixture->layer = canvas->rgba;
        canvas->rgba[0] = 23;
    }
    return caption_draw(&fixture->calls, row, scroll);
}

static void check_caption_owner(void)
{
    unsigned char rgba[80 * 46 * 4];
    MMCaptionOutput output = {0};
    MMPreviewProjection camera = {0};
    MMCaptionPresentation owner;
    CaptionOwnerFixture fixture = {0};
    MMStorageAllocator allocator = {NULL, caption_resize, caption_release};
    MMCaptionRowInput rows[] = {
        {3, 10, {5, 5, 60, 40}, 17, 0}, {6, 12, {20, 20, 60, 40}, 23, 1}
    };
    MMCaptionCaretStop stops[] = {{1, 10, 5, 12}, {1, 20, 70, 12}};
    MMU32 id, hidden = 23;
    unsigned char *layer;
    int needs_scroll;
    allocator.context = &fixture;
    CHECK(mm_caption_presentation_init(&owner, &allocator));
    CHECK(mm_caption_presentation_load(&owner, 2, caption_read_row, rows));
    rows[0].chunk = 50;
    mm_caption_presentation_observe(&owner, 7);
    CHECK(mm_caption_presentation_hit(&owner, 25, 25, &hidden, &id) && id == 17);
    fixture.deny = 1;
    CHECK(!mm_caption_presentation_load(&owner, 4096, caption_read_row, rows));
    CHECK(mm_caption_presentation_hit(&owner, 25, 25, NULL, &id) && id == 23);
    CHECK(mm_caption_presentation_measure(&owner, 3, &needs_scroll, &fixture.calls, caption_height) && needs_scroll);
    mm_caption_presentation_scroll(&owner, 3);
    mm_caption_presentation_draft(&owner, 90, 100, 0, 40);
    CHECK(owner.draft_scroll == 70);
    CHECK(mm_caption_presentation_caret(&owner, 1, 100, 0, 40, 2, stops, caption_read_stop) &&
          owner.draft_scroll == 65);
    CHECK(mm_caption_presentation_caret(&owner, -1, 100, 0, 40, 2, stops, caption_read_stop) && !owner.draft_scroll);
    CHECK(mm_caption_layout_width(&rows[0].bounds, 65536) == 27 &&
          !mm_caption_layout_width(&rows[0].bounds, 65537));

    memset(rgba, 0, sizeof(rgba));
    output.rgba = rgba;
    output.rgba_bytes = sizeof(rgba);
    output.width = 80;
    output.height = 46;
    output.camera = &camera;
    output.authored = 1;
    fixture.calls.count = 0;
    CHECK(mm_caption_presentation_paint(&owner, 7, &hidden, 1, &output, &fixture, caption_paint_row) ==
          MM_CAPTION_PAINT_OK);
    CHECK(fixture.calls.count == 2 && fixture.calls.rows[0] == 1 && fixture.calls.scrolls[0] == 1 &&
          fixture.calls.rows[1] == 0 && fixture.layer == rgba);
    output.authored = 0;
    camera.valid = 1;
    fixture.calls.count = 0;
    CHECK(mm_caption_presentation_paint(&owner, 7, NULL, 0, &output, &fixture, caption_paint_row) ==
          MM_CAPTION_PAINT_MEMORY && !fixture.calls.count);
    fixture.deny = 0;
    CHECK(mm_caption_presentation_paint(&owner, 7, NULL, 0, &output, &fixture, caption_paint_row) ==
          MM_CAPTION_PAINT_OK && fixture.layer != rgba && !fixture.first_byte);
    layer = fixture.layer;
    fixture.deny = 1;
    fixture.calls.count = 0;
    fixture.calls.fail_at = 2;
    CHECK(mm_caption_presentation_paint(&owner, 7, NULL, 0, &output, &fixture, caption_paint_row) ==
          MM_CAPTION_PAINT_FAILED && fixture.layer == layer && !fixture.first_byte);
    mm_caption_presentation_rewind(&owner);
    mm_caption_presentation_clear(&owner);
    CHECK(!mm_caption_presentation_hit(&owner, 25, 25, NULL, &id));
    mm_caption_presentation_dispose(&owner);
}

typedef struct TimingBytes
{
    unsigned char bytes[157];
    size_t used, offset, scenes;
    MMU32 expected_chunk;
} TimingBytes;

static int timing_write(void *context, const void *bytes, size_t size)
{
    TimingBytes *data = (TimingBytes *)context;
    if (size > sizeof(data->bytes) - data->used)
        return 0;
    memcpy(data->bytes + data->used, bytes, size);
    data->used += size;
    return 1;
}

static int timing_read(void *context, void *bytes, size_t size)
{
    TimingBytes *data = (TimingBytes *)context;
    if (size > data->used - data->offset)
        return 0;
    memcpy(bytes, data->bytes + data->offset, size);
    data->offset += size;
    return 1;
}

static int timing_at_end(void *context)
{
    const TimingBytes *data = (const TimingBytes *)context;
    return data->used == data->offset;
}

static int timing_scene(void *context, size_t index, MMMovieTimingScene *out)
{
    static const MMMovieTimingScroll scrolls[] = {{-3, .5}, {0, .75}};
    static const MMMovieTimingPause pauses[] = {{1, MM_PLAYBACK_WAIT_TIME, 1250}};
    static const MMMovieTimingCue cues[] = {
        {-4, 2, -1, 1, 65536, 0x4d534e44UL, 17, 0x5343454eUL, 9, 5,
         MM_TIMING_ACTOR_SOUND | MM_TIMING_LOOP | MM_TIMING_QUEUE | MM_TIMING_SILENT | MM_TIMING_MOTION,
         -1, 3, 0x57415645UL, 400, -2, 1.5}
    };
    (void)context;
    CHECK(!index);
    out->range.chunk = 0x01020304UL;
    out->range.first = -4;
    out->range.last = 21;
    out->transition = .25;
    out->scroll_count = 2; out->pause_count = 1; out->cue_count = 1;
    out->scrolls = scrolls; out->pauses = pauses; out->cues = cues;
    return 1;
}

static int timing_expected(void *context, size_t index, MMMovieTimingRange *range)
{
    const TimingBytes *data = (const TimingBytes *)context;
    CHECK(!index);
    range->chunk = data->expected_chunk;
    range->first = -4;
    range->last = 21;
    return 1;
}

static int timing_received(void *context, size_t index, const MMMovieTimingScene *scene)
{
    TimingBytes *data = (TimingBytes *)context;
    const MMMovieTimingCue *cue = scene->cues;
    CHECK(!index && scene->range.chunk == data->expected_chunk && scene->transition == .25);
    CHECK(scene->scroll_count == 2 && scene->pause_count == 1 && scene->cue_count == 1);
    CHECK(scene->scrolls[0].frame == -3 && scene->scrolls[0].seconds == .5 &&
          scene->scrolls[1].frame == 0 && scene->scrolls[1].seconds == .75);
    CHECK(scene->pauses[0].frame == 1 && scene->pauses[0].kind == MM_PLAYBACK_WAIT_TIME &&
          scene->pauses[0].delay_ticks == 1250);
    CHECK(cue->frame == -4 && cue->source == 2 && cue->actor == -1 && cue->style == 1 && cue->volume == 65536);
    CHECK(cue->sound_type == 0x4d534e44UL && cue->sound_number == 17 &&
          cue->scene_type == 0x5343454eUL && cue->scene_number == 9 && cue->child == 5);
    CHECK(cue->flags == 31 && cue->motion_cel == -1 && cue->audio_kind == 3 && cue->resolved_type == 0x57415645UL &&
          cue->resolved_chunk == 400 && cue->resolved_source == -2 && cue->seconds == 1.5);
    ++data->scenes;
    return 1;
}

typedef struct TimingInputHost
{
    unsigned measured;
    size_t cue_reads, scene_reads;
    int reject, reject_scene;
} TimingInputHost;

static void timing_caption(void *context, size_t row, MMMovieTimingCaption *out)
{
    static const MMMovieTimingCaption rows[] = {
        {8, 10, 40, 0}, {3, 1, 10, 1}, {-3, 0, 100, 0}, {8, 10, 40, 0}, {1, 0, 40, 0}};
    (void)context;
    *out = rows[row];
}

static int timing_measure(void *context, size_t row, MMI32 *height)
{
    static const MMI32 heights[] = {32, 0, 30, 50, 45};
    TimingInputHost *host = (TimingInputHost *)context;
    CHECK(row != 1);
    host->measured |= 1u << row;
    *height = heights[row];
    return !host->reject || row != 3;
}

static void timing_pause(void *context, size_t row, MMMovieTimingPause *out)
{
    static const MMMovieTimingPause rows[] = {{7, MM_PLAYBACK_WAIT_CLICK, 0}, {-1, MM_PLAYBACK_WAIT_SOUND, 0},
                                            {7, MM_PLAYBACK_WAIT_TIME, 300}};
    (void)context;
    *out = rows[row];
}

static int timing_cue(void *context, size_t row, MMMovieTimingCue *out)
{
    TimingInputHost *host = (TimingInputHost *)context;
    ++host->cue_reads;
    memset(out, 0, sizeof(*out));
    out->frame = row ? 11 : 6;
    out->sound_number = (MMU32)row + 100;
    out->audio_kind = MM_SOUND_CLIP_SAMPLED;
    out->seconds = 1;
    return !host->reject || row == 0;
}

static int timing_analyse_scene(void *context, size_t index, MMMovieTimingRange *range, MMMovieTimingHolds *holds,
                                size_t *cues)
{
    TimingInputHost *host = (TimingInputHost *)context;
    MMMovieTimingPresentation input = {NULL, MM_GRAPHICS_MOVIE_DISSOLVE, 5, 3,
                                       timing_caption, timing_measure, timing_pause};
    ++host->scene_reads;
    range->chunk = 9 + (MMU32)index;
    range->first = -3;
    range->last = 12;
    *cues = 2;
    input.context = context;
    CHECK(mm_movie_timing_holds_collect(holds, &input) == MM_SOUND_COLLECT_OK);
    return !host->reject_scene || index == 0;
}

static void check_timing_input(void)
{
    TimingInputHost host = {0};
    MMMovieTimingPresentation input = {NULL, MM_GRAPHICS_MOVIE_DISSOLVE, 5, 3,
                                       timing_caption, timing_measure, timing_pause};
    const MMMovieTimingRange range = {9, -3, 12};
    MMMovieTimingHolds holds = {0};
    MMMovieTimingScene scene;
    MMMovieTimingRange published;
    MMMovieSoundAnalysis analysis = {NULL, timing_analyse_scene, timing_cue};
    const MMMovieTimingScroll *saved;
    MMMovieSoundSchedule *schedule = mm_movie_sound_schedule_create(1.0 / 6);
    CHECK(schedule != NULL);
    input.context = &host;
    analysis.context = &host;
    CHECK(mm_movie_timing_holds_collect(&holds, &input) == MM_SOUND_COLLECT_OK);
    CHECK(host.measured == 29 && holds.transition == 4 && holds.scroll_count == 3 && holds.pause_count == 3);
    CHECK(holds.scrolls[0].frame == -3 && holds.scrolls[0].seconds == 0);
    CHECK(holds.scrolls[1].frame == 1 && holds.scrolls[1].seconds == mm_scroll_nominal_seconds(15));
    CHECK(holds.scrolls[2].frame == 8 && holds.scrolls[2].seconds == mm_scroll_nominal_seconds(30));
    CHECK(holds.pauses[0].frame == 7 && holds.pauses[1].frame == -1 && holds.pauses[2].delay_ticks == 300);
    saved = holds.scrolls;
    host.reject = 1;
    CHECK(mm_movie_timing_holds_collect(&holds, &input) == MM_SOUND_COLLECT_SOURCE);
    CHECK(holds.scrolls == saved && holds.scroll_count == 3);
    input.caption_count = (size_t)-1;
    CHECK(mm_movie_timing_holds_collect(&holds, &input) == MM_SOUND_COLLECT_MEMORY && holds.scrolls == saved);
    CHECK(mm_movie_sound_schedule_append_cues(schedule, &range, &holds, 2, &host, timing_cue) == MM_SOUND_COLLECT_SOURCE);
    CHECK(host.cue_reads == 2 && !mm_movie_sound_schedule_size(schedule));
    host.reject = 0;
    CHECK(mm_movie_sound_schedule_append_cues(schedule, &range, &holds, 2, &host, timing_cue) == MM_SOUND_COLLECT_OK);
    CHECK(host.cue_reads == 4 && mm_movie_sound_schedule_size(schedule) == 1);
    mm_movie_timing_holds_dispose(&holds);
    mm_movie_sound_schedule_source(schedule, 0, &scene);
    CHECK(scene.range.chunk == 9 && scene.scroll_count == 3 && scene.pause_count == 3 && scene.cue_count == 2);
    CHECK(scene.scrolls[2].frame == 8 && scene.cues[0].frame == 6 && scene.cues[1].sound_number == 101);
    mm_movie_sound_schedule_clear(schedule);
    host.reject_scene = 1;
    CHECK(mm_movie_sound_schedule_extend(schedule, 2, &analysis) == MM_SOUND_COLLECT_SCENE);
    CHECK(host.scene_reads == 2 && host.cue_reads == 6 && mm_movie_sound_schedule_size(schedule) == 1);
    CHECK(mm_movie_sound_schedule_range(schedule, 0, &published) && published.chunk == 9);
    CHECK(!mm_movie_sound_schedule_range(schedule, 1, &published) && published.chunk == 9);
    host.reject_scene = 0;
    CHECK(mm_movie_sound_schedule_extend(schedule, 2, &analysis) == MM_SOUND_COLLECT_OK);
    CHECK(host.scene_reads == 3 && host.cue_reads == 8 && mm_movie_sound_schedule_size(schedule) == 2);
    CHECK(mm_movie_sound_schedule_range(schedule, 1, &published) && published.chunk == 10);
    mm_movie_sound_schedule_destroy(schedule);
}

typedef struct PreviewTimingInput
{
    int scenes, cues, bad_caption;
} PreviewTimingInput;

static int read_preview_timing_scene(void *p, size_t index, MMMovieTimingRange *range,
                                     const MMPreviewOwnedPresentationOutput *output)
{
    PreviewTimingInput *input = p;
    MMPreviewCue cue = {0};
    ++input->scenes;
    range->chunk = 20 + (MMU32)index;
    range->first = -2;
    range->last = 5;
    if (index == 2 && input->bad_caption)
    {
        MMPreviewOwnedCaption caption = {0};
        caption.text = malloc(sizeof(*caption.text));
        CHECK(caption.text != NULL);
        caption.text[0] = 'A';
        caption.length = 1;
        CHECK(output->caption(output->context, &caption) == 1 && !caption.text);
    }
    if (index != 0)
        return 1;
    output->transition(output->context, MM_GRAPHICS_MOVIE_DISSOLVE);
    CHECK(output->pause(output->context, 2, 3, 400) == 1);
    cue.frame = 1;
    cue.actor_sound = 1;
    cue.number = 5;
    CHECK(output->cue(output->context, &cue) == 1);
    cue.actor_sound = 0;
    cue.number = 6;
    CHECK(output->cue(output->context, &cue) == 1);
    return 1;
}

static int read_preview_timing_cue(void *p, const MMPreviewCue *cue, MMMovieAudioTiming *out)
{
    PreviewTimingInput *input = p;
    ++input->cues;
    CHECK(cue->scene_type == MM_SCENE_CHUNK && cue->scene_number == 20);
    out->kind = MM_SOUND_CLIP_SAMPLED;
    out->source = (-2147483647L - 1);
    out->type = 0xffffffffUL;
    out->number = 0xfedcba98UL;
    out->seconds = .25;
    return 1;
}

static int unused_timing_face(void *p, const MMCaptionStyle *style)
{
    (void)p;
    (void)style;
    return 0;
}

static void check_preview_timing_input(void)
{
    PreviewTimingInput host = {0, 0, 1};
    const MMCaptionFonts fonts = {NULL, unused_timing_face, NULL, NULL};
    MMPreviewSoundAnalysis input = {NULL, NULL, read_preview_timing_scene, read_preview_timing_cue};
    MMMovieSoundSchedule *schedule = mm_movie_sound_schedule_create(.125);
    MMMovieTimingScene scene;
    int layout_status;
    CHECK(schedule != NULL);
    input.context = &host;
    input.fonts = &fonts;
    CHECK(mm_preview_sound_schedule_extend(schedule, 3, &input, &layout_status) == MM_SOUND_COLLECT_SCENE);
    CHECK(layout_status == MM_CAPTION_RUNS_BOUNDS && mm_movie_sound_schedule_size(schedule) == 2);
    CHECK(host.scenes == 3 && host.cues == 2);
    mm_movie_sound_schedule_source(schedule, 0, &scene);
    CHECK(scene.range.chunk == 20 && scene.transition == 4 && scene.pause_count == 1 && scene.cue_count == 2);
    CHECK(scene.pauses[0].delay_ticks == 400 && scene.cues[0].sound_number == 6 && scene.cues[1].sound_number == 5);
    CHECK(fabs(mm_movie_sound_schedule_time_at(schedule, 0, 3) -
               mm_movie_sound_schedule_time_at(schedule, 0, 2) - .125 - 400.0 / 60.0) < 1e-9);
    CHECK(scene.cues[0].audio_kind == MM_SOUND_CLIP_SAMPLED && scene.cues[0].seconds == .25 &&
          scene.cues[0].resolved_source == (-2147483647L - 1) && scene.cues[0].resolved_type == 0xffffffffUL &&
          scene.cues[0].resolved_chunk == 0xfedcba98UL);
    mm_movie_sound_schedule_source(schedule, 1, &scene);
    CHECK(scene.range.chunk == 21 && !scene.transition && !scene.pause_count && !scene.cue_count);
    host.bad_caption = 0;
    CHECK(mm_preview_sound_schedule_extend(schedule, 3, &input, &layout_status) == MM_SOUND_COLLECT_OK);
    CHECK(!layout_status && mm_movie_sound_schedule_size(schedule) == 3 && host.scenes == 4 && host.cues == 2);
    mm_movie_sound_schedule_destroy(schedule);
}

static void check_timing_snapshot(void)
{
    TimingBytes data = {0};
    TimingBytes good;
    MMMovieTimingWriter writer = {NULL, timing_write, timing_scene};
    MMMovieTimingReader reader = {NULL, timing_read, timing_at_end, timing_expected, timing_received, NULL};
    static const unsigned char header[] = {'M', 'M', 'T', '4', 0, 0, 0, 0, 0, 0, 192, 63, 1, 0, 0, 0,
                                           4, 3, 2, 1, 252, 255, 255, 255, 21, 0, 0, 0};
    double frame_seconds = -1;
    size_t i;
    writer.context = reader.context = &data;
    data.expected_chunk = 0x01020304UL;
    CHECK(mm_movie_timing_snapshot_write(&writer, 1, .125));
    CHECK(data.used == 156 && !memcmp(data.bytes, header, sizeof(header)));
    good = data;
    CHECK(mm_movie_timing_snapshot_read(&reader, 1, &frame_seconds) && data.scenes == 1 && frame_seconds == .125);
    for (i = 0; i < good.used; ++i)
    {
        data = good;
        data.used = i;
        frame_seconds = -1;
        CHECK(!mm_movie_timing_snapshot_read(&reader, 1, &frame_seconds) && !data.scenes && frame_seconds == -1);
    }
    data = good;
    ++data.used;
    CHECK(!mm_movie_timing_snapshot_read(&reader, 1, &frame_seconds) && frame_seconds == -1);
    data = good;
    ++data.expected_chunk;
    CHECK(!mm_movie_timing_snapshot_read(&reader, 1, &frame_seconds) && !data.scenes);
    data = good;
    memcpy(data.bytes + 60, data.bytes + 48, 4);
    CHECK(!mm_movie_timing_snapshot_read(&reader, 1, &frame_seconds) && !data.scenes);
    data = good;
    data.bytes[39] = 127;
    CHECK(!mm_movie_timing_snapshot_read(&reader, 1, &frame_seconds) && !data.scenes);
    data = good;
    data.bytes[76] = 4;
    CHECK(!mm_movie_timing_snapshot_read(&reader, 1, &frame_seconds) && !data.scenes);
    data = good;
    data.bytes[124] = 32;
    CHECK(!mm_movie_timing_snapshot_read(&reader, 1, &frame_seconds) && !data.scenes);
    data = good;
    data.bytes[154] = 240;
    data.bytes[155] = 127;
    CHECK(!mm_movie_timing_snapshot_read(&reader, 1, &frame_seconds) && !data.scenes);
}

static int restore_carried_sound(void *p, const MMPreviewCue *cue, MMAudioCounter offset)
{
    const int *accept = p;
    CHECK(cue->number == 3 && cue->frame == 1 && offset.low == 84000 && !offset.high);
    return *accept;
}

static void check_sound_schedule_sources(void)
{
    MMMovieTimingCue cues[2] = {{0}, {0}};
    MMMovieTimingScroll scroll = {2, .5};
    MMMovieTimingScene source = {0}, stored;
    MMMovieTimingRange range = {7, 1, 6};
    MMMovieSoundPosition position;
    MMMovieSoundSheet sheet;
    MMMovieSoundSchedule *schedule, *reframed = NULL;
    MMScheduledSound sound;
    MMScheduledResume resume[1];
    MMPreviewPlayback playback;
    double start, end, duration, elapsed;
    size_t count;
    int accept = 0;
    schedule = mm_movie_sound_schedule_create(.25);
    CHECK(schedule != NULL);
    source.range = range;
    source.range.last = 3;
    source.transition = .5;
    source.scroll_count = 1;
    source.scrolls = &scroll;
    source.cue_count = 2;
    source.cues = cues;
    cues[0].frame = 1;
    cues[0].seconds = 2.0;
    cues[0].sound_number = 3;
    cues[0].audio_kind = MM_SOUND_CLIP_SAMPLED;
    cues[1] = cues[0];
    cues[1].frame = 6;
    cues[1].sound_number = 17;
    CHECK(mm_movie_sound_schedule_append(schedule, &source));
    CHECK(mm_movie_sound_schedule_time_at(schedule, 0, 4) == 1.25);
    CHECK(mm_movie_sound_schedule_sound_count(schedule, 0) == 1);
    cues[0].seconds = 0;
    cues[1].sound_number = 999;
    scroll.seconds = 0;
    mm_movie_sound_schedule_source(schedule, 0, &stored);
    CHECK(stored.cues != cues && stored.cues[0].seconds == 2.0 && stored.cues[1].sound_number == 17 &&
          stored.scrolls[0].seconds == .5);
    memset(&source, 0, sizeof(source));
    source.range.chunk = 8;
    source.range.last = 2;
    CHECK(mm_movie_sound_schedule_append(schedule, &source) && mm_movie_sound_schedule_size(schedule) == 2);
    CHECK(mm_movie_sound_schedule_time_at(schedule, 1, 0) == 1.75);
    mm_movie_sound_schedule_scene_time(schedule, 1, &start, &end);
    CHECK(start == 1.25 && end == 2.5);
    mm_movie_sound_schedule_movie_time(schedule, 1, 0, .125, 0, &duration, &elapsed);
    CHECK(duration == 2.5 && elapsed == 1.875);
    mm_movie_sound_schedule_movie_time(schedule, 1, 0, 1, 0, &duration, &elapsed);
    CHECK(elapsed == 2);
    mm_movie_sound_schedule_movie_time(schedule, 1, 0, 0, 1, &duration, &elapsed);
    CHECK(elapsed == duration);
    CHECK(mm_movie_sound_schedule_locate(schedule, -1, &position) && position.scene == 0 &&
          position.frame == 1 && !position.finished);
    CHECK(mm_movie_sound_schedule_locate(schedule, 1.25, &position) && position.scene == 1 &&
          position.frame == 0 && !position.finished);
    CHECK(mm_movie_sound_schedule_locate(schedule, 2.5, &position) && position.scene == 1 &&
          position.frame == 2 && position.finished);
    CHECK(mm_movie_sound_schedule_sheet(schedule, 1, &sheet) && sheet.track_count == 1 && sheet.cue_count == 1);
    CHECK(sheet.cues[0].track == 0 && sheet.cues[0].carried && sheet.cues[0].origin_scene == 0 &&
          sheet.cues[0].frame == 0 && sheet.cues[0].origin_frame == 1 &&
          sheet.cues[0].timeline_frame == -7 && sheet.cues[0].end_frame == 1);
    CHECK(mm_movie_sound_schedule_resume(schedule, 1, 0, resume, &count) && count == 1 &&
          resume[0].scene == 0 && resume[0].source_row == 0 && resume[0].seconds == 1.75);
    mm_preview_playback_init(&playback, 4);
    CHECK(mm_preview_playback_restore_audio(&playback, schedule, 1, 0, &accept, restore_carried_sound) == 0 &&
          playback.clock.restore_music);
    accept = 1;
    CHECK(mm_preview_playback_restore_audio(&playback, schedule, 1, 0, &accept, restore_carried_sound) == 1 &&
          !playback.clock.restore_music);
    mm_preview_playback_dispose(&playback);
    ++range.chunk;
    CHECK(mm_movie_sound_schedule_reframe(schedule, &range, 1, &reframed) == MM_SOUND_REFRAME_MISMATCH &&
          reframed == NULL && mm_movie_sound_schedule_size(schedule) == 2);
    --range.chunk;
    CHECK(mm_movie_sound_schedule_reframe(schedule, &range, 1, &reframed) == MM_SOUND_REFRAME_OK);
    mm_movie_sound_schedule_destroy(schedule);
    CHECK(sheet.cues[0].source.frame == 1 && sheet.cues[0].source.sound_number == 3 &&
          sheet.cues[0].source.audio_kind == MM_SOUND_CLIP_SAMPLED && sheet.cues[0].source.seconds == 2.0);
    mm_movie_sound_sheet_dispose(&sheet);
    CHECK(mm_movie_sound_schedule_size(reframed) == 1 && mm_movie_sound_schedule_sound_count(reframed, 0) == 2);
    sound = mm_movie_sound_schedule_sound(reframed, 0, 1);
    CHECK(sound.scene == 0 && sound.source_row == 1 && sound.start == 1.75);
    mm_movie_sound_schedule_source(reframed, 0, &stored);
    CHECK(stored.range.last == 6 && stored.cues[1].sound_number == 17);
    mm_movie_sound_schedule_destroy(reframed);
}

static void check_sound_sheet_order(void)
{
    static const MMI32 actors[] = {0, 99, -4, 0, 33, 16};
    static const MMI32 styles[] = {2, 2, 2, 1, 2, 1};
    static const size_t order[] = {4, 1, 2, 3, 1, 0};
    MMMovieTimingCue cues[6] = {{0}};
    MMMovieTimingScene source = {0};
    MMMovieSoundSheet sheet;
    MMMovieSoundSchedule *schedule = mm_movie_sound_schedule_create(.25);
    size_t i;
    CHECK(schedule != NULL);
    source.range.first = -2;
    source.range.last = 4;
    source.cue_count = 6;
    source.cues = cues;
    for (i = 0; i < 6; ++i)
    {
        cues[i].frame = -1;
        cues[i].actor = actors[i];
        cues[i].style = styles[i];
        cues[i].flags = i == 0 || i == 2 || i == 3 ? MM_TIMING_ACTOR_SOUND : 0;
    }
    CHECK(mm_movie_sound_schedule_append(schedule, &source));
    CHECK(mm_movie_sound_schedule_sheet(schedule, 0, &sheet) && sheet.track_count == 5 && sheet.cue_count == 6);
    CHECK(!sheet.tracks[0].actor_sound && !sheet.tracks[0].actor && sheet.tracks[0].style == 1);
    CHECK(!sheet.tracks[1].actor_sound && !sheet.tracks[1].actor && sheet.tracks[1].cue_count == 2);
    CHECK(sheet.tracks[2].actor_sound && sheet.tracks[2].actor == -4 && sheet.tracks[2].style == 2);
    CHECK(sheet.tracks[3].actor_sound && !sheet.tracks[3].actor && sheet.tracks[3].style == 1);
    CHECK(sheet.tracks[4].actor_sound && !sheet.tracks[4].actor && sheet.tracks[4].style == 2);
    for (i = 0; i < sheet.cue_count; ++i)
        CHECK(sheet.cues[i].track == order[i] && !sheet.cues[i].carried && sheet.cues[i].origin_frame == 2);
    mm_movie_sound_sheet_dispose(&sheet);
    mm_movie_sound_schedule_destroy(schedule);
}

enum { ALARM_WALL = 64, ALARM_CLOCK, ALARM_START, ALARM_HALT, ALARM_SET,
       ALARM_TRACKING, ALARM_PAUSE_AUDIO, ALARM_RESUME_AUDIO, ALARM_FADES, ALARM_VOLUME,
       ALARM_SCENE_OWNER, ALARM_BIND_SCENE, ALARM_END_PRERENDER, ALARM_BAD_SCENE, ALARM_SCROLLBARS, ALARM_INVALIDATE };
typedef struct AlarmFixture
{
    MMPlaybackState state;
    MMAlarmPlayback clock;
    MMMovieScenes scenes;
    MMSceneOwner scene, replacement;
    SceneWorldFixture world, replacement_world;
    MMFrameSoundQueue sounds;
    MMPlaybackU32 now, clock_start;
    MMPlaybackI32 delay, volume;
    int adjust, alarm_ok, tracking, fades_disabled, replace_on_refresh;
    int refresh_error, invalidate_error;
    int effects[32];
    size_t count;
} AlarmFixture;
static void alarm_record(AlarmFixture *f, int event)
{
    CHECK(f->count < sizeof(f->effects) / sizeof(f->effects[0]));
    f->effects[f->count++] = event;
}
static MMPlaybackU32 alarm_wall(void *p)
{
    AlarmFixture *f = p;
    alarm_record(f, ALARM_WALL);
    return f->now;
}
static MMPlaybackU32 alarm_clock(void *p) { alarm_record(p, ALARM_CLOCK); return 17; }
static void alarm_start(void *p, MMPlaybackU32 time)
{
    AlarmFixture *f = p;
    alarm_record(f, ALARM_START);
    f->clock_start = time;
}
static void alarm_halt(void *p) { alarm_record(p, ALARM_HALT); }
static int alarm_set(void *p, MMPlaybackI32 delay, int adjust)
{
    AlarmFixture *f = p;
    alarm_record(f, ALARM_SET);
    f->delay = delay;
    f->adjust = adjust;
    return f->alarm_ok;
}
static int alarm_tracking(void *p)
{
    AlarmFixture *f = p;
    alarm_record(f, ALARM_TRACKING);
    return f->tracking;
}
static void alarm_pause_audio(void *p, int paused)
{
    AlarmFixture *f = p;
    CHECK(f->clock.paused == paused);
    alarm_record(f, paused ? ALARM_PAUSE_AUDIO : ALARM_RESUME_AUDIO);
}
static int alarm_fades(void *p)
{
    AlarmFixture *f = p;
    alarm_record(f, ALARM_FADES);
    return f->fades_disabled;
}
static void alarm_volume(void *p, MMPlaybackI32 volume)
{
    AlarmFixture *f = p;
    alarm_record(f, ALARM_VOLUME);
    f->volume = volume;
}
static void alarm_world_restored(void *p)
{
    MMSceneOwner *scene = p;
    AlarmFixture *f = scene->movie;
    CHECK(f->scenes.open == scene);
    alarm_record(f, ALARM_END_PRERENDER);
}
static int alarm_world_scope(void *p, MMWorldAccess access, MMWorldApply apply, const void *request)
{
    MMSceneOwner *scene = p;
    AlarmFixture *f = scene->movie;
    SceneWorldFixture *world = scene == &f->replacement ? &f->replacement_world : &f->world;
    CHECK(access == MM_WORLD_BIND_BACKGROUND && f->scenes.open == scene);
    return with_scene_world(world, access, apply, request);
}
static void alarm_bind_runtime(void *p, MMSceneRuntimeServices *out)
{
    MMSceneRuntimeServices s = {0};
    s.context = p;
    s.events.owner = p;
    s.with_world = alarm_world_scope;
    *out = s;
}
static MMSceneOwner *alarm_scene_owner(void *p)
{
    MMSceneOwner *scene = p;
    AlarmFixture *f = scene->movie;
    CHECK(scene == &f->scene && f->scenes.open == scene);
    CHECK(!f->state.playing && !f->state.stopRequested && !f->state.wait && !f->state.scrolling);
    CHECK(f->state.soundsEnabled == f->state.oldSoundsEnabled);
    alarm_record(f, ALARM_SCENE_OWNER);
    return scene;
}
static void alarm_scene_playback(void *p, MMScenePlaybackServices *s)
{
    MMSceneOwner *scene = p;
    AlarmFixture *f = scene->movie;
    CHECK(scene == f->scenes.open && scene == (f->replace_on_refresh ? &f->replacement : &f->scene));
    CHECK(!f->state.playing && !f->state.stopRequested && !f->state.wait && !f->state.scrolling);
    memset(s, 0, sizeof(*s));
    s->context = scene;
    s->owner = scene;
    s->bind_runtime = alarm_bind_runtime;
    alarm_record(f, ALARM_BIND_SCENE);
}
static void alarm_invalid_scene(void *p) { alarm_record(p, ALARM_BAD_SCENE); }
static void alarm_effect(void *p, MMAlarmPlaybackEffect effect, int value)
{
    AlarmFixture *f = p;
    alarm_record(f, effect);
    if (effect == MM_ALARM_PLAYING_NOTICE)
    {
        CHECK(f->state.playing == value);
        if (!value)
            CHECK(f->sounds.duration == MM_FRAME_SOUND_LONG);
    }
    if (effect == MM_ALARM_NOTIFY_STOPPED || effect == MM_ALARM_STOP_AUDIO)
        CHECK(f->sounds.duration == MM_FRAME_SOUND_SHORT);
}
static int alarm_refresh(void *p, MMMovieViewRefreshEffect effect, MMMovieViewRefreshRequest *request)
{
    AlarmFixture *f = p;
    if (effect == MM_MOVIE_REFRESH_UPDATE_SCROLLBARS)
    {
        alarm_record(f, ALARM_SCROLLBARS);
        if (f->scenes.open)
        {
            CHECK(!f->state.playing && !f->state.wait && !f->state.scrolling);
            CHECK(f->scene.runtime.disabled == (MM_SCENE_EFFECT_PAUSES | MM_SCENE_EFFECT_SOUNDS));
            if (f->replace_on_refresh)
                f->scenes.open = &f->replacement;
        }
        return f->refresh_error ? -31 : 1;
    }
    CHECK(request->view == f);
    if (effect == MM_MOVIE_REFRESH_ACTIVE_VIEW)
        request->active = f;
    else
    {
        CHECK(effect == MM_MOVIE_REFRESH_INVALIDATE && request->damage_mode == MM_GRAPHICS_DAMAGE_MARK);
        alarm_record(f, ALARM_INVALIDATE);
        if (f->invalidate_error)
            return -32;
    }
    return 1;
}
static void alarm_expect(AlarmFixture *f, const int *effects, size_t count)
{
    CHECK(f->count == count && !memcmp(f->effects, effects, count * sizeof(*effects)));
    f->count = 0;
}
#define ALARM_EXPECT(f, sequence) alarm_expect((f), (sequence), sizeof(sequence) / sizeof((sequence)[0]))
static void check_alarm_playback(void)
{
    const int start[] = {ALARM_START, MM_ALARM_PLAYING_NOTICE, ALARM_SET};
    const int set[] = {ALARM_SET};
    const int pause[] = {ALARM_WALL, ALARM_CLOCK, ALARM_HALT, ALARM_PAUSE_AUDIO, ALARM_INVALIDATE};
    const int resume[] = {ALARM_WALL, ALARM_RESUME_AUDIO, ALARM_START, ALARM_SET, ALARM_INVALIDATE};
    const int due[] = {ALARM_WALL, MM_ALARM_QUEUE_RENDER};
    const int stop[] = {MM_ALARM_ENABLE_ACCELERATORS, ALARM_HALT, MM_ALARM_REMOVE, MM_ALARM_CLEAR_PLAYING,
        ALARM_WALL, ALARM_RESUME_AUDIO, ALARM_INVALIDATE, MM_ALARM_CLEAR_CLICK_PAUSE,
        ALARM_SCENE_OWNER, ALARM_SCROLLBARS, ALARM_INVALIDATE, ALARM_BIND_SCENE, ALARM_END_PRERENDER, MM_ALARM_PLAYING_NOTICE,
        MM_ALARM_NOTIFY_STOPPED, MM_ALARM_STOP_AUDIO, ALARM_VOLUME};
    const int retry_failed[] = {ALARM_TRACKING, ALARM_SET, MM_ALARM_ENABLE_ACCELERATORS, MM_ALARM_CLEAR_PLAYING,
        MM_ALARM_REMOVE, MM_ALARM_CLEAR_CLICK_PAUSE, ALARM_SCENE_OWNER, ALARM_SCROLLBARS, ALARM_INVALIDATE,
        ALARM_BIND_SCENE, ALARM_END_PRERENDER, MM_ALARM_PLAYING_NOTICE, MM_ALARM_NOTIFY_STOPPED, MM_ALARM_STOP_AUDIO};
    const int stop_without_scene[] = {MM_ALARM_ENABLE_ACCELERATORS, ALARM_HALT, MM_ALARM_REMOVE,
        MM_ALARM_CLEAR_PLAYING, MM_ALARM_CLEAR_CLICK_PAUSE, ALARM_SCROLLBARS, ALARM_INVALIDATE, MM_ALARM_PLAYING_NOTICE,
        MM_ALARM_NOTIFY_STOPPED, MM_ALARM_STOP_AUDIO};
    const int retry_without_scene[] = {ALARM_TRACKING, ALARM_SET, MM_ALARM_ENABLE_ACCELERATORS, MM_ALARM_CLEAR_PLAYING,
        MM_ALARM_REMOVE, MM_ALARM_CLEAR_CLICK_PAUSE, ALARM_BAD_SCENE, ALARM_SCROLLBARS, ALARM_INVALIDATE,
        ALARM_BAD_SCENE, MM_ALARM_PLAYING_NOTICE, MM_ALARM_NOTIFY_STOPPED, MM_ALARM_STOP_AUDIO};
    const int stop_refresh_failed[] = {MM_ALARM_ENABLE_ACCELERATORS, ALARM_HALT, MM_ALARM_REMOVE,
        MM_ALARM_CLEAR_PLAYING, MM_ALARM_CLEAR_CLICK_PAUSE, ALARM_SCENE_OWNER, ALARM_SCROLLBARS};
    AlarmFixture f = {0};
    MMDocumentViews views = {0};
    MMMovieViewRefreshServices refresh = {NULL, alarm_refresh, NULL, NULL};
    MMAlarmPlaybackServices s = {NULL, alarm_wall, alarm_clock, alarm_start, alarm_halt, alarm_set,
        alarm_tracking, alarm_pause_audio, alarm_fades, alarm_volume, alarm_effect,
        NULL, NULL, alarm_scene_owner, alarm_scene_playback, alarm_invalid_scene, NULL, NULL};
    void *view = &f;
    s.context = refresh.context = &f;
    s.scenes = &f.scenes;
    s.sounds = &f.sounds;
    s.views = &views;
    s.refresh = &refresh;
    views.count = views.ready = 1;
    views.storage.buffers[0].data = (unsigned char *)&view;
    f.scene.movie = f.replacement.movie = &f;
    init_scene_world(&f.world, &f.scene, NULL, alarm_world_restored);
    init_scene_world(&f.replacement_world, &f.replacement, NULL, alarm_world_restored);
    f.scenes.open = &f.scene;
    f.alarm_ok = 1;
    mm_playback_state_init(&f.state);
    mm_alarm_playback_init(&f.clock);
    mm_alarm_playback_set_paused(&f.clock, &f.state, 1, &s);
    CHECK(!f.clock.paused && !f.count && !mm_alarm_playback_stop_frozen(&f.clock, &f.state));
    CHECK(mm_alarm_playback_start(&f.clock, &f.state, 12, &s) && f.state.playing && !f.clock_start);
    ALARM_EXPECT(&f, start);
    CHECK(mm_alarm_playback_schedule(&f.clock, &f.state, 1000, 10, 1, &s));
    CHECK(!f.count && f.clock.pacer.pending && f.clock.pacer.due == 1083);
    CHECK(mm_alarm_playback_schedule(&f.clock, &f.state, 1000, 15, 0, &s) && f.delay == 15 && !f.adjust);
    ALARM_EXPECT(&f, set);
    f.state.wait = MM_PLAYBACK_WAIT_SOUND;
    f.now = 1020;
    mm_alarm_playback_set_paused(&f.clock, &f.state, 1, &s);
    mm_alarm_playback_set_paused(&f.clock, &f.state, 1, &s);
    mm_alarm_playback_idle(&f.clock, &f.state, 1, &s);
    mm_alarm_playback_alarm(&f.clock, &f.state, &s);
    CHECK(f.clock.resume_render && f.clock.paused_clock == 17 && f.state.wait == MM_PLAYBACK_WAIT_SOUND);
    ALARM_EXPECT(&f, pause);
    f.now = 1520;
    f.alarm_ok = 0;
    mm_alarm_playback_set_paused(&f.clock, &f.state, 0, &s);
    CHECK(f.clock_start == 17 && !f.clock.paused && !f.clock.resume_render && f.state.stopRequested &&
          f.clock.pacer.due == 1583);
    ALARM_EXPECT(&f, resume);
    f.state.stopRequested = 0;
    f.now = 1583;
    mm_alarm_playback_idle(&f.clock, &f.state, 1, &s);
    CHECK(!f.clock.pacer.pending && !f.state.idleSeen);
    ALARM_EXPECT(&f, due);

    f.state.fadeOriginalVolume = 900;
    f.state.fadeChangedVolume = 1;
    f.state.oldSoundsEnabled = 1;
    f.clock.pacer.pending = 1;
    f.replace_on_refresh = 1;
    f.scene.runtime.disabled = MM_SCENE_EFFECT_TEXTS | MM_SCENE_EFFECT_SOUNDS;
    f.replacement.runtime.disabled = MM_SCENE_EFFECT_TEXTS;
    f.sounds.duration = MM_FRAME_SOUND_LONG;
    mm_alarm_playback_set_paused(&f.clock, &f.state, 1, &s);
    ALARM_EXPECT(&f, pause);
    CHECK(mm_alarm_playback_stop_frozen(&f.clock, &f.state) && !mm_alarm_playback_defer_render(&f.clock, &f.state));
    CHECK(mm_alarm_playback_stop(&f.clock, &f.state, &s) == 1);
    CHECK(!f.clock.pacer.pending && !f.state.fadeOriginalVolume && !f.state.fadeChangedVolume &&
          f.state.fadeVolume == -1 && f.state.soundsEnabled && f.volume == 900);
    CHECK(f.scenes.open == &f.replacement && f.replacement.runtime.disabled == MM_SCENE_EFFECT_TEXTS);
    ALARM_EXPECT(&f, stop);

    f.replace_on_refresh = 0;
    f.scenes.open = &f.scene;
    f.scene.runtime.disabled = MM_SCENE_EFFECT_TEXTS | MM_SCENE_EFFECT_SOUNDS;
    f.sounds.duration = MM_FRAME_SOUND_LONG;
    f.state.playing = f.state.scrolling = f.clock.pacer.pending = 1;
    f.state.fadeOriginalVolume = 900;
    f.state.fadeVolume = 50;
    CHECK(mm_alarm_playback_alarm(&f.clock, &f.state, &s) == 1);
    CHECK(f.clock.pacer.pending && f.state.fadeOriginalVolume == 900 && f.state.fadeVolume == 50);
    ALARM_EXPECT(&f, retry_failed);

    f.scenes.open = NULL;
    f.scenes.index = -1;
    f.sounds.duration = MM_FRAME_SOUND_LONG;
    f.state.playing = 1;
    mm_alarm_playback_alarm(&f.clock, &f.state, &s);
    ALARM_EXPECT(&f, retry_without_scene);

    f.sounds.duration = MM_FRAME_SOUND_LONG;
    f.state.playing = 1;
    f.state.fadeOriginalVolume = 0;
    mm_alarm_playback_stop(&f.clock, &f.state, &s);
    ALARM_EXPECT(&f, stop_without_scene);

    f.scenes.open = &f.scene;
    f.scene.runtime.disabled = MM_SCENE_EFFECT_TEXTS | MM_SCENE_EFFECT_SOUNDS;
    f.state.playing = 1;
    f.sounds.duration = MM_FRAME_SOUND_LONG;
    f.refresh_error = 1;
    CHECK(mm_alarm_playback_stop(&f.clock, &f.state, &s) == -31);
    CHECK(!f.state.playing && f.sounds.duration == MM_FRAME_SOUND_LONG);
    ALARM_EXPECT(&f, stop_refresh_failed);

    f.state.playing = 1;
    f.invalidate_error = 1;
    CHECK(mm_alarm_playback_set_paused(&f.clock, &f.state, 1, &s) == -32);
    CHECK(f.clock.paused);
    ALARM_EXPECT(&f, pause);
    dispose_scene_world(&f.replacement_world);
    dispose_scene_world(&f.world);
}

static void check_click_resume(void)
{
    static const int scheduled[] = {ALARM_SET};
    static const int refused[] = {ALARM_SET, MM_ALARM_QUEUE_RENDER};
    AlarmFixture f = {0};
    MMMovieRuntime runtime = {0};
    MMAlarmPlaybackServices services = {0};
    services.context = &f;
    services.set_alarm = alarm_set;
    services.effect = alarm_effect;
    f.state.playing = f.state.pausing = 1;
    f.alarm_ok = 1;
    mm_movie_runtime_resume_click(&runtime, &f.state, &services);
    CHECK(!f.delay && !f.adjust && !f.state.stopRequested && f.state.pausing);
    ALARM_EXPECT(&f, scheduled);

    f.alarm_ok = 0;
    f.state.idleSeen = 1;
    mm_movie_runtime_resume_click(&runtime, &f.state, &services);
    CHECK(f.state.stopRequested && !f.state.idleSeen);
    ALARM_EXPECT(&f, refused);
}

typedef struct SoundOutputFixture
{
    MMFrameSoundQueue queue;
    char events[32];
    size_t count;
    int refs, alarm_ok, clock_ok, playing_class;
    MMI32 interval;
    MMPlaybackState *startup_playback;
    int deferred_stop;
} SoundOutputFixture;
static void output_record(SoundOutputFixture *f, char event)
{
    CHECK(f->count + 1 < sizeof(f->events));
    f->events[f->count++] = event;
    f->events[f->count] = '\0';
}
static void output_expect(SoundOutputFixture *f, const char *events)
{
    CHECK(!strcmp(f->events, events));
    f->events[0] = '\0';
    f->count = 0;
}
static void *output_create_clock(void *p)
{
    SoundOutputFixture *f = p;
    CHECK(f->queue.initialized);
    output_record(f, 'c');
    return f->clock_ok ? p : NULL;
}
static void output_release_clock(void *p, void *clock)
{
    SoundOutputFixture *f = p;
    CHECK(clock == p && f->refs == 1 && !f->queue.count && f->queue.initialized);
    output_record(f, 'd');
}
static void output_start_clock(void *p, void *clock) { CHECK(p == clock); output_record(p, 's'); }
static void output_stop_clock(void *p, void *clock) { CHECK(p == clock); output_record(p, 't'); }
static int output_set_alarm(void *p, void *clock, MMI32 interval)
{
    SoundOutputFixture *f = p;
    CHECK(clock == p);
    f->interval = interval;
    output_record(f, 'a');
    return f->alarm_ok;
}
static void output_begin(void *p) { output_record(p, 'B'); }
static void output_end(void *p) { output_record(p, 'E'); }
static void output_play(void *p, const MMFrameSoundRequest *request)
{
    SoundOutputFixture *f = p;
    CHECK(request->sound == p && f->refs > 1 && request->offset == 15 && request->queued);
    if (f->startup_playback)
        CHECK(f->startup_playback->playing == f->deferred_stop &&
              f->startup_playback->stopRequested == f->deferred_stop && f->startup_playback->soundsEnabled);
    output_record(f, (char)('i' + request->object));
}
static void output_stop_class(void *p, MMI32 id) { output_record(p, (char)('0' + id)); }
static int output_playing_class(void *p, MMI32 id)
{
    SoundOutputFixture *f = p;
    output_record(f, (char)('X' + id));
    return f->playing_class == id;
}
static void output_retain(void *p) { ++((SoundOutputFixture *)p)->refs; }
static void output_release(void *p)
{
    SoundOutputFixture *f = p;
    CHECK(f->refs > 1);
    --f->refs;
    output_record(f, 'r');
}
static void check_sound_output(void)
{
    SoundOutputFixture f = {0};
    MMFrameSoundRequest request = {NULL, 2, 0, 500, 6, 15, 0, 1, 1};
    MMFrameSoundOutput s = {NULL, output_create_clock, output_release_clock, output_start_clock,
        output_stop_clock, output_set_alarm, output_begin, output_end, output_play, output_stop_class,
        output_playing_class};
    s.context = request.sound = &f;
    f.refs = f.alarm_ok = 1;
    mm_frame_sound_queue_prepare(&f.queue);
    CHECK(!mm_frame_sound_queue_open(&f.queue, NULL, output_retain, output_release, 0, &s));
    CHECK(f.queue.initialized && !f.queue.clock);
    mm_frame_sound_queue_close(&f.queue);
    CHECK(!f.queue.initialized);
    output_expect(&f, "c012");
    f.clock_ok = 1;
    CHECK(mm_frame_sound_queue_open(&f.queue, NULL, output_retain, output_release, 0, &s));
    CHECK(mm_frame_sound_queue_open(&f.queue, NULL, output_retain, output_release, 0, &s));
    s.context = NULL; /* Dispatch uses the binding copied at open. */
    mm_frame_sound_queue_play(&f.queue);
    output_expect(&f, "c");

    CHECK(mm_frame_sound_queue_enqueue(&f.queue, &request, 0));
    request.object = 1;
    CHECK(mm_frame_sound_queue_enqueue(&f.queue, &request, 1) && f.refs == 3);
    mm_frame_sound_queue_play(&f.queue);
    CHECK(f.refs == 1 && !f.queue.count && f.interval == MM_FRAME_SOUND_SHORT);
    output_expect(&f, "BjrirEsa");

    f.queue.duration = MM_FRAME_SOUND_LONG;
    CHECK(mm_frame_sound_queue_enqueue(&f.queue, &request, 0));
    mm_frame_sound_queue_play(&f.queue);
    output_expect(&f, "BjrE");
    CHECK(mm_frame_sound_queue_enqueue(&f.queue, &request, 0));
    f.queue.duration = MM_FRAME_SOUND_OFF;
    mm_frame_sound_queue_play(&f.queue);
    output_expect(&f, "r");

    f.queue.duration = 37;
    f.alarm_ok = 0;
    CHECK(mm_frame_sound_queue_enqueue(&f.queue, &request, 0));
    mm_frame_sound_queue_play(&f.queue);
    CHECK(f.refs == 1 && f.interval == 37);
    output_expect(&f, "BjrEsat012");
    mm_frame_sound_queue_alarm(&f.queue);
    output_expect(&f, "tt012");
    f.playing_class = 2;
    CHECK(mm_frame_sound_queue_playing(&f.queue, 1));
    output_expect(&f, "Z");
    f.playing_class = 1;
    CHECK(mm_frame_sound_queue_playing(&f.queue, 1) && !mm_frame_sound_queue_playing(&f.queue, 0));
    output_expect(&f, "ZYX");
    CHECK(mm_frame_sound_queue_enqueue(&f.queue, &request, 0));
    mm_frame_sound_queue_close(&f.queue);
    CHECK(f.refs == 1 && !f.queue.initialized && !f.queue.clock);
    output_expect(&f, "t012rd");
    mm_frame_sound_queue_close(&f.queue);
    output_expect(&f, "");
}

static void startup_failure_effect(void *p, MMAlarmPlaybackEffect effect, int value)
{
    SoundOutputFixture *f = p;
    MMPlaybackState *state = f->startup_playback;
    CHECK(value == 0 && f->queue.count == 1 && state->soundsEnabled && !state->stopRequested);
    if (effect == MM_ALARM_NOTIFY_STOPPED)
    {
        CHECK(state->playing);
        output_record(f, 'N');
    }
    else
    {
        CHECK(effect == MM_ALARM_CLEAR_PLAYING && !state->playing && !f->deferred_stop);
        output_record(f, 'C');
    }
}
static void check_startup_failure(void)
{
    SoundOutputFixture f = {0};
    MMPlaybackState state;
    MMFrameSoundRequest request = {NULL, 2, 0, 500, 6, 15, 0, 1, 1};
    MMFrameSoundOutput sound = {NULL, output_create_clock, output_release_clock, NULL, output_stop_clock,
                                NULL, output_begin, output_end, output_play, output_stop_class, NULL};
    MMAlarmPlaybackServices alarm = {0};
    int deferred;
    sound.context = request.sound = alarm.context = &f;
    alarm.effect = startup_failure_effect;
    f.refs = f.clock_ok = 1;
    mm_frame_sound_queue_prepare(&f.queue);
    CHECK(mm_frame_sound_queue_open(&f.queue, NULL, output_retain, output_release, 0, &sound));
    output_expect(&f, "c");
    f.queue.duration = MM_FRAME_SOUND_LONG;
    f.startup_playback = &state;
    for (deferred = 0; deferred < 2; ++deferred)
    {
        mm_playback_state_init(&state);
        state.playing = state.soundsEnabled = 1;
        state.oldSoundsEnabled = deferred;
        f.deferred_stop = deferred;
        CHECK(mm_frame_sound_queue_enqueue(&f.queue, &request, 0));
        mm_movie_runtime_playback_start_failed(&state, &f.queue, deferred, &alarm);
        output_expect(&f, deferred ? "NBirE" : "NCBirE");
        CHECK(state.playing == deferred && state.stopRequested == deferred && state.soundsEnabled == deferred);
        CHECK(f.refs == 1 && !f.queue.count);
    }
    mm_frame_sound_queue_close(&f.queue);
    output_expect(&f, "t012d");
}

typedef struct PlayRuntimeFixture
{
    MMMovieRuntime runtime;
    MMPlaybackState playback;
    MMMovieScenes scenes;
    MMMovieState movie;
    MMSceneOwner scene;
    SceneWorldFixture world;
    MMActorOwner actor;
    MMActorMotionSound replay_cue;
    MMBodyState body;
    MMBodyRuntimeServices body_services;
    MMSceneSound background;
    SoundOutputFixture output;
    int alarm_ok, replay_ok, mute, display_fail, refresh_error, scope_calls, scope_error;
} PlayRuntimeFixture;
static void play_runtime_init_queue(PlayRuntimeFixture *f)
{
    MMFrameSoundQueue *queue = &f->runtime.sounds;
    f->output.refs = 1;
    mm_frame_sound_queue_prepare(queue);
    CHECK(mm_frame_sound_queue_init(queue, NULL, output_retain, output_release, 0));
    queue->output.context = &f->output;
    queue->output.stop_class = output_stop_class;
    queue->output.begin = output_begin;
    queue->output.play = output_play;
    queue->output.end = output_end;
    queue->duration = MM_FRAME_SOUND_LONG;
}

static int play_runtime_queue(PlayRuntimeFixture *f)
{
    MMFrameSoundRequest request = {NULL, 2, 0, 500, 6, 15, 0, 1, 1};
    request.sound = &f->output;
    return mm_frame_sound_queue_enqueue(&f->runtime.sounds, &request, 0);
}
static MMSceneOwner *play_runtime_owner(void *p)
{
    PlayRuntimeFixture *f = p;
    output_record(&f->output, 'Q');
    return &f->scene;
}
static int play_runtime_seek_check(void *p)
{
    PlayRuntimeFixture *f = p;
    CHECK(!f->playback.playing && f->scene.data.currentFrame == f->scene.data.firstFrame &&
          f->actor.runtime.state.frame == f->scene.data.currentFrame);
    output_record(&f->output, 'W');
    return 0;
}
static int play_runtime_playing(void *p)
{
    return ((PlayRuntimeFixture *)p)->playback.playing;
}
static void play_runtime_seek_notice(void *p, int kind, int value)
{
    (void)p;
    CHECK(!value && (kind == MM_SCENE_RESET_PAUSE || kind == MM_SCENE_INVALIDATE ||
                     kind == MM_SCENE_SOUND_INDICATOR));
}
static double play_runtime_fps(void *p)
{
    output_record(&((PlayRuntimeFixture *)p)->output, 'F');
    return 24;
}
static MMPlaybackU32 play_runtime_time(void *p)
{
    output_record(&((PlayRuntimeFixture *)p)->output, 'T');
    return 17;
}
static void play_runtime_clock(void *p, MMPlaybackU32 ticks)
{
    CHECK(ticks == 0);
    output_record(&((PlayRuntimeFixture *)p)->output, 'S');
}
static int play_runtime_alarm(void *p, MMPlaybackI32 delay, int adjust)
{
    PlayRuntimeFixture *f = p;
    CHECK(f->playback.playing && !delay && !adjust);
    output_record(&f->output, 'A');
    return f->alarm_ok;
}
static void play_runtime_effect(void *p, MMAlarmPlaybackEffect effect, int value)
{
    PlayRuntimeFixture *f = p;
    char event;
    CHECK(value == (effect == MM_ALARM_PLAYING_NOTICE && f->playback.playing));
    switch (effect)
    {
    case MM_ALARM_PLAYING_NOTICE: event = value ? 'L' : 'l'; break;
    case MM_ALARM_NOTIFY_STOPPED: event = 'N'; break;
    case MM_ALARM_CLEAR_PLAYING: event = 'C'; break;
    case MM_ALARM_ENABLE_ACCELERATORS: event = 'e'; break;
    case MM_ALARM_REMOVE: event = 'm'; break;
    case MM_ALARM_CLEAR_CLICK_PAUSE: event = 'c'; break;
    case MM_ALARM_STOP_AUDIO: event = 'a'; break;
    default: CHECK(0); return;
    }
    output_record(&f->output, event);
}
static int play_runtime_refresh(void *p, MMMovieViewRefreshEffect effect, MMMovieViewRefreshRequest *request)
{
    PlayRuntimeFixture *f = p;
    if (f->playback.playing)
        CHECK(f->scene.data.currentFrame == f->scene.data.firstFrame);
    if (effect == MM_MOVIE_REFRESH_UPDATE_SCROLLBARS)
    {
        output_record(&f->output, 'V');
        if (!f->playback.playing)
            CHECK(f->scene.runtime.disabled == MM_SCENE_EFFECT_PAUSES);
        return f->refresh_error ? -25 : 1;
    }
    CHECK(request->view == f);
    if (effect == MM_MOVIE_REFRESH_ACTIVE_VIEW)
        request->active = NULL;
    else
    {
        CHECK(effect == MM_MOVIE_REFRESH_INVALIDATE && request->damage_mode == MM_GRAPHICS_DAMAGE_SYSTEM);
        output_record(&f->output, 'I');
    }
    return 1;
}
static int replay_actor_cels(void *p, MMI32 action, MMI32 *count)
{
    (void)p;
    CHECK(!action);
    *count = 1;
    return 1;
}
static int play_runtime_replay_cue(void *p, const MMActorSound *cue)
{
    PlayRuntimeFixture *f = p;
    CHECK(cue->cel == 0 && !f->scene.selected_actor);
    CHECK(f->scene.runtime.disabled == MM_SCENE_EFFECT_TEXTS && f->runtime.sounds.duration == MM_FRAME_SOUND_LONG);
    output_record(&f->output, 'P');
    CHECK(f->playback.playing && f->playback.soundsEnabled && play_runtime_queue(f));
    return f->replay_ok;
}
static void play_runtime_bind_sound(void *p, MMActorSoundServices *out)
{
    MMActorSoundServices sound = {0};
    sound.context = p;
    sound.cues_only = 1;
    sound.cel_count = replay_actor_cels;
    sound.cue = play_runtime_replay_cue;
    *out = sound;
}
static int play_runtime_view(void *p)
{
    PlayRuntimeFixture *f = p;
    CHECK(f->runtime.sounds.duration == MM_FRAME_SOUND_LONG);
    return 0;
}
static void play_runtime_hilite(void *p, void *actor, int selected)
{
    PlayRuntimeFixture *f = p;
    CHECK(actor == f->scene.selected_actor && !selected);
    output_record(&f->output, 'X');
}
static void play_runtime_selection_notice(void *p)
{
    (void)p;
}
static void play_runtime_selection(void *p, MMSceneSelectionServices *selection)
{
    PlayRuntimeFixture *f = p;
    MMSceneSelectionServices s = {0};
    s.context = f;
    s.owner = &f->scene;
    s.view_mode = play_runtime_view;
    s.hilite = play_runtime_hilite;
    s.invalidate = s.action_menu = s.text_notice = play_runtime_selection_notice;
    *selection = s;
}
static void play_runtime_bind_actor(void *object, MMActorPlaybackServices *out)
{
    MMActorOwner *actor = object;
    PlayRuntimeFixture *f = actor->runtime.scene;
    MMActorPlaybackServices services = {0};
    CHECK(actor == &f->actor && f->playback.playing);
    output_record(&f->output, 'J');
    services.owner = actor;
    *out = services;
}
static void play_runtime_rendered(void *p, const MMRenderFrame *frame)
{
    PlayRuntimeFixture *f = p;
    const MMMovieLiveFrame *position = mm_scene_playback_position(&f->scene);
    CHECK(f->playback.playing && f->runtime.sounds.count == 1);
    CHECK(frame->scene->position.phase == (position ? position->phase : 0));
    if (position)
        CHECK(frame->scene->position.frame == position->frame);
    output_record(&f->output, 'K');
}
static void play_runtime_restored(void *p)
{
    PlayRuntimeFixture *f = p;
    CHECK(!f->playback.playing && f->runtime.sounds.count == 1);
    output_record(&f->output, 'H');
}
static int play_runtime_world(void *p, MMWorldAccess access, MMWorldApply apply, const void *request)
{
    PlayRuntimeFixture *f = p;
    return with_scene_world(&f->world, access, apply, request);
}
static void play_runtime_bind_scene(void *p, MMSceneRuntimeServices *runtime);
static void play_runtime_bind_playback(void *p, MMScenePlaybackServices *playback)
{
    PlayRuntimeFixture *f = p;
    MMScenePlaybackServices s = {0};
    s.context = f;
    s.owner = &f->scene;
    s.bind_actor_playback = play_runtime_bind_actor;
    s.bind_runtime = play_runtime_bind_scene;
    *playback = s;
}
static int play_runtime_stop_view(void *p, void *view)
{
    PlayRuntimeFixture *f = p;
    CHECK(view == f && f->playback.playing && f->playback.stopRequested);
    output_record(&f->output, 'v');
    return 1;
}
static void play_runtime_stop_clock(void *p) { output_record(&((PlayRuntimeFixture *)p)->output, 'h'); }
static int play_runtime_fades(void *p) { output_record(&((PlayRuntimeFixture *)p)->output, 'F'); return 1; }
static void play_runtime_pause_audio(void *p, int paused)
{
    PlayRuntimeFixture *f = p;
    CHECK(!paused && !f->runtime.transport.paused && !f->playback.playing);
    output_record(&f->output, 'u');
}
static void play_runtime_disable(void *p) { output_record(&((PlayRuntimeFixture *)p)->output, 'D'); }
static void play_runtime_update(void *p) { output_record(&((PlayRuntimeFixture *)p)->output, 'U'); }
static void play_runtime_background(void *p, MMSceneSound *packet, MMU32 start)
{
    PlayRuntimeFixture *f = p;
    CHECK(packet == &f->background && packet->sty == MM_SCENE_EVENT_MIDI);
    CHECK(start == (f->mute ? 666U : 0U));
    if (f->mute)
        f->playback.soundsEnabled = 0;
    output_record(&f->output, 'G');
}
static MMI32 play_runtime_route_count(void *route)
{
    CHECK(!route);
    return 0;
}
static MMBodyState *play_runtime_body_state(void *p, void *body)
{
    CHECK(body == &((PlayRuntimeFixture *)p)->body);
    return body;
}
static int play_runtime_body_attached(void *p, void *actors)
{
    (void)p;
    CHECK(!actors);
    return 0;
}
static const MMActorOwner *borrow_runtime_actor(void *p, void *actor)
{
    (void)p;
    return actor;
}

static void play_runtime_actor_services(void *p, MMActorPlaybackServices *out)
{
    MMActorOwner *actor = p;
    PlayRuntimeFixture *f = actor->runtime.scene;
    MMActorPlaybackServices playback = {0};
    playback.owner = actor;
    playback.timeline.motion.route_count = play_runtime_route_count;
    playback.effects.context = f;
    playback.effects.fault = play_runtime_seek_check;
    playback.effects.event_hooks.context = f;
    playback.effects.event_hooks.bind_sound = play_runtime_bind_sound;
    playback.effects.renderer.body = &f->body_services;
    *out = playback;
}
static void play_runtime_bind_scene(void *p, MMSceneRuntimeServices *runtime)
{
    PlayRuntimeFixture *f = p;
    MMSceneRuntimeServices s = {0};
    s.context = s.events.context = f;
    s.events.owner = &f->scene;
    s.events.play_sound = play_runtime_background;
    s.events.bind_actor_playback = play_runtime_actor_services;
    s.events.actor_owner = borrow_runtime_actor;
    s.notice = play_runtime_seek_notice;
    s.playing = play_runtime_playing;
    s.with_world = play_runtime_world;
    *runtime = s;
}
static int play_runtime_scope(void *p, MMMovieSceneOperation operation, void *request)
{
    PlayRuntimeFixture *f = p;
    MMMovieSceneServices scenes = {0};
    ++f->scope_calls;
    if (f->scope_error)
        return f->scope_error;
    scenes.state = &f->scenes;
    scenes.movie = &f->movie;
    scenes.bind_runtime = play_runtime_bind_scene;
    return operation(request, &scenes);
}
static void check_play_runtime(void)
{
    enum { EMPTY, REWIND, MID_SCENE, CLOCK_FAILURE, REPLAY_FAILURE, UNPLACED_ACTOR, FROZEN, CLICK_WAIT,
           SOUND_WAIT, OPENING_REFRESH_FAILURE, STOP_REFRESH_FAILURE };
    static const char *const expected[] = {
        "N", "012rQWTFSLAXPJKDQVIUGBirE", "012rQTFSLAXPJKDQGr",
        "012rQTFSLANC", "012rQTFSLAXPNBirE", "012rQTFSLAXPJNBirE",
        "TvFehmCTuIcQVIHlNa", "TvFehmCcQVIHlNar", "TvFehmCcQVIHlNaBirEsa",
        "012rQWTFSLAXPJKDQV", "TvFehmCcQV"
    };
    int scenario;
    for (scenario = EMPTY; scenario <= STOP_REFRESH_FAILURE; ++scenario)
    {
        PlayRuntimeFixture f = {0};
        MMAlarmPlaybackServices alarm = {0};
        MMDocumentViews views = {0};
        MMMovieViewRefreshServices refresh = {NULL, play_runtime_refresh, NULL, NULL};
        MMMovieRenderServices render = {0};
        MMMoviePlayServices s = {NULL, NULL, play_runtime_fps,
            play_runtime_selection, play_runtime_disable, play_runtime_update};
        MMFrameSoundQueue *queue = &f.runtime.sounds;
        void *actor = &f.actor;
        void *view = &f;
        int prepare_failed = scenario == REPLAY_FAILURE || scenario == UNPLACED_ACTOR;
        int rewind = scenario == REWIND || scenario == OPENING_REFRESH_FAILURE;
        s.context = alarm.context = refresh.context = render.context = &f;
        s.render = &render;
        render.alarm = &alarm;
        render.bind_view = play_runtime_stop_view;
        render.with_movie_scenes = play_runtime_scope;
        alarm.wall_time = play_runtime_time;
        alarm.start_clock = play_runtime_clock;
        alarm.stop_clock = play_runtime_stop_clock;
        alarm.pause_audio = play_runtime_pause_audio;
        alarm.audio_fades_disabled = play_runtime_fades;
        alarm.set_alarm = play_runtime_alarm;
        alarm.effect = play_runtime_effect;
        alarm.scenes = &f.scenes;
        alarm.sounds = queue;
        alarm.scene_owner = play_runtime_owner;
        alarm.scene_playback = play_runtime_bind_playback;
        alarm.views = &views;
        alarm.refresh = &refresh;
        views.ready = views.count = 1;
        views.storage.buffers[0].data = (unsigned char *)&view;
        mm_playback_state_init(&f.playback);
        mm_alarm_playback_init(&f.runtime.transport);
        f.movie.sceneCount = 1;
        f.scenes.open = scenario == EMPTY ? NULL : &f;
        f.scene.data.firstFrame = -2;
        f.scene.data.lastFrame = 9;
        f.scene.data.currentFrame = rewind ? 9 : 2;
        f.actor.runtime.scene = &f;
        f.actor.runtime.body = &f.body;
        f.actor.runtime.first = scenario == UNPLACED_ACTOR ? MM_ACTOR_FRAME_UNPLACED : f.scene.data.firstFrame;
        f.actor.runtime.last = f.scene.data.lastFrame;
        f.actor.runtime.state.frame = rewind ? f.scene.data.firstFrame : f.scene.data.currentFrame;
        f.actor.runtime.state.onStage = 1;
        f.actor.sounds.count = 1;
        f.actor.sounds.storage.buffers[0].data = (unsigned char *)&f.replay_cue;
        f.body_services.shape.context = &f;
        f.body_services.shape.state = play_runtime_body_state;
        f.body_services.attached = play_runtime_body_attached;
        f.scene.runtime.disabled = MM_SCENE_EFFECT_PAUSES | MM_SCENE_EFFECT_TEXTS;
        f.scene.selected_actor = actor;
        f.scene.members[MM_SCENE_ACTORS].count = 1;
        f.scene.members[MM_SCENE_ACTORS].storage.buffers[0].data = (unsigned char *)&actor;
        f.background.sty = MM_SCENE_EVENT_MIDI;
        f.scene.owned[MM_SCENE_BACKGROUND_SOUND] = &f.background;
        f.scene.runtime.background_frame = f.scene.data.firstFrame;
        f.alarm_ok = scenario != CLOCK_FAILURE;
        f.replay_ok = scenario != REPLAY_FAILURE;
        f.mute = scenario == MID_SCENE;
        f.refresh_error = scenario == OPENING_REFRESH_FAILURE || scenario == STOP_REFRESH_FAILURE;
        f.playback.playing = (scenario >= FROZEN && scenario <= SOUND_WAIT) || scenario == STOP_REFRESH_FAILURE;
        f.runtime.transport.paused = scenario == FROZEN;
        f.playback.pausing = scenario == CLICK_WAIT || scenario == SOUND_WAIT || scenario == STOP_REFRESH_FAILURE;
        f.playback.wait = scenario == SOUND_WAIT ? MM_PLAYBACK_WAIT_SOUND : MM_PLAYBACK_WAIT_NONE;
        f.playback.oldSoundsEnabled = scenario == SOUND_WAIT;
        init_scene_world(&f.world, &f, play_runtime_rendered, play_runtime_restored);
        play_runtime_init_queue(&f);
        if (scenario == SOUND_WAIT)
        {
            queue->clock = &f.output;
            queue->output.start_clock = output_start_clock;
            queue->output.set_alarm = output_set_alarm;
            f.output.alarm_ok = 1;
        }
        queue->duration = MM_FRAME_SOUND_SHORT;
        CHECK(play_runtime_queue(&f));
        if (scenario == EMPTY)
        {
            f.scope_error = -38;
            CHECK(mm_movie_runtime_play(&f.runtime, &f.playback, &s) == -38);
            CHECK(!f.playback.playing && queue->count == 1 && f.scope_calls == 1);
            f.scope_error = f.scope_calls = 0;
        }

        CHECK(mm_movie_runtime_play(&f.runtime, &f.playback, &s) == (f.refresh_error ? -25 : 1));
        CHECK(f.scope_calls == 1);
        output_expect(&f.output, expected[scenario]);
        CHECK(f.playback.playing == (rewind || scenario == MID_SCENE || prepare_failed));
        CHECK(f.playback.stopRequested == prepare_failed);
        CHECK(f.runtime.transport.pacer.fps == ((scenario >= REWIND && scenario <= UNPLACED_ACTOR) || rewind ? 24 : -1));
        CHECK(f.scene.data.currentFrame == (rewind ? -2 : 2));
        CHECK(f.actor.runtime.prerendered == (rewind || scenario == MID_SCENE));
        CHECK(f.body.shape.hidden == f.actor.runtime.prerendered);
        CHECK(queue->count == (unsigned)(scenario == EMPTY || scenario == FROZEN || f.refresh_error));
        if (scenario == SOUND_WAIT)
            CHECK(f.output.interval == MM_FRAME_SOUND_SHORT);
        mm_frame_sound_queue_dispose(queue);
        CHECK(f.output.refs == 1);
        dispose_scene_world(&f.world);
    }
}

static int display_frame(void *p, MMMovieFrameDisplayEffect effect)
{
    static const char trace[] = "OSPT";
    PlayRuntimeFixture *f = p;
    CHECK((unsigned)effect < sizeof(trace) - 1);
    output_record(&f->output, trace[effect]);
    if (effect == MM_MOVIE_FRAME_UPDATE_SCROLLBARS)
        f->playback.soundsEnabled = !f->mute;
    if (effect == MM_MOVIE_FRAME_PRESENT)
        CHECK(!f->runtime.sounds.count && f->output.refs == 1);
    return (int)effect + 2 == f->display_fail ? -19 : 1;
}

static void *display_target(void *view)
{
    return view;
}

static void display_mark(void *p, void *view, const MMRegion *region)
{
    PlayRuntimeFixture *f = p;
    CHECK(view == f && region->bounds.left == 1 && region->bounds.top == 2 &&
          region->bounds.right == 3 && region->bounds.bottom == 4);
    output_record(&f->output, 'M');
}

static int display_world(void *p, MMWorldAccess access, MMWorldApply apply, const void *request)
{
    PlayRuntimeFixture *f = p;
    MMWorldRender render = {0};
    MMWorldBuffers buffers = {0};
    MMWorldRenderServices rendering = {0};
    MMWorldPresentationServices presentation = {NULL, display_mark, NULL};
    MMWorldBinding world = {0};
    const MMPixelRect damage = {1, 2, 3, 4};
    world.buffers = &buffers;
    if (access == MM_WORLD_BIND_RENDER)
    {
        output_record(&f->output, 'R');
        if (f->display_fail == 1)
            return -19;
        world.render = &render;
        world.render_services = &rendering;
    }
    else
    {
        CHECK(access == MM_WORLD_BIND_PRESENTATION);
        if (f->display_fail == 7)
        {
            output_record(&f->output, 'M');
            return -19;
        }
        buffers.scale = 1;
        mm_region_set_rect(&buffers.dirty_screen, &damage);
        presentation.context = f;
        world.presentation = &presentation;
    }
    return apply(request, &world);
}

static int display_refresh(void *p, MMMovieViewRefreshEffect effect, MMMovieViewRefreshRequest *request)
{
    PlayRuntimeFixture *f = p;
    CHECK(effect == MM_MOVIE_REFRESH_CAPTURE_DEBUG && !request->view);
    output_record(&f->output, 'C');
    return f->display_fail == 6 ? -19 : 1;
}

static void check_display_frame(void)
{
    static const struct DisplayCase
    {
        int fail, mute;
        const char *trace;
    } cases[] = {
        {0, 0, "RCMOSBirEPT"}, {0, 1, "RCMOSrPT"},
        {1, 0, "R"}, {2, 0, "RCMO"}, {3, 0, "RCMOS"},
        {4, 0, "RCMOSBirEP"}, {5, 0, "RCMOSBirEPT"},
        {6, 0, "RC"}, {7, 0, "RCM"}
    };
    unsigned i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
    {
        const struct DisplayCase *test = &cases[i];
        PlayRuntimeFixture f = {0};
        MMDocumentViews views = {0};
        MMMovieWorldServices world = {NULL, NULL, NULL, NULL, display_world};
        MMMovieViewRefreshServices refresh = {NULL, display_refresh, NULL, display_target};
        MMMovieFrameDisplayServices s = {NULL, display_frame, NULL, NULL};
        void *view = &f;
        views.ready = views.count = 1;
        views.storage.buffers[0].data = (unsigned char *)&view;
        world.context = refresh.context = s.context = &f;
        world.movie = &f.movie;
        world.scenes = &f.scenes;
        refresh.world = &world;
        s.views = &views;
        s.refresh = &refresh;
        f.display_fail = test->fail;
        f.mute = test->mute;
        f.playback.soundsEnabled = test->mute;
        play_runtime_init_queue(&f);
        CHECK(play_runtime_queue(&f));
        CHECK(mm_movie_runtime_display_frame(&f.runtime, &f.playback, &s) == (test->fail ? -19 : 1));
        output_expect(&f.output, test->trace);
        CHECK(f.runtime.sounds.count == (unsigned)(test->fail != 0 && test->fail != 4 && test->fail != 5));
        mm_frame_sound_queue_dispose(&f.runtime.sounds);
        CHECK(f.output.refs == 1);
    }
}

enum RenderScenario
{
    R_ADVANCE, R_SWITCH, R_LAST, R_ADVANCE_FAIL, R_SWITCH_FAIL, R_REPLAY_FAIL,
    R_ABORT, R_SCROLL, R_SCOPE_FAIL, R_SWITCH_SCOPE_FAIL, R_WORLD_SCOPE_FAIL, R_DISPLAY_SCOPE_FAIL,
    R_DEFERRED, R_BIND_VIEW_FAIL
};

typedef struct RenderRuntimeFixture
{
    MMMovieRuntime runtime;
    MMPlaybackState playback;
    MMMovieState movie;
    MMMovieScenes scenes;
    MMSceneOwner outgoing, incoming, restored;
    MMActorOwner actors[3];
    MMActorMotionSound replay_cue;
    ChunkIndexFixture archive;
    SoundOutputFixture output;
    enum RenderScenario scenario;
    int stopped_loops;
} RenderRuntimeFixture;

static MMSceneOwner *render_scene_owner(void *scene) { return scene; }

static int render_fades(void *context)
{
    RenderRuntimeFixture *f = context;
    output_record(&f->output, 'F');
    return 1;
}

static MMPlaybackU32 render_time(void *context)
{
    RenderRuntimeFixture *f = context;
    output_record(&f->output, 'T');
    return 1000;
}

static int render_bind_view(void *context, void *view)
{
    RenderRuntimeFixture *f = context;
    CHECK(view == f);
    output_record(&f->output, 'v');
    return f->scenario == R_BIND_VIEW_FAIL ? -27 : 1;
}

static int render_caption_call(void *context, MMTextBoxOperation operation, MMTextBoxRequest *request)
{
    RenderRuntimeFixture *f = context;
    if (operation == MM_TBOX_VIEW)
        request->object = f;
    else
    {
        CHECK(operation == MM_TBOX_NEEDS_SCROLL && request->object == f);
        output_record(&f->output, f->scenario == R_SCROLL ? 'q' : 'Q');
        request->value = 0;
    }
    return 1;
}

static int render_caption(void *context, void *caption, MMTextBoxRuntimeApply apply, void *operation_context)
{
    RenderRuntimeFixture *f = context;
    MMTextBoxState state = {0};
    MMTextBoxRuntime box = {0};
    MMTextBoxRuntimeServices runtime = {0};
    CHECK(caption == f && (operation_context != NULL) == (f->scenario == R_SCROLL));
    if (operation_context)
        CHECK(operation_context == &f->playback.scrolling && !f->playback.scrolling);
    runtime.context = f;
    runtime.call = render_caption_call;
    state.first = state.current = f->outgoing.data.currentFrame;
    return apply(operation_context, &state, &box, &runtime);
}

static void render_archive_graph(void *archive, MMMovieSessionGraph *graph)
{
    *graph = fixture_scene_graph(archive);
}

static int render_autosave(void *context)
{
    RenderRuntimeFixture *f = context;
    CHECK(f->scenes.open == &f->outgoing && f->scenes.index == 0);
    return 1;
}

static void render_switch_noop(void *context)
{
    (void)context;
}

static void render_stop_loops(void *context)
{
    RenderRuntimeFixture *f = context;
    CHECK(!f->scenes.open && f->scenes.index == -1);
    ++f->stopped_loops;
}

static void *render_scene_read(void *context, void *archive, MMU32 number, const MMMovieSession *session)
{
    RenderRuntimeFixture *f = context;
    MMI32 index = fixture_scene_slot(&f->archive, number);
    CHECK(archive == &f->archive && session && session == f->movie.session);
    CHECK(!f->scenes.open && f->scenes.index == -1 && f->stopped_loops == 1);
    if (index == 1)
    {
        output_record(&f->output, 'I');
        return f->scenario == R_SWITCH_FAIL ? NULL : &f->incoming;
    }
    CHECK(index == 0 && f->scenario == R_SWITCH_FAIL);
    output_record(&f->output, 'O');
    return &f->restored;
}

static void render_scene_change(void *context)
{
    RenderRuntimeFixture *f = context;
    CHECK(f->scenes.index == -1);
    CHECK(f->scenes.open == (f->scenario == R_SWITCH_FAIL ? &f->restored : &f->incoming));
    output_record(&f->output, 'C');
}

static int render_replay_cue(void *context, const MMActorSound *cue)
{
    RenderRuntimeFixture *f = context;
    CHECK(cue->cel == 0 && f->scenes.open == &f->incoming);
    CHECK(f->incoming.runtime.disabled == MM_SCENE_EFFECT_TEXTS);
    output_record(&f->output, 'R');
    return f->scenario != R_REPLAY_FAIL;
}

static void render_bind_sound(void *context, MMActorSoundServices *out)
{
    MMActorSoundServices sound = {0};
    sound.context = context;
    sound.cues_only = 1;
    sound.cel_count = replay_actor_cels;
    sound.cue = render_replay_cue;
    *out = sound;
}

static int render_actor_seek_check(void *context)
{
    MMActorOwner *actor = context;
    RenderRuntimeFixture *f = actor->runtime.scene;
    const MMSceneOwner *scene = f->scenes.open;
    CHECK(actor->runtime.state.frame == scene->data.currentFrame);
    CHECK(scene->runtime.publication.phase == MM_MOVIE_FRAME_PARTIAL);
    if (scene != &f->outgoing)
    {
        CHECK(scene->data.currentFrame == scene->data.firstFrame);
        CHECK(f->scenes.index == (scene == &f->incoming ? 1 : 0));
        output_record(&f->output, 'K');
        return 0;
    }
    CHECK(scene->data.currentFrame == -2 && f->outgoing.runtime.disabled == MM_SCENE_EFFECT_TEXTS);
    output_record(&f->output, 'A');
    return f->scenario == R_ADVANCE_FAIL ? -3 : 0;
}

static void render_bind_actor(void *p, MMActorPlaybackServices *out)
{
    MMActorOwner *actor = p;
    MMActorPlaybackServices playback = {0};
    playback.owner = actor;
    playback.effects.context = actor;
    playback.effects.fault = render_actor_seek_check;
    playback.effects.event_hooks.context = actor->runtime.scene;
    playback.effects.event_hooks.bind_sound = render_bind_sound;
    *out = playback;
}

static int render_caption_view_count(void *context, MMTextBoxOperation operation, MMTextBoxRequest *request)
{
    RenderRuntimeFixture *f = context;
    CHECK(operation == MM_TBOX_VIEW_COUNT && f->scenes.open == &f->outgoing);
    CHECK(f->outgoing.data.currentFrame == -3 && f->outgoing.runtime.disabled == MM_SCENE_EFFECT_ACTORS);
    CHECK(f->outgoing.runtime.publication.phase == MM_MOVIE_FRAME_PREPARED);
    request->value = 0;
    return 1;
}

static int render_seek_caption(void *caption, MMTextBoxRuntimeApply apply, void *context)
{
    MMTextBoxState state = {0};
    MMTextBoxRuntime box = {0};
    MMTextBoxRuntimeServices services = {0};
    services.context = caption;
    services.call = render_caption_view_count;
    CHECK(apply(context, &state, &box, &services) > 0 && state.current == -3);
    return 1;
}

static int render_scene_idle(void *context)
{
    (void)context;
    return 0;
}

static void render_scene_notice(void *context, int kind, int value)
{
    RenderRuntimeFixture *f = context;
    (void)value;
    if (kind == MM_SCENE_INVALIDATE && f->outgoing.runtime.disabled == MM_SCENE_EFFECT_ACTORS)
        output_record(&f->output, 'P');
}

static void render_bind_runtime(void *scene, MMSceneRuntimeServices *services)
{
    MMSceneOwner *owner = scene;
    RenderRuntimeFixture *f = owner->movie;
    MMSceneRuntimeServices runtime = {0};
    runtime.context = f;
    runtime.movie = f->movie.session;
    runtime.events.owner = owner;
    runtime.events.bind_actor_playback = render_bind_actor;
    runtime.events.actor_owner = borrow_runtime_actor;
    runtime.events.with_caption = render_seek_caption;
    runtime.playing = runtime.recording = render_scene_idle;
    runtime.notice = render_scene_notice;
    *services = runtime;
}

static int render_scene_scope(void *context, void *scene, MMSceneRuntimeApply apply, void *request)
{
    RenderRuntimeFixture *f = context;
    MMSceneRuntimeServices runtime;
    CHECK(scene == f->scenes.open);
    if (f->scenario == R_SCOPE_FAIL && f->outgoing.runtime.disabled == MM_SCENE_EFFECT_TEXTS)
    {
        output_record(&f->output, 'A');
        return -13;
    }
    render_bind_runtime(scene, &runtime);
    return apply(request, &runtime);
}

static int render_movie_scene_scope(void *context, MMMovieSceneOperation run, void *request)
{
    RenderRuntimeFixture *f = context;
    MMMovieSceneServices scenes = {0};
    CHECK(f->playback.transition == 9 &&
          f->scenes.open == &f->outgoing && f->outgoing.runtime.disabled == MM_SCENE_EFFECT_TEXTS);
    output_record(&f->output, 'S');
    if (f->scenario == R_SWITCH_SCOPE_FAIL)
        return -17;
    scenes.context = f;
    scenes.state = &f->scenes;
    scenes.movie = &f->movie;
    scenes.autosave = render_autosave;
    scenes.stop_loops = render_stop_loops;
    scenes.memory_cleanup = render_switch_noop;
    scenes.session.graph = render_archive_graph;
    scenes.read = render_scene_read;
    scenes.edit = fixture_chunk_edit;
    scenes.close = scenes.invalidate = scenes.sound_frame = render_switch_noop;
    scenes.scene_change = render_scene_change;
    scenes.bind_runtime = render_bind_runtime;
    return run(request, &scenes);
}

static int render_effect(void *context, MMMovieRenderEffect effect, MMI32 value)
{
    static const char events[] = "vBcsf!";
    RenderRuntimeFixture *f = context;
    CHECK((unsigned)effect < sizeof(events) - 1);
    output_record(&f->output, events[effect]);
    if (effect == MM_MOVIE_RENDER_BATCH_SCENE)
        CHECK(value == 1);
    if (effect == MM_MOVIE_RENDER_BATCH_FRAME)
        CHECK(value == -2);
    if (effect == MM_MOVIE_RENDER_BATCH_FAILURE)
    {
        CHECK(!f->playback.stopRequested);
        CHECK(value == (f->scenario == R_ADVANCE_FAIL ? MM_PLAYBACK_ADVANCE_FRAME :
                        f->scenario == R_SWITCH_FAIL ? MM_PLAYBACK_SWITCH_SCENE : MM_PLAYBACK_REPLAY_SCENE));
    }
    return effect == MM_MOVIE_RENDER_BATCH_FRAME && f->scenario == R_ABORT ? -11 : 1;
}

static int render_display_effect(void *context, MMMovieFrameDisplayEffect effect)
{
    RenderRuntimeFixture *f = context;
    if (effect == MM_MOVIE_FRAME_OBSERVE)
        output_record(&f->output, 'D');
    return 1;
}

static int render_display_refresh(void *context, MMMovieViewRefreshEffect effect, MMMovieViewRefreshRequest *request)
{
    RenderRuntimeFixture *f = context;
    CHECK(effect == MM_MOVIE_REFRESH_CAPTURE_DEBUG && !request->view);
    output_record(&f->output, 'd');
    return 1;
}

static void *render_world_child(void *context, void *actor)
{
    (void)context;
    (void)actor;
    return NULL;
}

static int render_world_has(void *context, int callback)
{
    (void)context;
    CHECK(callback == MM_WORLD_BEGIN);
    return 0;
}

static void render_world_options(void *context, int *wire, int *flat, int *no_texture)
{
    (void)context;
    *wire = *flat = *no_texture = 0;
}

static void render_world_frame(void *context, const MMRenderFrame *frame)
{
    RenderRuntimeFixture *f = context;
    const MMSceneOwner *active = f->scenario == R_SWITCH ? &f->incoming : &f->outgoing;
    const MMMovieLiveFrame *position = &frame->scene->position;
    if (f->scenes.open == &f->outgoing && f->outgoing.data.currentFrame == -3)
    {
        CHECK(frame->scene->session == f->movie.session);
        CHECK(position->phase == MM_MOVIE_FRAME_COMMITTED && position->frame == -3);
        output_record(&f->output, 'w');
        return;
    }
    CHECK(f->scenes.open == active && frame->scene->session == f->movie.session);
    CHECK(position->phase == MM_MOVIE_FRAME_COMMITTED && position->frame == active->data.currentFrame);
    output_record(&f->output, 'W');
}

static void render_view_mark(void *context, void *view, const MMRegion *r)
{
    CHECK(context == view && mm_region_empty(r));
}

static int render_world_scope(void *context, MMWorldAccess access, MMWorldApply apply, const void *request)
{
    RenderRuntimeFixture *f = context;
    MMWorldRender render = {1};
    MMWorldBuffers buffers = {0};
    MMWorldRenderServices services = {0};
    MMWorldPresentationServices presentation = {NULL, render_view_mark, NULL};
    MMWorldBinding world = {0};
    world.buffers = &buffers;
    if (access == MM_WORLD_BIND_PRESENTATION)
    {
        presentation.context = f;
        world.presentation = &presentation;
        return apply(request, &world);
    }
    CHECK(access == MM_WORLD_BIND_RENDER);
    if (f->scenario == R_DISPLAY_SCOPE_FAIL)
    {
        output_record(&f->output, 'w');
        return -23;
    }
    if (f->scenario == R_WORLD_SCOPE_FAIL && f->outgoing.data.currentFrame == -2)
    {
        output_record(&f->output, 'W');
        return -19;
    }
    services.context = f;
    services.child = render_world_child;
    services.has = render_world_has;
    services.options = render_world_options;
    services.render = render_world_frame;
    world.render = &render;
    world.render_services = &services;
    return apply(request, &world);
}

static void check_render_runtime(void)
{
    static const char *const expected[] = {"TvFPwdDQTfAW", "TvFPwdDQTsSICKRW", "TvFPwdDQT", "TvFPwdDQTfA!",
                                           "TvFPwdDQTsSIOCK!", "TvFPwdDQTsSICKR!", "TvFPwdDQTf", "TvFqBTfAW",
                                           "TvFPwdDQTfA", "TvFPwdDQTsS", "TvFPwdDQTfAW", "TvFPw", "", "Tv"};
    enum RenderScenario i;
    for (i = R_ADVANCE; i <= R_BIND_VIEW_FAIL; ++i)
    {
        RenderRuntimeFixture f = {0};
        MMAlarmPlaybackServices alarm = {0};
        MMDocumentViews views = {0};
        MMMovieWorldServices world = {NULL, NULL, NULL, render_scene_owner, render_world_scope};
        MMMovieViewRefreshServices refresh = {NULL, render_display_refresh, NULL, NULL};
        MMMovieFrameDisplayServices display = {NULL, render_display_effect, NULL, NULL};
        MMMovieRenderServices services = {NULL, NULL, NULL, NULL,
                                          render_movie_scene_scope, render_scene_scope, render_effect, NULL, NULL,
                                          render_bind_view};
        MMSceneCaptionScrollServices captions = {NULL, render_caption};
        void *member = &f;
        void *actor_members[3];
        MMSceneMemberList *actors = &f.outgoing.members[MM_SCENE_ACTORS];
        MMSceneMemberList *roster = &f.outgoing.members[MM_SCENE_TEXTS];
        int switches = i == R_SWITCH || i == R_SWITCH_FAIL || i == R_REPLAY_FAIL || i == R_SWITCH_SCOPE_FAIL;
        int result = i == R_ABORT ? -11 : i == R_SCOPE_FAIL ? -13 : i == R_SWITCH_SCOPE_FAIL ? -17 :
                     i == R_WORLD_SCOPE_FAIL ? -19 : i == R_DISPLAY_SCOPE_FAIL ? -23 : i == R_BIND_VIEW_FAIL ? -27 : 1;
        actor_members[0] = &f.actors[0];
        actor_members[1] = &f.actors[1];
        actor_members[2] = &f.actors[2];
        actors->count = 1;
        actors->storage.buffers[0].data = (unsigned char *)&actor_members[0];
        f.incoming.members[MM_SCENE_ACTORS] = *actors;
        f.incoming.members[MM_SCENE_ACTORS].storage.buffers[0].data = (unsigned char *)&actor_members[1];
        f.restored.members[MM_SCENE_ACTORS] = *actors;
        f.restored.members[MM_SCENE_ACTORS].storage.buffers[0].data = (unsigned char *)&actor_members[2];
        roster->count = 1;
        roster->storage.buffers[0].data = (unsigned char *)&member;
        f.outgoing.movie = f.incoming.movie = f.restored.movie = &f;
        f.scenario = i;
        services.context = alarm.context = captions.context = &f;
        services.alarm = &alarm;
        services.world = &world;
        services.caption_scroll = &captions;
        services.display = &display;
        world.context = refresh.context = display.context = &f;
        world.movie = &f.movie;
        world.scenes = &f.scenes;
        refresh.world = &world;
        display.views = &views;
        display.refresh = &refresh;
        alarm.audio_fades_disabled = render_fades;
        alarm.wall_time = render_time;
        alarm.views = &views;
        views.ready = views.count = 1;
        views.storage.buffers[0].data = (unsigned char *)&member;
        refresh.screen_view = display_target;
        f.movie.sceneCount = i == R_LAST ? 1 : 2;
        f.movie.movieNumber = FIXTURE_MOVIE_ROOT;
        f.movie.resources = &f.archive;
        fixture_scene_archive_init(&f.archive, f.movie.sceneCount);
        f.scenes.open = &f.outgoing;
        f.outgoing.data.currentFrame = -3;
        f.outgoing.data.lastFrame = switches || i == R_LAST ? -3 : 10;
        f.outgoing.data.transition = 9;
        f.incoming.data.firstFrame = 1;
        f.restored.data.firstFrame = -3;
        f.incoming.data.lastFrame = f.restored.data.lastFrame = 5;
        f.incoming.data.currentFrame = f.restored.data.currentFrame = 2;
        f.actors[0].runtime.scene = f.actors[1].runtime.scene = f.actors[2].runtime.scene = &f;
        f.actors[0].runtime.state.frame = -2;
        f.actors[1].runtime.state.frame = f.incoming.data.firstFrame;
        f.actors[2].runtime.state.frame = f.restored.data.firstFrame;
        f.actors[1].runtime.state.onStage = 1;
        f.actors[1].sounds.count = 1;
        f.actors[1].sounds.storage.buffers[0].data = (unsigned char *)&f.replay_cue;
        mm_playback_state_init(&f.playback);
        f.playback.playing = f.playback.unpaced = 1;
        f.playback.scrolling = i == R_SCROLL;
        f.runtime.transport.paused = i == R_DEFERRED;
        CHECK(mm_movie_runtime_render(&f.runtime, &f.playback, &services) == result);
        output_expect(&f.output, expected[i]);
        if (i == R_ADVANCE || i == R_SCROLL || i == R_ADVANCE_FAIL)
        {
            CHECK(f.outgoing.data.currentFrame == -2 && f.outgoing.runtime.publication.frame == -2);
            CHECK(f.outgoing.runtime.publication.phase ==
                  (i == R_ADVANCE_FAIL ? MM_MOVIE_FRAME_PARTIAL : MM_MOVIE_FRAME_COMMITTED));
        }
        if (i == R_SWITCH || i == R_REPLAY_FAIL)
            CHECK(f.scenes.index == 1 && f.scenes.open == &f.incoming && f.incoming.data.currentFrame == 1);
        if (i == R_SWITCH_FAIL)
            CHECK(f.scenes.index == 0 && f.scenes.open == &f.restored && f.restored.data.currentFrame == -3);
        if (i == R_SWITCH_SCOPE_FAIL)
            CHECK(f.scenes.index == 0 && f.scenes.open == &f.outgoing && !f.movie.session);
        CHECK(f.stopped_loops == (switches && i != R_SWITCH_SCOPE_FAIL));
        CHECK(f.outgoing.runtime.disabled ==
              (i == R_DISPLAY_SCOPE_FAIL || i == R_DEFERRED || i == R_BIND_VIEW_FAIL ? 0U : MM_SCENE_EFFECT_TEXTS));
        CHECK(f.runtime.transport.resume_render == (i == R_DEFERRED));
        CHECK(!f.playback.scrolling);
        CHECK(f.playback.transition == (switches ? 9 : -1));
        CHECK(f.playback.stopRequested ==
              (i == R_LAST || i == R_ADVANCE_FAIL || i == R_SWITCH_FAIL || i == R_REPLAY_FAIL));
        CHECK(f.playback.renderedFrames == (i == R_ADVANCE || i == R_SWITCH || i == R_SCROLL));
        mm_movie_session_close(f.movie.session);
    }
}

/* This executable links with the C linker and only the C89 backend. Existing
 * engine-core-link and Marcus regressions cover the host adapters and policy
 * branches. These checks exercise the public C contract independently. */
int main(void)
{
    MMPlaybackState state;
    MMPlaybackEvaluator evaluator;
    MMPlaybackCommand command;
    MMPlaybackReply reply;
    MMPlayEvaluator play;
    MMPlayCommand playCommand;
    MMFramePacer pacer;
    MMScrollPlayback scroll;
    MMScrollUpdate update;
    mm_playback_state_init(&state);
    mm_playback_reply_init(&reply);
    CHECK(state.transition == -1 && state.fadeVolume == -1 && !state.playing);
    CHECK(reply.success && reply.position.transition == -1);
    mm_playback_init(&evaluator, &state, 1000);
    CHECK(!mm_playback_complete(&evaluator, &reply));
    CHECK(mm_playback_next(&evaluator, &command));
    CHECK(command.kind == MM_PLAYBACK_PRESENT_FRAME);
    CHECK(!mm_playback_next(&evaluator, &command));
    CHECK(command.kind == MM_PLAYBACK_PRESENT_FRAME);
    /* A host effect changes borrowed state while its command is outstanding. */
    state.wait = MM_PLAYBACK_WAIT_CLICK;
    CHECK(mm_playback_complete(&evaluator, &reply));
    CHECK(!mm_playback_complete(&evaluator, &reply));
    CHECK(mm_playback_next(&evaluator, &command));
    CHECK(command.kind == MM_PLAYBACK_DISPLAY_FRAME);
    CHECK(mm_playback_complete(&evaluator, &reply));
    CHECK(mm_playback_next(&evaluator, &command));
    CHECK(command.kind == MM_PLAYBACK_QUERY_SCROLLING);
    CHECK(mm_playback_complete(&evaluator, &reply));
    CHECK(mm_playback_next(&evaluator, &command));
    CHECK(command.kind == MM_PLAYBACK_SET_CLICK_PAUSE && command.flag);
    CHECK(state.pausing && state.wait == MM_PLAYBACK_WAIT_NONE);
    CHECK(mm_playback_complete(&evaluator, &reply));
    CHECK(mm_playback_next(&evaluator, &command));
    CHECK(command.kind == MM_PLAYBACK_FINISHED);

    mm_playback_state_init(&state);
    mm_play_init(&play, &state);
    CHECK(!mm_play_complete(&play, &reply));
    CHECK(mm_play_next(&play, &playCommand));
    CHECK(playCommand.kind == MM_PLAY_CHECK_SCENE);
    CHECK(!mm_play_next(&play, &playCommand));
    CHECK(mm_play_complete(&play, &reply));
    CHECK(mm_play_next(&play, &playCommand));
    CHECK(playCommand.kind == MM_PLAY_NOTIFY_STOPPED);
    CHECK(mm_play_complete(&play, &reply));
    CHECK(mm_play_next(&play, &playCommand));
    CHECK(playCommand.kind == MM_PLAY_FINISHED);

    CHECK(mm_playback_frame_delay(1000, 1000) == 10);
    CHECK(mm_playback_frame_delay(1000, 1001) == 9);
    CHECK(mm_playback_frame_delay(1000, 1017) == 8);
    CHECK(mm_playback_frame_delay(0xfffffff0UL, 4) == 8);
    CHECK(mm_playback_frame_delay(1, 0) == 9);
    CHECK(mm_playback_frame_delay(50, 0) == 13);
    CHECK(mm_playback_frame_delay(0, 0x80000000UL) == 128849029);
    mm_frame_pacer_init(&pacer);
    CHECK(pacer.fps == -1 && !pacer.pending);
    mm_frame_pacer_reset(&pacer, 24);
    mm_frame_pacer_schedule(&pacer, 0xfffffff0UL);
    CHECK(!mm_frame_pacer_take_due(&pacer, 0xfffffff1UL));
    CHECK(mm_frame_pacer_take_due(&pacer, 25));
    CHECK(!mm_frame_pacer_take_due(&pacer, 25));

    mm_scroll_reset(&scroll);
    update = mm_scroll_update(&scroll, 10000, 1);
    CHECK(!update.step && update.holding);
    update = mm_scroll_update(&scroll, 83, 1);
    CHECK(!update.step && update.holding);
    update = mm_scroll_update(&scroll, 1, 1);
    CHECK(update.step && update.holding);
    update = mm_scroll_update(&scroll, 10000, 0);
    CHECK(!update.step && !update.holding);
    CHECK(mm_scroll_nominal_seconds(0) == 0);
    CHECK(mm_scroll_nominal_seconds(3) == 4.0 / 12);
    check_polled_playback();
    check_polled_movie();
    check_preview_movie();
    check_alarm_playback();
    check_click_resume();
    check_frame_sound();
    check_sound_output();
    check_startup_failure();
    check_play_runtime();
    check_display_frame();
    check_render_runtime();
    check_caption_render();
    check_caption_owner();
    check_timing_input();
    check_preview_timing_input();
    check_timing_snapshot();
    check_sound_schedule_sources();
    check_sound_sheet_order();
    return 0;
}
