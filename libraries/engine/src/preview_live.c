#include "mm/preview_live.h"
#include "mm/background_preview.h"
#include "mm/body_create.h"
#include "mm/caption_render.h"
#include "mm/model_resource.h"
#include "mm/movie_scene.h"
#include "mm/movie_session.h"
#include "mm/preview_actor.h"
#include "mm/preview_camera.h"
#include "mm/preview_metadata.h"
#include "mm/preview_objects.h"
#include "mm/scene_runtime.h"
#include "mm/scene_edit.h"
#include "mm/text_resource.h"
#include <string.h>
static void array_init(MMPreviewLiveArray *a, MMU32 width, const MMStorageAllocator *allocator)
{
    memset(a, 0, sizeof(*a));
    mm_storage_init(&a->storage, allocator);
    a->width = width;
}
static void *data(const MMPreviewLiveArray *a)
{
    return a->storage.buffers[0].data;
}
static MMArray view(MMPreviewLiveArray *a)
{
    MMArray v;
    memset(&v, 0, sizeof(v));
    v.storage = &a->storage;
    v.width = a->width;
    v.count = a->count;
    v.free_count = -1;
    return v;
}
static int reserve(MMPreviewLiveArray *a, MMU32 count)
{
    MMArray v = view(a);
    if (count <= a->count)
        return 1;
    return mm_array_reserve(&v, count - a->count, 0) == MM_STORAGE_OK;
}
static int add(MMPreviewLiveArray *a, const void *value)
{
    MMArray v = view(a);
    MMU32 extra = a->storage.buffers[0].capacity / 2;
    int ok;
    if (extra < a->width)
        extra = a->width * 8;
    a->storage.min_grow[0] = extra;
    ok = mm_array_add(&v, value, 0) == MM_STORAGE_OK;
    a->count = v.count;
    return ok;
}
static void erase(MMPreviewLiveArray *a, MMU32 index)
{
    MMArray v = view(a);
    mm_array_delete(&v, index, 1);
    a->count = v.count;
}
static int copy(MMPreviewLiveArray *to, const MMPreviewLiveArray *from)
{
    if (!reserve(to, from->count))
        return 0;
    if (from->count)
        memcpy(data(to), data(from), from->count * from->width);
    to->count = from->count;
    return 1;
}
static void swap(MMPreviewLiveArray *a, MMPreviewLiveArray *b)
{
    MMPreviewLiveArray temp = *a;
    *a = *b;
    *b = temp;
}
static void release_prefix(MMPreviewLiveArray *a, MMU32 first, const MMPreviewLiveServices *s)
{
    MMU32 i;
    void **actors = (void **)data(a);
    for (i = first; i < a->count; ++i)
        s->actor_release(s->context, actors[i]);
    a->count = first;
}
static void publish(const MMPreviewLive *p, const MMPreviewLiveServices *s)
{
    if (s->publish)
        s->publish(s->context, p);
}
int mm_preview_live_init(MMPreviewLive *p, const MMStorageAllocator *a)
{
    memset(p, 0, sizeof(*p));
    if (a && (!a->resize || !a->release))
        return 0;
    array_init(&p->scenes, sizeof(MMPreviewLiveScene), a);
    array_init(&p->props, sizeof(MMPreviewLiveProp), a);
    array_init(&p->actors, sizeof(void *), a);
    array_init(&p->cameras, sizeof(MMPreviewLiveCamera), a);
    array_init(&p->original_cameras, sizeof(MMPreviewLiveCamera), a);
    array_init(&p->actions, sizeof(MMPreviewLiveAction), a);
    return 1;
}
void mm_preview_live_clear(MMPreviewLive *p, const MMPreviewLiveServices *s)
{
    MMPreviewAssets assets = p->assets;
    release_prefix(&p->actors, 0, s);
    memset(&p->assets, 0, sizeof(p->assets));
    p->original_actors = p->initial_camera = 0;
    p->cameras.count = p->original_cameras.count = 0;
    p->actions.count = 0;
    p->virtual_scene = 0;
    memset(&p->status, 0, sizeof(p->status));
    memset(&p->publication, 0, sizeof(p->publication));
    p->draw_clock = mm_wide_i32(0);
    mm_background_preview_close(assets.background);
    mm_body_owner_release(assets.body);
    mm_template_owner_release(assets.tmpl);
    mm_model_owner_release(assets.model);
}
void mm_preview_live_dispose(MMPreviewLive *p, const MMPreviewLiveServices *s)
{
    mm_preview_live_clear(p, s);
    mm_storage_dispose(&p->actions.storage);
    mm_storage_dispose(&p->original_cameras.storage);
    mm_storage_dispose(&p->cameras.storage);
    mm_storage_dispose(&p->actors.storage);
    mm_storage_dispose(&p->props.storage);
    mm_storage_dispose(&p->scenes.storage);
    p->scenes.count = p->props.count = 0;
}
void *mm_preview_live_actor(const MMPreviewLive *p, MMU32 index)
{
    return index < p->actors.count ? ((void **)data(&p->actors))[index] : 0;
}

void *mm_preview_live_exchange_actor(MMPreviewLive *p, MMU32 index, void *replacement)
{
    void *previous = mm_preview_live_actor(p, index);
    if (previous)
        ((void **)data(&p->actors))[index] = replacement;
    return previous;
}

const MMPreviewActor *mm_preview_live_actor_view(const MMPreviewLive *p, MMU32 index)
{
    const void *handle = mm_preview_live_actor(p, index);
    return handle && p->actor_view ? p->actor_view(handle) : NULL;
}

typedef struct SceneActorSlot
{
    void *actor;
    MMU32 previous;
} SceneActorSlot;

static int actor_is(const MMPreviewLive *p, MMU32 index, MMU32 number)
{
    const MMPreviewActor *actor = mm_preview_live_actor_view(p, index);
    return actor && actor->number == number;
}

static MMI32 remap_actor(const SceneActorSlot *slots, MMU32 count, MMU32 old_count, MMU32 total, MMI32 index)
{
    MMU32 i;
    if (index < 0 || (MMU32)index >= total)
        return -1;
    if ((MMU32)index >= old_count)
        return (MMI32)((MMU32)index - old_count + count);
    for (i = 0; i < count; ++i)
        if (slots[i].previous == (MMU32)index)
            return (MMI32)i;
    return -1;
}

int mm_preview_live_reconcile_actors(MMPreviewLive *p, const MMU32 *numbers, MMU32 count, MMPreviewOrbit *orbit,
                                     MMI32 *target, const MMPreviewLiveServices *services, void *context,
                                     MMPreviewLoadActor *load)
{
    const MMU32 old_count = p->original_actors, tail = p->actors.count - old_count;
    const MMWide clock = p->draw_clock;
    MMCollectionStorage staging;
    SceneActorSlot *slots;
    unsigned char *kept;
    void **actors;
    MMU32 i, j, prepared = 0;
    int result = -1;
    if (count == old_count)
    {
        for (i = 0; i < count && actor_is(p, i, numbers[i]); ++i)
            ;
        if (i == count)
            return 1;
    }
    if (count >= MM_STORAGE_LIMIT / sizeof(*slots) || count > (MMU32)-1 - tail ||
        mm_storage_init(&staging, &p->actors.storage.allocator) != MM_STORAGE_OK)
        return -1;
    if (mm_storage_ensure(&staging, count * sizeof(*slots), old_count, 0) != MM_STORAGE_OK)
        goto done;
    slots = (SceneActorSlot *)staging.buffers[0].data;
    kept = (unsigned char *)staging.buffers[1].data;
    if (old_count)
        memset(kept, 0, old_count);
    for (i = 0; i < count; ++i)
    {
        SceneActorSlot *slot = slots + i;
        for (j = 0; j < old_count && (kept[j] || !actor_is(p, j, numbers[i])); ++j)
            ;
        slot->previous = j;
        slot->actor = NULL;
        ++prepared;
        if (j < old_count)
        {
            kept[j] = 1;
            slot->actor = mm_preview_live_actor(p, j);
        }
        else
        {
            result = load(context, numbers[i], &slot->actor);
            if (result <= 0)
                goto done;
        }
    }
    result = -1;
    if (!reserve(&p->actors, count + tail))
        goto done;
    actors = (void **)data(&p->actors);
    if (target)
        *target = remap_actor(slots, count, old_count, p->actors.count, *target);
    if (orbit->object >= 0)
    {
        orbit->object = remap_actor(slots, count, old_count, p->actors.count, orbit->object);
        if (orbit->object < 0)
            mm_preview_orbit_reset(orbit);
    }
    for (i = 0; i < old_count; ++i)
        if (!kept[i])
            services->actor_release(services->context, actors[i]);
    if (tail)
        memmove(actors + count, actors + old_count, tail * sizeof(*actors));
    for (i = 0; i < count; ++i)
        actors[i] = slots[i].actor;
    p->original_actors = count;
    p->status.reported_actors = p->actors.count = count + tail;
    result = 2;
done:
    if (result <= 0)
    {
        slots = (SceneActorSlot *)staging.buffers[0].data;
        for (i = 0; i < prepared; ++i)
            if (slots[i].previous == old_count && slots[i].actor)
                services->actor_release(services->context, slots[i].actor);
        p->draw_clock = clock;
    }
    mm_storage_dispose(&staging);
    return result;
}

MMU32 mm_preview_object_count(const MMPreviewLive *live)
{
    return live->status.ready ? live->actors.count : 0;
}

int mm_preview_object_at(const MMPreviewLive *live, MMI32 index, MMPreviewActorInfo *out)
{
    const MMPreviewActor *actor;
    if (index < 0 || (MMU32)index >= mm_preview_object_count(live))
        return 0;
    actor = mm_preview_live_actor_view(live, (MMU32)index);
    if (!actor)
        return 0;
    mm_preview_actor_info(actor, out);
    return 1;
}

void mm_preview_object_position(const MMPreviewActorInfo *actor, float position[3])
{
    position[0] = (float)actor->position.dxr / 65536.0f;
    position[1] = (float)actor->position.dyr / 65536.0f;
    position[2] = (float)actor->position.dzr / 65536.0f;
}

int mm_preview_object_rows_init(MMPreviewObjectRows *rows, const MMStorageAllocator *allocator)
{
    rows->count = 0;
    return mm_storage_init(&rows->storage, allocator) == MM_STORAGE_OK;
}

void mm_preview_object_rows_dispose(MMPreviewObjectRows *rows)
{
    mm_storage_dispose(&rows->storage);
    rows->count = 0;
}

int mm_preview_object_rows_capture(MMPreviewObjectRows *rows, const MMPreviewLive *live)
{
    const MMU32 count = mm_preview_object_count(live);
    MMPreviewActorInfo *actors;
    MMU32 i;
    int status;
    if (count > (MM_STORAGE_LIMIT - 1) / sizeof(*actors))
        return MM_STORAGE_MEMORY;
    /* Validate the entire borrowed scene before changing any published row. */
    for (i = 0; i < count; ++i)
        if (!mm_preview_live_actor_view(live, i))
            return MM_STORAGE_ARGUMENT;
    status = mm_storage_ensure(&rows->storage, (MMU32)(count * sizeof(*actors)), 0, 0);
    if (status != MM_STORAGE_OK)
        return status;
    actors = (MMPreviewActorInfo *)rows->storage.buffers[0].data;
    for (i = 0; i < count; ++i)
        mm_preview_actor_info(mm_preview_live_actor_view(live, i), actors + i);
    rows->count = count;
    return MM_STORAGE_OK;
}

int mm_preview_object_rows_replace(MMPreviewObjectRows *rows, MMI32 index, const MMPreviewActorInfo *actor)
{
    MMPreviewActorInfo *actors = (MMPreviewActorInfo *)rows->storage.buffers[0].data;
    if (index < 0 || (MMU32)index >= rows->count)
        return 0;
    actors[index] = *actor;
    return 1;
}

const MMPreviewActorInfo *mm_preview_object_rows_data(const MMPreviewObjectRows *rows)
{
    return (const MMPreviewActorInfo *)rows->storage.buffers[0].data;
}

MMI32 mm_preview_object_rows_find(const MMPreviewObjectRows *rows, MMI32 actor, int prefer_last)
{
    const MMPreviewActorInfo *actors = mm_preview_object_rows_data(rows);
    MMU32 i;
    MMI32 found = -1;
    for (i = 0; i < rows->count; ++i)
        if (actors[i].actor == actor)
        {
            found = (MMI32)i;
            if (!prefer_last)
                break;
        }
    return found;
}

int mm_preview_live_visit_cues(const MMPreviewLive *p, void *context, MMPreviewFrameCueVisitor *visit)
{
    MMU32 i, j, count;
    for (i = 0; i < p->actors.count; ++i)
    {
        const MMPreviewActor *actor = mm_preview_live_actor_view(p, i);
        const MMPreviewCue *cues;
        if (!actor)
            continue;
        cues = mm_preview_actor_frame_cues(actor, &count);
        for (j = 0; j < count; ++j)
            if (visit(context, cues + j) <= 0)
                return 0;
    }
    return 1;
}

const MMPreviewLiveAction *mm_preview_live_action(const MMPreviewLive *p, MMU32 index)
{
    return index < p->actions.count ? (const MMPreviewLiveAction *)data(&p->actions) + index : NULL;
}

int mm_preview_live_action_add(MMPreviewLive *p, const MMPreviewLiveAction *action, void *context,
                               MMPreviewActionPublish *publish_action)
{
    MMU32 index = p->actions.count;
    int result;
    if (!add(&p->actions, action))
        return -1;
    result = publish_action ? publish_action(context, index, mm_preview_live_action(p, index)) : 1;
    if (result <= 0)
        p->actions.count = index;
    return result;
}

static void count_body(MMPreviewLive *p, MMBodyOwner *owner)
{
    const MMBodyShape *shape;
    MMI32 i;
    if (!owner)
        return;
    shape = &mm_body_owner_state(owner)->shape;
    for (i = 0; i < shape->part_count; ++i)
    {
        const void *model = shape->bindings[i + 2].model_handle;
        if (model)
        {
            ++p->status.parts;
            p->status.triangles += p->model_faces(model);
        }
    }
}

void mm_preview_live_refresh_geometry(MMPreviewLive *p)
{
    const MMModelResource *model;
    MMU32 i;
    p->status.parts = p->status.triangles = 0;
    if (!p->model_faces)
        return;
    model = p->assets.model ? mm_model_owner_resource(p->assets.model) : NULL;
    if (model && model->handle)
    {
        p->status.parts = 1;
        p->status.triangles = p->model_faces(model->handle);
        return;
    }
    count_body(p, p->assets.body);
    for (i = 0; i < p->actors.count; ++i)
    {
        const MMPreviewActor *actor = mm_preview_live_actor_view(p, i);
        if (actor && actor->state.onStage)
            count_body(p, (MMBodyOwner *)actor->body);
    }
}
const MMPreviewLiveScene *mm_preview_live_scene(const MMPreviewLive *p, MMU32 number)
{
    MMU32 i;
    const MMPreviewLiveScene *scenes = (const MMPreviewLiveScene *)data(&p->scenes);
    for (i = 0; i < p->scenes.count; ++i)
        if (scenes[i].number == number)
            return scenes + i;
    return 0;
}
int mm_preview_live_adopt(MMPreviewLive *p, void *actor)
{
    return add(&p->actors, &actor) ? MM_PREVIEW_LIVE_OK : MM_PREVIEW_LIVE_MEMORY;
}
int mm_preview_live_camera_add(MMPreviewLive *p, MMI32 frame, MMU32 camera)
{
    MMPreviewLiveCamera c;
    c.frame = frame;
    c.camera = camera;
    return add(&p->cameras, &c) ? MM_PREVIEW_LIVE_OK : MM_PREVIEW_LIVE_MEMORY;
}
int mm_preview_live_seal(MMPreviewLive *p)
{
    p->original_actors = p->actors.count;
    return copy(&p->original_cameras, &p->cameras) ? MM_PREVIEW_LIVE_OK : MM_PREVIEW_LIVE_MEMORY;
}
int mm_preview_live_set_background(MMPreviewLive *p, const MMMovieSessionGraph *graph, MMU32 number,
                                   const unsigned char palette[1024], const MMBackgroundPreviewServices *renderer,
                                   int replace)
{
    MMBackgroundPreviewOwner *next = NULL, *previous;
    MMU32 count, camera = 0;
    int result;
    if (replace && (!p->status.ready || !p->status.scene))
        return MM_PREVIEW_LIVE_SCENE;
    if (!graph || !graph->access)
        return MM_PREVIEW_LIVE_BACKGROUND_MISSING;
    result = mm_background_preview_open(&next, graph, number, palette, renderer, &p->actors.storage.allocator);
    if (result <= 0)
        return result < 0 ? MM_PREVIEW_LIVE_MEMORY : MM_PREVIEW_LIVE_BACKGROUND;
    count = mm_background_preview_state(next)->camera_count;
    if (replace)
    {
        if (!count)
        {
            mm_background_preview_close(next);
            return MM_PREVIEW_LIVE_BACKGROUND;
        }
        camera = p->status.current_camera < count ? p->status.current_camera : count - 1;
        result = mm_background_preview_set_camera(next, camera, 1);
        if (result <= 0)
        {
            mm_background_preview_close(next);
            return result < 0 ? MM_PREVIEW_LIVE_MEMORY : MM_PREVIEW_LIVE_CAMERA;
        }
    }
    previous = p->assets.background;
    p->assets.background = next;
    p->status.background = 1;
    p->status.camera_count = count;
    p->status.current_camera = camera;
    mm_background_preview_close(previous);
    return MM_PREVIEW_LIVE_OK;
}

typedef struct PreviewCameraSelection
{
    MMBackgroundPreviewOwner *background;
    void *context;
    int (*healthy)(void *);
    int temporary;
} PreviewCameraSelection;

static int select_camera(void *context, MMU32 camera)
{
    const PreviewCameraSelection *s = (const PreviewCameraSelection *)context;
    const int result = mm_background_preview_set_camera(s->background, camera, !s->temporary);
    return result <= 0 || !s->healthy ? result : s->healthy(s->context);
}

int mm_preview_live_select_camera(MMPreviewLive *p, MMU32 camera, int temporary, void *context,
                                 int (*healthy)(void *))
{
    PreviewCameraSelection selection;
    MMPreviewLiveStatus *status = &p->status;
    selection.background = p->assets.background;
    selection.context = context;
    selection.healthy = healthy;
    selection.temporary = temporary;
    return mm_preview_camera_select(&status->ready, &status->current_camera, status->background,
                                    status->camera_count, camera, &selection, select_camera);
}

int mm_preview_live_sync(MMPreviewLive *p, const MMPreviewLiveServices *s)
{
    MMPreviewLiveArray desired, added;
    MMPreviewLiveProp *props = (MMPreviewLiveProp *)data(&p->props);
    const MMPreviewLiveProp **items;
    const MMStorageAllocator *a = &p->actors.storage.allocator;
    MMU32 i, kept = 0;
    int result = MM_PREVIEW_LIVE_OK, effect;
    void *actor;
    array_init(&desired, sizeof(MMPreviewLiveProp *), a);
    array_init(&added, sizeof(void *), a);
    for (i = 0; i < p->props.count; ++i)
        if (props[i].scene == p->status.asset_number)
        {
            const MMPreviewLiveProp *prop = props + i;
            if (!add(&desired, &prop))
            {
                result = MM_PREVIEW_LIVE_MEMORY;
                goto done;
            }
        }
    items = (const MMPreviewLiveProp **)data(&desired);
    while (kept < desired.count && p->original_actors + kept < p->actors.count &&
           s->actor_number(s->context, mm_preview_live_actor(p, p->original_actors + kept)) == items[kept]->number)
        ++kept;
    for (i = kept; i < desired.count; ++i)
    {
        actor = s->actor_new(s->context);
        if (!actor)
        {
            result = MM_PREVIEW_LIVE_MEMORY;
            goto done;
        }
        effect = s->actor_create(s->context, actor, items[i]);
        if (effect > 0)
            effect = s->actor_seek(s->context, actor, p->status.frame);
        if (effect <= 0)
        {
            s->actor_release(s->context, actor);
            result = effect == -2   ? MM_PREVIEW_LIVE_EXCEPTION
                     : effect == -1 ? MM_PREVIEW_LIVE_MEMORY
                                    : MM_PREVIEW_LIVE_CREATE;
            goto done;
        }
        if (!add(&added, &actor))
        {
            s->actor_release(s->context, actor);
            result = MM_PREVIEW_LIVE_MEMORY;
            goto done;
        }
    }
    if (desired.count > (MMU32)-1 - p->original_actors || !reserve(&p->actors, p->original_actors + desired.count))
    {
        result = MM_PREVIEW_LIVE_MEMORY;
        goto done;
    }
    release_prefix(&p->actors, p->original_actors + kept, s);
    if (added.count)
        memcpy((void **)data(&p->actors) + p->actors.count, data(&added), added.count * sizeof(void *));
    p->actors.count += added.count;
    added.count = 0;
    p->status.reported_actors = p->actors.count;
    publish(p, s);
done:
    release_prefix(&added, 0, s);
    mm_storage_dispose(&added.storage);
    mm_storage_dispose(&desired.storage);
    return result;
}
int mm_preview_live_definitions(MMPreviewLive *p, const MMPreviewLiveDefinitions *d, const MMPreviewLiveServices *s)
{
    MMPreviewLiveArray scenes, props;
    MMPreviewLiveScene scene;
    MMPreviewLiveProp prop;
    MMU32 i;
    int result = MM_PREVIEW_LIVE_MEMORY;
    array_init(&scenes, sizeof(scene), &p->scenes.storage.allocator);
    array_init(&props, sizeof(prop), &p->props.storage.allocator);
    if (!copy(&scenes, &p->scenes) || !copy(&props, &p->props))
        goto done;
    if (!reserve(&p->scenes, d->scene_count))
        goto done;
    for (i = 0; i < d->scene_count; ++i)
    {
        d->scene(d->context, i, &scene);
        memcpy((MMPreviewLiveScene *)data(&p->scenes) + i, &scene, sizeof(scene));
    }
    p->scenes.count = d->scene_count;
    if (!reserve(&p->props, d->prop_count))
        goto done;
    for (i = 0; i < d->prop_count; ++i)
    {
        d->prop(d->context, i, &prop);
        memcpy((MMPreviewLiveProp *)data(&p->props) + i, &prop, sizeof(prop));
    }
    p->props.count = d->prop_count;
    result = MM_PREVIEW_LIVE_OK;
    if (p->virtual_scene && !mm_preview_live_scene(p, p->status.asset_number))
    {
        mm_preview_live_clear(p, s);
        s->clear_asset(s->context);
    }
    else if (p->status.ready && p->status.scene)
    {
        result = mm_preview_live_sync(p, s);
        if (result == MM_PREVIEW_LIVE_CREATE)
        {
            swap(&p->scenes, &scenes);
            swap(&p->props, &props);
        }
    }
    publish(p, s);
done:
    mm_storage_dispose(&props.storage);
    mm_storage_dispose(&scenes.storage);
    return result;
}
static void read_camera_change(void *context, void *group, MMI32 index, MMI32 *frame, int *kind)
{
    const MMPreviewLiveCamera *changes = (const MMPreviewLiveCamera *)group;
    (void)context;
    *frame = changes[index].frame;
    *kind = MM_SCENE_CHANGE_CAMERA;
}
static MMMovieEventView camera_view(MMPreviewLiveArray *array)
{
    MMMovieEventView cameras;
    cameras.context = array;
    cameras.group = data(array);
    cameras.count = (MMI32)array->count;
    cameras.read = read_camera_change;
    return cameras;
}
static MMI32 camera_count(void *context)
{
    return (MMI32)((const MMPreviewLiveArray *)context)->count;
}
static void camera_event(void *context, MMI32 index, MMI32 *frame, int *kind)
{
    read_camera_change(NULL, data((const MMPreviewLiveArray *)context), index, frame, kind);
}
static void move_camera(void *context, void *group, MMI32 i, MMI32 frame)
{
    MMArray list = view((MMPreviewLiveArray *)context);
    ((MMPreviewLiveCamera *)group)[i].frame = frame;
    mm_array_move(&list, (MMU32)i, 0);
}
static void move_opening_camera(MMPreviewLiveArray *cameras, MMI32 first, MMI32 target)
{
    MMMovieEventView view;
    if (target == first)
        return;
    view = camera_view(cameras);
    mm_scene_move_opening_cameras(first, target, &view, move_camera);
}
int mm_preview_live_range(MMPreviewLive *p, MMI32 first, MMI32 last)
{
    if (!p->status.ready || !p->status.scene ||
        !mm_scene_range_contains(p->original_first, p->original_last, first, last))
        return MM_PREVIEW_LIVE_RANGE;
    move_opening_camera(&p->cameras, p->status.first, first);
    p->status.first = first;
    p->status.last = last;
    return MM_PREVIEW_LIVE_OK;
}
static void sort_cameras(MMPreviewLiveArray *cameras)
{
    MMPreviewLiveArray scratch;
    MMPreviewLiveCamera *a = (MMPreviewLiveCamera *)data(cameras), *b, value;
    MMU32 n = cameras->count, width, start, mid, end, i, j, k;
    if (n < 2)
        return;
    array_init(&scratch, sizeof(value), &cameras->storage.allocator);
    if (!reserve(&scratch, n))
    {
        for (i = 1; i < n; ++i)
        {
            value = a[i];
            j = i;
            while (j && value.frame < a[j - 1].frame)
            {
                a[j] = a[j - 1];
                --j;
            }
            a[j] = value;
        }
    }
    else
    {
        b = (MMPreviewLiveCamera *)data(&scratch);
        for (width = 1; width < n; width *= 2)
        {
            for (start = 0; start < n; start = end)
            {
                mid = start + width;
                if (mid > n)
                    mid = n;
                end = mid + width;
                if (end > n)
                    end = n;
                i = start;
                j = mid;
                for (k = start; k < end; ++k)
                    if (i < mid && (j == end || a[i].frame <= a[j].frame))
                        b[k] = a[i++];
                    else
                        b[k] = a[j++];
            }
            memcpy(a, b, n * sizeof(*a));
        }
    }
    mm_storage_dispose(&scratch.storage);
}
static void erase_camera(void *v, MMI32 index)
{
    erase((MMPreviewLiveArray *)v, (MMU32)index);
}
static int insert_camera(void *v, MMI32 index, MMI32 frame, MMU32 camera)
{
    MMPreviewLiveArray *a = (MMPreviewLiveArray *)v;
    MMArray list = view(a);
    MMPreviewLiveCamera value;
    int status;
    value.frame = frame;
    value.camera = camera;
    a->storage.min_grow[0] = 8 * a->width;
    status = mm_array_insert(&list, (MMU32)index, &value, 1);
    a->count = list.count;
    return status == MM_STORAGE_OK;
}

typedef struct PreviewRangeRecovery
{
    MMPreviewLive *live;
    MMPreviewLiveArray *previous_cameras;
    const MMPreviewLiveServices *services;
    void *context;
    void (*rollback)(void *);
    MMU32 previous_camera;
    int bounds_changed, camera_failed;
} PreviewRangeRecovery;

static MMMovieRangeRestore restore_preview_range(const void *context, const MMMovieRangeEdit *before)
{
    const PreviewRangeRecovery *recover = context;
    MMPreviewLive *p = recover->live;
    swap(recover->previous_cameras, &p->cameras);
    p->status.first = before->first;
    p->status.last = before->last;
    if (recover->rollback)
        recover->rollback(recover->context);
    return p->status.ready || recover->camera_failed || recover->bounds_changed
        ? MM_MOVIE_RANGE_RESTORE_SEEK : MM_MOVIE_RANGE_RESTORE_WITHOUT_SEEK;
}

static int replay_preview_range(const void *context, const MMMovieRangeEdit *before)
{
    const PreviewRangeRecovery *recover = context;
    MMPreviewLive *p = recover->live;
    MMPreviewLiveServices restore = *recover->services;
    restore.captions = NULL;
    p->status.ready = 1;
    /* A camera read can replace part of the view before failing. */
    if (p->status.background)
        p->status.current_camera = p->status.camera_count;
    return mm_preview_live_seek(p, before->frame, &restore) == MM_PREVIEW_LIVE_OK;
}

static void abandon_preview_range(const void *context)
{
    const PreviewRangeRecovery *recover = context;
    MMPreviewLive *p = recover->live;
    p->status.current_camera = recover->previous_camera;
    p->status.ready = 0;
    publish(p, recover->services);
}

int mm_preview_live_scene_edits_with_rollback(MMPreviewLive *p, MMI32 first, MMI32 last, MMI32 frame,
                                              const MMPreviewLiveCameraEdits *edits, const MMPreviewLiveServices *s,
                                              const MMPreviewLiveServices *recovery, void *context,
                                              void (*rollback)(void *))
{
    const MMU32 old_camera = p->status.current_camera;
    MMMovieRangeEdit before;
    MMPreviewLiveCamera edit;
    MMPreviewLiveArray candidate;
    MMSceneCameraEvents events = {NULL, camera_count, camera_event, erase_camera, insert_camera};
    MMU32 i;
    int result = MM_PREVIEW_LIVE_MEMORY;
    before.first = p->status.first;
    before.last = p->status.last;
    before.frame = p->status.frame;
    if (!p->status.ready || !p->status.scene)
        return MM_PREVIEW_LIVE_SCENE;
    if (!mm_scene_range_contains(p->original_first, p->original_last, first, last))
        return MM_PREVIEW_LIVE_RANGE;
    for (i = 0; i < edits->count; ++i)
    {
        edits->get(edits->context, i, &edit);
        if (edit.camera >= p->status.camera_count)
            return MM_PREVIEW_LIVE_CAMERA_INDEX;
    }
    array_init(&candidate, sizeof(edit), &p->cameras.storage.allocator);
    if (!copy(&candidate, &p->original_cameras))
        goto done;
    move_opening_camera(&candidate, p->original_first, first);
    events.context = &candidate;
    for (i = 0; i < edits->count; ++i)
    {
        edits->get(edits->context, i, &edit);
        if (!mm_scene_camera_replace(mm_scene_camera_frame(first, edit.frame), edit.camera, &events))
            goto done;
    }
    sort_cameras(&candidate);
    if (frame > last)
        frame = last;
    if (frame < first)
        frame = first;
    p->status.first = first;
    p->status.last = last;
    swap(&candidate, &p->cameras);
    result = mm_preview_live_seek(p, frame, s);
    if (result != MM_PREVIEW_LIVE_OK)
    {
        PreviewRangeRecovery view;
        MMMovieRangeRecoveryServices recover = {NULL, restore_preview_range, replay_preview_range,
                                                abandon_preview_range};
        view.live = p;
        view.previous_cameras = &candidate;
        view.services = recovery;
        view.context = context;
        view.rollback = rollback;
        view.previous_camera = old_camera;
        view.bounds_changed = first != before.first || last != before.last;
        view.camera_failed = result == MM_PREVIEW_LIVE_CAMERA;
        recover.context = &view;
        mm_movie_scene_recover_range(&before, &recover);
    }
done:
    mm_storage_dispose(&candidate.storage);
    return result;
}

int mm_preview_live_scene_edits(MMPreviewLive *p, MMI32 first, MMI32 last, MMI32 frame,
                                const MMPreviewLiveCameraEdits *edits, const MMPreviewLiveServices *s,
                                const MMPreviewLiveServices *recovery)
{
    return mm_preview_live_scene_edits_with_rollback(p, first, last, frame, edits, s, recovery, NULL, NULL);
}

int mm_preview_live_cameras(MMPreviewLive *p, const MMPreviewLiveCameraEdits *edits,
                            const MMPreviewLiveServices *s, const MMPreviewLiveServices *recovery)
{
    return mm_preview_live_scene_edits(p, p->status.first, p->status.last, p->status.frame, edits, s, recovery);
}
typedef struct PreviewSeek
{
    MMPreviewLive *live;
    const MMPreviewLiveServices *services;
    MMU32 initial_camera;
} PreviewSeek;

static int begin_seek(void *context, MMI32 frame)
{
    const PreviewSeek *seek = (const PreviewSeek *)context;
    const MMPreviewLive *p = seek->live;
    const MMPreviewLiveServices *s = seek->services;
    if (s->begin_seek)
        s->begin_seek(s->context);
    if (!p->status.ready || !p->status.timeline || frame < p->status.first || frame > p->status.last)
        return MM_PREVIEW_LIVE_FRAME;
    return MM_PREVIEW_LIVE_OK;
}

static MMU32 seek_actor_count(void *context)
{
    return ((const PreviewSeek *)context)->live->actors.count;
}

static int seek_actor(void *context, MMU32 ordinal, MMI32 frame)
{
    const PreviewSeek *seek = (const PreviewSeek *)context;
    MMPreviewLive *p = seek->live;
    const MMPreviewLiveServices *s = seek->services;
    int effect = s->actor_seek(s->context, mm_preview_live_actor(p, ordinal), frame);
    if (effect > 0 && s->healthy && !s->healthy(s->context))
        effect = 0;
    if (effect <= 0)
    {
        if (effect != -2)
            p->status.ready = 0;
        publish(p, s);
        return effect == -2   ? MM_PREVIEW_LIVE_EXCEPTION
               : effect == -1 ? MM_PREVIEW_LIVE_SEEK_MEMORY
                              : MM_PREVIEW_LIVE_SEEK;
    }
    return MM_PREVIEW_LIVE_OK;
}

static int finish_seek(void *context, MMI32 frame)
{
    const PreviewSeek *seek = (const PreviewSeek *)context;
    MMPreviewLive *p = seek->live;
    const MMPreviewLiveServices *s = seek->services;
    MMU32 camera = seek->initial_camera;
    MMMovieEventView view;
    MMI32 selected;
    int effect;
    if (p->status.background)
    {
        view = camera_view(&p->cameras);
        selected = mm_movie_view_last_event(&view, MM_SCENE_CHANGE_CAMERA, frame, 1, NULL);
        if (selected >= 0)
            camera = ((const MMPreviewLiveCamera *)view.group)[selected].camera;
        effect = s->camera(s->context, camera);
        if (effect <= 0)
        {
            if (effect == -1)
                p->status.ready = 0;
            publish(p, s);
            return effect == -2   ? MM_PREVIEW_LIVE_EXCEPTION
                   : effect == -1 ? MM_PREVIEW_LIVE_SEEK_MEMORY
                   : effect == MM_PREVIEW_CAMERA_EFFECT_INVALID ? MM_PREVIEW_LIVE_CAMERA_INDEX
                                  : MM_PREVIEW_LIVE_CAMERA;
        }
        p->status.current_camera = camera;
    }
    return MM_PREVIEW_LIVE_OK;
}

static void published_seek(void *context)
{
    const PreviewSeek *seek = (const PreviewSeek *)context;
    const MMPreviewLiveServices *s = seek->services;
    MMPreviewLive *p = seek->live;
    publish(p, s);
    mm_preview_live_refresh_geometry(p);
    if (s->stats)
        s->stats(s->context);
}

static void observe_captions(void *context, MMI32 frame)
{
    const PreviewSeek *seek = context;
    mm_caption_presentation_observe(seek->services->captions, frame);
}

int mm_preview_live_seek(MMPreviewLive *p, MMI32 frame, const MMPreviewLiveServices *s)
{
    PreviewSeek seek;
    MMMovieFrameServices services = {0};
    seek.live = p;
    seek.services = s;
    seek.initial_camera = p->initial_camera;
    services.context = &seek;
    services.begin = begin_seek;
    services.actor_count = seek_actor_count;
    services.seek_actor = seek_actor;
    services.finish = finish_seek;
    services.position = &p->status.frame;
    services.published = published_seek;
    if (s->captions)
        services.observe_captions = observe_captions;
    return mm_movie_session_seek_live(s->movie, &p->publication, frame, &services);
}
