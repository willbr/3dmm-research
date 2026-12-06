/* Scene property editing and playback lifecycle converted from engine/scene.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/scene_control.h"
#include "mm/frame_sound.h"
#include "mm/scene_runtime.h"
#include "mm/scene_selection.h"
int mm_scene_name_edit(const MMMovieTitle *name, const MMScenePropertyServices *s)
{
    void *undo = s->new_undo(s->context, MM_SCENE_CONTROL_NAME);
    if (!undo)
        return 0;
    s->title(s->context, undo)->name = s->data->name;
    if (!s->commit(s->context, undo))
    {
        s->release(s->context, undo);
        return 0;
    }
    s->release(s->context, undo);
    s->data->name = *name;
    return 1;
}
int mm_scene_transition_edit(MMI32 transition, const MMScenePropertyServices *s)
{
    void *undo = s->new_undo(s->context, MM_SCENE_CONTROL_TRANSITION);
    if (!undo)
        return 0;
    s->transition(s->context, undo)->transition = s->data->transition;
    if (!s->commit(s->context, undo))
    {
        s->release(s->context, undo);
        return 0;
    }
    s->release(s->context, undo);
    s->data->transition = transition;
    return 1;
}
static int failed(const MMScenePropertyUndoServices *s)
{
    s->flush(s->context);
    s->clear(s->context);
    return 0;
}
int mm_scene_title_swap(MMSceneTitleUndo *p, const MMScenePropertyUndoServices *s)
{
    MMSceneState *data;
    MMMovieTitle old;
    if (!s->switch_scene(s->context))
        return failed(s);
    data = s->scene(s->context);
    old = data->name;
    data->name = p->name;
    p->name = old;
    s->flush(s->context);
    return 1;
}
int mm_scene_transition_swap(MMSceneTransitionUndo *p, const MMScenePropertyUndoServices *s)
{
    MMSceneState *data;
    MMI32 old;
    if (!s->switch_scene(s->context) || !s->seek(s->context))
        return failed(s);
    data = s->scene(s->context);
    old = data->transition;
    data->transition = p->transition;
    p->transition = old;
    s->flush(s->context);
    return 1;
}
int mm_scene_prepare_playback(MMFrameSoundQueue *sounds, const MMSceneSelectionServices *selection,
                              const MMSceneRuntimeServices *runtime, const MMScenePlaybackServices *playback)
{
    sounds->duration = MM_FRAME_SOUND_LONG;
    selection->owner->runtime.disabled &= ~(MMU32)MM_SCENE_EFFECT_PAUSES;
    mm_scene_select_actor(NULL, selection);
    mm_scene_select_text(NULL, selection);
    return mm_scene_replay(MM_SCENE_EFFECT_PAUSES | MM_SCENE_EFFECT_SOUNDS | MM_SCENE_EFFECT_ACTORS, runtime) &&
           mm_scene_start_playing(playback);
}

int mm_scene_start_playing(const MMScenePlaybackServices *s)
{
    const MMSceneOwner *owner = s->owner;
    MMI32 i, first, last;
    void *object, *view;
    for (i = 0; i < mm_scene_member_count(owner, MM_SCENE_ACTORS); ++i)
        if (!s->lifetime(s->context, 0, mm_scene_member_at(owner, MM_SCENE_ACTORS, i), &first, &last))
            return 0;
    for (i = 0; i < mm_scene_member_count(owner, MM_SCENE_TEXTS); ++i)
    {
        object = mm_scene_member_at(owner, MM_SCENE_TEXTS, i);
        if ((s->story(s->context, object) && s->visible(s->context, object)) ||
            (!s->story(s->context, object) && s->lifetime(s->context, 1, object, &first, &last) &&
             first == owner->data.currentFrame))
        {
            view = s->view(s->context, object);
            if (view)
                s->scroll(s->context, view);
            else
                s->missing_view(s->context);
        }
    }
    s->prerender(s->context, 1);
    return 1;
}
void mm_scene_stop_playing(const MMScenePlaybackServices *s)
{
    const MMSceneOwner *owner = s->owner;
    MMI32 i;
    s->prerender(s->context, 0);
    for (i = 0; i < mm_scene_member_count(owner, MM_SCENE_TEXTS); ++i)
        s->clean_text(s->context, mm_scene_member_at(owner, MM_SCENE_TEXTS, i));
}
