/* Scene property editing and playback lifecycle converted from engine/scene.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/scene_control.h"
#include "mm/actor_owner.h"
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

static int reset_caption_scroll(void *context, MMTextBoxState *state, MMTextBoxRuntime *box,
                                const MMTextBoxRuntimeServices *runtime)
{
    const MMI32 *frame = context;
    MMTextBoxLifetime lifetime;
    MMTextBoxRequest view;
    int status;
    (void)box;
    if (state->story)
    {
        if (!mm_text_box_visible(state))
            return 1;
    }
    else
    {
        status = mm_text_box_lifetime(state, &lifetime, runtime);
        if (status < 0)
            return status;
        if (!status || lifetime.first != *frame)
            return 1;
    }
    status = runtime->call(runtime->context, MM_TBOX_VIEW, &view);
    if (status < 0)
        return status;
    if (view.object)
        return runtime->call(runtime->context, MM_TBOX_RESET_SCROLL, &view);
    view.value = MM_TBOX_MISSING_PLAYBACK_VIEW;
    return runtime->call(runtime->context, MM_TBOX_DIAGNOSTIC, &view);
}

static int restore_caption_view(void *context, MMTextBoxState *state, MMTextBoxRuntime *box,
                                const MMTextBoxRuntimeServices *runtime)
{
    MMTextBoxRequest view;
    int status;
    (void)context;
    (void)state;
    (void)box;
    status = runtime->call(runtime->context, MM_TBOX_VIEW, &view);
    if (status < 0)
        return status;
    return view.object ? runtime->call(runtime->context, MM_TBOX_RESTORE_VIEW_BOUNDS, &view) : 1;
}

static int refresh_actor_lifetime(void *actor, const MMScenePlaybackServices *s)
{
    MMActorPlaybackServices playback;
    MMI32 first, last;
    if (!s->bind_actor_playback)
        return s->lifetime(s->context, 0, actor, &first, &last);
    s->bind_actor_playback(actor, &playback);
    return mm_actor_owner_frame_range(playback.owner, NULL, &last, &playback.timeline) != MM_ACTOR_RANGE_UNPLACED;
}

int mm_scene_start_playing(const MMScenePlaybackServices *s)
{
    const MMSceneOwner *owner = s->owner;
    MMSceneRuntimeServices runtime;
    MMI32 i, first, last;
    void *object, *view;
    for (i = 0; i < mm_scene_member_count(owner, MM_SCENE_ACTORS); ++i)
        if (!refresh_actor_lifetime(mm_scene_member_at(owner, MM_SCENE_ACTORS, i), s))
            return 0;
    for (i = 0; i < mm_scene_member_count(owner, MM_SCENE_TEXTS); ++i)
    {
        object = mm_scene_member_at(owner, MM_SCENE_TEXTS, i);
        if (s->with_caption)
        {
            if (s->with_caption(object, reset_caption_scroll, &s->owner->data.currentFrame) < 0)
                return 0;
        }
        else if ((s->story(s->context, object) && s->visible(s->context, object)) ||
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
    s->bind_runtime(s->context, &runtime);
    mm_scene_prerender(1, &runtime);
    return 1;
}
void mm_scene_stop_playing(const MMScenePlaybackServices *s)
{
    const MMSceneOwner *owner = s->owner;
    MMSceneRuntimeServices runtime;
    MMI32 i;
    s->bind_runtime(s->context, &runtime);
    mm_scene_end_prerender(&runtime);
    for (i = 0; i < mm_scene_member_count(owner, MM_SCENE_TEXTS); ++i)
    {
        void *object = mm_scene_member_at(owner, MM_SCENE_TEXTS, i);
        if (s->with_caption)
        {
            if (s->with_caption(object, restore_caption_view, NULL) < 0)
                return;
        }
        else
            s->clean_text(s->context, object);
    }
}
