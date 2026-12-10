/* Movie editing and common undo control converted from engine/movie.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/movie_edit.h"
#include "mm/actor_clipboard.h"
#include "mm/actor_motion.h"
#include "mm/actor_transform_edit.h"
#include "mm/actor_undo.h"
#include "mm/background_camera.h"
#include "mm/background_resource.h"
#include "mm/clock.h"
#include "mm/document_views.h"
#include "mm/graphics_damage.h"
#include "mm/graphics_transition.h"
#include "mm/movie_runtime.h"
#include "mm/movie_save.h"
#include "mm/pixel_raster.h"
#include "mm/playback.h"
#include "mm/random.h"
#include "mm/runtime_math.h"
#include "mm/scene_content.h"
#include "mm/scene_selection.h"
#include "mm/sound_resource.h"
#include "mm/template_create.h"
#include "mm/text_resource.h"
#include "mm/wide.h"
#include "mm/world_render.h"
#include <string.h>

void mm_movie_edit_publish_authoring(MMMovieSaveState *save, MMWorldRender *world, int defer_present,
                                     const MMMovieAuthoringRefreshServices *s)
{
    mm_movie_save_mark_edit(save, 1);
    mm_world_render_dirty(world);
    s->invalidate_views(s->context);
    s->update_scrollbars(s->context);
    if (!defer_present)
        s->present(s->context);
}

void mm_movie_view_init(MMMovieViewState *view, long width, long height)
{
    view->recording.replace = 1;
    view->respect_ground = 0;
    view->width = width;
    view->height = height;
    view->tool = MM_MOVIE_TOOL_COMPOSE;
    view->tool_tag.sid = MM_MOVIE_VIEW_NO_TOOL_TAG;
    memset(&view->pointer.axes, 0, sizeof(view->pointer.axes));
    mm_movie_view_set_movement_plane(view, MM_MOVIE_MOVEMENT_XZ);
}

void mm_movie_view_set_movement_plane(MMMovieViewState *view, MMMovieMovementPlane plane)
{
    static const MMI32 xy[3][3] = {{65536L, 0, 0}, {0, 65536L, 0}, {0, 0, -65536L}};
    static const MMI32 xz[3][3] = {{65536L, 0, 0}, {0, 0, 65536L}, {0, -65536L, 0}};
    memcpy(view->pointer.axes.m, plane == MM_MOVIE_MOVEMENT_XY ? xy : xz, sizeof(xy));
}

void mm_movie_view_set_tool_tag(MMMovieViewState *view, const MMTag *tag, const MMTagServices *tags)
{
    MMTag next = {MM_MOVIE_VIEW_NO_TOOL_TAG, NULL, 0, 0};
    if (tag && tag->sid >= 0)
    {
        next = *tag;
        mm_tag_dup(&next, tags);
    }
    mm_tag_close(&view->tool_tag, tags);
    view->tool_tag = next;
}

static void release_cached_frames(MMMovieViewFrameCache *cache, void (*release)(void *))
{
    if (cache->rgb)
        release(cache->rgb);
    if (cache->indexed)
        release(cache->indexed);
    cache->rgb = cache->indexed = NULL;
    cache->rgb_current = cache->indexed_valid = 0;
}

void mm_movie_view_dispose(MMMovieViewState *view, const MMMovieViewReleaseServices *s)
{
    release_cached_frames(&view->frame_cache, s->release_port);
    mm_movie_view_set_tool_tag(view, NULL, s->tags);
    mm_actor_drag_undo_discard(&view->drag.undo, s->undo);
    mm_scene_actor_pointer_reset(&view->selection, s->actors);
    mm_actor_placement_discard(&view->placement, s->actors);
    mm_actor_record_gesture_discard(&view->recording);
}

static int scaled_movie_bounds(const MMPixelRect *native, MMI32 scale, MMPixelRect *bounds)
{
    MMI32 width, height;
    if (scale < 1 || !mm_pixel_rect_extent(native, &width, &height) || !width || !height ||
        width > 2147483647L / scale || height > 2147483647L / scale)
        return 0;
    bounds->left = bounds->top = 0;
    bounds->right = width * scale;
    bounds->bottom = height * scale;
    return 1;
}

int mm_movie_view_cached_frame(MMMovieViewFrameCache *cache, MMI32 scale, int redraw, int indexed,
                               const MMMovieViewFrameServices *s, void **port)
{
    MMPixelRect native, bounds;
    void *replacement;
    int status;
    *port = NULL;
    if (cache->drawing)
        return 0;
    if (scale <= 1)
    {
        if (scale == 1 && redraw)
            release_cached_frames(cache, s->release);
        return 0;
    }
    status = s->native_bounds(s->context, &native);
    if (status <= 0)
        return status;
    if (!scaled_movie_bounds(&native, scale, &bounds))
        return 0;
    if (!cache->indexed || cache->bounds.right != bounds.right || cache->bounds.bottom != bounds.bottom)
    {
        if (!redraw)
            return 0;
        status = s->allocate(s->context, &bounds, 8, &replacement);
        if (status <= 0)
            return status;
        release_cached_frames(cache, s->release);
        cache->indexed = replacement;
        cache->bounds = bounds;
    }
    if (redraw)
    {
        cache->drawing = 1;
        cache->indexed_valid = cache->rgb_current = 0;
        status = s->draw(s->context, cache->indexed, &bounds);
        cache->drawing = 0;
        if (status <= 0)
            return status;
        cache->indexed_valid = 1;
        ++cache->serial;
    }
    if (!cache->indexed_valid)
        return 0;
    if (indexed)
        *port = cache->indexed;
    else
    {
        if (!cache->rgb)
        {
            status = s->allocate(s->context, &bounds, 32, &replacement);
            if (status <= 0)
                return status;
            cache->rgb = replacement;
        }
        if (!cache->rgb_current)
        {
            status = s->convert(s->context, cache->indexed, cache->rgb, &bounds);
            if (status <= 0)
                return status;
            cache->rgb_current = 1;
        }
        *port = cache->rgb;
    }
    return 1;
}

#define ONLY_CALL(effect) s->call(s->context, MM_MOVIE_ONLY_##effect, &request)
#define ONLY_TRY(effect) do { status = ONLY_CALL(effect); if (status < 0) return status; } while (0)

int mm_movie_only_begin(MMMovieOnlyPresentation *state, const MMMovieOnlyServices *s)
{
    MMMovieOnlyRequest request = {0};
    int status;
    if (state->active)
        return 0;
    ONLY_TRY(READ_VIEW);
    if (!status || !scaled_movie_bounds(&request.viewport, request.scale, &request.target))
        return 0;
    if (request.scale > 1)
    {
        request.redraw = request.indexed = 1;
        ONLY_TRY(FRAME);
        if (!status)
            return 0;
    }
    ONLY_TRY(CLEAR_PIXELS);
    ONLY_TRY(SET_SOURCE);
    if (!status)
        return 0;
    state->viewport = request.viewport;
    state->active = 1;
    ONLY_TRY(HIDE_CURSOR);
    return 1;
}

int mm_movie_only_end(MMMovieOnlyPresentation *state, const MMMovieOnlyServices *s)
{
    MMMovieOnlyRequest request = {0};
    int status;
    if (!state->active)
        return 0;
    state->active = 0;
    ONLY_TRY(RESTORE_SOURCE);
    ONLY_TRY(SHOW_CURSOR);
    return ONLY_CALL(INVALIDATE);
}

static void movie_pause_layout(MMMovieOnlyRequest *request)
{
    const MMPixelRect *view = &request->viewport;
    const MMI32 center_y = view->top + (view->bottom - view->top) / 2;
    request->center_x = view->left + (view->right - view->left) / 2;
    request->pause_box.left = view->left + 24;
    request->pause_box.top = center_y - 55;
    request->pause_box.right = view->right - 24;
    request->pause_box.bottom = center_y + 55;
    request->title_y = center_y - 20;
    request->prompt_y = center_y + 23;
}

int mm_movie_only_present(const MMMovieOnlyPresentation *state, int studio_drawing, int transitioning,
                          const MMMovieOnlyServices *s)
{
    MMMovieOnlyRequest request = {0};
    int status;
    if (studio_drawing)
        return 0;
    if (!state->active)
        return ONLY_CALL(DRAW_STUDIO);
    ONLY_TRY(READ_PLAYBACK);
    if (!status)
        return 0;
    request.viewport = state->viewport;
    if (request.paused)
    {
        movie_pause_layout(&request);
        ONLY_TRY(DRAW_PAUSE);
    }
    request.indexed = !request.paused;
    ONLY_TRY(FRAME);
    if (!status || transitioning || !scaled_movie_bounds(&request.viewport, request.scale, &request.target))
        return ONLY_CALL(CLEAR_PIXELS);
    if (request.paused)
        ONLY_TRY(DRAW_SCALED_PAUSE);
    ONLY_TRY(PUBLISH);
    return status ? status : ONLY_CALL(CLEAR_PIXELS);
}

int mm_movie_only_accepts_pointer(const MMMovieOnlyPresentation *state, int has_movie, int paused, MMI32 x, MMI32 y)
{
    const MMPixelRect *view = &state->viewport;
    return !state->active || (has_movie && !paused && x >= view->left && x < view->right &&
                             y >= view->top && y < view->bottom);
}

MMStudioWindowAction mm_studio_window_shortcut(const MMMovieOnlyPresentation *state, const MMStudioWindowInput *input,
                                               int has_movie, int playing)
{
    if (input->kind == MM_STUDIO_WINDOW_KEY_DOWN && input->key == 13 && input->modifiers == MM_STUDIO_WINDOW_ALT)
        return input->repeat ? MM_STUDIO_WINDOW_CONSUME : MM_STUDIO_WINDOW_TOGGLE_FULLSCREEN;
    if (!state->active)
        return MM_STUDIO_WINDOW_UNHANDLED;
    if (input->kind == MM_STUDIO_WINDOW_CHARACTER)
        return MM_STUDIO_WINDOW_CONSUME;
    if (input->kind != MM_STUDIO_WINDOW_KEY_DOWN)
        return MM_STUDIO_WINDOW_UNHANDLED;
    if (!input->repeat && has_movie && !input->modifiers)
    {
        if (input->key == 32)
            return MM_STUDIO_WINDOW_TOGGLE_PAUSE;
        if (input->key == MM_MOVIE_KEY_ESCAPE)
            return playing ? MM_STUDIO_WINDOW_STOP_PLAYBACK : MM_STUDIO_WINDOW_END_MOVIE_ONLY;
    }
    return MM_STUDIO_WINDOW_CONSUME;
}

#define STUDIO_PLAY_CALL(operation) s->effect(s->context, MM_STUDIO_PLAY_##operation, &request)
#define STUDIO_PLAY_TRY(operation) do { status = STUDIO_PLAY_CALL(operation); if (status < 0) return status; } while (0)

int mm_studio_play_command(long *saved_tooltip_delay, const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {MM_STUDIO_CONTROL_ACTION_BROWSER, NULL, 0, NULL, NULL, 0};
    int status = STUDIO_PLAY_CALL(HAS_MOVIE);
    if (status <= 0)
        return status;
    STUDIO_PLAY_TRY(FIND_CONTROL);
    STUDIO_PLAY_TRY(IS_PLAYING);
    if (status)
    {
        request.value = *saved_tooltip_delay;
        STUDIO_PLAY_TRY(SET_TOOLTIP);
        request.value = MM_STUDIO_CONTROL_DEFAULT;
        STUDIO_PLAY_TRY(SET_CONTROL_STATE);
        request.role = MM_STUDIO_CONTROL_WORKSPACE;
        STUDIO_PLAY_TRY(FIND_CONTROL);
        STUDIO_PLAY_TRY(SET_WORKSPACE_FRONT);
    }
    else
    {
        STUDIO_PLAY_TRY(READ_TOOLTIP);
        *saved_tooltip_delay = status ? request.value : 3 * MM_PLAYBACK_TICKS_PER_SECOND;
        request.value = 0x0FFFFFFFL;
        STUDIO_PLAY_TRY(SET_TOOLTIP);
        request.value = MM_STUDIO_CONTROL_FROZEN;
        STUDIO_PLAY_TRY(SET_CONTROL_STATE);
    }
    STUDIO_PLAY_TRY(HAS_SCENE);
    if (!status)
        return 1;
    if (s->supports_movie_only)
    {
        STUDIO_PLAY_TRY(IS_PLAYING);
        if (!status)
        {
            STUDIO_PLAY_TRY(SHIFT_HELD);
            if (status)
                STUDIO_PLAY_TRY(BEGIN_MOVIE_ONLY);
        }
    }
    STUDIO_PLAY_TRY(TOGGLE);
    return 1;
}

int mm_studio_play_stopped(long saved_tooltip_delay, const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {MM_STUDIO_CONTROL_PLAY, NULL, MM_STUDIO_CONTROL_DEFAULT, NULL, NULL, 0};
    int status;
    if (s->supports_movie_only)
        STUDIO_PLAY_TRY(END_MOVIE_ONLY);
    STUDIO_PLAY_TRY(FIND_CONTROL);
    if (request.control)
    {
        STUDIO_PLAY_TRY(HAS_CONTROL_STATE);
        if (!status)
            STUDIO_PLAY_TRY(SET_CONTROL_STATE);
    }
    request.role = MM_STUDIO_CONTROL_ACTION_BROWSER;
    STUDIO_PLAY_TRY(FIND_CONTROL);
    STUDIO_PLAY_TRY(SET_CONTROL_STATE);
    request.value = saved_tooltip_delay;
    STUDIO_PLAY_TRY(SET_TOOLTIP);
    return 1;
}

int mm_studio_pause_command(long command, const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {0};
    int status = STUDIO_PLAY_CALL(HAS_SCENE);
    if (status <= 0)
        return status;
    switch (command)
    {
    case MM_STUDIO_PAUSE_CLICK: request.value = MM_PLAYBACK_WAIT_CLICK; break;
    case MM_STUDIO_PAUSE_SOUND: request.value = MM_PLAYBACK_WAIT_SOUND; break;
    case MM_STUDIO_PAUSE_CLEAR: request.value = MM_PLAYBACK_WAIT_NONE; break;
    default:
        STUDIO_PLAY_TRY(UNKNOWN_PAUSE);
        return 1;
    }
    STUDIO_PLAY_TRY(EDIT_PAUSE);
    return 1;
}

int mm_studio_pause_indicator(int reason, const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {MM_STUDIO_CONTROL_SOUND_PAUSE, NULL, 0, NULL, NULL, 0};
    int status, sound = reason == MM_PLAYBACK_WAIT_SOUND;
    STUDIO_PLAY_TRY(FIND_CONTROL);
    request.value = sound ? MM_STUDIO_CONTROL_OPEN : MM_STUDIO_CONTROL_CLOSED;
    STUDIO_PLAY_TRY(SET_CONTROL_STATE);
    if (!status)
    {
        request.role = MM_STUDIO_CONTROL_BACKGROUND;
        STUDIO_PLAY_TRY(FIND_CONTROL);
        if (request.control)
        {
            request.value = sound;
            STUDIO_PLAY_TRY(RUN_PAUSE_SCRIPT);
        }
    }
    return 1;
}

int mm_studio_recording_indicator(int recording, const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {MM_STUDIO_CONTROL_PLAY, NULL, MM_STUDIO_CONTROL_DEFAULT, NULL, NULL, 0};
    int status;
    STUDIO_PLAY_TRY(FIND_CONTROL);
    if (!request.control)
        return 0;
    if (recording)
        request.value = MM_STUDIO_CONTROL_RECORDING;
    STUDIO_PLAY_TRY(HAS_CONTROL_STATE);
    if (!status)
        STUDIO_PLAY_TRY(SET_CONTROL_STATE);
    return 1;
}

int mm_studio_actor_timing_begin(int *active, const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {MM_STUDIO_CONTROL_SOONER, NULL, MM_STUDIO_CONTROL_OPEN, NULL, NULL, 0};
    int status;
    STUDIO_PLAY_TRY(FIND_CONTROL);
    if (!request.control)
        return 0;
    STUDIO_PLAY_TRY(SET_CONTROL_STATE);
    request.role = MM_STUDIO_CONTROL_LATER;
    STUDIO_PLAY_TRY(FIND_CONTROL);
    if (!request.control)
    {
        request.role = MM_STUDIO_CONTROL_SOONER;
        STUDIO_PLAY_TRY(FIND_CONTROL);
        request.value = MM_STUDIO_CONTROL_CLOSED;
        STUDIO_PLAY_TRY(SET_CONTROL_STATE);
        return 0;
    }
    STUDIO_PLAY_TRY(SET_CONTROL_STATE);
    request.value = 0;
    STUDIO_PLAY_TRY(ACCELERATORS);
    STUDIO_PLAY_TRY(SCROLL_AUTOADJUST);
    *active = 1;
    return 1;
}

int mm_studio_actor_timing_end(int *active, const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {MM_STUDIO_CONTROL_SOONER, NULL, 1, NULL, NULL, 0};
    int status;
    if (!*active)
        return 0;
    STUDIO_PLAY_TRY(SCROLL_AUTOADJUST);
    request.value = MM_STUDIO_CONTROL_CLOSED;
    STUDIO_PLAY_TRY(FIND_CONTROL);
    if (request.control)
        STUDIO_PLAY_TRY(SET_CONTROL_STATE);
    request.role = MM_STUDIO_CONTROL_LATER;
    STUDIO_PLAY_TRY(FIND_CONTROL);
    if (request.control)
        STUDIO_PLAY_TRY(SET_CONTROL_STATE);
    request.value = 1;
    STUDIO_PLAY_TRY(ACCELERATORS);
    *active = 0;
    return 1;
}

int mm_studio_actor_timing_step(MMI32 frames, const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {MM_STUDIO_CONTROL_SOONER, NULL, 0, NULL, NULL, 0};
    int status;
    request.value = frames;
    STUDIO_PLAY_TRY(STEP_ACTOR_TIME);
    if (!status)
    {
        /* Restoring Compose can exit timing mode before this button is resolved. */
        STUDIO_PLAY_TRY(SELECT_COMPOSE);
        STUDIO_PLAY_TRY(FIND_CONTROL);
        request.value = MM_STUDIO_CONTROL_CLOSED;
        STUDIO_PLAY_TRY(SET_CONTROL_STATE);
    }
    return 1;
}

static int studio_movie_tool(long command)
{
    switch (command)
    {
    case MM_STUDIO_TOOL_NONE: return MM_MOVIE_TOOL_DEFAULT;
    case MM_STUDIO_TOOL_COMPOSE: return MM_MOVIE_TOOL_COMPOSE;
    case MM_STUDIO_TOOL_TEXT_SELECT: return MM_MOVIE_TOOL_TEXT_MOVE;
    case MM_STUDIO_TOOL_TEXT_STORY: return MM_MOVIE_TOOL_TEXT_STORY;
    case MM_STUDIO_TOOL_TEXT_SCROLL: return MM_MOVIE_TOOL_TEXT_CREDIT;
    case MM_STUDIO_TOOL_NORMALIZE_ROTATION:
    case MM_STUDIO_TOOL_ROTATE_NORM: return MM_MOVIE_TOOL_NORMALIZE_ROTATION;
    case MM_STUDIO_TOOL_SOONER: return MM_MOVIE_TOOL_SOONER_LATER;
    case MM_STUDIO_TOOL_ROTATE_X: return MM_MOVIE_TOOL_ROTATE_X;
    case MM_STUDIO_TOOL_ROTATE_Y: return MM_MOVIE_TOOL_ROTATE_Y;
    case MM_STUDIO_TOOL_ROTATE_Z: return MM_MOVIE_TOOL_ROTATE_Z;
    case MM_STUDIO_TOOL_SQUASH: return MM_MOVIE_TOOL_SQUASH_STRETCH;
    case MM_STUDIO_TOOL_SHRINK: return MM_MOVIE_TOOL_RESIZE;
    case MM_STUDIO_TOOL_CHOP_FORWARD: return MM_MOVIE_TOOL_CHOP_SCENE;
    case MM_STUDIO_TOOL_DELETE_SCENE: return MM_MOVIE_TOOL_DELETE_SCENE;
    case MM_STUDIO_TOOL_DELETE_ACTOR: return MM_MOVIE_TOOL_DELETE_ACTOR;
    case MM_STUDIO_TOOL_CHOP_BACK: return MM_MOVIE_TOOL_CHOP_SCENE_BACK;
    case MM_STUDIO_TOOL_NORMALIZE_SIZE:
    case MM_STUDIO_TOOL_TRANSFORM_NORM: return MM_MOVIE_TOOL_NORMALIZE_SIZE;
    case MM_STUDIO_TOOL_RECORD_ACTION: return MM_MOVIE_TOOL_RECORD_SAME_ACTION;
    case MM_STUDIO_TOOL_ACTOR_EASEL: return MM_MOVIE_TOOL_ACTOR_EASEL;
    case MM_STUDIO_TOOL_ACTION: return MM_MOVIE_TOOL_ACTION;
    case MM_STUDIO_TOOL_LOOPER: return MM_MOVIE_TOOL_LOOPER;
    case MM_STUDIO_TOOL_MATCHER: return MM_MOVIE_TOOL_MATCHER;
    case MM_STUDIO_TOOL_SOUNDER: return MM_MOVIE_TOOL_SOUNDER;
    case MM_STUDIO_TOOL_LISTENER: return MM_MOVIE_TOOL_LISTENER;
    default: return -1;
    }
}

int mm_studio_tool_command(long command, const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {0};
    int status = STUDIO_PLAY_CALL(FIND_TOOL_VIEW), tool;
    if (status <= 0)
        return status;
    tool = studio_movie_tool(command);
    if (tool < 0)
        return STUDIO_PLAY_CALL(UNKNOWN_TOOL);
    if (tool == MM_MOVIE_TOOL_COMPOSE)
    {
        STUDIO_PLAY_TRY(READ_TOOL);
        if (request.value == MM_MOVIE_TOOL_PLACE)
            return 1;
    }
    if (tool == MM_MOVIE_TOOL_ACTION)
        STUDIO_PLAY_TRY(COPY_ACTION_COMMAND);
    request.value = tool;
    return STUDIO_PLAY_CALL(SET_TOOL);
}

static int studio_tool_button(MMStudioPlaybackControl role, long value, int only_if_changed,
                              const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {0};
    int status;
    request.role = role;
    request.value = value;
    STUDIO_PLAY_TRY(FIND_CONTROL);
    if (only_if_changed)
    {
        STUDIO_PLAY_TRY(HAS_CONTROL_STATE);
        if (status)
            return 1;
    }
    STUDIO_PLAY_TRY(SET_CONTROL_STATE);
    return 1;
}

int mm_studio_tool_changed(long tool, const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackControl cover;
    MMStudioPlaybackRequest request = {MM_STUDIO_CONTROL_SETTINGS_BACKGROUND, NULL, MM_STUDIO_TOOL_SCRIPT_RESET,
                                       NULL, NULL, 0};
    int status;
    cover = tool == MM_MOVIE_TOOL_TEXT_MOVE ? MM_STUDIO_CONTROL_TEXTS_COVER :
            tool == MM_MOVIE_TOOL_DEFAULT ? MM_STUDIO_CONTROL_SETTINGS_COVER : MM_STUDIO_CONTROL_ACTORS_COVER;
    status = studio_tool_button(cover, MM_STUDIO_CONTROL_OPEN, 1, s);
    if (status < 0)
        return status;
    switch (tool)
    {
    case MM_MOVIE_TOOL_DEFAULT:
        STUDIO_PLAY_TRY(FIND_CONTROL);
        return STUDIO_PLAY_CALL(RUN_TOOL_SCRIPT);
    case MM_MOVIE_TOOL_COMPOSE:
        return studio_tool_button(MM_STUDIO_CONTROL_COMPOSE, MM_STUDIO_CONTROL_SELECTED, 1, s);
    case MM_MOVIE_TOOL_RECORD_SAME_ACTION:
        return studio_tool_button(MM_STUDIO_CONTROL_CONTINUE, MM_STUDIO_CONTROL_SELECTED, 1, s);
    case MM_MOVIE_TOOL_TEXT_MOVE:
        return studio_tool_button(MM_STUDIO_CONTROL_TEXT_SELECT, MM_STUDIO_CONTROL_SELECTED, 1, s);
    default:
        return 1;
    }
}

int mm_studio_undo_indicator(long undo_mode, const MMStudioPlaybackServices *s)
{
    long state = undo_mode == MM_MOVIE_UNDO_READY ? MM_STUDIO_CONTROL_OPEN :
                 undo_mode == MM_MOVIE_REDO_READY ? MM_STUDIO_CONTROL_CLOSED : MM_STUDIO_CONTROL_DISABLED;
    return studio_tool_button(MM_STUDIO_CONTROL_UNDO, state, 0, s);
}

int mm_studio_refresh_tool_states(const MMStudioPlaybackServices *s)
{
    static const struct { MMStudioPlaybackControl role; long state; } covers[] = {
        {MM_STUDIO_CONTROL_ACTORS_COVER, MM_STUDIO_CONTROL_CLOSED},
        {MM_STUDIO_CONTROL_SOUNDS_COVER, MM_STUDIO_CONTROL_CLOSED},
        {MM_STUDIO_CONTROL_TEXTS_COVER, MM_STUDIO_CONTROL_CLOSED},
        {MM_STUDIO_CONTROL_SCROLLBARS_COVER, MM_STUDIO_CONTROL_OPEN},
        {MM_STUDIO_CONTROL_UNDOS_COVER, MM_STUDIO_CONTROL_OPEN}
    };
    MMStudioPlaybackRequest request = {MM_STUDIO_CONTROL_BACKGROUND, NULL, 0, NULL, NULL, 0};
    size_t i;
    int status;
    STUDIO_PLAY_TRY(FIND_CONTROL);
    STUDIO_PLAY_TRY(CONTROL_AVAILABLE);
    if (status)
    {
        STUDIO_PLAY_TRY(HAS_SCENE);
        request.value = status ? MM_STUDIO_TOOL_SCRIPT_ENABLE_SCENE : MM_STUDIO_TOOL_SCRIPT_RESET;
        if (!status)
            return STUDIO_PLAY_CALL(RUN_TOOL_SCRIPT);
        STUDIO_PLAY_TRY(RUN_TOOL_SCRIPT);
    }
    for (i = 0; i < sizeof(covers) / sizeof(covers[0]); ++i)
    {
        status = studio_tool_button(covers[i].role, covers[i].state, 0, s);
        if (status < 0)
            return status;
    }
    STUDIO_PLAY_TRY(READ_UNDO_MODE);
    status = mm_studio_undo_indicator(request.value, s);
    if (status < 0)
        return status;
    return studio_tool_button(MM_STUDIO_CONTROL_BOOKS_COVER, MM_STUDIO_CONTROL_OPEN, 0, s);
}

int mm_studio_enable_content_tools(int text, const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {MM_STUDIO_CONTROL_BACKGROUND, NULL, 0, NULL, NULL, 0};
    int status;
    STUDIO_PLAY_TRY(FIND_CONTROL);
    request.value = text ? MM_STUDIO_TOOL_SCRIPT_ENABLE_TEXT : MM_STUDIO_TOOL_SCRIPT_ENABLE_ACTOR;
    return STUDIO_PLAY_CALL(RUN_TOOL_SCRIPT);
}

int mm_studio_scene_removed(const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {0};
    int status;
    STUDIO_PLAY_TRY(HAS_SCENE);
    if (status)
        return 1;
    status = mm_studio_refresh_tool_states(s);
    if (status < 0)
        return status;
    STUDIO_PLAY_TRY(UPDATE_ROLL_CALL);
    return studio_tool_button(MM_STUDIO_CONTROL_UNDOS_COVER, MM_STUDIO_CONTROL_OPEN, 0, s);
}

int mm_studio_scene_restored(const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {0};
    int status;
    STUDIO_PLAY_TRY(READ_SCENE_COUNT);
    if (request.value != 1)
        return 1;
    status = mm_studio_refresh_tool_states(s);
    if (status < 0)
        return status;
    STUDIO_PLAY_TRY(UPDATE_ROLL_CALL);
    STUDIO_PLAY_TRY(HAS_SCENE_ACTORS);
    if (status)
    {
        status = mm_studio_enable_content_tools(0, s);
        if (status < 0)
            return status;
    }
    STUDIO_PLAY_TRY(HAS_SCENE_TEXT);
    return status ? mm_studio_enable_content_tools(1, s) : 1;
}

int mm_studio_actor_removed(const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {0};
    int status;
    STUDIO_PLAY_TRY(HAS_SCENE);
    return status ? 1 : mm_studio_refresh_tool_states(s);
}

static int studio_select_view_tool(long tool, const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {0};
    int status;
    request.value = tool;
    STUDIO_PLAY_TRY(SET_TOOL);
    return mm_studio_tool_changed(tool, s);
}

static int studio_select_active_view_tool(long tool, const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {0};
    int status;
    request.value = MM_STUDIO_VIEW_ACTIVE;
    STUDIO_PLAY_TRY(FIND_TOOL_VIEW);
    return status ? studio_select_view_tool(tool, s) : 1;
}

int mm_studio_movement_command(long command, long argument, const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {0};
    int status;
    if (command == MM_STUDIO_MOVEMENT_TOGGLE_PLANE)
    {
        request.role = MM_STUDIO_CONTROL_MOVEMENT_PLANE;
        STUDIO_PLAY_TRY(FIND_CONTROL);
        STUDIO_PLAY_TRY(CONTROL_AVAILABLE);
        return status ? STUDIO_PLAY_CALL(QUEUE_CLICK) : 1;
    }
    if (command != MM_STUDIO_MOVEMENT_RESPECT_GROUND && command != MM_STUDIO_MOVEMENT_XY &&
        command != MM_STUDIO_MOVEMENT_XZ)
        return 0;
    request.value = command == MM_STUDIO_MOVEMENT_RESPECT_GROUND ? MM_STUDIO_VIEW_FIRST : MM_STUDIO_VIEW_ACTIVE;
    STUDIO_PLAY_TRY(FIND_TOOL_VIEW);
    if (!status)
        return 1;
    if (command == MM_STUDIO_MOVEMENT_RESPECT_GROUND)
    {
        request.value = argument != 0;
        STUDIO_PLAY_TRY(SET_RESPECT_GROUND);
    }
    else
    {
        request.value = command == MM_STUDIO_MOVEMENT_XY ? MM_MOVIE_MOVEMENT_XY : MM_MOVIE_MOVEMENT_XZ;
        STUDIO_PLAY_TRY(SET_MOVEMENT_PLANE);
    }
    STUDIO_PLAY_TRY(READ_TOOL);
    switch (request.value)
    {
    case MM_MOVIE_TOOL_COMPOSE:
    case MM_MOVIE_TOOL_RECORD_SAME_ACTION:
    case MM_MOVIE_TOOL_ACTION:
    case MM_MOVIE_TOOL_PLACE: return 1;
    }
    STUDIO_PLAY_TRY(TEXT_MODE);
    if (status)
        return 1;
    return studio_select_view_tool(MM_MOVIE_TOOL_COMPOSE, s);
}

static int studio_reset_movement_control(int ground, const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {0};
    int status;
    request.role = ground ? MM_STUDIO_CONTROL_RESPECT_GROUND : MM_STUDIO_CONTROL_MOVEMENT_PLANE;
    STUDIO_PLAY_TRY(FIND_CONTROL);
    STUDIO_PLAY_TRY(CONTROL_AVAILABLE);
    if (status)
    {
        request.value = ground ? MM_STUDIO_CONTROL_CLOSED : MM_STUDIO_CONTROL_OPEN;
        STUDIO_PLAY_TRY(HAS_CONTROL_STATE);
        if (!status)
            return 1;
        request.value = ground ? MM_STUDIO_CONTROL_OPEN : MM_STUDIO_CONTROL_CLOSED;
        STUDIO_PLAY_TRY(SET_CONTROL_STATE);
        return 1;
    }
    if (ground)
    {
        request.value = 0;
        STUDIO_PLAY_TRY(SET_RESPECT_GROUND);
    }
    else
    {
        request.value = MM_MOVIE_MOVEMENT_XZ;
        STUDIO_PLAY_TRY(SET_MOVEMENT_PLANE);
    }
    request.role = MM_STUDIO_CONTROL_BACKGROUND;
    STUDIO_PLAY_TRY(FIND_CONTROL);
    request.value = MM_STUDIO_TOOL_SCRIPT_RESET_MOVEMENT;
    return STUDIO_PLAY_CALL(RUN_TOOL_SCRIPT);
}

int mm_studio_actor_placed(const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {0};
    int status;
    request.value = MM_STUDIO_VIEW_FIRST;
    STUDIO_PLAY_TRY(FIND_TOOL_VIEW);
    if (!status)
        return 1;
    status = studio_reset_movement_control(0, s);
    if (status < 0)
        return status;
    status = studio_reset_movement_control(1, s);
    if (status < 0)
        return status;
    return studio_tool_button(MM_STUDIO_CONTROL_COMPOSE, MM_STUDIO_CONTROL_SELECTED, 0, s);
}

static int studio_add_scene(const MMTag *background, const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {0};
    int status, first;
    STUDIO_PLAY_TRY(HAS_MOVIE);
    if (!status)
        return 1;
    STUDIO_PLAY_TRY(HAS_SCENE);
    first = !status;
    request.tag = background;
    STUDIO_PLAY_TRY(ADD_BACKGROUND);
    return status && first ? mm_studio_refresh_tool_states(s) : 1;
}

int mm_studio_create_command(long command, const MMI32 arguments[4], const MMStudioPlaybackServices *s)
{
    static const MMTextBoxBounds bounds = {
        MM_BOX_DEFAULT_LEFT, MM_BOX_DEFAULT_TOP, MM_BOX_DEFAULT_LEFT + MM_BOX_DEFAULT_WIDTH,
        MM_BOX_DEFAULT_TOP + MM_BOX_DEFAULT_HEIGHT
    };
    MMStudioPlaybackRequest request = {0};
    int status;
    if (command == MM_STUDIO_CREATE_SCENE)
    {
        MMTag background = {0};
        int ended;
        background.sid = arguments[0];
        background.type = (MMU32)arguments[2];
        background.number = (MMU32)arguments[3];
        request.value = 1;
        status = STUDIO_PLAY_CALL(SCENE_BUSY);
        if (!status)
            return 0;
        if (status > 0)
            status = studio_add_scene(&background, s);
        request.value = 0;
        ended = STUDIO_PLAY_CALL(SCENE_BUSY);
        return status < 0 ? status : ended;
    }
    if (command != MM_STUDIO_CREATE_TEXT_BOX)
        return 0;
    STUDIO_PLAY_TRY(HAS_SCENE);
    if (!status)
        return 1;
    request.value = arguments[0] == 0;
    request.text_bounds = &bounds;
    STUDIO_PLAY_TRY(INSERT_TEXT_BOX);
    return status ? mm_studio_enable_content_tools(1, s) : 1;
}

int mm_studio_choose_background(MMI32 source, MMU32 number, const MMStudioPlaybackServices *s)
{
    MMTag background = {0};
    MMStudioPlaybackRequest request = {0};
    int status;
    background.sid = source;
    background.type = MM_BACKGROUND;
    background.number = number;
    request.tag = &background;
    STUDIO_PLAY_TRY(QUEUE_SCENE);
    return studio_select_active_view_tool(MM_MOVIE_TOOL_DEFAULT, s);
}

int mm_studio_choose_actor_template(MMI32 source, MMU32 number, const MMStudioPlaybackServices *s)
{
    MMTag tag = {0};
    MMStudioPlaybackRequest request = {0};
    int status;
    request.value = MM_STUDIO_VIEW_FIRST;
    STUDIO_PLAY_TRY(FIND_TOOL_VIEW);
    if (!status)
        return STUDIO_PLAY_CALL(MISSING_ACTOR_VIEW);
    STUDIO_PLAY_TRY(HAS_SCENE);
    if (!status)
        return 1;
    tag.sid = source;
    tag.type = MM_TMPL;
    tag.number = number;
    request.tag = &tag;
    STUDIO_PLAY_TRY(INSERT_ACTOR);
    if (!status)
        return 1;
    request.value = 1;
    return STUDIO_PLAY_CALL(START_ACTOR_PLACEMENT);
}

static int studio_apply_rollcall_selection(MMI32 id, const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {0};
    int status;
    request.value = MM_STUDIO_VIEW_ACTIVE;
    STUDIO_PLAY_TRY(FIND_TOOL_VIEW);
    if (!status)
        return 1;
    request.value = id;
    STUDIO_PLAY_TRY(CHOOSE_ROLL_CALL);
    STUDIO_PLAY_TRY(TEXT_MODE);
    return status ? studio_select_view_tool(MM_MOVIE_TOOL_COMPOSE, s) : 1;
}

int mm_studio_choose_rollcall_actor(MMI32 id, int *applying_selection, const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {0};
    int status, previous;
    STUDIO_PLAY_TRY(HAS_SCENE);
    if (!status)
        return 1;
    previous = *applying_selection;
    *applying_selection = 1;
    status = studio_apply_rollcall_selection(id, s);
    *applying_selection = previous;
    return status;
}

int mm_studio_finish_camera_browser(const MMStudioPlaybackServices *s)
{
    return studio_select_active_view_tool(MM_MOVIE_TOOL_DEFAULT, s);
}

int mm_studio_choose_camera(long camera, const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {0};
    int status;
    STUDIO_PLAY_TRY(HAS_SCENE);
    if (status)
    {
        request.value = camera;
        STUDIO_PLAY_TRY(CHANGE_CAMERA);
    }
    return mm_studio_finish_camera_browser(s);
}

int mm_studio_choose_action(long action, long starting_cel, const MMStudioPlaybackServices *s)
{
    MMStudioPlaybackRequest request = {0};
    int status;
    STUDIO_PLAY_TRY(HAS_SCENE);
    if (!status)
        return 1;
    request.value = action;
    request.starting_cel = starting_cel;
    STUDIO_PLAY_TRY(APPLY_ACTION);
    if (!status)
        return 1;
    request.value = MM_STUDIO_VIEW_ACTIVE;
    STUDIO_PLAY_TRY(FIND_TOOL_VIEW);
    if (!status)
        return 1;
    status = studio_select_view_tool(MM_MOVIE_TOOL_RECORD_SAME_ACTION, s);
    if (status < 0)
        return status;
    return studio_tool_button(MM_STUDIO_CONTROL_ACTION_BROWSER, MM_STUDIO_CONTROL_DEFAULT, 0, s);
}

#undef STUDIO_PLAY_TRY
#undef STUDIO_PLAY_CALL

#define STUDIO_PREVIEW_CALL(operation) s->effect(s->context, MM_STUDIO_PREVIEW_##operation, &value)
#define STUDIO_PREVIEW_TRY(operation) do { status = STUDIO_PREVIEW_CALL(operation); if (status < 0) return status; } while (0)

int mm_studio_preview_action(long action, long *starting_cel, const MMStudioActionPreviewServices *s)
{
    long value = action;
    int status;
    STUDIO_PREVIEW_TRY(SET_ACTION);
    value = 1;
    STUDIO_PREVIEW_TRY(SET_CYCLING);
    value = *starting_cel;
    STUDIO_PREVIEW_TRY(DISPLAY_CEL);
    *starting_cel = 0;
    return 1;
}

int mm_studio_step_action_cel(long button, long *starting_cel, const MMStudioActionPreviewServices *s)
{
    long value = 0, count;
    int status;
    STUDIO_PREVIEW_TRY(CEL_COUNT);
    if (!status)
        return 1;
    count = value;
    STUDIO_PREVIEW_TRY(IS_CYCLING);
    if (status)
    {
        value = 0;
        STUDIO_PREVIEW_TRY(SET_CYCLING);
        STUDIO_PREVIEW_TRY(READ_CEL);
        *starting_cel = value;
    }
    if (count == 1)
        return 1;
    if (button == MM_STUDIO_ACTION_CEL_FORWARD)
        ++*starting_cel;
    else if (button == MM_STUDIO_ACTION_CEL_BACK)
        --*starting_cel;
    else
        return STUDIO_PREVIEW_CALL(UNKNOWN_STEP);
    value = *starting_cel;
    return STUDIO_PREVIEW_CALL(DISPLAY_CEL);
}

#undef STUDIO_PREVIEW_TRY
#undef STUDIO_PREVIEW_CALL

#define STUDIO_TEXT_CALL(operation) s->effect(s->context, MM_STUDIO_TEXT_##operation, &request)
#define STUDIO_TEXT_TRY(operation) do { status = STUDIO_TEXT_CALL(operation); if (status < 0) return status; } while (0)

int mm_studio_text_format_command(long command, long argument, long extra, const MMStudioTextServices *s)
{
    static const struct { long open, set, tool; } routes[MM_STUDIO_TEXT_FIELD_COUNT] = {
        {MM_STUDIO_TEXT_OPEN_FONT, MM_STUDIO_TEXT_SET_FONT, MM_MOVIE_TOOL_TEXT_FONT},
        {MM_STUDIO_TEXT_OPEN_STYLE, MM_STUDIO_TEXT_SET_STYLE, MM_MOVIE_TOOL_TEXT_STYLE},
        {MM_STUDIO_TEXT_OPEN_SIZE, MM_STUDIO_TEXT_SET_SIZE, MM_MOVIE_TOOL_TEXT_SIZE},
        {MM_STUDIO_TEXT_OPEN_COLOR, MM_STUDIO_TEXT_SET_COLOR, MM_MOVIE_TOOL_TEXT_COLOR},
        {MM_STUDIO_TEXT_OPEN_BACKGROUND, MM_STUDIO_TEXT_SET_BACKGROUND, MM_MOVIE_TOOL_TEXT_BACKGROUND}
    };
    const MMU32 style_properties = MM_STUDIO_TEXT_HAVE_BOLD | MM_STUDIO_TEXT_HAVE_ITALIC;
    MMStudioTextRequest request = {0};
    int status, field;
    for (field = 0; field < MM_STUDIO_TEXT_FIELD_COUNT; ++field)
        if (command == routes[field].open || command == routes[field].set)
            break;
    if (field == MM_STUDIO_TEXT_FIELD_COUNT)
        return 0;

    request.field = (MMStudioTextField)field;
    request.tool = routes[field].tool;
    if (command == routes[field].open)
    {
        STUDIO_TEXT_TRY(READ_SELECTION);
        if (!status)
            return 1;
        request.selection = -1;
        request.result_command = routes[field].set;
        if (field == MM_STUDIO_TEXT_FONT)
        {
            long system, count, font;
            if (request.properties & MM_STUDIO_TEXT_HAVE_FONT)
                request.selection = request.character.font;
            STUDIO_TEXT_TRY(READ_SYSTEM_FONT);
            system = request.value;
            STUDIO_TEXT_TRY(BEGIN_FONT_LIST);
            if (!status)
                return 1;
            STUDIO_TEXT_TRY(READ_FONT_COUNT);
            count = request.value;
            for (font = 0; font < count; ++font)
            {
                if (font == system)
                    continue;
                request.value = font;
                STUDIO_TEXT_TRY(APPEND_FONT);
                if (!status)
                    return 1;
            }
        }
        else if (field == MM_STUDIO_TEXT_SIZE && (request.properties & MM_STUDIO_TEXT_HAVE_SIZE))
            request.selection = request.character.height;
        else if (field == MM_STUDIO_TEXT_STYLE)
        {
            request.by_index = 1;
            if ((request.properties & style_properties) == style_properties)
                request.selection = (long)request.character.style;
        }
        return STUDIO_TEXT_CALL(SHOW_POPUP);
    }

    if ((field == MM_STUDIO_TEXT_COLOR || field == MM_STUDIO_TEXT_BACKGROUND) && (argument < 0 || argument >= 255))
        return 0;
    STUDIO_TEXT_TRY(FIND_VIEWS);
    if (!status)
        return 1;
    request.value = argument;
    if (field == MM_STUDIO_TEXT_STYLE)
    {
        STUDIO_TEXT_TRY(READ_STYLE);
        request.character.style = (request.character.style & ~(MMU32)argument) | (MMU32)extra;
    }
    else if (field == MM_STUDIO_TEXT_COLOR || field == MM_STUDIO_TEXT_BACKGROUND)
        request.transparent = argument == 0;
    STUDIO_TEXT_TRY(WRITE_DEFAULT);
    STUDIO_TEXT_TRY(SELECT_TOOL);
    return STUDIO_TEXT_CALL(SELECT_CURSOR);
}

#undef STUDIO_TEXT_TRY
#undef STUDIO_TEXT_CALL

MMStudioRolloverCursor mm_studio_rollover_cursor(long tool)
{
    switch (tool)
    {
    case MM_MOVIE_TOOL_DEFAULT:
    case MM_MOVIE_TOOL_PASTE_OBJECT: return MM_STUDIO_CURSOR_DEFAULT;
    case MM_MOVIE_TOOL_SELECT_ACTOR: return MM_STUDIO_CURSOR_HAND;
    case MM_MOVIE_TOOL_ACTION: return MM_STUDIO_CURSOR_ACTION_BROWSER;
    case MM_MOVIE_TOOL_COMPOSE: return MM_STUDIO_CURSOR_COMPOSE;
    case MM_MOVIE_TOOL_COMPOSE_ALL: return MM_STUDIO_CURSOR_COMPOSE_ALL;
    case MM_MOVIE_TOOL_TWEAK: return MM_STUDIO_CURSOR_TWEAK;
    case MM_MOVIE_TOOL_ROTATE_X: return MM_STUDIO_CURSOR_ROTATE_X;
    case MM_MOVIE_TOOL_ROTATE_Y: return MM_STUDIO_CURSOR_ROTATE_Y;
    case MM_MOVIE_TOOL_ROTATE_Z: return MM_STUDIO_CURSOR_ROTATE_Z;
    case MM_MOVIE_TOOL_COSTUME:
    case MM_MOVIE_TOOL_ACTOR_EASEL: return MM_STUDIO_CURSOR_COSTUME;
    case MM_MOVIE_TOOL_SQUASH_STRETCH: return MM_STUDIO_CURSOR_SQUASH_STRETCH;
    case MM_MOVIE_TOOL_SOONER_LATER: return MM_STUDIO_CURSOR_SOONER_LATER;
    case MM_MOVIE_TOOL_RESIZE: return MM_STUDIO_CURSOR_RESIZE;
    case MM_MOVIE_TOOL_NORMALIZE_ROTATION: return MM_STUDIO_CURSOR_NORMALIZE_ROTATION;
    case MM_MOVIE_TOOL_NORMALIZE_SIZE: return MM_STUDIO_CURSOR_NORMALIZE_SIZE;
    case MM_MOVIE_TOOL_RECORD_SAME_ACTION: return MM_STUDIO_CURSOR_RECORD;
    case MM_MOVIE_TOOL_CUT_OBJECT: return MM_STUDIO_CURSOR_CUT_OBJECT;
    case MM_MOVIE_TOOL_COPY_OBJECT: return MM_STUDIO_CURSOR_COPY_OBJECT;
    case MM_MOVIE_TOOL_COPY_ROUTE: return MM_STUDIO_CURSOR_COPY_ROUTE;
    case MM_MOVIE_TOOL_PASTE_ROUTE: return MM_STUDIO_CURSOR_PASTE_ROUTE;
    case MM_MOVIE_TOOL_DELETE_SCENE:
    case MM_MOVIE_TOOL_DELETE_ACTOR: return MM_STUDIO_CURSOR_DELETE;
    case MM_MOVIE_TOOL_CHOP_SCENE: return MM_STUDIO_CURSOR_CHOP_SCENE;
    case MM_MOVIE_TOOL_CHOP_SCENE_BACK: return MM_STUDIO_CURSOR_CHOP_SCENE_BACK;
    case MM_MOVIE_TOOL_IBEAM: return MM_STUDIO_CURSOR_IBEAM;
    case MM_MOVIE_TOOL_TEXT_MOVE: return MM_STUDIO_CURSOR_TEXT_MOVE;
    case MM_MOVIE_TOOL_TEXT_UP_DOWN: return MM_STUDIO_CURSOR_TEXT_UP_DOWN;
    case MM_MOVIE_TOOL_TEXT_LEFT_RIGHT: return MM_STUDIO_CURSOR_TEXT_LEFT_RIGHT;
    case MM_MOVIE_TOOL_TEXT_FALLING: return MM_STUDIO_CURSOR_TEXT_FALLING;
    case MM_MOVIE_TOOL_TEXT_RISING: return MM_STUDIO_CURSOR_TEXT_RISING;
    case MM_MOVIE_TOOL_CUT_TEXT: return MM_STUDIO_CURSOR_CUT_TEXT;
    case MM_MOVIE_TOOL_COPY_TEXT: return MM_STUDIO_CURSOR_COPY_TEXT;
    case MM_MOVIE_TOOL_PASTE_TEXT: return MM_STUDIO_CURSOR_PASTE_TEXT;
    case MM_MOVIE_TOOL_TEXT_COLOR: return MM_STUDIO_CURSOR_TEXT_COLOR;
    case MM_MOVIE_TOOL_TEXT_BACKGROUND: return MM_STUDIO_CURSOR_TEXT_BACKGROUND;
    case MM_MOVIE_TOOL_TEXT_STORY: return MM_STUDIO_CURSOR_TEXT_STORY;
    case MM_MOVIE_TOOL_TEXT_CREDIT: return MM_STUDIO_CURSOR_TEXT_CREDIT;
    case MM_MOVIE_TOOL_TEXT_FONT: return MM_STUDIO_CURSOR_TEXT_FONT;
    case MM_MOVIE_TOOL_TEXT_SIZE: return MM_STUDIO_CURSOR_TEXT_SIZE;
    case MM_MOVIE_TOOL_TEXT_STYLE: return MM_STUDIO_CURSOR_TEXT_STYLE;
    case MM_MOVIE_TOOL_SOUNDER: return MM_STUDIO_CURSOR_SOUNDER;
    case MM_MOVIE_TOOL_LOOPER: return MM_STUDIO_CURSOR_LOOPER;
    case MM_MOVIE_TOOL_MATCHER: return MM_STUDIO_CURSOR_MATCHER;
    case MM_MOVIE_TOOL_LISTENER: return MM_STUDIO_CURSOR_LISTENER;
    default: return MM_STUDIO_CURSOR_NONE;
    }
}

int mm_studio_tool_sound(long tool, MMU32 modifiers, MMStudioToolSound *out)
{
    MMStudioToolSound sound = {MM_STUDIO_SOUND_UNDO, 1, 0};
    int shift = (modifiers & MM_STUDIO_MOD_SHIFT) != 0;
    switch (tool)
    {
    case MM_MOVIE_TOOL_UNDO: sound.cue = MM_STUDIO_SOUND_UNDO; break;
    case MM_MOVIE_TOOL_REDO: sound.cue = MM_STUDIO_SOUND_REDO; break;
    case MM_MOVIE_TOOL_COMPOSE:
        sound.cue = (modifiers & MM_STUDIO_MOD_COMMAND) ? MM_STUDIO_SOUND_MOVE_ONE :
                    shift ? MM_STUDIO_SOUND_MOVE_ALL : MM_STUDIO_SOUND_MOVE;
        break;
    case MM_MOVIE_TOOL_SELECT_ACTOR: sound.cue = MM_STUDIO_SOUND_SELECT; break;
    case MM_MOVIE_TOOL_SOUNDER: sound.cue = MM_STUDIO_SOUND_PLAY; break;
    case MM_MOVIE_TOOL_LOOPER: sound.cue = MM_STUDIO_SOUND_LOOP; break;
    case MM_MOVIE_TOOL_MATCHER: sound.cue = MM_STUDIO_SOUND_ACTION; break;
    case MM_MOVIE_TOOL_DELETE_SCENE: sound.cue = MM_STUDIO_SOUND_DELETE_SCENE; break;
    case MM_MOVIE_TOOL_DELETE_ACTOR:
        sound.cue = shift ? MM_STUDIO_SOUND_DELETE_TEXT : MM_STUDIO_SOUND_DELETE_ACTOR;
        break;
    case MM_MOVIE_TOOL_CHOP_SCENE: sound.cue = MM_STUDIO_SOUND_CHOP_FORWARD; break;
    case MM_MOVIE_TOOL_CHOP_SCENE_BACK: sound.cue = MM_STUDIO_SOUND_CHOP_BACK; break;
    case MM_MOVIE_TOOL_TEXT_STORY: sound.cue = MM_STUDIO_SOUND_STORY; break;
    case MM_MOVIE_TOOL_TEXT_CREDIT: sound.cue = MM_STUDIO_SOUND_CREDIT; break;
    case MM_MOVIE_TOOL_TEXT_COLOR: sound.cue = MM_STUDIO_SOUND_TEXT_COLOR; break;
    case MM_MOVIE_TOOL_TEXT_BACKGROUND: sound.cue = MM_STUDIO_SOUND_TEXT_BACKGROUND; break;
    case MM_MOVIE_TOOL_TEXT_FONT: sound.cue = MM_STUDIO_SOUND_TEXT_FONT; break;
    case MM_MOVIE_TOOL_TEXT_SIZE: sound.cue = MM_STUDIO_SOUND_TEXT_SIZE; break;
    case MM_MOVIE_TOOL_TEXT_STYLE: sound.cue = MM_STUDIO_SOUND_TEXT_STYLE; break;
    case MM_MOVIE_TOOL_SOONER_LATER: sound.cue = MM_STUDIO_SOUND_SOONER_LATER; break;
    case MM_MOVIE_TOOL_ROTATE_X:
    case MM_MOVIE_TOOL_ROTATE_Y:
    case MM_MOVIE_TOOL_ROTATE_Z:
        sound.cue = MM_STUDIO_SOUND_ROTATE;
        sound.repeat = -1;
        sound.stop_on_release = 1;
        break;
    case MM_MOVIE_TOOL_RESIZE:
        sound.cue = shift ? MM_STUDIO_SOUND_SHRINK : MM_STUDIO_SOUND_GROW;
        sound.stop_on_release = 1;
        break;
    case MM_MOVIE_TOOL_SQUASH_STRETCH:
        sound.cue = shift ? MM_STUDIO_SOUND_SQUASH : MM_STUDIO_SOUND_STRETCH;
        sound.stop_on_release = 1;
        break;
    case MM_MOVIE_TOOL_NORMALIZE_ROTATION: sound.cue = MM_STUDIO_SOUND_NORMALIZE_ROTATION; break;
    case MM_MOVIE_TOOL_NORMALIZE_SIZE: sound.cue = MM_STUDIO_SOUND_NORMALIZE_SIZE; break;
    case MM_MOVIE_TOOL_RECORD_SAME_ACTION: sound.cue = MM_STUDIO_SOUND_RECORD; break;
    case MM_MOVIE_TOOL_ADD_FRAME: sound.cue = MM_STUDIO_SOUND_ADD_FRAME; break;
    case MM_MOVIE_TOOL_NEXT_FRAME: sound.cue = MM_STUDIO_SOUND_NEXT_FRAME; break;
    case MM_MOVIE_TOOL_PREVIOUS_FRAME: sound.cue = MM_STUDIO_SOUND_PREVIOUS_FRAME; break;
    case MM_MOVIE_TOOL_NEXT_SCENE: sound.cue = MM_STUDIO_SOUND_NEXT_SCENE; break;
    case MM_MOVIE_TOOL_PREVIOUS_SCENE: sound.cue = MM_STUDIO_SOUND_PREVIOUS_SCENE; break;
    case MM_MOVIE_TOOL_PASTE_OBJECT:
    case MM_MOVIE_TOOL_PASTE_TEXT: sound.cue = MM_STUDIO_SOUND_PASTE; break;
    case MM_MOVIE_TOOL_CUT_OBJECT:
    case MM_MOVIE_TOOL_CUT_TEXT: sound.cue = MM_STUDIO_SOUND_CUT; break;
    case MM_MOVIE_TOOL_COPY_OBJECT:
    case MM_MOVIE_TOOL_COPY_TEXT: sound.cue = MM_STUDIO_SOUND_COPY; break;
    case MM_MOVIE_TOOL_COPY_ROUTE: sound.cue = MM_STUDIO_SOUND_COPY_ROUTE; break;
    case MM_MOVIE_TOOL_TEXT_MOVE:
    case MM_MOVIE_TOOL_DEFAULT: return 0;
    default: return -1;
    }
    *out = sound;
    return 1;
}

static MMI32 studio_scroll_track(MMI32 first, MMI32 last, MMI32 offset, MMI32 travel)
{
    MMRuntimeCounter length, denominator, index;
    if (last < first)
        return last;
    if (offset <= 0 || travel <= 0)
        return first;
    if (offset >= travel)
        return last;
    length.low = (MMU32)last - (MMU32)first + 1;
    length.high = length.low == 0;
    denominator.low = (MMU32)travel;
    denominator.high = 0;
    mm_runtime_counter_scale(length, (MMU32)offset, denominator, &index);
    return mm_signed_word((MMU32)first + index.low);
}

static MMI32 studio_scroll_number(MMI32 first, MMI32 current)
{
    return mm_signed_word((MMU32)current - (MMU32)first + 1);
}

static MMI32 studio_scroll_thumb(MMI32 first, MMI32 last, MMI32 current, MMI32 travel)
{
    if (last <= first || current <= first || travel <= 0)
        return 0;
    if (current >= last)
        return travel;
    return (MMI32)mm_pixel_muldiv((MMU32)current - (MMU32)first, (MMU32)travel, (MMU32)last - (MMU32)first);
}

static int studio_scroll_travel(MMStudioScrollRequest *request, const MMStudioScrollServices *s)
{
    MMI32 thumb;
    int status = s->effect(s->context, MM_STUDIO_SCROLL_READ_THUMB_WIDTH, request);
    if (status <= 0)
    {
        request->value = 0;
        return status;
    }
    thumb = request->value;
    status = s->effect(s->context, MM_STUDIO_SCROLL_READ_TRACK_WIDTH, request);
    request->value = status > 0 && thumb >= 0 && request->value > thumb ? request->value - thumb : 0;
    return status;
}

#define STUDIO_SCROLL_CALL(operation) s->effect(s->context, MM_STUDIO_SCROLL_##operation, &request)
#define STUDIO_SCROLL_TRY(operation) do { status = STUDIO_SCROLL_CALL(operation); if (status < 0) return status; } while (0)

static void studio_scroll_freeze_counter(MMStudioScrollState *state, MMI32 first)
{
    state->counter_frozen = 1;
    state->counter_first = first;
}

int mm_studio_scroll_autoadjust(MMStudioScrollState *state, int enabled, const MMStudioScrollServices *s)
{
    MMStudioScrollRequest request = {0};
    int status;
    if (enabled)
    {
        state->counter_frozen = 0;
        return 1;
    }
    STUDIO_SCROLL_TRY(READ_RANGE);
    if (!status)
        return 0;
    studio_scroll_freeze_counter(state, request.first);
    return STUDIO_SCROLL_CALL(UPDATE);
}

int mm_studio_scroll_refresh(const MMStudioScrollState *state, const MMStudioScrollServices *s)
{
    MMStudioScrollRequest request = {0};
    MMI32 counters[2];
    int status;
    for (request.scene = 0; request.scene < 2; ++request.scene)
    {
        MMI32 first;
        STUDIO_SCROLL_TRY(READ_RANGE);
        if (!status)
            return 0;
        first = !request.scene && state->counter_frozen ? state->counter_first : request.first;
        counters[request.scene] = studio_scroll_number(first, request.current);

        STUDIO_SCROLL_TRY(HAS_TRACK);
        if (status)
        {
            request.value = 0;
            if (request.last > request.first)
            {
                status = studio_scroll_travel(&request, s);
                if (status < 0)
                    return status;
            }
            request.value = studio_scroll_thumb(request.first, request.last, request.current, request.value);
            STUDIO_SCROLL_TRY(MOVE_THUMB);
        }
    }
    for (request.scene = 0; request.scene < 2; ++request.scene)
    {
        request.value = counters[request.scene];
        STUDIO_SCROLL_TRY(SHOW_COUNTER);
    }
    return 1;
}

int mm_studio_scroll_command(long command, long operation, MMI32 argument, int release,
                             MMStudioScrollState *state, const MMStudioScrollServices *s)
{
    MMStudioScrollRequest request = {0};
    MMI32 dest;
    int status, direction = 0, sound = -1, preview = 0;
    switch (command)
    {
    case MM_STUDIO_SCROLL_FRAME: STUDIO_SCROLL_TRY(FLUSH_FRAME); break;
    case MM_STUDIO_SCROLL_FRAME_THUMB:
    case MM_STUDIO_SCROLL_START: break;
    case MM_STUDIO_SCROLL_SCENE:
    case MM_STUDIO_SCROLL_SCENE_THUMB: request.scene = 1; break;
    default: return 0;
    }
    STUDIO_SCROLL_TRY(READ_RANGE);
    if (!status)
        return 1;

    if (command == MM_STUDIO_SCROLL_START)
    {
        if (operation == MM_STUDIO_SCROLL_NEXT_FRAME || operation == MM_STUDIO_SCROLL_PREVIOUS_FRAME)
        {
            MMI32 end = operation == MM_STUDIO_SCROLL_NEXT_FRAME ? request.last : request.first;
            state->button_adds_frames = (argument & MM_STUDIO_MOD_COMMAND) && request.current == end;
            studio_scroll_freeze_counter(state, request.first);
            STUDIO_SCROLL_TRY(UPDATE);
        }
        if (!state->button_adds_frames)
            return 1;
    }
    else
        state->counter_frozen = 0;

    switch (operation)
    {
    case MM_STUDIO_SCROLL_NEXT_FRAME:
    case MM_STUDIO_SCROLL_NEXT_SCENE: direction = 1; break;
    case MM_STUDIO_SCROLL_PREVIOUS_FRAME:
    case MM_STUDIO_SCROLL_PREVIOUS_SCENE: direction = -1; break;
    case MM_STUDIO_SCROLL_LAST: dest = request.last; break;
    case MM_STUDIO_SCROLL_FIRST: dest = request.last < request.first ? request.last : request.first; break;
    case MM_STUDIO_SCROLL_THUMB:
    case MM_STUDIO_SCROLL_TRACK:
        status = studio_scroll_travel(&request, s);
        if (status < 0)
            return status;
        dest = studio_scroll_track(request.first, request.last, argument, request.value);
        preview = !release;
        break;
    default: return 0;
    }

    if (direction)
    {
        MMI32 end = direction > 0 ? request.last : request.first;
        if (!request.scene && state->button_adds_frames && request.current == end)
        {
            state->button_adds_frames = 0;
            sound = MM_MOVIE_TOOL_ADD_FRAME;
        }
        if (request.current == (direction > 0 ? 2147483647L : (-2147483647L - 1)))
            return 1;
        dest = request.current + direction;
        if (sound != MM_MOVIE_TOOL_ADD_FRAME)
        {
            if (dest < request.first)
                dest = request.first;
            else if (dest <= request.last)
                sound = request.scene ? (direction > 0 ? MM_MOVIE_TOOL_NEXT_SCENE : MM_MOVIE_TOOL_PREVIOUS_SCENE) :
                                         (direction > 0 ? MM_MOVIE_TOOL_NEXT_FRAME : MM_MOVIE_TOOL_PREVIOUS_FRAME);
            if (dest > request.last)
                dest = request.last;
        }
    }

    STUDIO_SCROLL_TRY(IS_PLAYING);
    if (status)
        return 1;
    if (preview)
    {
        request.value = studio_scroll_number(request.first, dest);
        return STUDIO_SCROLL_CALL(SHOW_COUNTER);
    }
    if (sound != -1)
    {
        request.value = sound;
        STUDIO_SCROLL_TRY(PLAY_TOOL_SOUND);
    }
    request.value = dest;
    status = request.scene ? STUDIO_SCROLL_CALL(SWITCH_SCENE) :
                             s->with_scene_runtime(s->context, mm_scene_apply_seek, &dest);
    if (status <= 0)
        return status;
    STUDIO_SCROLL_TRY(SOUNDS_ENABLED);
    request.value = status != 0;
    STUDIO_SCROLL_TRY(DRAIN_SOUNDS);
    return STUDIO_SCROLL_CALL(UPDATE);
}

int mm_studio_scroll_sound_marker(int sound, const MMStudioScrollServices *s)
{
    MMStudioScrollRequest request = {0};
    MMI32 desired = sound ? MM_STUDIO_SCROLL_SOUND_CUE : MM_STUDIO_SCROLL_SOUND_QUIET;
    int status = STUDIO_SCROLL_CALL(READ_SOUND_MARKER);
    if (status <= 0 || request.value == desired)
        return status;
    request.value = desired;
    return STUDIO_SCROLL_CALL(WRITE_SOUND_MARKER);
}

#undef STUDIO_SCROLL_TRY
#undef STUDIO_SCROLL_CALL

int mm_studio_scroll_setup(int show_fps, const MMStudioScrollSetupServices *s)
{
    int label, dropped, status;
    int count = show_fps ? MM_STUDIO_SCROLL_LABEL_COUNT : MM_STUDIO_SCROLL_LABEL_FPS;
    status = s->effect(s->context, MM_STUDIO_SCROLL_NEW_CONTROLS, MM_STUDIO_SCROLL_LABEL_COUNT);
    if (status <= 0)
        return status;
    for (label = 0; label < count; ++label)
    {
        status = s->effect(s->context, MM_STUDIO_SCROLL_NEW_LABEL, (MMStudioScrollLabel)label);
        if (status <= 0)
            break;
    }
    if (status > 0)
        return status;
    while (label > 0)
    {
        --label;
        dropped = s->effect(s->context, MM_STUDIO_SCROLL_DROP_LABEL, (MMStudioScrollLabel)label);
        if (status == 0 && dropped < 0)
            status = dropped;
    }
    dropped = s->effect(s->context, MM_STUDIO_SCROLL_DROP_CONTROLS, MM_STUDIO_SCROLL_LABEL_COUNT);
    return status == 0 && dropped < 0 ? dropped : status;
}

int mm_studio_scroll_sample_fps(MMStudioScrollFps *history, MMU32 now, MMU32 start, MMI32 frames,
                                MMI32 *whole, MMI32 *hundredths)
{
    MMStudioScrollFpsSample *sample = &history->samples[history->next];
    MMU32 ticks = now - sample->time;
    MMI32 previous = sample->frames;
    float rate;

    if (frames < 0)
        return 0;
    if (history->count < MM_STUDIO_SCROLL_FPS_SAMPLES || ticks > now - start || previous > frames)
    {
        ticks = now - start;
        previous = 0;
    }
    if (history->count < MM_STUDIO_SCROLL_FPS_SAMPLES)
        ++history->count;
    sample->time = now;
    sample->frames = frames;
    history->next = (history->next + 1) % MM_STUDIO_SCROLL_FPS_SAMPLES;
    if (!ticks)
        return 0;
    rate = (float)(((double)frames - previous) * MM_CLOCK_MILLISECONDS_PER_SECOND) / (float)ticks;
    if (rate >= 2147483648.0)
        return 0;
    *whole = (MMI32)rate;
    *hundredths = (MMI32)((rate - (float)*whole) * 100);
    return 1;
}

#undef ONLY_TRY
#undef ONLY_CALL

enum { STUDIO_MOVIE_BAND = 4, STUDIO_BANDS = 5 };

static int studio_rect_empty(const MMPixelRect *r)
{
    return r->left >= r->right || r->top >= r->bottom;
}

static int studio_rect_equal(const MMPixelRect *a, const MMPixelRect *b)
{
    return a->left == b->left && a->top == b->top && a->right == b->right && a->bottom == b->bottom;
}

static void merge_studio_damage(MMPixelRect *out, const MMPixelRect *region, const MMPixelRect *band)
{
    MMPixelRect clip = *region;
    mm_pixel_rect_intersect(&clip, band);
    if (studio_rect_empty(&clip))
        return;
    if (studio_rect_empty(out))
    {
        *out = clip;
        return;
    }
    if (clip.left < out->left) out->left = clip.left;
    if (clip.top < out->top) out->top = clip.top;
    if (clip.right > out->right) out->right = clip.right;
    if (clip.bottom > out->bottom) out->bottom = clip.bottom;
}

static void studio_control_bands(const MMPixelRect *native, const MMPixelRect *viewport, MMPixelRect *bands)
{
    MMPixelRect movie = *viewport;
    mm_pixel_rect_intersect(&movie, native);
    bands[0] = *native;
    if (studio_rect_empty(&movie))
        return;
    bands[0].bottom = movie.top;
    bands[1] = *native;
    bands[1].top = movie.bottom;
    bands[2] = bands[3] = movie;
    bands[2].left = native->left;
    bands[2].right = movie.left;
    bands[3].left = movie.right;
    bands[3].right = native->right;
    bands[STUDIO_MOVIE_BAND] = movie;
}

static int scan_studio_damage(const MMStudioPresentationView *view, const MMPixelSurface *canvas,
                              const MMPixelSurface *snapshot, int repaint, MMPixelRect *dirty,
                              MMPixelRect *bands)
{
    MMI32 width, height, y;
    size_t bytes;
    int i, j;
    if (!mm_pixel_rect_extent(&view->native, &width, &height) || !mm_pixel_surface_valid(canvas) ||
        !mm_pixel_surface_valid(snapshot) || canvas->depth != 32 || snapshot->depth != 32 ||
        canvas->width < width || snapshot->width < width || canvas->height < height || snapshot->height < height)
        return 0;
    studio_control_bands(&view->native, &view->viewport, bands);
    bytes = (size_t)width * 4;
    for (y = 0; y < height; ++y)
    {
        const unsigned char *source = (const unsigned char *)canvas->pixels + (size_t)y * canvas->pitch;
        unsigned char *previous = (unsigned char *)snapshot->pixels + (size_t)y * snapshot->pitch;
        MMI32 first = 0, last = width;
        MMPixelRect row;
        if (!repaint)
        {
            if (!memcmp(source, previous, bytes))
                continue;
            while (first < last && !memcmp(source + (size_t)first * 4, previous + (size_t)first * 4, 4))
                ++first;
            while (last > first && !memcmp(source + (size_t)(last - 1) * 4, previous + (size_t)(last - 1) * 4, 4))
                --last;
        }
        row.left = view->native.left + first;
        row.right = view->native.left + last;
        row.top = view->native.top + y;
        row.bottom = row.top + 1;
        for (i = 0; i < STUDIO_BANDS; ++i)
            merge_studio_damage(&dirty[i], &row, &bands[i]);
        memcpy(previous, source, bytes);
    }
    /* Scaled counter glyphs can extend beyond the changed native ink. */
    for (j = 0; j < 2; ++j)
        for (i = 0; i < STUDIO_MOVIE_BAND; ++i)
        {
            MMPixelRect hit = dirty[i];
            mm_pixel_rect_intersect(&hit, &view->counters[j]);
            if (!studio_rect_empty(&hit))
                merge_studio_damage(&dirty[i], &view->counters[j], &bands[i]);
        }
    return 1;
}

void mm_studio_presentation_dispose(MMStudioPresentation *state, void (*release)(void *))
{
    if (state->port)
        release(state->port);
    if (state->snapshot)
        release(state->snapshot);
    state->port = state->snapshot = NULL;
}

static int studio_presentation_resize(MMStudioPresentation *state, const MMPixelRect *native,
                                      const MMPixelRect *scaled, const MMStudioPresentationServices *s)
{
    void *port, *snapshot;
    int status = s->allocate(s->context, scaled, &port);
    if (status <= 0)
        return status;
    status = s->allocate(s->context, native, &snapshot);
    if (status <= 0)
    {
        s->release(port);
        return status;
    }
    s->clear(s->context);
    mm_studio_presentation_dispose(state, s->release);
    state->port = port;
    state->snapshot = snapshot;
    state->native = *native;
    state->scaled = *scaled;
    state->repaint = 1;
    return 1;
}

int mm_studio_present(MMStudioPresentation *state, int transitioning, const MMStudioPresentationServices *s)
{
    MMStudioPresentationView view = {0};
    MMPixelSurface canvas, snapshot;
    MMPixelRect scaled, bands[STUDIO_BANDS] = {{0}}, dirty[STUDIO_BANDS] = {{0}};
    int i, status, changed = 0;
    if (state->drawing)
        return 0;
    status = s->resolve(s->context, &view.scale);
    if (status < 0)
        return status;
    if (!status || view.scale <= 1 || transitioning)
    {
        s->clear(s->context);
        if (view.scale == 1)
            mm_studio_presentation_dispose(state, s->release);
        return 0;
    }
    status = s->describe(s->context, &view);
    if (status <= 0)
        goto clear;
    if (!scaled_movie_bounds(&view.native, view.scale, &scaled))
    {
        status = 0;
        goto clear;
    }
    if (!state->port || !studio_rect_equal(&state->scaled, &scaled) || !studio_rect_equal(&state->native, &view.native))
    {
        status = studio_presentation_resize(state, &view.native, &scaled, s);
        if (status <= 0)
            goto clear;
    }
    status = s->lock(s->context, state->snapshot, &canvas, &snapshot);
    if (status > 0)
        status = scan_studio_damage(&view, &canvas, &snapshot, state->repaint || state->view_grid != view.grid,
                                    dirty, bands);
    s->unlock(s->context);
    if (status <= 0)
        goto clear;
    state->repaint = 1;
    if (!studio_rect_empty(&dirty[STUDIO_MOVIE_BAND]) && state->movie_serial == view.movie_serial)
    {
        status = s->refresh_movie(s->context, &view.movie_serial);
        if (status < 0)
            goto clear;
    }
    if (state->movie_serial != view.movie_serial)
        dirty[STUDIO_MOVIE_BAND] = bands[STUDIO_MOVIE_BAND];
    state->drawing = 1;
    for (i = 0; i < STUDIO_BANDS; ++i)
        if (!studio_rect_empty(&dirty[i]))
        {
            status = s->draw(s->context, state->port, &scaled, &dirty[i]);
            if (status <= 0)
                break;
            changed = 1;
        }
    state->drawing = 0;
    if (status <= 0)
        goto clear;
    state->repaint = 0;
    state->movie_serial = view.movie_serial;
    state->view_grid = view.grid;
    if (changed && ++state->serial == 0)
        ++state->serial;
    status = s->publish(s->context, state->port, &scaled, state->serial);
    if (status > 0)
        return status;
clear:
    s->clear(s->context);
    return status;
}

int mm_studio_transition_copy(int *active, MMI32 kind, const MMPixelRect *source,
                              const MMPixelRect *destination, const MMStudioTransitionServices *s)
{
    const int was_active = *active;
    MMPixelRect workspace, bands[STUDIO_BANDS] = {{0}};
    MMI32 sw, sh, dw, dh;
    MMU32 x, y;
    int i, status;
    if (kind == MM_GRAPHICS_MOVIE_NONE)
        return s->copy(s->context, source, destination);

    *active = 1;
    if (s->clear_presentation)
        s->clear_presentation(s->context);
    if (kind == MM_GRAPHICS_MOVIE_CUT || !mm_pixel_rect_extent(source, &sw, &sh) ||
        !mm_pixel_rect_extent(destination, &dw, &dh) || sw != dw || sh != dh)
    {
        status = s->transition(s->context, source, destination);
        goto finish;
    }
    status = s->workspace(s->context, &workspace);
    if (status < 0)
        goto finish;
    if (!status)
    {
        status = s->transition(s->context, source, destination);
        goto finish;
    }

    studio_control_bands(destination, &workspace, bands);
    x = (MMU32)source->left - (MMU32)destination->left;
    y = (MMU32)source->top - (MMU32)destination->top;
    for (i = 0; i < STUDIO_BANDS; ++i)
        if (!studio_rect_empty(&bands[i]))
        {
            const MMPixelRect *target = &bands[i];
            MMPixelRect from;
            from.left = mm_signed_word((MMU32)target->left + x);
            from.right = mm_signed_word((MMU32)target->right + x);
            from.top = mm_signed_word((MMU32)target->top + y);
            from.bottom = mm_signed_word((MMU32)target->bottom + y);
            status = i == STUDIO_MOVIE_BAND ? s->transition(s->context, &from, target) :
                                             s->copy(s->context, &from, target);
            if (status < 0)
                break;
        }

finish:
    *active = was_active;
    return status;
}

static int mark_bound_view(const void *context, const MMWorldBinding *world)
{
    const MMMovieViewRefreshRequest *request = context;
    mm_world_render_mark(world->buffers, 0, 0, request->view, world->presentation);
    return 1;
}

#define REFRESH_TRY(effect) do { \
    int status = s->call(s->context, MM_MOVIE_REFRESH_##effect, &request); \
    if (status < 0) return status; \
} while (0)

int mm_movie_refresh_views(const MMDocumentViews *views, MMMovieViewRefresh refresh, const MMMovieViewRefreshServices *s)
{
    MMMovieViewRefreshRequest request = {0};
    MMU32 index;
    if (refresh == MM_MOVIE_REFRESH_SCROLLBARS)
        REFRESH_TRY(UPDATE_SCROLLBARS);
    if (refresh == MM_MOVIE_REFRESH_RENDERED)
    {
        int status = mm_movie_render_world(s->world);
        if (status < 0)
            return status;
        REFRESH_TRY(CAPTURE_DEBUG);
    }

    for (index = 0; (request.view = mm_document_views_get(views, index)) != NULL; ++index)
    {
        if (refresh == MM_MOVIE_REFRESH_RENDERED)
        {
            int status;
            request.view = s->screen_view(request.view);
            status = s->world->with_world(s->world->context, MM_WORLD_BIND_PRESENTATION, mark_bound_view, &request);
            if (status < 0)
                return status;
        }
        else
        {
            request.active = NULL;
            REFRESH_TRY(ACTIVE_VIEW);
            request.damage_mode = request.view == request.active ? MM_GRAPHICS_DAMAGE_MARK : MM_GRAPHICS_DAMAGE_SYSTEM;
            REFRESH_TRY(INVALIDATE);
        }
    }
    return 1;
}

#undef REFRESH_TRY

int mm_movie_query_object(int actor, int location, MMI32 id, MMU32 ticks, const MMMovieObjectQueryServices *s,
                          MMI32 *result)
{
    MMMovieObjectQueryRequest request = {0};
    MMRandom random;
    int status, attempt;

    *result = location ? -1 : 0;
    if (!s)
        return 0;
    request.id = id;
    status = s->call(s->context, actor ? MM_MOVIE_QUERY_FIND_ACTOR : MM_MOVIE_QUERY_FIND_TEXT, &request);
    if (status < 0)
        return status;
    if (!request.object)
        return 0;
    if (!location)
    {
        *result = 1;
        return 1;
    }

    status = s->call(s->context, actor ? MM_MOVIE_QUERY_ACTOR_GEOMETRY : MM_MOVIE_QUERY_TEXT_ORIGIN, &request);
    if (status <= 0)
        return status;
    if (actor)
    {
        random.seed = mm_random_seed_from_ticks(ticks);
        for (attempt = 0; ; ++attempt)
        {
            request.picked = NULL;
            status = s->call(s->context, MM_MOVIE_QUERY_PICK_ACTOR, &request);
            if (status < 0)
                return status;
            /* Legacy observes the final probe but reports failure at the limit. */
            if (attempt == 1000)
                return 0;
            if (request.picked == request.object)
                break;
            /* The original samples from the view origin to the bottom/right edges. */
            request.x = mm_signed_word(mm_random_bounded(&random, (MMU32)request.bounds.right));
            request.y = mm_signed_word(mm_random_bounded(&random, (MMU32)request.bounds.bottom));
        }
    }
    *result = mm_signed_word(((MMU32)request.x << 16) | (MMU32)request.y);
    return 1;
}

static int blit_bound_view(const void *context, const MMWorldBinding *world)
{
    const MMMovieViewDrawServices *s = context;
    mm_world_render_draw(world->buffers, 0, 0, s->destination, world->presentation);
    return 1;
}

#define DRAW_CALL(operation) s->call(s->context, MM_MOVIE_DRAW_##operation, &request)
#define DRAW_TRY(operation) do { status = DRAW_CALL(operation); if (status < 0) return status; } while (0)

int mm_movie_view_draw(const MMMovieViewState *view, const MMPixelRect *clip, int show_pose,
                       const MMMovieViewDrawServices *s)
{
    MMMovieViewDrawRequest request = {0};
    int status;
    if (clip->right > view->width)
    {
        request.bounds = *clip;
        request.bounds.left = (MMI32)view->width;
        DRAW_TRY(FILL_MARGIN);
    }
    if (clip->bottom > view->height)
    {
        request.bounds = *clip;
        request.bounds.top = (MMI32)view->height;
        DRAW_TRY(FILL_MARGIN);
    }
    if (!s->world->scenes->open)
    {
        request.bounds.left = request.bounds.top = 0;
        request.bounds.right = (MMI32)view->width;
        request.bounds.bottom = (MMI32)view->height;
        return DRAW_CALL(FILL_EMPTY);
    }

    status = mm_movie_render_world(s->world);
    if (status < 0)
        return status;
    status = s->world->with_world(s->world->context, MM_WORLD_BIND_PRESENTATION, blit_bound_view, s);
    if (status < 0)
        return status;
    request.bounds = view->text_frame;
    if (request.bounds.left < request.bounds.right && request.bounds.top < request.bounds.bottom)
        DRAW_TRY(TEXT_FRAME);
    if (show_pose)
    {
        DRAW_TRY(READ_POSE);
        if (status)
        {
            mm_word_divide(request.pose.dxr, 65536L, 0, &request.pose.dxr);
            mm_word_divide(request.pose.dyr, 65536L, 0, &request.pose.dyr);
            mm_word_divide(request.pose.dzr, 65536L, 0, &request.pose.dzr);
            request.x = request.y = 4;
            DRAW_TRY(POSE_LABEL);
        }
    }
    return 1;
}

#undef DRAW_TRY
#undef DRAW_CALL

int mm_movie_view_undo(const MMDocumentUndo *undo, int redo, const MMMovieViewUndoServices *s)
{
    int status = s->cue(s->context, redo ? MM_MOVIE_TOOL_REDO : MM_MOVIE_TOOL_UNDO);
    if (status >= 0)
        status = s->replay(s->context, redo);
    if (status >= 0)
        status = s->notify(s->context, mm_movie_undo_mode(undo));
    if (status >= 0)
        status = s->redraw(s->context);
    return status < 0 ? status : 1;
}

enum MovieToolMode
{
    MOVIE_TOOL_FORMAT = -2,
    MOVIE_TOOL_TEXT = -1,
    MOVIE_TOOL_EITHER = 0,
    MOVIE_TOOL_ACTOR = 1,
    MOVIE_TOOL_INVALID = 2
};

static int movie_tool_mode(long tool)
{
    switch (tool)
    {
    case MM_MOVIE_TOOL_DELETE_ACTOR:
    case MM_MOVIE_TOOL_COPY_OBJECT:
    case MM_MOVIE_TOOL_COPY_ROUTE:
    case MM_MOVIE_TOOL_CUT_OBJECT:
    case MM_MOVIE_TOOL_PASTE_OBJECT:
        return MOVIE_TOOL_EITHER;

    case MM_MOVIE_TOOL_SOONER_LATER:
    case MM_MOVIE_TOOL_DELETE_SCENE:
    case MM_MOVIE_TOOL_DEFAULT:
    case MM_MOVIE_TOOL_SOUNDER:
    case MM_MOVIE_TOOL_LOOPER:
    case MM_MOVIE_TOOL_MATCHER:
    case MM_MOVIE_TOOL_LISTENER:
    case MM_MOVIE_TOOL_CHOP_SCENE:
    case MM_MOVIE_TOOL_CHOP_SCENE_BACK:
    case MM_MOVIE_TOOL_ACTION:
    case MM_MOVIE_TOOL_SELECT_ACTOR:
    case MM_MOVIE_TOOL_PLACE:
    case MM_MOVIE_TOOL_COMPOSE:
    case MM_MOVIE_TOOL_RECORD_SAME_ACTION:
    case MM_MOVIE_TOOL_ROTATE_X:
    case MM_MOVIE_TOOL_ROTATE_Y:
    case MM_MOVIE_TOOL_ROTATE_Z:
    case MM_MOVIE_TOOL_COSTUME:
    case MM_MOVIE_TOOL_SQUASH_STRETCH:
    case MM_MOVIE_TOOL_RESIZE:
    case MM_MOVIE_TOOL_NORMALIZE_ROTATION:
    case MM_MOVIE_TOOL_NORMALIZE_SIZE:
    case MM_MOVIE_TOOL_ACTOR_EASEL:
        return MOVIE_TOOL_ACTOR;

    case MM_MOVIE_TOOL_TEXT_COLOR:
    case MM_MOVIE_TOOL_TEXT_FONT:
    case MM_MOVIE_TOOL_TEXT_SIZE:
    case MM_MOVIE_TOOL_TEXT_STYLE:
        return MOVIE_TOOL_FORMAT;

    case MM_MOVIE_TOOL_TEXT_MOVE:
    case MM_MOVIE_TOOL_TEXT_UP_DOWN:
    case MM_MOVIE_TOOL_TEXT_LEFT_RIGHT:
    case MM_MOVIE_TOOL_TEXT_FALLING:
    case MM_MOVIE_TOOL_TEXT_RISING:
    case MM_MOVIE_TOOL_TEXT_STORY:
    case MM_MOVIE_TOOL_TEXT_CREDIT:
    case MM_MOVIE_TOOL_TEXT_BACKGROUND:
        return MOVIE_TOOL_TEXT;

    default:
        return MOVIE_TOOL_INVALID;
    }
}

static int reselect_tool_subject(MMMovieToolRequest *request, MMMovieToolOperation operation,
                                 const MMMovieToolServices *s)
{
    int status;
    request->scene = NULL;
    status = s->call(s->context, MM_MOVIE_TOOL_FIND_SCENE, request);
    if (status < 0 || !request->scene)
        return status;
    return s->call(s->context, operation, request);
}

#define TOOL_CALL(op) s->call(s->context, op, &request)
#define TOOL_TRY(effect) do { int result_ = (effect); if (result_ < 0) return result_; } while (0)

int mm_movie_view_set_tool(MMMovieViewState *view, long tool, const MMMovieToolServices *s)
{
    MMMovieToolRequest request = {0};
    long old_tool;
    int previous, next, status;
    request.tool = tool;
    TOOL_TRY(TOOL_CALL(MM_MOVIE_TOOL_FIND_SCENE));
    if (request.scene)
    {
        TOOL_TRY(TOOL_CALL(MM_MOVIE_TOOL_READ_SELECTION));
        if (request.actor)
        {
            TOOL_TRY(TOOL_CALL(MM_MOVIE_TOOL_READ_TEMPLATE));
            view->tool_template = request.actor_template;
            if (!view->tool_template)
                TOOL_TRY(TOOL_CALL(MM_MOVIE_TOOL_MISSING_TEMPLATE));
        }
    }
    else
        view->tool_template = NULL;

    old_tool = view->tool;
    previous = movie_tool_mode(old_tool);
    if (previous == MOVIE_TOOL_INVALID)
    {
        request.tool = old_tool;
        TOOL_TRY(TOOL_CALL(MM_MOVIE_TOOL_UNKNOWN));
        request.tool = tool;
        previous = MOVIE_TOOL_EITHER;
    }
    if (old_tool == MM_MOVIE_TOOL_SOONER_LATER && tool != MM_MOVIE_TOOL_SOONER_LATER)
    {
        TOOL_TRY(TOOL_CALL(MM_MOVIE_TOOL_END_TIMING));
        if (request.actor)
        {
            status = TOOL_CALL(MM_MOVIE_TOOL_RESTORE_TIMING);
            if (status < 0)
                return status;
            if (status)
            {
                TOOL_TRY(TOOL_CALL(MM_MOVIE_TOOL_HIGHLIGHT));
                TOOL_TRY(TOOL_CALL(MM_MOVIE_TOOL_INVALIDATE));
            }
        }
    }
    next = movie_tool_mode(tool);
    if (next == MOVIE_TOOL_INVALID)
        TOOL_TRY(TOOL_CALL(MM_MOVIE_TOOL_UNKNOWN));
    else if (next == MOVIE_TOOL_ACTOR)
    {
        if (tool == MM_MOVIE_TOOL_SOONER_LATER)
            view->mouse_down_seen = 0;
        view->text_mode = 0;
        if (previous <= MOVIE_TOOL_EITHER)
            TOOL_TRY(reselect_tool_subject(&request, MM_MOVIE_TOOL_RESELECT_ACTOR, s));
    }
    else if (next < MOVIE_TOOL_EITHER)
    {
        view->text_mode = 1;
        if (next == MOVIE_TOOL_FORMAT && previous < MOVIE_TOOL_EITHER && request.text)
        {
            TOOL_TRY(TOOL_CALL(MM_MOVIE_TOOL_SET_TEXT_FORMAT));
            TOOL_TRY(TOOL_CALL(MM_MOVIE_TOOL_TEXT_SOUND));
        }
        else if (previous >= MOVIE_TOOL_EITHER || next == MOVIE_TOOL_FORMAT)
            TOOL_TRY(reselect_tool_subject(&request, MM_MOVIE_TOOL_RESELECT_TEXT, s));
    }
    view->tool = tool;
    return 1;
}

#undef TOOL_TRY
#undef TOOL_CALL

#define HOVER_CALL(op, request) s->call(s->context, op, request)
#define HOVER_TRY(effect) do { int result_ = (effect); if (result_ < 0) return result_; } while (0)

static int hover_cursor(long tool, MMMovieHoverRequest *request, const MMMovieHoverServices *s)
{
    request->cursor = tool;
    HOVER_TRY(HOVER_CALL(MM_MOVIE_HOVER_CURSOR, request));
    return 1;
}

static int replay_hover_scene(void *context, const MMSceneRuntimeServices *runtime)
{
    (void)context;
    return mm_scene_replay(MM_SCENE_EFFECT_SOUNDS, runtime);
}

static int hover_listener(MMMovieViewState *view, MMMovieHoverRequest *request, const MMMovieHoverServices *s)
{
    HOVER_TRY(hover_cursor(view->tool, request, s));
    HOVER_TRY(HOVER_CALL(MM_MOVIE_HOVER_HIT_ACTOR, request));
    if (request->actor)
    {
        if (request->actor != view->listener_actor)
        {
            HOVER_TRY(HOVER_CALL(MM_MOVIE_HOVER_STOP_SOUND, request));
            HOVER_TRY(HOVER_CALL(MM_MOVIE_HOVER_REPLAY_ACTOR, request));
            HOVER_TRY(HOVER_CALL(MM_MOVIE_HOVER_PLAY_SOUND, request));
        }
        view->listener_over_scene = 0;
    }
    else if (!view->listener_over_scene)
    {
        view->listener_over_scene = 1;
        HOVER_TRY(HOVER_CALL(MM_MOVIE_HOVER_STOP_SOUND, request));
        HOVER_TRY(s->with_scene(s->context, replay_hover_scene, NULL));
        HOVER_TRY(HOVER_CALL(MM_MOVIE_HOVER_PLAY_SOUND, request));
    }
    view->listener_actor = request->actor;
    return 1;
}

static int hover_paste(const MMMovieViewState *view, MMMovieHoverRequest *request, const MMMovieHoverServices *s)
{
    int status, released;
    status = HOVER_CALL(MM_MOVIE_HOVER_CLIPBOARD, request);
    if (status < 0)
        return status;
    if (!status)
        return hover_cursor(view->tool, request, s);
    status = HOVER_CALL(MM_MOVIE_HOVER_ROUTE_ONLY, request);
    if (status >= 0)
        status = hover_cursor(status ? MM_MOVIE_TOOL_PASTE_ROUTE : view->tool, request, s);
    released = HOVER_CALL(MM_MOVIE_HOVER_RELEASE_CLIPBOARD, request);
    if (status < 0)
        return status;
    return released < 0 ? released : 1;
}

static int hover_actor(const MMMovieViewState *view, int sooner_later, unsigned modifiers,
                       MMMovieHoverRequest *request, const MMMovieHoverServices *s)
{
    if (view->text_mode)
        return hover_cursor(MM_MOVIE_TOOL_DEFAULT, request, s);
    HOVER_TRY(HOVER_CALL(MM_MOVIE_HOVER_HIT_ACTOR, request));
    if (!request->actor)
        return hover_cursor(MM_MOVIE_TOOL_DEFAULT, request, s);
    if (sooner_later)
        return hover_cursor(view->mouse_down_seen ? MM_MOVIE_TOOL_COMPOSE : view->tool, request, s);
    if (view->tool == MM_MOVIE_TOOL_COMPOSE)
    {
        if (modifiers & MM_MOVIE_HOVER_COMMAND)
            return hover_cursor(MM_MOVIE_TOOL_TWEAK, request, s);
        if (modifiers & MM_MOVIE_HOVER_SHIFT)
            return hover_cursor(MM_MOVIE_TOOL_COMPOSE_ALL, request, s);
    }
    if (view->tool == MM_MOVIE_TOOL_PASTE_OBJECT)
        return hover_paste(view, request, s);
    return hover_cursor(view->tool, request, s);
}

int mm_movie_view_hover(MMMovieViewState *view, const MMMovieHoverInput *input, const MMMovieHoverServices *s)
{
    MMMovieHoverRequest request = {0};
    int status;
    request.x = input->x;
    request.y = input->y;
    status = HOVER_CALL(MM_MOVIE_HOVER_HAS_SCENE, &request);
    if (status < 0)
        return status;
    if (!status)
        return hover_cursor(MM_MOVIE_TOOL_DEFAULT, &request, s);
    status = HOVER_CALL(MM_MOVIE_HOVER_IS_PLAYING, &request);
    if (status < 0)
        return status;
    if (status)
        return hover_cursor(MM_MOVIE_TOOL_DEFAULT, &request, s);

    switch (view->tool)
    {
    case MM_MOVIE_TOOL_DEFAULT:
    case MM_MOVIE_TOOL_TEXT_STORY:
    case MM_MOVIE_TOOL_TEXT_CREDIT:
    case MM_MOVIE_TOOL_TEXT_COLOR:
    case MM_MOVIE_TOOL_TEXT_BACKGROUND:
    case MM_MOVIE_TOOL_TEXT_MOVE:
    case MM_MOVIE_TOOL_TEXT_FONT:
    case MM_MOVIE_TOOL_TEXT_SIZE:
    case MM_MOVIE_TOOL_TEXT_STYLE:
        return hover_cursor(MM_MOVIE_TOOL_DEFAULT, &request, s);

    case MM_MOVIE_TOOL_PLACE:
        return 0;

    case MM_MOVIE_TOOL_DELETE_SCENE:
    case MM_MOVIE_TOOL_CHOP_SCENE:
    case MM_MOVIE_TOOL_CHOP_SCENE_BACK:
        return hover_cursor(view->tool, &request, s);

    case MM_MOVIE_TOOL_SOUNDER:
    case MM_MOVIE_TOOL_LOOPER:
    case MM_MOVIE_TOOL_MATCHER:
        return hover_cursor(view->tool_tag.sid == MM_MOVIE_VIEW_NO_TOOL_TAG ? MM_MOVIE_TOOL_DEFAULT : view->tool,
                            &request, s);

    case MM_MOVIE_TOOL_LISTENER:
        return hover_listener(view, &request, s);

    case MM_MOVIE_TOOL_SOONER_LATER:
        return hover_actor(view, 1, input->modifiers, &request, s);

    case MM_MOVIE_TOOL_ACTION:
    case MM_MOVIE_TOOL_DELETE_ACTOR:
    case MM_MOVIE_TOOL_SELECT_ACTOR:
    case MM_MOVIE_TOOL_COMPOSE:
    case MM_MOVIE_TOOL_RECORD_SAME_ACTION:
    case MM_MOVIE_TOOL_ROTATE_X:
    case MM_MOVIE_TOOL_ROTATE_Y:
    case MM_MOVIE_TOOL_ROTATE_Z:
    case MM_MOVIE_TOOL_COSTUME:
    case MM_MOVIE_TOOL_SQUASH_STRETCH:
    case MM_MOVIE_TOOL_RESIZE:
    case MM_MOVIE_TOOL_NORMALIZE_ROTATION:
    case MM_MOVIE_TOOL_NORMALIZE_SIZE:
    case MM_MOVIE_TOOL_COPY_OBJECT:
    case MM_MOVIE_TOOL_PASTE_OBJECT:
    case MM_MOVIE_TOOL_COPY_ROUTE:
    case MM_MOVIE_TOOL_CUT_OBJECT:
    case MM_MOVIE_TOOL_ACTOR_EASEL:
        return hover_actor(view, 0, input->modifiers, &request, s);

    default:
        HOVER_TRY(HOVER_CALL(MM_MOVIE_HOVER_UNKNOWN, &request));
        return 1;
    }
}

int mm_movie_view_roll_off(MMMovieViewState *view, const MMMovieHoverServices *s)
{
    MMMovieHoverRequest request = {0};
    if (view->listener_over_scene && view->tool == MM_MOVIE_TOOL_LISTENER)
        HOVER_TRY(HOVER_CALL(MM_MOVIE_HOVER_STOP_SOUND, &request));
    view->listener_over_scene = 0;
    return 0;
}

#undef HOVER_TRY
#undef HOVER_CALL

static int restore_key_repeat(MMMovieKeyRepeat *state, const MMMovieKeyRepeatServices *s)
{
    if (state->restore_delay && s->write(s->context, MM_MOVIE_KEY_REPEAT_DELAY, state->saved_delay))
        state->restore_delay = 0;
    if (state->restore_speed && s->write(s->context, MM_MOVIE_KEY_REPEAT_SPEED, state->saved_speed))
        state->restore_speed = 0;
    return !state->restore_delay && !state->restore_speed;
}

int mm_movie_key_repeat_set(MMMovieKeyRepeat *state, int slow, int normal, const MMMovieKeyRepeatServices *s)
{
    if (slow && normal)
        return 1;
    if (s->filter)
    {
        s->filter(s->context, slow);
        return 1;
    }
    if (!slow)
        return restore_key_repeat(state, s);
    if (state->restore_delay && state->restore_speed)
        return 1;
    if (!restore_key_repeat(state, s))
        return 0;

    if (!s->read(s->context, MM_MOVIE_KEY_REPEAT_DELAY, &state->saved_delay) ||
        !s->read(s->context, MM_MOVIE_KEY_REPEAT_SPEED, &state->saved_speed) ||
        !s->write(s->context, MM_MOVIE_KEY_REPEAT_DELAY, s->slow_delay))
        return 0;
    state->restore_delay = 1;
    if (!s->write(s->context, MM_MOVIE_KEY_REPEAT_SPEED, s->slow_speed))
    {
        restore_key_repeat(state, s);
        return 0;
    }
    state->restore_speed = 1;
    return 1;
}

#define TRACK_CALL(operation) s->call(s->context, MM_MOVIE_TRACK_##operation)
#define TRACK_TRY(operation) do { status = TRACK_CALL(operation); if (status < 0) return status; } while (0)

int mm_movie_view_track_mouse(const MMMovieViewState *view, int initial_down, int held, const MMMovieTrackServices *s)
{
    int status;
    if (initial_down)
    {
        TRACK_TRY(EXPECT_FREE);
        TRACK_TRY(CAPTURE);
    }
    else
    {
        TRACK_TRY(EXPECT_SELF);
    }

    /* Placement can capture with the button up. A held sample supplies its
     * first down, while an unheld sample still moves the floating actor. */
    status = initial_down || (held && !view->mouse_down_seen) ? TRACK_CALL(DOWN) : TRACK_CALL(DRAG);
    if (status < 0)
        return status;
    if (held)
        return 1;

    TRACK_TRY(UP);
    if (status)
    {
        TRACK_TRY(DISCARD_UNDO);
        TRACK_TRY(RELEASE);
        TRACK_TRY(UNCONFINE);
        TRACK_TRY(REFRESH_POSE);
    }
    return 1;
}

#define PLACE_TRY(operation) \
    do { status = placement->call(placement->context, MM_MOVIE_PLACE_##operation, &request); \
         if (status < 0) return status; } while (0)

int mm_movie_view_begin_placement(MMMovieViewState *view, int entire_scene, MMActorTrackEdit *entrance,
                                  const MMMoviePlacementServices *placement)
{
    MMMoviePlacementRequest request = {0};
    const MMMovieTrackServices *s = placement->tracking;
    int status;
    PLACE_TRY(SELECTED_ACTOR);
    if (!request.actor)
        return 0;
    PLACE_TRY(HIDE_CURSOR);
    PLACE_TRY(WARP_CENTER);
    request.tool = MM_MOVIE_TOOL_PLACE;
    PLACE_TRY(SET_TOOL);
    mm_actor_placement_begin(&view->placement, request.actor, entire_scene, entrance,
                             placement->actors, placement->edit);
    PLACE_TRY(NEW_ACTOR);
    TRACK_TRY(CAPTURE);
    TRACK_TRY(CONFINE);
    view->mouse_down_seen = 0;
    TRACK_TRY(SAMPLE_CLOCK);
    return TRACK_CALL(SLOW_KEYS);
}

int mm_movie_view_end_placement(MMMovieViewState *view, const MMMoviePlacementServices *placement)
{
    MMMoviePlacementRequest request = {0};
    const MMMovieTrackServices *s = placement->tracking;
    int status;
    if (view->tool != MM_MOVIE_TOOL_PLACE)
        return 0;
    PLACE_TRY(SHOW_CURSOR);
    PLACE_TRY(WARP_CENTER);
    request.tool = MM_MOVIE_TOOL_COMPOSE;
    PLACE_TRY(SET_TOOL);
    mm_actor_placement_end(&view->placement, placement->actors, placement->edit);
    PLACE_TRY(ANNOUNCE_TOOL);
    TRACK_TRY(RELEASE);
    view->mouse_down_seen = 0;
    return 1;
}

#undef PLACE_TRY

int mm_movie_view_handoff_tracking(const MMMovieTrackServices *s)
{
    int status;
    TRACK_TRY(RELEASE);
    return TRACK_CALL(RESTORE_KEYS);
}

#undef TRACK_TRY
#undef TRACK_CALL

int mm_movie_view_actor_pointer_tool(long tool)
{
    switch (tool)
    {
    case MM_MOVIE_TOOL_DEFAULT: return MM_SCENE_POINTER_DEFAULT;
    case MM_MOVIE_TOOL_SELECT_ACTOR: return MM_SCENE_POINTER_SELECT;
    case MM_MOVIE_TOOL_COMPOSE:
    case MM_MOVIE_TOOL_ROTATE_X:
    case MM_MOVIE_TOOL_ROTATE_Y:
    case MM_MOVIE_TOOL_ROTATE_Z:
    case MM_MOVIE_TOOL_RESIZE:
    case MM_MOVIE_TOOL_SQUASH_STRETCH: return MM_SCENE_POINTER_TRANSFORM;
    default: return MM_SCENE_POINTER_OTHER;
    }
}

#define PRESS_CALL(operation) s->call(s->context, MM_MOVIE_PRESS_##operation, request)
#define PRESS_TRY(operation) do { status = PRESS_CALL(operation); if (status < 0) return status; } while (0)

static int accept_actor_easel(const void *request, const MMMovieEditServices *s)
{
    (void)request;
    mm_movie_save_mark_edit(s->save_state, 1);
    mm_movie_undo_clear(s->undo);
    return 1;
}

/* A zero return skips frame-sound publication but still redraws the view. */
static int movie_press_tool(MMMovieViewState *view, MMMoviePressRequest *request, const MMMoviePressServices *s)
{
    const long tool = view->tool;
    int status;
    switch (tool)
    {
    case MM_MOVIE_TOOL_SOUNDER:
    case MM_MOVIE_TOOL_LOOPER:
    case MM_MOVIE_TOOL_MATCHER:
    {
        MMMovieSoundPlacement sound = {0};
        if (view->tool_tag.sid == MM_MOVIE_VIEW_NO_TOOL_TAG)
            break;
        sound.actor = request->actor != NULL;
        sound.cel = tool == MM_MOVIE_TOOL_MATCHER;
        if (!sound.actor && sound.cel)
        {
            PRESS_TRY(BAD_SCENE_SOUND);
            break;
        }
        sound.tag = &view->tool_tag;
        sound.loop = tool == MM_MOVIE_TOOL_LOOPER;
        sound.queue = (request->modifiers & MM_RECORD_GESTURE_COMMAND) != 0;
        sound.volume = MM_MOVIE_SOUND_DEFAULT_VOLUME;
        sound.style = MM_MOVIE_SOUND_DEFAULT_STYLE;
        status = s->with_edit(s->context, mm_movie_edit_place_sound, &sound);
        if (status < 0)
            return status;
        break;
    }

    case MM_MOVIE_TOOL_LISTENER:
    case MM_MOVIE_TOOL_ACTION:
        status = mm_movie_view_handoff_tracking(s->tracking);
        if (status < 0)
            return status;
        if (request->actor)
            PRESS_TRY(ACTOR_CLICKED);
        if (tool == MM_MOVIE_TOOL_LISTENER)
            PRESS_TRY(OPEN_LISTENER);
        else if (request->actor)
        {
            PRESS_TRY(SELECT_ACTOR);
            PRESS_TRY(READ_TEMPLATE);
            view->tool_template = request->actor_template;
            PRESS_TRY(OPEN_ACTION);
        }
        break;

    case MM_MOVIE_TOOL_SELECT_ACTOR:
        PRESS_TRY(UI_SOUND);
        break;

    case MM_MOVIE_TOOL_DELETE_SCENE:
        PRESS_TRY(REMOVE_SCENE);
        if (status)
        {
            PRESS_TRY(UPDATE_ROLL_CALL);
            PRESS_TRY(SCENE_REMOVED);
            PRESS_TRY(INVALIDATE_BARS);
            PRESS_TRY(UI_SOUND);
        }
        break;

    case MM_MOVIE_TOOL_DELETE_ACTOR:
        if (request->actor)
        {
            PRESS_TRY(REMOVE_ACTOR);
            PRESS_TRY(UI_SOUND);
        }
        break;

    case MM_MOVIE_TOOL_CHOP_SCENE:
    case MM_MOVIE_TOOL_CHOP_SCENE_BACK:
        request->backwards = tool == MM_MOVIE_TOOL_CHOP_SCENE_BACK;
        PRESS_TRY(CHOP_SCENE);
        if (status)
        {
            PRESS_TRY(INVALIDATE_BARS);
            PRESS_TRY(UI_SOUND);
        }
        break;

    case MM_MOVIE_TOOL_CUT_OBJECT:
    case MM_MOVIE_TOOL_COPY_OBJECT:
    case MM_MOVIE_TOOL_COPY_ROUTE:
    case MM_MOVIE_TOOL_PASTE_OBJECT:
        switch (tool)
        {
        case MM_MOVIE_TOOL_CUT_OBJECT: request->clipboard = MM_MOVIE_CLIP_CUT; break;
        case MM_MOVIE_TOOL_COPY_OBJECT: request->clipboard = MM_MOVIE_CLIP_COPY; break;
        case MM_MOVIE_TOOL_COPY_ROUTE: request->clipboard = MM_MOVIE_CLIP_ROUTE; break;
        default: request->clipboard = MM_MOVIE_CLIP_PASTE; break;
        }
        request->paste_hit = tool == MM_MOVIE_TOOL_PASTE_OBJECT && request->actor != NULL;
        PRESS_TRY(CLIPBOARD);
        break;

    case MM_MOVIE_TOOL_TEXT_STORY:
    case MM_MOVIE_TOOL_TEXT_CREDIT:
    case MM_MOVIE_TOOL_TEXT_COLOR:
    case MM_MOVIE_TOOL_TEXT_BACKGROUND:
    case MM_MOVIE_TOOL_TEXT_MOVE:
    case MM_MOVIE_TOOL_TEXT_FONT:
    case MM_MOVIE_TOOL_TEXT_SIZE:
    case MM_MOVIE_TOOL_TEXT_STYLE:
        PRESS_TRY(DESELECT_TEXT);
        break;

    case MM_MOVIE_TOOL_PLACE:
        view->mouse_down_seen = 1;
        break;

    case MM_MOVIE_TOOL_SOONER_LATER:
        if (!request->actor || view->mouse_down_seen)
            return 0;
        PRESS_TRY(FREEZE_TIME);
        PRESS_TRY(HIGHLIGHT_ACTOR);
        view->mouse_down_seen = 1;
        PRESS_TRY(UI_SOUND);
        break;

    case MM_MOVIE_TOOL_COMPOSE:
    case MM_MOVIE_TOOL_ROTATE_X:
    case MM_MOVIE_TOOL_ROTATE_Y:
    case MM_MOVIE_TOOL_ROTATE_Z:
    case MM_MOVIE_TOOL_RESIZE:
    case MM_MOVIE_TOOL_SQUASH_STRETCH:
        if (request->actor)
        {
            PRESS_TRY(HIDE_CURSOR);
            request->transform = view->tool != MM_MOVIE_TOOL_COMPOSE;
            PRESS_TRY(CAPTURE_DRAG_UNDO);
            if (view->tool == MM_MOVIE_TOOL_RESIZE || view->tool == MM_MOVIE_TOOL_SQUASH_STRETCH)
                view->drag.size_direction = 0;
            else
            {
                request->with_modifiers = 1;
                PRESS_TRY(UI_SOUND);
            }
        }
        break;

    case MM_MOVIE_TOOL_NORMALIZE_ROTATION:
    case MM_MOVIE_TOOL_NORMALIZE_SIZE:
        if (request->actor)
        {
            PRESS_TRY(UI_SOUND);
            if (tool == MM_MOVIE_TOOL_NORMALIZE_ROTATION)
                PRESS_TRY(NORMALIZE_ROTATION);
            else
                PRESS_TRY(NORMALIZE_SIZE);
        }
        break;

    case MM_MOVIE_TOOL_RECORD_SAME_ACTION:
        if (request->actor)
        {
            PRESS_TRY(READ_TEMPLATE);
            view->tool_template = request->actor_template;
            PRESS_TRY(START_RECORDING);
            if (status)
                PRESS_TRY(UI_SOUND);
        }
        break;

    case MM_MOVIE_TOOL_COSTUME:
        if (request->actor)
            PRESS_TRY(COSTUME);
        break;

    case MM_MOVIE_TOOL_ACTOR_EASEL:
        if (request->actor)
        {
            PRESS_TRY(ACTOR_CLICKED);
            PRESS_TRY(ACTOR_EASEL);
            if (status)
            {
                status = s->with_edit(s->context, accept_actor_easel, NULL);
                if (status < 0)
                    return status;
            }
        }
        break;

    case MM_MOVIE_TOOL_DEFAULT:
        break;

    default:
        PRESS_TRY(UNKNOWN);
        break;
    }
    return 1;
}

int mm_movie_view_mouse_down(MMMovieViewState *view, const MMMoviePressInput *input, const MMMoviePressServices *s)
{
    MMMoviePressRequest press = {0};
    MMMoviePressRequest *request = &press;
    int status = s->tracking->call(s->tracking->context, MM_MOVIE_TRACK_SLOW_KEYS);
    if (status < 0)
        return status;
    PRESS_TRY(RESET_SELECTION);
    PRESS_TRY(IS_PLAYING);
    if (status)
        return 0;
    PRESS_TRY(HAS_SCENE);
    if (!status)
        return 0;
    request->modifiers = input->modifiers;
    if (!view->text_mode && view->tool != MM_MOVIE_TOOL_PLACE &&
        view->tool != MM_MOVIE_TOOL_CHOP_SCENE && view->tool != MM_MOVIE_TOOL_CHOP_SCENE_BACK)
    {
        request->pointer.x = input->x;
        request->pointer.y = input->y;
        request->pointer.tool = mm_movie_view_actor_pointer_tool(view->tool);
        request->pointer.shift = (input->modifiers & MM_RECORD_GESTURE_SHIFT) != 0;
        PRESS_TRY(PICK_ACTOR);
    }
    mm_movie_view_anchor_pointer(view, input->x, input->y);
    PRESS_TRY(REMEMBER_POINTER);
    status = movie_press_tool(view, request, s);
    if (status < 0)
        return status;
    if (status)
    {
        PRESS_TRY(SOUNDS_ENABLED);
        if (status)
            PRESS_TRY(PLAY_SOUND);
        else
            PRESS_TRY(CLEAR_SOUND);
        view->mouse_down_seen = 1;
    }
    return PRESS_CALL(MARK_VIEWS);
}

#undef PRESS_TRY
#undef PRESS_CALL

void mm_movie_view_anchor_pointer(MMMovieViewState *view, MMI32 x, MMI32 y)
{
    view->pointer.x = x;
    view->pointer.y = y;
    view->pointer.depth = 0;
}

void mm_movie_view_center_pointer(MMMovieViewState *view)
{
    mm_movie_view_anchor_pointer(view, (MMI32)(view->width / 2), (MMI32)(view->height / 2));
}

int mm_movie_view_adjust_pointer(MMMovieViewState *view, MMI32 x, MMI32 y, const MMPixelRect *bounds)
{
    const int inset = 50;
    if (x >= mm_fixed_add(bounds->left, inset) && x < mm_fixed_sub(bounds->right, inset) &&
        y >= mm_fixed_add(bounds->top, inset) && y < mm_fixed_sub(bounds->bottom, inset))
    {
        mm_movie_view_anchor_pointer(view, x, y);
        return 0;
    }
    mm_movie_view_center_pointer(view);
    return 1;
}

int mm_movie_view_record_template_matches(const MMMovieViewState *view, const MMTemplateOwner *actor_template)
{
    const MMTemplateOwner *tool_template = view->tool_template;
    return actor_template == tool_template ||
        (tool_template && actor_template && mm_template_owner_has_flag(tool_template, MM_TEMPLATE_TEXT) &&
         mm_template_owner_has_flag(actor_template, MM_TEMPLATE_TEXT));
}

#define DRAG_CALL(operation) s->call(s->context, MM_MOVIE_DRAG_##operation, request)
#define DRAG_TRY(operation) do { status = DRAG_CALL(operation); if (status < 0) return status; } while (0)

static int movie_drag_transform(long tool)
{
    switch (tool)
    {
    case MM_MOVIE_TOOL_COMPOSE: return MM_MOVIE_DRAG_COMPOSE;
    case MM_MOVIE_TOOL_ROTATE_X: return MM_MOVIE_DRAG_ROTATE_X;
    case MM_MOVIE_TOOL_ROTATE_Y: return MM_MOVIE_DRAG_ROTATE_Y;
    case MM_MOVIE_TOOL_ROTATE_Z: return MM_MOVIE_DRAG_ROTATE_Z;
    case MM_MOVIE_TOOL_RESIZE: return MM_MOVIE_DRAG_RESIZE;
    case MM_MOVIE_TOOL_SQUASH_STRETCH: return MM_MOVIE_DRAG_SQUASH;
    default: return -1;
    }
}

static int movie_drag_tool(MMMovieViewState *view, MMMovieDragRequest *request, const MMMovieDragServices *s)
{
    const int transform = movie_drag_transform(view->tool);
    int status, result;
    if (transform >= 0)
    {
        request->sample.tool = transform;
        DRAG_TRY(TRANSFORM);
        return 1;
    }
    switch (view->tool)
    {
    case MM_MOVIE_TOOL_PLACE:
        DRAG_TRY(PLACE_ACTOR);
        if (status)
        {
            DRAG_TRY(WORLD_DIRTY);
            DRAG_TRY(MARK_VIEWS);
            DRAG_TRY(CAMERA);
            mm_background_reuse_place(request->camera);
        }
        DRAG_TRY(ADJUST_POINTER);
        break;

    case MM_MOVIE_TOOL_RECORD_SAME_ACTION:
        DRAG_TRY(CLOCK);
        if (!mm_movie_view_record_template_matches(view, request->actor->runtime.template_object))
            break;
        DRAG_TRY(RECORD);
        result = status;
        if (result == MM_RECORD_GESTURE_FRAME || result == MM_RECORD_GESTURE_POINT)
        {
            DRAG_TRY(UPDATE_SCROLLBARS);
            if (result == MM_RECORD_GESTURE_POINT)
                DRAG_TRY(ADJUST_POINTER);
        }
        if (result == MM_RECORD_GESTURE_CANCELLED)
            DRAG_TRY(RECORD_CANCELLED);
        if (result != MM_RECORD_GESTURE_IDLE)
            DRAG_TRY(MARK_VIEWS);
        break;

    case MM_MOVIE_TOOL_DEFAULT:
    case MM_MOVIE_TOOL_SELECT_ACTOR:
    case MM_MOVIE_TOOL_DELETE_SCENE:
    case MM_MOVIE_TOOL_DELETE_ACTOR:
    case MM_MOVIE_TOOL_CHOP_SCENE:
    case MM_MOVIE_TOOL_CHOP_SCENE_BACK:
    case MM_MOVIE_TOOL_CUT_OBJECT:
    case MM_MOVIE_TOOL_COPY_OBJECT:
    case MM_MOVIE_TOOL_PASTE_OBJECT:
    case MM_MOVIE_TOOL_COPY_ROUTE:
    case MM_MOVIE_TOOL_TEXT_COLOR:
    case MM_MOVIE_TOOL_TEXT_BACKGROUND:
    case MM_MOVIE_TOOL_TEXT_MOVE:
    case MM_MOVIE_TOOL_TEXT_FONT:
    case MM_MOVIE_TOOL_TEXT_SIZE:
    case MM_MOVIE_TOOL_TEXT_STORY:
    case MM_MOVIE_TOOL_TEXT_CREDIT:
    case MM_MOVIE_TOOL_TEXT_STYLE:
    case MM_MOVIE_TOOL_ACTOR_EASEL:
    case MM_MOVIE_TOOL_SOUNDER:
    case MM_MOVIE_TOOL_LOOPER:
    case MM_MOVIE_TOOL_MATCHER:
    case MM_MOVIE_TOOL_SOONER_LATER:
    case MM_MOVIE_TOOL_NORMALIZE_ROTATION:
    case MM_MOVIE_TOOL_NORMALIZE_SIZE:
    case MM_MOVIE_TOOL_COSTUME:
        break;

    default:
        DRAG_TRY(UNKNOWN);
        break;
    }
    return 1;
}

int mm_movie_view_mouse_drag(MMMovieViewState *view, const MMMovieDragInput *input, const MMMovieDragServices *s)
{
    MMMovieDragRequest drag = {0};
    MMMovieDragRequest *request = &drag;
    const MMActorMotionServices motion = mm_actor_track_motion_services();
    MMActorPoint actor_position;
    int status;

    DRAG_TRY(IS_PLAYING);
    if (status)
        return 0;
    DRAG_TRY(IS_MINIMIZED);
    if (status)
        return 0;
    DRAG_TRY(HAS_SCENE);
    if (!status)
        return 0;
    request->pointer.x = input->x;
    request->pointer.y = input->y;
    if (view->selection.target || view->selection.cancelled)
    {
        request->pointer.tool = mm_movie_view_actor_pointer_tool(view->tool);
        DRAG_TRY(RESOLVE_SELECTION);
        if (status)
            return 0;
    }
    DRAG_TRY(SELECTED_ACTOR);
    if (!request->actor)
        return 0;

    request->sample.mouse = mm_actor_mouse_delta(input->x, input->y, view->pointer.x, view->pointer.y,
                                                view->pointer.depth);
    if (s->keyboard_depth)
    {
        DRAG_TRY(CLOCK);
        DRAG_TRY(DEPTH_KEYS);
        request->sample.mouse.dzr = mm_actor_mouse_key_depth(request->sample.mouse.dzr,
            request->tick - view->pointer.last_sample, request->up, request->down);
        if ((request->up || request->down) && view->tool == MM_MOVIE_TOOL_RECORD_SAME_ACTION)
            mm_actor_record_gesture_filter_axes(&view->recording, request->actor->runtime.recording.recording,
                                                &request->sample.mouse);
        view->pointer.depth = request->sample.mouse.dzr;
        DRAG_TRY(CLOCK);
        view->pointer.last_sample = request->tick;
    }

    DRAG_TRY(CAMERA);
    request->sample.world = request->sample.mouse;
    mm_actor_mouse_to_world(&request->sample.world, &view->pointer.axes, &request->camera->mouse,
                            view->tool == MM_MOVIE_TOOL_RECORD_SAME_ACTION);
    mm_actor_world_position(&request->actor->runtime.state, request->actor->track.route, &actor_position, &motion);
    mm_actor_scale_drag_depth(&request->sample.world, actor_position.dzr, request->camera->position.dzr);
    request->modifiers = input->modifiers;
    request->sample.command = (input->press_modifiers & MM_RECORD_GESTURE_COMMAND) != 0;
    request->sample.shift = (input->press_modifiers & MM_RECORD_GESTURE_SHIFT) != 0;
    request->sample.ground = view->respect_ground;
    return movie_drag_tool(view, request, s);
}

#undef DRAG_TRY
#undef DRAG_CALL

#define UP_CALL(operation) s->call(s->context, MM_MOVIE_MOUSE_UP_##operation, request)
#define UP_TRY(operation) do { status = UP_CALL(operation); if (status < 0) return status; } while (0)

static int movie_release_tool(MMMovieViewState *view, MMMovieMouseUpRequest *request, int toggled,
                              const MMMovieMouseUpServices *s)
{
    int status;
    switch (view->tool)
    {
    case MM_MOVIE_TOOL_PLACE:
        if (!view->mouse_down_seen)
            return 0;
        request->actor = view->placement.actor;
        UP_TRY(SET_COMPOSE);
        UP_TRY(ANNOUNCE_COMPOSE);
        UP_TRY(FINISH_PLACEMENT);
        if (status)
        {
            UP_TRY(WARP_ACTOR);
            UP_TRY(SHOW_CURSOR);
            UP_TRY(ACTOR_PLACED);
        }
        else
        {
            UP_TRY(WARP_CENTER);
            UP_TRY(SHOW_CURSOR);
        }
        break;

    case MM_MOVIE_TOOL_COMPOSE:
    case MM_MOVIE_TOOL_ROTATE_X:
    case MM_MOVIE_TOOL_ROTATE_Y:
    case MM_MOVIE_TOOL_ROTATE_Z:
    case MM_MOVIE_TOOL_RESIZE:
    case MM_MOVIE_TOOL_SQUASH_STRETCH:
        if (request->actor)
        {
            if (!toggled)
                UP_TRY(WARP_ACTOR);
            UP_TRY(SHOW_CURSOR);
        }
        break;

    case MM_MOVIE_TOOL_RECORD_SAME_ACTION:
        if (request->actor)
        {
            UP_TRY(READ_TEMPLATE);
            if (!mm_movie_view_record_template_matches(view, request->actor_template))
                break;
            if (request->actor == view->recording.actor)
                UP_TRY(COMMIT_RECORDING);
            UP_TRY(INVALIDATE_BARS);
            UP_TRY(WARP_ACTOR);
            UP_TRY(SHOW_CURSOR);
        }
        UP_TRY(RECORDING_STOPPED);
        break;

    case MM_MOVIE_TOOL_SOONER_LATER:
        if (request->actor)
        {
            UP_TRY(CAPTURE_TIMING_UNDO);
            UP_TRY(WORLD_DIRTY);
            UP_TRY(MARK_VIEWS);
            UP_TRY(START_SOONER_LATER);
        }
        break;

    case MM_MOVIE_TOOL_DEFAULT:
    case MM_MOVIE_TOOL_SELECT_ACTOR:
    case MM_MOVIE_TOOL_NORMALIZE_ROTATION:
    case MM_MOVIE_TOOL_NORMALIZE_SIZE:
    case MM_MOVIE_TOOL_COSTUME:
    case MM_MOVIE_TOOL_DELETE_SCENE:
    case MM_MOVIE_TOOL_DELETE_ACTOR:
    case MM_MOVIE_TOOL_CHOP_SCENE:
    case MM_MOVIE_TOOL_CHOP_SCENE_BACK:
    case MM_MOVIE_TOOL_CUT_OBJECT:
    case MM_MOVIE_TOOL_COPY_OBJECT:
    case MM_MOVIE_TOOL_PASTE_OBJECT:
    case MM_MOVIE_TOOL_COPY_ROUTE:
    case MM_MOVIE_TOOL_TEXT_COLOR:
    case MM_MOVIE_TOOL_TEXT_BACKGROUND:
    case MM_MOVIE_TOOL_TEXT_MOVE:
    case MM_MOVIE_TOOL_TEXT_FONT:
    case MM_MOVIE_TOOL_TEXT_SIZE:
    case MM_MOVIE_TOOL_TEXT_STYLE:
    case MM_MOVIE_TOOL_ACTOR_EASEL:
    case MM_MOVIE_TOOL_TEXT_STORY:
    case MM_MOVIE_TOOL_TEXT_CREDIT:
    case MM_MOVIE_TOOL_SOUNDER:
    case MM_MOVIE_TOOL_LOOPER:
    case MM_MOVIE_TOOL_MATCHER:
        break;

    default:
        UP_TRY(UNKNOWN);
        break;
    }
    return 1;
}

static int movie_release(MMMovieViewState *view, MMMovieMouseUpRequest *request, const MMMovieMouseUpServices *s)
{
    int status, toggled = 0;
    if (view->selection.target || view->selection.cancelled)
    {
        UP_TRY(RESOLVE_SELECTION);
        toggled = status;
    }

    UP_TRY(CLEAR_MODIFIERS);
    if (view->tool != MM_MOVIE_TOOL_PLACE || view->mouse_down_seen)
    {
        status = s->tracking->call(s->tracking->context, MM_MOVIE_TRACK_RESTORE_KEYS);
        if (status < 0)
            return status;
    }

    if (view->pause_until_click)
    {
        UP_TRY(RESUME_PLAYBACK);
        return 1;
    }

    UP_TRY(IS_PLAYING);
    if (status)
        return 1;
    UP_TRY(STOP_UI_SOUND);
    UP_TRY(READ_SCENE);
    if (!request->scene)
        return 1;
    UP_TRY(SELECTED_ACTOR);
    if (request->actor && view->tool != MM_MOVIE_TOOL_PLACE)
        UP_TRY(ACTOR_CLICKED);
    return movie_release_tool(view, request, toggled, s);
}

int mm_movie_view_mouse_up(MMMovieViewState *view, MMI32 x, MMI32 y, const MMMovieMouseUpServices *s)
{
    MMMovieMouseUpRequest release = {0};
    MMMovieMouseUpRequest *request = &release;
    int status;
    request->x = x;
    request->y = y;
    status = movie_release(view, request, s);
    if (status <= 0 || !view->recording.previous.track.events)
        return status;

    /* A recording that could not commit may still own a rollback snapshot.
     * Resolve its actor again in the live scene before releasing capture. */
    UP_TRY(READ_SCENE);
    request->actor = NULL;
    if (request->scene && request->scene == view->recording.scene)
    {
        request->actor_id = view->recording.actor_id;
        UP_TRY(FIND_ACTOR);
    }
    UP_TRY(CANCEL_RECORDING);
    UP_TRY(RECORDING_STOPPED);
    UP_TRY(SHOW_CURSOR);
    return 1;
}

#undef UP_TRY
#undef UP_CALL

int mm_movie_view_key(const MMMovieViewState *view, MMI32 key, unsigned modifiers, const MMMovieKeyServices *s)
{
    const int group_number = key >= '1' && key <= '9';
    MMSceneSelectionServices selection;
    unsigned char tag;
    void *actor;
    int status;
    if (key != MM_MOVIE_KEY_ESCAPE &&
        (view->text_mode || !(modifiers & MM_MOVIE_KEY_COMMAND) || (key != 'A' && key != 'G' && !group_number)))
        return 0;

    status = s->selection(s->context, &selection);
    if (status <= 0)
        return status < 0 ? status : 1;

    switch (key)
    {
    case MM_MOVIE_KEY_ESCAPE:
        mm_scene_select_actor(NULL, &selection);
        break;
    case 'A':
        if (!mm_scene_selection_all(&selection))
            return 1;
        break;
    case 'G':
        mm_scene_selection_edit_tags((modifiers & MM_MOVIE_KEY_SHIFT) != 0, &selection, s->tag_edits);
        return 1;
    default:
        tag = (unsigned char)key;
        if (!mm_scene_selection_tag(&tag, 1, 0, &selection))
            return 1;
        actor = mm_scene_selection_at(0, &selection);
        if (!actor)
            return 1;
        status = s->warp_to_actor(s->context, actor);
        if (status < 0)
            return status;
        break;
    }
    status = s->mark_world(s->context);
    return status < 0 ? status : 1;
}

static void changed(int bars, const MMMovieEditServices *s)
{
    mm_movie_save_mark_edit(s->save_state, 1);
    s->invalidate(s->context, bars);
}
static int choose_actor(MMI32 id, const MMSceneContentServices *scene, const MMMovieEditServices *s)
{
    const MMActorOwnerServices *actors = &scene->actors;
    void *actor, *view = s->first_view(s->context);
    MMRollCallActor row;
    MMTag tag;
    if (!view)
        return 0;
    actor = mm_scene_actor_find(id, scene);
    if (actor)
    {
        if (!s->actor_visible(actor))
        {
            MMActorOwner *owner = actors->owner(actors->context, actor);
            const MMActorStageEditServices stage = scene->stage(actor);
            MMActorTrackEdit entrance;
            if (!mm_actor_stage_track_begin(owner, 1, &stage, actors, &entrance))
                return 0;
            mm_scene_select_actor(actor, &scene->selection);
            s->place_actor(view, 0, &entrance);
        }
        mm_scene_select_actor(actor, &scene->selection);
        s->invalidate(s->context, 0);
        return 1;
    }
    if (mm_movie_rollcall_find(&s->rollcall.data->actors, id, &row) == -1)
        return 0;
    tag = mm_movie_rollcall_tag(&row);
    actor = s->new_actor(s->context, &tag);
    if (!actor)
        return 0;
    scene->set_actor_id(scene->context, actor, id);
    if (!mm_scene_actor_add_onstage(actor, scene))
    {
        actors->release(actors->context, actor);
        return 0;
    }
    s->place_actor(view, 0, NULL);
    actors->release(actors->context, actor);
    return 1;
}
static int cache(const MMTag *tag, int background, const MMMovieEditServices *s)
{
    int result;
    s->long_op(s->context, 1);
    result = s->cache_tag(s->context, tag, background);
    s->long_op(s->context, 0);
    return result;
}
static int insert_actor(const MMTag *tag, const MMSceneContentServices *scene, const MMMovieEditServices *s)
{
    const MMActorOwnerServices *actors = &scene->actors;
    void *actor;
    if (!cache(tag, 0, s))
        return 0;
    actor = s->new_actor(s->context, tag);
    if (!actor)
        return 0;
    if (!mm_scene_actor_add_onstage(actor, scene))
    {
        actors->release(actors->context, actor);
        return 0;
    }
    actors->release(actors->context, actor);
    changed(1, s);
    return 1;
}
static MMActorTransactionServices actor_transaction(void *actor, const MMActorOwnerServices *actors,
                                                    const MMMovieEditServices *s)
{
    MMActorTransactionServices transaction;
    transaction.actors = *actors;
    transaction.undo = s->actor_undo(actor);
    return transaction;
}
static int stage_actor(MMI32 id, const MMSceneContentServices *scene, const MMMovieEditServices *s)
{
    void *actor;
    MMActorStageEditServices stage;
    MMActorTransactionServices transaction;
    if (id == -1)
        actor = scene->selection.owner->selected_actor;
    else
    {
        actor = mm_scene_actor_find(id, scene);
        mm_scene_select_actor(actor, &scene->selection);
    }
    if (!actor)
    {
        s->diagnostic(s->context, MM_MOVIE_EDIT_NO_ACTOR);
        return 0;
    }
    stage = scene->stage(actor);
    transaction = actor_transaction(actor, &scene->actors, s);
    if (!mm_actor_transaction_stage(actor, 1, &stage, &transaction))
        return 0;
    changed(0, s);
    return 1;
}

MMI32 mm_movie_actor_command_in_scene(const MMMovieActorRequest *request, const MMSceneContentServices *scene,
                                     const MMMovieEditServices *s)
{
    void *actor = scene->selection.owner->selected_actor;
    switch (request->command)
    {
    case MM_MOVIE_ACTOR_SELECTED:
        return actor ? scene->actor_id(scene->context, actor) : -1;
    case MM_MOVIE_ACTOR_CHOOSE:
        return choose_actor(request->id, scene, s);
    case MM_MOVIE_ACTOR_INSERT:
        return insert_actor(request->tag, scene, s);
    case MM_MOVIE_ACTOR_STAGE:
        return stage_actor(request->id, scene, s);
    case MM_MOVIE_ACTOR_REMOVE:
        if (!actor || !mm_scene_actor_remove_undo(scene->actor_id(scene->context, actor), scene))
            return 0;
        changed(1, s);
        s->actor_nuked(s->context);
        return 1;
    }
    return 0;
}

typedef struct MovieActorEdit
{
    const MMMovieActorRequest *request;
    const MMMovieEditServices *services;
    MMI32 result;
} MovieActorEdit;

static int actor_command_in_scene(void *p, const MMMovieSceneServices *scenes)
{
    MovieActorEdit *edit = p;
    MMSceneContentServices content;
    void *scene = scenes->state->open;
    if (!scene)
        return 0;
    scenes->bind_content(scene, &content);
    edit->result = mm_movie_actor_command_in_scene(edit->request, &content, edit->services);
    return 1;
}

MMI32 mm_movie_actor_command(const MMMovieActorRequest *request, const MMMovieEditServices *s)
{
    MovieActorEdit edit;
    int status;
    edit.request = request;
    edit.services = s;
    status = s->with_scenes(s->context, actor_command_in_scene, &edit);
    if (status > 0)
        return edit.result;
    if (status < 0)
        return status;
    return request->command == MM_MOVIE_ACTOR_SELECTED ? -1 : 0;
}

static int edit_time(void *actor, MMI32 current, MMI32 target, int relative,
                     const MMActorOwnerServices *actors, const MMMovieEditServices *s)
{
    MMActorUndoState *undo;
    MMActorTransformEditServices transform;
    MMActorOwner *owner;
    if (relative)
        target = mm_fixed_add(current, target);
    owner = actors->owner(actors->context, actor);
    transform = s->transform(actor);
    if (!mm_actor_owner_shift_time(owner, mm_fixed_sub(target, current), &transform))
        return 0;
    undo = s->last_actor_undo(s->context);
    if (undo && undo->sooner_later)
        undo->last_frame = target;
    changed(0, s);
    return 1;
}

static int transform_actor(void *actor, int kind, const MMMovieEditRequest *input,
                           const MMActorOwnerServices *actors, const MMMovieEditServices *s)
{
    MMActorStretch stretch;
    MMActorOwner *owner;
    MMActorTransformEditServices edit;
    int applied;
    if (kind == MM_MOVIE_EDIT_SQUASH && input->factor == 0)
        return 1;
    if (!actor)
        return 0;
    owner = actors->owner(actors->context, actor);
    edit = s->transform(actor);
    switch (kind)
    {
    case MM_MOVIE_EDIT_ROTATE:
        applied = mm_actor_owner_rotate(owner, input->rotation, input->forward, 0, &edit);
        break;
    case MM_MOVIE_EDIT_SQUASH:
        stretch.rScaleX = stretch.rScaleZ = input->factor;
        stretch.rScaleY = mm_fixed_div(65536L, input->factor);
        applied = mm_actor_owner_pull(owner, &stretch, &edit);
        break;
    default:
        applied = mm_actor_owner_scale(owner, input->factor, &edit);
        break;
    }
    if (applied)
        changed(kind == MM_MOVIE_EDIT_SCALE, s);
    return applied;
}

typedef struct MovieSoundAccess
{
    const void *request;
    const MMMovieEditServices *services;
} MovieSoundAccess;

static int query_sound_in_scene(void *context, const MMMovieSceneServices *scenes)
{
    const MovieSoundAccess *access = context;
    const MMMovieSoundQueryRequest *request = access->request;
    const MMMovieSoundTarget *target = request->target;
    if (target->actor)
    {
        MMSceneContentServices content;
        const MMActorOwner *owner;
        MMActorState state;
        const MMActorMotionServices motion = mm_actor_track_motion_services();
        MMActorSoundEditServices edit;
        scenes->bind_content(target->scene, &content);
        owner = content.actors.owner(content.actors.context, target->actor);
        state = owner->runtime.state;
        edit = access->services->actor_sound(target->actor);
        return mm_actor_sound_query(&state, &owner->sounds, owner->track.events, request->style,
                                    request->motion_match, request->output, &motion, &edit);
    }
    else
    {
        MMSceneEditServices edit;
        scenes->bind_edit(target->scene, &edit);
        return mm_scene_sound_query(request->style, request->output, &edit.sound);
    }
}

int mm_movie_edit_query_sound(const void *context, const MMMovieEditServices *s)
{
    const MMMovieSoundQueryRequest *request = context;
    MovieSoundAccess access;
    if (!request->target->scene)
        return 0;
    access.request = request;
    access.services = s;
    return s->with_scenes(s->context, query_sound_in_scene, &access);
}

static int edit_listener_in_scene(void *context, const MMMovieSceneServices *scenes)
{
    const MovieSoundAccess *access = context;
    const MMMovieSoundLevelRequest *request = access->request;
    const MMMovieSoundTarget *target = request->target;
    if (target->actor)
    {
        MMSceneContentServices content;
        MMActorOwner *owner;
        MMActorSoundEditServices edit;
        scenes->bind_content(target->scene, &content);
        owner = content.actors.owner(content.actors.context, target->actor);
        edit = access->services->actor_sound(target->actor);
        return mm_actor_transaction_sound_levels(owner, request->changes, request->count, &edit, content.actors.tags);
    }
    else
    {
        MMSceneEditServices edit;
        scenes->bind_edit(target->scene, &edit);
        return mm_scene_sound_apply_levels(request->changes, request->count, &edit.sound);
    }
}

int mm_movie_edit_listener(const void *context, const MMMovieEditServices *s)
{
    const MMMovieSoundLevelRequest *request = context;
    const MMSoundLevelEdit *changes = request->changes;
    const MMU32 count = request->count;
    MovieSoundAccess access;
    MMU32 i;
    int applied;
    if (!request->target->scene || !s->undo || (count && !changes))
        return 0;
    for (i = 0; i < count; ++i)
    {
        const MMSoundLevelEdit *change = &changes[i];
        if (!change->remove && (change->volume < 0 || change->volume > 65536L))
            return 0;
        if (request->target->actor && change->style != MM_SOUND_STYLE_SPEECH && change->style != MM_SOUND_STYLE_EFFECT)
            return 0;
    }
    if (count)
    {
        access.request = request;
        access.services = s;
        applied = s->with_scenes(s->context, edit_listener_in_scene, &access);
        if (applied <= 0)
            return applied;
    }
    mm_movie_undo_clear(s->undo);
    return 1;
}

typedef struct MovieSelectedActorEdit
{
    const MMMovieEditServices *services;
    const MMMovieEditRequest *input;
    int kind, relative;
} MovieSelectedActorEdit;

static int selected_actor_edit_in_scene(void *context, const MMMovieSceneServices *scenes)
{
    const MovieSelectedActorEdit *request = context;
    const MMMovieEditServices *s = request->services;
    const MMMovieEditRequest *input = request->input;
    const int kind = request->kind;
    void *scene = scenes->state->open, *actor;
    MMSceneContentServices content;
    if (!scene)
        return 0;
    scenes->bind_content(scene, &content);
    actor = content.selection.owner->selected_actor;
    if (kind == MM_MOVIE_EDIT_ROTATE || kind == MM_MOVIE_EDIT_SCALE || kind == MM_MOVIE_EDIT_SQUASH)
        return transform_actor(actor, kind, input, &content.actors, s);
    if (!actor)
        return 0;
    switch (kind)
    {
    case MM_MOVIE_EDIT_TIME:
        return edit_time(actor, content.events.owner->data.currentFrame, input->frame, request->relative,
                         &content.actors, s);
    case MM_MOVIE_EDIT_COSTUME:
    {
        const MMActorTransactionServices transaction = actor_transaction(actor, &content.actors, s);
        const MMActorCostumeEditServices edit = s->costume(actor);
        const MMActorSubrouteEditServices replay = s->subroute(actor);
        MMActorCostumeChange change = {0};
        if (input->tag)
            change.tag = *input->tag;
        change.body_set = input->part;
        change.costume = input->costume;
        change.custom = input->custom;
        if (!mm_actor_transaction_costume(actor, &change, &edit, &replay, &transaction))
            return 0;
        changed(0, s);
        return 1;
    }
    case MM_MOVIE_EDIT_ACTOR_SOUND:
    {
        const MMActorTransactionServices transaction = actor_transaction(actor, &content.actors, s);
        const MMActorSoundEditServices edit = s->actor_sound(actor);
        return mm_actor_transaction_sound(actor, input->tag, input->loop, input->queue, input->cel != 0,
                                          input->volume, input->style, s->sound_external_child,
                                          &edit, &transaction);
    }
    default:
        return 0;
    }
}

int mm_movie_edit_actor(int kind, const MMMovieEditRequest *input, const MMMovieEditServices *s)
{
    MovieSelectedActorEdit request;
    request.services = s;
    request.input = input;
    request.kind = kind;
    request.relative = 0;
    return s->with_scenes(s->context, selected_actor_edit_in_scene, &request);
}

int mm_movie_step_actor_time(MMI32 frames, const MMMovieEditServices *s)
{
    MMMovieEditRequest input = {0};
    MovieSelectedActorEdit request;
    input.frame = frames;
    request.services = s;
    request.input = &input;
    request.kind = MM_MOVIE_EDIT_TIME;
    request.relative = 1;
    return s->with_scenes(s->context, selected_actor_edit_in_scene, &request);
}

static void drag_compose(MMMovieActorDrag *drag, const MMMovieActorDragInput *input,
                         const MMMovieActorDragServices *s)
{
    MMActorGroupTransform edit = {0};
    int moved;
    edit.kind = input->command ? MM_ACTOR_GROUP_TWEAK : MM_ACTOR_GROUP_MOVE;
    edit.delta = input->world;
    if (input->ground)
        edit.move_flags |= MM_MOVE_GROUND;
    if (!input->command && input->shift)
        edit.move_flags |= MM_MOVE_SUBROUTE;
    if (input->command)
        s->adjust_cursor(s->view);
    moved = mm_actor_group_transform(&edit, s->selection, s->actors);
    if (moved)
    {
        mm_actor_drag_undo_commit(&drag->undo, 0, s->undo);
        if (!input->command)
        {
            s->adjust_cursor(s->view);
            s->world_dirty(s->view);
        }
    }
    if (input->command || moved)
        s->mark_views(s->view);
}

void mm_movie_actor_drag_sample(MMMovieActorDrag *drag, const MMMovieActorDragInput *input,
                                const MMMovieActorDragServices *s)
{
    MMActorGroupTransform edit = {0};
    MMMovieEditRequest request = {0};
    MMI32 sum, angle;
    int kind, axis, direction;
    if (input->tool == MM_MOVIE_DRAG_COMPOSE)
    {
        drag_compose(drag, input, s);
        return;
    }
    /* BRender's 0.001 multiplier is 65 in signed 16.16. The Y tool
     * reverses the converted angle; squash reverses the scalar delta. */
    sum = mm_fixed_add(input->mouse.dxr, input->mouse.dyr);
    edit.pivot = drag->undo.pivot;
    if (input->tool <= MM_MOVIE_DRAG_ROTATE_Z)
    {
        kind = MM_MOVIE_EDIT_ROTATE;
        edit.kind = MM_ACTOR_GROUP_ROTATE;
        axis = input->tool - MM_MOVIE_DRAG_ROTATE_X;
        angle = mm_fixed_mul(sum, -65);
        if (axis == 1)
            angle = mm_fixed_sub(0, angle);
        request.rotation[axis] = edit.angles[axis] = (unsigned short)angle;
        request.forward = edit.forward = input->command;
    }
    else
    {
        int squash = input->tool == MM_MOVIE_DRAG_SQUASH;
        kind = squash ? MM_MOVIE_EDIT_SQUASH : MM_MOVIE_EDIT_SCALE;
        edit.kind = squash ? MM_ACTOR_GROUP_SQUASH : MM_ACTOR_GROUP_RESIZE;
        if (squash)
            sum = mm_fixed_sub(0, sum);
        request.factor = edit.factor = mm_fixed_add(65536L, mm_fixed_mul(sum, 65));
        direction = (sum > 0) - (sum < 0);
        if (direction && direction != drag->size_direction)
        {
            drag->size_direction = direction;
            s->size_sound(s->view, squash ? direction > 0 : direction < 0);
        }
    }

    if (mm_scene_selection_count(s->selection) >= 2)
    {
        if (mm_actor_group_transform(&edit, s->selection, s->actors))
        {
            mm_actor_drag_undo_commit(&drag->undo, 0, s->undo);
            changed(kind == MM_MOVIE_EDIT_SCALE, s->movie);
        }
    }
    else if (transform_actor(s->selection->owner->selected_actor, kind, &request, &s->movie->actors, s->movie))
        mm_actor_drag_undo_commit(&drag->undo, 1, s->undo);

    s->world_dirty(s->view);
    s->mark_views(s->view);
    s->adjust_cursor(s->view);
}

int mm_movie_edit_place_sound(const void *context, const MMMovieEditServices *s)
{
    const MMMovieSoundPlacement *sound = context;
    MMMovieEditRequest edit = {0};
    MMTag tag;
    if (!sound->tag)
        return 0;
    tag = *sound->tag;
    if (tag.sid != 0)
        tag.cache = NULL;
    edit.tag = &tag;
    edit.loop = sound->loop;
    edit.queue = sound->queue;
    edit.cel = sound->cel;
    edit.volume = sound->volume;
    edit.style = sound->style;
    return sound->actor ? mm_movie_edit_actor(MM_MOVIE_EDIT_ACTOR_SOUND, &edit, s)
                        : mm_movie_edit_scene(MM_MOVIE_EDIT_BACKGROUND_SOUND, &edit, s);
}

static int add_background_sound(void *scene, const MMMovieEditRequest *input,
                                const MMSoundLookup *lookup, const MMMovieSceneServices *scenes)
{
    MMI32 volume = input->volume, style = input->style;
    MMTag tag;
    MMSceneEditServices edit;
    if (volume == MM_MOVIE_SOUND_DEFAULT_VOLUME || style == MM_MOVIE_SOUND_DEFAULT_STYLE)
    {
        MMSoundOwner *sound = mm_sound_lookup(input->tag, lookup);
        const MMSoundResource *resource;
        if (!sound)
            return 0;
        resource = &mm_sound_owner_state(sound)->resource;
        if (volume == MM_MOVIE_SOUND_DEFAULT_VOLUME)
            volume = resource->volume;
        if (style == MM_MOVIE_SOUND_DEFAULT_STYLE)
            style = resource->style;
        mm_sound_owner_release(sound);
    }
    tag = *input->tag;
    scenes->bind_edit(scene, &edit);
    return mm_scene_sound_add_undo(input->loop != 0, input->queue != 0, volume, style, &tag, &edit.sound);
}

typedef struct MovieSceneEdit
{
    const MMMovieEditServices *services;
    const MMMovieEditRequest *input;
    int kind;
} MovieSceneEdit;

static int scene_edit_in_scope(void *context, const MMMovieSceneServices *scenes)
{
    const MovieSceneEdit *request = context;
    const MMMovieEditServices *s = request->services;
    const MMMovieEditRequest *input = request->input;
    const int kind = request->kind;
    void *scene = scenes->state->open;
    if (!scene)
        return 0;
    switch (kind)
    {
    case MM_MOVIE_EDIT_BACKGROUND_SOUND:
        return add_background_sound(scene, input, &s->sound_lookup, scenes);
    case MM_MOVIE_EDIT_TRANSITION:
    {
        MMScenePropertyServices properties;
        scenes->bind_properties(scene, &properties);
        if (!mm_scene_transition_edit(input->transition, &properties))
            return 0;
        break;
    }
    case MM_MOVIE_EDIT_PAUSE:
    {
        MMSceneEditServices edit;
        scenes->bind_edit(scene, &edit);
        if (!mm_scene_pause_undo_edit(input->reason, input->delay, &edit))
            return 0;
        break;
    }
    case MM_MOVIE_EDIT_CAMERA:
    {
        MMSceneEditServices edit;
        scenes->bind_edit(scene, &edit);
        if (!mm_scene_camera_undo_edit(input->camera, &edit))
            return 0;
        break;
    }
    default:
        return 0;
    }
    mm_movie_save_mark_edit(s->save_state, 1);
    if (kind == MM_MOVIE_EDIT_CAMERA)
        s->invalidate(s->context, 0);
    return 1;
}

int mm_movie_edit_scene(int kind, const MMMovieEditRequest *input, const MMMovieEditServices *s)
{
    MovieSceneEdit request;
    request.services = s;
    request.input = input;
    request.kind = kind;
    return s->with_scenes(s->context, scene_edit_in_scope, &request);
}

static int paste_clipboard_route(const MMActorPath *route, const MMSceneContentServices *content,
                                  const MMMovieEditServices *s)
{
    void *actor = content->selection.owner->selected_actor;
    MMActorTransactionServices transaction;
    MMActorRoutePasteServices paste;
    if (!actor)
    {
        s->diagnostic(s->context, MM_MOVIE_EDIT_NO_ACTOR);
        return 0;
    }
    transaction.actors = content->actors;
    transaction.undo = s->actor_undo(actor);
    paste = s->route_paste(actor);
    if (!mm_actor_transaction_paste_track(actor, route, &paste, &transaction))
        return 0;
    changed(1, s);
    return 1;
}

static int paste_clipboard_actor(const MMActorClipboard *clipboard, const MMSceneContentServices *content,
                                  const MMMovieEditServices *s)
{
    const MMActorOwnerServices *owners = &content->actors;
    void *pasted = mm_actor_revision_rebuild(&clipboard->payload, owners);
    void *view;
    int ok = 0;
    if (!pasted)
        return 0;
    view = s->first_view(s->context);
    if (view && mm_scene_actor_paste(pasted, content))
    {
        const MMActorOwner *actor;
        const void *name;
        MMI32 count;
        mm_scene_select_actor(pasted, &content->selection);
        s->place_actor(view, 1, NULL);
        changed(1, s);
        actor = owners->owner(owners->context, pasted);
        name = mm_actor_clipboard_name(clipboard, &count);
        ok = mm_movie_rollcall_rename(actor->runtime.actor, name, count, &s->rollcall);
        if (!ok)
            mm_scene_actor_remove(actor->runtime.actor, content);
    }
    owners->release(owners->context, pasted);
    return ok;
}

typedef struct ActorClipboardPaste
{
    const MMActorClipboard *clipboard;
    const MMMovieEditServices *edit;
} ActorClipboardPaste;

static int paste_actor_in_scene(void *context, const MMMovieSceneServices *scenes)
{
    const ActorClipboardPaste *paste = context;
    void *scene = scenes->state->open;
    MMSceneContentServices content;
    if (!scene)
        return 0;
    scenes->bind_content(scene, &content);
    if (paste->clipboard->route_only)
        return paste_clipboard_route(paste->clipboard->payload.track.route, &content, paste->edit);
    content.working_save = scenes->working_save;
    return paste_clipboard_actor(paste->clipboard, &content, paste->edit);
}

int mm_movie_paste_actor_clipboard(const MMActorClipboard *clipboard, MMMovieSceneScope with_scenes,
                                   const MMMovieEditServices *s)
{
    ActorClipboardPaste paste;
    paste.clipboard = clipboard;
    paste.edit = s;
    return with_scenes(s->context, paste_actor_in_scene, &paste);
}

static void clipboard_clear_selection(const MMMovieClipboardServices *s)
{
    void *scene = s->scene(s->context), *actor;
    int sounds, deleted;

    if (!scene)
        return;
    actor = s->selected_actor(scene);
    if (!actor)
    {
        s->diagnostic(s->context, MM_MOVIE_CLIP_NO_ACTOR);
        return;
    }
    sounds = s->scene_sounds_enabled(scene);
    s->scene_sounds(scene, 0);
    deleted = s->delete_actor(actor, s->shift(s->context));
    if (sounds)
        s->scene_sounds(s->scene(s->context), 1);
    if (!deleted)
        return;
    if (s->scene(s->context))
        mm_movie_save_mark_edit(s->save_state, 1);
    s->invalidate(s->context);
}

static void clipboard_copy(int tool, const MMMovieClipboardServices *s)
{
    void *scene, *actor, *document;

    if (s->text_mode(s->context) || !(scene = s->scene(s->context)))
        return;
    actor = s->selected_actor(scene);
    if (!actor || !s->actor_visible(actor))
    {
        s->diagnostic(s->context, MM_MOVIE_CLIP_NO_ACTOR);
        return;
    }
    document = s->copy_actor(actor, tool == MM_MOVIE_CLIP_ROUTE, s->shift(s->context));
    if (!document)
        return;
    s->publish(s->context, document);
    s->release(document);
    if (tool == MM_MOVIE_CLIP_CUT)
        clipboard_clear_selection(s);
    s->cue(s->context, tool);
}

static void clipboard_paste(const MMMovieClipboardServices *s)
{
    void *document, *scene, *actor;
    int pasted, route;

    if (s->empty(s->context))
        return;
    if (s->format(s->context, MM_MOVIE_CLIP_TEXT_BOX, &document))
    {
        scene = s->scene(s->context);
        pasted = scene ? s->with_text_paste(s->context, scene, document, mm_text_box_clipboard_paste) : 0;
        s->release(document);
        if (!scene || pasted < 0)
            return;
        if (pasted > 0)
            s->enable_text(s->context);
    }
    else if (s->format(s->context, MM_MOVIE_CLIP_ACTOR, &document))
    {
        scene = s->scene(s->context);
        if (!scene)
            s->diagnostic(s->context, MM_MOVIE_CLIP_NO_SCENE);
        else
        {
            route = s->route_only(document);
            if (route && s->text_mode(s->context))
                s->diagnostic(s->context, MM_MOVIE_CLIP_UNSUPPORTED);
            else
            {
                actor = s->selected_actor(scene);
                if (route && (!actor || !s->actor_visible(actor)))
                    s->diagnostic(s->context, MM_MOVIE_CLIP_NO_ACTOR);
                else
                    s->paste_actor(s->context, document);
            }
        }
        s->release(document);
    }
    else if (s->format(s->context, MM_MOVIE_CLIP_TEXT_BOX, &document))
    {
        /* A format request can import the document from the native clipboard. */
        scene = s->scene(s->context);
        pasted = 0;
        if (scene)
            pasted = s->with_text_paste(s->context, scene, document, mm_text_box_clipboard_paste);
        else
            s->diagnostic(s->context, MM_MOVIE_CLIP_NO_SCENE);
        s->release(document);
        if (pasted < 0)
            return;
    }
    else
        s->diagnostic(s->context, MM_MOVIE_CLIP_UNSUPPORTED);
    s->cue(s->context, MM_MOVIE_CLIP_PASTE);
}

void mm_movie_clipboard_command(int command, const MMMovieClipboardServices *s)
{
    void *scene = s->scene(s->context), *text = 0, *document;
    int immediate = 0, tool;

    if (scene)
    {
        if (s->text_mode(s->context))
        {
            text = s->selected_text(scene);
            if (text && !s->text_visible(text))
                text = 0;
        }
        if (command == MM_MOVIE_CLIP_PASTE_TOOL && s->format(s->context, MM_MOVIE_CLIP_ACTOR, &document))
        {
            immediate = !s->route_only(document);
            s->release(document);
        }
        else if ((text && s->text_selected(text)) ||
                 (command == MM_MOVIE_CLIP_PASTE_TOOL && s->format(s->context, MM_MOVIE_CLIP_TEXT_BOX, 0)))
        {
            if (text)
                s->queue_text(s->context, text);
            immediate = 1;
        }
    }

    switch (command)
    {
    case MM_MOVIE_CLIP_CUT_TOOL:
    case MM_MOVIE_CLIP_COPY_TOOL:
        tool = command == MM_MOVIE_CLIP_CUT_TOOL ? MM_MOVIE_CLIP_CUT : MM_MOVIE_CLIP_COPY;
        if (immediate)
            s->queue_generic(s->context, tool);
        else
            s->set_tool(s->context, tool);
        break;
    case MM_MOVIE_CLIP_PASTE_TOOL:
        if (!immediate)
            s->set_tool(s->context, MM_MOVIE_CLIP_PASTE);
        else if (s->format(s->context, MM_MOVIE_CLIP_TEXT_BOX, 0) || s->format(s->context, MM_MOVIE_CLIP_ACTOR, 0))
            clipboard_paste(s);
        else
            s->queue_generic(s->context, MM_MOVIE_CLIP_PASTE);
        break;
    case MM_MOVIE_CLIP_ROUTE:
        s->set_tool(s->context, MM_MOVIE_CLIP_ROUTE);
        break;
    case MM_MOVIE_CLIP_PASTE:
        clipboard_paste(s);
        break;
    case MM_MOVIE_CLIP_SHIFT_CUT:
    case MM_MOVIE_CLIP_SHIFT_COPY:
        s->set_shift(s->context, 1);
        /* Fall through to the same Edit menu operation. */
    case MM_MOVIE_CLIP_CUT:
    case MM_MOVIE_CLIP_COPY:
        tool = (command == MM_MOVIE_CLIP_CUT || command == MM_MOVIE_CLIP_SHIFT_CUT)
                   ? MM_MOVIE_CLIP_CUT : MM_MOVIE_CLIP_COPY;
        clipboard_copy(tool, s);
        s->set_shift(s->context, 0);
        break;
    default:
        s->diagnostic(s->context, MM_MOVIE_CLIP_BAD_COMMAND);
        break;
    }
}

void mm_movie_clipboard_click(int tool, int hit_actor, const MMMovieClipboardServices *s)
{
    void *document;

    if (s->text_mode(s->context))
        return;
    if (tool != MM_MOVIE_CLIP_PASTE)
        clipboard_copy(tool, s);
    else if (s->format(s->context, MM_MOVIE_CLIP_ACTOR, &document))
    {
        if (s->route_only(document) && hit_actor)
            clipboard_paste(s);
        s->release(document);
    }
}

typedef struct MovieBackgroundEdit
{
    const MMMovieEditServices *services;
    const MMTag *tag;
} MovieBackgroundEdit;

static int add_background_in_scope(void *context, const MMMovieSceneServices *scenes)
{
    const MovieBackgroundEdit *request = context;
    const MMMovieEditServices *s = request->services;
    const MMTag *tag = request->tag;
    MMSceneEditServices edit;
    MMI32 index;
    if (!cache(tag, 1, s))
        return 0;
    if (!scenes->state->open && scenes->movie->title.count == 0)
        s->default_title(s->context);
    if (scenes->state->open)
    {
        scenes->bind_edit(scenes->state->open, &edit);
        if (mm_scene_is_empty(&edit))
        {
            MMTag replacement = *tag;
            if (!mm_scene_background_undo_edit(&replacement, &edit))
            {
                s->diagnostic(s->context, MM_MOVIE_EDIT_BACKGROUND_FAILED);
                return 0;
            }
            changed(1, s);
            return 1;
        }
    }
    index = mm_signed_word((MMU32)scenes->state->index + 1U);
    if (!mm_movie_scene_new_background(index, tag, scenes))
        return 0;
    changed(1, s);
    return 1;
}

int mm_movie_add_background(const MMTag *tag, const MMMovieEditServices *s)
{
    MovieBackgroundEdit request;
    request.services = s;
    request.tag = tag;
    return s->with_scenes(s->context, add_background_in_scope, &request);
}
