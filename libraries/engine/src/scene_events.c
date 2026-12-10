/* Scene event dispatch converted from engine/scene.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/scene_runtime.h"
#include "mm/actor_create.h"
#include "mm/actor_owner.h"
#include "mm/frame_sound.h"
#include "mm/playback.h"
#include "mm/scene_sound.h"
#include "mm/wide.h"
#include <stddef.h>
#include <string.h>
void *mm_scene_pick_actor(MMI32 x, MMI32 y, const MMScenePickServices *s)
{
    MMI32 i;
    void *actor, *body = s->pick(s->context, x, y);
    if (!body)
        return NULL;
    for (i = 0; i < s->count(s->context); ++i)
    {
        actor = s->actor(s->context, i);
        if (s->owns_body(s->context, actor, body))
            return actor;
    }
    s->orphan_body(s->context);
    return NULL;
}
int mm_scene_background_tag(MMTag *out, const MMSceneEventServices *s)
{
    const MMSceneTrack *track = &s->owner->tracks[MM_SCENE_STARTS];
    MMSceneTrackEvent event;
    const void *payload;
    MMI32 i, bytes;
    for (i = 0; (MMU32)i < track->rows.count; ++i)
    {
        if (mm_scene_track_get(track, i, &event) && event.kind == MM_SCENE_SET_BACKGROUND)
        {
            payload = mm_scene_track_payload(track, i, &bytes);
            if (!payload || bytes < (MMI32)sizeof(*out))
                return 0;
            memcpy(out, payload, sizeof(*out));
            return 1;
        }
    }
    return 0;
}
static void adopt(int slot, void *object, const MMSceneEventServices *s)
{
    if (s->owner->owned[slot])
        s->diagnostic(s->context, MM_SCENE_EVENT_OWNER_OCCUPIED);
    s->owner->owned[slot] = object;
}
static void require_background(const MMSceneEventServices *s)
{
    if (!s->owner->background)
        s->diagnostic(s->context, MM_SCENE_EVENT_NO_BACKGROUND);
}
int mm_scene_caption_seek(void *caption, MMI32 frame, const MMSceneEventServices *s)
{
    return s->with_caption(caption, mm_text_box_apply_goto, &frame) > 0;
}
static int caption_lifetime(void *p, MMTextBoxState *state, MMTextBoxRuntime *box,
                            const MMTextBoxRuntimeServices *runtime)
{
    (void)box;
    return mm_text_box_lifetime(state, (MMTextBoxLifetime *)p, runtime);
}
int mm_scene_caption_lifetime(void *caption, MMI32 *first, MMI32 *last, const MMSceneEventServices *s)
{
    MMTextBoxLifetime life;
    if (s->with_caption(caption, caption_lifetime, &life) <= 0)
        return 0;
    *first = life.first;
    *last = life.last;
    return 1;
}
static void play_sound_packet(MMSceneSound *packet, MMU32 start, const MMSceneEventServices *s)
{
    if (s->sound_playback.queue)
        mm_scene_sound_play_bound(packet, start, &s->sound_playback);
    else if (s->play_sound)
        s->play_sound(s->context, packet, start);
}

MMU32 mm_scene_sound_background_offset(MMI32 frame, MMI32 first, int *overflow)
{
    MMI32 signed_frames = mm_signed_word((MMU32)frame - (MMU32)first);
    MMU32 magnitude = signed_frames < 0 ? 0U - (MMU32)signed_frames : (MMU32)signed_frames;
    MMU32 q = magnitude / 6U, r = (magnitude % 6U) * 1000U / 6U,
               limit = signed_frames < 0 ? 2147483648UL : 2147483647UL;
    *overflow = q > limit / 1000U || (q == limit / 1000U && r > limit % 1000U);
    q = q * 1000U + r;
    return signed_frames < 0 ? 0U - q : q;
}

void mm_scene_sound_background_play(const MMSceneEventServices *s)
{
    MMSceneSound *packet = s->owner->owned[MM_SCENE_BACKGROUND_SOUND];
    MMU32 start;
    int overflow;
    if (!packet)
        return;
    start = mm_scene_sound_background_offset(s->owner->data.currentFrame, s->owner->runtime.background_frame,
                                             &overflow);
    if (overflow)
        s->diagnostic(s->context, MM_SCENE_EVENT_SOUND_OFFSET_OVERFLOW);
    play_sound_packet(packet, start, s);
}

static int play_sound_event(MMI32 frame, MMSceneSound *packet, const MMSceneTrack *track,
                            MMI32 row, MMU32 disabled, const MMSceneEventServices *s)
{
    void *copy;
    if (track)
    {
        MMI32 bytes = 0;
        packet = mm_scene_track_payload(track, row, &bytes);
        if (!mm_scene_sound_span(packet, bytes))
            return 0;
    }
    if (packet->sty == MM_SCENE_EVENT_MIDI)
    {
        if (s->owners.sound.memory)
        {
            MMSceneSoundPacketServices packets = {0};
            packets.memory = s->owners.sound.memory;
            copy = track ? mm_scene_sound_track(track, row, &packets)
                         : mm_scene_sound_duplicate(packet, &packets);
        }
        else
            copy = s->duplicate_sound(s->context, packet);
        if (!copy)
            return 0;
        mm_scene_owner_drop(s->owner, MM_SCENE_BACKGROUND_SOUND, &s->owners);
        adopt(MM_SCENE_BACKGROUND_SOUND, copy, s);
        s->owner->runtime.background_frame = frame;
    }
    if (!(disabled & MM_SCENE_EFFECT_SOUNDS))
    {
        if (track && s->sound_playback.queue)
            mm_scene_sound_play_track(track, row, 0, &s->sound_playback);
        else
            play_sound_packet(track ? mm_scene_track_payload(track, row, NULL) : packet, 0, s);
    }
    return 1;
}

void mm_scene_actor_attach(void *actor, const MMSceneEventServices *s)
{
    const MMActorSceneServices *attachment = s->actor_attachment;
    if (attachment)
    {
        MMActorOwner *owner = attachment->owner(attachment->context, actor);
        mm_actor_bind_scene(&owner->runtime, s->context, attachment);
    }
    else
        s->bind_actor(s->context, actor);
}

int mm_scene_actor_seek(void *actor, const MMSceneEventServices *s)
{
    MMActorPlaybackServices playback;
    MMI32 frame = s->owner->data.currentFrame;
    s->bind_actor_playback(actor, &playback);
    return playback.owner->runtime.body &&
           mm_actor_owner_seek(playback.owner, frame, NULL, &playback.timeline, &playback.effects) > 0;
}

int mm_scene_play_event(MMI32 frame, int kind, void *payload, MMU32 disabled,
                              const MMSceneEventServices *s)
{
    void *object, *c = s->context;
    MMBackgroundOwner *background;
    MMTag tag;
    MMI32 value, delay;
    int text, list;
    switch (kind)
    {
    case MM_SCENE_PLAY_SOUND:
        return play_sound_event(frame, payload, NULL, 0, disabled, s);
    case MM_SCENE_SET_BACKGROUND:
        memcpy(&tag, payload, sizeof(tag));
        if (s->background_reader)
            background = mm_tag_fetch_owned(&tag, s->background_reader, mm_background_owner_services(), 0,
                                            &s->background_tags);
        else
            background = s->fetch_background ? s->fetch_background(c, &tag) : NULL;
        if (!background)
            return 0;
        if (!s->set_camera(c, background, 0))
        {
            mm_background_owner_release(background);
            return 0;
        }
        if (s->playback && s->playback->transition == MM_SCENE_EVENT_NIL_TRANSITION)
            s->playback->transition = MM_SCENE_EVENT_CUT_TRANSITION;
        if (s->owner->background)
            s->diagnostic(c, MM_SCENE_EVENT_OWNER_OCCUPIED);
        s->owner->background = background;
        s->owner->background_tag = tag;
        break;
    case MM_SCENE_ADD_ACTOR:
    case MM_SCENE_ADD_TEXT:
        text = kind == MM_SCENE_ADD_TEXT;
        list = text ? MM_SCENE_TEXTS : MM_SCENE_ACTORS;
        memcpy(&object, payload, sizeof(object));
        if (!mm_scene_member_append(s->owner, list, object))
            return 0;
        if (!text)
            mm_scene_actor_attach(object, s);
        if (!(text ? mm_scene_caption_seek(object, s->owner->data.currentFrame, s) : mm_scene_actor_seek(object, s)))
        {
            mm_scene_member_remove(s->owner, list, mm_scene_member_count(s->owner, list) - 1);
            return 0;
        }
        break;
    case MM_SCENE_PAUSE:
        memcpy(&value, payload, sizeof(value));
        s->pause_type(c, value);
        if (s->playback && !(disabled & MM_SCENE_EFFECT_PAUSES))
        {
            memcpy(&delay, (const unsigned char *)payload + sizeof(value), sizeof(delay));
            mm_playback_set_wait(s->playback, value, delay);
        }
        break;
    case MM_SCENE_CHANGE_CAMERA:
        require_background(s);
        if (disabled & MM_SCENE_EFFECT_CAMERAS)
            return 1;
        memcpy(&value, payload, sizeof(value));
        if (!s->set_camera(c, s->owner->background, value))
            return 0;
        break;
    default:
        s->diagnostic(c, MM_SCENE_EVENT_UNKNOWN);
        break;
    }
    return 1;
}
static int play_row(const MMSceneTrack *track, MMI32 index, const MMSceneTrackEvent *event,
                    MMU32 disabled, const MMSceneEventServices *s)
{
    if (event->kind == MM_SCENE_PLAY_SOUND)
        return play_sound_event(event->frame, NULL, track, index, disabled, s);
    return mm_scene_play_event(event->frame, event->kind,
                               mm_scene_track_payload(track, index, NULL), disabled, s);
}
int mm_scene_play_frame_event(MMI32 index, MMU32 disabled, const MMSceneEventServices *s)
{
    const MMSceneTrack *track = &s->owner->tracks[MM_SCENE_FRAMES];
    MMSceneTrackEvent event;
    return mm_scene_track_get(track, index, &event) && play_row(track, index, &event, disabled, s);
}

typedef struct SceneFrameAdvance
{
    const MMSceneEventServices *services;
    const MMSceneTrack *track;
    MMSceneTrackEvent event;
    int *sound;
} SceneFrameAdvance;

static int read_advance_event(void *context, size_t row, MMI32 *frame)
{
    SceneFrameAdvance *advance = context;
    if (row >= advance->track->rows.count)
        return 0;
    if (!mm_scene_track_get(advance->track, (MMI32)row, &advance->event))
        return -1;
    *frame = advance->event.frame;
    return 1;
}

static int apply_advance_event(void *context, size_t row, MMU32 disabled)
{
    const SceneFrameAdvance *advance = context;
    MMSceneOwner *owner = advance->services->owner;
    if (!play_row(advance->track, (MMI32)row, &advance->event,
                  disabled | owner->runtime.disabled, advance->services))
        return 0;
    if (advance->event.kind == MM_SCENE_PLAY_SOUND && advance->event.frame == owner->data.currentFrame)
        *advance->sound = 1;
    ++owner->runtime.next_event;
    return 1;
}

int mm_scene_advance_frame_events(int *sound, const MMSceneEventServices *s)
{
    SceneFrameAdvance advance;
    MMFrameEffectRows rows = {NULL, 1, read_advance_event, apply_advance_event};
    advance.services = s;
    advance.track = &s->owner->tracks[MM_SCENE_FRAMES];
    advance.sound = sound;
    rows.context = &advance;
    return mm_frame_sound_apply_rows(s->owner->data.currentFrame, (MMU32)s->owner->runtime.next_event, &rows);
}

static int read_sound_origin(const void *context, size_t row, MMI32 *frame)
{
    const MMSceneTrack *track = context;
    MMSceneTrackEvent event;
    if (!mm_scene_track_get(track, (MMI32)row, &event))
        return 0;
    *frame = event.frame;
    return event.kind == MM_SCENE_PLAY_SOUND;
}

static int restore_scene_sound(const MMSceneEventServices *s)
{
    const MMSceneTrack *track = &s->owner->tracks[MM_SCENE_FRAMES];
    const MMI32 count = s->owner->runtime.next_event;
    MMFrameSoundOrigin origin;
    if (count > 0 && mm_frame_sound_resume_origin(s->owner->data.currentFrame, (size_t)count, 1, track,
                                                  read_sound_origin, &origin))
    {
        /* Retail keeps the cached music when this row contains a sampled cue. */
        MMSceneTrackEvent event;
        event.frame = origin.frame;
        event.kind = MM_SCENE_PLAY_SOUND;
        play_row(track, (MMI32)origin.row, &event, s->owner->runtime.disabled | MM_SCENE_EFFECT_SOUNDS, s);
    }
    else
        mm_scene_owner_drop(s->owner, MM_SCENE_BACKGROUND_SOUND, &s->owners);
    return 1;
}

int mm_scene_unplay_event(int kind, const MMSceneEventServices *s)
{
    MMMovieEventView view;
    MMSceneTrack *track = &s->owner->tracks[MM_SCENE_FRAMES];
    MMI32 i, frame, camera;
    int result;
    void *c = s->context;
    if (kind == MM_SCENE_PLAY_SOUND)
        return restore_scene_sound(s);
    if (kind != MM_SCENE_CHANGE_CAMERA)
        return 1;
    require_background(s);
    view = mm_scene_track_event_view(track);
    view.count = s->owner->runtime.next_event;
    i = mm_movie_view_last_event(&view, kind, s->owner->data.currentFrame, 0, &frame);
    if (i >= 0)
    {
        MMSceneTrackEvent event;
        event.frame = frame;
        event.kind = kind;
        result = play_row(track, i, &event, s->owner->runtime.disabled, s);
        if (!result)
            s->diagnostic(c, MM_SCENE_EVENT_RESTORE_FAILED);
        return 1;
    }
    /* Host-order camera payload; frame is unused by camera dispatch. */
    camera = 0;
    if (!mm_scene_play_event(0, kind, &camera, s->owner->runtime.disabled, s))
    {
        s->diagnostic(c, MM_SCENE_EVENT_FIRST_CAMERA_FAILED);
        return 0;
    }
    return 1;
}
int mm_scene_start_events(int actors_only, const MMSceneEventServices *s)
{
    const MMSceneTrack *track = &s->owner->tracks[MM_SCENE_STARTS];
    MMSceneTrackEvent event;
    MMI32 i;
    for (i = 0; (MMU32)i < track->rows.count; ++i)
    {
        if (!mm_scene_track_get(track, i, &event))
            return 0;
        if (actors_only && event.kind != MM_SCENE_ADD_ACTOR)
            continue;
        if (!play_row(track, i, &event, s->owner->runtime.disabled, s))
            return 0;
    }
    return 1;
}
