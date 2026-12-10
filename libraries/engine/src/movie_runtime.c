/* Live movie lifecycle converted from engine/movie.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/movie_runtime.h"
#include "mm/document_views.h"
#include "mm/movie_edit.h"
#include "mm/scene_control.h"
#include "mm/scene_runtime.h"
#include "mm/scene_selection.h"

void mm_movie_runtime_set_ref(void **slot, void *value, void (*retain)(void *), void (*release)(void *))
{
    if (*slot == value)
        return;
    if (*slot)
        release(*slot);
    *slot = value;
    if (value)
        retain(value);
}

typedef struct MovieOpen
{
    const MMMovieRuntimeServices *services;
    MMMovieRuntime *runtime;
    void *client, *path;
    MMU32 root;
    int half, entered;
} MovieOpen;

static int open_in_scope(void *context, const MMMovieSceneServices *scenes)
{
    MovieOpen *request = context;
    const MMMovieRuntimeServices *s = request->services;
    const MMMovieSaveServices *save = scenes->working_save;
    MMMovieRuntime *runtime = request->runtime;
    MMMovieState *movie = scenes->movie;
    void *path = request->path;
    void *working = path, *title_path;
    MMTagList tags;
    int bundled, busy = 0, ok = 0;
    request->entered = 1;
    bundled = save->is_vmm(path);
    if (bundled && (!s->prepare_container || !s->container_working_path))
    {
        save->bad_file(save->context);
        goto done;
    }
    if (s->prepare_container &&
        !s->prepare_container(s->context, path, s->container_working_path, &bundled, &save->state->container))
        goto done;
    if (bundled)
    {
        if (!s->container_working_path || !save->state->container.document)
        {
            save->bad_file(save->context);
            goto done;
        }
        working = s->container_working_path;
        save->copy_filename(save->context, save->container_name, path);
        save->state->containerNamed = 1;
    }
    if (!s->init_undo(s->context) || (!working && !mm_movie_init_actors(movie, s->owner)))
        goto done;
    runtime->world = s->create_world(s->context, request->client, request->half);
    if (!runtime->world)
        goto done;
    mm_frame_sound_queue_prepare(&runtime->sounds);
    if (!mm_frame_sound_queue_open_owners(&runtime->sounds, s->sound_allocator, s->sound_trash, &s->sound_output))
    {
        mm_frame_sound_queue_close(&runtime->sounds);
        goto done;
    }
    mm_movie_runtime_set_ref(&runtime->client, request->client, s->retain, s->release);
    if (!working)
        return 1;

    save->long_op(save->context, 1);
    busy = 1;
    if (!mm_movie_load(movie, working, request->root, s->owner))
        goto done;
    if (!mm_movie_save_bind(working, save))
    {
        s->missing_saved_file(s->context);
        goto done;
    }
    if (save->source_names)
        mm_source_names_merge_movie(save->source_names, movie->session, s->source_name_convert, s->context,
                                    s->invalid_source_id);
    if (!mm_movie_save_tags(&tags, save))
        goto done;
    ok = s->cache_tags(s->context, &tags);
    mm_tag_list_dispose(&tags);
    if (ok)
    {
        title_path = save->state->containerNamed ? save->container_name : working;
        save->update_title(save->context, title_path);
        if (save->state->containerNamed)
            save->state->readOnly = save->read_only(save->context, title_path);
    }
done:
    if (!ok)
        s->discard_document(s->context);
    if (busy)
        save->long_op(save->context, 0);
    return ok;
}

int mm_movie_runtime_open(MMMovieRuntime *runtime, void *client, void *path, MMU32 root, int half,
                          const MMMovieRuntimeServices *s)
{
    MovieOpen request;
    int result;
    request.services = s;
    request.runtime = runtime;
    request.client = client;
    request.path = path;
    request.root = root;
    request.half = half;
    request.entered = 0;
    result = s->with_scenes(s->context, open_in_scope, &request);
    if (request.entered)
        return result;
    s->discard_document(s->context);
    return result < 0 ? result : 0;
}

typedef struct MovieDispose
{
    const MMMovieRuntimeServices *services;
    MMMovieRuntime *runtime;
    MMPlaybackState *playback;
} MovieDispose;

static int dispose_in_scope(void *context, const MMMovieSceneServices *scenes)
{
    const MovieDispose *request = context;
    const MMMovieRuntimeServices *s = request->services;
    const MMMovieSaveServices *save = scenes->working_save;
    MMMovieRuntime *runtime = request->runtime;
    MMPlaybackState *playback = request->playback;
    MMMovieContainer *container = &save->state->container;
    if (runtime->transport.paused)
        s->resume_audio(s->context);
    runtime->transport.paused = 0;

    mm_movie_release_resources(scenes->movie, s->owner);
    mm_movie_save_release(0, save);
    if (playback->playing)
    {
        s->stop_playback(runtime->client);
        mm_playback_restore_volume(playback, s->context, s->audio_fades_disabled, s->set_volume);
    }
    if (runtime->client)
        s->update_roll_call(runtime->client);
    if (scenes->state->open)
        mm_movie_scene_close_open(scenes);
    mm_movie_clear_actors(scenes->movie, s->owner);

    mm_movie_runtime_set_ref(&runtime->client, NULL, s->retain, s->release);
    mm_movie_runtime_set_ref(&runtime->world, NULL, s->retain, s->release);
    mm_frame_sound_queue_close(&runtime->sounds);
    mm_movie_runtime_set_ref(&runtime->thumbnail_palette, NULL, s->retain, s->release);
    if (container->document)
    {
        void *document = container->document;
        const MMMovieContainerServices *services = container->services;
        container->document = NULL;
        container->services = NULL;
        services->release(document);
    }
    mm_movie_save_dispose_paths(save->state);
    return 1;
}

void mm_movie_runtime_dispose(MMMovieRuntime *runtime, MMPlaybackState *playback, const MMMovieRuntimeServices *s)
{
    MovieDispose request;
    request.services = s;
    request.runtime = runtime;
    request.playback = playback;
    s->with_scenes(s->context, dispose_in_scope, &request);
}

static void clear_wait(MMPlaybackState *state)
{
    state->pausing = 0;
    state->scrolling = 0;
    state->wait = MM_PLAYBACK_WAIT_NONE;
}

static void *stop_scene(const MMAlarmPlaybackServices *s, int required)
{
    void *open = s->scenes->open;
    if (!open && required && s->invalid_stop_scene)
        s->invalid_stop_scene(s->context);
    return open;
}

int mm_alarm_playback_set_paused(MMAlarmPlayback *clock, MMPlaybackState *state, int paused,
                                 const MMAlarmPlaybackServices *s)
{
    if (clock->paused == paused || (paused && !state->playing))
        return 1;
    clock->paused = paused;
    if (paused)
    {
        mm_frame_pacer_pause(&clock->pacer, s->wall_time(s->context));
        clock->paused_clock = s->clock_time(s->context);
        s->stop_clock(s->context);
        s->pause_audio(s->context, 1);
    }
    else
    {
        mm_frame_pacer_resume(&clock->pacer, s->wall_time(s->context));
        s->pause_audio(s->context, 0);
        if (state->playing)
        {
            s->start_clock(s->context, clock->paused_clock);
            /* A callback queued before pausing may have consumed its alarm. */
            if (clock->resume_render && !s->set_alarm(s->context, 0, 0))
                state->stopRequested = 1;
        }
        clock->resume_render = 0;
    }
    return mm_movie_refresh_views(s->views, MM_MOVIE_REFRESH_VIEWS, s->refresh);
}

static int stop_playback(MMAlarmPlayback *clock, MMPlaybackState *state, int alarm_failed,
                          const MMAlarmPlaybackServices *s)
{
    void *p = s->context;
    void *open;
    int status;
    s->effect(p, MM_ALARM_ENABLE_ACCELERATORS, 0);
    if (!alarm_failed)
    {
        s->stop_clock(p);
        s->effect(p, MM_ALARM_REMOVE, 0);
        clock->pacer.pending = 0;
        clear_wait(state);
        state->stopRequested = 0;
    }
    state->playing = 0;
    s->effect(p, MM_ALARM_CLEAR_PLAYING, 0);
    status = mm_alarm_playback_set_paused(clock, state, 0, s);
    if (status < 0)
        return status;
    if (alarm_failed)
        state->stopRequested = 0;
    state->soundsEnabled = state->oldSoundsEnabled;
    if (alarm_failed)
    {
        s->effect(p, MM_ALARM_REMOVE, 0);
        clear_wait(state);
    }
    s->effect(p, MM_ALARM_CLEAR_CLICK_PAUSE, 0);
    open = stop_scene(s, alarm_failed || s->scenes->index != -1);
    if (open)
    {
        MMSceneOwner *owner = s->scene_owner(open);
        owner->runtime.disabled &= ~(MMU32)MM_SCENE_EFFECT_TEXTS;
        owner->runtime.disabled |= MM_SCENE_EFFECT_PAUSES;
    }
    status = mm_movie_refresh_views(s->views, MM_MOVIE_REFRESH_SCROLLBARS, s->refresh);
    if (status < 0)
        return status;
    open = stop_scene(s, alarm_failed);
    if (open)
    {
        MMScenePlaybackServices scene;
        scene.owner = NULL;
        s->scene_playback(open, &scene);
        if (scene.owner)
            mm_scene_stop_playing(&scene);
    }
    s->effect(p, MM_ALARM_PLAYING_NOTICE, 0);
    s->sounds->duration = MM_FRAME_SOUND_SHORT;
    s->effect(p, MM_ALARM_NOTIFY_STOPPED, 0);
    s->effect(p, MM_ALARM_STOP_AUDIO, 0);
    if (!alarm_failed)
    {
        mm_playback_restore_volume(state, p, s->audio_fades_disabled, s->set_volume);
        state->fadeVolume = -1;
        state->fadeChangedVolume = 0;
    }
    return 1;
}

int mm_alarm_playback_stop(MMAlarmPlayback *clock, MMPlaybackState *state, const MMAlarmPlaybackServices *s)
{
    return stop_playback(clock, state, 0, s);
}

int mm_alarm_playback_alarm(MMAlarmPlayback *clock, MMPlaybackState *state, const MMAlarmPlaybackServices *s)
{
    if (mm_alarm_playback_defer_render(clock, state))
        return 1;
    if (mm_playback_should_render(state, !state->idleSeen && s->tracking(s->context)))
        s->effect(s->context, MM_ALARM_QUEUE_RENDER, 0);
    else if (!s->set_alarm(s->context, 0, 0))
        return stop_playback(clock, state, 1, s);
    return 1;
}

int mm_alarm_playback_idle(MMAlarmPlayback *clock, MMPlaybackState *state, int idle, const MMAlarmPlaybackServices *s)
{
    state->idleSeen = idle;
    if (idle && state->playing && !clock->paused && mm_frame_pacer_take_due(&clock->pacer, s->wall_time(s->context)))
        return mm_alarm_playback_alarm(clock, state, s);
    return 1;
}

int mm_movie_runtime_resume_click(MMMovieRuntime *runtime, MMPlaybackState *state, const MMAlarmPlaybackServices *s)
{
    if (!s->set_alarm(s->context, 0, 0))
    {
        state->stopRequested = 1;
        return mm_alarm_playback_alarm(&runtime->transport, state, s);
    }
    return 1;
}

void mm_movie_runtime_playback_start_failed(MMPlaybackState *playback, MMFrameSoundQueue *sounds, int deferred,
                                           const MMAlarmPlaybackServices *s)
{
    s->effect(s->context, MM_ALARM_NOTIFY_STOPPED, 0);
    if (deferred)
        playback->stopRequested = 1;
    else
    {
        playback->playing = 0;
        s->effect(s->context, MM_ALARM_CLEAR_PLAYING, 0);
    }
    mm_frame_sound_queue_play(sounds);
    playback->soundsEnabled = playback->oldSoundsEnabled;
}

static void dispatch_frame_sounds(MMFrameSoundQueue *sounds, int enabled)
{
    if (enabled)
        mm_frame_sound_queue_play(sounds);
    else
        mm_frame_sound_queue_clear(sounds);
}

typedef struct MoviePlay
{
    MMMovieRuntime *runtime;
    MMPlaybackState *playback;
    const MMMoviePlayServices *services;
} MoviePlay;

static int play_in_scope(void *context, const MMMovieSceneServices *scene_services)
{
    const MoviePlay *request = context;
    MMMovieRuntime *runtime = request->runtime;
    MMPlaybackState *playback = request->playback;
    const MMMoviePlayServices *s = request->services;
    const MMMovieScenes *scenes = scene_services->state;
    const MMAlarmPlaybackServices *alarm = s->render->alarm;
    MMFrameSoundQueue *sounds = &runtime->sounds;
    MMPlayEvaluator evaluator;
    MMPlayCommand command;
    MMPlaybackReply reply;
    if (mm_alarm_playback_stop_frozen(&runtime->transport, playback))
    {
        /* The frozen clock cannot deliver the ordinary stop alarm. */
        return mm_movie_runtime_render(runtime, playback, s->render);
    }
    mm_play_init(&evaluator, playback);
    while (mm_play_next(&evaluator, &command))
    {
        mm_playback_reply_init(&reply);
        switch (command.kind)
        {
        case MM_PLAY_RENDER_STOP:
        {
            int status = mm_movie_runtime_render(runtime, playback, s->render);
            if (status <= 0)
                return status;
            break;
        }
        case MM_PLAY_CHECK_SCENE:
            reply.value = scenes->open != NULL;
            break;
        case MM_PLAY_RESET_SOUNDS:
            mm_frame_sound_queue_stop(sounds);
            mm_frame_sound_queue_clear(sounds);
            break;
        case MM_PLAY_QUERY_END:
            if (scenes->index == scene_services->movie->sceneCount - 1)
            {
                const MMSceneState *scene = &alarm->scene_owner(scenes->open)->data;
                reply.value = scene->currentFrame == scene->lastFrame;
            }
            break;
        case MM_PLAY_REWIND:
            reply.success = mm_movie_scene_rewind(scene_services);
            break;
        case MM_PLAY_READ_TIME:
            reply.timestamp = alarm->wall_time(alarm->context);
            break;
        case MM_PLAY_START_CLOCK:
            reply.success = mm_alarm_playback_start(&runtime->transport, playback, s->fps(s->context), alarm);
            break;
        case MM_PLAY_PREPARE_SCENE:
        {
            void *open = scenes->open;
            MMSceneSelectionServices selection;
            MMSceneRuntimeServices frame;
            MMScenePlaybackServices scene_playback;
            s->scene_selection(open, &selection);
            scene_services->bind_runtime(open, &frame);
            alarm->scene_playback(open, &scene_playback);
            reply.success = mm_scene_prepare_playback(sounds, &selection, &frame, &scene_playback);
            break;
        }
        case MM_PLAY_NOTIFY_STOPPED:
            alarm->effect(alarm->context, MM_ALARM_NOTIFY_STOPPED, 0);
            break;
        case MM_PLAY_STARTUP_FAILED:
            mm_movie_runtime_playback_start_failed(playback, sounds, command.flag, alarm);
            break;
        case MM_PLAY_DISABLE_ACCELERATORS:
            s->disable_accelerators(s->context);
            break;
        case MM_PLAY_QUERY_OPENING:
            if (scenes->index == 0)
            {
                const MMSceneState *scene = &alarm->scene_owner(scenes->open)->data;
                reply.value = scene->currentFrame == scene->firstFrame;
            }
            break;
        case MM_PLAY_REFRESH_OPENING:
        {
            int status = mm_movie_refresh_views(alarm->views, MM_MOVIE_REFRESH_SCROLLBARS, alarm->refresh);
            if (status < 0)
                return status;
            s->update_marked(s->context);
            break;
        }
        case MM_PLAY_BACKGROUND_SOUND:
        {
            MMSceneRuntimeServices frame;
            scene_services->bind_runtime(scenes->open, &frame);
            mm_scene_sound_background_play(&frame.events);
            break;
        }
        case MM_PLAY_DISPATCH_SOUNDS:
            dispatch_frame_sounds(sounds, command.flag);
            break;
        case MM_PLAY_FINISHED:
            return 1;
        }
        if (!mm_play_complete(&evaluator, &reply))
            return 0;
    }
    return 0;
}

int mm_movie_runtime_play(MMMovieRuntime *runtime, MMPlaybackState *playback, const MMMoviePlayServices *s)
{
    MoviePlay request;
    request.runtime = runtime;
    request.playback = playback;
    request.services = s;
    return s->render->with_movie_scenes(s->render->context, play_in_scope, &request);
}

#define FRAME_DISPLAY_TRY(operation) do { \
    status = s->effect(s->context, MM_MOVIE_FRAME_##operation); \
    if (status < 0) return status; \
} while (0)

int mm_movie_runtime_display_frame(MMMovieRuntime *runtime, const MMPlaybackState *playback,
                                   const MMMovieFrameDisplayServices *s)
{
    int status = mm_movie_refresh_views(s->views, MM_MOVIE_REFRESH_RENDERED, s->refresh);
    if (status < 0)
        return status;
    FRAME_DISPLAY_TRY(OBSERVE);
    FRAME_DISPLAY_TRY(UPDATE_SCROLLBARS);
    dispatch_frame_sounds(&runtime->sounds, playback->soundsEnabled);
    FRAME_DISPLAY_TRY(PRESENT);
    FRAME_DISPLAY_TRY(RECORD);
    return 1;
}

#undef FRAME_DISPLAY_TRY

static int render_bound_world(const void *context, const MMWorldBinding *world)
{
    const MMMovieWorldServices *s = context;
    void *open = s->scenes->open;
    MMWorldRenderServices render = *world->render_services;
    render.movie = s->movie->session;
    render.position = open ? mm_scene_playback_position(s->scene_owner(open)) : NULL;
    mm_world_render(world->render, world->buffers, &render);
    return 1;
}

int mm_movie_render_world(const MMMovieWorldServices *s)
{
    return s->with_world(s->context, MM_WORLD_BIND_RENDER, render_bound_world, s);
}

static int scroll_captions(int *scrolling, const MMMovieRenderServices *s)
{
    return mm_scene_playback_scroll(s->world->scene_owner(s->world->scenes->open), scrolling, s->caption_scroll);
}

static int render_scene_frame(void *context, const MMSceneRuntimeServices *scene)
{
    const MMPlaybackCommand *command = context;
    switch (command->kind)
    {
    case MM_PLAYBACK_PRESENT_FRAME:
        return mm_scene_prepare_playback_frame(scene);
    case MM_PLAYBACK_REPLAY_SCENE:
        return mm_scene_replay_playback(scene);
    case MM_PLAYBACK_ADVANCE_FRAME:
        return mm_scene_goto(command->value, scene);
    default:
        return 0;
    }
}

int mm_movie_runtime_render(MMMovieRuntime *runtime, MMPlaybackState *playback, const MMMovieRenderServices *s)
{
    MMPlaybackEvaluator evaluator;
    MMPlaybackCommand command;
    MMPlaybackReply reply;
    MMSceneOwner *scene;
    const MMMovieWorldServices *world = s->world;
    int status;
    MMPlaybackU32 started;
    void *c = s->context;
    const MMAlarmPlaybackServices *alarm = s->alarm;
    if (mm_alarm_playback_defer_render(&runtime->transport, playback))
        return 1;
    started = alarm->wall_time(alarm->context);
    if (s->bind_view)
    {
        status = s->bind_view(c, mm_document_views_get(alarm->views, 0));
        if (status < 0)
            return status;
    }
    playback->suppressAudioFades = alarm->audio_fades_disabled(alarm->context);
    mm_playback_init(&evaluator, playback, started);
    while (mm_playback_next(&evaluator, &command))
    {
        mm_playback_reply_init(&reply);
        status = 1;
        switch (command.kind)
        {
        case MM_PLAYBACK_STOP:
            status = mm_alarm_playback_stop(&runtime->transport, playback, alarm);
            break;
        case MM_PLAYBACK_READ_VOLUME:
            status = s->read_volume(c, &reply.number);
            break;
        case MM_PLAYBACK_SET_VOLUME:
            status = s->effect(c, MM_MOVIE_RENDER_VOLUME, command.value);
            break;
        case MM_PLAYBACK_SCROLL_TEXT:
            status = scroll_captions(&playback->scrolling, s);
            reply.value = status > 0;
            if (status >= 0 && playback->unpaced)
                status = s->effect(c, MM_MOVIE_RENDER_BATCH_SCROLL, 0);
            break;
        case MM_PLAYBACK_DISPLAY_FRAME:
            status = mm_movie_runtime_display_frame(runtime, playback, s->display);
            break;
        case MM_PLAYBACK_QUERY_SCROLLING:
            status = scroll_captions(NULL, s);
            reply.value = status > 0;
            break;
        case MM_PLAYBACK_SET_CLICK_PAUSE:
            status = s->effect(c, MM_MOVIE_RENDER_CLICK_PAUSE, command.flag);
            break;
        case MM_PLAYBACK_QUERY_SOUND:
            reply.value = mm_frame_sound_queue_playing(&runtime->sounds, 0);
            break;
        case MM_PLAYBACK_READ_TIME:
            reply.timestamp = alarm->wall_time(alarm->context);
            break;
        case MM_PLAYBACK_SET_ALARM:
            reply.success = mm_alarm_playback_schedule(&runtime->transport, playback, started,
                                                       command.value, command.flag, alarm);
            break;
        case MM_PLAYBACK_READ_POSITION:
            scene = world->scene_owner(world->scenes->open);
            scene->runtime.disabled |= MM_SCENE_EFFECT_TEXTS;
            reply.position.scene = world->scenes->index;
            reply.position.sceneCount = world->movie->sceneCount;
            reply.position.frame = scene->data.currentFrame;
            reply.position.lastFrame = scene->data.lastFrame;
            reply.position.transition = scene->data.transition;
            break;
        case MM_PLAYBACK_SWITCH_SCENE:
            if (playback->unpaced)
                status = s->effect(c, MM_MOVIE_RENDER_BATCH_SCENE, command.value);
            if (status >= 0)
                status = mm_movie_scene_command(c, s->with_movie_scenes, MM_MOVIE_SCENE_CMD_SWITCH, command.value, 0);
            reply.success = status > 0;
            break;
        case MM_PLAYBACK_PRESENT_FRAME:
        case MM_PLAYBACK_REPLAY_SCENE:
        case MM_PLAYBACK_ADVANCE_FRAME:
            if (command.kind == MM_PLAYBACK_ADVANCE_FRAME && playback->unpaced)
                status = s->effect(c, MM_MOVIE_RENDER_BATCH_FRAME, command.value);
            if (status >= 0)
                status = s->with_scene(c, world->scenes->open, render_scene_frame, &command);
            reply.success = status > 0;
            break;
        case MM_PLAYBACK_RENDER_WORLD:
            status = mm_movie_render_world(world);
            break;
        case MM_PLAYBACK_FINISHED:
            return 1;
        }
        if (status < 0)
            return status;
        if (playback->unpaced && !reply.success)
        {
            status = s->effect(c, MM_MOVIE_RENDER_BATCH_FAILURE, command.kind);
            if (status < 0)
                return status;
        }
        if (!mm_playback_complete(&evaluator, &reply))
            return 0;
    }
    return 0;
}
