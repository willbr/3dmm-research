/* Actor sound editing converted from engine actrsnd.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/actor_sound_edit.h"
#include "mm/scene_owner.h"
#include <string.h>
static int cel(const MMActorState *state, MMI32 *out, const MMActorSoundEditServices *s)
{
    MMI32 count = 0;
    return s->runtime.cel_count(s->runtime.context, state->action, &count) &&
           mm_actor_sound_cel(state->cel, count, out);
}
static void remove_event(MMActorState *state, void *events, MMI32 i,
                         const MMActorMotionServices *m, const MMActorSoundEditServices *s)
{
    mm_actor_edit_remove(state, events, i, 1, m, &s->edits);
}
void mm_actor_sound_remove_motion(MMActorState *state, void *events, MMI32 action,
                                        const MMActorMotionServices *m, const MMActorSoundEditServices *s)
{
    MMI32 i, value[2];
    MMActorEvent event;
    MMActorSound sound;
    for (i = state->nextEvent; i < m->event_count(events); ++i)
    {
        m->event(events, i, &event);
        if (event.aet == MM_ACTOR_ADD) break;
        if (event.aet == MM_ACTOR_ACTION)
        {
            m->payload(events, i, value);
            if (value[0] != action) break;
            continue;
        }
        if (event.aet != MM_ACTOR_SOUND) continue;
        m->payload(events, i, &sound);
        if (sound.cel == -1) continue;
        remove_event(state, events, i, m, s);
        --i;
    }
}
int mm_actor_sound_volume(MMActorState *state, MMActorSounds *list, void *events,
                                MMI32 style, int motion, MMI32 volume,
                                const MMActorMotionServices *m, const MMActorSoundEditServices *s)
{
    MMI32 frame, i;
    MMU32 j;
    MMActorEvent event;
    MMActorSound sound;
    MMActorMotionSound record;
    const MMActorEditTables *tables = &s->edits.tables;
    int action_this_frame = 0;
    if (!cel(state, &frame, s)) return 0;
    for (i = state->firstEventInFrame; i < state->nextEvent; ++i)
    {
        m->event(events, i, &event);
        if (event.aet == MM_ACTOR_ACTION) action_this_frame = 1;
        if (event.aet != MM_ACTOR_SOUND) continue;
        m->payload(events, i, &sound);
        if ((sound.cel != -1) != (motion != 0) || sound.style != style) continue;
        sound.volume = volume;
        tables->write_payload(tables->context, i, &sound);
    }
    if (motion && !action_this_frame)
        for (i = state->firstEventInFrame - 1; i > 0; --i)
        {
            m->event(events, i, &event);
            if (event.aet == MM_ACTOR_ACTION) break;
            if (event.aet != MM_ACTOR_SOUND) continue;
            m->payload(events, i, &sound);
            if (sound.style != style || sound.cel != frame) continue;
            sound.volume = volume;
            tables->write_payload(tables->context, i, &sound);
            break;
        }
    if (motion)
        for (j = 0; j < list->count; ++j)
        {
            mm_actor_sounds_get(list, j, &record);
            if (record.sound.cel != frame || record.sound.style != style) continue;
            record.sound.volume = volume;
            mm_actor_sounds_put(list, j, &record);
        }
    mm_scene_owner_mark_edit(s->edits.scene_owner);
    return 1;
}
static int append(const MMActorSound *sound, MMSoundQuery *out, const MMActorSoundEditServices *s)
{
    MMTag tag = sound->tag;
    int added;
    if (!tag.sid)
    {
        const MMMovieSoundServices movie = s->runtime.movie_sound(s->runtime.context);
        if (tag.cache)
            mm_tag_dup(&tag, movie.tags);
        added = mm_movie_sound_resolve(&tag, sound->child, MM_SOUND_NO_SCENE, NULL, &movie) &&
                mm_sound_tags_add(&out->tags, &tag) != NULL;
        mm_tag_close(&tag, movie.tags);
    }
    else
        added = mm_sound_tags_add(&out->tags, &tag) != NULL;
    if (!added)
        return 0;
    out->volume = sound->volume;
    out->loop = sound->loop != 0;
    return 1;
}
int mm_actor_sound_query(const MMActorState *state, const MMActorSounds *list, void *events,
                         MMI32 style, int motion, MMSoundQuery *out,
                         const MMActorMotionServices *m, const MMActorSoundEditServices *s)
{
    MMActorSound sound;
    MMActorMotionSound record;
    MMActorEvent event;
    MMI32 i, frame;
    MMU32 j;
    if (!mm_sound_tags_reserve(&out->tags, MM_ACTOR_SOUND_GROW))
        return 0;
    if (!motion)
        for (i = state->firstEventInFrame; i < state->nextEvent; ++i)
        {
            m->event(events, i, &event);
            if (event.aet != MM_ACTOR_SOUND) continue;
            m->payload(events, i, &sound);
            if (sound.style != style || sound.cel != -1) continue;
            if (!append(&sound, out, s)) goto fail;
        }
    if (motion)
    {
        if (!cel(state, &frame, s)) goto fail;
        for (j = 0; j < list->count; ++j)
        {
            mm_actor_sounds_get(list, j, &record);
            if (record.sound.style != style || record.sound.cel != frame) continue;
            if (!append(&record.sound, out, s)) goto fail;
            break;
        }
    }
    if (!out->tags.count)
        mm_sound_tags_dispose(&out->tags);
    return 1;
fail:
    mm_sound_tags_dispose(&out->tags);
    return 0;
}
int mm_actor_sound_delete(MMActorState *state, MMActorSounds *list, void *events,
                                MMI32 style, int motion, const MMActorMotionServices *m,
                                const MMActorSoundEditServices *s)
{
    MMI32 frame, first, i, last_frame = -1;
    MMU32 j;
    MMActorEvent event;
    MMActorSound sound;
    MMActorMotionSound record;
    if (!cel(state, &frame, s)) return 0;
    first = motion ? state->actionEvent : state->firstEventInFrame;
    for (i = state->nextEvent - 1; i >= first; --i)
    {
        m->event(events, i, &event);
        if (motion && last_frame != -1 && last_frame > event.nfrm) break;
        if (event.aet != MM_ACTOR_SOUND) continue;
        m->payload(events, i, &sound);
        if (sound.style != style || ((sound.cel != -1) != (motion != 0))) continue;
        if (motion && sound.cel != frame) continue;
        remove_event(state, events, i, m, s);
        last_frame = event.nfrm;
    }
    if (motion)
    {
        if (!cel(state, &frame, s)) return 0;
        j = 0;
        while (j < list->count)
        {
            mm_actor_sounds_get(list, j, &record);
            if (record.sound.style == style && record.sound.cel == frame)
                mm_actor_sounds_delete(list, j);
            else ++j;
        }
    }
    mm_scene_owner_mark_edit(s->edits.scene_owner);
    return 1;
}
int mm_actor_sound_in_frame(const MMActorState *state, void *events, MMI32 scene_frame,
                                  const MMActorMotionServices *m)
{
    MMActorEvent event;
    MMI32 i;
    if (scene_frame != state->frame) return 0;
    for (i = state->firstEventInFrame; i < state->nextEvent; ++i)
    {
        m->event(events, i, &event);
        if (event.aet == MM_ACTOR_SOUND) return 1;
    }
    return 0;
}
int mm_actor_sound_resolve_all(void *events, MMU32 scene, const MMActorMotionServices *m,
                                     const MMActorSoundEditServices *s)
{
    MMI32 i;
    MMActorEvent event;
    MMActorSound sound;
    MMMovieSoundServices movie;
    const MMActorEditTables *tables = &s->edits.tables;
    int success = 1;
    for (i = 0; i < m->event_count(events); ++i)
    {
        m->event(events, i, &event);
        if (event.aet != MM_ACTOR_SOUND) continue;
        m->payload(events, i, &sound);
        if (sound.tag.sid) continue;
        movie = s->runtime.movie_sound(s->runtime.context);
        if (!mm_movie_sound_resolve(&sound.tag, sound.child, scene, NULL, &movie)) { success = 0; continue; }
        tables->write_payload(tables->context, i, &sound);
    }
    return success;
}
static int read_sound_info(const MMTag *tag, const MMActorSoundEditServices *s,
                           MMActorSoundInfo *out, MMSoundOwner **owner)
{
    const MMSoundState *value;
    *owner = NULL;
    if (s->read_sound_info)
        return s->read_sound_info(s->context, tag, out);
    *owner = mm_sound_lookup(tag, &s->runtime.lookup);
    if (!*owner)
        return 0;
    value = mm_sound_owner_state(*owner);
    out->style = value->resource.style;
    out->volume = value->resource.volume;
    out->no_sound = value->silent;
    return 1;
}
int mm_actor_sound_set(MMActorState *state, MMActorSounds *list, void *events, MMI32 actor,
                             const MMTag *tag, MMI32 loop, MMI32 queue, int motion,
                             MMI32 volume, MMI32 style, MMU32 external_child,
                             const MMActorMotionServices *m, const MMActorSoundEditServices *s)
{
    MMActorSoundInfo info;
    MMSoundOwner *resource;
    MMActorSound sound, later;
    MMActorEvent event;
    MMI32 i, number;
    if (!read_sound_info(tag, s, &info, &resource)) return 0;
    if (info.style == MM_SOUND_STYLE_MUSIC) { s->midi_error(s->context); goto fail; }
    if (!mm_actor_edit_reserve(&s->edits, 2, 4 + sizeof(MMActorSound))) goto fail;
    memset(&sound, 0, sizeof(sound));
    sound.loop = loop; sound.queue = queue;
    sound.volume = volume == -1 ? info.volume : volume;
    sound.style = style == 0 ? info.style : style;
    sound.no_sound = info.no_sound;
    sound.tag = *tag;
    sound.child = external_child;
    if (!tag->sid)
    {
        const MMMovieSoundServices movie = s->runtime.movie_sound(s->runtime.context);
        if (!mm_movie_sound_child(tag->number, &sound.child, &movie))
            goto fail;
    }
    sound.cel = -1;
    if (motion && !cel(state, &sound.cel, s)) goto fail;
    if (!mm_actor_edit_add_apply(state,list,events,actor,MM_ACTOR_SOUND,sizeof(sound),&sound,m,&s->edits)) goto fail;
    mm_sound_owner_release(resource);
    number = mm_sound_queue_number(sound.style, actor, 1);
    for (i = state->nextEvent; i < m->event_count(events); ++i)
    {
        m->event(events, i, &event);
        if (event.aet == MM_ACTOR_ADD) break;
        if (event.aet != MM_ACTOR_SOUND) continue;
        m->payload(events, i, &later);
        if (mm_sound_queue_number(later.style, actor, 1) != number) continue;
        if (!later.no_sound) break;
        remove_event(state, events, i, m, s); --i;
    }
    if (!s->sounds_suppressed(s->context))
        mm_actor_sound_motion(list, state->action, state->cel, &s->runtime);
    if (s->set_sound_frame)
        s->set_sound_frame(s->context);
    return 1;
fail:
    mm_sound_owner_release(resource);
    return 0;
}
int mm_actor_sound_defaults(MMActorState *state, MMActorSounds *list, void *events, MMI32 actor,
                                  MMI32 action, MMU32 external_child, const MMActorMotionServices *m,
                                  const MMActorSoundEditServices *s)
{
    MMI32 i, count = 0;
    MMTag tag;
    MMActorSoundInfo info;
    MMSoundOwner *resource;
    int exists, success;
    if (!s->runtime.cel_count(s->runtime.context, action, &count)) return 0;
    for (i = 0; i < count; ++i)
    {
        if (!s->default_sound(s->context, action, i, &exists, &tag) || !exists) continue;
        if (!read_sound_info(&tag, s, &info, &resource)) continue;
        /* Original positional call: queue=volume, ordinary, volume=style,
         * style=tYes. Do not silently correct this while migrating policy. */
        success = mm_actor_sound_set(state, list, events, actor, &tag, 0, info.volume, 0, info.style, 1,
                                           external_child, m, s);
        mm_sound_owner_release(resource);
        if (!success) return 0;
    }
    return 1;
}
