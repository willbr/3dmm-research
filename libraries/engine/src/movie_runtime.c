/* Live movie lifecycle converted from engine/movie.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/movie_runtime.h"
#include "mm/scene_runtime.h"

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

int mm_movie_runtime_open(MMMovieRuntime *runtime, void *client, void *path, MMU32 root, int half,
                          const MMMovieRuntimeServices *s)
{
    const MMMovieSaveServices *save = s->save;
    MMMovieState *movie = save->data;
    void *working = path, *title_path;
    MMTagList tags;
    int bundled = save->is_vmm(path), busy = 0, ok = 0;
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
        save->set_container_name(save->context, path);
        save->state->containerNamed = 1;
    }
    if (!s->init_undo(s->context) || (!working && !mm_movie_init_actors(movie, s->owner)))
        goto done;
    runtime->world = s->create_world(s->context, client, half);
    if (!runtime->world)
        goto done;
    mm_frame_sound_queue_prepare(&runtime->sounds);
    if (!mm_frame_sound_queue_open_owners(&runtime->sounds, s->sound_allocator, s->sound_trash, &s->sound_output))
    {
        mm_frame_sound_queue_close(&runtime->sounds);
        goto done;
    }
    mm_movie_runtime_set_ref(&runtime->client, client, s->retain, s->release);
    if (!working)
        return 1;

    save->long_op(save->context, 1);
    busy = 1;
    if (!mm_movie_load(movie, working, root, s->owner))
        goto done;
    if (!mm_movie_save_bind(working, save))
    {
        s->missing_saved_file(s->context);
        goto done;
    }
    s->merge_sources(movie->resources, movie->movieNumber);
    if (!mm_movie_save_tags(&tags, save))
        goto done;
    ok = s->cache_tags(s->context, &tags);
    mm_tag_list_dispose(&tags);
    if (ok)
    {
        title_path = save->state->containerNamed ? save->container_name(save->context) : working;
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

void mm_movie_runtime_dispose(MMMovieRuntime *runtime, MMPlaybackState *playback, const MMMovieRuntimeServices *s)
{
    MMMovieContainer *container = &s->save->state->container;
    if (runtime->transport.paused)
        s->resume_audio(s->context);
    runtime->transport.paused = 0;

    mm_movie_release_resources(s->save->data, s->owner);
    mm_movie_save_release(0, s->save);
    if (playback->playing)
    {
        s->stop_playback(runtime->client);
        mm_playback_restore_volume(playback, s->context, s->audio_fades_disabled, s->set_volume);
    }
    if (runtime->client)
        s->update_roll_call(runtime->client);
    if (s->scenes->state->open)
        mm_movie_scene_close_open(s->scenes);
    mm_movie_clear_actors(s->save->data, s->owner);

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

int mm_movie_runtime_play(MMMovieRuntime *runtime, MMPlaybackState *playback, const MMMoviePlayServices *s)
{
    const MMMovieScenes *scenes = s->scenes->state;
    const MMAlarmPlaybackServices *alarm = s->alarm;
    MMFrameSoundQueue *sounds = &runtime->sounds;
    const MMSceneState *scene;
    MMPlayEvaluator evaluator;
    MMPlayCommand command;
    MMPlaybackReply reply;
    if (mm_alarm_playback_stop_frozen(&runtime->transport, playback))
    {
        /* The frozen clock cannot deliver the ordinary stop alarm. */
        s->render_stop(s->context);
        return 1;
    }
    mm_play_init(&evaluator, playback);
    while (mm_play_next(&evaluator, &command))
    {
        mm_playback_reply_init(&reply);
        switch (command.kind)
        {
        case MM_PLAY_RENDER_STOP:
            s->render_stop(s->context);
            break;
        case MM_PLAY_CHECK_SCENE:
            reply.value = scenes->open != NULL;
            break;
        case MM_PLAY_RESET_SOUNDS:
            mm_frame_sound_queue_stop(sounds);
            mm_frame_sound_queue_clear(sounds);
            break;
        case MM_PLAY_QUERY_END:
            if (scenes->index == s->scenes->movie->sceneCount - 1)
            {
                scene = s->scene_state(scenes->open);
                reply.value = scene->currentFrame == scene->lastFrame;
            }
            break;
        case MM_PLAY_REWIND:
            reply.success = mm_movie_scene_rewind(s->scenes);
            break;
        case MM_PLAY_READ_TIME:
            reply.timestamp = alarm->wall_time(alarm->context);
            break;
        case MM_PLAY_START_CLOCK:
            reply.success = mm_alarm_playback_start(&runtime->transport, playback, s->fps(s->context), alarm);
            break;
        case MM_PLAY_PREPARE_SCENE:
            reply.success = s->prepare_scene(scenes->open);
            break;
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
                scene = s->scene_state(scenes->open);
                reply.value = scene->currentFrame == scene->firstFrame;
            }
            break;
        case MM_PLAY_REFRESH_OPENING:
            alarm->effect(alarm->context, MM_ALARM_REFRESH_VIEWS, 0);
            s->update_marked(s->context);
            break;
        case MM_PLAY_BACKGROUND_SOUND:
            s->background_sound(scenes->open);
            break;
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

#define FRAME_DISPLAY_TRY(operation) do { \
    status = s->effect(s->context, MM_MOVIE_FRAME_##operation); \
    if (status < 0) return status; \
} while (0)

int mm_movie_runtime_display_frame(MMMovieRuntime *runtime, const MMPlaybackState *playback,
                                   const MMMovieFrameDisplayServices *s)
{
    int status;
    FRAME_DISPLAY_TRY(RENDER_VIEWS);
    FRAME_DISPLAY_TRY(OBSERVE);
    FRAME_DISPLAY_TRY(UPDATE_SCROLLBARS);
    dispatch_frame_sounds(&runtime->sounds, playback->soundsEnabled);
    FRAME_DISPLAY_TRY(PRESENT);
    FRAME_DISPLAY_TRY(RECORD);
    return 1;
}

#undef FRAME_DISPLAY_TRY

int mm_movie_runtime_render(MMMovieRuntime *runtime, MMPlaybackState *playback, MMPlaybackU32 started,
                            const MMMovieRenderServices *s)
{
    MMPlaybackEvaluator evaluator;
    MMPlaybackCommand command;
    MMPlaybackReply reply;
    MMSceneOwner *scene;
    int status;
    void *c = s->context;
    const MMAlarmPlaybackServices *alarm = s->alarm;
    playback->suppressAudioFades = alarm->audio_fades_disabled(alarm->context);
    mm_playback_init(&evaluator, playback, started);
    while (mm_playback_next(&evaluator, &command))
    {
        mm_playback_reply_init(&reply);
        status = 1;
        switch (command.kind)
        {
        case MM_PLAYBACK_STOP:
            mm_alarm_playback_stop(&runtime->transport, playback, alarm);
            break;
        case MM_PLAYBACK_READ_VOLUME:
            status = s->read_volume(c, &reply.number);
            break;
        case MM_PLAYBACK_SET_VOLUME:
            status = s->effect(c, MM_MOVIE_RENDER_VOLUME, command.value);
            break;
        case MM_PLAYBACK_SCROLL_TEXT:
            status = s->scroll(c, &playback->scrolling);
            reply.value = status > 0;
            if (status >= 0 && playback->unpaced)
                status = s->effect(c, MM_MOVIE_RENDER_BATCH_SCROLL, 0);
            break;
        case MM_PLAYBACK_PRESENT_FRAME:
            status = s->prepare_frame(c, s->scenes->open);
            reply.success = status > 0;
            break;
        case MM_PLAYBACK_DISPLAY_FRAME:
            status = s->effect(c, MM_MOVIE_RENDER_DISPLAY, 0);
            break;
        case MM_PLAYBACK_QUERY_SCROLLING:
            status = s->scroll(c, NULL);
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
            scene = s->scene_owner(s->scenes->open);
            scene->runtime.disabled |= MM_SCENE_EFFECT_TEXTS;
            reply.position.scene = s->scenes->index;
            reply.position.sceneCount = s->movie->sceneCount;
            reply.position.frame = scene->data.currentFrame;
            reply.position.lastFrame = scene->data.lastFrame;
            reply.position.transition = scene->data.transition;
            break;
        case MM_PLAYBACK_SWITCH_SCENE:
            if (playback->unpaced)
                status = s->effect(c, MM_MOVIE_RENDER_BATCH_SCENE, command.value);
            if (status >= 0)
                status = s->switch_scene(c, command.value);
            reply.success = status > 0;
            break;
        case MM_PLAYBACK_REPLAY_SCENE:
            status = s->replay_scene(c, s->scenes->open);
            reply.success = status > 0;
            break;
        case MM_PLAYBACK_ADVANCE_FRAME:
            if (playback->unpaced)
                status = s->effect(c, MM_MOVIE_RENDER_BATCH_FRAME, command.value);
            if (status >= 0)
                status = s->advance_frame(c, s->scenes->open, command.value);
            reply.success = status > 0;
            break;
        case MM_PLAYBACK_RENDER_WORLD:
            status = s->effect(c, MM_MOVIE_RENDER_WORLD, 0);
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
