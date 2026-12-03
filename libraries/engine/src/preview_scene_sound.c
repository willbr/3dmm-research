#include "mm/preview_scene_sound.h"
#include "mm/collections.h"

static int append(MMCollectionStorage *storage, MMU32 width, MMU32 *count, const void *row)
{
    MMArray array = {0};
    array.storage = storage;
    array.width = width;
    array.count = *count;
    array.free_count = -1;
    storage->min_grow[0] = storage->buffers[0].capacity ? storage->buffers[0].capacity : 8 * width;
    if (mm_array_insert(&array, array.count, row, 1) != MM_STORAGE_OK)
        return -1;
    *count = array.count;
    return 1;
}

int mm_preview_scene_sound_init(MMPreviewSceneSound *scene, const MMStorageAllocator *allocator)
{
    scene->cue_count = scene->pause_count = scene->actor_count = 0;
    scene->transition = 0;
    return mm_storage_init(&scene->cues, allocator) == MM_STORAGE_OK &&
           mm_storage_init(&scene->pauses, allocator) == MM_STORAGE_OK &&
           mm_storage_init(&scene->actors, allocator) == MM_STORAGE_OK;
}

void mm_preview_scene_sound_clear(MMPreviewSceneSound *scene)
{
    mm_storage_dispose(&scene->cues);
    mm_storage_dispose(&scene->pauses);
    mm_storage_dispose(&scene->actors);
    scene->cue_count = scene->pause_count = scene->actor_count = 0;
    scene->transition = 0;
}

int mm_preview_scene_sound_cue(MMPreviewSceneSound *scene, const MMPreviewCue *cue)
{
    return append(&scene->cues, sizeof(*cue), &scene->cue_count, cue);
}

int mm_preview_scene_sound_pause(MMPreviewSceneSound *scene, MMI32 frame, MMI32 kind, MMI32 milliseconds)
{
    MMPreviewScenePause pause;
    pause.frame = frame;
    pause.kind = kind;
    pause.milliseconds = milliseconds;
    return append(&scene->pauses, sizeof(pause), &scene->pause_count, &pause);
}

const MMPreviewScenePause *mm_preview_scene_sound_pauses(const MMPreviewSceneSound *scene)
{
    return (const MMPreviewScenePause *)scene->pauses.buffers[0].data;
}

const MMPreviewCue *mm_preview_scene_sound_cues(const MMPreviewSceneSound *scene)
{
    return (const MMPreviewCue *)scene->cues.buffers[0].data;
}

static void order_read(void *p, MMU32 index, MMPreviewCue *out)
{
    *out = ((const MMPreviewCue *)p)[index];
}

static void order_write(void *p, MMU32 index, const MMPreviewCue *cue)
{
    ((MMPreviewCue *)p)[index] = *cue;
}

void mm_preview_scene_sound_order_cues(MMPreviewSceneSound *scene, MMU32 type, MMU32 number)
{
    MMPreviewCueOrder order = {NULL, 0, NULL, order_read, order_write};
    order.context = scene->cues.buffers[0].data;
    order.count = scene->cue_count;
    mm_preview_cues_sort(type, number, &order);
}

typedef struct FrameEntry
{
    MMPreviewSceneSound *scene;
    const MMPreviewSceneSoundServices *services;
} FrameEntry;

static int append_actor(void *p, const MMPreviewCue *cue)
{
    MMPreviewSceneSound *scene = p;
    return append(&scene->actors, sizeof(*cue), &scene->actor_count, cue);
}

static int collect_actors(void *p, size_t *count)
{
    FrameEntry *entry = p;
    const MMPreviewSceneSoundServices *services = entry->services;
    if (services->play && services->actors && !services->actors(services->context, entry->scene, append_actor))
        return 0;
    *count = entry->scene->actor_count;
    return 1;
}

static const MMPreviewCue *cue_at(const FrameEntry *entry, int actor, size_t row)
{
    const MMCollectionStorage *storage = actor ? &entry->scene->actors : &entry->scene->cues;
    return (const MMPreviewCue *)storage->buffers[0].data + row;
}

static void read_cue(void *p, int actor, size_t row, MMFrameSoundCue *out)
{
    const MMPreviewCue *cue = cue_at(p, actor, row);
    out->frame = cue->frame;
    out->style = cue->style;
    out->actor = cue->actor;
    out->queued = cue->queue;
    out->motion = cue->motion;
}

static int play_cue(void *p, int actor, size_t row, MMAudioCounter offset)
{
    const FrameEntry *entry = p;
    const MMPreviewSceneSoundServices *services = entry->services;
    return services->play(services->context, cue_at(entry, actor, row), offset);
}

static void read_pause(void *p, size_t row, MMI32 *frame, MMPolledFrameWait *out)
{
    const FrameEntry *entry = p;
    const MMPreviewScenePause *pause = mm_preview_scene_sound_pauses(entry->scene) + row;
    *frame = pause->frame;
    out->kind = pause->kind;
    out->milliseconds = pause->milliseconds;
}

int mm_preview_scene_sound_enter(MMPreviewSceneSound *scene, MMI32 frame, int restore_music, double fps,
                                const MMPreviewSceneSoundServices *services, MMPolledFrameWait *wait)
{
    FrameEntry entry;
    MMFrameSoundServices reader;
    int status;
    entry.scene = scene;
    entry.services = services;
    reader.context = &entry;
    reader.scene_count = services->play ? scene->cue_count : 0;
    reader.pause_count = scene->pause_count;
    reader.actor_cues = collect_actors;
    reader.cue = read_cue;
    reader.play = play_cue;
    reader.pause = read_pause;
    status = mm_frame_sound_enter(frame, restore_music, fps, &reader, wait);
    scene->actor_count = 0;
    return status;
}
