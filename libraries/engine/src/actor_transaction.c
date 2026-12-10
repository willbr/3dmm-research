/* Actor edit transactions converted from engine actredit.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/actor_transaction.h"
#include "mm/scene_owner.h"
#include "mm/frame_sound.h"
#include <stddef.h>
static void *capture(void *actor,const MMActorTransactionServices *s)
{
    MMActorOwnerResult copy={NULL,NULL,NULL};
    return mm_actor_owner_duplicate(actor,0,&copy,&s->actors)?copy.actor:NULL;
}
static int register_snapshot(void *actor,void *snapshot,int sound,const MMActorTransactionServices *s)
{
    const MMActorOwner *owner=s->actors.owner(s->actors.context,actor);
    return mm_actor_undo_create(snapshot,owner->runtime.actor,sound,NULL,0,&s->actors,&s->undo);
}
static int finish_edit(void *actor,void *snapshot,int applied,int sound,void **out,
                       const MMActorTransactionServices *s)
{
    if (!applied || !register_snapshot(actor,snapshot,sound,s))
    {
        mm_actor_owner_restore(actor,snapshot,&s->actors);
        s->actors.release(s->actors.context,snapshot);
        return 0;
    }
    if (out) *out=snapshot;
    else s->actors.release(s->actors.context,snapshot);
    return 1;
}
static int apply_transform(void *actor, MMActorOwner *owner, const MMActorTransformRequest *request,
                           const MMActorTransformEditServices *edit)
{
    if ((request->changes & MM_ACTOR_TRANSFORM_MOVE) &&
        !mm_actor_owner_move(owner, &request->delta, 0, NULL, edit))
        return 0;
    if (request->changes & MM_ACTOR_TRANSFORM_ROTATE)
    {
        unsigned short tool_angles[3];
        tool_angles[0] = request->angles[2];
        tool_angles[1] = request->angles[1];
        tool_angles[2] = request->angles[0];
        if ((!request->relative && !mm_actor_owner_normalize(owner, MM_NORMAL_ROTATE, edit)) ||
            !mm_actor_owner_rotate(owner, tool_angles, 0, 1, edit))
            return 0;
    }
    if (request->changes & (MM_ACTOR_TRANSFORM_SCALE | MM_ACTOR_TRANSFORM_STRETCH))
    {
        const MMActorTransform *previous = &owner->runtime.state.transform;
        MMI32 scale = request->relative ? 65536L : previous->rScaleStep;
        MMActorStretch stretch = {65536L, 65536L, 65536L};
        if (!request->relative)
            stretch = previous->aevpull;
        if (request->changes & MM_ACTOR_TRANSFORM_SCALE)
            scale = request->scale;
        if (request->changes & MM_ACTOR_TRANSFORM_STRETCH)
            stretch = request->stretch;
        if ((!request->relative && !mm_actor_owner_normalize(owner, MM_NORMAL_SIZE, edit)) ||
            !mm_actor_owner_scale(owner, scale, edit) || !mm_actor_owner_pull(owner, &stretch, edit))
            return 0;
    }
    return !request->apply_appearance || request->apply_appearance(request->appearance_context, actor);
}

int mm_actor_transaction_action(void *actor,MMI32 action,MMI32 cel,int frozen,MMU32 external_child,
    void **snapshot,const MMActorMotionServices *motion,const MMActorActionEditServices *edit,
    const MMActorTransactionServices *s)
{
    void *copy=capture(actor,s);
    MMActorOwner *owner;
    int applied;
    if (!copy) return 0;
    owner=s->actors.owner(s->actors.context,actor);
    applied=mm_actor_owner_set_action(owner,action,cel,frozen,external_child,motion,edit);
    return finish_edit(actor,copy,applied,0,snapshot,s);
}
typedef struct EventEdit
{
    MMActorUndoState *record;
    void *handle;
    MMI32 frame;
} EventEdit;

static int stage_event_table(MMActorTrackRevision *saved, MMActorOwner *owner, const MMTagServices *tags)
{
    const MMActorRuntime *runtime = &owner->runtime;
    MMActorTrack candidate = {NULL, NULL}, previous = {NULL, NULL};
    previous.events = owner->track.events;
    if (!previous.events || !mm_actor_track_clone(&candidate, &previous, tags))
        return 0;
    mm_actor_track_revision_take(saved, &previous, tags, runtime->first, runtime->last, runtime->life_dirty);
    owner->track.events = candidate.events;
    return 1;
}

static int begin_event_edit(EventEdit *pending, MMActorOwner *owner, const MMActorTransactionServices *s)
{
    const MMActorRuntime *runtime = &owner->runtime;
    const MMActorUndoCreateServices *undo = &s->undo;
    pending->record = undo->create(undo->context, &pending->handle);
    if (!pending->record)
        return 0;
    if (!stage_event_table(&pending->record->track, owner, s->actors.tags))
    {
        undo->release(undo->context, pending->handle);
        return 0;
    }
    pending->frame = runtime->state.frame;
    pending->record->actor_id = runtime->actor;
    return 1;
}

static int register_event_edit(const EventEdit *pending, const MMActorUndoCreateServices *undo)
{
    if (!undo->add(undo->context, pending->handle))
        return 0;
    pending->record->base->frame = pending->frame;
    return 1;
}

static void restore_event_table(MMActorOwner *owner, MMActorTrackRevision *revision)
{
    MMActorEventTable *discarded = owner->track.events;
    owner->track.events = revision->track.events;
    revision->track.events = discarded;
    owner->runtime.first = revision->first;
    owner->runtime.last = revision->last;
    owner->runtime.life_dirty = revision->life_dirty;
}

static int transform_edit(void *actor, const MMActorTransformRequest *request, MMU32 normalize,
                          const MMActorTransformEditServices *services, const MMActorTransactionServices *s)
{
    MMActorOwner *owner = s->actors.owner(s->actors.context, actor);
    const MMActorState previous = owner->runtime.state;
    MMActorTransformEditServices edit = *services;
    MMActorTrackRevision saved;
    MMI32 last = edit.subroute.scene_last ? *edit.subroute.scene_last : 0;
    int applied;
    if (!stage_event_table(&saved, owner, s->actors.tags))
        return MM_ACTOR_TRANSFORM_NO_SNAPSHOT;
    edit.subroute.route.edits.tables = mm_actor_edit_tables(owner->track.events, s->actors.tags);
    edit.fill.edits.tables = edit.subroute.route.edits.tables;
    edit.reject_add_failure = 1;
    applied = request ? apply_transform(actor, owner, request, &edit) :
                        mm_actor_owner_normalize(owner, normalize, &edit);
    /* Transform undo keeps any scene extension made by the accepted edit. */
    if (applied && mm_actor_undo_create_track(&saved, owner->runtime.actor, previous.frame, NULL, &s->undo))
        return MM_ACTOR_TRANSFORM_APPLIED;

    restore_event_table(owner, &saved);
    mm_actor_track_revision_dispose(&saved);
    owner->runtime.state = previous;
    if (!request || request->changes)
    {
        const MMActorMotionServices motion = mm_actor_track_motion_services();
        MMActorState state = previous;
        mm_actor_subroute_position_body(&state, owner->track.route, owner->track.events,
                                       &state.position, &motion, &services->subroute);
        owner->runtime.state = state;
    }
    if (edit.subroute.scene_last && *edit.subroute.scene_last != last)
        mm_actor_edit_restore_scene(previous.frame, last, &edit.subroute);
    else if (s->actors.invalidate_views)
        s->actors.invalidate_views(s->actors.context, owner->runtime.scene);
    return MM_ACTOR_TRANSFORM_FAILED;
}

int mm_actor_transaction_normalize(void *actor, MMU32 flags,
    const MMActorTransformEditServices *edit, const MMActorTransactionServices *s)
{
    return transform_edit(actor, NULL, flags, edit, s) == MM_ACTOR_TRANSFORM_APPLIED;
}

int mm_actor_transaction_transform(void *actor, const MMActorTransformRequest *request,
    const MMActorTransformEditServices *edit, const MMActorTransactionServices *s)
{
    return transform_edit(actor, request, 0, edit, s);
}

static void restore_event_edit(const EventEdit *pending, MMActorOwner *owner, const MMActorSubrouteEditServices *edit)
{
    MMActorTrackRevision *revision = &pending->record->track;
    if (edit)
        mm_actor_owner_restore_track(owner, revision, pending->frame, edit);
    else
        restore_event_table(owner, revision);
}

int mm_actor_transaction_sound(void *actor, const MMTag *tag, MMI32 loop, MMI32 queue, int motion_match,
    MMI32 volume, MMI32 style, MMU32 external_child, const MMActorSoundEditServices *sound,
    const MMActorTransactionServices *s)
{
    MMActorOwner *owner = s->actors.owner(s->actors.context, actor);
    const MMActorMotionServices motion = mm_actor_track_motion_services();
    const MMActorUndoCreateServices *undo = &s->undo;
    MMActorSoundEditServices edit = *sound;
    const MMActorState previous = owner->runtime.state;
    MMActorState state = previous;
    EventEdit pending;
    MMActorSounds previous_motion;
    MMFrameSoundQueue previous_queue;
    int applied, registered = 0;
    if (!tag || (undo->reserve && !undo->reserve(undo->context)) ||
        !mm_actor_sounds_init(&previous_motion, &owner->sounds.storage.allocator))
        return 0;
    if (!begin_event_edit(&pending, owner, s))
    {
        mm_actor_sounds_dispose(&previous_motion);
        return 0;
    }
    if (mm_actor_sounds_clone(&previous_motion, &owner->sounds) &&
        mm_frame_sound_queue_snapshot_pending(&previous_queue, sound->frame_queue))
    {
        edit.edits.tables = mm_actor_edit_tables(owner->track.events, s->actors.tags);
        edit.set_sound_frame = NULL;
        applied = mm_actor_sound_set(&state, &owner->sounds, owner->track.events, owner->runtime.actor, tag,
                                     loop, queue, motion_match, volume, style, external_child, &motion, &edit);
        owner->runtime.state = state;
        pending.record->sound = 1;
        registered = applied && register_event_edit(&pending, undo);
        if (!registered)
        {
            if (sound->frame_queue)
                mm_frame_sound_queue_restore_pending(sound->frame_queue, &previous_queue);
            mm_actor_sounds_swap(&owner->sounds, &previous_motion);
            owner->runtime.state = previous;
        }
        else if (sound->set_sound_frame)
            sound->set_sound_frame(sound->context);
        mm_frame_sound_queue_dispose(&previous_queue);
    }
    if (!registered)
    {
        restore_event_edit(&pending, owner, NULL);
        if (s->actors.invalidate_views)
            s->actors.invalidate_views(s->actors.context, owner->runtime.scene);
    }
    mm_actor_sounds_dispose(&previous_motion);
    undo->release(undo->context, pending.handle);
    return registered;
}

int mm_actor_transaction_sound_levels(MMActorOwner *owner, const MMSoundLevelEdit *changes, MMU32 count,
    const MMActorSoundEditServices *sound, const MMTagServices *tags)
{
    MMActorTrackRevision saved;
    MMActorSounds previous_motion;
    MMActorSoundEditServices edit = *sound;
    const MMActorMotionServices motion = mm_actor_track_motion_services();
    MMActorState state = owner->runtime.state;
    MMU32 i;
    int removed = 0;
    if (!count)
        return 1;
    if (!mm_actor_sounds_init(&previous_motion, &owner->sounds.storage.allocator))
        return 0;
    if (!mm_actor_sounds_clone(&previous_motion, &owner->sounds) || !stage_event_table(&saved, owner, tags))
    {
        mm_actor_sounds_dispose(&previous_motion);
        return 0;
    }
    edit.edits.tables = mm_actor_edit_tables(owner->track.events, tags);
    /* Defer notifications until the entire batch has been accepted. */
    edit.edits.publish = NULL;
    edit.edits.scene_frame = NULL;
    edit.edits.scene_owner = NULL;
    for (i = 0; i < count; ++i)
    {
        const MMSoundLevelEdit *change = &changes[i];
        int ok;
        if (change->remove)
        {
            ok = mm_actor_sound_delete(&state, &owner->sounds, owner->track.events, change->style,
                                       change->motion_match, &motion, &edit);
            removed = 1;
        }
        else
            ok = mm_actor_sound_volume(&state, &owner->sounds, owner->track.events, change->style,
                                       change->motion_match, change->volume, &motion, &edit);
        if (!ok)
            break;
    }
    if (i == count)
    {
        owner->runtime.state = state;
        if (removed && sound->edits.update_sound_frame)
            sound->edits.update_sound_frame(sound->edits.context);
        mm_scene_owner_mark_edit(sound->edits.scene_owner);
    }
    else
    {
        mm_actor_sounds_swap(&owner->sounds, &previous_motion);
        restore_event_table(owner, &saved);
    }
    mm_actor_sounds_dispose(&previous_motion);
    mm_actor_track_revision_dispose(&saved);
    return i == count;
}

int mm_actor_transaction_action_track(void *actor, MMI32 action, MMI32 cel, int frozen, MMU32 external_child,
    const MMActorSubrouteEditServices *edit, const MMActorTransactionServices *s)
{
    MMActorOwner *owner = s->actors.owner(s->actors.context, actor);
    const MMActorUndoCreateServices *undo = &s->undo;
    MMActorActionEditServices action_edit = edit->action;
    EventEdit pending;
    int applied, registered;
    if (!begin_event_edit(&pending, owner, s))
        return 0;
    action_edit.sounds.edits.tables = mm_actor_edit_tables(owner->track.events, s->actors.tags);
    applied = mm_actor_owner_set_action(owner, action, cel, frozen, external_child, &edit->timeline.motion,
                                        &action_edit);
    registered = applied && register_event_edit(&pending, undo);
    if (!registered)
    {
        if (applied)
            undo->clear(undo->context);
        restore_event_edit(&pending, owner, edit);
        s->actors.invalidate_views(s->actors.context, owner->runtime.scene);
    }
    undo->release(undo->context, pending.handle);
    return registered;
}

static int next_costume(const MMActorCostumeBatch *batch, MMI32 *index, MMActorCostumeChange *change)
{
    while (*index < batch->count)
    {
        MMI32 set = (*index)++;
        if (batch->read(batch->context, set, change))
            return 1;
    }
    return 0;
}

int mm_actor_transaction_costume_batch(void *actor, const MMActorCostumeBatch *batch, const MMActorCostumeRename *name,
    const MMActorCostumeEditServices *costume, const MMActorSubrouteEditServices *replay,
    const MMActorTransactionServices *s)
{
    const MMActorUndoCreateServices *undo = &s->undo;
    MMActorOwner *owner = s->actors.owner(s->actors.context, actor);
    MMActorCostumeEditServices edit = *costume;
    EventEdit pending;
    MMActorCostumeChange change;
    MMI32 index = 0;
    int available = next_costume(batch, &index, &change);
    int applied, renamed = 0, touched = 0, registered;
    if (!available && !name)
        return 1;
    if ((undo->reserve && !undo->reserve(undo->context)) || !begin_event_edit(&pending, owner, s))
        return 0;
    edit.write_started = &touched;
    edit.edits.tables = mm_actor_edit_tables(owner->track.events, s->actors.tags);
    applied = !name || mm_actor_undo_set_name(pending.record, name->before, name->before_count);
    while (applied && available)
    {
        applied = mm_actor_owner_set_costume(owner, change.body_set, &change.tag, change.costume, change.custom, &edit);
        available = applied && next_costume(batch, &index, &change);
    }
    if (applied && name)
        applied = renamed = name->apply(name->context, name->after, name->after_count);
    registered = applied && register_event_edit(&pending, undo);
    if (!registered)
    {
        if (renamed)
            name->apply(name->context, name->before, name->before_count);
        restore_event_edit(&pending, owner, touched ? replay : NULL);
        if (touched && replay->scene_last)
            mm_actor_edit_restore_scene(pending.frame, *replay->scene_last, replay);
        else if (touched && s->actors.invalidate_views)
            s->actors.invalidate_views(s->actors.context, owner->runtime.scene);
    }
    undo->release(undo->context, pending.handle);
    return registered;
}

static int read_single_costume(void *context, MMI32 index, MMActorCostumeChange *change)
{
    (void)index;
    *change = *(const MMActorCostumeChange *)context;
    return 1;
}

int mm_actor_transaction_costume(void *actor, const MMActorCostumeChange *change, const MMActorCostumeEditServices *edit,
    const MMActorSubrouteEditServices *replay, const MMActorTransactionServices *s)
{
    MMActorCostumeChange value = *change;
    MMActorCostumeBatch batch = {NULL, 1, read_single_costume};
    batch.context = &value;
    return mm_actor_transaction_costume_batch(actor, &batch, NULL, edit, replay, s);
}

static int capture_track(MMActorTrackEdit *edit, const MMActorOwner *owner, const MMActorSubrouteEditServices *s,
                         const MMTagServices *tags)
{
    const MMActorRuntime *runtime = &owner->runtime;
    MMActorTrack previous = {NULL, NULL};
    if (!mm_actor_track_clone(&previous, &owner->track, tags))
        return 0;
    mm_actor_track_revision_take(&edit->before, &previous, tags, runtime->first, runtime->last, runtime->life_dirty);
    edit->frame = runtime->state.frame;
    edit->last = s->scene_last ? *s->scene_last : 0;
    return 1;
}

int mm_actor_track_edit_restore(MMActorTrackEdit *edit, MMActorOwner *owner, const MMActorSubrouteEditServices *s,
                               const MMActorOwnerServices *actors)
{
    int restored = mm_actor_owner_restore_track(owner, &edit->before, edit->frame, s);
    mm_actor_track_revision_dispose(&edit->before);
    if (s->scene_last)
        mm_actor_edit_restore_scene(edit->frame, edit->last, s);
    else if (actors->invalidate_views)
        actors->invalidate_views(actors->context, owner->runtime.scene);
    return restored;
}

int mm_actor_track_edit_commit(MMActorTrackEdit *edit, const MMActorOwner *owner, const MMActorSubrouteEditServices *s,
                              const MMActorUndoCreateServices *undo)
{
    const MMI32 *last = s->scene_last && *s->scene_last != edit->last ? &edit->last : NULL;
    return mm_actor_undo_create_track(&edit->before, owner->runtime.actor, edit->frame, last, undo);
}

int mm_actor_stage_track_begin(MMActorOwner *owner, int entrance, const MMActorStageEditServices *edit,
    const MMActorOwnerServices *actors, MMActorTrackEdit *before)
{
    MMActorStageEditServices checked = *edit;
    if (!capture_track(before, owner, &edit->subroute, actors->tags))
        return 0;
    if (entrance)
    {
        before->before.has_origin = 1;
        before->before.origin = owner->runtime.origin;
    }
    checked.reject_insert_failure = 1;
    if (mm_actor_owner_stage_edit(owner, entrance, &checked))
        return 1;
    mm_actor_track_edit_restore(before, owner, &edit->subroute, actors);
    return 0;
}

int mm_actor_transaction_stage(void *actor, int entrance, const MMActorStageEditServices *edit,
    const MMActorTransactionServices *s)
{
    MMActorOwner *owner = s->actors.owner(s->actors.context, actor);
    MMActorTrackEdit before;
    if (!mm_actor_stage_track_begin(owner, entrance, edit, &s->actors, &before))
        return 0;
    if (mm_actor_track_edit_commit(&before, owner, &edit->subroute, &s->undo))
        return 1;
    mm_actor_track_edit_restore(&before, owner, &edit->subroute, &s->actors);
    return 0;
}

int mm_actor_transaction_paste_track(void *actor, const MMActorPath *clipboard,
    const MMActorRoutePasteServices *edit, const MMActorTransactionServices *s)
{
    MMActorOwner *owner = s->actors.owner(s->actors.context, actor);
    MMActorRoutePasteServices checked = *edit;
    MMActorTrackEdit before;
    if (!clipboard || clipboard == owner->track.route ||
        !capture_track(&before, owner, &edit->subroute, s->actors.tags))
        return 0;
    checked.reject_insert_failure = 1;
    if (mm_actor_route_paste(owner, clipboard, &checked) &&
        mm_actor_track_edit_commit(&before, owner, &edit->subroute, &s->undo))
        return 1;
    mm_actor_track_edit_restore(&before, owner, &edit->subroute, &s->actors);
    return 0;
}

static void alive(MMActorDeleteResult *out,int value,int trashed)
{
    if (!out) return;
    out->alive=value; out->trashed=trashed;
    if (out->publish) out->publish(out->context,value,trashed);
}
static int trim_route(MMActorOwner *owner, int all, int checked, MMActorDeleteResult *out,
                      const MMActorDeleteServices *d)
{
    const MMActorSubrouteEditServices *edit=&d->subroute;
    MMActorRuntime *runtime = &owner->runtime;
    MMActorLifetime lifetime;
    MMActorEvent entrance;
    MMI32 original;
    int value;
    if (runtime->state.addEvent>=0 && !all &&
        mm_actor_events_get_fixed(owner->track.events,runtime->state.addEvent,&entrance) &&
        runtime->state.frame==entrance.nfrm)
    {
        MMActorState state=runtime->state;
        value=mm_actor_stage_delete_subroute(&state,owner->track.route,owner->track.events,&edit->timeline.motion,edit);
        runtime->state=state;
        if (!value) goto failed;
        if (out) alive(out,mm_actor_events_count(owner->track.events)>0,0);
    }
    else
    {
        original=runtime->state.nextEvent;
        if (!mm_actor_subroute_seek(&runtime->state,mm_fixed_sub(runtime->state.frame,1),edit)) goto failed;
        if (!mm_actor_owner_delete_forward(owner,all,out?&value:NULL,original,&edit->route) && checked)
            return 0;
        if (out) alive(out,value,0);
        if (!mm_actor_subroute_seek(&runtime->state,mm_fixed_add(runtime->state.frame,1),edit)) goto failed;
        if (runtime->scene) d->sound_frame(d->context);
    }
    lifetime=mm_actor_owner_lifetime(owner);
    if (!mm_actor_refresh_lifetime(owner->track.route,owner->track.events,NULL,&lifetime,&edit->timeline))
        d->diagnostic(d->context,MM_TRANSACTION_BAD_LIFETIME);
    return 1;
failed:
    d->diagnostic(d->context,MM_TRANSACTION_SEEK_FAILED);
    return 0;
}

int mm_actor_transaction_delete(void *actor,int all,MMActorDeleteResult *out,const MMActorTransactionServices *s,
    const MMActorDeleteServices *d)
{
    void *copy = capture(actor, s);
    if (!copy)
    {
        alive(out, 0, 1);
        return 0;
    }
    if (trim_route(s->actors.owner(s->actors.context, actor), all, 0, out, d))
        return finish_edit(actor, copy, 1, 0, NULL, s);
    s->actors.release(s->actors.context, copy);
    return 0;
}

int mm_actor_transaction_delete_track(void *actor, int all, const MMActorTransactionServices *s,
    const MMActorDeleteServices *edit, const MMActorStageEditServices *stage)
{
    MMActorOwner *owner = s->actors.owner(s->actors.context, actor);
    MMActorTrackEdit before;
    int trimmed;
    if (!capture_track(&before, owner, &edit->subroute, s->actors.tags))
        return 0;
    trimmed = trim_route(owner, all, 1, NULL, edit) &&
              mm_actor_owner_stage_edit(owner, 0, stage);
    if (trimmed && !mm_actor_events_count(owner->track.events))
    {
        /* Capture membership from the original track before removing the actor. */
        return mm_actor_track_edit_restore(&before, owner, &edit->subroute, &s->actors) &&
               edit->remove_actor && edit->remove_actor(edit->context);
    }
    if (trimmed && mm_actor_track_edit_commit(&before, owner, &edit->subroute, &s->undo))
        return 1;
    mm_actor_track_edit_restore(&before, owner, &edit->subroute, &s->actors);
    return 0;
}
