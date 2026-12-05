/* Kidspace video resource loading converted from Kauai kidspace.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/kidspace_video.h"
#include "mm/resource_cache.h"
#include "mm/string_wire.h"
#include "mm/wide.h"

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

int mm_kidspace_video_resize(MMKidspaceVideo *video, MMI32 width, MMI32 height,
                             const MMKidspaceVideoPlaybackServices *s, void *context)
{
    MMI32 natural_width, natural_height;
    int status = s->size(context, video->player, &natural_width, &natural_height);
    if (status <= 0)
        return status;
    video->width = width ? width : natural_width;
    video->height = height ? height : natural_height;
    return 1;
}

void mm_kidspace_video_bounds(const MMKidspaceVideo *video, MMPixelRect *out)
{
    out->left = out->top = 0;
    out->right = video->width;
    out->bottom = video->height;
}

int mm_kidspace_video_hit(const MMKidspaceVideo *video, MMI32 x, MMI32 y)
{
    return x >= 0 && y >= 0 && x < video->width && y < video->height;
}

int mm_kidspace_video_playing(const MMKidspaceVideo *video, const MMKidspaceVideoPlaybackServices *s, void *context)
{
    return video->suspend_depth > 0 && video->play_on_resume ? 1 : s->playing(context, video->player);
}

int mm_kidspace_video_play(const MMKidspaceVideo *video, const MMKidspaceVideoPlaybackServices *s, void *context)
{
    MMPixelRect bounds = {0, 0, 0, 0};
    if (!video->windowed || video->suspend_depth <= 0)
        mm_kidspace_video_bounds(video, &bounds);
    return s->play(context, video->player, &bounds);
}

int mm_kidspace_video_suspend(MMKidspaceVideo *video, const MMKidspaceVideoPlaybackServices *s, void *context)
{
    MMI32 previous = video->suspend_depth;
    int status;
    video->suspend_depth = mm_signed_word((MMU32)previous + 1U);
    if (previous)
        return 1;
    status = s->playing(context, video->player);
    if (status < 0)
        return status;
    video->play_on_resume = status != 0;
    status = s->stop(context, video->player);
    if (status <= 0)
        return status;
    if (video->windowed)
    {
        const MMPixelRect hidden = {0, 0, 0, 0};
        return s->window(context, video->player, &hidden);
    }
    return 1;
}

int mm_kidspace_video_resume(MMKidspaceVideo *video, const MMKidspaceVideoPlaybackServices *s, void *context)
{
    int status;
    /* Modal traversal can resume a representation created after suspend. */
    video->suspend_depth = mm_signed_word((MMU32)video->suspend_depth - 1U);
    if (video->suspend_depth || !video->play_on_resume)
        return 1;
    status = mm_kidspace_video_play(video, s, context);
    if (status < 0)
        return status;
    video->play_on_resume = 0;
    return 1;
}

void mm_kidspace_video_dispose(MMKidspaceVideo *video, const MMKidspaceVideoPlaybackServices *s, void *context)
{
    if (video->player)
    {
        void *player = video->player;
        video->player = NULL;
        s->release(context, player);
    }
}
