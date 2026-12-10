/* Scene frame/replay and prerender policy converted from engine scene.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/scene_runtime.h"
#include "mm/actor_owner.h"
#include "mm/actor_sound_edit.h"
#include "mm/body_runtime.h"
#include "mm/frame_sound.h"

static int seek_live_actor(void *actor, MMI32 frame, int *sound, const MMSceneRuntimeServices *s)
{
    MMActorPlaybackServices playback;
    s->events.bind_actor_playback(actor, &playback);
    return mm_actor_owner_seek(playback.owner, frame, sound, &playback.timeline, &playback.effects) > 0;
}

static int replay_live_actor(void *actor, const MMSceneRuntimeServices *s)
{
    MMActorPlaybackServices playback;
    s->events.bind_actor_playback(actor, &playback);
    return mm_actor_owner_replay_sounds(playback.owner, &playback.effects) > 0;
}

int mm_scene_force(MMI32 frame, int text, int *sound, const MMSceneRuntimeServices *s)
{
    const MMSceneOwner *owner = s->events.owner;
    int list = text ? MM_SCENE_TEXTS : MM_SCENE_ACTORS;
    MMI32 i;
    for (i = 0; i < mm_scene_member_count(owner, list); ++i)
    {
        void *object = mm_scene_member_at(owner, list, i);
        int result;
        if (text)
            result = mm_scene_caption_seek(object, frame, &s->events);
        else
            result = seek_live_actor(object, frame, sound, s);
        if (!result)
            return 0;
    }
    return 1;
}
void mm_scene_move_opening_cameras(MMI32 first, MMI32 target, const MMMovieEventView *view,
                                  MMSceneMoveCamera move)
{
    MMI32 i, frame;
    int kind;
    for (i = 0; i < view->count; ++i)
    {
        view->read(view->context, view->group, i, &frame, &kind);
        if (frame != first)
            break;
        if (kind == MM_SCENE_CHANGE_CAMERA)
            move(view->context, view->group, i, target);
    }
}
static void move_track_camera(void *context, void *group, MMI32 index, MMI32 frame)
{
    MMSceneTrack *track = (MMSceneTrack *)group;
    MMSceneTrackEvent event;
    (void)context;
    event.frame = frame;
    event.kind = MM_SCENE_CHANGE_CAMERA;
    if (mm_scene_track_set(track, index, &event))
        mm_group_move(&track->rows, (MMU32)index, 0);
}
void mm_scene_move_first(MMSceneOwner *owner, MMI32 target)
{
    MMMovieEventView view = mm_scene_track_event_view(&owner->tracks[MM_SCENE_FRAMES]);
    mm_scene_move_opening_cameras(owner->data.firstFrame, target, &view, move_track_camera);
    owner->data.firstFrame = target;
}

static int member_range(void *object, int text, MMI32 *first, MMI32 *last, const MMSceneRuntimeServices *s)
{
    MMActorPlaybackServices playback;
    if (text)
        return mm_scene_caption_lifetime(object, first, last, &s->events)
                   ? MM_ACTOR_RANGE_READY : MM_ACTOR_RANGE_UNPLACED;
    s->events.bind_actor_playback(object, &playback);
    return mm_actor_owner_frame_range(playback.owner, first, last, &playback.timeline);
}

void mm_scene_extend_range(const MMSceneRuntimeServices *s)
{
    MMSceneOwner *owner = s->events.owner;
    MMSceneState *d = &owner->data;
    MMI32 i;
    int list;
    for (list = MM_SCENE_ACTORS; list <= MM_SCENE_TEXTS; ++list)
        for (i = 0; i < mm_scene_member_count(owner, list); ++i)
        {
            void *object = mm_scene_member_at(owner, list, i);
            MMI32 first, last;
            int range = member_range(object, list == MM_SCENE_TEXTS, &first, &last, s);
            if (range == MM_ACTOR_RANGE_UNPLACED)
                continue;
            if (first < d->firstFrame)
                mm_scene_move_first(owner, first);
            if (range == MM_ACTOR_RANGE_READY && last > d->lastFrame)
                d->lastFrame = last;
        }
}
int mm_scene_range_contains(MMI32 authored_first, MMI32 authored_last, long first, long last)
{
    return first > (-2147483647L - 1L) && first <= authored_first &&
           last >= authored_last && last <= 2147483647L;
}

int mm_scene_range_store(MMSceneState *scene, long first, long last, const MMSceneRangeStoreServices *s)
{
    void *context = s->context;
    MMMovieEventView view;
    if (!mm_scene_range_contains(scene->firstFrame, scene->lastFrame, first, last))
        return MM_SCENE_RANGE_INVALID;
    if (first < scene->firstFrame)
    {
        if (!s->open_events(context, &view))
            return 0;
        mm_scene_move_opening_cameras(scene->firstFrame, (MMI32)first, &view, s->move_camera);
        scene->firstFrame = (MMI32)first;
        if (!s->replace_events(context) || !s->drop_thumbnail(context))
            return 0;
    }
    scene->lastFrame = (MMI32)last;
    return s->write_scene(context);
}

typedef struct SceneSeek
{
    const MMSceneRuntimeServices *services;
    int sound, update, actors_enabled;
} SceneSeek;

static int begin_seek(void *context, MMI32 target)
{
    SceneSeek *seek = (SceneSeek *)context;
    const MMSceneRuntimeServices *s = seek->services;
    MMSceneOwner *owner = s->events.owner;
    MMSceneRuntime *r = &owner->runtime;
    MMSceneState *d = &owner->data;
    const MMSceneTrack *track = &owner->tracks[MM_SCENE_FRAMES];
    MMSceneTrackEvent event;
    MMI32 i;
    MMU32 mask;
    void *c = s->context;
    seek->sound = 0;
    seek->update = target != d->currentFrame;
    if (target < d->currentFrame)
    {
        s->notice(c, MM_SCENE_RESET_PAUSE, 0);
        if (target < d->firstFrame)
        {
            mm_scene_move_first(owner, target);
            mm_scene_owner_mark_edit(owner);
        }
        d->currentFrame = target;
        for (; r->next_event > 0; --r->next_event)
        {
            if (!mm_scene_track_get(track, r->next_event - 1, &event))
                goto failure;
            if (event.frame <= d->currentFrame)
                break;
            if (!mm_scene_unplay_event(event.kind, &s->events))
                goto failure;
        }
        for (i = r->next_event - 1; i >= 0; --i)
        {
            if (!mm_scene_track_get(track, i, &event))
                goto failure;
            if (event.frame < d->currentFrame)
                break;
            if (!mm_scene_play_frame_event(i, r->disabled, &s->events))
                goto failure;
            if (event.kind == MM_SCENE_PLAY_SOUND && event.frame == d->currentFrame)
                seek->sound = 1;
        }
    }
    else if (target > d->currentFrame)
    {
        if (s->recording(c))
            s->notice(c, MM_SCENE_RECORD_SOUND, 0);
        d->currentFrame = target;
        s->notice(c, MM_SCENE_RESET_PAUSE, 0);
        if (d->currentFrame > d->lastFrame)
        {
            d->lastFrame = d->currentFrame;
            mm_scene_owner_mark_edit(owner);
        }
        for (; (MMU32)r->next_event < track->rows.count; ++r->next_event)
        {
            if (!mm_scene_track_get(track, r->next_event, &event))
                goto failure;
            if (event.frame > d->currentFrame)
                break;
            mask = r->disabled;
            if (event.frame != d->currentFrame)
                mask |= MM_SCENE_EFFECT_SOUNDS | MM_SCENE_EFFECT_PAUSES;
            if (!mm_scene_play_frame_event(r->next_event, mask, &s->events))
                goto failure;
            if (event.kind == MM_SCENE_PLAY_SOUND && event.frame == d->currentFrame)
                seek->sound = 1;
        }
    }
    seek->actors_enabled = !(r->disabled & MM_SCENE_EFFECT_ACTORS);
    return MM_MOVIE_OK;
failure:
    s->notice(c, MM_SCENE_GOTO_FAILURE, 0);
    return MM_MOVIE_BAD_FILE;
}

static MMU32 seek_actor_count(void *context)
{
    const SceneSeek *seek = (const SceneSeek *)context;
    return seek->actors_enabled ? (MMU32)mm_scene_member_count(seek->services->events.owner, MM_SCENE_ACTORS) : 0;
}

static int seek_actor(void *context, MMU32 ordinal, MMI32 target)
{
    SceneSeek *seek = (SceneSeek *)context;
    const MMSceneRuntimeServices *s = seek->services;
    void *actor = mm_scene_member_at(s->events.owner, MM_SCENE_ACTORS, (MMI32)ordinal);
    return seek_live_actor(actor, target, &seek->sound, s) ? MM_MOVIE_OK : MM_MOVIE_BAD_FILE;
}

static int prepare_captions(void *context, MMI32 target)
{
    const SceneSeek *seek = (const SceneSeek *)context;
    const MMSceneRuntimeServices *s = seek->services;
    const MMSceneRuntime *r = &s->events.owner->runtime;
    if (!(r->disabled & MM_SCENE_EFFECT_TEXTS) && !mm_scene_force(target, 1, 0, s))
        return MM_MOVIE_BAD_FILE;
    return MM_MOVIE_OK;
}

static int finish_seek(void *context, MMI32 target)
{
    const SceneSeek *seek = context;
    const MMSceneRuntimeServices *s = seek->services;
    const MMSceneRuntime *r = &s->events.owner->runtime;
    (void)target;
    if (!(r->disabled & MM_SCENE_EFFECT_ACTORS))
        mm_scene_prerender(0, s);
    return MM_MOVIE_OK;
}

static void published_seek(void *context)
{
    const SceneSeek *seek = (const SceneSeek *)context;
    const MMSceneRuntimeServices *s = seek->services;
    void *c = s->context;
    s->notice(c, MM_SCENE_INVALIDATE, 0);
    if (seek->update)
        s->notice(c, MM_SCENE_SOUND_INDICATOR, seek->sound);
}

int mm_scene_goto(MMI32 target, const MMSceneRuntimeServices *s)
{
    MMSceneOwner *owner = s->events.owner;
    SceneSeek seek;
    MMMovieFrameServices services = {0};
    seek.services = s;
    services.context = &seek;
    services.begin = begin_seek;
    services.actor_count = seek_actor_count;
    services.seek_actor = seek_actor;
    services.finish = finish_seek;
    services.position = &owner->data.currentFrame;
    services.published = published_seek;
    services.prepare_captions = prepare_captions;
    return mm_movie_session_seek_live(s->movie, &owner->runtime.publication, target, &services) == MM_MOVIE_OK;
}

int mm_scene_apply_seek(void *frame, const MMSceneRuntimeServices *s)
{
    return mm_scene_goto(*(const MMI32 *)frame, s);
}

int mm_scene_frame_has_sound(const MMSceneEventServices *s)
{
    const MMSceneOwner *scene = s->owner;
    const MMSceneTrack *track = &scene->tracks[MM_SCENE_FRAMES];
    const MMActorMotionServices motion = mm_actor_track_motion_services();
    MMSceneTrackEvent event;
    MMI32 i;
    for (i = scene->runtime.next_event - 1; i >= 0; --i)
    {
        if (!mm_scene_track_get(track, i, &event) || event.frame != scene->data.currentFrame)
            break;
        if (event.kind == MM_SCENE_PLAY_SOUND)
            return 1;
    }
    for (i = 0; i < mm_scene_member_count(scene, MM_SCENE_ACTORS); ++i)
    {
        const MMActorOwner *actor = s->actor_owner(s->context, mm_scene_member_at(scene, MM_SCENE_ACTORS, i));
        if (mm_actor_sound_in_frame(&actor->runtime.state, actor->track.events, scene->data.currentFrame, &motion))
            return 1;
    }
    return 0;
}

void mm_scene_refresh_sound_indicator(const MMSceneRuntimeServices *s)
{
    s->notice(s->context, MM_SCENE_SOUND_INDICATOR, mm_scene_frame_has_sound(&s->events));
}

int mm_scene_prepare_playback_frame(const MMSceneRuntimeServices *s)
{
    MMSceneOwner *owner = s->events.owner;
    int result;
    owner->runtime.disabled &= ~(MMU32)MM_SCENE_EFFECT_TEXTS;
    owner->runtime.disabled |= MM_SCENE_EFFECT_ACTORS;
    result = mm_scene_goto(owner->data.currentFrame, s);
    owner->runtime.disabled &= ~(MMU32)MM_SCENE_EFFECT_ACTORS;
    return result;
}

static int scroll_caption(void *stepping, MMTextBoxState *state, MMTextBoxRuntime *box,
                          const MMTextBoxRuntimeServices *runtime)
{
    int status = mm_text_box_needs_scroll(state, runtime);
    (void)box;
    if (status <= 0 || !stepping)
        return status;
    return mm_text_box_scroll(runtime);
}

int mm_scene_playback_scroll(const MMSceneOwner *owner, int *scrolling, const MMSceneCaptionScrollServices *s)
{
    MMI32 i;
    void *caption;
    int status, stepped = 0;
    for (i = 0; (caption = mm_scene_member_at(owner, MM_SCENE_TEXTS, i)) != NULL; ++i)
    {
        status = s->with_caption(s->context, caption, scroll_caption, scrolling);
        if (status < 0)
            return status;
        if (!status)
            continue;
        if (!scrolling)
            return 1;
        *scrolling = stepped = 1;
    }
    return stepped;
}

typedef struct SceneFrameReplay
{
    const MMSceneRuntimeServices *services;
    MMU32 disabled;
} SceneFrameReplay;

static int replay_scene_events(void *context)
{
    const SceneFrameReplay *replay = context;
    const MMSceneRuntimeServices *s = replay->services;
    const MMSceneOwner *owner = s->events.owner;
    const MMSceneRuntime *r = &owner->runtime;
    const MMSceneTrack *track = &owner->tracks[MM_SCENE_FRAMES];
    MMSceneTrackEvent event;
    MMI32 i;
    void *c = s->context;
    for (i = r->next_event - 1; i >= 0; --i)
    {
        if (mm_scene_track_get(track, i, &event) && event.frame < owner->data.currentFrame)
            break;
        if (!mm_scene_play_frame_event(i, replay->disabled, &s->events))
        {
            s->notice(c, MM_SCENE_GOTO_FAILURE, 0);
            return 0;
        }
    }
    return 1;
}

static int replay_actor_sounds(void *context)
{
    const SceneFrameReplay *replay = context;
    const MMSceneRuntimeServices *s = replay->services;
    const MMSceneOwner *owner = s->events.owner;
    MMI32 i;
    for (i = 0; i < mm_scene_member_count(owner, MM_SCENE_ACTORS); ++i)
        if (!replay_live_actor(mm_scene_member_at(owner, MM_SCENE_ACTORS, i), s))
            return 0;
    return 1;
}

static void replay_background_sound(void *context)
{
    const SceneFrameReplay *replay = context;
    mm_scene_sound_background_play(&replay->services->events);
}

static int replay_scene_frame(MMU32 enabled, const MMSceneRuntimeServices *s, void (*finish)(void *))
{
    SceneFrameReplay entry;
    MMFrameSoundReplay replay = {NULL, replay_scene_events, NULL, NULL};
    const MMU32 actor_sounds = MM_SCENE_EFFECT_ACTORS | MM_SCENE_EFFECT_SOUNDS;
    entry.services = s;
    entry.disabled = (~enabled) | MM_SCENE_EFFECT_CAMERAS;
    replay.context = &entry;
    if ((enabled & actor_sounds) == actor_sounds)
        replay.actor_sounds = replay_actor_sounds;
    replay.finish = finish;
    return mm_frame_sound_replay(&replay);
}

int mm_scene_replay(MMU32 enabled, const MMSceneRuntimeServices *s)
{
    return replay_scene_frame(enabled, s, NULL);
}

int mm_scene_replay_playback(const MMSceneRuntimeServices *s)
{
    MMSceneRuntime *runtime = &s->events.owner->runtime;
    runtime->disabled |= MM_SCENE_EFFECT_TEXTS;
    runtime->disabled &= ~(MMU32)MM_SCENE_EFFECT_PAUSES;
    return replay_scene_frame(MM_SCENE_EFFECT_PAUSES | MM_SCENE_EFFECT_SOUNDS | MM_SCENE_EFFECT_ACTORS, s,
                              replay_background_sound);
}

static void bind_prerender_actor(MMActorPlaybackServices *actor, MMI32 index, const MMSceneRuntimeServices *s)
{
    void *object = mm_scene_member_at(s->events.owner, MM_SCENE_ACTORS, index);
    s->events.bind_actor_playback(object, actor);
}

static int prerender_actor_needs_frame(const MMActorPlaybackServices *actor, MMI32 until)
{
    const MMActorOwner *owner = actor->owner;
    const MMActorRuntime *runtime = &owner->runtime;
    return runtime->life_dirty ||
           mm_actor_must_render(&runtime->state, owner->track.route, owner->track.events, runtime->first,
                                runtime->last, until, &actor->timeline.motion);
}

static void restore_prerender_actor(const MMActorPlaybackServices *actor)
{
    MMActorRuntime *runtime = &actor->owner->runtime;
    if (runtime->prerendered)
    {
        mm_body_show(runtime->body, actor->effects.renderer.body);
        runtime->prerendered = 0;
    }
}

const MMMovieLiveFrame *mm_scene_playback_position(const MMSceneOwner *owner)
{
    const MMMovieLiveFrame *position = &owner->runtime.publication;
    return position->phase && position->frame == owner->data.currentFrame ? position : NULL;
}

static int capture_world_snapshot(const void *p, const MMWorldBinding *world)
{
    const MMSceneRuntimeServices *s = p;
    MMWorldRenderServices render = *world->render_services;
    render.movie = s->movie;
    render.position = mm_scene_playback_position(s->events.owner);
    mm_world_prerender(world->render, world->buffers, &render);
    return 1;
}

static int restore_world_snapshot(const void *p, const MMWorldBinding *world)
{
    (void)p;
    mm_world_buffers_restore_background(world->buffers, world->buffer_services);
    return 1;
}

void mm_scene_prerender(int start_now, const MMSceneRuntimeServices *s)
{
    const MMSceneOwner *owner = s->events.owner;
    const MMSceneRuntime *r = &owner->runtime;
    const MMSceneState *d = &owner->data;
    const MMSceneTrack *track = &owner->tracks[MM_SCENE_FRAMES];
    MMSceneTrackEvent event;
    MMI32 i, until, count;
    MMActorPlaybackServices actor;
    void *c = s->context;
    if (!s->playing(c))
        return;
    if (d->currentFrame != d->firstFrame && !start_now)
    {
        for (i = r->next_event - 1; i >= 0; --i)
        {
            if (!mm_scene_track_get(track, i, &event) || event.frame != d->currentFrame)
                return;
            if (event.kind == MM_SCENE_CHANGE_CAMERA)
                break;
        }
        if (i < 0)
            return;
    }
    until = d->lastFrame;
    for (i = r->next_event; (MMU32)i < track->rows.count; ++i)
    {
        if (mm_scene_track_get(track, i, &event) && event.kind == MM_SCENE_CHANGE_CAMERA)
        {
            until = event.frame;
            break;
        }
    }
    count = 0;
    for (i = 0; i < mm_scene_member_count(owner, MM_SCENE_ACTORS); ++i)
    {
        bind_prerender_actor(&actor, i, s);
        if (prerender_actor_needs_frame(&actor, until))
            mm_body_hide(actor.owner->runtime.body, actor.effects.renderer.body);
        else
        {
            ++count;
            restore_prerender_actor(&actor);
        }
    }
    if (count > 0)
        s->with_world(c, MM_WORLD_BIND_RENDER, capture_world_snapshot, s);
    for (i = 0; i < mm_scene_member_count(owner, MM_SCENE_ACTORS); ++i)
    {
        MMActorRuntime *runtime;
        bind_prerender_actor(&actor, i, s);
        runtime = &actor.owner->runtime;
        if (prerender_actor_needs_frame(&actor, until))
        {
            mm_body_show(runtime->body, actor.effects.renderer.body);
            restore_prerender_actor(&actor);
        }
        else
        {
            if (runtime->prerendered)
                s->notice(c, MM_SCENE_PRERENDER_ASSERT, 0);
            mm_body_hide(runtime->body, actor.effects.renderer.body);
            runtime->prerendered = 1;
        }
    }
}
void mm_scene_end_prerender(const MMSceneRuntimeServices *s)
{
    const MMSceneOwner *owner = s->events.owner;
    MMI32 i;
    MMActorPlaybackServices actor;
    s->with_world(s->context, MM_WORLD_BIND_BACKGROUND, restore_world_snapshot, NULL);
    for (i = 0; i < mm_scene_member_count(owner, MM_SCENE_ACTORS); ++i)
    {
        bind_prerender_actor(&actor, i, s);
        restore_prerender_actor(&actor);
    }
}
