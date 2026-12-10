/* Movie content transactions converted from engine/movie.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/movie_content.h"
#include "mm/movie_save.h"
#include "mm/scene_content.h"

typedef struct MovieMaterialEdit
{
    MMMaterialOwner *material;
    MMTag *output;
    int *written;
    const MMTagServices *tags;
} MovieMaterialEdit;

static int insert_material(void *context, const MMMovieSceneServices *scenes)
{
    const MovieMaterialEdit *edit = context;
    MMTag *output = edit->output;
    MMResourceCache *resources;
    MMArchiveWriter archive;
    MMU32 number;
    if (!mm_movie_save_ensure(&resources, scenes->working_save))
        return 0;
    archive = mm_resource_cache_writer(resources);
    if (!mm_material_owner_write(edit->material, &archive, MM_MATERIAL_CHUNK, &number))
        return 0;
    output->sid = 0;
    output->cache = 0;
    output->type = MM_MATERIAL_CHUNK;
    output->number = number;
    *edit->written = 1;
    return mm_tag_open(output, scenes->movie->resources, NULL, edit->tags);
}

int mm_movie_insert_material(MMMaterialOwner *material, MMTag *output, int *written,
                             void *movie, MMMovieSceneScope with_scenes, const MMTagServices *tags)
{
    MovieMaterialEdit edit;
    edit.material = material;
    edit.output = output;
    edit.written = written;
    edit.tags = tags;
    *written = 0;
    return with_scenes(movie, insert_material, &edit);
}

static int author(const MMStringValue *name, MMI32 shape, const MMTag *font, MMTag *tag,
                  const MMMovieSceneServices *scenes, const MMMovieContentServices *s)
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
    if (mm_movie_save_ensure(&resources, scenes->working_save))
    {
        writer = mm_resource_cache_writer(resources);
        ok = mm_text_write_owner(text, MM_TMPL, &number, &writer);
    }
    mm_template_owner_release(text);
    if (!ok)
        return 0;
    tag->sid = 0;
    tag->cache = 0;
    tag->type = MM_TMPL;
    tag->number = number;
    return mm_tag_open(tag, scenes->movie->resources, NULL, s->tags);
}

static int insert_text(const MMStringValue *name, MMI32 shape, const MMTag *font,
                       const MMMovieSceneServices *scenes, const MMSceneContentServices *scene,
                       const MMMovieContentServices *s)
{
    MMMovieActorRequest request = {MM_MOVIE_ACTOR_INSERT, 0, NULL};
    MMTag tag;
    int ok;
    if (!author(name, shape, font, &tag, scenes, s))
        return 0;
    request.tag = &tag;
    ok = mm_movie_actor_command_in_scene(&request, scene, &s->edit);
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
                              int publish, int recorded, const MMMovieContentServices *s)
{
    const MMActorOwnerServices *actors = &s->edit.actors;
    void *body = owner->runtime.body;
    MMActorTrack discarded = {NULL, NULL};
    if (publish)
    {
        MMTag tag = previous->template_tag;
        s->install_text_body(previous->body, body);
        owner->runtime.body = previous->body;
        if (!recorded)
        {
            actors->release_template(actors->context, previous->template_object);
            mm_tag_close(&tag, actors->tags);
            discarded.events = events;
        }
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

static int text_name(MMMovieTitle *name, MMI32 actor, const MMMovieRollCallServices *s)
{
    const void *text;
    MMU32 count;
    return mm_movie_rollcall_name(&s->data->actors, actor, &text, &count) &&
           mm_movie_title_set(name, text, count);
}

static int record_text(void *actor, const MMActorRuntime *previous, MMActorEventTable *events, unsigned unit,
                       const MMMovieContentServices *s)
{
    const MMActorUndoCreateServices undo = s->edit.actor_undo(actor);
    const MMMovieRollCallServices *rollcall = &s->edit.rollcall;
    MMActorTrack track = {NULL, NULL};
    MMActorTextRevision revision;
    MMMovieTitle name;
    mm_movie_title_init(&name, unit);
    if (!text_name(&name, previous->actor, rollcall))
        return 0;
    track.events = events;
    mm_actor_track_revision_take(&revision.events, &track, s->edit.actors.tags,
                                 previous->first, previous->last, previous->life_dirty);
    revision.template_object = previous->template_object;
    revision.template_tag = previous->template_tag;
    revision.actor = previous->actor;
    return mm_actor_undo_create_text(&revision, rollcall->actor_id(actor), &name, &undo);
}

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

static int change_text(void *actor, const MMStringValue *name, MMI32 shape, const MMTag *font,
                       const MMActorCostumeBatch *costumes, const MMMovieSceneServices *scenes,
                       const MMSceneContentServices *scene, const MMMovieContentServices *s)
{
    MMU32 i, character, count;
    MMTag tag;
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
    {
        const MMMovieActorRequest request = {MM_MOVIE_ACTOR_REMOVE, 0, NULL};
        return mm_movie_actor_command_in_scene(&request, scene, &s->edit);
    }
    if (!author(name, shape, font, &tag, scenes, s))
        return 0;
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
            ok = !costumes || record_text(actor, &previous, events, name->unit, s);
            if (!ok)
                mm_movie_rollcall_remove(actor, 1, &rollcall);
        }
    }
    finish_text_actor(owner, &previous, events, ok, costumes != NULL, s);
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
    mm_tag_close(&tag, s->tags);
    if (ok)
        mm_movie_save_mark_edit(s->edit.save_state, 1);
    return ok;
}

typedef struct MovieTextEdit
{
    const MMMovieContentServices *services;
    const MMStringValue *name;
    const MMTag *font;
    const MMActorCostumeBatch *costumes;
    void *actor;
    MMI32 shape;
} MovieTextEdit;

static int edit_text_in_scene(void *context, const MMMovieSceneServices *scenes)
{
    const MovieTextEdit *edit = context;
    const MMMovieContentServices *s = edit->services;
    void *scene = scenes->state->open;
    MMSceneContentServices content;
    if (!scene)
        return 0;
    scenes->bind_content(scene, &content);
    if (!edit->actor)
        return insert_text(edit->name, edit->shape, edit->font, scenes, &content, s);
    if (content.selection.owner->selected_actor != edit->actor)
        return 0;
    return change_text(edit->actor, edit->name, edit->shape, edit->font, edit->costumes, scenes, &content, s);
}

static int edit_text(void *actor, const MMStringValue *name, MMI32 shape, const MMTag *font,
                     const MMActorCostumeBatch *costumes, const MMMovieContentServices *s)
{
    MovieTextEdit edit;
    edit.services = s;
    edit.name = name;
    edit.font = font;
    edit.costumes = costumes;
    edit.actor = actor;
    edit.shape = shape;
    return s->edit.with_scenes(s->edit.context, edit_text_in_scene, &edit);
}

int mm_movie_insert_text(const MMStringValue *name, MMI32 shape, const MMTag *font,
                         const MMMovieContentServices *s)
{
    return edit_text(NULL, name, shape, font, NULL, s);
}

int mm_movie_change_text(void *actor, const MMStringValue *name, MMI32 shape, const MMTag *font,
                         const MMActorCostumeBatch *costumes, const MMMovieContentServices *s)
{
    if (!actor)
        return 0;
    return edit_text(actor, name, shape, font, costumes, s);
}

int mm_movie_exchange_text(void *actor, MMActorTextRevision *revision, MMMovieTitle *name, MMI32 frame,
                           const MMSceneContentServices *scene, const MMMovieContentServices *s)
{
    const MMActorOwnerServices *actors = &s->edit.actors;
    MMMovieRollCallServices rollcall = s->edit.rollcall;
    MMActorOwner *owner = actors->owner(actors->context, actor);
    const MMActorRuntime previous = owner->runtime;
    const MMActorSubrouteEditServices edit = s->edit.subroute(actor);
    MMActorTrackRevision events;
    MMActorSounds sounds;
    MMMovieTitle outgoing = *name;
    void *body;
    int applied;
    if (!previous.body || !text_name(&outgoing, previous.actor, &rollcall) ||
        !mm_actor_track_revision_clone(&events, &revision->events))
        return 0;
    body = s->new_text_body(revision->template_object);
    if (!body)
    {
        mm_actor_track_revision_dispose(&events);
        return 0;
    }
    /* Evaluate the cloned events into an unbound body and a fresh motion-sound
     * list. The old body can stay in the world until the Roll Call accepts it. */
    mm_actor_sounds_init(&sounds, &owner->sounds.storage.allocator);
    mm_actor_sounds_swap(&owner->sounds, &sounds);
    owner->runtime.body = body;
    owner->runtime.template_object = revision->template_object;
    owner->runtime.template_tag = revision->template_tag;
    owner->runtime.actor = revision->actor;
    owner->runtime.time_frozen = 0;
    owner->runtime.prerendered = 0;
    owner->runtime.recording.recording = 0;
    mm_actor_state_init(&owner->runtime.state);
    rollcall.changed = defer_text_notification;
    applied = mm_actor_owner_restore_track(owner, &events, frame, &edit) &&
              mm_movie_rollcall_add(actor, mm_movie_title_text(name), name->count, &rollcall);
    if (applied)
    {
        mm_actor_track_revision_dispose(&revision->events);
        revision->events = events;
        revision->template_object = previous.template_object;
        revision->template_tag = previous.template_tag;
        revision->actor = previous.actor;
        *name = outgoing;
        s->publish_text_body(previous.scene, previous.body, body);
        actors->release_body(actors->context, previous.body);
        mm_movie_rollcall_remove_id(previous.actor, 0, &s->edit.rollcall);
        s->edit.rollcall.changed(rollcall.context);
        mm_scene_actor_replayed(actor, scene);
    }
    else
    {
        MMActorEventTable *discarded = owner->track.events;
        owner->track.events = events.track.events;
        events.track.events = discarded;
        owner->runtime = previous;
        mm_actor_sounds_swap(&owner->sounds, &sounds);
        actors->release_body(actors->context, body);
        mm_actor_track_revision_dispose(&events);
    }
    mm_actor_sounds_dispose(&sounds);
    return applied;
}
static int caption_visible(void *context, MMTextBoxState *state, MMTextBoxRuntime *runtime,
                           const MMTextBoxRuntimeServices *services)
{
    (void)context;
    (void)runtime;
    (void)services;
    return mm_text_box_visible(state);
}
static int insert_caption(const MMMovieCaptionRequest *request, void *scene, const MMSceneContentServices *content,
                           const MMMovieCaptionServices *s)
{
    void *caption = s->create(scene, request->bounds, request->story);
    int status;
    if (!caption)
        return 0;
    s->set_height(caption, s->default_height(s->context));
    if (!mm_scene_text_add_undo(caption, content))
    {
        s->release(caption);
        return 0;
    }
    mm_scene_select_text(caption, &content->selection);
    status = content->events.with_caption(caption, mm_text_box_apply_attach_mouse, NULL);
    s->release(caption);
    return status < 0 ? status : 1;
}
static int hide_caption_for_edit(void *caption, const MMTextBoxEditServices *services, void *context)
{
    return mm_text_box_hide_edit(caption, context, services);
}

static int remove_caption(int hide, MMSceneContentServices *content, const MMMovieCaptionServices *s)
{
    void *caption = content->events.owner->selected_text;
    if (!caption)
    {
        s->missing(s->context);
        return 0;
    }
    if (hide)
        return s->with_edit(caption, hide_caption_for_edit, content);
    return mm_scene_text_remove_undo(caption, content);
}

static int select_caption(MMI32 index, const MMSceneContentServices *content)
{
    MMI32 i = 0, visible = 0;
    int result;
    void *caption;
    if (index < 0)
        return 0;
    for (;; ++i)
    {
        caption = mm_scene_text_at(i, content);
        if (!caption)
            return 0;
        result = content->events.with_caption(caption, caption_visible, NULL);
        if (result < 0)
            return result;
        if (result && visible++ == index)
        {
            mm_scene_select_text(caption, &content->selection);
            return 1;
        }
    }
}

typedef struct MovieCaptionEdit
{
    const MMMovieCaptionRequest *request;
    const MMMovieCaptionServices *services;
} MovieCaptionEdit;

static int edit_caption_in_scene(void *context, const MMMovieSceneServices *scenes)
{
    const MovieCaptionEdit *edit = context;
    const MMMovieCaptionRequest *request = edit->request;
    void *scene = scenes->state->open;
    MMSceneContentServices content;
    if (!scene)
        return 0;
    scenes->bind_content(scene, &content);
    switch (request->operation)
    {
    case MM_MOVIE_CAPTION_INSERT:
        return insert_caption(request, scene, &content, edit->services);
    case MM_MOVIE_CAPTION_REMOVE:
    case MM_MOVIE_CAPTION_HIDE:
        return remove_caption(request->operation == MM_MOVIE_CAPTION_HIDE, &content, edit->services);
    case MM_MOVIE_CAPTION_SELECT:
        return select_caption(request->index, &content);
    }
    return 0;
}

int mm_movie_edit_caption(const MMMovieCaptionRequest *request, const MMMovieCaptionServices *s)
{
    MovieCaptionEdit edit;
    edit.request = request;
    edit.services = s;
    return s->with_scenes(s->context, edit_caption_in_scene, &edit);
}
