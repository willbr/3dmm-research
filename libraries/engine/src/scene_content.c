/* Scene actor/caption editing converted from engine/scene.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/scene_content.h"
#include "mm/frame_sound.h"
#include "mm/wide.h"
static int insert_start(MMSceneTrack *track, MMI32 index, int kind, void *object)
{
    MMSceneTrackEvent event;
    event.frame = 0;
    event.kind = kind;
    return mm_scene_track_insert(track, index, sizeof(object), &object, &event);
}
static void *start_object(const MMSceneTrack *track, MMI32 index, int kind)
{
    MMSceneTrackEvent event;
    void *object;
    if (!mm_scene_track_get(track, index, &event) || event.kind != kind ||
        !mm_scene_track_get_object(track, index, &object))
        return NULL;
    return object;
}
static void release(void *p, const MMSceneContentServices *s)
{
    s->events.owners.release(s->events.owners.context, p);
}
static void remove_extras(MMI32 id, const MMSceneContentServices *s)
{
    MMSceneOwner *owner = s->events.owner;
    MMI32 i;
    void *entry;
    for (i = mm_scene_member_count(owner, MM_SCENE_SELECTION) - 1; i >= 0; --i)
    {
        entry = mm_scene_member_at(owner, MM_SCENE_SELECTION, i);
        if (entry && s->actor_id(s->context, entry) == id)
            mm_scene_member_remove(owner, MM_SCENE_SELECTION, i);
    }
}
static MMI32 actor_index(MMI32 id, const MMSceneContentServices *s)
{
    MMI32 i;
    for (i = 0; i < mm_scene_member_count(s->events.owner, MM_SCENE_ACTORS); ++i)
        if (s->actor_id(s->context, mm_scene_member_at(s->events.owner, MM_SCENE_ACTORS, i)) == id)
            return i;
    return -1;
}
void *mm_scene_actor_find(MMI32 id, const MMSceneContentServices *s)
{
    return mm_scene_member_at(s->events.owner, MM_SCENE_ACTORS, actor_index(id, s));
}
int mm_scene_actor_add(void *actor, const MMSceneContentServices *s)
{
    MMSceneTrack *track = &s->events.owner->tracks[MM_SCENE_STARTS];
    MMI32 i, j;
    void *old;
    int ok;
    for (i = 0; (MMU32)i < track->rows.count; ++i)
    {
        old = start_object(track, i, MM_SCENE_ADD_ACTOR);
        if (!old || s->actor_id(s->context, old) != s->actor_id(s->context, actor))
            continue;
        for (j = 0; j < mm_scene_member_count(s->events.owner, MM_SCENE_ACTORS); ++j)
        {
            old = mm_scene_member_at(s->events.owner, MM_SCENE_ACTORS, j);
            if (s->actor_id(s->context, old) != s->actor_id(s->context, actor))
                continue;
            s->retain(s->context, actor);
            s->events.bind_actor(s->events.context, actor);
            if (!mm_scene_actor_seek(actor, &s->events) ||
                !s->actor_ready(s->context, actor) ||
                !mm_scene_track_put(track, i, sizeof(actor), &actor))
            {
                release(actor, s);
                return 0;
            }
            mm_scene_member_replace(s->events.owner, MM_SCENE_ACTORS, j, actor);
            mm_scene_select_actor(actor, &s->selection);
            remove_extras(s->actor_id(s->context, old), s);
            s->hide_actor(s->context, old);
            release(old, s);
            s->invalidate(s->context);
            s->dirty(s->context);
            s->indicator(s->context);
            return 1;
        }
        s->diagnostic(s->context, MM_SCENE_CONTENT_ACTOR_ROLL_MISSING);
    }
    if (!insert_start(track, 0, MM_SCENE_ADD_ACTOR, actor))
        return 0;
    s->retain(s->context, actor);
    if (!s->add_roll(s->context, actor, 1))
    {
        mm_group_delete(&track->rows, 0);
        release(actor, s);
        return 0;
    }
    ok = mm_scene_play_event(0, MM_SCENE_ADD_ACTOR, &actor, s->events.owner->runtime.disabled, &s->events);
    if (ok && !s->actor_ready(s->context, actor))
    {
        mm_scene_member_remove(s->events.owner, MM_SCENE_ACTORS,
                               mm_scene_member_count(s->events.owner, MM_SCENE_ACTORS) - 1);
        ok = 0;
    }
    if (!ok)
    {
        s->remove_roll(s->context, actor, 0);
        mm_group_delete(&track->rows, 0);
        release(actor, s);
        return 0;
    }
    s->invalidate(s->context);
    s->dirty(s->context);
    s->indicator(s->context);
    return 1;
}
int mm_scene_actor_add_onstage(void *actor, const MMSceneContentServices *s)
{
    if (!mm_scene_actor_add(actor, s))
        return 0;
    if (!mm_actor_stage_apply(actor, 1, s->stage))
    {
        mm_scene_actor_remove(s->actor_id(s->context, actor), s);
        return 0;
    }
    mm_scene_select_actor(actor, &s->selection);
    return 1;
}
typedef struct ActorRemoval
{
    void *actor;
    MMI32 event, member;
} ActorRemoval;

static int prepare_removal(MMI32 id, ActorRemoval *removal, const MMSceneContentServices *s)
{
    const MMSceneTrack *track = &s->events.owner->tracks[MM_SCENE_STARTS];
    MMI32 i;
    for (i = 0; (MMU32)i < track->rows.count; ++i)
    {
        void *actor = start_object(track, i, MM_SCENE_ADD_ACTOR);
        if (!actor || s->actor_id(s->context, actor) != id)
            continue;
        removal->event = i;
        removal->member = actor_index(id, s);
        removal->actor = mm_scene_member_at(s->events.owner, MM_SCENE_ACTORS, removal->member);
        if (removal->actor != actor)
        {
            s->diagnostic(s->context, MM_SCENE_CONTENT_ACTOR_ROLL_MISSING);
            return 0;
        }
        return 1;
    }
    s->diagnostic(s->context, MM_SCENE_CONTENT_ACTOR_MISSING);
    return 0;
}

static int remove_actor(MMI32 id, const ActorRemoval *removal, const MMSceneContentServices *s)
{
    MMSceneOwner *owner = s->events.owner;
    void *actor = removal->actor;
    if (mm_group_delete(&owner->tracks[MM_SCENE_STARTS].rows, removal->event) != MM_STORAGE_OK)
        return 0;
    mm_scene_member_remove(owner, MM_SCENE_ACTORS, removal->member);
    if (owner->selected_actor == actor)
    {
        owner->selected_actor = NULL;
        s->end_placement(s->context);
    }
    remove_extras(id, s);
    s->remove_roll(s->context, actor, 0);
    s->hide_actor(s->context, actor);
    release(actor, s);
    s->dirty(s->context);
    s->indicator(s->context);
    return 1;
}

int mm_scene_actor_remove(MMI32 id, const MMSceneContentServices *s)
{
    ActorRemoval removal;
    return prepare_removal(id, &removal, s) && remove_actor(id, &removal, s);
}

void mm_scene_actor_replayed(void *actor, const MMSceneContentServices *s)
{
    MMSceneOwner *owner = s->events.owner;
    MMSceneTrack *track = &owner->tracks[MM_SCENE_STARTS];
    MMI32 id = s->actor_id(s->context, actor);
    MMSceneTrackEvent event;
    ActorRemoval current;
    if (!prepare_removal(id, &current, s))
        return;
    /* Keep the old remove-and-reinsert ordering for serialization and traversal. */
    event.frame = 0;
    event.kind = MM_SCENE_ADD_ACTOR;
    mm_scene_track_set(track, current.event, &event);
    mm_group_move(&track->rows, (MMU32)current.event, 0);
    mm_scene_member_move(owner, MM_SCENE_ACTORS, current.member, mm_scene_member_count(owner, MM_SCENE_ACTORS));
    if (owner->selected_actor == actor)
    {
        owner->selected_actor = NULL;
        s->end_placement(s->context);
    }
    remove_extras(id, s);
    s->invalidate(s->context);
    s->dirty(s->context);
    s->indicator(s->context);
}

void *mm_scene_actor_prepare_undo(void *actor, MMActorMembership membership, const MMSceneContentServices *s)
{
    const MMActorOwnerServices *actors = &s->actors;
    void *u = s->new_undo(s->context, 0);
    MMSceneActorUndo *record;
    if (!u)
        return NULL;
    record = s->actor_state(s->context, u);
    if (!mm_actor_revision_capture(&record->actor, actors->owner(actors->context, actor), actors))
    {
        s->release_undo(s->context, u);
        return NULL;
    }
    record->actor_id = s->actor_id(s->context, actor);
    record->membership = membership;
    return u;
}

int mm_scene_actor_remove_undo(MMI32 id, const MMSceneContentServices *s)
{
    ActorRemoval removal;
    void *u;
    if (!prepare_removal(id, &removal, s))
        return 0;
    u = mm_scene_actor_prepare_undo(removal.actor, MM_ACTOR_MEMBERSHIP_REMOVED, s);
    if (!u)
        return 0;
    if (!s->commit_undo(s->context, u))
    {
        s->release_undo(s->context, u);
        return 0;
    }
    s->release_undo(s->context, u);
    return remove_actor(id, &removal, s);
}
int mm_scene_actor_paste(void *actor, const MMSceneContentServices *s)
{
    MMActorOwner *owner = s->actors.owner(s->actors.context, actor);
    MMActorPasteServices paste = s->actor_paste(actor);
    if (s->working_save)
        paste.working_save = s->working_save;
    if (!mm_actor_paste(owner, s->events.owner->data.currentFrame, s->context, &paste) ||
        !mm_scene_actor_add(actor, s))
        return 0;
    s->invalidate(s->context);
    if (!mm_scene_actor_seek(actor, &s->events))
    {
        mm_scene_actor_remove(s->actor_id(s->context, actor), s);
        return 0;
    }
    s->dirty(s->context);
    s->update_roll(s->context);
    s->indicator(s->context);
    return 1;
}
int mm_scene_roll_add(const MMSceneContentServices *s)
{
    MMI32 i;
    for (i = 0; i < mm_scene_member_count(s->events.owner, MM_SCENE_ACTORS); ++i)
        if (!s->add_roll(s->context, mm_scene_member_at(s->events.owner, MM_SCENE_ACTORS, i), 0))
        {
            while (i > 0)
                s->remove_roll(s->context, mm_scene_member_at(s->events.owner, MM_SCENE_ACTORS, --i), 0);
            return 0;
        }
    return 1;
}
void mm_scene_roll_remove(int only, const MMSceneContentServices *s)
{
    MMI32 i;
    for (i = 0; i < mm_scene_member_count(s->events.owner, MM_SCENE_ACTORS); ++i)
        s->remove_roll(s->context, mm_scene_member_at(s->events.owner, MM_SCENE_ACTORS, i), only);
}
void *mm_scene_text_at(MMI32 i, const MMSceneContentServices *s)
{
    return mm_scene_member_at(s->events.owner, MM_SCENE_TEXTS, i);
}
typedef struct CaptionAttachment
{
    void *scene;
    const MMSceneTextUndo *restore;
} CaptionAttachment;

static int attach_caption(void *p, MMTextBoxState *state, MMTextBoxRuntime *box,
                          const MMTextBoxRuntimeServices *runtime)
{
    const CaptionAttachment *attachment = p;
    int result = mm_text_box_attach(state, box, attachment->scene, runtime);
    if (result > 0 && attachment->restore)
        state->end = attachment->restore->caption.end;
    return result;
}
static int insert_caption(void *text, const MMSceneTextUndo *restore, const MMSceneContentServices *s)
{
    MMSceneOwner *owner = s->events.owner;
    MMSceneTrack *track = &owner->tracks[MM_SCENE_STARTS];
    MMI32 event = restore ? restore->event : (MMI32)track->rows.count;
    MMI32 count = mm_scene_member_count(owner, MM_SCENE_TEXTS);
    CaptionAttachment attachment;
    if (restore && (MMU32)restore->index > (MMU32)count)
        return 0;
    attachment.scene = s->caption_scene;
    attachment.restore = restore;
    if (s->events.with_caption(text, attach_caption, &attachment) <= 0)
        return 0;
    if (!insert_start(track, event, MM_SCENE_ADD_TEXT, text))
        return 0;
    s->retain(s->context, text);
    if (!mm_scene_play_event(0, MM_SCENE_ADD_TEXT, &text, owner->runtime.disabled, &s->events))
    {
        mm_group_delete(&track->rows, event);
        release(text, s);
        return 0;
    }
    /* Event dispatch appends to the roster. Older edits still address the saved slot. */
    if (restore)
        mm_scene_member_move(owner, MM_SCENE_TEXTS, count, restore->index);
    s->dirty(s->context);
    return 1;
}
int mm_scene_text_add(void *text, const MMSceneContentServices *s)
{
    return insert_caption(text, NULL, s);
}
int mm_scene_text_remove(void *text, const MMSceneContentServices *s)
{
    MMSceneOwner *owner = s->events.owner;
    MMSceneTrack *track = &owner->tracks[MM_SCENE_STARTS];
    MMI32 i, j, first, last;
    if (!text)
    {
        s->diagnostic(s->context, MM_SCENE_CONTENT_TEXT_MISSING);
        return 0;
    }
    if (owner->selected_text == text)
    {
        owner->selected_text = NULL;
        mm_scene_set_caption_selected(text, 0, &s->selection);
    }
    for (i = 0; (MMU32)i < track->rows.count; ++i)
    {
        if (start_object(track, i, MM_SCENE_ADD_TEXT) != text)
            continue;
        if (mm_group_delete(&track->rows, i) != MM_STORAGE_OK)
            return 0;
        for (j = 0; j < mm_scene_member_count(owner, MM_SCENE_TEXTS); ++j)
            if (mm_scene_member_at(owner, MM_SCENE_TEXTS, j) == text)
            {
                mm_scene_member_remove(owner, MM_SCENE_TEXTS, j);
                if (mm_scene_caption_lifetime(text, &first, &last, &s->events) &&
                    !mm_scene_caption_seek(text, mm_signed_word((MMU32)first - 1U), &s->events))
                    s->diagnostic(s->context, MM_SCENE_CONTENT_TEXT_HIDE_FAILED);
                release(text, s);
                s->dirty(s->context);
                return 1;
            }
        s->diagnostic(s->context, MM_SCENE_CONTENT_TEXT_ROLL_MISSING);
        release(text, s);
        return 0;
    }
    s->diagnostic(s->context, MM_SCENE_CONTENT_TEXT_MISSING);
    return 0;
}
static int caption_position(void *text, MMI32 *index, MMI32 *event, const MMSceneContentServices *s)
{
    const MMSceneOwner *owner = s->events.owner;
    const MMSceneTrack *track = &owner->tracks[MM_SCENE_STARTS];
    MMI32 i, j;
    for (i = 0; (MMU32)i < track->rows.count; ++i)
    {
        if (start_object(track, i, MM_SCENE_ADD_TEXT) != text)
            continue;
        j = mm_scene_caption_index(owner, text);
        if (j >= 0)
        {
            *index = j;
            *event = i;
            return 1;
        }
        s->diagnostic(s->context, MM_SCENE_CONTENT_TEXT_ROLL_MISSING);
        return 0;
    }
    s->diagnostic(s->context, MM_SCENE_CONTENT_TEXT_MISSING);
    return 0;
}
static int capture_membership(void *text, MMTextBoxRevision *caption, const MMSceneContentServices *s)
{
    const MMTextBoxState *data = s->caption_data(s->context, text);
    if (data->end >= data->first)
        return s->with_caption_capture(s->context, text, caption, mm_text_box_revision_capture);
    s->diagnostic(s->context, MM_SCENE_CONTENT_LIFETIME);
    return 0;
}
int mm_scene_text_add_undo(void *text, const MMSceneContentServices *s)
{
    void *u = s->new_undo(s->context, 1);
    const MMTextBoxState *data;
    MMSceneTextUndo *p;
    if (!u)
        return 0;
    p = s->text_state(s->context, u);
    p->add = 1;
    p->index = mm_scene_member_count(s->events.owner, MM_SCENE_TEXTS);
    p->event = s->events.owner->tracks[MM_SCENE_STARTS].rows.count;
    if (s->with_caption_capture(s->context, text, &p->caption, mm_text_box_revision_capture) <= 0 ||
        !mm_scene_text_add(text, s))
    {
        s->release_undo(s->context, u);
        return 0;
    }
    data = s->caption_data(s->context, text);
    p->caption.first = data->first;
    p->caption.end = data->end;
    if (!s->commit_undo(s->context, u))
    {
        s->not_undoable(s->context);
        s->release_undo(s->context, u);
        return 0;
    }
    s->release_undo(s->context, u);
    return 1;
}
int mm_scene_text_remove_undo(void *text, const MMSceneContentServices *s)
{
    MMI32 index, event;
    MMSceneTextUndo *p;
    void *u;
    if (!text || !caption_position(text, &index, &event, s))
        return 0;
    u = s->new_undo(s->context, 1);
    if (!u)
        return 0;
    p = s->text_state(s->context, u);
    p->index = index;
    p->event = event;
    if (capture_membership(text, &p->caption, s) <= 0 || !s->commit_undo(s->context, u))
    {
        s->release_undo(s->context, u);
        return 0;
    }
    s->release_undo(s->context, u);
    if (!mm_scene_text_remove(text, s))
    {
        s->clear_undo(s->context);
        return 0;
    }
    return 1;
}
void mm_scene_actor_undo_dispose(MMSceneActorUndo *p, const MMActorOwnerServices *s)
{
    mm_actor_revision_dispose(&p->actor, s);
}
void mm_scene_text_undo_dispose(MMSceneTextUndo *p)
{
    mm_text_box_revision_dispose(&p->caption);
}
typedef struct SceneMembershipUndo
{
    void *record;
    const MMSceneContentUndoServices *services;
    int redo;
} SceneMembershipUndo;

static int replay_membership(void *record, int redo, const MMSceneContentUndoServices *s,
                             MMMovieSceneOperation replay)
{
    SceneMembershipUndo request;
    void *movie = s->base.movie;
    request.record = record;
    request.services = s;
    request.redo = redo;
    if (s->runtime.with_scenes(movie, replay, &request))
        return 1;
    mm_frame_sound_queue_clear(s->runtime.sound_queue(movie));
    mm_movie_undo_clear_history(movie, &s->runtime);
    return 0;
}

static int install_actor_revision(MMSceneActorUndo *record, const MMSceneContentServices *s)
{
    void *actor = mm_actor_revision_rebuild(&record->actor, &s->actors);
    int installed;
    if (!actor)
        return 0;
    s->set_actor_id(s->context, actor, record->actor_id);
    installed = mm_scene_actor_add(actor, s);
    if (installed)
    {
        record->actor_id = s->actor_id(s->context, actor);
        mm_scene_select_actor(actor, &s->selection);
    }
    release(actor, s);
    return installed;
}

static int replay_actor_membership(void *data, const MMMovieSceneServices *scenes)
{
    const SceneMembershipUndo *request = data;
    MMSceneActorUndo *p = request->record;
    const MMSceneContentUndoServices *u = request->services;
    MMSceneContentServices s;
    const MMActorMembership membership = p->membership;
    const MMActorMembershipChange change = mm_actor_membership_change(request->redo ? NULL : &membership,
                                                                       request->redo ? &membership : NULL);
    if (!mm_movie_scene_switch(u->base.scene, scenes) ||
        !mm_movie_scene_seek_frame(scenes->state->open, u->base.frame, scenes))
        return 0;
    scenes->bind_content(scenes->state->open, &s);
    if (!p->actor.track.events || membership == MM_ACTOR_MEMBERSHIP_DISCARDED)
    {
        s.diagnostic(s.context, MM_SCENE_CONTENT_BAD_UNDO);
        return 0;
    }
    if (change == MM_ACTOR_MEMBERSHIP_ERASE)
    {
        if (!mm_scene_actor_remove(p->actor_id, &s))
            return 0;
    }
    else if (change == MM_ACTOR_MEMBERSHIP_INSERT)
    {
        if (!install_actor_revision(p, &s))
            return 0;
    }
    else
    {
        const MMActorOwnerServices *actors = &s.actors;
        void *actor = mm_scene_actor_find(p->actor_id, &s);
        MMActorRevision outgoing = {0};
        if (!actor)
        {
            s.diagnostic(s.context, MM_SCENE_CONTENT_ACTOR_MISSING);
            return 0;
        }
        if (!mm_actor_revision_capture(&outgoing, actors->owner(actors->context, actor), actors))
            return 0;
        if (!install_actor_revision(p, &s))
        {
            mm_actor_revision_dispose(&outgoing, actors);
            return 0;
        }
        mm_actor_revision_dispose(&p->actor, actors);
        p->actor = outgoing;
    }
    mm_frame_sound_queue_clear(u->runtime.sound_queue(u->base.movie));
    s.update_roll(s.context);
    return 1;
}
static int replay_text_membership(void *data, const MMMovieSceneServices *scenes)
{
    const SceneMembershipUndo *request = data;
    MMSceneTextUndo *p = request->record;
    const MMSceneContentUndoServices *u = request->services;
    MMSceneContentServices s;
    void *text;
    int inserted;
    if (!mm_movie_scene_switch(u->base.scene, scenes))
        return 0;
    scenes->bind_content(scenes->state->open, &s);
    if (!p->caption.content.text.characters)
    {
        s.diagnostic(s.context, MM_SCENE_CONTENT_BAD_UNDO);
        return 0;
    }
    if ((p->add && request->redo) || (!p->add && !request->redo))
    {
        if (!mm_movie_scene_seek_frame(scenes->state->open, p->caption.first, scenes))
            return 0;
        text = NULL;
        inserted = s.with_caption_rebuild(s.context, &p->caption, &text, mm_text_box_revision_rebuild) > 0 &&
                   text && insert_caption(text, p, &s);
        if (text)
            release(text, &s);
        if (!inserted)
        {
            if (request->redo)
                mm_movie_scene_seek_frame(scenes->state->open, u->base.frame, scenes);
            return 0;
        }
        mm_scene_select_text(text, &s.selection);
        mm_movie_scene_seek_frame(scenes->state->open, u->base.frame, scenes);
    }
    else
    {
        MMTextBoxRevision outgoing = {0};
        MMI32 index, event;
        if (!mm_movie_scene_seek_frame(scenes->state->open, u->base.frame, scenes))
            return 0;
        text = mm_scene_text_at(p->index, &s);
        if (!text || !caption_position(text, &index, &event, &s))
            return 0;
        if (capture_membership(text, &outgoing, &s) <= 0 || !mm_scene_text_remove(text, &s))
        {
            mm_text_box_revision_dispose(&outgoing);
            return 0;
        }
        mm_text_box_revision_dispose(&p->caption);
        p->caption = outgoing;
        p->index = index;
        p->event = event;
    }
    mm_frame_sound_queue_clear(u->runtime.sound_queue(u->base.movie));
    return 1;
}

int mm_scene_actor_undo(MMSceneActorUndo *p, int redo, const MMSceneContentUndoServices *u)
{
    return replay_membership(p, redo, u, replay_actor_membership);
}

int mm_scene_text_undo(MMSceneTextUndo *p, int redo, const MMSceneContentUndoServices *u)
{
    return replay_membership(p, redo, u, replay_text_membership);
}
