/* Actor undo converted from engine actredit.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/actor_undo.h"
#include "mm/actor_transform_edit.h"
#include "mm/movie_content.h"
#include "mm/scene_content.h"
#include "mm/scene_runtime.h"
#include <stddef.h>
#include <string.h>
int mm_actor_undo_init(MMActorUndoState *state, MMMovieUndoContext *base, unsigned unit)
{
    if (unit != 1 && unit != 2) return 0;
    memset(state, 0, sizeof(*state)); state->base = base;
    return mm_movie_title_init(&state->name, unit);
}
int mm_actor_undo_set_name(MMActorUndoState *state, const void *text, MMU32 count)
{
    return mm_movie_title_set(&state->name, text, count);
}
void mm_actor_undo_set_actor(MMActorUndoState *state,void *actor,const MMActorUndoServices *s)
{
    state->actor = actor;
    s->actors.retain(s->actors.context, actor);
}
void mm_actor_undo_dispose(MMActorUndoState *state,const MMActorUndoServices *s)
{
    if (state->actor)
    {
        s->actors.release(s->actors.context, state->actor);
        state->actor = NULL;
    }
    mm_actor_track_revision_dispose(&state->track);
    if (state->text.template_object)
    {
        s->actors.release_template(s->actors.context, state->text.template_object);
        mm_tag_close(&state->text.template_tag, state->text.events.tags);
        mm_actor_track_revision_dispose(&state->text.events);
        state->text.template_object = NULL;
    }
}
static int swap_name(MMActorUndoState *state, void *movie, MMI32 id, const MMActorUndoServices *s, int checked)
{
    MMMovieRollCallServices rollcall;
    MMMovieTitle current;
    const void *text;
    MMU32 count;
    if (!state->name.count)
        return 1;
    s->bind_rollcall(s->context, movie, &rollcall);
    if (!mm_movie_rollcall_name(&rollcall.data->actors, state->actor_id, &text, &count))
        return 0;
    /* Renaming can invalidate the borrowed text even when the actor ID stays
     * the same. Copy the old name before writing to the roll call. */
    mm_movie_title_init(&current,state->name.unit);
    if (!mm_movie_title_set(&current,text,count))
        return 0;
    if (!mm_movie_rollcall_rename(id, mm_movie_title_text(&state->name), state->name.count, &rollcall) && checked)
        return 0;
    state->name=current;
    return 1;
}
void *mm_actor_undo_prepare_scene(const MMMovieUndoContext *base, const MMActorUndoServices *s)
{
    MMSceneRuntimeServices runtime;
    void *scene;
    if (!s->switch_scene(s->context, base->movie, base->scene))
        return NULL;
    scene = s->current_scene(s->context, base->movie);
    s->bind_runtime(s->context, scene, &runtime);
    if (!mm_scene_goto(base->frame, &runtime))
    {
        s->clear_undo(s->context, base->movie);
        return NULL;
    }
    s->flush(s->context, base->movie);
    return s->current_scene(s->context, base->movie);
}

void mm_actor_undo_tracks_changed(void *scene, const MMActorUndoServices *s)
{
    MMSceneRuntimeServices runtime;
    s->bind_runtime(s->context, scene, &runtime);
    runtime.notice(runtime.context, MM_SCENE_DIRTY, 0);
    mm_scene_refresh_sound_indicator(&runtime);
}

void mm_actor_undo_update_range(void *scene, const MMI32 *closing, const MMActorUndoServices *s)
{
    MMSceneRuntimeServices runtime;
    s->bind_runtime(s->context, scene, &runtime);
    mm_scene_extend_range(&runtime);
    if (closing)
    {
        runtime.events.owner->data.lastFrame = *closing;
        runtime.notice(runtime.context, MM_SCENE_INVALIDATE_VIEWS_AND_SCROLLBARS, 0);
    }
}

void mm_actor_undo_select_actor(void *actor, int actor_view_only, const MMSceneContentServices *content)
{
    const MMSceneSelectionServices *selection = &content->selection;
    if (!actor_view_only || selection->view_mode(selection->context) == 0)
        mm_scene_select_actor(actor, selection);
}

static int toggle_membership(MMActorUndoState *state, void *movie, void *old, const MMActorUndoServices *s)
{
    const MMActorOwnerServices *actors = &s->actors;
    MMSceneContentServices content;
    void *scene;
    MMI32 id;
    if (old)
        actors->retain(actors->context, old);
    if (!state->actor)
    {
        scene = s->current_scene(s->context, movie);
        id = actors->owner(actors->context, old)->runtime.actor;
        s->bind_content(s->context, scene, &content);
        mm_scene_actor_remove(id, &content);
    }
    else
    {
        id = actors->owner(actors->context, state->actor)->runtime.actor;
        swap_name(state, movie, id, s, 0);
        if (state->actor_id != id)
        {
            scene = s->current_scene(s->context, movie);
            s->bind_content(s->context, scene, &content);
            mm_scene_actor_remove(state->actor_id, &content);
            state->actor_id = id;
        }
        scene = s->current_scene(s->context, movie);
        s->bind_content(s->context, scene, &content);
        if (!mm_scene_actor_add(state->actor, &content))
        {
            if (old)
                actors->release(actors->context, old);
            return 0;
        }
        scene = s->current_scene(s->context, movie);
        s->bind_content(s->context, scene, &content);
        mm_actor_undo_select_actor(state->actor, 1, &content);
        actors->release(actors->context, state->actor);
        state->actor = NULL;
    }
    scene = s->current_scene(s->context, movie);
    mm_actor_undo_update_range(scene, NULL, s);
    state->actor = old;
    if (old)
        mm_actor_owner_reset(old, actors);
    if (state->sound)
        s->play(s->context, movie);
    else
        s->flush(s->context, movie);
    return 1;
}

int mm_actor_undo_toggle(MMActorUndoState *state,const MMActorUndoServices *s)
{
    MMMovieUndoContext base = *state->base;
    MMSceneContentServices content;
    void *scene = mm_actor_undo_prepare_scene(&base, s);
    void *old;
    if (!scene) return 0;
    s->bind_content(s->context, scene, &content);
    old = mm_scene_actor_find(state->actor_id, &content);
    if (state->text.template_object)
    {
        MMI32 id = state->text.actor;
        int applied = 0;
        if (old)
        {
            MMMovieContentServices movie;
            s->bind_movie_content(s->context, base.movie, &movie);
            applied = mm_movie_exchange_text(old, &state->text, &state->name, base.frame, &movie);
        }
        if (applied)
        {
            state->actor_id = id;
            mm_actor_undo_select_actor(old, 1, &content);
            mm_actor_undo_update_range(scene, NULL, s);
        }
        s->flush(s->context, base.movie);
        return applied;
    }
    if (state->track.track.events)
    {
        MMActorSubrouteEditServices edit;
        MMI32 current_last = 0;
        int named;
        int applied = 0;
        if (state->has_scene_last)
        {
            MMSceneRuntimeServices runtime;
            s->bind_runtime(s->context, scene, &runtime);
            current_last = runtime.events.owner->data.lastFrame;
        }
        named = old && swap_name(state, base.movie, state->actor_id, s, 1);
        if (named)
        {
            s->bind_track_edit(s->context, old, &edit);
            applied = mm_actor_owner_exchange_track(edit.live, &state->track, base.frame, &edit);
        }
        if (applied)
        {
            int actor_view = state->sound || state->select_in_actor_view;
            mm_actor_undo_tracks_changed(scene, s);
            if (state->sooner_later)
                mm_actor_owner_freeze_time(edit.live, 0);
            mm_actor_undo_select_actor(old, actor_view, &content);
            mm_actor_undo_update_range(scene, state->has_scene_last ? &state->scene_last : NULL, s);
            if (state->has_scene_last)
                state->scene_last = current_last;
        }
        else if (named)
            swap_name(state, base.movie, state->actor_id, s, 1);
        if (applied && state->sound)
            s->play(s->context, base.movie);
        else
            s->flush(s->context, base.movie);
        return applied;
    }
    return toggle_membership(state, base.movie, old, s);
}
int mm_actor_undo_redo(MMActorUndoState *state,const MMActorUndoServices *s)
{
    MMI32 frame; int result;
    if (!state->sooner_later) return s->invoke_undo(s->context);
    frame=state->base->frame; state->base->frame=state->last_frame;
    result=s->invoke_undo(s->context);
    state->base->frame=frame; return result;
}
int mm_actor_undo_create(void *snapshot,MMI32 id,int sound,const void *name,MMU32 count,
    const MMActorOwnerServices *actors,const MMActorUndoCreateServices *s)
{
    void *undo;
    MMActorUndoState *state=s->create(s->context,&undo);
    if (!state) return 0;
    state->actor=snapshot;
    actors->retain(actors->context,snapshot);
    state->actor_id=id;
    state->sound=sound;
    if (name) mm_actor_undo_set_name(state,name,count);
    if (!s->add(s->context,undo))
    { s->clear(s->context); s->release(s->context,undo); return 0; }
    s->release(s->context,undo);
    mm_actor_owner_reset(snapshot,actors);
    return 1;
}

int mm_actor_undo_create_track(MMActorTrackRevision *revision, MMI32 actor, MMI32 frame,
                               const MMI32 *scene_last, const MMActorUndoCreateServices *s)
{
    void *handle;
    MMActorUndoState *state;
    int registered;
    if (s->reserve && !s->reserve(s->context))
        return 0;
    state = s->create(s->context, &handle);
    if (!state)
        return 0;
    state->actor_id = actor;
    state->track = *revision;
    state->has_scene_last = scene_last != NULL;
    if (scene_last)
        state->scene_last = *scene_last;
    registered = s->add(s->context, handle);
    if (registered)
    {
        state->base->frame = frame;
        mm_actor_track_init(&revision->track);
    }
    else
        mm_actor_track_init(&state->track.track);
    s->release(s->context, handle);
    return registered;
}

int mm_actor_undo_create_text(MMActorTextRevision *revision, MMI32 actor, const MMMovieTitle *name,
                              const MMActorUndoCreateServices *s)
{
    void *handle;
    MMActorUndoState *state;
    int registered;
    if (s->reserve && !s->reserve(s->context))
        return 0;
    state = s->create(s->context, &handle);
    if (!state)
        return 0;
    state->actor_id = actor;
    state->name = *name;
    registered = s->add(s->context, handle);
    if (registered)
    {
        state->text = *revision;
        revision->template_object = NULL;
        mm_actor_track_init(&revision->events.track);
    }
    s->release(s->context, handle);
    return registered;
}
