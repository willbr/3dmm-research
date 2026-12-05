/* Kidspace video resource loading converted from Kauai kidspace.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/kidspace_video.h"
#include "mm/resource_cache.h"
#include "mm/string_wire.h"

typedef struct VideoResource
{
    const MMStringWire *filename;
    int windowed;
} VideoResource;

static int read_video(void *context, const MMReadStream *stream)
{
    VideoResource *record = (VideoResource *)context;
    unsigned char wire[1 + 2 + (MM_STRING_MAX + 2) * 2];
    MMMemoryStream memory;
    if (stream->length < 2 || stream->length > sizeof(wire) ||
        !mm_read_exact(stream, 0, wire, stream->length) || !mm_memory_stream_init(&memory, wire, stream->length))
        return MM_KIDSPACE_VIDEO_UNAVAILABLE;
    if (!mm_string_wire_read(record->filename, &memory.stream, 1, NULL))
        return MM_KIDSPACE_VIDEO_BAD_NAME;
    record->windowed = wire[0] != 0;
    return MM_KIDSPACE_VIDEO_READY;
}

enum MMKidspaceVideoStatus mm_kidspace_video_load(MMResourceCache *cache, MMU32 type, MMU32 number,
                                                const MMStringWire *filename, const MMKidspaceVideoServices *s,
                                                MMKidspaceVideo *video)
{
    VideoResource record;
    MMKidspaceVideo next = {0};
    int read;
    record.filename = filename;
    if (mm_resource_cache_visit_payload(cache, type, number, NULL, NULL, read_video, &record, &read) != MM_CHUNK_OK)
        return MM_KIDSPACE_VIDEO_UNAVAILABLE;
    if (read != MM_KIDSPACE_VIDEO_READY)
        return (enum MMKidspaceVideoStatus)read;
    if (s->find_file(s->context) <= 0)
        return MM_KIDSPACE_VIDEO_UNAVAILABLE;
    next.windowed = record.windowed;
    next.player = s->open(s->context, next.windowed);
    if (!next.player)
        return MM_KIDSPACE_VIDEO_UNAVAILABLE;
    if (s->size(s->context, next.player, &next.width, &next.height) <= 0)
    {
        s->release(s->context, next.player);
        return MM_KIDSPACE_VIDEO_UNAVAILABLE;
    }
    *video = next;
    return MM_KIDSPACE_VIDEO_READY;
}
