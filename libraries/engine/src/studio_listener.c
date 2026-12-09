/* Listener easel policy converted from Studio esl.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/studio_listener.h"

static const MMI32 styles[MM_STUDIO_LISTENER_SLOTS] = {
    MM_SOUND_STYLE_SPEECH, MM_SOUND_STYLE_EFFECT, MM_SOUND_STYLE_SPEECH,
    MM_SOUND_STYLE_EFFECT, MM_SOUND_STYLE_MUSIC
};

enum { ROW_EMPTY = 1, ROW_PRESENT = 2 };

static int is_motion(MMStudioListenerSlot slot)
{
    return slot == MM_STUDIO_LISTENER_MOTION_SPEECH || slot == MM_STUDIO_LISTENER_MOTION_EFFECT;
}

static MMStudioListenerIcon row_icon(MMStudioListenerSlot slot, const MMStudioListenerRow *row)
{
    if (is_motion(slot))
        return MM_STUDIO_LISTENER_MATCH;
    if (row->count > 1)
        return MM_STUDIO_LISTENER_CHAIN;
    return row->loop ? MM_STUDIO_LISTENER_LOOP : MM_STUDIO_LISTENER_SINGLE;
}

static int init_row(MMStudioListenerRow *row, MMStudioListenerSlot slot, const MMStudioListenerServices *s)
{
    MMSoundOwner *sound;
    MMU32 index;
    int status = s->query(s->context, styles[slot], is_motion(slot), row);
    if (status <= 0)
        return status;
    row->volume = row->initial_volume;
    for (index = 0; index < row->count; ++index)
    {
        sound = NULL;
        status = s->fetch(s->context, row->tags, index, &sound);
        if (status <= 0 || !sound)
        {
            mm_sound_owner_release(sound);
            return status < 0 ? status : 0;
        }
        if (!mm_sound_owner_state(sound)->invalid)
        {
            const MMStringValue name = mm_sound_owner_name(sound);
            status = s->set_name(s->context, slot, &name);
            mm_sound_owner_release(sound);
            if (status > 0)
                status = s->show_controls(s->context, slot, row->volume, row_icon(slot, row));
            return status > 0 ? ROW_PRESENT : status;
        }
        mm_sound_owner_release(sound);
    }
    return ROW_EMPTY;
}

int mm_studio_listener_dispose(MMStudioListener *listener, const MMStudioListenerServices *s)
{
    int index, status = 1;
    for (index = 0; index < MM_STUDIO_LISTENER_SLOTS; ++index)
    {
        MMStudioListenerRow *row = &listener->rows[index];
        void *tags = row->tags;
        row->tags = NULL;
        row->count = 0;
        if (tags)
        {
            int released = s->release_tags(s->context, tags);
            if (status > 0 && released < 0)
                status = released;
        }
    }
    return status;
}

int mm_studio_listener_init(MMStudioListener *listener, int actor, MMI32 object, const MMStudioListenerServices *s)
{
    int speech, effect, status, cleanup;
    listener->object = actor ? object : 0;
    speech = init_row(&listener->rows[MM_STUDIO_LISTENER_SPEECH], MM_STUDIO_LISTENER_SPEECH, s);
    status = speech;
    if (status > 0)
    {
        effect = init_row(&listener->rows[MM_STUDIO_LISTENER_EFFECT], MM_STUDIO_LISTENER_EFFECT, s);
        status = effect;
        if (status > 0 && !actor)
            status = init_row(&listener->rows[MM_STUDIO_LISTENER_MUSIC], MM_STUDIO_LISTENER_MUSIC, s);
        if (status > 0 && actor && speech == ROW_EMPTY)
            status = init_row(&listener->rows[MM_STUDIO_LISTENER_MOTION_SPEECH], MM_STUDIO_LISTENER_MOTION_SPEECH, s);
        if (status > 0 && actor && effect == ROW_EMPTY)
            status = init_row(&listener->rows[MM_STUDIO_LISTENER_MOTION_EFFECT], MM_STUDIO_LISTENER_MOTION_EFFECT, s);
    }
    if (status > 0)
        return 1;
    cleanup = mm_studio_listener_dispose(listener, s);
    return status == 0 && cleanup < 0 ? cleanup : status;
}

int mm_studio_listener_volume(MMStudioListener *listener, MMI32 slot, MMI32 volume)
{
    if (slot < 0 || slot >= MM_STUDIO_LISTENER_SLOTS)
        return 0;
    listener->rows[slot].volume = volume;
    return 1;
}

int mm_studio_listener_preview(const MMStudioListener *listener, MMI32 slot, int play,
                               const MMStudioListenerServices *s)
{
    const MMStudioListenerRow *row;
    MMSoundOwner *sound;
    MMFrameSoundRequest request = {0};
    MMU32 index;
    int status;
    if (!play)
        return s->stop(s->context);
    if (slot < 0 || slot >= MM_STUDIO_LISTENER_SLOTS)
        return 0;
    row = &listener->rows[slot];
    if (!row->count || row->volume < 0)
        return 1;
    status = s->stop(s->context);
    if (status <= 0)
        return status;
    request.object = listener->object;
    request.volume = row->volume;
    request.priority = 1;
    request.loop = row->loop;
    request.actor = 1; /* Match the native Listener queue, including scene cues. */
    for (index = 0; index < row->count; ++index)
    {
        sound = NULL;
        status = s->fetch(s->context, row->tags, index, &sound);
        if (status > 0 && sound && !mm_sound_owner_state(sound)->invalid)
        {
            request.sound = sound;
            request.style = mm_sound_owner_state(sound)->resource.style;
            request.queued = index > 0;
            status = s->play(s->context, &request);
        }
        mm_sound_owner_release(sound);
        if (status < 0)
            return status;
    }
    return 1;
}

int mm_studio_listener_accept(const MMStudioListener *listener, const MMStudioListenerServices *s)
{
    MMSoundLevelEdit edits[MM_STUDIO_LISTENER_SLOTS];
    MMU32 count = 0;
    int index;
    for (index = 0; index < MM_STUDIO_LISTENER_SLOTS; ++index)
    {
        const MMStudioListenerRow *row = &listener->rows[index];
        if (row->count && row->volume != row->initial_volume)
        {
            edits[count].style = styles[index];
            edits[count].volume = row->volume;
            edits[count].motion_match = is_motion((MMStudioListenerSlot)index);
            edits[count].remove = row->volume < 0;
            ++count;
        }
    }
    return s->apply(s->context, edits, count);
}
