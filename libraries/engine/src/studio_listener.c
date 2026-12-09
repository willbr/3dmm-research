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
    if (row->cues.tags.count > 1)
        return MM_STUDIO_LISTENER_CHAIN;
    return row->cues.loop ? MM_STUDIO_LISTENER_LOOP : MM_STUDIO_LISTENER_SINGLE;
}

static int init_row(MMStudioListener *listener, MMStudioListenerSlot slot, const MMStudioListenerServices *s)
{
    MMStudioListenerRow *row = &listener->rows[slot];
    MMMovieSoundQueryRequest query = {0};
    MMSoundOwner *sound;
    MMU32 index;
    int status;
    if (!mm_sound_tags_init(&row->cues.tags, s->allocator, s->tags))
        return 0;
    query.target = &listener->target;
    query.style = styles[slot];
    query.motion_match = is_motion(slot);
    query.output = &row->cues;
    status = s->with_edit(s->context, mm_movie_edit_query_sound, &query);
    if (status <= 0)
        return status;
    row->volume = row->cues.volume;
    for (index = 0; index < row->cues.tags.count; ++index)
    {
        status = mm_sound_lookup_status(mm_sound_tags_at(&row->cues.tags, index), NULL, &s->lookup, &sound);
        if (status <= 0)
            return status;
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

void mm_studio_listener_dispose(MMStudioListener *listener)
{
    int index;
    for (index = 0; index < MM_STUDIO_LISTENER_SLOTS; ++index)
        mm_sound_tags_dispose(&listener->rows[index].cues.tags);
}

int mm_studio_listener_init(MMStudioListener *listener, const MMMovieSoundTarget *target, MMI32 object,
                            const MMStudioListenerServices *s)
{
    int speech, effect, status;
    const int actor = target->actor != NULL;
    listener->target = *target;
    listener->object = actor ? object : 0;
    speech = init_row(listener, MM_STUDIO_LISTENER_SPEECH, s);
    status = speech;
    if (status > 0)
    {
        effect = init_row(listener, MM_STUDIO_LISTENER_EFFECT, s);
        status = effect;
        if (status > 0 && !actor)
            status = init_row(listener, MM_STUDIO_LISTENER_MUSIC, s);
        if (status > 0 && actor && speech == ROW_EMPTY)
            status = init_row(listener, MM_STUDIO_LISTENER_MOTION_SPEECH, s);
        if (status > 0 && actor && effect == ROW_EMPTY)
            status = init_row(listener, MM_STUDIO_LISTENER_MOTION_EFFECT, s);
    }
    if (status > 0)
        return 1;
    mm_studio_listener_dispose(listener);
    return status;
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
    if (!row->cues.tags.count || row->volume < 0)
        return 1;
    status = s->stop(s->context);
    if (status <= 0)
        return status;
    request.object = listener->object;
    request.volume = row->volume;
    request.priority = 1;
    request.loop = row->cues.loop;
    request.actor = 1; /* Match the native Listener queue, including scene cues. */
    for (index = 0; index < row->cues.tags.count; ++index)
    {
        status = mm_sound_lookup_status(mm_sound_tags_at(&row->cues.tags, index), NULL, &s->lookup, &sound);
        if (status > 0 && !mm_sound_owner_state(sound)->invalid)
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
    MMMovieSoundLevelRequest request = {0};
    int index;
    request.target = &listener->target;
    request.changes = edits;
    for (index = 0; index < MM_STUDIO_LISTENER_SLOTS; ++index)
    {
        const MMStudioListenerRow *row = &listener->rows[index];
        if (row->cues.tags.count && row->volume != row->cues.volume)
        {
            const MMU32 count = request.count++;
            edits[count].style = styles[index];
            edits[count].volume = row->volume;
            edits[count].motion_match = is_motion((MMStudioListenerSlot)index);
            edits[count].remove = row->volume < 0;
        }
    }
    return s->with_edit(s->context, mm_movie_edit_listener, &request);
}
