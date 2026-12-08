/* Scene chopping and snapshot undo converted from engine/scene.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/scene_chop.h"
#include "mm/actor_motion.h"
#include "mm/private_archive.h"
#include <stddef.h>

static int trim_actor(void *actor, int back, const MMSceneChopServices *s)
{
    const MMActorOwnerServices *actors = &s->content.actors;
    MMActorOwner *owner;
    int alive = 0;
    if (!s->subroute)
        return s->trim_actor(s->context, actor, back);
    owner = actors->owner(actors->context, actor);
    if (back)
    {
        const MMActorSubrouteEditServices edit = s->subroute(actor);
        mm_actor_owner_delete_back(owner, &alive, &edit);
    }
    else
    {
        MMActorRouteEditServices edit;
        actors->route_services(actors->context, actor, &edit);
        mm_actor_owner_delete_forward(owner, 1, &alive, -1, &edit);
    }
    return alive;
}

typedef struct CaptionChop
{
    const MMSceneState *scene;
    int back;
} CaptionChop;

static int chop_caption(void *context, MMTextBoxState *caption, MMTextBoxRuntime *box,
                        const MMTextBoxRuntimeServices *runtime)
{
    const CaptionChop *chop = (const CaptionChop *)context;
    int result;
    (void)box;
    if (chop->back)
    {
        if (!mm_text_box_visible(caption))
        {
            MMTextBoxRequest request = {NULL, MM_TBOX_CHOP_INVISIBLE};
            result = runtime->call(runtime->context, MM_TBOX_DIAGNOSTIC, &request);
            if (result < 0)
                return result;
        }
        caption->first = chop->scene->currentFrame;
        return 1;
    }

    /* Seeking to the last representable visible frame lets Show extend a
     * finite caption to the end of the chopped scene. */
    result = mm_text_box_goto(caption, 2147483646L, runtime);
    if (result <= 0)
        return result;
    result = mm_text_box_show(caption, runtime);
    if (result < 0)
        return result;
    return mm_text_box_goto(caption, chop->scene->currentFrame, runtime);
}

int mm_scene_chop(int back, const MMSceneChopServices *s)
{
    MMSceneOwner *owner = s->events.owner;
    MMSceneState *d = &owner->data;
    MMSceneTrack *frames = &owner->tracks[MM_SCENE_FRAMES];
    MMSceneTrackEvent event;
    MMSceneRuntime *r = &owner->runtime;
    const MMSceneOwnerServices *o = &s->events.owners;
    const MMSceneContentServices *content = s->content.events.owner ? &s->content : NULL;
    int (*lifetime)(void *, void *, MMI32 *, MMI32 *) = content ? content->text_lifetime : s->lifetime;
    void *lifetime_context = content ? content->context : s->context;
    MMI32 i, first, last;
    void *p;
    int copy_camera = 1;
    if (d->currentFrame == (back ? d->firstFrame : d->lastFrame))
        return 1;
    for (i = 0; i < mm_scene_member_count(owner, MM_SCENE_ACTORS);)
    {
        p = mm_scene_member_at(owner, MM_SCENE_ACTORS, i);
        if (!trim_actor(p, back, s))
        {
            if (content)
                mm_scene_actor_remove(content->actor_id(content->context, p), content);
            else
                s->remove_actor(s->context, p);
            if (i < mm_scene_member_count(owner, MM_SCENE_ACTORS) && mm_scene_member_at(owner, MM_SCENE_ACTORS, i) == p)
                ++i;
        }
        else
            ++i;
    }
    for (i = 0; i < mm_scene_member_count(owner, MM_SCENE_TEXTS);)
    {
        p = mm_scene_member_at(owner, MM_SCENE_TEXTS, i);
        if (!(s->events.with_caption ? mm_scene_caption_lifetime(p, &first, &last, &s->events)
                                    : lifetime(lifetime_context, p, &first, &last)))
        {
            s->bad_lifetime(s->context);
            ++i;
            continue;
        }
        if ((back && last < d->currentFrame) || (!back && first > d->currentFrame))
        {
            if (content)
                mm_scene_text_remove(p, content);
            else
                s->remove_text(s->context, p);
            if (i < mm_scene_member_count(owner, MM_SCENE_TEXTS) && mm_scene_member_at(owner, MM_SCENE_TEXTS, i) == p)
                ++i;
        }
        else
        {
            if (back ? first < d->currentFrame : last >= d->currentFrame)
            {
                if (s->events.with_caption)
                {
                    CaptionChop chop;
                    chop.scene = d;
                    chop.back = back;
                    if (s->events.with_caption(p, chop_caption, &chop) < 0)
                        return 0;
                }
                else if (back)
                    s->start_text(s->context, p, d->currentFrame);
                else if (s->events.seek(s->events.context, 1, p, 2147483646L))
                {
                    s->show_text(s->context, p);
                    s->events.seek(s->events.context, 1, p, d->currentFrame);
                }
            }
            ++i;
        }
    }
    if (!back)
    {
        while ((MMU32)r->next_event < frames->rows.count)
            if (!mm_scene_owner_erase_frame(owner, r->next_event, o))
                return 0;
        if (d->lastFrame != d->currentFrame)
        {
            d->lastFrame = d->currentFrame;
            s->dirty(s->context);
        }
    }
    else
    {
        while (r->next_event > 0)
        {
            --r->next_event;
            if (!mm_scene_track_get(frames, r->next_event, &event))
                return 0;
            if (event.kind == MM_SCENE_CHANGE_CAMERA && copy_camera)
            {
                copy_camera = 0;
                event.frame = d->currentFrame;
                if (!mm_scene_track_set(frames, r->next_event, &event))
                    return 0;
            }
            else if (event.frame != d->currentFrame && !mm_scene_owner_erase_frame(owner, r->next_event, o))
                return 0;
        }
        for (r->next_event = 0; (MMU32)r->next_event < frames->rows.count; ++r->next_event)
            if (!mm_scene_track_get(frames, r->next_event, &event) || event.frame != d->currentFrame)
                break;
        if (d->firstFrame != d->currentFrame)
        {
            d->firstFrame = d->currentFrame;
            s->dirty(s->context);
        }
        if (owner->owned[MM_SCENE_BACKGROUND_SOUND] && r->background_frame < d->firstFrame)
        {
            mm_scene_owner_drop(owner, MM_SCENE_BACKGROUND_SOUND, o);
            s->discard_background_frame(s->context);
        }
    }
    return 1;
}
int mm_scene_chop_edit(int back, const MMSceneChopServices *s)
{
    const MMSceneState *d = &s->events.owner->data;
    void *u;
    if (d->currentFrame == (back ? d->firstFrame : d->lastFrame))
        return 1;
    u = s->new_undo(s->context);
    if (!u || !s->save_undo(s->context, u) || !s->commit_undo(s->context, u))
    {
        if (u)
            s->release_undo(s->context, u);
        return 0;
    }
    s->release_undo(s->context, u);
    if (!mm_scene_chop(back, s))
    {
        s->clear_undo(s->context);
        return 0;
    }
    return 1;
}
int mm_scene_chop_swap(MMSceneSnapshot *p, MMI32 index, MMI32 frame,
                      const MMSceneChopSwapServices *s, const MMMovieSceneServices *scenes)
{
    const MMSceneSnapshotServices *snapshot = &s->snapshot;
    void *context = snapshot->context;
    MMArchiveWriter writer;
    void *old;
    snapshot->begin(context);
    if (!mm_movie_scene_switch(index, scenes))
        goto fail;
    old = scenes->state->open;
    scenes->retain(old);
    if (!mm_movie_scene_insert_snapshot(index, p, scenes))
    {
        scenes->release(old);
        goto fail;
    }
    writer = mm_private_archive_writer(p->archive);
    if (mm_chunk_delete(&writer.edit, MM_SCENE_CHUNK, p->number) != MM_CHUNK_OK && s->delete_failed)
        s->delete_failed(context);
    if (scenes->owners.state)
    {
        MMSceneOwner *owner = scenes->owners.state(scenes->owners.context, old);
        owner->data.currentFrame = mm_fixed_sub(owner->data.firstFrame, 1);
    }
    else
        s->rewind(context, old);
    if (!mm_scene_snapshot_write(p, old, snapshot))
    {
        mm_movie_scene_remove(index + 1, scenes);
        mm_movie_scene_close_instance(old, scenes);
        goto fail;
    }
    mm_movie_scene_close_instance(old, scenes);
    if (!mm_movie_scene_remove(index + 1, scenes))
        goto fail;
    if (mm_movie_scene_switch(index, scenes))
    {
        if (scenes->bind_runtime)
            mm_movie_scene_seek_frame(scenes->state->open, frame, scenes);
        else
            s->seek(scenes->state->open, frame);
        scenes->invalidate(scenes->context);
    }
    snapshot->end(context);
    return 1;
fail:
    scenes->flush_sound(scenes->context);
    scenes->clear_undo(scenes->context);
    snapshot->end(context);
    return 0;
}
