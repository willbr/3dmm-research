#include "mm/preview_admission.h"
#include "mm/archive_reader.h"
#include "mm/actor_data.h"
#include "mm/background_resource.h"
#include "mm/movie_frame.h"
#include "mm/scene_data.h"
#include "mm/template_create.h"
#include "mm/template_runtime.h"
#include <string.h>
int mm_preview_budget(const MMPreviewBudgetServices *s, MMChunkEntry *failed)
{
    MMU32 i, total = 0, decoded;
    MMChunkEntry c;
    unsigned char h[8];
    for (i = 0; i < s->chunks.count; ++i)
    {
        if (mm_chunk_at(&s->chunks, i, &c) != MM_CHUNK_OK)
            return MM_PREVIEW_BUDGET_HEADER;
        decoded = c.bytes;
        if (c.flags & MM_CHUNK_PACKED)
        {
            if (c.bytes < 8 || !s->header(s->context, &c, h))
                return MM_PREVIEW_BUDGET_HEADER;
            decoded = mm_chunk_packed_decoded_length(h);
        }
        if (c.bytes > 64u * 1024 * 1024 || decoded > 64u * 1024 * 1024 || decoded > 512u * 1024 * 1024 - total)
        {
            *failed = c;
            return MM_PREVIEW_BUDGET_LIMIT;
        }
        total += decoded;
    }
    return MM_PREVIEW_BUDGET_OK;
}

static int archive_packed_header(void *context, const MMChunkEntry *entry, unsigned char *bytes)
{
    return mm_archive_reader_read_stored((const MMArchiveReader *)context, entry, bytes, 8);
}

int mm_preview_archive_budget(const MMArchiveReader *reader, MMChunkEntry *failed)
{
    MMPreviewBudgetServices s;
    s.context = (void *)reader;
    s.chunks = mm_archive_reader_access(reader);
    s.header = archive_packed_header;
    return mm_preview_budget(&s, failed);
}
static void publish(MMPreviewAdmission *p, const MMPreviewAdmissionServices *s)
{
    p->live->status.asset_type = p->type;
    p->live->status.asset_number = p->number;
    if (s->publish)
        s->publish(s->context, p);
}
static void clear(MMPreviewAdmission *p, int preserve, const MMPreviewAdmissionServices *s)
{
    s->clear(s->context, preserve);
    p->live->status.ready = p->live->status.prop = 0;
}
static int effect(int r)
{
    return r == -1 ? MM_PREVIEW_ADMIT_MEMORY : MM_PREVIEW_ADMIT_EXCEPTION;
}
static int template_load(MMPreviewAdmission *p, const MMPreviewAdmissionServices *s)
{
    MMPreviewAssets *assets = &p->live->assets;
    MMU32 i;
    MMI32 count;
    int r = s->template_fetch(s->context, p->type, p->number, &assets->tmpl);
    if (r <= 0)
        return r;
    r = s->template_bind(s->context, assets->tmpl);
    if (r <= 0)
        return r;
    r = s->body_create(s->context, assets->tmpl, &assets->body);
    if (r < 0)
        return r;
    p->live->status.prop = s->prop(s->context, assets->tmpl);
    publish(p, s);
    for (i = 0; (MMI32)i < s->actions(s->context, assets->tmpl); ++i)
    {
        MMPreviewLiveAction action = {0};
        count = 0;
        r = s->cels(s->context, assets->tmpl, i, &count);
        if (r < 0)
            return r;
        if (!r || count <= 0)
            break;
        action.cels = (MMU32)count;
        action.has_chunk = s->action_chunks.entry &&
            mm_chunk_link_number(&s->action_chunks, p->type, p->number, i, MM_ACTN, &action.chunk_number) == MM_CHUNK_OK;
        r = mm_preview_live_action_add(p->live, &action, s->context, s->publish_action);
        if (r <= 0)
            return r;
    }
    if (!assets->body || !p->live->actions.count)
        return 0;
    r = s->pose(s->context, assets->tmpl, assets->body, 0, 0);
    if (r <= 0)
        return r;
    s->rest_pose(s->context, assets->tmpl, assets->body);
    return 1;
}

typedef struct SceneAdmissionTrack
{
    MMPreviewAdmission *admission;
    const MMPreviewAdmissionServices *services;
    MMArray *actors;
    MMPreviewAdmissionTag background;
    int has_background;
} SceneAdmissionTrack;

static int scene_presentation_event(const SceneAdmissionTrack *track, const MMMovieSceneEvent *event, int failed)
{
    const MMPreviewAdmissionServices *s = track->services;
    MMU32 child;
    int r;
    if (s->caption && event->kind == MM_SCENE_ADD_TEXT)
    {
        if (!mm_movie_scene_event_child(&s->scene, track->admission->number, event, NULL, &child))
            return MM_PREVIEW_ADMIT_CAPTION;
        r = s->caption(s->context, child);
        failed = MM_PREVIEW_ADMIT_CAPTION;
    }
    else if (s->presentation)
        r = s->presentation(s->context, event);
    else
        return MM_PREVIEW_ADMIT_OK;
    return r < 0 ? effect(r) : !r ? failed : MM_PREVIEW_ADMIT_OK;
}

static int scene_start_event(void *context, MMU32 row, const MMMovieSceneEvent *event)
{
    SceneAdmissionTrack *track = context;
    MMPreviewAdmission *p = track->admission;
    const MMPreviewAdmissionServices *s = track->services;
    MMU32 child, slot;
    MMTag tag;
    (void)row;
    if (event->kind == MM_SCENE_ADD_ACTOR)
    {
        if (!mm_movie_scene_event_child(&s->scene, p->number, event, &slot, &child))
        {
            p->detail = slot;
            p->mark_chunk = 1;
            return MM_PREVIEW_ADMIT_ACTOR_CHILD;
        }
        if ((!s->actor_in_scene || s->actor_in_scene(s->context, p->number, child)) &&
            mm_array_add(track->actors, &child, 0) != MM_STORAGE_OK)
            return MM_PREVIEW_ADMIT_MEMORY;
    }
    else if (event->kind == MM_SCENE_SET_BACKGROUND)
    {
        mm_movie_scene_event_tag(event, &tag);
        track->background.source = tag.sid;
        track->background.type = tag.type;
        track->background.number = tag.number;
        track->has_background = 1;
    }
    else if (event->kind == MM_SCENE_CHANGE_CAMERA)
        p->live->initial_camera = mm_movie_scene_event_word(event, 0);
    else
        return scene_presentation_event(track, event, MM_PREVIEW_ADMIT_START_READ);
    return MM_PREVIEW_ADMIT_OK;
}

static int scene_frame_event(void *context, MMU32 row, const MMMovieSceneEvent *event)
{
    const SceneAdmissionTrack *track = context;
    (void)row;
    if (event->kind == MM_SCENE_CHANGE_CAMERA &&
        mm_preview_live_camera_add(track->admission->live, event->frame, mm_movie_scene_event_word(event, 0)) !=
            MM_PREVIEW_LIVE_OK)
        return MM_PREVIEW_ADMIT_MEMORY;
    return scene_presentation_event(track, event, MM_PREVIEW_ADMIT_FRAME_READ);
}

static int read_scene_events(SceneAdmissionTrack *track, int start)
{
    int result;
    const int read = mm_movie_scene_visit_events(&track->services->scene, track->admission->number, start, track,
                                                start ? scene_start_event : scene_frame_event, &result);
    if (read == MM_MOVIE_OK)
        return result;
    if (read < 0)
        return effect(read);
    if (read == MM_MOVIE_MEMORY)
        return MM_PREVIEW_ADMIT_MEMORY;
    if (read == MM_MOVIE_ASSET_NOT_FOUND)
        return start ? MM_PREVIEW_ADMIT_START_MISSING : MM_PREVIEW_ADMIT_FRAME_MISSING;
    return start ? MM_PREVIEW_ADMIT_START_READ : MM_PREVIEW_ADMIT_FRAME_READ;
}

typedef struct PreviewSceneEntry
{
    MMPreviewAdmission *admission;
    const MMPreviewAdmissionServices *services;
} PreviewSceneEntry;

static int prepare_scene_entry(void *context)
{
    const PreviewSceneEntry *entry = context;
    return entry->services->sync(entry->services->context);
}

static MMI32 publish_scene_entry(void *context)
{
    const PreviewSceneEntry *entry = context;
    MMPreviewLive *live = entry->admission->live;
    live->status.timeline = 1;
    live->status.reported_actors = live->actors.count;
    live->status.ready = 1;
    publish(entry->admission, entry->services);
    return live->status.first;
}

static int seek_scene_entry(void *context, MMI32 frame)
{
    const PreviewSceneEntry *entry = context;
    return entry->services->seek(entry->services->context, frame);
}

static int enter_scene(MMPreviewAdmission *p, const MMPreviewAdmissionServices *s, int virtual_scene)
{
    PreviewSceneEntry entry;
    MMMovieOpeningFrameServices opening = {0};
    MMMovieOpeningFrameResult result;
    entry.admission = p;
    entry.services = s;
    opening.context = &entry;
    if (s->sync && (virtual_scene || p->type == MM_SCENE_CHUNK))
        opening.prepare = prepare_scene_entry;
    if (!virtual_scene)
        opening.publish = publish_scene_entry;
    opening.seek = seek_scene_entry;
    result = mm_movie_opening_frame(1, &opening);
    if (result.status > 0)
        return MM_PREVIEW_ADMIT_OK;
    if (result.status < 0)
        return effect(result.status);
    return result.seek_attempted && !virtual_scene ? MM_PREVIEW_ADMIT_DEPENDENCIES : MM_PREVIEW_ADMIT_EXTERNAL;
}

static int scene_load(MMPreviewAdmission *p, const MMPreviewAdmissionServices *s)
{
    MMCollectionStorage storage;
    MMArray actors;
    MMPreviewLive *live = p->live;
    SceneAdmissionTrack track = {0};
    MMU32 i;
    MMI32 first, last;
    void *actor = 0;
    int r, result = MM_PREVIEW_ADMIT_OK;
    memset(&actors, 0, sizeof(actors));
    mm_storage_init(&storage, s->allocator);
    actors.storage = &storage;
    actors.width = sizeof(MMU32);
    actors.free_count = -1;
    if (p->type == MM_SCENE_CHUNK)
    {
        MMMovieSessionScene header;
        const MMMovieSceneReader *reader = &s->scene;
        r = reader->header(reader->context, p->number, &header);
        if (r != MM_MOVIE_OK)
        {
            result = r < 0 ? effect(r) : r == MM_MOVIE_MEMORY ? MM_PREVIEW_ADMIT_MEMORY : MM_PREVIEW_ADMIT_SCENE_HEADER;
            goto done;
        }
        live->status.scene = 1;
        live->original_first = live->status.first = header.first_frame;
        live->original_last = live->status.last = header.last_frame;
        if (s->transition)
            s->transition(s->context, header.transition);
        publish(p, s);
        track.admission = p;
        track.services = s;
        track.actors = &actors;
        result = read_scene_events(&track, 1);
        if (result != MM_PREVIEW_ADMIT_OK)
            goto done;
        if (track.has_background || s->background_override)
        {
            r = s->background(s->context, s->background_override ? s->background_override : &track.background, 0);
            if (r <= 0)
            {
                result = r < 0 ? effect(r) : MM_PREVIEW_ADMIT_BACKGROUND;
                goto done;
            }
        }
        result = read_scene_events(&track, 0);
        if (result != MM_PREVIEW_ADMIT_OK)
            goto done;
    }
    else
    {
        r = s->actor_header(s->context, p->number, &first, &last);
        if (r <= 0)
        {
            result = r < 0 ? effect(r) : MM_PREVIEW_ADMIT_ACTOR_HEADER;
            goto done;
        }
        if (first == 2147483647)
        {
            result = MM_PREVIEW_ADMIT_OFFSTAGE;
            goto done;
        }
        live->status.first = first;
        live->status.last = last;
        publish(p, s);
        if (mm_array_add(&actors, &p->number, 0) != MM_STORAGE_OK)
        {
            result = MM_PREVIEW_ADMIT_MEMORY;
            goto done;
        }
    }
    for (i = 0; i < actors.count; ++i)
    {
        r = s->actor_load(s->context, ((MMU32 *)storage.buffers[0].data)[i], &actor);
        if (r <= 0)
        {
            result = r < 0 ? effect(r) : MM_PREVIEW_ADMIT_ACTOR_LOAD;
            if (!r)
            {
                r = s->save_actor_error ? s->save_actor_error(s->context) : 1;
                if (r < 0)
                    result = effect(r);
                else
                    clear(p, 0, s);
            }
            goto done;
        }
        if (mm_preview_live_adopt(live, actor) != MM_PREVIEW_LIVE_OK)
        {
            result = MM_PREVIEW_ADMIT_MEMORY;
            goto done;
        }
        actor = 0;
    }
    if (p->type == MM_ACTOR_CHUNK)
        s->actor_range(s->context, mm_preview_live_actor(live, 0), &live->status.first, &live->status.last);
    if (mm_preview_live_seal(live) != MM_PREVIEW_LIVE_OK)
    {
        result = MM_PREVIEW_ADMIT_MEMORY;
        goto done;
    }
    publish(p, s);
    result = enter_scene(p, s, 0);
done:
    if (actor)
        s->actor_release(s->context, actor);
    mm_storage_dispose(&storage);
    return result;
}
int mm_preview_admit(MMPreviewAdmission *p, int preserve, const MMPreviewAdmissionServices *s)
{
    const MMPreviewLiveScene *definition;
    MMPreviewAdmissionTag tag;
    int r, result = MM_PREVIEW_ADMIT_OK;
    if (s->begin)
        s->begin(s->context);
    clear(p, preserve, s);
    p->mark_chunk = 0;
    publish(p, s);
    definition = s->definition;
    if (!definition && p->type == MM_SCENE_CHUNK)
        definition = mm_preview_live_scene(p->live, p->number);
    if (definition)
    {
        tag.source = definition->source;
        tag.type = 0;
        tag.number = definition->background;
        r = s->background(s->context, s->background_override ? s->background_override : &tag, 1);
        if (r <= 0)
        {
            result = r < 0 ? effect(r) : MM_PREVIEW_ADMIT_VIRTUAL_BACKGROUND;
            goto done;
        }
        p->live->status.scene = p->live->status.timeline = 1;
        p->live->status.first = p->live->status.last = p->live->status.frame = 1;
        p->live->original_first = p->live->original_last = 1;
        p->live->virtual_scene = p->live->status.ready = 1;
        publish(p, s);
        result = enter_scene(p, s, 1);
        if (result != MM_PREVIEW_ADMIT_OK)
            goto done;
        mm_preview_live_refresh_geometry(p->live);
        if (s->stats)
            s->stats(s->context);
        return MM_PREVIEW_ADMIT_OK;
    }
    if (!p->cache)
        return MM_PREVIEW_ADMIT_CACHE;
    if (p->type == MM_TMPL)
        r = template_load(p, s);
    else if (p->type == MM_TEMPLATE_BMDL)
        r = s->model_fetch(s->context, p->type, p->number, &p->live->assets.model);
    else if (p->type == MM_BACKGROUND)
        r = s->background(s->context, 0, 0);
    else if (p->type == MM_SCENE_CHUNK || p->type == MM_ACTOR_CHUNK)
    {
        result = scene_load(p, s);
        if (result != MM_PREVIEW_ADMIT_OK && result != MM_PREVIEW_ADMIT_DEPENDENCIES)
            goto done;
        r = result == MM_PREVIEW_ADMIT_OK;
    }
    else
        return MM_PREVIEW_ADMIT_UNSUPPORTED;
    if (r < 0)
    {
        result = effect(r);
        goto done;
    }
    if (!r || (s->healthy && !s->healthy(s->context)))
    {
        clear(p, 0, s);
        p->mark_chunk = 1;
        return MM_PREVIEW_ADMIT_DEPENDENCIES;
    }
    p->live->status.ready = 1;
    publish(p, s);
    mm_preview_live_refresh_geometry(p->live);
    if (s->stats)
        s->stats(s->context);
done:
    if (result == MM_PREVIEW_ADMIT_MEMORY)
        clear(p, 0, s);
    return result;
}
int mm_preview_admission_pose(MMPreviewAdmission *p, MMU32 action, MMU32 cel, const MMPreviewAdmissionServices *s)
{
    const MMPreviewAssets *assets = &p->live->assets;
    const MMPreviewLiveAction *entry;
    int r;
    if (s->begin)
        s->begin(s->context);
    entry = mm_preview_live_action(p->live, action);
    if (!p->live->status.ready || !assets->tmpl || !entry || cel >= entry->cels)
        return MM_PREVIEW_ADMIT_POSE_RANGE;
    r = s->pose(s->context, assets->tmpl, assets->body, action, cel);
    if (r < 0)
        return effect(r);
    if (!r || (s->healthy && !s->healthy(s->context)))
    {
        p->live->status.ready = 0;
        publish(p, s);
        return MM_PREVIEW_ADMIT_POSE;
    }
    mm_preview_live_refresh_geometry(p->live);
    if (s->stats)
        s->stats(s->context);
    return MM_PREVIEW_ADMIT_OK;
}
