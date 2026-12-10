/* Movie editing and common undo control converted from engine/movie.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_MOVIE_EDIT_H
#define MM_ENGINE_MOVIE_EDIT_H
#include "actor_group_undo.h"
#include "actor_placement.h"
#include "actor_record.h"
#include "actor_route_paste.h"
#include "actor_transaction.h"
#include "movie_rollcall.h"
#include "movie_scene.h"
#include "movie_undo.h"
#include "pixel_raster.h"
#include "scene_control.h"
#include "scene_edit.h"
#include "scene_runtime.h"
#include "scene_selection.h"
#include "text_box_edit.h"
#include "text_box_runtime.h"
#include "text_format.h"
#ifdef __cplusplus
extern "C"
{
#endif
    struct MMActorUndoState;
    enum
    {
        MM_MOVIE_EDIT_ROTATE,
        MM_MOVIE_EDIT_SQUASH,
        MM_MOVIE_EDIT_TIME,
        MM_MOVIE_EDIT_SCALE,
        MM_MOVIE_EDIT_COSTUME,
        MM_MOVIE_EDIT_ACTOR_SOUND,
        MM_MOVIE_EDIT_CAMERA,
        MM_MOVIE_EDIT_PAUSE,
        MM_MOVIE_EDIT_TRANSITION,
        MM_MOVIE_EDIT_BACKGROUND_SOUND
    };
    enum
    {
        MM_MOVIE_EDIT_NO_ACTOR,
        MM_MOVIE_EDIT_BACKGROUND_FAILED
    };
    typedef struct MMMovieEditRequest
    {
        const MMTag *tag;
        unsigned short rotation[3];
        int forward;
        MMI32 factor, frame, part, costume, custom;
        MMI32 camera, reason, delay, transition, loop, queue, cel, volume, style;
    } MMMovieEditRequest;
    typedef struct MMMovieEditServices
    {
        void *context;
        struct MMMovieSaveState *save_state; /* The document's save state for movie edits. */
        MMMovieRollCallServices rollcall;
        MMMovieSceneScope with_scenes;
        void *(*first_view)(void *), *(*new_actor)(void *, const MMTag *);
        int (*actor_visible)(void *actor);
        MMActorOwnerServices actors;
        MMActorUndoCreateServices (*actor_undo)(void *actor);
        MMActorTransformEditServices (*transform)(void *actor);
        MMActorSubrouteEditServices (*subroute)(void *actor);
        MMActorCostumeEditServices (*costume)(void *actor);
        MMActorSoundEditServices (*actor_sound)(void *actor);
        MMU32 sound_external_child; /* Unused child field for external sound sources. */
        struct MMActorUndoState *(*last_actor_undo)(void *);
        void (*place_actor)(void *view, int entire_scene, MMActorTrackEdit *entrance);
        MMActorRoutePasteServices (*route_paste)(void *actor);
        void (*long_op)(void *, int begin);
        int (*cache_tag)(void *, const MMTag *, int background);
        void (*default_title)(void *);
        MMSoundLookup sound_lookup;
        void (*invalidate)(void *, int scrollbars), (*actor_nuked)(void *), (*diagnostic)(void *, int);
        const MMMovieUndoServices *undo; /* Borrowed by edits that update movie history. */
    } MMMovieEditServices;

    /* Bind the live movie services for a synchronous edit. Fatal host errors
     * can return a negative status to the caller for cleanup. */
    typedef int (*MMMovieEditApply)(const void *, const MMMovieEditServices *);
    typedef int (*MMMovieEditScope)(void *, MMMovieEditApply, const void *);

    struct MMWorldRender;
    typedef struct MMMovieAuthoringRefreshServices
    {
        void *context;
        void (*invalidate_views)(void *), (*update_scrollbars)(void *), (*present)(void *);
    } MMMovieAuthoringRefreshServices;
    /* Publish an authoring refresh in order. A batch can defer presentation
     * while still marking the document, world and views for each accepted edit. */
    void mm_movie_edit_publish_authoring(struct MMMovieSaveState *, struct MMWorldRender *, int defer_present,
                                         const MMMovieAuthoringRefreshServices *);

    enum { MM_MOVIE_SOUND_DEFAULT_VOLUME = -1, MM_MOVIE_SOUND_DEFAULT_STYLE = 0 };
    typedef struct MMMovieSoundPlacement
    {
        const MMTag *tag;
        int actor, loop, queue, cel;
        MMI32 volume, style;
    } MMMovieSoundPlacement;
    /* Place a sound on the selected actor or in the open scene. */
    int mm_movie_edit_place_sound(const void *placement, const MMMovieEditServices *);

    typedef struct MMMovieSoundTarget
    {
        /* Scene and actor captured when the Listener was opened. */
        void *scene, *actor;
    } MMMovieSoundTarget;
    typedef struct MMMovieSoundQueryRequest
    {
        const MMMovieSoundTarget *target;
        MMI32 style;
        int motion_match;
        MMSoundQuery *output;
    } MMMovieSoundQueryRequest;
    typedef struct MMMovieSoundLevelRequest
    {
        const MMMovieSoundTarget *target;
        const MMSoundLevelEdit *changes;
        MMU32 count;
    } MMMovieSoundLevelRequest;
    int mm_movie_edit_query_sound(const void *request, const MMMovieEditServices *);
    /* Accepted Listener edits clear undo history, including an empty batch. */
    int mm_movie_edit_listener(const void *request, const MMMovieEditServices *);

    enum
    {
        MM_MOVIE_DRAG_COMPOSE,
        MM_MOVIE_DRAG_ROTATE_X,
        MM_MOVIE_DRAG_ROTATE_Y,
        MM_MOVIE_DRAG_ROTATE_Z,
        MM_MOVIE_DRAG_RESIZE,
        MM_MOVIE_DRAG_SQUASH
    };
    typedef struct MMMovieActorDrag
    {
        MMActorDragUndo undo;
        int size_direction;
    } MMMovieActorDrag;

    /* These IDs also drive Studio's cursor and sound resource lookups. */
    typedef enum MMMovieViewTool
    {
        MM_MOVIE_TOOL_PLACE,
        MM_MOVIE_TOOL_COMPOSE,
        MM_MOVIE_TOOL_ACTION,
        MM_MOVIE_TOOL_TWEAK,
        MM_MOVIE_TOOL_ROTATE_X,
        MM_MOVIE_TOOL_ROTATE_Y,
        MM_MOVIE_TOOL_ROTATE_Z,
        MM_MOVIE_TOOL_COSTUME,
        MM_MOVIE_TOOL_SQUASH_STRETCH,
        MM_MOVIE_TOOL_SOONER_LATER,
        MM_MOVIE_TOOL_RESIZE,
        MM_MOVIE_TOOL_NORMALIZE_ROTATION,
        MM_MOVIE_TOOL_COPY_OBJECT,
        MM_MOVIE_TOOL_CUT_OBJECT,
        MM_MOVIE_TOOL_PASTE_OBJECT,
        MM_MOVIE_TOOL_COPY_ROUTE,
        MM_MOVIE_TOOL_DEFAULT,
        MM_MOVIE_TOOL_TEXT_MOVE,
        MM_MOVIE_TOOL_TEXT_UP_DOWN,
        MM_MOVIE_TOOL_TEXT_LEFT_RIGHT,
        MM_MOVIE_TOOL_TEXT_FALLING,
        MM_MOVIE_TOOL_TEXT_RISING,
        MM_MOVIE_TOOL_DELETE_SCENE,
        MM_MOVIE_TOOL_IBEAM,
        MM_MOVIE_TOOL_CHOP_SCENE,
        MM_MOVIE_TOOL_CHOP_SCENE_BACK,
        MM_MOVIE_TOOL_CUT_TEXT,
        MM_MOVIE_TOOL_COPY_TEXT,
        MM_MOVIE_TOOL_PASTE_TEXT,
        MM_MOVIE_TOOL_PASTE_ROUTE,
        MM_MOVIE_TOOL_ACTOR_EASEL,
        MM_MOVIE_TOOL_SELECT_ACTOR,
        MM_MOVIE_TOOL_DELETE_ACTOR,
        MM_MOVIE_TOOL_TEXT_COLOR,
        MM_MOVIE_TOOL_TEXT_BACKGROUND,
        MM_MOVIE_TOOL_TEXT_STORY,
        MM_MOVIE_TOOL_TEXT_CREDIT,
        MM_MOVIE_TOOL_NORMALIZE_SIZE,
        MM_MOVIE_TOOL_RECORD_SAME_ACTION,
        MM_MOVIE_TOOL_SOUNDER,
        MM_MOVIE_TOOL_LOOPER,
        MM_MOVIE_TOOL_MATCHER,
        MM_MOVIE_TOOL_TEXT_FONT,
        MM_MOVIE_TOOL_TEXT_STYLE,
        MM_MOVIE_TOOL_TEXT_SIZE,
        MM_MOVIE_TOOL_LISTENER,
        MM_MOVIE_TOOL_ADD_FRAME,
        MM_MOVIE_TOOL_NEXT_FRAME,
        MM_MOVIE_TOOL_PREVIOUS_FRAME,
        MM_MOVIE_TOOL_COMPOSE_ALL,
        MM_MOVIE_TOOL_UNDO,
        MM_MOVIE_TOOL_REDO,
        MM_MOVIE_TOOL_NEXT_SCENE,
        MM_MOVIE_TOOL_PREVIOUS_SCENE,
        MM_MOVIE_TOOL_COUNT
    } MMMovieViewTool;
    enum { MM_MOVIE_VIEW_NO_TOOL_TAG = -1 };
    typedef struct MMMoviePointerState
    {
        MMI32 x, y, depth;
        MMU32 last_sample;
        MMActorMatrix axes;
    } MMMoviePointerState;
    typedef struct MMMovieViewFrameCache
    {
        void *indexed, *rgb;
        MMPixelRect bounds;
        MMU32 serial;
        int drawing, indexed_valid, rgb_current;
    } MMMovieViewFrameCache;
    typedef struct MMMovieViewFrameServices
    {
        void *context;
        int (*native_bounds)(void *, MMPixelRect *);
        int (*allocate)(void *, const MMPixelRect *, int depth, void **);
        void (*release)(void *port);
        int (*draw)(void *, void *indexed, const MMPixelRect *);
        int (*convert)(void *, void *indexed, void *rgb, const MMPixelRect *);
    } MMMovieViewFrameServices;
    /* The zero-initialized cache owns its allocated ports. Positive callbacks
     * succeed, zero declines, and negative status carries a host error.
     * Allocate publishes a port only on success. Draw may re-enter this function
     * during subtree drawing. Other callbacks cannot re-enter the cache.
     * The returned port is borrowed until the next cache update or teardown. */
    int mm_movie_view_cached_frame(MMMovieViewFrameCache *, MMI32 scale, int redraw, int indexed,
                                   const MMMovieViewFrameServices *, void **port);

    typedef struct MMMovieOnlyPresentation
    {
        MMPixelRect viewport;
        int active;
    } MMMovieOnlyPresentation;
    typedef enum MMMovieOnlyEffect
    {
        MM_MOVIE_ONLY_READ_VIEW, MM_MOVIE_ONLY_FRAME, MM_MOVIE_ONLY_CLEAR_PIXELS,
        MM_MOVIE_ONLY_SET_SOURCE, MM_MOVIE_ONLY_RESTORE_SOURCE, MM_MOVIE_ONLY_HIDE_CURSOR,
        MM_MOVIE_ONLY_SHOW_CURSOR, MM_MOVIE_ONLY_INVALIDATE, MM_MOVIE_ONLY_DRAW_STUDIO,
        MM_MOVIE_ONLY_READ_PLAYBACK, MM_MOVIE_ONLY_DRAW_PAUSE, MM_MOVIE_ONLY_DRAW_SCALED_PAUSE,
        MM_MOVIE_ONLY_PUBLISH
    } MMMovieOnlyEffect;
    typedef struct MMMovieOnlyRequest
    {
        MMPixelRect viewport, target, pause_box;
        MMI32 scale, center_x, title_y, prompt_y;
        int paused, indexed, redraw;
    } MMMovieOnlyRequest;
    typedef struct MMMovieOnlyServices
    {
        void *context;
        /* READ_VIEW supplies the viewport and scale for an open scene.
         * READ_PLAYBACK supplies pause and scale when a movie is present.
         * FRAME and PUBLISH return zero when no usable frame is available.
         * A negative host error stops dispatch. */
        int (*call)(void *, MMMovieOnlyEffect, MMMovieOnlyRequest *);
    } MMMovieOnlyServices;
    /* Start with a zero-initialized state. */
    int mm_movie_only_begin(MMMovieOnlyPresentation *, const MMMovieOnlyServices *);
    int mm_movie_only_end(MMMovieOnlyPresentation *, const MMMovieOnlyServices *);
    int mm_movie_only_present(const MMMovieOnlyPresentation *, int studio_drawing, int transitioning,
                              const MMMovieOnlyServices *);
    int mm_movie_only_accepts_pointer(const MMMovieOnlyPresentation *, int has_movie, int paused, MMI32 x, MMI32 y);
    enum { MM_STUDIO_WINDOW_ALT = 4 };
    typedef enum MMStudioWindowInputKind
    {
        MM_STUDIO_WINDOW_OTHER, MM_STUDIO_WINDOW_KEY_DOWN, MM_STUDIO_WINDOW_CHARACTER
    } MMStudioWindowInputKind;
    typedef struct MMStudioWindowInput
    {
        MMStudioWindowInputKind kind;
        MMU32 key, modifiers;
        int repeat;
    } MMStudioWindowInput;
    typedef enum MMStudioWindowAction
    {
        MM_STUDIO_WINDOW_UNHANDLED, MM_STUDIO_WINDOW_CONSUME, MM_STUDIO_WINDOW_TOGGLE_PAUSE,
        MM_STUDIO_WINDOW_STOP_PLAYBACK, MM_STUDIO_WINDOW_END_MOVIE_ONLY, MM_STUDIO_WINDOW_TOGGLE_FULLSCREEN
    } MMStudioWindowAction;
    /* Movie-only playback consumes editor keys and text. Alt+Enter still
     * controls the window in either mode, and repeat keys never repeat actions. */
    MMStudioWindowAction mm_studio_window_shortcut(const MMMovieOnlyPresentation *, const MMStudioWindowInput *,
                                                   int has_movie, int playing);

    enum { MM_STUDIO_PAUSE_CLICK = 50010, MM_STUDIO_PAUSE_SOUND = 50011, MM_STUDIO_PAUSE_CLEAR = 50012 };
    typedef enum MMStudioPlaybackControl
    {
        MM_STUDIO_CONTROL_ACTION_BROWSER, MM_STUDIO_CONTROL_WORKSPACE, MM_STUDIO_CONTROL_PLAY,
        MM_STUDIO_CONTROL_SOUND_PAUSE, MM_STUDIO_CONTROL_BACKGROUND, MM_STUDIO_CONTROL_SOONER, MM_STUDIO_CONTROL_LATER,
        MM_STUDIO_CONTROL_ACTORS_COVER, MM_STUDIO_CONTROL_TEXTS_COVER, MM_STUDIO_CONTROL_SOUNDS_COVER,
        MM_STUDIO_CONTROL_SETTINGS_COVER, MM_STUDIO_CONTROL_SCROLLBARS_COVER, MM_STUDIO_CONTROL_UNDOS_COVER,
        MM_STUDIO_CONTROL_BOOKS_COVER, MM_STUDIO_CONTROL_COMPOSE, MM_STUDIO_CONTROL_CONTINUE,
        MM_STUDIO_CONTROL_TEXT_SELECT, MM_STUDIO_CONTROL_SETTINGS_BACKGROUND, MM_STUDIO_CONTROL_UNDO,
        MM_STUDIO_CONTROL_MOVEMENT_PLANE, MM_STUDIO_CONTROL_RESPECT_GROUND,
        MM_STUDIO_CONTROL_COUNT
    } MMStudioPlaybackControl;
    typedef enum MMStudioPlaybackControlState
    {
        MM_STUDIO_CONTROL_DEFAULT, MM_STUDIO_CONTROL_FROZEN, MM_STUDIO_CONTROL_OPEN, MM_STUDIO_CONTROL_CLOSED,
        MM_STUDIO_CONTROL_RECORDING, MM_STUDIO_CONTROL_SELECTED, MM_STUDIO_CONTROL_DISABLED
    } MMStudioPlaybackControlState;
    typedef enum MMStudioPlaybackEffect
    {
        MM_STUDIO_PLAY_HAS_MOVIE, MM_STUDIO_PLAY_IS_PLAYING, MM_STUDIO_PLAY_HAS_SCENE, MM_STUDIO_PLAY_SHIFT_HELD,
        MM_STUDIO_PLAY_FIND_CONTROL, MM_STUDIO_PLAY_HAS_CONTROL_STATE, MM_STUDIO_PLAY_SET_CONTROL_STATE,
        MM_STUDIO_PLAY_SET_WORKSPACE_FRONT, MM_STUDIO_PLAY_RUN_PAUSE_SCRIPT,
        MM_STUDIO_PLAY_READ_TOOLTIP, MM_STUDIO_PLAY_SET_TOOLTIP,
        MM_STUDIO_PLAY_BEGIN_MOVIE_ONLY, MM_STUDIO_PLAY_END_MOVIE_ONLY, MM_STUDIO_PLAY_TOGGLE,
        MM_STUDIO_PLAY_EDIT_PAUSE, MM_STUDIO_PLAY_UNKNOWN_PAUSE, MM_STUDIO_PLAY_STEP_ACTOR_TIME,
        MM_STUDIO_PLAY_SELECT_COMPOSE, MM_STUDIO_PLAY_ACCELERATORS, MM_STUDIO_PLAY_SCROLL_AUTOADJUST,
        MM_STUDIO_PLAY_FIND_TOOL_VIEW, MM_STUDIO_PLAY_READ_TOOL, MM_STUDIO_PLAY_COPY_ACTION_COMMAND,
        MM_STUDIO_PLAY_SET_TOOL, MM_STUDIO_PLAY_UNKNOWN_TOOL, MM_STUDIO_PLAY_CONTROL_AVAILABLE,
        MM_STUDIO_PLAY_RUN_TOOL_SCRIPT, MM_STUDIO_PLAY_READ_UNDO_MODE,
        MM_STUDIO_PLAY_READ_SCENE_COUNT, MM_STUDIO_PLAY_UPDATE_ROLL_CALL,
        MM_STUDIO_PLAY_HAS_SCENE_ACTORS, MM_STUDIO_PLAY_HAS_SCENE_TEXT,
        MM_STUDIO_PLAY_SET_MOVEMENT_PLANE, MM_STUDIO_PLAY_SET_RESPECT_GROUND,
        MM_STUDIO_PLAY_TEXT_MODE, MM_STUDIO_PLAY_QUEUE_CLICK, MM_STUDIO_PLAY_SCENE_BUSY,
        MM_STUDIO_PLAY_ADD_BACKGROUND, MM_STUDIO_PLAY_INSERT_TEXT_BOX, MM_STUDIO_PLAY_QUEUE_SCENE,
        MM_STUDIO_PLAY_MISSING_ACTOR_VIEW, MM_STUDIO_PLAY_INSERT_ACTOR, MM_STUDIO_PLAY_START_ACTOR_PLACEMENT,
        MM_STUDIO_PLAY_CHOOSE_ROLL_CALL, MM_STUDIO_PLAY_CHANGE_CAMERA, MM_STUDIO_PLAY_APPLY_ACTION
    } MMStudioPlaybackEffect;
    typedef struct MMStudioPlaybackRequest
    {
        MMStudioPlaybackControl role;
        void *control;
        long value;
        const MMTag *tag;
        const MMTextBoxBounds *text_bounds;
        long starting_cel;
    } MMStudioPlaybackRequest;
    typedef struct MMStudioPlaybackServices
    {
        void *context;
        int supports_movie_only;
        int (*effect)(void *, MMStudioPlaybackEffect, MMStudioPlaybackRequest *);
    } MMStudioPlaybackServices;
    /* FIND_CONTROL publishes a borrowed control. HAS_CONTROL_STATE reports
     * whether the control needs no change to reach the requested state.
     * SET_CONTROL_STATE returns zero for an unavailable control and does
     * not report the result of running its state script.
     * Negative effect status aborts the command. Movie and scene queries
     * read live state at each point of use. */
    int mm_studio_play_command(long *saved_tooltip_delay, const MMStudioPlaybackServices *);
    int mm_studio_play_stopped(long saved_tooltip_delay, const MMStudioPlaybackServices *);
    int mm_studio_pause_command(long command, const MMStudioPlaybackServices *);
    int mm_studio_pause_indicator(int reason, const MMStudioPlaybackServices *);
    int mm_studio_recording_indicator(int recording, const MMStudioPlaybackServices *);
    int mm_studio_actor_timing_begin(int *active, const MMStudioPlaybackServices *);
    int mm_studio_actor_timing_end(int *active, const MMStudioPlaybackServices *);
    int mm_studio_actor_timing_step(MMI32 frames, const MMStudioPlaybackServices *);

    /* Tool numbers sent with cidSetTool by the legacy Studio scripts. */
    enum
    {
        MM_STUDIO_TOOL_NONE = 0, MM_STUDIO_TOOL_COMPOSE = 1, MM_STUDIO_TOOL_TEXT_SELECT = 2,
        MM_STUDIO_TOOL_TEXT_STORY = 3, MM_STUDIO_TOOL_TEXT_SCROLL = 4, MM_STUDIO_TOOL_NORMALIZE_ROTATION = 5,
        MM_STUDIO_TOOL_SOONER = 6, MM_STUDIO_TOOL_ROTATE_X = 7, MM_STUDIO_TOOL_ROTATE_Y = 8,
        MM_STUDIO_TOOL_ROTATE_Z = 9, MM_STUDIO_TOOL_SQUASH = 10, MM_STUDIO_TOOL_SHRINK = 11,
        MM_STUDIO_TOOL_CHOP_FORWARD = 13, MM_STUDIO_TOOL_DELETE_SCENE = 14, MM_STUDIO_TOOL_DELETE_ACTOR = 15,
        MM_STUDIO_TOOL_CHOP_BACK = 16, MM_STUDIO_TOOL_NORMALIZE_SIZE = 17, MM_STUDIO_TOOL_ROTATE_NORM = 20,
        MM_STUDIO_TOOL_TRANSFORM_NORM = 21, MM_STUDIO_TOOL_RECORD_ACTION = 28, MM_STUDIO_TOOL_ACTOR_EASEL = 29,
        MM_STUDIO_TOOL_ACTION = 32, MM_STUDIO_TOOL_LOOPER = 33, MM_STUDIO_TOOL_MATCHER = 34,
        MM_STUDIO_TOOL_SOUNDER = 35, MM_STUDIO_TOOL_LISTENER = 36
    };
    typedef enum MMStudioToolScript
    {
        MM_STUDIO_TOOL_SCRIPT_RESET, MM_STUDIO_TOOL_SCRIPT_ENABLE_SCENE,
        MM_STUDIO_TOOL_SCRIPT_ENABLE_ACTOR, MM_STUDIO_TOOL_SCRIPT_ENABLE_TEXT, MM_STUDIO_TOOL_SCRIPT_RESET_MOVEMENT
    } MMStudioToolScript;
    enum { MM_STUDIO_VIEW_ACTIVE, MM_STUDIO_VIEW_FIRST };
    /* FIND_TOOL_VIEW binds the active or first view according to request.value.
     * Subsequent tool and movement effects use that view. */
    int mm_studio_tool_command(long command, const MMStudioPlaybackServices *);
    int mm_studio_tool_changed(long tool, const MMStudioPlaybackServices *);
    int mm_studio_refresh_tool_states(const MMStudioPlaybackServices *);
    int mm_studio_enable_content_tools(int text, const MMStudioPlaybackServices *);
    int mm_studio_undo_indicator(long undo_mode, const MMStudioPlaybackServices *);
    int mm_studio_scene_removed(const MMStudioPlaybackServices *);
    int mm_studio_scene_restored(const MMStudioPlaybackServices *);
    int mm_studio_actor_removed(const MMStudioPlaybackServices *);

    enum
    {
        MM_STUDIO_MOVEMENT_XY = 50000, MM_STUDIO_MOVEMENT_XZ = 50001,
        MM_STUDIO_MOVEMENT_RESPECT_GROUND = 50009, MM_STUDIO_MOVEMENT_TOGGLE_PLANE = 40041
    };
    int mm_studio_movement_command(long command, long argument, const MMStudioPlaybackServices *);
    int mm_studio_actor_placed(const MMStudioPlaybackServices *);

    enum { MM_STUDIO_CREATE_SCENE = 50006, MM_STUDIO_CREATE_TEXT_BOX = 50104 };
    /* Scene commands carry the four fixed-width tag words (source, unused,
     * type, number). A text-box command uses only the first word (credits).
     * SCENE_BUSY begins a scope on a nonzero result, including an error from
     * publishing the busy cursor. The scope is always ended once begun. */
    int mm_studio_create_command(long command, const MMI32 arguments[4], const MMStudioPlaybackServices *);
    int mm_studio_choose_background(MMI32 source, MMU32 number, const MMStudioPlaybackServices *);
    int mm_studio_choose_actor_template(MMI32 source, MMU32 number, const MMStudioPlaybackServices *);
    int mm_studio_choose_rollcall_actor(MMI32 id, int *applying_selection, const MMStudioPlaybackServices *);
    int mm_studio_choose_camera(long camera, const MMStudioPlaybackServices *);
    int mm_studio_finish_camera_browser(const MMStudioPlaybackServices *);
    int mm_studio_choose_action(long action, long starting_cel, const MMStudioPlaybackServices *);

    typedef enum MMStudioActionPreviewEffect
    {
        MM_STUDIO_PREVIEW_SET_ACTION, MM_STUDIO_PREVIEW_SET_CYCLING, MM_STUDIO_PREVIEW_DISPLAY_CEL,
        MM_STUDIO_PREVIEW_CEL_COUNT, MM_STUDIO_PREVIEW_IS_CYCLING, MM_STUDIO_PREVIEW_READ_CEL,
        MM_STUDIO_PREVIEW_UNKNOWN_STEP
    } MMStudioActionPreviewEffect;
    typedef struct MMStudioActionPreviewServices
    {
        void *context;
        int (*effect)(void *, MMStudioActionPreviewEffect, long *value);
    } MMStudioActionPreviewServices;
    enum { MM_STUDIO_ACTION_CEL_BACK = 0x21591, MM_STUDIO_ACTION_CEL_FORWARD = 0x21593 };
    int mm_studio_preview_action(long action, long *starting_cel, const MMStudioActionPreviewServices *);
    int mm_studio_step_action_cel(long button, long *starting_cel, const MMStudioActionPreviewServices *);

    enum
    {
        MM_STUDIO_TEXT_OPEN_FONT = 50055, MM_STUDIO_TEXT_OPEN_STYLE = 50056, MM_STUDIO_TEXT_OPEN_SIZE = 50057,
        MM_STUDIO_TEXT_OPEN_COLOR = 50058, MM_STUDIO_TEXT_OPEN_BACKGROUND = 50059,
        MM_STUDIO_TEXT_SET_COLOR = 50062, MM_STUDIO_TEXT_SET_BACKGROUND = 50063,
        MM_STUDIO_TEXT_SET_FONT = 50078, MM_STUDIO_TEXT_SET_SIZE = 50079, MM_STUDIO_TEXT_SET_STYLE = 50097
    };
    enum
    {
        MM_STUDIO_TEXT_HAVE_FONT = 1, MM_STUDIO_TEXT_HAVE_SIZE = 2,
        MM_STUDIO_TEXT_HAVE_BOLD = 4, MM_STUDIO_TEXT_HAVE_ITALIC = 8
    };
    typedef enum MMStudioTextField
    {
        MM_STUDIO_TEXT_FONT, MM_STUDIO_TEXT_STYLE, MM_STUDIO_TEXT_SIZE,
        MM_STUDIO_TEXT_COLOR, MM_STUDIO_TEXT_BACKGROUND, MM_STUDIO_TEXT_FIELD_COUNT
    } MMStudioTextField;
    typedef enum MMStudioTextEffect
    {
        MM_STUDIO_TEXT_READ_SELECTION, MM_STUDIO_TEXT_READ_SYSTEM_FONT, MM_STUDIO_TEXT_BEGIN_FONT_LIST,
        MM_STUDIO_TEXT_READ_FONT_COUNT, MM_STUDIO_TEXT_APPEND_FONT, MM_STUDIO_TEXT_SHOW_POPUP,
        MM_STUDIO_TEXT_FIND_VIEWS, MM_STUDIO_TEXT_READ_STYLE, MM_STUDIO_TEXT_WRITE_DEFAULT,
        MM_STUDIO_TEXT_SELECT_TOOL, MM_STUDIO_TEXT_SELECT_CURSOR
    } MMStudioTextEffect;
    typedef struct MMStudioTextRequest
    {
        MMStudioTextField field;
        MMTextCharacter character;
        MMU32 properties;
        long selection, result_command, value, tool;
        int by_index, transparent;
    } MMStudioTextRequest;
    typedef struct MMStudioTextServices
    {
        void *context;
        /* READ_SELECTION returns 0 if there is no scene. FIND_VIEWS binds the
         * active view for tool/style and the first view for defaults. The host
         * owns the temporary font list for the duration of this command. */
        int (*effect)(void *, MMStudioTextEffect, MMStudioTextRequest *);
    } MMStudioTextServices;
    int mm_studio_text_format_command(long command, long argument, long extra, const MMStudioTextServices *);

    typedef enum MMStudioRolloverCursor
    {
        MM_STUDIO_CURSOR_NONE = -1,
        MM_STUDIO_CURSOR_DEFAULT, MM_STUDIO_CURSOR_HAND, MM_STUDIO_CURSOR_ACTION_BROWSER,
        MM_STUDIO_CURSOR_COMPOSE, MM_STUDIO_CURSOR_COMPOSE_ALL, MM_STUDIO_CURSOR_TWEAK,
        MM_STUDIO_CURSOR_ROTATE_X, MM_STUDIO_CURSOR_ROTATE_Y, MM_STUDIO_CURSOR_ROTATE_Z,
        MM_STUDIO_CURSOR_COSTUME, MM_STUDIO_CURSOR_SQUASH_STRETCH, MM_STUDIO_CURSOR_SOONER_LATER,
        MM_STUDIO_CURSOR_RESIZE, MM_STUDIO_CURSOR_NORMALIZE_ROTATION, MM_STUDIO_CURSOR_NORMALIZE_SIZE,
        MM_STUDIO_CURSOR_RECORD, MM_STUDIO_CURSOR_CUT_OBJECT, MM_STUDIO_CURSOR_COPY_OBJECT,
        MM_STUDIO_CURSOR_COPY_ROUTE, MM_STUDIO_CURSOR_PASTE_ROUTE, MM_STUDIO_CURSOR_DELETE,
        MM_STUDIO_CURSOR_CHOP_SCENE, MM_STUDIO_CURSOR_CHOP_SCENE_BACK, MM_STUDIO_CURSOR_IBEAM,
        MM_STUDIO_CURSOR_TEXT_MOVE, MM_STUDIO_CURSOR_TEXT_UP_DOWN, MM_STUDIO_CURSOR_TEXT_LEFT_RIGHT,
        MM_STUDIO_CURSOR_TEXT_FALLING, MM_STUDIO_CURSOR_TEXT_RISING, MM_STUDIO_CURSOR_CUT_TEXT,
        MM_STUDIO_CURSOR_COPY_TEXT, MM_STUDIO_CURSOR_PASTE_TEXT, MM_STUDIO_CURSOR_TEXT_COLOR,
        MM_STUDIO_CURSOR_TEXT_BACKGROUND, MM_STUDIO_CURSOR_TEXT_STORY, MM_STUDIO_CURSOR_TEXT_CREDIT,
        MM_STUDIO_CURSOR_TEXT_FONT, MM_STUDIO_CURSOR_TEXT_SIZE, MM_STUDIO_CURSOR_TEXT_STYLE,
        MM_STUDIO_CURSOR_SOUNDER, MM_STUDIO_CURSOR_LOOPER, MM_STUDIO_CURSOR_MATCHER,
        MM_STUDIO_CURSOR_LISTENER, MM_STUDIO_CURSOR_COUNT
    } MMStudioRolloverCursor;
    MMStudioRolloverCursor mm_studio_rollover_cursor(long tool);

    enum { MM_STUDIO_MOD_COMMAND = 1, MM_STUDIO_MOD_SHIFT = 2 };
    typedef enum MMStudioSoundCue
    {
        MM_STUDIO_SOUND_UNDO, MM_STUDIO_SOUND_REDO, MM_STUDIO_SOUND_MOVE, MM_STUDIO_SOUND_MOVE_ONE,
        MM_STUDIO_SOUND_MOVE_ALL, MM_STUDIO_SOUND_SELECT, MM_STUDIO_SOUND_PLAY, MM_STUDIO_SOUND_LOOP,
        MM_STUDIO_SOUND_ACTION, MM_STUDIO_SOUND_DELETE_SCENE, MM_STUDIO_SOUND_DELETE_ACTOR,
        MM_STUDIO_SOUND_DELETE_TEXT, MM_STUDIO_SOUND_CHOP_FORWARD, MM_STUDIO_SOUND_CHOP_BACK,
        MM_STUDIO_SOUND_STORY, MM_STUDIO_SOUND_CREDIT, MM_STUDIO_SOUND_TEXT_COLOR,
        MM_STUDIO_SOUND_TEXT_BACKGROUND, MM_STUDIO_SOUND_TEXT_FONT, MM_STUDIO_SOUND_TEXT_SIZE,
        MM_STUDIO_SOUND_TEXT_STYLE, MM_STUDIO_SOUND_SOONER_LATER, MM_STUDIO_SOUND_ROTATE,
        MM_STUDIO_SOUND_GROW, MM_STUDIO_SOUND_SHRINK, MM_STUDIO_SOUND_STRETCH, MM_STUDIO_SOUND_SQUASH,
        MM_STUDIO_SOUND_NORMALIZE_ROTATION, MM_STUDIO_SOUND_NORMALIZE_SIZE, MM_STUDIO_SOUND_RECORD,
        MM_STUDIO_SOUND_ADD_FRAME, MM_STUDIO_SOUND_NEXT_FRAME, MM_STUDIO_SOUND_PREVIOUS_FRAME,
        MM_STUDIO_SOUND_NEXT_SCENE, MM_STUDIO_SOUND_PREVIOUS_SCENE, MM_STUDIO_SOUND_PASTE,
        MM_STUDIO_SOUND_CUT, MM_STUDIO_SOUND_COPY, MM_STUDIO_SOUND_COPY_ROUTE, MM_STUDIO_SOUND_COUNT
    } MMStudioSoundCue;
    typedef struct MMStudioToolSound
    {
        MMStudioSoundCue cue;
        int repeat, stop_on_release;
    } MMStudioToolSound;
    /* Select a cue without starting it. Returns 1 for a cue, 0 for a silent
     * tool, and -1 for an unrecognized tool. Only 1 writes the output. */
    int mm_studio_tool_sound(long tool, MMU32 modifiers, MMStudioToolSound *);

    /* Commands and operations sent by the legacy Studio scrollbar scripts. */
    enum
    {
        MM_STUDIO_SCROLL_FRAME = 50021, MM_STUDIO_SCROLL_SCENE = 50022, MM_STUDIO_SCROLL_START = 50045,
        MM_STUDIO_SCROLL_FRAME_THUMB = 50112, MM_STUDIO_SCROLL_SCENE_THUMB = 50113
    };
    enum
    {
        MM_STUDIO_SCROLL_NEXT_FRAME = 22, MM_STUDIO_SCROLL_LAST = 23,
        MM_STUDIO_SCROLL_PREVIOUS_FRAME = 24, MM_STUDIO_SCROLL_FIRST = 25,
        MM_STUDIO_SCROLL_TRACK = 26, MM_STUDIO_SCROLL_THUMB = 27,
        MM_STUDIO_SCROLL_NEXT_SCENE = 30, MM_STUDIO_SCROLL_PREVIOUS_SCENE = 31
    };
    typedef enum MMStudioScrollEffect
    {
        MM_STUDIO_SCROLL_FLUSH_FRAME, MM_STUDIO_SCROLL_READ_RANGE,
        MM_STUDIO_SCROLL_READ_THUMB_WIDTH, MM_STUDIO_SCROLL_IS_PLAYING, MM_STUDIO_SCROLL_SHOW_COUNTER,
        MM_STUDIO_SCROLL_PLAY_TOOL_SOUND, MM_STUDIO_SCROLL_SWITCH_SCENE, MM_STUDIO_SCROLL_SOUNDS_ENABLED,
        MM_STUDIO_SCROLL_DRAIN_SOUNDS, MM_STUDIO_SCROLL_UPDATE,
        MM_STUDIO_SCROLL_HAS_TRACK, MM_STUDIO_SCROLL_MOVE_THUMB, MM_STUDIO_SCROLL_READ_TRACK_WIDTH,
        MM_STUDIO_SCROLL_READ_SOUND_MARKER, MM_STUDIO_SCROLL_WRITE_SOUND_MARKER
    } MMStudioScrollEffect;
    enum
    {
        MM_STUDIO_SCROLL_SOUND_UNSET = -1, MM_STUDIO_SCROLL_SOUND_QUIET, MM_STUDIO_SCROLL_SOUND_CUE
    };
    typedef struct MMStudioScrollRequest
    {
        int scene;
        MMI32 first, last, current, value;
    } MMStudioScrollRequest;
    typedef struct MMStudioScrollServices
    {
        void *context;
        int (*effect)(void *, MMStudioScrollEffect, MMStudioScrollRequest *);
        /* Lend the frame scene read by READ_RANGE, with the native guard
         * installed through the seek. */
        int (*with_scene_runtime)(void *, MMSceneRuntimeApply, void *);
    } MMStudioScrollServices;
    typedef struct MMStudioScrollState
    {
        int button_adds_frames, counter_frozen;
        MMI32 counter_first;
    } MMStudioScrollState;
    /* A zero from READ_RANGE means the movie or frame scene is unavailable.
     * Each negative effect result stops dispatch. A rejected seek or a command
     * outside the Studio scrollbar family returns 0. */
    int mm_studio_scroll_command(long command, long operation, MMI32 argument, int release,
                                 MMStudioScrollState *, const MMStudioScrollServices *);
    /* Suspending captures the frame counter's origin and refreshes both bars.
     * Resuming lets the next refresh use the live first frame. */
    int mm_studio_scroll_autoadjust(MMStudioScrollState *, int enabled, const MMStudioScrollServices *);
    /* Publish frame and scene thumbs before their counters. A missing track
     * suppresses its thumb only. Returns 0 if no active frame scene exists. */
    int mm_studio_scroll_refresh(const MMStudioScrollState *, const MMStudioScrollServices *);
    /* READ_SOUND_MARKER returns 0 for a missing control. The current or
     * requested marker is carried in value. */
    int mm_studio_scroll_sound_marker(int sound, const MMStudioScrollServices *);

    typedef enum MMStudioScrollLabel
    {
        MM_STUDIO_SCROLL_LABEL_FRAME, MM_STUDIO_SCROLL_LABEL_SCENE, MM_STUDIO_SCROLL_LABEL_FPS,
        MM_STUDIO_SCROLL_LABEL_COUNT
    } MMStudioScrollLabel;
    typedef enum MMStudioScrollSetupEffect
    {
        MM_STUDIO_SCROLL_NEW_CONTROLS, MM_STUDIO_SCROLL_NEW_LABEL,
        MM_STUDIO_SCROLL_DROP_LABEL, MM_STUDIO_SCROLL_DROP_CONTROLS
    } MMStudioScrollSetupEffect;
    typedef struct MMStudioScrollSetupServices
    {
        void *context;
        int (*effect)(void *, MMStudioScrollSetupEffect, MMStudioScrollLabel);
    } MMStudioScrollSetupServices;
    /* A failed setup drops the attached prefix of labels in reverse order.
     * After setup succeeds, the host's graphics tree owns the labels. */
    int mm_studio_scroll_setup(int show_fps, const MMStudioScrollSetupServices *);

    enum { MM_STUDIO_SCROLL_FPS_SAMPLES = 20 };
    typedef struct MMStudioScrollFpsSample
    {
        MMU32 time;
        MMI32 frames;
    } MMStudioScrollFpsSample;
    typedef struct MMStudioScrollFps
    {
        MMStudioScrollFpsSample samples[MM_STUDIO_SCROLL_FPS_SAMPLES];
        unsigned next, count;
    } MMStudioScrollFps;
    /* Use a zero-initialized history. Returns 0 if no rate can be measured,
     * leaving both output fields untouched. Timestamps wrap at 32 bits. */
    int mm_studio_scroll_sample_fps(MMStudioScrollFps *, MMU32 now, MMU32 start, MMI32 frames,
                                    MMI32 *whole, MMI32 *hundredths);

    typedef struct MMStudioPresentation
    {
        void *port, *snapshot;
        MMPixelRect native, scaled;
        MMU32 movie_serial, serial;
        MMI32 view_grid;
        int drawing, repaint;
    } MMStudioPresentation;
    typedef struct MMStudioPresentationView
    {
        MMPixelRect native, viewport, counters[2];
        MMI32 scale, grid;
        MMU32 movie_serial;
    } MMStudioPresentationView;
    typedef struct MMStudioPresentationServices
    {
        void *context;
        /* Resolve supplies scale even without a live view. Empty counter
         * rectangles are ignored. Allocate transfers a port only on success. */
        int (*resolve)(void *, MMI32 *scale);
        int (*describe)(void *, MMStudioPresentationView *);
        int (*allocate)(void *, const MMPixelRect *, void **);
        void (*release)(void *port);
        void (*clear)(void *);
        /* Even a partial or failed lock is followed by unlock. */
        int (*lock)(void *, void *snapshot, MMPixelSurface *canvas, MMPixelSurface *previous);
        void (*unlock)(void *);
        int (*refresh_movie)(void *, MMU32 *serial);
        int (*draw)(void *, void *port, const MMPixelRect *scaled, const MMPixelRect *dirty);
        int (*publish)(void *, void *port, const MMPixelRect *scaled, MMU32 serial);
    } MMStudioPresentationServices;
    /* Zero-initialize the cache. Draw may re-enter the presentation. Dispose
     * after withdrawing the borrowed pixels from the host. */
    int mm_studio_present(MMStudioPresentation *, int transitioning, const MMStudioPresentationServices *);
    void mm_studio_presentation_dispose(MMStudioPresentation *, void (*release)(void *));

    typedef struct MMStudioTransitionServices
    {
        void *context;
        void (*clear_presentation)(void *); /* Optional when the host displays the native canvas. */
        int (*workspace)(void *, MMPixelRect *);
        int (*copy)(void *, const MMPixelRect *source, const MMPixelRect *destination);
        int (*transition)(void *, const MMPixelRect *source, const MMPixelRect *destination);
    } MMStudioTransitionServices;
    /* A pending transition suspends scaled presentation while the host draws.
     * Equal-sized rectangles let an animated transition split the copy across
     * the workspace. A copy wholly outside it leaves the transition pending.
     * Negative callback results stop dispatch and restore the active flag. */
    int mm_studio_transition_copy(int *active, MMI32 kind, const MMPixelRect *source,
                                  const MMPixelRect *destination, const MMStudioTransitionServices *);

    struct MMDocumentViews;
    struct MMMovieWorldServices;
    typedef enum MMMovieViewRefresh
    {
        MM_MOVIE_REFRESH_VIEWS, MM_MOVIE_REFRESH_SCROLLBARS, MM_MOVIE_REFRESH_RENDERED
    } MMMovieViewRefresh;
    typedef enum MMMovieViewRefreshEffect
    {
        MM_MOVIE_REFRESH_UPDATE_SCROLLBARS, MM_MOVIE_REFRESH_CAPTURE_DEBUG,
        MM_MOVIE_REFRESH_ACTIVE_VIEW, MM_MOVIE_REFRESH_INVALIDATE
    } MMMovieViewRefreshEffect;
    typedef struct MMMovieViewRefreshRequest
    {
        void *view, *active;
        int damage_mode;
    } MMMovieViewRefreshRequest;
    typedef struct MMMovieViewRefreshServices
    {
        void *context;
        /* ACTIVE_VIEW publishes the view currently active, or null.
         * CAPTURE_DEBUG may have no effect. Negative status stops dispatch.
         * The movie and list stay alive while callbacks run. Entries are
         * read live, and a view is borrowed only through the current step. */
        int (*call)(void *, MMMovieViewRefreshEffect, MMMovieViewRefreshRequest *);
        const struct MMMovieWorldServices *world;
        /* Borrow the graphics target from the current document view. */
        void *(*screen_view)(void *view);
    } MMMovieViewRefreshServices;
    int mm_movie_refresh_views(const struct MMDocumentViews *, MMMovieViewRefresh, const MMMovieViewRefreshServices *);

    typedef enum MMMovieObjectQueryEffect
    {
        MM_MOVIE_QUERY_FIND_ACTOR, MM_MOVIE_QUERY_FIND_TEXT,
        MM_MOVIE_QUERY_ACTOR_GEOMETRY, MM_MOVIE_QUERY_PICK_ACTOR, MM_MOVIE_QUERY_TEXT_ORIGIN
    } MMMovieObjectQueryEffect;
    typedef struct MMMovieObjectQueryRequest
    {
        MMI32 id, x, y;
        void *object, *picked;
        MMPixelRect bounds;
    } MMMovieObjectQueryRequest;
    typedef struct MMMovieObjectQueryServices
    {
        void *context;
        /* FIND publishes the object, PICK publishes the frontmost actor, and
         * geometry callbacks return zero for invisible objects. Negative status
         * stops the query. */
        int (*call)(void *, MMMovieObjectQueryEffect, MMMovieObjectQueryRequest *);
    } MMMovieObjectQueryServices;
    /* Null services represent a missing scene. Writes 0/1 for existence or
     * packed coordinates/-1 for location. A negative return is a host error. */
    int mm_movie_query_object(int actor, int location, MMI32 id, MMU32 ticks,
                              const MMMovieObjectQueryServices *, MMI32 *result);

    typedef struct MMMovieViewState
    {
        long width, height, tool;
        int respect_ground, text_mode, mouse_down_seen, listener_over_scene, pause_until_click;
        MMTag tool_tag;
        MMPixelRect text_frame;
        MMMovieViewFrameCache frame_cache;
        void *tool_template;
        void *listener_actor;
        MMMoviePointerState pointer;
        MMMovieActorDrag drag;
        MMActorPlacementState placement;
        MMActorRecordGesture recording;
        MMSceneActorPointer selection;
    } MMMovieViewState;
    typedef struct MMMovieViewReleaseServices
    {
        void (*release_port)(void *);
        const MMTagServices *tags;
        const MMActorDragUndoServices *undo;
        const MMActorOwnerServices *actors;
    } MMMovieViewReleaseServices;
    /* Set defaults after registration and before activation. The transient
     * edit records belong to the view and start zero-initialized. */
    void mm_movie_view_init(MMMovieViewState *, long width, long height);
    typedef enum MMMovieMovementPlane { MM_MOVIE_MOVEMENT_XZ, MM_MOVIE_MOVEMENT_XY } MMMovieMovementPlane;
    void mm_movie_view_set_movement_plane(MMMovieViewState *, MMMovieMovementPlane);
    /* Retain the incoming local cache before releasing the previous one.
     * A null or invalid tag clears the tool. An incoming local tag must
     * already be open. Tag lifetime callbacks cannot re-enter the view. */
    void mm_movie_view_set_tool_tag(MMMovieViewState *, const MMTag *, const MMTagServices *);
    /* Release view-owned resources before base document-view teardown. */
    void mm_movie_view_dispose(MMMovieViewState *, const MMMovieViewReleaseServices *);

    typedef enum MMMovieViewDrawOperation
    {
        MM_MOVIE_DRAW_FILL_MARGIN, MM_MOVIE_DRAW_FILL_EMPTY,
        MM_MOVIE_DRAW_TEXT_FRAME,
        MM_MOVIE_DRAW_READ_POSE, MM_MOVIE_DRAW_POSE_LABEL
    } MMMovieViewDrawOperation;
    typedef struct MMMovieViewDrawRequest
    {
        MMPixelRect bounds;
        MMActorPoint pose;
        MMI32 x, y;
    } MMMovieViewDrawRequest;
    typedef struct MMMovieViewDrawServices
    {
        void *context;
        /* READ_POSE returns 1 and writes the live fixed-point origin if
         * the selection has a body. POSE_LABEL receives whole world units.
         * A negative host error stops drawing. */
        int (*call)(void *, MMMovieViewDrawOperation, MMMovieViewDrawRequest *);
        const struct MMMovieWorldServices *world;
        void *destination; /* The host applies the graphics destination's clip. */
    } MMMovieViewDrawServices;
    int mm_movie_view_draw(const MMMovieViewState *, const MMPixelRect *clip, int show_pose,
                           const MMMovieViewDrawServices *);

    typedef struct MMMovieViewUndoServices
    {
        void *context;
        int (*cue)(void *, MMMovieViewTool);
        int (*replay)(void *, int redo);
        int (*notify)(void *, int mode);
        int (*redraw)(void *);
    } MMMovieViewUndoServices;
    /* Consume the command even if replay finds no entry or declines it.
     * Read the live history after replay. Negative host errors stop dispatch. */
    int mm_movie_view_undo(const MMDocumentUndo *, int redo, const MMMovieViewUndoServices *);

    typedef enum MMMovieToolOperation
    {
        MM_MOVIE_TOOL_FIND_SCENE, MM_MOVIE_TOOL_READ_SELECTION, MM_MOVIE_TOOL_READ_TEMPLATE,
        MM_MOVIE_TOOL_MISSING_TEMPLATE, MM_MOVIE_TOOL_UNKNOWN,
        MM_MOVIE_TOOL_END_TIMING, MM_MOVIE_TOOL_RESTORE_TIMING, MM_MOVIE_TOOL_HIGHLIGHT,
        MM_MOVIE_TOOL_INVALIDATE, MM_MOVIE_TOOL_RESELECT_ACTOR, MM_MOVIE_TOOL_RESELECT_TEXT,
        MM_MOVIE_TOOL_SET_TEXT_FORMAT, MM_MOVIE_TOOL_TEXT_SOUND
    } MMMovieToolOperation;
    typedef struct MMMovieToolRequest
    {
        void *scene, *actor, *text, *actor_template;
        long tool;
    } MMMovieToolRequest;
    typedef struct MMMovieToolServices
    {
        void *context;
        /* Lookups publish borrowed handles. Restore-timing returns 1 when
         * highlighting and invalidation are needed. A formatting refusal
         * still plays the cue. Negative host errors stop the transition. */
        int (*call)(void *, MMMovieToolOperation, MMMovieToolRequest *);
    } MMMovieToolServices;
    int mm_movie_view_set_tool(MMMovieViewState *, long tool, const MMMovieToolServices *);

    enum
    {
        MM_MOVIE_HOVER_COMMAND = 1,
        MM_MOVIE_HOVER_SHIFT = 2
    };
    typedef struct MMMovieHoverInput
    {
        long x, y;
        unsigned modifiers;
    } MMMovieHoverInput;
    typedef enum MMMovieHoverOperation
    {
        MM_MOVIE_HOVER_HAS_SCENE, MM_MOVIE_HOVER_IS_PLAYING, MM_MOVIE_HOVER_HIT_ACTOR, MM_MOVIE_HOVER_CURSOR,
        MM_MOVIE_HOVER_CLIPBOARD, MM_MOVIE_HOVER_ROUTE_ONLY, MM_MOVIE_HOVER_RELEASE_CLIPBOARD,
        MM_MOVIE_HOVER_STOP_SOUND, MM_MOVIE_HOVER_REPLAY_ACTOR,
        MM_MOVIE_HOVER_PLAY_SOUND, MM_MOVIE_HOVER_UNKNOWN
    } MMMovieHoverOperation;
    typedef struct MMMovieHoverRequest
    {
        void *actor, *document;
        long x, y, cursor;
    } MMMovieHoverRequest;
    typedef struct MMMovieHoverServices
    {
        void *context;
        /* Hit testing publishes a borrowed actor. A successful clipboard
         * probe publishes one owned document. Replay returning 0 is
         * nonfatal. Negative host errors stop the sequence. */
        int (*call)(void *, MMMovieHoverOperation, MMMovieHoverRequest *);
        /* Bind the scene open at the time of Listener replay. */
        int (*with_scene)(void *, MMSceneRuntimeApply, void *);
    } MMMovieHoverServices;
    /* Hover returns 0 when the placement tool handles the pointer elsewhere.
     * Roll-off clears the Listener's scene latch and keeps its last actor. */
    int mm_movie_view_hover(MMMovieViewState *, const MMMovieHoverInput *, const MMMovieHoverServices *);
    int mm_movie_view_roll_off(MMMovieViewState *, const MMMovieHoverServices *);

    typedef enum MMMovieKeyRepeatSetting
    {
        MM_MOVIE_KEY_REPEAT_DELAY, MM_MOVIE_KEY_REPEAT_SPEED
    } MMMovieKeyRepeatSetting;
    typedef struct MMMovieKeyRepeat
    {
        MMU32 saved_delay, saved_speed;
        int restore_delay, restore_speed;
    } MMMovieKeyRepeat;
    typedef struct MMMovieKeyRepeatServices
    {
        void *context;
        void (*filter)(void *, int slow);
        int (*read)(void *, MMMovieKeyRepeatSetting, MMU32 *);
        int (*write)(void *, MMMovieKeyRepeatSetting, MMU32);
        MMU32 slow_delay, slow_speed;
    } MMMovieKeyRepeatServices;
    /* A host with its own repeat filter needs no saved settings. A host that
     * changes system settings supplies read/write and a zero-initialized,
     * application-wide state. Failed restorations remain pending for retry. */
    int mm_movie_key_repeat_set(MMMovieKeyRepeat *, int slow, int normal, const MMMovieKeyRepeatServices *);

    typedef enum MMMovieTrackOperation
    {
        MM_MOVIE_TRACK_EXPECT_FREE, MM_MOVIE_TRACK_EXPECT_SELF, MM_MOVIE_TRACK_CAPTURE,
        MM_MOVIE_TRACK_CONFINE, MM_MOVIE_TRACK_SAMPLE_CLOCK, MM_MOVIE_TRACK_SLOW_KEYS,
        MM_MOVIE_TRACK_DOWN, MM_MOVIE_TRACK_DRAG, MM_MOVIE_TRACK_UP,
        MM_MOVIE_TRACK_DISCARD_UNDO, MM_MOVIE_TRACK_RELEASE,
        MM_MOVIE_TRACK_UNCONFINE, MM_MOVIE_TRACK_REFRESH_POSE, MM_MOVIE_TRACK_RESTORE_KEYS
    } MMMovieTrackOperation;
    typedef struct MMMovieTrackServices
    {
        void *context;
        /* The host capture manager supplies the ownership checks. UP returns
         * 0 while an actor is still floating, or 1 to finish tracking.
         * Negative host errors stop dispatch. */
        int (*call)(void *, MMMovieTrackOperation);
    } MMMovieTrackServices;
    int mm_movie_view_track_mouse(const MMMovieViewState *, int initial_down, int held, const MMMovieTrackServices *);
    int mm_movie_view_handoff_tracking(const MMMovieTrackServices *);

    typedef enum MMMoviePlacementOperation
    {
        MM_MOVIE_PLACE_SELECTED_ACTOR, MM_MOVIE_PLACE_HIDE_CURSOR, MM_MOVIE_PLACE_SHOW_CURSOR,
        MM_MOVIE_PLACE_WARP_CENTER, MM_MOVIE_PLACE_SET_TOOL, MM_MOVIE_PLACE_NEW_ACTOR, MM_MOVIE_PLACE_ANNOUNCE_TOOL
    } MMMoviePlacementOperation;
    typedef struct MMMoviePlacementRequest
    {
        void *actor;
        long tool;
    } MMMoviePlacementRequest;
    typedef struct MMMoviePlacementServices
    {
        void *context;
        const MMMovieTrackServices *tracking;
        const MMActorOwnerServices *actors;
        const MMActorPlacementEditServices *edit;
        /* Selection publishes a borrowed actor. Negative host errors stop
         * dispatch. Placement itself owns the actor after binding. */
        int (*call)(void *, MMMoviePlacementOperation, MMMoviePlacementRequest *);
    } MMMoviePlacementServices;
    int mm_movie_view_begin_placement(MMMovieViewState *, int entire_scene, MMActorTrackEdit *entrance,
                                      const MMMoviePlacementServices *);
    int mm_movie_view_end_placement(MMMovieViewState *, const MMMoviePlacementServices *);

    typedef enum MMMoviePressOperation
    {
        MM_MOVIE_PRESS_RESET_SELECTION, MM_MOVIE_PRESS_IS_PLAYING, MM_MOVIE_PRESS_HAS_SCENE,
        MM_MOVIE_PRESS_PICK_ACTOR, MM_MOVIE_PRESS_REMEMBER_POINTER,
        MM_MOVIE_PRESS_BAD_SCENE_SOUND,
        MM_MOVIE_PRESS_ACTOR_CLICKED, MM_MOVIE_PRESS_OPEN_LISTENER, MM_MOVIE_PRESS_UI_SOUND,
        MM_MOVIE_PRESS_REMOVE_SCENE, MM_MOVIE_PRESS_UPDATE_ROLL_CALL, MM_MOVIE_PRESS_SCENE_REMOVED,
        MM_MOVIE_PRESS_INVALIDATE_BARS, MM_MOVIE_PRESS_REMOVE_ACTOR, MM_MOVIE_PRESS_CHOP_SCENE,
        MM_MOVIE_PRESS_CLIPBOARD, MM_MOVIE_PRESS_DESELECT_TEXT, MM_MOVIE_PRESS_FREEZE_TIME,
        MM_MOVIE_PRESS_HIGHLIGHT_ACTOR, MM_MOVIE_PRESS_HIDE_CURSOR, MM_MOVIE_PRESS_CAPTURE_DRAG_UNDO,
        MM_MOVIE_PRESS_NORMALIZE_ROTATION, MM_MOVIE_PRESS_NORMALIZE_SIZE, MM_MOVIE_PRESS_READ_TEMPLATE,
        MM_MOVIE_PRESS_START_RECORDING, MM_MOVIE_PRESS_SELECT_ACTOR, MM_MOVIE_PRESS_OPEN_ACTION,
        MM_MOVIE_PRESS_COSTUME, MM_MOVIE_PRESS_ACTOR_EASEL,
        MM_MOVIE_PRESS_UNKNOWN, MM_MOVIE_PRESS_SOUNDS_ENABLED, MM_MOVIE_PRESS_PLAY_SOUND,
        MM_MOVIE_PRESS_CLEAR_SOUND, MM_MOVIE_PRESS_MARK_VIEWS
    } MMMoviePressOperation;
    typedef struct MMMoviePressInput
    {
        MMI32 x, y;
        unsigned modifiers; /* MM_RECORD_GESTURE_SHIFT and MM_RECORD_GESTURE_COMMAND */
    } MMMoviePressInput;
    typedef struct MMMoviePressRequest
    {
        MMSceneActorPointerInput pointer;
        void *actor, *actor_template;
        MMI32 part;
        unsigned modifiers;
        int with_modifiers, transform, backwards, clipboard, paste_hit;
    } MMMoviePressRequest;
    typedef struct MMMoviePressServices
    {
        void *context;
        const MMMovieTrackServices *tracking;
        /* PICK_ACTOR and READ_TEMPLATE publish borrowed handles. Boolean
         * edit refusals are nonfatal. ACTOR_EASEL returns whether it changed
         * the movie. Negative host errors stop the sequence. */
        int (*call)(void *, MMMoviePressOperation, MMMoviePressRequest *);
        MMMovieEditScope with_edit;
    } MMMoviePressServices;
    int mm_movie_view_actor_pointer_tool(long tool);
    int mm_movie_view_mouse_down(MMMovieViewState *, const MMMoviePressInput *, const MMMoviePressServices *);

    struct MMPixelRect;
    void mm_movie_view_anchor_pointer(MMMovieViewState *, MMI32 x, MMI32 y);
    void mm_movie_view_center_pointer(MMMovieViewState *);
    /* Anchor at the sample or recenter near an edge. Returns 1 when the
     * host needs to warp the physical cursor to the new anchor. */
    int mm_movie_view_adjust_pointer(MMMovieViewState *, MMI32 x, MMI32 y, const struct MMPixelRect *bounds);

    typedef struct MMMovieActorDragInput
    {
        int tool, command, shift, ground;
        MMActorPoint mouse, world;
    } MMMovieActorDragInput;
    struct MMActorGroupTransformServices;
    typedef struct MMMovieActorDragServices
    {
        const struct MMSceneSelectionServices *selection;
        const struct MMActorGroupTransformServices *actors;
        const MMMovieEditServices *movie;
        const MMActorDragUndoServices *undo;
        void *view;
        void (*adjust_cursor)(void *);
        void (*size_sound)(void *, int alternate);
        void (*world_dirty)(void *);
        void (*mark_views)(void *);
    } MMMovieActorDragServices;
    /* Use the pending undo and pivot captured on pointer down. Start each
     * resize or squash gesture with size_direction zero. View services run
     * synchronously in the original cursor, sound and invalidation order. */
    void mm_movie_actor_drag_sample(MMMovieActorDrag *, const MMMovieActorDragInput *,
                                    const MMMovieActorDragServices *);

    typedef enum MMMovieDragOperation
    {
        MM_MOVIE_DRAG_IS_PLAYING, MM_MOVIE_DRAG_IS_MINIMIZED, MM_MOVIE_DRAG_HAS_SCENE,
        MM_MOVIE_DRAG_RESOLVE_SELECTION, MM_MOVIE_DRAG_SELECTED_ACTOR, MM_MOVIE_DRAG_CLOCK,
        MM_MOVIE_DRAG_DEPTH_KEYS, MM_MOVIE_DRAG_CAMERA, MM_MOVIE_DRAG_PLACE_ACTOR,
        MM_MOVIE_DRAG_WORLD_DIRTY, MM_MOVIE_DRAG_MARK_VIEWS,
        MM_MOVIE_DRAG_ADJUST_POINTER, MM_MOVIE_DRAG_TRANSFORM, MM_MOVIE_DRAG_RECORD,
        MM_MOVIE_DRAG_UPDATE_SCROLLBARS, MM_MOVIE_DRAG_RECORD_CANCELLED, MM_MOVIE_DRAG_UNKNOWN
    } MMMovieDragOperation;
    typedef struct MMMovieDragInput
    {
        MMI32 x, y;
        unsigned modifiers, press_modifiers; /* MM_RECORD_GESTURE_* */
    } MMMovieDragInput;
    struct MMBackgroundCameraState;
    typedef struct MMMovieDragRequest
    {
        MMSceneActorPointerInput pointer;
        MMMovieActorDragInput sample;
        const struct MMActorOwner *actor;
        struct MMBackgroundCameraState *camera;
        MMU32 tick;
        unsigned modifiers;
        int up, down;
    } MMMovieDragRequest;
    typedef struct MMMovieDragServices
    {
        void *context;
        int keyboard_depth;
        /* Selection and camera reads publish borrowed pointers. A resolved
         * selection can consume the sample. RECORD returns the gesture result.
         * Negative host errors stop the sequence. */
        int (*call)(void *, MMMovieDragOperation, MMMovieDragRequest *);
    } MMMovieDragServices;
    int mm_movie_view_mouse_drag(MMMovieViewState *, const MMMovieDragInput *, const MMMovieDragServices *);
    int mm_movie_view_record_template_matches(const MMMovieViewState *, const struct MMTemplateOwner *);

    typedef enum MMMovieMouseUpOperation
    {
        MM_MOVIE_MOUSE_UP_RESOLVE_SELECTION, MM_MOVIE_MOUSE_UP_CLEAR_MODIFIERS,
        MM_MOVIE_MOUSE_UP_RESUME_PLAYBACK,
        MM_MOVIE_MOUSE_UP_IS_PLAYING, MM_MOVIE_MOUSE_UP_STOP_UI_SOUND, MM_MOVIE_MOUSE_UP_READ_SCENE,
        MM_MOVIE_MOUSE_UP_SELECTED_ACTOR, MM_MOVIE_MOUSE_UP_ACTOR_CLICKED, MM_MOVIE_MOUSE_UP_SET_COMPOSE,
        MM_MOVIE_MOUSE_UP_ANNOUNCE_COMPOSE, MM_MOVIE_MOUSE_UP_FINISH_PLACEMENT, MM_MOVIE_MOUSE_UP_WARP_CENTER,
        MM_MOVIE_MOUSE_UP_WARP_ACTOR, MM_MOVIE_MOUSE_UP_SHOW_CURSOR, MM_MOVIE_MOUSE_UP_ACTOR_PLACED,
        MM_MOVIE_MOUSE_UP_READ_TEMPLATE, MM_MOVIE_MOUSE_UP_COMMIT_RECORDING, MM_MOVIE_MOUSE_UP_INVALIDATE_BARS,
        MM_MOVIE_MOUSE_UP_RECORDING_STOPPED, MM_MOVIE_MOUSE_UP_CAPTURE_TIMING_UNDO, MM_MOVIE_MOUSE_UP_WORLD_DIRTY,
        MM_MOVIE_MOUSE_UP_MARK_VIEWS, MM_MOVIE_MOUSE_UP_START_SOONER_LATER, MM_MOVIE_MOUSE_UP_UNKNOWN,
        MM_MOVIE_MOUSE_UP_FIND_ACTOR, MM_MOVIE_MOUSE_UP_CANCEL_RECORDING
    } MMMovieMouseUpOperation;
    typedef struct MMMovieMouseUpRequest
    {
        void *scene, *actor;
        const struct MMTemplateOwner *actor_template;
        MMI32 x, y, actor_id;
    } MMMovieMouseUpRequest;
    typedef struct MMMovieMouseUpServices
    {
        void *context;
        const MMMovieTrackServices *tracking;
        /* Selection resolution returns whether it toggled membership. Scene,
         * actor and template reads publish borrowed handles. A placement
         * can be refused. Negative host errors stop dispatch. */
        int (*call)(void *, MMMovieMouseUpOperation, MMMovieMouseUpRequest *);
    } MMMovieMouseUpServices;
    /* Finish release and roll back any unfinished recording. Returns 0 while
     * placing an actor before the first press, or 1 to end capture. */
    int mm_movie_view_mouse_up(MMMovieViewState *, MMI32 x, MMI32 y, const MMMovieMouseUpServices *);

    enum
    {
        MM_MOVIE_KEY_ESCAPE = 0x1B,
        MM_MOVIE_KEY_COMMAND = 1,
        MM_MOVIE_KEY_SHIFT = 2
    };
    typedef struct MMMovieKeyServices
    {
        void *context;
        const MMSceneTagEditServices *tag_edits;
        /* Selection publishes the active scene's borrowed services. Zero
         * means no scene. Negative host errors stop dispatch. */
        int (*selection)(void *, MMSceneSelectionServices *);
        int (*warp_to_actor)(void *, void *actor);
        int (*mark_world)(void *);
    } MMMovieKeyServices;
    /* Return 1 for a recognized shortcut even when it has no target, or
     * 0 to let the caller forward the original key to its base handler. */
    int mm_movie_view_key(const MMMovieViewState *, MMI32 key, unsigned modifiers, const MMMovieKeyServices *);

    enum
    {
        MM_MOVIE_CLIP_UNKNOWN,
        MM_MOVIE_CLIP_CUT,
        MM_MOVIE_CLIP_COPY,
        MM_MOVIE_CLIP_PASTE,
        MM_MOVIE_CLIP_ROUTE,
        MM_MOVIE_CLIP_CUT_TOOL,
        MM_MOVIE_CLIP_COPY_TOOL,
        MM_MOVIE_CLIP_PASTE_TOOL,
        MM_MOVIE_CLIP_SHIFT_CUT,
        MM_MOVIE_CLIP_SHIFT_COPY
    };
    enum
    {
        MM_MOVIE_CLIP_ACTOR,
        MM_MOVIE_CLIP_TEXT_BOX
    };
    enum
    {
        MM_MOVIE_CLIP_NO_ACTOR,
        MM_MOVIE_CLIP_NO_SCENE,
        MM_MOVIE_CLIP_UNSUPPORTED,
        MM_MOVIE_CLIP_BAD_COMMAND
    };
    typedef struct MMMovieClipboardServices
    {
        void *context;
        void *(*scene)(void *);
        int (*text_mode)(void *), (*shift)(void *);
        void (*set_shift)(void *, int);
        void *(*selected_text)(void *scene), *(*selected_actor)(void *scene);
        int (*text_visible)(void *text), (*text_selected)(void *text), (*actor_visible)(void *actor);
        int (*empty)(void *), (*format)(void *, int kind, void **owned);
        int (*route_only)(void *document);
        void *(*copy_actor)(void *actor, int route_only, int through_scene_end);
        void (*publish)(void *, void *document), (*release)(void *document);
        int (*scene_sounds_enabled)(void *scene);
        void (*scene_sounds)(void *scene, int enabled);
        int (*delete_actor)(void *actor, int through_scene_end);
        struct MMMovieSaveState *save_state;
        void (*invalidate)(void *);
        void (*paste_actor)(void *, void *document);
        int (*with_text_paste)(void *, void *scene, void *document, MMTextBoxPasteApply);
        void (*enable_text)(void *);
        void (*cue)(void *, int tool), (*set_tool)(void *, int tool);
        void (*queue_text)(void *, void *text), (*queue_generic)(void *, int command);
        void (*diagnostic)(void *, int);
    } MMMovieClipboardServices;

    /* The host translates command/tool IDs and forwards queued native commands.
     * A successful format with an out pointer and each successful copy_actor
     * return one owned document reference. Publish retains the document.
     * Scene, selection and pointer hit are borrowed synchronous handles. */
    void mm_movie_clipboard_command(int command, const MMMovieClipboardServices *);
    void mm_movie_clipboard_click(int tool, int hit_actor, const MMMovieClipboardServices *);

    /* Initialized, stable owners/handles and synchronous non-reentrant services
     * are required. Scene edits/selected edits require a current scene; selected
     * actor edits require a selected actor. Time edits return failure when
     * there is no open scene or primary actor. Getter/result tags are borrowed.
     * Costume and sound requests require a tag.
     * new_actor returns one reference. Placement undo takes ownership
     * of the reset actor snapshot. Scene-add/paste/undo manage their own retains.
     * Callbacks for Scene/Actor operations may use the existing C controllers and
     * publish their documented state. No implicit rollback of failed edits occurs.
     * Path-paste rereads selection after capture, paste and failed undo creation.
     * It restores only after undo creation fails. Offstage choice retains its two
     * selection notifications, roll-call refresh and snapshot transfer.
     * Sound defaults are fetched/released only when either field is missing
     * (volume -1, style 0). Scene creation removes its new scene after background/
     * undo failure, but preserves preceding title, sound and mutation prefixes.
     * Common undo publishes movie/scene/frame before committing and notifying. */
    typedef enum MMMovieActorCommand
    {
        MM_MOVIE_ACTOR_SELECTED, MM_MOVIE_ACTOR_CHOOSE, MM_MOVIE_ACTOR_INSERT,
        MM_MOVIE_ACTOR_STAGE, MM_MOVIE_ACTOR_REMOVE
    } MMMovieActorCommand;
    typedef struct MMMovieActorRequest
    {
        MMMovieActorCommand command;
        MMI32 id;
        const MMTag *tag;
    } MMMovieActorRequest;
    /* SELECTED returns the bound scene's primary actor ID or -1. Other
     * commands return success. STAGE uses the primary selection for ID -1. */
    MMI32 mm_movie_actor_command(const MMMovieActorRequest *, const MMMovieEditServices *);
    MMI32 mm_movie_actor_command_in_scene(const MMMovieActorRequest *, const struct MMSceneContentServices *,
                                         const MMMovieEditServices *);
    int mm_movie_edit_actor(int kind, const MMMovieEditRequest *, const MMMovieEditServices *);
    /* A successful Listener acceptance clears the movie history, including
     * when the user accepts without editing any sound. */
    int mm_movie_step_actor_time(MMI32 frames, const MMMovieEditServices *);
    int mm_movie_edit_scene(int kind, const MMMovieEditRequest *, const MMMovieEditServices *);
    struct MMActorClipboard;
    /* Borrow the clipboard, live scene and save services through placement,
     * counted rename and removal on rename failure. Route paste keeps the
     * selected actor captured at entry as its transaction target. */
    int mm_movie_paste_actor_clipboard(const struct MMActorClipboard *, MMMovieSceneScope,
                                       const MMMovieEditServices *);
    int mm_movie_add_background(const MMTag *, const MMMovieEditServices *);
#ifdef __cplusplus
}
#endif
#endif
