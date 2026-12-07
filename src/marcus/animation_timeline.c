#include "animation_timeline.h"
#include "mm/preview_timeline.h"
#include <stdlib.h>
#include <string.h>

typedef struct AnimationEntry
{
    int object, status;
    MMPreviewFrameTimeline *timeline;
    char *message;
} AnimationEntry;

void marcus_animation_cache_init(MarcusAnimationCache *cache)
{
    cache->count = 0;
    mm_storage_init(&cache->storage, NULL);
}

void marcus_animation_cache_clear(MarcusAnimationCache *cache)
{
    const AnimationEntry *entries = (const AnimationEntry *)cache->storage.buffers[0].data;
    MMU32 i;
    for (i = 0; i < cache->count; ++i)
    {
        mm_preview_frame_timeline_dispose(entries[i].timeline);
        free(entries[i].message);
    }
    cache->count = 0;
}

void marcus_animation_cache_dispose(MarcusAnimationCache *cache)
{
    marcus_animation_cache_clear(cache);
    mm_storage_dispose(&cache->storage);
}

static MMU32 animation_lower(const AnimationEntry *entries, MMU32 count, int object)
{
    MMU32 first = 0, last = count, middle;
    while (first < last)
    {
        middle = first + (last - first) / 2;
        if (entries[middle].object < object)
            first = middle + 1;
        else
            last = middle;
    }
    return first;
}

int marcus_animation_cache_get(MarcusAnimationCache *cache, int object, void *context, MarcusAnimationRead *read,
                               const MMPreviewFrameTimeline **out, const char **message)
{
    const AnimationEntry *entries = (const AnimationEntry *)cache->storage.buffers[0].data;
    const MMU32 index = animation_lower(entries, cache->count, object);
    AnimationEntry entry = {0};
    MMArray rows = {0};
    MarcusAnimationError failure = {{0}};
    size_t bytes;
    if (index < cache->count && entries[index].object == object)
    {
        *out = entries[index].timeline;
        *message = entries[index].message;
        return entries[index].status;
    }
    entry.object = object;
    entry.status = read(context, object, &entry.timeline, &failure);
    if (entry.status == MM_PREVIEW_FRAME_TIMELINE_TEXT || entry.status == MARCUS_ANIMATION_CACHE_MEMORY)
    {
        mm_preview_frame_timeline_dispose(entry.timeline);
        return entry.status;
    }
    if (entry.status <= 0 && failure.message[0])
    {
        bytes = strlen(failure.message) + 1;
        entry.message = malloc(bytes);
        if (!entry.message)
            return MARCUS_ANIMATION_CACHE_MEMORY;
        memcpy(entry.message, failure.message, bytes);
    }
    rows.storage = &cache->storage;
    rows.width = sizeof(entry);
    rows.count = cache->count;
    rows.free_count = -1;
    cache->storage.min_grow[0] = cache->storage.buffers[0].capacity / 2;
    if (mm_array_insert(&rows, index, &entry, 1) != MM_STORAGE_OK)
    {
        mm_preview_frame_timeline_dispose(entry.timeline);
        free(entry.message);
        return MARCUS_ANIMATION_CACHE_MEMORY;
    }
    cache->count = rows.count;
    *out = entry.timeline;
    *message = entry.message;
    return entry.status;
}

static void copy_label(char *out, size_t capacity, const char *name, size_t bytes)
{
    size_t count = bytes < capacity ? bytes : capacity - 1;
    while (count && count < bytes && ((unsigned char)name[count] & 0xc0) == 0x80)
        --count;
    memcpy(out, name, count);
    out[count] = '\0';
}

static double frame(MMWide value)
{
    return (double)value.high * 4294967296.0 + value.low;
}

void marcus_animation_rows_info(const MMPreviewFrameTimeline *timeline, MarcusAnimationInfo *info)
{
    info->span_count = (int)mm_preview_frame_timeline_spans(timeline);
    info->event_count = (int)mm_preview_frame_timeline_markers(timeline);
}

int marcus_animation_rows_span(const MMPreviewFrameTimeline *timeline, int index, MarcusActionSpan *out)
{
    MMPreviewFrameSpanRow row;
    if (index < 0 || !mm_preview_frame_timeline_span(timeline, (MMU32)index, &row))
        return 0;
    out->first_frame = frame(row.span.first);
    out->end_frame = frame(row.span.end);
    out->action = row.span.action;
    out->frozen = row.span.frozen;
    copy_label(out->name, sizeof(out->name), row.name, row.name_bytes);
    return 1;
}

int marcus_animation_rows_event(const MMPreviewFrameTimeline *timeline, int index, MarcusAnimationEvent *out)
{
    MMPreviewFrameMarkerRow row;
    if (index < 0 || !mm_preview_frame_timeline_marker(timeline, (MMU32)index, &row))
        return 0;
    out->frame = row.frame;
    out->kind = row.kind;
    copy_label(out->name, sizeof(out->name), row.name, row.name_bytes);
    copy_label(out->detail, sizeof(out->detail), row.detail, strlen(row.detail));
    return 1;
}
