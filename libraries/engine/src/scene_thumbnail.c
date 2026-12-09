/* Scene thumbnails/dirty propagation converted from engine/scene.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/scene_thumbnail.h"
#include "mm/indexed_display.h"
#include "mm/movie_data.h"
#include <stdlib.h>
#include <string.h>

int mm_scene_thumbnail_link(const MMChunkAccess *access, MMU32 scene, MMU32 *number)
{
    return mm_chunk_link_number(access, MM_SCENE_CHUNK, scene, 0, MM_SCENE_THUMBNAIL_TYPE, number);
}

int mm_movie_first_scene_thumbnail(const MMChunkAccess *access, MMU32 *number)
{
    MMChunkEntry movie;
    MMChunkChild scene;
    MMU32 position;
    int status = mm_chunk_type_at(access, MM_MOVIE_CHUNK, 0, &movie, &position);
    if (status == MM_CHUNK_OK)
        status = mm_chunk_child_exact(access, position, 0, MM_SCENE_CHUNK, &scene);
    if (status == MM_CHUNK_OK)
        status = mm_scene_thumbnail_link(access, scene.number, number);
    return status;
}

typedef struct ThumbnailPaletteRead
{
    unsigned char *palette;
    int poster, accepted;
} ThumbnailPaletteRead;

static int receive_palette(void *context, const MMReadStream *stream)
{
    ThumbnailPaletteRead *read = context;
    MMCollectionHeader header;
    read->accepted = !read->poster || (stream->length <= 8192 &&
        mm_collection_header_read(stream, MM_COLLECTION_ARRAY, 0, &header) == MM_STORAGE_OK);
    return read->accepted && mm_palette_read_256(stream, read->palette);
}

static int read_thumbnail_palette(MMArchiveReader *reader, int poster, unsigned char palette[1024])
{
    static const MMU32 numbers[] = {0x20001UL, 0};
    const MMMovieSessionGraph graph = mm_archive_reader_graph(reader);
    ThumbnailPaletteRead read;
    MMU32 i, count = poster ? 2 : 1;
    int decoded;
    read.palette = palette;
    read.poster = poster;
    for (i = 0; i < count; ++i)
    {
        if (mm_movie_graph_chunk_payload(&graph, 0x474c4352UL, numbers[i], receive_palette, &read, &decoded) ==
                MM_CHUNK_OK && read.accepted)
            return decoded;
    }
    return 0;
}

static int draw_thumbnail(const MMSceneThumbnailPreview *preview, const MMMaskedBitmap *bitmap, int poster)
{
    const int big = mm_masked_native_big_endian();
    MMMaskedRect bounds;
    unsigned char palette[1024];
    const unsigned char *colours, *colour;
    unsigned char *indices, *rgba;
    MMU32 width, height, rgba_bytes;
    size_t pixels, i;
    int result;
    mm_masked_bounds(bitmap, big, &bounds);
    width = (MMU32)bounds.right - (MMU32)bounds.left;
    height = (MMU32)bounds.bottom - (MMU32)bounds.top;
    result = MM_SCENE_THUMBNAIL_DIMENSIONS;
    if (!width || !height || width > 1024 || height > 1024)
        goto done;
    colours = poster ? NULL : preview->palette;
    if (preview->resources && read_thumbnail_palette(preview->resources, poster, palette))
        colours = palette;
    if (!colours)
    {
        result = MM_SCENE_THUMBNAIL_OK;
        goto done;
    }
    result = MM_SCENE_THUMBNAIL_MEMORY;
    rgba_bytes = width * height * 4;
    if ((size_t)rgba_bytes != rgba_bytes)
        goto done;
    pixels = (size_t)(width * height);
    indices = (unsigned char *)calloc(pixels, 1);
    if (!indices)
        goto done;
    rgba = preview->image(preview->context, width, height);
    if (rgba)
    {
        mm_masked_blit8(bitmap, big, indices, (MMI32)width, (MMI32)height, 0, 0, NULL, NULL);
        for (i = 0; i < pixels; ++i, rgba += 4)
        {
            colour = colours + 4 * (size_t)indices[i];
            rgba[0] = colour[2];
            rgba[1] = colour[1];
            rgba[2] = colour[0];
            rgba[3] = 255;
        }
        result = MM_SCENE_THUMBNAIL_OK;
    }
    free(indices);
done:
    return result;
}

typedef struct ArchiveThumbnailRead
{
    MMMaskedOwner *bitmap;
    int poster, status;
} ArchiveThumbnailRead;

static int receive_thumbnail(void *context, const MMReadStream *stream)
{
    ArchiveThumbnailRead *read = context;
    if (read->poster && stream->length > 1024UL * 1024UL)
        read->status = MM_SCENE_THUMBNAIL_READ;
    else
        read->bitmap = mm_masked_owner_read_stream(stream, NULL);
    return MM_MOVIE_OK;
}

static int thumbnail_chunk(MMU32 number, const MMSceneThumbnailPreview *preview, int poster)
{
    const MMMovieSessionGraph graph = mm_archive_reader_graph(preview->archive);
    MMChunkAccess access;
    MMChunkEntry chunk;
    ArchiveThumbnailRead read;
    MMU32 position;
    int status;
    graph.access(graph.context, &access);
    if (mm_chunk_find(&access, MM_SCENE_THUMBNAIL_TYPE, number, &position) != MM_CHUNK_OK ||
        mm_chunk_at(&access, position, &chunk) != MM_CHUNK_OK || (!poster && chunk.bytes > 1024UL * 1024UL))
        return MM_SCENE_THUMBNAIL_READ;
    read.bitmap = NULL;
    read.poster = poster;
    read.status = MM_SCENE_THUMBNAIL_DECODE;
    status = graph.payload(graph.context, &chunk, receive_thumbnail, &read);
    if (status == MM_MOVIE_ASSET_NOT_FOUND)
        read.status = MM_SCENE_THUMBNAIL_READ;
    else if (status == MM_MOVIE_OK && read.bitmap)
        read.status = draw_thumbnail(preview, mm_masked_owner_bitmap(read.bitmap), poster);
    mm_masked_owner_release(read.bitmap);
    return read.status;
}

int mm_scene_thumbnail_preview(MMU32 scene, const MMSceneThumbnailPreview *preview)
{
    const MMChunkAccess access = mm_archive_reader_access(preview->archive);
    MMU32 number;
    return mm_scene_thumbnail_link(&access, scene, &number) == MM_CHUNK_OK ?
               thumbnail_chunk(number, preview, 0) : MM_SCENE_THUMBNAIL_OK;
}

int mm_scene_thumbnail_poster(MMU32 number, const MMSceneThumbnailPreview *preview)
{
    return thumbnail_chunk(number, preview, 1);
}

void mm_scene_mark_dirty(const MMSceneOwner *owner, int dirty, const MMSceneDirtyServices *s)
{
    if (dirty && owner->movie)
        s->mark(s->context, owner->movie);
}
static void select_for_view(void *view, void *actor, void *text, const MMSceneThumbnailServices *s)
{
    if (s->text_mode(s->context, view))
        mm_scene_select_text(text, &s->selection);
    else
        mm_scene_select_actor(actor, &s->selection);
}
static int seek_frame(const MMSceneThumbnailServices *s, MMI32 frame)
{
    MMSceneRuntimeServices runtime;
    s->bind_runtime(s->context, &runtime);
    return mm_scene_goto(frame, &runtime);
}

void mm_scene_update_thumbnail(const MMSceneThumbnailServices *s)
{
    MMMaskedRect full = {0, 0, 0, 0},
                      thumb = {0, 0, MM_SCENE_THUMBNAIL_WIDTH, MM_SCENE_THUMBNAIL_HEIGHT};
    MMSceneOwner *owner = s->owner;
    const MMSceneState *data = &owner->data;
    MMSceneRuntime *runtime = &owner->runtime;
    void *actor = owner->selected_actor, *text = owner->selected_text;
    MMI32 time, frame, stride;
    MMU32 disabled;
    void *view, *source, *target, *pixels, *bitmap;
    time = s->sound_time(s->context);
    s->mute(s->context);
    view = s->view(s->context);
    if (!owner->background || !view || !s->dirty(s->context))
        goto resume;
    s->dimensions(s->context, &full.right, &full.bottom);
    source = s->new_port(s->context, &full);
    if (!source)
        goto resume;
    target = s->new_port(s->context, &thumb);
    if (!target)
    {
        s->release_port(s->context, source);
        goto resume;
    }
    s->palette(s->context, target);
    disabled = runtime->disabled;
    runtime->disabled |= MM_SCENE_EFFECT_PAUSES | MM_SCENE_EFFECT_SOUNDS;
    frame = data->currentFrame;
    if (data->currentFrame != data->firstFrame && !seek_frame(s, data->firstFrame))
    {
        s->release_port(s->context, source);
        s->release_port(s->context, target);
        runtime->disabled = disabled;
        goto resume;
    }
    select_for_view(view, NULL, NULL, s);
    s->draw(s->context, view, source, &full);
    select_for_view(view, actor, text, s);
    s->copy(s->copy_context, source, target, &full, &thumb);
    mm_scene_owner_drop(owner, MM_SCENE_THUMBNAIL, &s->owners);
    stride = s->row_bytes(s->context, target);
    pixels = s->lock(s->context, target);
    bitmap = s->bitmap(s->context, pixels, stride, &thumb, MM_SCENE_THUMBNAIL_TRANSPARENT);
    owner->owned[MM_SCENE_THUMBNAIL] = bitmap;
    s->unlock(s->context, target);
    s->release_port(s->context, source);
    s->release_port(s->context, target);
    if (frame > data->firstFrame && frame <= data->lastFrame)
        seek_frame(s, frame);
    runtime->disabled = disabled;
    s->end_copy(s->copy_context);
resume:
    s->resume(s->context, time);
}
void *mm_scene_thumbnail(const MMSceneThumbnailServices *s)
{
    mm_scene_update_thumbnail(s);
    return s->owner->owned[MM_SCENE_THUMBNAIL];
}
