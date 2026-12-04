/* Movie content transactions converted from engine/movie.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/movie_content.h"
#include "mm/movie_save.h"
#include "mm/scene_content.h"

int mm_movie_insert_material(MMMaterialOwner *material, MMTag *output, int *written,
                                   const MMMovieContentServices *s)
{
    MMResourceCache *resources;
    MMArchiveWriter archive;
    MMU32 number;
    *written = 0;
    if (!(s->working_save ? mm_movie_save_ensure(&resources, s->working_save)
                          : s->ensure(s->edit.context, &resources)))
        return 0;
    archive = mm_resource_cache_writer(resources);
    if (!mm_material_owner_write(material, &archive, MM_MATERIAL_CHUNK, &number))
        return 0;
    output->sid = 0;
    output->cache = 0;
    output->type = MM_MATERIAL_CHUNK;
    output->number = number;
    *written = 1;
    return mm_tag_open(output, s->edit.data->resources, NULL, s->tags);
}
static int author(const MMStringValue *name, MMI32 shape, const MMTag *font, MMTag *tag,
                  const MMMovieContentServices *s)
{
    MMTemplateOwner *text;
    MMResourceCache *resources;
    MMArchiveWriter writer;
    MMU32 number;
    int ok = 0;
    if (!font)
        return 0;
    text = mm_text_create(s->text_host, name, shape, font, NULL, &s->text_generation);
    if (!text)
        return 0;
    if (s->working_save ? mm_movie_save_resources(s->working_save) : s->make_valid(s->edit.context))
    {
        resources = s->edit.data->resources;
        if (s->working_save ? mm_movie_save_temporary(s->working_save) : s->use_temp(s->edit.context))
        {
            writer = mm_resource_cache_writer(resources);
            ok = mm_text_write_owner(text, MM_TMPL, &number, &writer);
        }
    }
    mm_template_owner_release(text);
    if (!ok)
        return 0;
    tag->sid = 0;
    tag->cache = 0;
    tag->type = MM_TMPL;
    tag->number = number;
    return mm_tag_open(tag, s->edit.data->resources, NULL, s->tags);
}
int mm_movie_insert_text(const MMStringValue *name, MMI32 shape, const MMTag *font,
                               const MMMovieContentServices *s)
{
    MMTag tag;
    int ok;
    if (!author(name, shape, font, &tag, s))
        return 0;
    ok = mm_movie_insert_actor(&tag, &s->edit);
    mm_tag_close(&tag, s->tags);
    return ok;
}
static int stage_text_actor(MMActorOwner *owner, const MMMovieContentServices *s)
{
    const MMActorOwnerServices *actors = &s->edit.actors;
    MMActorTrack source = {NULL, NULL}, staged = {NULL, NULL};
    void *body;
    source.events = owner->track.events;
    if (!source.events || !owner->runtime.body || !mm_actor_track_clone(&staged, &source, actors->tags))
        return 0;
    body = s->clone_text_body(owner->runtime.body);
    if (!body)
    {
        mm_actor_track_dispose(&staged, actors->tags);
        return 0;
    }
    actors->retain_template(actors->context, owner->runtime.template_object);
    mm_tag_dup(&owner->runtime.template_tag, actors->tags);
    /* Native edit services address the actor's current body and event table.
     * Keep the visible body and its original events available until commit. */
    owner->runtime.body = body;
    owner->track.events = staged.events;
    return 1;
}

static void finish_text_actor(MMActorOwner *owner, const MMActorRuntime *previous, MMActorEventTable *events,
                              int publish, const MMMovieContentServices *s)
{
    const MMActorOwnerServices *actors = &s->edit.actors;
    void *body = owner->runtime.body;
    MMActorTrack discarded = {NULL, NULL};
    if (publish)
    {
        MMTag tag = previous->template_tag;
        s->install_text_body(previous->body, body);
        owner->runtime.body = previous->body;
        actors->release_template(actors->context, previous->template_object);
        mm_tag_close(&tag, actors->tags);
        discarded.events = events;
    }
    else
    {
        actors->release_template(actors->context, owner->runtime.template_object);
        mm_tag_close(&owner->runtime.template_tag, actors->tags);
        discarded.events = owner->track.events;
        owner->runtime = *previous;
        owner->track.events = events;
    }
    actors->release_body(actors->context, body);
    mm_actor_track_dispose(&discarded, actors->tags);
}

static void defer_text_notification(void *context) { (void)context; }

static int stage_text_costumes(void *actor, MMActorOwner *owner, const MMActorCostumeBatch *batch,
                               int *changed, const MMMovieEditServices *s)
{
    MMActorCostumeEditServices edit;
    MMActorCostumeChange change;
    MMI32 i;
    if (!batch || !batch->count)
        return 1;
    edit = s->costume(actor);
    edit.edits.dirty = defer_text_notification;
    edit.edits.invalidate_range = defer_text_notification;
    for (i = 0; i < batch->count; ++i)
    {
        if (!batch->read(batch->context, i, &change))
            continue;
        if (!mm_actor_owner_set_costume(owner, change.body_set, &change.tag, change.costume, change.custom, &edit))
            return 0;
        *changed = 1;
    }
    return 1;
}

int mm_movie_change_text(void *actor, const MMStringValue *name, MMI32 shape, const MMTag *font,
                         const MMActorCostumeBatch *costumes, const MMMovieContentServices *s)
{
    MMU32 i, character, count;
    MMTag tag;
    MMMovieEditRequest request = {0};
    MMActorOwnerResult history = {NULL, NULL, NULL};
    const MMActorOwnerServices *actors = &s->edit.actors;
    MMMovieRollCallServices rollcall = s->edit.rollcall;
    MMActorOwner *owner;
    MMActorRuntime previous;
    MMActorEventTable *events;
    int ok = 0, changed_costume = 0;
    const unsigned char *units = (const unsigned char *)name->buffer + name->unit;
    count = name->unit == 1 ? *(const unsigned char *)name->buffer : *(const unsigned short *)name->buffer;
    for (i = 0; i < count; ++i)
    {
        character = name->unit == 1 ? units[i] : ((const unsigned short *)units)[i];
        if ((unsigned char)character != ' ')
            break;
    }
    if (i == count)
        return mm_movie_edit_actor(MM_MOVIE_EDIT_REMOVE, &request, &s->edit);
    if (!author(name, shape, font, &tag, s))
        return 0;
    if (costumes && !mm_actor_owner_duplicate(actor, 0, &history, actors))
        goto done;
    owner = actors->owner(actors->context, actor);
    previous = owner->runtime;
    events = owner->track.events;
    if (!stage_text_actor(owner, s))
        goto done;
    rollcall.changed = defer_text_notification;
    if (s->change_template(actor, &tag) && stage_text_costumes(actor, owner, costumes, &changed_costume, &s->edit))
    {
        rollcall.set_actor_id(actor, -1);
        if (mm_movie_rollcall_add(actor, units, count, &rollcall))
        {
            ok = 1;
            if (history.actor)
            {
                const MMActorUndoCreateServices undo = s->edit.actor_undo(actor);
                ok = mm_actor_undo_create(history.actor, rollcall.actor_id(actor), 0, NULL, 0, actors, &undo);
            }
            if (!ok)
                mm_movie_rollcall_remove(actor, 1, &rollcall);
        }
    }
    finish_text_actor(owner, &previous, events, ok, s);
    if (ok)
    {
        s->edit.rollcall.changed(rollcall.context);
        mm_movie_rollcall_remove_id(previous.actor, 0, &s->edit.rollcall);
        if (changed_costume)
        {
            const MMActorCostumeEditServices edit = s->edit.costume(actor);
            edit.edits.dirty(edit.edits.context);
            if (owner->runtime.first != previous.first || owner->runtime.last != previous.last)
                edit.edits.invalidate_range(edit.edits.context);
        }
    }
done:
    if (history.actor)
        actors->release(actors->context, history.actor);
    mm_tag_close(&tag, s->tags);
    if (ok)
        s->edit.dirty(s->edit.context);
    return ok;
}
static void select_caption(void *caption, const MMMovieContentServices *s)
{
    if (s->caption_scene)
        mm_scene_select_text(caption, &s->caption_scene->selection);
    else
        s->select_caption(s->edit.scenes->open, caption);
}
int mm_movie_insert_caption(const void *bounds, int story, const MMMovieContentServices *s)
{
    void *caption = s->new_caption(s->edit.scenes->open, bounds, story);
    if (!caption)
        return 0;
    s->caption_font(caption, s->default_font(s->edit.context));
    if (!(s->caption_scene ? mm_scene_text_add_undo(caption, s->caption_scene)
                           : s->add_caption(s->edit.scenes->open, caption)))
    {
        s->release_caption(caption);
        return 0;
    }
    select_caption(caption, s);
    s->attach_caption(caption);
    s->release_caption(caption);
    return 1;
}
int mm_movie_remove_caption(int hide, const MMMovieContentServices *s)
{
    void *caption = s->caption_scene ? s->caption_scene->events.owner->selected_text
                                    : s->selected_caption(s->edit.scenes->open);
    if (!caption)
    {
        s->missing_caption(s->edit.context);
        return 0;
    }
    if (hide)
        return s->hide_caption(caption);
    return s->caption_scene ? mm_scene_text_remove_undo(caption, s->caption_scene)
                            : s->remove_caption(s->edit.scenes->open, caption);
}
void mm_movie_select_caption(MMI32 index, const MMMovieContentServices *s)
{
    MMI32 i = 0, visible = 0;
    void *caption;
    if (index < 0)
        return;
    for (;; ++i)
    {
        caption = s->caption_scene ? mm_scene_text_at(i, s->caption_scene) : s->caption_at(s->edit.scenes->open, i);
        if (!caption)
            return;
        if (s->visible_caption(caption) && visible++ == index)
        {
            select_caption(caption, s);
            return;
        }
    }
}
