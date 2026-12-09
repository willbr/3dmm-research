/* Scene state and persistence converted from engine scene_data.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/scene_data.h"
#include "mm/scene_track.h"
#include "mm/background_resource.h"
#include "mm/caption_edit.h"
#include "mm/chunk_storage.h"
#include "mm/collections.h"
#include "mm/movie_archive_edit.h"
#include "mm/movie_data.h"
#include "mm/movie_session.h"
#include "mm/movie_sound.h"
#include "mm/private_archive.h"
#include "mm/scene_edit.h"
#include "mm/scene_sound.h"
#include "mm/text_store.h"
#include "mm/wide.h"
#include "sound_archive_internal.h"
#include <stdlib.h>
#include <string.h>
static MMU32 word(const unsigned char *p, int big)
{
    return big ? ((MMU32)p[0] << 24) | ((MMU32)p[1] << 16) | ((MMU32)p[2] << 8) | p[3]
               : p[0] | ((MMU32)p[1] << 8) | ((MMU32)p[2] << 16) | ((MMU32)p[3] << 24);
}
static void put(unsigned char *p, MMU32 value, unsigned count, int big)
{
    unsigned i;
    for (i = 0; i < count; ++i)
        p[big ? count - 1 - i : i] = (unsigned char)(value >> (i * 8));
}
int mm_scene_init(MMSceneState *s, unsigned unit)
{
    if (!s || (unit != 1 && unit != 2))
        return 0;
    memset(s, 0, sizeof(*s));
    s->currentFrame = s->firstFrame = s->lastFrame = 1;
    mm_movie_title_init(&s->name, unit);
    return 1;
}
static int valid(MMI32 first, MMI32 last, MMI32 transition)
{
    return first != (-2147483647L - 1) && last >= first && transition >= -1 &&
           transition < MM_SCENE_TRANSITION_LIMIT;
}
int mm_scene_read_header_fields(const MMReadStream *stream, MMSceneHeader *out)
{
    unsigned char bytes[MM_SCENE_HEADER_BYTES];
    MMSceneHeader header;
    unsigned system;
    if (!stream || !out || stream->length != sizeof(bytes) || !mm_read_exact(stream, 0, bytes, sizeof(bytes)))
        return 0;
    header.big_endian = bytes[0] == 0 && bytes[1] == 1;
    if (!header.big_endian && !(bytes[0] == 1 && bytes[1] == 0))
        return 0;
    system = header.big_endian ? bytes[2] * 256U + bytes[3] : bytes[3] * 256U + bytes[2];
    header.system = system <= 32767U ? (int)system : -1 - (int)(65535U - system);
    header.last_frame = mm_signed_word(word(bytes + 4, header.big_endian));
    header.first_frame = mm_signed_word(word(bytes + 8, header.big_endian));
    header.transition = mm_signed_word(word(bytes + 12, header.big_endian));
    if (!valid(header.first_frame, header.last_frame, header.transition))
        return 0;
    *out = header;
    return 1;
}
int mm_scene_decode_header(const MMReadStream *stream, MMSceneState *s)
{
    MMSceneHeader header;
    MMSceneState loaded;
    if (!s || !mm_scene_read_header_fields(stream, &header) || !mm_scene_init(&loaded, s->name.unit))
        return 0;
    loaded.firstFrame = header.first_frame;
    loaded.lastFrame = header.last_frame;
    loaded.transition = header.transition;
    loaded.currentFrame = header.first_frame - 1;
    *s = loaded;
    return 1;
}
int mm_scene_encode_header(const MMSceneState *s, int system, int big, unsigned char bytes[16])
{
    if (!valid(s->firstFrame, s->lastFrame, s->transition))
        return 0;
    put(bytes, 1, 2, big);
    put(bytes + 2, (MMU32)system, 2, big);
    put(bytes + 4, (MMU32)s->lastFrame, 4, big);
    put(bytes + 8, (MMU32)s->firstFrame, 4, big);
    put(bytes + 12, (MMU32)s->transition, 4, big);
    return 1;
}
static int read_header(void *out, const MMReadStream *stream)
{
    return mm_scene_decode_header(stream, (MMSceneState *)out);
}
static int read_scene_file(const MMSceneIO *io, MMU32 number, MMReadReceiver receive, void *out)
{
    int result;
    return mm_chunk_read_payload(io->archive->payloads, io->context, MM_SCENE_CHUNK, number,
                                 receive, out, &result) == MM_CHUNK_OK && result;
}
static int read_scene_graph(const MMSceneIO *io, MMU32 number, MMReadReceiver receive, void *out)
{
    int result;
    return mm_movie_graph_chunk_payload(io->graph, MM_SCENE_CHUNK, number,
                                        receive, out, &result) == MM_CHUNK_OK && result;
}
MMSceneIO mm_scene_file_io(void *file, const MMArchiveWriter *archive, const MMChunkTitleIO *titles)
{
    MMSceneIO io;
    io.context = file;
    io.read = read_scene_file;
    io.archive = archive;
    io.titles = *titles;
    io.graph = NULL;
    return io;
}
MMSceneIO mm_scene_graph_io(void *file, const MMArchiveWriter *archive, const MMChunkTitleIO *titles,
                            const MMMovieSessionGraph *graph)
{
    MMSceneIO io = mm_scene_file_io(file, archive, titles);
    if (graph && graph->access && graph->payload)
    {
        io.graph = graph;
        io.read = read_scene_graph;
    }
    return io;
}
int mm_scene_read(MMSceneState *s, MMU32 number, const MMSceneIO *io)
{
    MMSceneState loaded;
    mm_scene_init(&loaded, s->name.unit);
    if (!io->read(io, number, read_header, &loaded))
        return 0;
    mm_chunk_title_read(&loaded.name, io->context, MM_SCENE_CHUNK, number, &io->titles);
    *s = loaded;
    return 1;
}
int mm_scene_write(const MMSceneState *s, MMU32 number, const MMSceneIO *io)
{
    const MMArchiveWriter *archive = io->archive;
    unsigned char bytes[MM_SCENE_HEADER_BYTES];
    return mm_scene_encode_header(s, archive->system, archive->big_endian, bytes) &&
           mm_chunk_put_bytes(&archive->edit, archive->payloads->files, MM_SCENE_CHUNK,
                              number, bytes, sizeof(bytes)) == MM_CHUNK_OK &&
           mm_chunk_set_flag(&archive->edit, MM_SCENE_CHUNK, number, MM_CHUNK_PACKED, 0) == MM_CHUNK_OK &&
           mm_chunk_title_write(&s->name, io->context, MM_SCENE_CHUNK, number, &io->titles);
}
int mm_scene_transition_read(MMU32 number, unsigned unit, MMI32 *out, const MMSceneIO *io)
{
    MMSceneState data;
    if (!mm_scene_init(&data, unit) || !mm_scene_read(&data, number, io))
        return 0;
    *out = data.transition;
    return 1;
}
int mm_scene_transition_write(MMU32 number, unsigned unit, MMI32 transition, const MMSceneIO *io)
{
    MMSceneState data;
    if (!mm_scene_init(&data, unit) || !mm_scene_read(&data, number, io))
        return 0;
    data.transition = transition;
    return mm_scene_write(&data, number, io);
}

int mm_scene_transition_read_cache(const MMResourceCache *cache, MMU32 number, unsigned unit, MMI32 *out,
                                   const MMChunkTitleIO *titles)
{
    struct MMChunkOwnerRead *reader = mm_resource_cache_reader(cache);
    const MMMovieSessionGraph graph = mm_movie_cache_graph(cache);
    MMArchiveWriter writer;
    MMSceneIO io;
    if (!reader)
        return 0;
    writer = mm_resource_cache_writer(cache);
    if (!writer.payloads)
        return 0;
    io = mm_scene_graph_io(reader, &writer, titles, &graph);
    return mm_scene_transition_read(number, unit, out, &io);
}

int mm_scene_transition_write_cache(const MMResourceCache *cache, MMU32 number, unsigned unit, MMI32 transition,
                                    const MMChunkTitleIO *titles)
{
    struct MMChunkOwnerRead *reader = mm_resource_cache_reader(cache);
    const MMMovieSessionGraph graph = mm_movie_cache_graph(cache);
    MMArchiveWriter writer;
    MMSceneIO io;
    if (!reader)
        return 0;
    writer = mm_resource_cache_writer(cache);
    if (!writer.payloads)
        return 0;
    io = mm_scene_graph_io(reader, &writer, titles, &graph);
    return mm_scene_transition_write(number, unit, transition, &io);
}
static int valid_event(MMI32 type, MMI32 bytes, int big, int start, const unsigned char *data)
{
    MMSceneSoundWire sound;
    switch (type)
    {
    case MM_SCENE_ADD_ACTOR:
    case MM_SCENE_ADD_TEXT:
        return start && bytes == 4;
    case MM_SCENE_SET_BACKGROUND:
        return start && bytes == 16;
    case MM_SCENE_CHANGE_CAMERA:
        return bytes == 4;
    case MM_SCENE_PAUSE:
        return !start && bytes == 8;
    case MM_SCENE_PLAY_SOUND:
        return !start && mm_scene_sound_wire(data, bytes, big, &sound) &&
               bytes == mm_scene_sound_wire_size(sound.header.ctagc);
    default:
        return 0;
    }
}
int mm_scene_valid_events(void *group, int big, int start, const MMSceneGroupServices *s)
{
    MMU32 i;
    MMI32 type, bytes;
    unsigned char fixed[8];
    const unsigned char *data;
    if (s->fixed_width(group) != 8)
        return 0;
    for (i = 0; i < s->count(group); ++i)
    {
        s->fixed(group, i, fixed);
        type = mm_signed_word(word(fixed + 4, big));
        bytes = s->size(group, i);
        data = type == MM_SCENE_PLAY_SOUND && !start && bytes >= 16
                   ? (const unsigned char *)s->data(group, i) : NULL;
        if (!valid_event(type, bytes, big, start, data))
            return 0;
    }
    return 1;
}
static int encode_group_header(int system, int big, MMU32 rows, MMU32 bytes, unsigned char *out)
{
    MMCollectionHeader header = {0};
    header.kind = MM_COLLECTION_GROUP;
    header.system = system;
    header.big_endian = big;
    header.width = MM_SCENE_EVENT_BYTES;
    header.count = rows;
    header.bytes = bytes;
    header.free_count = -1;
    return mm_collection_header_write(&header, out, MM_SCENE_EMPTY_GROUP_BYTES) == MM_STORAGE_OK;
}
int mm_scene_encode_empty_group(int system, int big, unsigned char out[MM_SCENE_EMPTY_GROUP_BYTES])
{
    return encode_group_header(system, big, 0, 0, out);
}
int mm_scene_encode_background_group(int system, int big, MMI32 frame, MMI32 source,
                                     MMU32 background, unsigned char out[MM_SCENE_BACKGROUND_GROUP_BYTES])
{
    enum { row_bytes = MM_SCENE_EVENT_BYTES + 16 };
    unsigned char *row;
    if (!encode_group_header(system, big, 1, row_bytes, out))
        return 0;
    row = out + MM_SCENE_EMPTY_GROUP_BYTES;
    put(row, (MMU32)frame, 4, big);
    put(row + 4, MM_SCENE_SET_BACKGROUND, 4, big);
    put(row + 8, (MMU32)source, 4, big);
    put(row + 12, 0, 4, big);
    put(row + 16, MM_BACKGROUND, 4, big);
    put(row + 20, background, 4, big);
    put(row + row_bytes, 0, 4, big);
    put(row + row_bytes + 4, row_bytes, 4, big);
    return 1;
}
static int edit_start_backgrounds(const MMReadStream *stream, MMI32 source, MMU32 background,
                                  int (*map)(void *, MMU32, MMU32 *), MMByteReceiver receive, void *context)
{
    MMCollectionHeader header;
    unsigned char *copy, *records, *tag, original[4];
    MMU32 index, offset, number, mapped;
    MMI32 bytes, type;
    int changed = 0, result = 0;
    if (mm_collection_header_read(stream, MM_COLLECTION_GROUP, 0, &header) != MM_STORAGE_OK ||
        header.width != MM_SCENE_EVENT_BYTES || (size_t)stream->length != stream->length)
        return 0;
    copy = (unsigned char *)malloc((size_t)stream->length);
    if (!copy)
        return 0;
    if (!mm_read_exact(stream, 0, copy, stream->length))
        goto done;
    records = copy + header.header_bytes;
    for (index = 0; index < header.count; ++index)
    {
        if (!mm_collection_group_row(&header, records, index, &offset, &bytes))
            goto done;
        type = mm_signed_word(word(records + offset + 4, header.big_endian));
        if (!valid_event(type, bytes, header.big_endian, 1, NULL))
            goto done;
        if (type != MM_SCENE_SET_BACKGROUND)
            continue;
        tag = records + offset + MM_SCENE_EVENT_BYTES;
        if (!map)
        {
            put(tag, (MMU32)source, 4, header.big_endian);
            put(tag + 4, 0, 4, header.big_endian);
            put(tag + 8, MM_BACKGROUND, 4, header.big_endian);
            put(tag + 12, background, 4, header.big_endian);
            changed = 1;
        }
        else if (!word(tag, header.big_endian) && word(tag + 8, header.big_endian) == MM_BACKGROUND)
        {
            /* Rows can share a location. Read the original number in that case too. */
            if (!mm_read_exact(stream, header.header_bytes + offset + MM_SCENE_EVENT_BYTES + 12,
                               original, sizeof(original)))
                goto done;
            number = word(original, header.big_endian);
            if (!map(context, number, &mapped))
                goto done;
            if (number != mapped)
            {
                put(tag + 12, mapped, 4, header.big_endian);
                changed = 1;
            }
        }
    }
    result = changed ? receive(context, copy, stream->length) : map != NULL;
done:
    free(copy);
    return result;
}
int mm_scene_retarget_start_background(const MMReadStream *stream, MMI32 source, MMU32 background,
                                        MMByteReceiver receive, void *context)
{
    return edit_start_backgrounds(stream, source, background, NULL, receive, context);
}
int mm_scene_rebind_start_backgrounds(const MMReadStream *stream, int (*map)(void *, MMU32, MMU32 *),
                                      MMByteReceiver receive, void *context)
{
    return edit_start_backgrounds(stream, 0, 0, map, receive, context);
}
int mm_scene_rebind_frame_sounds(const MMReadStream *stream, int (*map)(void *, MMU32, MMU32 *),
                                 MMByteReceiver receive, void *context)
{
    MMCollectionHeader header;
    unsigned char *copy, *records, *data;
    MMSceneSoundWire sound;
    MMTag tag;
    MMU32 index, offset, slot, number;
    MMI32 bytes, type, i;
    int changed = 0, result = 0;
    if (mm_collection_header_read(stream, MM_COLLECTION_GROUP, 0, &header) != MM_STORAGE_OK ||
        header.width != MM_SCENE_EVENT_BYTES || (size_t)stream->length != stream->length)
        return 0;
    copy = malloc((size_t)stream->length);
    if (!copy)
        return 0;
    if (!mm_read_exact(stream, 0, copy, stream->length))
        goto done;
    records = copy + header.header_bytes;
    for (index = 0; index < header.count; ++index)
    {
        if (!mm_collection_group_row(&header, records, index, &offset, &bytes))
            goto done;
        type = mm_signed_word(word(records + offset + 4, header.big_endian));
        data = records + offset + MM_SCENE_EVENT_BYTES;
        if (type != MM_SCENE_PLAY_SOUND)
            continue;
        if (!mm_scene_sound_wire(data, bytes, header.big_endian, &sound))
            goto done;
        for (i = 0; i < sound.header.ctagc; ++i)
        {
            mm_scene_sound_wire_tag(&sound, i, &slot, &tag);
            if (tag.sid)
                continue;
            number = tag.number;
            if (!map(context, slot, &number))
                goto done;
            if (number != tag.number)
            {
                put(data + MM_SCENE_SOUND_HEADER_BYTES + ((size_t)i + 1) * MM_SCENE_SOUND_WIRE_TAG_BYTES - 4,
                    number, 4, header.big_endian);
                changed = 1;
            }
        }
    }
    result = !changed || receive(context, copy, stream->length);
done:
    free(copy);
    return result;
}
int mm_scene_append_start_actor(const MMReadStream *stream, int system, MMI32 frame, MMU32 slot,
                                MMByteReceiver receive, void *context)
{
    enum { payload_bytes = 4, row_bytes = MM_SCENE_EVENT_BYTES + payload_bytes };
    MMCollectionHeader input, output;
    unsigned char *copy, *records, *row, *location;
    MMU32 total, index, offset;
    MMI32 bytes, type;
    int result, big;
    if (mm_collection_header_read(stream, MM_COLLECTION_GROUP, 0, &input) != MM_STORAGE_OK ||
        input.width != MM_SCENE_EVENT_BYTES)
        return MM_MOVIE_BAD_FILE;
    output = input;
    output.system = system;
    output.bytes += row_bytes;
    ++output.count;
    if (mm_collection_layout(&output) != MM_STORAGE_OK)
        return MM_MOVIE_BAD_FILE;
    total = output.header_bytes + output.first_bytes + output.second_bytes;
    if ((size_t)total != total)
        return MM_MOVIE_MEMORY;
    copy = (unsigned char *)malloc((size_t)total);
    if (!copy)
        return MM_MOVIE_MEMORY;
    records = copy + input.header_bytes;
    result = MM_MOVIE_BAD_FILE;
    if (!mm_read_exact(stream, input.header_bytes, records, input.first_bytes + input.second_bytes))
        goto done;
    big = input.big_endian;
    for (index = 0; index < input.count; ++index)
    {
        if (!mm_collection_group_row(&input, records, index, &offset, &bytes))
            goto done;
        type = mm_signed_word(word(records + offset + 4, big));
        if (!valid_event(type, bytes, big, 1, NULL))
            goto done;
    }
    if (mm_collection_header_write(&output, copy, output.header_bytes) != MM_STORAGE_OK)
        goto done;
    row = records + input.first_bytes;
    memmove(row + row_bytes, row, input.second_bytes);
    put(row, (MMU32)frame, 4, big);
    put(row + 4, MM_SCENE_ADD_ACTOR, 4, big);
    put(row + MM_SCENE_EVENT_BYTES, slot, payload_bytes, big);
    location = records + output.first_bytes + input.second_bytes;
    put(location, input.first_bytes, 4, big);
    put(location + 4, row_bytes, 4, big);
    result = receive(context, copy, total) ? MM_MOVIE_OK : MM_MOVIE_IO;
done:
    free(copy);
    return result;
}

#define THUMB_TYPE 0x5448554dUL

int mm_scene_archive_read_header(const MMMovieArchiveEditor *editor, MMU32 scene, MMSceneState *state)
{
    MMSceneState decoded;
    if (!mm_scene_init(&decoded, editor->text_unit) ||
        mm_movie_archive_visit_payload(editor, MM_SCENE_CHUNK, scene, read_header, &decoded) <= 0)
        return 0;
    *state = decoded;
    return 1;
}

static int write_editor_header(const MMMovieArchiveEditor *editor, MMU32 scene, const MMSceneState *state)
{
    unsigned char bytes[MM_SCENE_HEADER_BYTES];
    return mm_scene_encode_header(state, editor->system, editor->big_endian, bytes) &&
           editor->put(editor->context, MM_SCENE_CHUNK, scene, bytes, sizeof(bytes)) &&
           mm_chunk_set_flag(&editor->edit, MM_SCENE_CHUNK, scene, MM_CHUNK_PACKED, 0) == MM_CHUNK_OK;
}

int mm_scene_archive_write(const MMMovieArchiveEditor *editor, MMU32 scene, const MMSceneState *state)
{
    return write_editor_header(editor, scene, state) &&
           editor->set_title(editor->context, MM_SCENE_CHUNK, scene, &state->name);
}

static unsigned char *event_record(const MMGroup *group, MMU32 row, MMI32 *size)
{
    MMGroupLocation location;
    if (mm_group_location(group, row, &location) != MM_STORAGE_OK)
        return NULL;
    if (size)
        *size = location.bytes - MM_SCENE_EVENT_BYTES;
    return group->storage->buffers[0].data + location.offset;
}

static int read_archive_events(const MMReadStream *stream, int start, MMGroup *group, int *big)
{
    MMCollectionHeader header;
    const unsigned short one = 1;
    const unsigned char *row;
    MMI32 size, kind;
    MMU32 i;
    if (mm_collection_header_read(stream, MM_COLLECTION_GROUP, 0, &header) != MM_STORAGE_OK ||
        header.width != MM_SCENE_EVENT_BYTES ||
        mm_storage_read(group->storage, stream, header.header_bytes, header.first_bytes,
                        header.second_bytes) != MM_STORAGE_OK)
        return 0;
    *big = header.big_endian;
    group->fixed_bytes = header.width;
    group->count = header.count;
    group->bytes = header.bytes;
    group->free_count = header.free_count;
    if (*big != (*(const unsigned char *)&one == 0))
        mm_group_swap_locations(group);
    for (i = 0; i < header.count; ++i)
    {
        row = event_record(group, i, &size);
        if (!row)
            return 0;
        kind = mm_signed_word(word(row + 4, *big));
        if (!valid_event(kind, size, *big, start, row + MM_SCENE_EVENT_BYTES))
            return 0;
    }
    return 1;
}

typedef struct ArchiveEventRead
{
    MMGroup *group;
    int start, big, valid;
} ArchiveEventRead;

static int receive_archive_events(void *context, const MMReadStream *stream)
{
    ArchiveEventRead *read = context;
    read->valid = read_archive_events(stream, read->start, read->group, &read->big);
    return 1;
}

static int read_archive_event_group(const MMMovieArchiveEditor *editor, MMU32 type, MMU32 number,
                                    MMGroup *group, int *big)
{
    ArchiveEventRead read;
    read.group = group;
    read.start = type == MM_SCENE_START_GROUP;
    if (mm_movie_archive_visit_payload(editor, type, number, receive_archive_events, &read) <= 0)
        return MM_MOVIE_IO;
    if (!read.valid)
        return MM_MOVIE_BAD_FILE;
    *big = read.big;
    return MM_MOVIE_OK;
}

static int write_archive_events(const MMMovieArchiveEditor *editor, MMU32 type, MMGroup *group, int big,
                                MMU32 *number)
{
    MMStorageWriter writer;
    MMU32 size = mm_scene_group_wire_size(group);
    return size && editor->add(editor->context, type, size, number, &writer) &&
           mm_scene_group_write(group, editor->system, big, &writer);
}

typedef struct SceneFrameEdit
{
    const MMMovieArchiveEditor *editor;
    MMSceneState scene;
    MMCollectionStorage storage;
    MMGroup group;
    MMU32 number, previous;
    int big, result;
} SceneFrameEdit;

static unsigned char *frame_record(SceneFrameEdit *edit, MMU32 row, MMI32 *size)
{
    unsigned char *record;
    record = event_record(&edit->group, row, size);
    if (!record)
        edit->result = MM_SCENE_ARCHIVE_EDIT_INVALID_FRAMES;
    return record;
}

static int open_frames(void *context)
{
    SceneFrameEdit *edit = (SceneFrameEdit *)context;
    const MMMovieArchiveEditor *editor = edit->editor;
    const MMChunkAccess chunks = mm_movie_archive_chunks(editor);
    int status;
    edit->result = MM_SCENE_ARCHIVE_EDIT_READ_FRAMES;
    if (mm_chunk_link_number(&chunks, MM_SCENE_CHUNK, edit->number, 0, MM_SCENE_FRAME_GROUP, &edit->previous) != MM_CHUNK_OK)
        return 0;
    status = read_archive_event_group(editor, MM_SCENE_FRAME_GROUP, edit->previous, &edit->group, &edit->big);
    if (status == MM_MOVIE_IO)
        return 0;
    edit->result = status == MM_MOVIE_OK ? MM_SCENE_ARCHIVE_EDIT_OK : MM_SCENE_ARCHIVE_EDIT_INVALID_FRAMES;
    return status == MM_MOVIE_OK;
}

static MMI32 frame_count(void *context)
{
    return (MMI32)((SceneFrameEdit *)context)->group.count;
}

static void frame_event(void *context, MMI32 index, MMI32 *frame, int *kind)
{
    SceneFrameEdit *edit = (SceneFrameEdit *)context;
    const unsigned char *row = frame_record(edit, (MMU32)index, NULL);
    *frame = row ? mm_signed_word(word(row, edit->big)) : 0;
    *kind = row ? mm_signed_word(word(row + 4, edit->big)) : -1;
}

static void erase_camera(void *context, MMI32 index)
{
    SceneFrameEdit *edit = (SceneFrameEdit *)context;
    if (mm_group_delete(&edit->group, (MMU32)index) != MM_STORAGE_OK)
        edit->result = MM_SCENE_ARCHIVE_EDIT_INVALID_FRAMES;
}

static int insert_camera(void *context, MMI32 index, MMI32 frame, MMU32 camera)
{
    SceneFrameEdit *edit = (SceneFrameEdit *)context;
    unsigned char fixed[MM_SCENE_EVENT_BYTES], payload[4];
    if (edit->result != MM_SCENE_ARCHIVE_EDIT_OK)
        return 0;
    put(fixed, (MMU32)frame, 4, edit->big);
    put(fixed + 4, MM_SCENE_CHANGE_CAMERA, 4, edit->big);
    put(payload, camera, 4, edit->big);
    if (mm_group_insert(&edit->group, (MMU32)index, sizeof(payload), payload, fixed) == MM_STORAGE_OK)
        return 1;
    edit->result = MM_SCENE_ARCHIVE_EDIT_INSERT_CAMERA;
    return 0;
}

static void read_range_event(void *context, void *group, MMI32 index, MMI32 *frame, int *kind)
{
    (void)group;
    frame_event(context, index, frame, kind);
}

static int open_range_events(void *context, MMMovieEventView *view)
{
    if (!open_frames(context))
        return 0;
    view->context = context;
    view->group = NULL;
    view->count = frame_count(context);
    view->read = read_range_event;
    return 1;
}

static void move_opening_camera(void *context, void *group, MMI32 index, MMI32 frame)
{
    SceneFrameEdit *edit = (SceneFrameEdit *)context;
    unsigned char *row = frame_record(edit, (MMU32)index, NULL);
    (void)group;
    if (row)
    {
        put(row, (MMU32)frame, 4, edit->big);
        if (mm_group_move(&edit->group, (MMU32)index, 0) != MM_STORAGE_OK)
            edit->result = MM_SCENE_ARCHIVE_EDIT_INVALID_FRAMES;
    }
}

static int publish_frames(SceneFrameEdit *edit, MMGroup *group)
{
    const MMMovieArchiveEditor *editor = edit->editor;
    MMChunkChild frames = {MM_SCENE_FRAME_GROUP, 0, 0}, previous = {MM_SCENE_FRAME_GROUP, 0, 0};
    if (edit->result != MM_SCENE_ARCHIVE_EDIT_OK)
        return 0;
    edit->result = MM_SCENE_ARCHIVE_EDIT_WRITE_FRAMES;
    if (!write_archive_events(editor, frames.type, group, edit->big, &frames.number))
        return 0;
    previous.number = edit->previous;
    mm_chunk_unlink(&editor->edit, MM_SCENE_CHUNK, edit->number, &previous);
    if (mm_chunk_adopt(&editor->edit, MM_SCENE_CHUNK, edit->number, &frames, 1) != MM_CHUNK_OK)
    {
        edit->result = MM_SCENE_ARCHIVE_EDIT_LINK_FRAMES;
        return 0;
    }
    edit->result = MM_SCENE_ARCHIVE_EDIT_OK;
    return 1;
}

static int replace_frames(void *context)
{
    SceneFrameEdit *edit = (SceneFrameEdit *)context;
    return publish_frames(edit, &edit->group);
}

static int drop_frame_thumbnail(void *context)
{
    SceneFrameEdit *edit = (SceneFrameEdit *)context;
    const MMMovieArchiveEditor *editor = edit->editor;
    MMChunkAccess chunks;
    MMChunkChild thumb = {THUMB_TYPE, 0, 0};
    chunks = mm_chunk_edit_access(&editor->edit);
    if (mm_chunk_link_number(&chunks, MM_SCENE_CHUNK, edit->number, thumb.slot, thumb.type, &thumb.number) == MM_CHUNK_OK)
        mm_chunk_unlink(&editor->edit, MM_SCENE_CHUNK, edit->number, &thumb);
    return 1;
}

static int write_frame_range(void *context)
{
    SceneFrameEdit *edit = (SceneFrameEdit *)context;
    if (write_editor_header(edit->editor, edit->number, &edit->scene))
        return 1;
    edit->result = MM_SCENE_ARCHIVE_EDIT_WRITE_SCENE;
    return 0;
}

static void init_frame_edit(SceneFrameEdit *edit, const MMMovieArchiveEditor *editor, MMU32 scene)
{
    memset(edit, 0, sizeof(*edit));
    edit->editor = editor;
    edit->number = scene;
    mm_storage_init(&edit->storage, NULL);
    edit->group.storage = &edit->storage;
}

int mm_scene_archive_set_camera(const MMMovieArchiveEditor *editor, MMU32 scene, MMI32 key, MMU32 camera)
{
    SceneFrameEdit edit;
    MMSceneCameraStoreServices services = {
        {NULL, frame_count, frame_event, erase_camera, insert_camera}, open_frames, replace_frames,
        drop_frame_thumbnail};
    init_frame_edit(&edit, editor, scene);
    if (!mm_scene_archive_read_header(editor, scene, &edit.scene))
        return MM_SCENE_ARCHIVE_EDIT_READ_SCENE;
    services.events.context = &edit;
    mm_scene_camera_store(edit.scene.firstFrame, key, camera, &services);
    mm_storage_dispose(&edit.storage);
    return edit.result;
}

int mm_scene_archive_set_range(const MMMovieArchiveEditor *editor, MMU32 scene, long first, long last)
{
    SceneFrameEdit edit;
    MMSceneRangeStoreServices services = {NULL, open_range_events, move_opening_camera, replace_frames,
                                          drop_frame_thumbnail, write_frame_range};
    int result;
    init_frame_edit(&edit, editor, scene);
    if (!mm_scene_archive_read_header(editor, scene, &edit.scene))
        return MM_SCENE_ARCHIVE_EDIT_READ_SCENE;
    services.context = &edit;
    result = mm_scene_range_store(&edit.scene, first, last, &services);
    mm_storage_dispose(&edit.storage);
    return result == MM_SCENE_RANGE_INVALID ? MM_SCENE_ARCHIVE_EDIT_RANGE : edit.result;
}

static int open_start_events(const MMMovieArchiveEditor *editor, const MMChunkAccess *chunks, MMU32 parent,
                            MMChunkChild *previous, MMGroup *group, int *big)
{
    int status;
    if (mm_chunk_child_exact(chunks, parent, 1, MM_SCENE_START_GROUP, previous) != MM_CHUNK_OK)
        return MM_SCENE_ARCHIVE_TEXT_READ_START;
    status = read_archive_event_group(editor, previous->type, previous->number, group, big);
    if (status == MM_MOVIE_IO)
        return MM_SCENE_ARCHIVE_TEXT_READ_START;
    return status == MM_MOVIE_OK ? MM_SCENE_ARCHIVE_TEXT_OK : MM_SCENE_ARCHIVE_TEXT_INVALID_START;
}

int mm_scene_archive_visit_actors(const MMMovieArchiveEditor *editor, MMU32 scene,
                                   void *context, int (*visit)(void *, MMU32))
{
    const MMChunkAccess chunks = mm_movie_archive_chunks(editor);
    MMCollectionStorage storage;
    MMGroup group = {0};
    MMChunkChild start, actor;
    MMU32 parent, i;
    int big, result = 0;
    if (mm_chunk_find(&chunks, MM_SCENE_CHUNK, scene, &parent) != MM_CHUNK_OK)
        return 0;
    mm_storage_init(&storage, NULL);
    group.storage = &storage;
    if (open_start_events(editor, &chunks, parent, &start, &group, &big) != MM_SCENE_ARCHIVE_TEXT_OK)
        goto done;
    for (i = 0; i < group.count; ++i)
    {
        const unsigned char *row = event_record(&group, i, NULL);
        if (word(row + 4, big) == MM_SCENE_ADD_ACTOR &&
            (mm_chunk_child_exact(&chunks, parent, word(row + MM_SCENE_EVENT_BYTES, big), MM_ACTOR_CHUNK, &actor) !=
                 MM_CHUNK_OK || !visit(context, actor.number)))
            goto done;
    }
    result = 1;
done:
    mm_storage_dispose(&storage);
    return result;
}

int mm_scene_archive_remove_actor(const MMMovieArchiveEditor *editor, MMU32 scene, MMU32 number)
{
    MMChunkAccess chunks = mm_movie_archive_chunks(editor);
    MMCollectionStorage storage;
    MMGroup group = {0};
    MMChunkEntry entry;
    MMChunkChild actor, previous, start, thumb = {THUMB_TYPE, 0, 0};
    MMU32 parent, i;
    int big, found = 0, result = 0;
    if (mm_chunk_find(&chunks, MM_SCENE_CHUNK, scene, &parent) != MM_CHUNK_OK ||
        mm_chunk_at(&chunks, parent, &entry) != MM_CHUNK_OK)
        return 0;
    for (i = 0; i < entry.child_count; ++i)
    {
        if (mm_chunk_child_at(&chunks, parent, i, &actor) != MM_CHUNK_OK)
            return 0;
        if (actor.type == MM_ACTOR_CHUNK && actor.number == number)
            break;
    }
    if (i == entry.child_count)
        return 0;
    mm_storage_init(&storage, NULL);
    group.storage = &storage;
    if (open_start_events(editor, &chunks, parent, &previous, &group, &big) != MM_SCENE_ARCHIVE_TEXT_OK)
        goto done;
    for (i = group.count; i > 0; --i)
    {
        const unsigned char *row = event_record(&group, i - 1, NULL);
        if (word(row + 4, big) == MM_SCENE_ADD_ACTOR && word(row + MM_SCENE_EVENT_BYTES, big) == actor.slot)
        {
            if (mm_group_delete(&group, i - 1) != MM_STORAGE_OK)
                goto done;
            found = 1;
        }
    }
    start = previous;
    if (!found || !write_archive_events(editor, start.type, &group, big, &start.number))
        goto done;
    mm_chunk_unlink(&editor->edit, MM_SCENE_CHUNK, scene, &previous);
    if (mm_chunk_adopt(&editor->edit, MM_SCENE_CHUNK, scene, &start, 1) != MM_CHUNK_OK)
        goto done;
    mm_chunk_unlink(&editor->edit, MM_SCENE_CHUNK, scene, &actor);
    chunks = mm_chunk_edit_access(&editor->edit);
    if (mm_chunk_link_number(&chunks, MM_SCENE_CHUNK, scene, thumb.slot, thumb.type, &thumb.number) == MM_CHUNK_OK)
        mm_chunk_unlink(&editor->edit, MM_SCENE_CHUNK, scene, &thumb);
    result = 1;
done:
    mm_storage_dispose(&storage);
    return result;
}

static int text_slot(const MMGroup *group, MMU32 index, int big, MMU32 *slot)
{
    const unsigned char *row = event_record(group, index, NULL);
    if (!row || word(row + 4, big) != MM_SCENE_ADD_TEXT)
        return 0;
    *slot = word(row + MM_SCENE_EVENT_BYTES, big);
    return 1;
}

static int collect_text_links(const MMChunkAccess *chunks, MMU32 parent, const MMGroup *group, int big,
                              MMSceneArchiveText **out, MMU32 *count)
{
    MMChunkEntry scene;
    MMChunkChild box;
    MMSceneArchiveText *links = NULL;
    unsigned char *seen = NULL;
    MMU32 limit, row, slot, index, found = 0;
    int result, query;
    if (mm_chunk_at(chunks, parent, &scene) != MM_CHUNK_OK)
        return MM_SCENE_ARCHIVE_TEXT_LINK;
    if (group->count)
    {
        limit = scene.child_count < group->count ? scene.child_count : group->count;
        result = MM_SCENE_ARCHIVE_TEXT_MEMORY;
        if ((size_t)scene.child_count != scene.child_count)
            goto done;
        seen = (unsigned char *)calloc((size_t)scene.child_count, 1);
        links = (MMSceneArchiveText *)calloc((size_t)limit, sizeof(*links));
        if (!seen || !links)
            goto done;
    }
    for (row = 0; row < group->count; ++row)
    {
        if (!text_slot(group, row, big, &slot))
            continue;
        /* Number zero searches for the first child of this type at the slot. */
        query = mm_chunk_find_child(chunks, parent, slot, MM_TEXT_BOX, 0, &index);
        if ((query != MM_CHUNK_OK && query != MM_CHUNK_NOT_FOUND) ||
            mm_chunk_child_at(chunks, parent, index, &box) != MM_CHUNK_OK ||
            box.slot != slot || box.type != MM_TEXT_BOX)
        {
            result = MM_SCENE_ARCHIVE_TEXT_LINK;
            goto done;
        }
        if (!seen[index])
        {
            seen[index] = 1;
            links[found].slot = slot;
            links[found++].number = box.number;
        }
    }
    *out = links;
    *count = found;
    links = NULL;
    result = MM_SCENE_ARCHIVE_TEXT_OK;
done:
    free(seen);
    free(links);
    return result;
}

int mm_scene_archive_list_text(const MMMovieArchiveEditor *editor, MMU32 scene,
                               MMSceneArchiveText **out, MMU32 *count)
{
    MMChunkAccess chunks;
    MMChunkChild previous;
    MMCollectionStorage storage;
    MMGroup group = {0};
    MMU32 parent;
    int big, result;
    chunks = mm_movie_archive_chunks(editor);
    if (mm_chunk_find(&chunks, MM_SCENE_CHUNK, scene, &parent) != MM_CHUNK_OK)
        return MM_SCENE_ARCHIVE_TEXT_READ_START;
    mm_storage_init(&storage, NULL);
    group.storage = &storage;
    result = open_start_events(editor, &chunks, parent, &previous, &group, &big);
    if (result == MM_SCENE_ARCHIVE_TEXT_OK)
        result = collect_text_links(&chunks, parent, &group, big, out, count);
    mm_storage_dispose(&storage);
    return result;
}

void mm_scene_archive_free_text_list(MMSceneArchiveText *links)
{
    free(links);
}

static int first_text_slot(const MMChunkAccess *chunks, MMU32 parent, MMU32 *slot)
{
    MMChunkEntry scene;
    MMChunkChild child;
    MMU32 index, next = 0;
    if (mm_chunk_at(chunks, parent, &scene) != MM_CHUNK_OK)
        return 0;
    for (index = 0; index < scene.child_count; ++index)
    {
        if (mm_chunk_child_at(chunks, parent, index, &child) != MM_CHUNK_OK)
            return 0;
        if (child.slot > next)
            break;
        if (child.slot == next && child.type == MM_TEXT_BOX)
            ++next;
    }
    *slot = next;
    return 1;
}

static int update_text_events(MMGroup *group, int big, const MMSceneArchiveTextEdit *edit, MMU32 slot)
{
    unsigned char fixed[MM_SCENE_EVENT_BYTES], payload[4];
    MMU32 row, existing;
    if (!edit->original)
    {
        put(fixed, (MMU32)edit->opening_frame, 4, big);
        put(fixed + 4, MM_SCENE_ADD_TEXT, 4, big);
        put(payload, slot, 4, big);
        return mm_group_add(group, sizeof(payload), payload, fixed, NULL) == MM_STORAGE_OK;
    }
    for (row = group->count; row > 0;)
    {
        --row;
        if (text_slot(group, row, big, &existing) && existing == slot &&
            mm_group_delete(group, row) != MM_STORAGE_OK)
            return 0;
    }
    return 1;
}

static int publish_text_edit(const MMMovieArchiveEditor *editor, const MMSceneArchiveTextEdit *edit,
                             const MMChunkAccess *chunks, MMU32 parent, MMGroup *group, int big,
                             const MMChunkChild *previous)
{
    MMChunkChild box, new_box = {MM_TEXT_BOX, 0, 0}, start = *previous;
    int changes_start = !edit->original || !edit->write_box;
    if (edit->original)
    {
        new_box.slot = edit->original->slot;
        if (mm_chunk_child_exact(chunks, parent, new_box.slot, MM_TEXT_BOX, &box) != MM_CHUNK_OK ||
            box.number != edit->original->number)
            return MM_SCENE_ARCHIVE_TEXT_CHANGED;
    }
    else if (!edit->write_box || !first_text_slot(chunks, parent, &new_box.slot))
        return MM_SCENE_ARCHIVE_TEXT_LINK;
    if (changes_start && !update_text_events(group, big, edit, new_box.slot))
        return MM_SCENE_ARCHIVE_TEXT_WRITE_START;
    if (edit->write_box)
    {
        if (!edit->write_box(edit->context, edit->original, &new_box.number))
            return MM_SCENE_ARCHIVE_TEXT_WRITE_BOX;
        if (mm_chunk_adopt(&editor->edit, MM_SCENE_CHUNK, edit->scene, &new_box, 1) != MM_CHUNK_OK)
            return MM_SCENE_ARCHIVE_TEXT_LINK;
    }
    if (changes_start)
    {
        if (!write_archive_events(editor, start.type, group, big, &start.number) ||
            mm_chunk_adopt(&editor->edit, MM_SCENE_CHUNK, edit->scene, &start, 1) != MM_CHUNK_OK)
            return MM_SCENE_ARCHIVE_TEXT_WRITE_START;
        mm_chunk_unlink(&editor->edit, MM_SCENE_CHUNK, edit->scene, previous);
    }
    if (edit->original)
        mm_chunk_unlink(&editor->edit, MM_SCENE_CHUNK, edit->scene, &box);
    return MM_SCENE_ARCHIVE_TEXT_OK;
}

int mm_scene_archive_edit_text(const MMMovieArchiveEditor *editor, const MMSceneArchiveTextEdit *edit)
{
    MMChunkAccess chunks;
    MMChunkChild previous;
    MMCollectionStorage storage;
    MMGroup group = {0};
    MMU32 parent;
    int big, result;
    chunks = mm_movie_archive_chunks(editor);
    if (mm_chunk_find(&chunks, MM_SCENE_CHUNK, edit->scene, &parent) != MM_CHUNK_OK)
        return MM_SCENE_ARCHIVE_TEXT_READ_START;
    mm_storage_init(&storage, NULL);
    group.storage = &storage;
    result = open_start_events(editor, &chunks, parent, &previous, &group, &big);
    if (result == MM_SCENE_ARCHIVE_TEXT_OK)
        result = publish_text_edit(editor, edit, &chunks, parent, &group, big, &previous);
    mm_storage_dispose(&storage);
    return result;
}

static int copy_scene_text_boxes(MMPrivateArchive *source, MMPrivateArchive *destination,
                                 const MMChunkAccess *input, MMU32 input_row,
                                 const MMMovieArchiveEditor *editor, MMU32 scene, MMU32 output_row)
{
    MMChunkAccess output = mm_chunk_edit_access(&editor->edit);
    MMChunkEntry original, target;
    MMChunkChild box;
    MMU32 i;
    if (mm_chunk_at(input, input_row, &original) != MM_CHUNK_OK ||
        mm_chunk_at(&output, output_row, &target) != MM_CHUNK_OK)
        return 0;
    for (i = target.child_count; i > 0;)
    {
        if (mm_chunk_child_at(&output, output_row, --i, &box) != MM_CHUNK_OK)
            return 0;
        if (box.type == MM_TEXT_BOX)
        {
            if (mm_chunk_unlink(&editor->edit, MM_SCENE_CHUNK, scene, &box) != MM_CHUNK_OK)
                return 0;
            output = mm_chunk_edit_access(&editor->edit);
            if (mm_chunk_find(&output, MM_SCENE_CHUNK, scene, &output_row) != MM_CHUNK_OK)
                return 0;
        }
    }
    for (i = 0; i < original.child_count; ++i)
    {
        if (mm_chunk_child_at(input, input_row, i, &box) != MM_CHUNK_OK)
            return 0;
        if (box.type == MM_TEXT_BOX &&
            (!mm_private_archive_copy(source, destination, box.type, box.number, 0, &box.number) ||
             mm_chunk_adopt(&editor->edit, MM_SCENE_CHUNK, scene, &box, 1) != MM_CHUNK_OK))
            return 0;
    }
    return 1;
}

static int merge_text_starts(const MMGroup *source, int source_big, MMGroup *target, int target_big)
{
    unsigned char fixed[MM_SCENE_EVENT_BYTES], payload[4];
    MMU32 i, slot, insert_at = target->count;
    for (i = target->count; i > 0;)
        if (text_slot(target, --i, target_big, &slot))
        {
            if (mm_group_delete(target, i) != MM_STORAGE_OK)
                return 0;
            insert_at = i;
        }
    put(fixed + 4, MM_SCENE_ADD_TEXT, 4, target_big);
    for (i = 0; i < source->count; ++i)
        if (text_slot(source, i, source_big, &slot))
        {
            put(fixed, word(event_record(source, i, NULL), source_big), 4, target_big);
            put(payload, slot, 4, target_big);
            if (mm_group_insert(target, insert_at++, sizeof(payload), payload, fixed) != MM_STORAGE_OK)
                return 0;
        }
    return 1;
}

int mm_scene_caption_copy(MMPrivateArchive *source, MMU32 source_scene,
                          MMPrivateArchive *destination, MMU32 scene)
{
    const MMMovieArchiveEditor input = mm_private_archive_editor(source);
    const MMMovieArchiveEditor output = mm_private_archive_editor(destination);
    const MMChunkAccess from = mm_movie_archive_chunks(&input), to = mm_movie_archive_chunks(&output);
    MMCollectionStorage input_storage, output_storage;
    MMGroup input_group = {0}, output_group = {0};
    MMChunkChild previous, start;
    MMU32 input_row, output_row;
    int input_big, output_big, status;
    if (mm_chunk_find(&from, MM_SCENE_CHUNK, source_scene, &input_row) != MM_CHUNK_OK ||
        mm_chunk_find(&to, MM_SCENE_CHUNK, scene, &output_row) != MM_CHUNK_OK)
        return MM_SCENE_ARCHIVE_TEXT_READ_START;
    mm_storage_init(&input_storage, NULL);
    mm_storage_init(&output_storage, NULL);
    input_group.storage = &input_storage;
    output_group.storage = &output_storage;
    status = open_start_events(&input, &from, input_row, &start, &input_group, &input_big);
    if (status == MM_SCENE_ARCHIVE_TEXT_OK)
        status = open_start_events(&output, &to, output_row, &previous, &output_group, &output_big);
    if (status == MM_SCENE_ARCHIVE_TEXT_OK)
    {
        start = previous;
        if (!merge_text_starts(&input_group, input_big, &output_group, output_big))
            status = MM_SCENE_ARCHIVE_TEXT_MEMORY;
        else if (!copy_scene_text_boxes(source, destination, &from, input_row, &output, scene, output_row))
            status = MM_SCENE_ARCHIVE_TEXT_LINK;
        else if (!write_archive_events(&output, start.type, &output_group, output_big, &start.number) ||
                 mm_chunk_adopt(&output.edit, MM_SCENE_CHUNK, scene, &start, 1) != MM_CHUNK_OK ||
                 mm_chunk_unlink(&output.edit, MM_SCENE_CHUNK, scene, &previous) != MM_CHUNK_OK)
            status = MM_SCENE_ARCHIVE_TEXT_WRITE_START;
    }
    mm_storage_dispose(&input_storage);
    mm_storage_dispose(&output_storage);
    return status;
}

static void *allocate_packet(void *context, MMI32 bytes)
{
    (void)context;
    return malloc((size_t)bytes);
}
static void retain_packet_tag(void *context, const MMSceneSoundTag *tag)
{
    (void)context;
    (void)tag; /* Archive tags have no runtime cache owner. */
}
static const MMSceneSoundPacketServices archive_packets = {
    NULL, allocate_packet, retain_packet_tag, NULL, NULL, NULL, NULL, NULL, NULL, NULL};

typedef struct FrameSoundChange
{
    MMU32 row;
    MMI32 frame, bytes;
    unsigned char *payload;
} FrameSoundChange;

static int native_swap(int big)
{
    const unsigned short one = 1;
    return big != (*(const unsigned char *)&one == 0);
}

static MMSceneSound *decode_packet(const unsigned char *bytes, MMI32 size, int big)
{
    MMSceneSound *packet;
    void *copy = malloc((size_t)size);
    if (!copy)
        return NULL;
    memcpy(copy, bytes, (size_t)size);
    packet = mm_scene_sound_decode(copy, size, native_swap(big), &archive_packets);
    free(copy);
    return packet;
}

static int store_packet(FrameSoundChange *change, MMSceneSound *packet, int big)
{
    MMU32 value;
    MMI32 i;
    if (!packet)
        return MM_SOUND_ARCHIVE_MEMORY;
    if (!packet->ctagc)
    {
        free(packet);
        return MM_SOUND_ARCHIVE_OK;
    }
    change->payload = (unsigned char *)mm_scene_sound_encode(packet, &change->bytes, &archive_packets);
    free(packet);
    if (!change->payload)
        return MM_SOUND_ARCHIVE_PACKET;
    if (native_swap(big))
        for (i = 0; i < change->bytes; i += 4)
        {
            memcpy(&value, change->payload + i, 4);
            put(change->payload + i, value, 4, big);
        }
    return MM_SOUND_ARCHIVE_OK;
}

static MMSceneSound *new_sound_packet(const MMMovieSoundArchiveEdit *edit, const MMSceneSoundTag *added)
{
    return mm_scene_sound_make(edit->volume, edit->style, edit->loop, 1, added, &archive_packets);
}

static int select_sound_change(SceneFrameEdit *frames, const MMMovieSoundArchiveEdit *edit, const MMSceneSoundTag *added,
                               FrameSoundChange *change)
{
    const MMMovieSoundArchiveCue *cue = edit->cue;
    MMSceneSoundTag *tags;
    const unsigned char *row, *payload;
    MMSceneSound *packet, *next;
    MMU32 i;
    MMI32 j, frame, size;
    for (i = 0; i < frames->group.count; ++i)
    {
        row = frame_record(frames, i, &size);
        if (!row)
            return MM_SOUND_ARCHIVE_INVALID_FRAMES;
        if (word(row + 4, frames->big) != MM_SCENE_PLAY_SOUND)
            continue;
        frame = mm_signed_word(word(row, frames->big));
        if ((!cue || frame != cue->frame) && (!added || frame != edit->frame))
            continue;
        payload = row + MM_SCENE_EVENT_BYTES;
        if (mm_signed_word(word(payload + 4, frames->big)) != (cue ? cue->style : edit->style))
            continue;
        packet = decode_packet(payload, size, frames->big);
        if (!packet)
            return MM_SOUND_ARCHIVE_PACKET;
        tags = (MMSceneSoundTag *)(packet + 1);
        for (j = 0; cue && j < packet->ctagc; ++j)
            if (mm_sound_archive_match(cue, &tags[j].tag, tags[j].child, j > 0))
                break;
        change->row = i;
        change->frame = frame;
        if (cue && j < packet->ctagc)
        {
            if (edit->remove)
            {
                --packet->ctagc;
                memmove(tags + j, tags + j + 1, (size_t)(packet->ctagc - j) * sizeof(*tags));
            }
            else
            {
                packet->vlm = edit->volume;
                packet->sty = edit->style;
                packet->fLoop = edit->loop;
                change->frame = edit->frame;
            }
            return store_packet(change, packet, frames->big);
        }
        if (added)
        {
            next = edit->queue && !edit->loop ? mm_scene_sound_append(packet, added, &archive_packets)
                                              : new_sound_packet(edit, added);
            free(packet);
            return store_packet(change, next, frames->big);
        }
        free(packet);
    }
    if (!added)
        return MM_SOUND_ARCHIVE_NO_CUE;
    change->row = frames->group.count;
    change->frame = edit->frame;
    return store_packet(change, new_sound_packet(edit, added), frames->big);
}

typedef struct SoundRowOrder
{
    MMI32 frame;
    MMU32 row;
} SoundRowOrder;

static int compare_sound_row(const void *left, const void *right)
{
    const SoundRowOrder *a = (const SoundRowOrder *)left, *b = (const SoundRowOrder *)right;
    if (a->frame != b->frame)
        return a->frame < b->frame ? -1 : 1;
    return a->row < b->row ? -1 : a->row != b->row;
}

static int rebuild_sound_frames(SceneFrameEdit *frames, const FrameSoundChange *change, MMGroup *output)
{
    SoundRowOrder *order;
    MMU32 rows, i;
    const unsigned char *row, *payload;
    unsigned char fixed[MM_SCENE_EVENT_BYTES];
    MMI32 size;
    int result;
    rows = frames->group.count + (change->row == frames->group.count);
    if ((size_t)rows > (size_t)-1 / sizeof(*order))
        return MM_SOUND_ARCHIVE_MEMORY;
    order = (SoundRowOrder *)malloc((size_t)rows * sizeof(*order));
    if (!order)
        return MM_SOUND_ARCHIVE_MEMORY;
    result = MM_SOUND_ARCHIVE_INVALID_FRAMES;
    for (i = 0; i < rows; ++i)
    {
        order[i].row = i;
        if (i == change->row)
            order[i].frame = change->frame;
        else
        {
            row = frame_record(frames, i, NULL);
            if (!row)
                goto done;
            order[i].frame = mm_signed_word(word(row, frames->big));
        }
    }
    qsort(order, rows, sizeof(*order), compare_sound_row);
    for (i = 0; i < rows; ++i)
    {
        if (order[i].row == change->row)
        {
            if (!change->payload)
                continue;
            put(fixed, (MMU32)change->frame, 4, frames->big);
            put(fixed + 4, MM_SCENE_PLAY_SOUND, 4, frames->big);
            row = fixed;
            size = change->bytes;
            payload = change->payload;
        }
        else
        {
            row = frame_record(frames, order[i].row, &size);
            if (!row)
                goto done;
            payload = row + MM_SCENE_EVENT_BYTES;
        }
        if (mm_group_insert(output, output->count, (MMU32)size, payload, row) != MM_STORAGE_OK)
        {
            result = MM_SOUND_ARCHIVE_MEMORY;
            goto done;
        }
    }
    result = MM_SOUND_ARCHIVE_OK;
done:
    free(order);
    return result;
}

static int change_sound_frames(SceneFrameEdit *frames, const MMMovieSoundArchiveEdit *edit,
                               const MMSceneSoundTag *added, MMGroup *out)
{
    FrameSoundChange change = {0};
    int result = select_sound_change(frames, edit, added, &change);
    if (result == MM_SOUND_ARCHIVE_OK)
        result = rebuild_sound_frames(frames, &change, out);
    free(change.payload);
    return result;
}

int mm_scene_archive_edit_sound(const MMMovieArchiveEditor *editor, MMU32 scene,
                                const MMMovieSoundArchiveEdit *edit, MMU32 child)
{
    SceneFrameEdit frames;
    MMSceneSoundTag added = {0};
    MMCollectionStorage storage;
    MMGroup output = {NULL, MM_SCENE_EVENT_BYTES, 0, 0, -1, 0};
    int result;
    init_frame_edit(&frames, editor, scene);
    mm_storage_init(&storage, NULL);
    output.storage = &storage;
    if (!open_frames(&frames))
        result = frames.result == MM_SCENE_ARCHIVE_EDIT_READ_FRAMES ? MM_SOUND_ARCHIVE_READ_FRAMES :
            MM_SOUND_ARCHIVE_INVALID_FRAMES;
    else
    {
        if (edit->added)
        {
            added.child = child;
            added.tag.type = MM_SOUND_CHUNK;
            added.tag.number = *edit->added;
        }
        result = change_sound_frames(&frames, edit, edit->added ? &added : NULL, &output);
        if (result == MM_SOUND_ARCHIVE_OK && !publish_frames(&frames, &output))
            result = frames.result == MM_SCENE_ARCHIVE_EDIT_LINK_FRAMES ? MM_SOUND_ARCHIVE_LINK_FRAMES :
                MM_SOUND_ARCHIVE_WRITE_FRAMES;
    }
    mm_storage_dispose(&storage);
    mm_storage_dispose(&frames.storage);
    return result;
}

static int read_sound_draft(const MMMovieArchiveEditor *editor, MMU32 group, SceneFrameEdit *frames)
{
    const int status = read_archive_event_group(editor, MM_SCENE_FRAME_GROUP, group, &frames->group, &frames->big);
    if (status == MM_MOVIE_IO)
        return MM_SOUND_ARCHIVE_READ_FRAMES;
    return status == MM_MOVIE_OK ? MM_SOUND_ARCHIVE_OK : MM_SOUND_ARCHIVE_INVALID_FRAMES;
}

typedef struct DraftSoundLinks
{
    MMPrivateArchive *movie, *draft;
    const MMMovieArchiveEditor *editor;
    MMU32 scene;
} DraftSoundLinks;

/* A live draft's generated source identifies only its own imported sounds.
 * Keep the base movie's local tags and other source IDs intact. */
static int rebind_draft_sounds(MMGroup *group, int big, MMI32 from, MMI32 to, const DraftSoundLinks *links)
{
    MMU32 i, child, sound;
    MMI32 bytes, j;
    unsigned char *row, *record;
    MMSceneSoundWire wire;
    MMTag tag;
    int result;
    for (i = 0; i < group->count; ++i)
    {
        row = event_record(group, i, &bytes);
        if (word(row + 4, big) != MM_SCENE_PLAY_SOUND)
            continue;
        row += MM_SCENE_EVENT_BYTES;
        if (!mm_scene_sound_wire(row, bytes, big, &wire))
            return MM_SOUND_ARCHIVE_PACKET;
        for (j = 0; j < wire.header.ctagc; ++j)
        {
            mm_scene_sound_wire_tag(&wire, j, &child, &tag);
            if (tag.sid != from)
                continue;
            record = row + MM_SCENE_SOUND_HEADER_BYTES + (size_t)j * MM_SCENE_SOUND_WIRE_TAG_BYTES;
            if (links)
            {
                if (tag.type != MM_SOUND_CHUNK ||
                    !mm_private_archive_copy(links->draft, links->movie, tag.type, tag.number, 0, &sound))
                    return MM_SOUND_ARCHIVE_ADOPT_SCENE;
                result = mm_movie_archive_adopt_sound(links->editor, links->scene, sound, &child);
                if (result != MM_SOUND_ARCHIVE_OK)
                    return result;
                put(record, child, 4, big);
                put(record + 16, sound, 4, big);
            }
            put(record + 4, (MMU32)to, 4, big);
        }
    }
    return MM_SOUND_ARCHIVE_OK;
}

int mm_scene_sound_draft_write(const MMMovieArchiveEditor *draft, const MMMovieArchiveEditor *base,
    MMU32 scene, const MMU32 *prior_group, MMI32 prior_source, MMI32 source,
    const MMMovieSoundArchiveEdit *edit, MMU32 *group)
{
    SceneFrameEdit frames;
    MMSceneSoundTag added = {0};
    MMCollectionStorage storage;
    MMGroup output = {NULL, MM_SCENE_EVENT_BYTES, 0, 0, -1, 0};
    int result = MM_SOUND_ARCHIVE_OK;
    init_frame_edit(&frames, base, scene);
    frames.big = draft->big_endian;
    mm_storage_init(&storage, NULL);
    output.storage = &storage;
    if (prior_group)
        result = read_sound_draft(draft, *prior_group, &frames);
    else if (base && !open_frames(&frames))
        result = frames.result == MM_SCENE_ARCHIVE_EDIT_READ_FRAMES ? MM_SOUND_ARCHIVE_READ_FRAMES :
            MM_SOUND_ARCHIVE_INVALID_FRAMES;
    if (edit->added)
    {
        added.child = *edit->added;
        added.tag.sid = source;
        added.tag.type = MM_SOUND_CHUNK;
        added.tag.number = *edit->added;
    }
    if (result == MM_SOUND_ARCHIVE_OK)
        result = change_sound_frames(&frames, edit, edit->added ? &added : NULL, &output);
    if (result == MM_SOUND_ARCHIVE_OK && prior_group)
        result = rebind_draft_sounds(&output, frames.big, prior_source, source, NULL);
    if (result == MM_SOUND_ARCHIVE_OK &&
        (!write_archive_events(draft, MM_SCENE_FRAME_GROUP, &output, frames.big, group) ||
         (prior_group && mm_chunk_delete(&draft->edit, MM_SCENE_FRAME_GROUP, *prior_group) != MM_CHUNK_OK)))
        result = MM_SOUND_ARCHIVE_WRITE_FRAMES;
    mm_storage_dispose(&storage);
    mm_storage_dispose(&frames.storage);
    return result;
}

int mm_scene_sound_draft_store(MMPrivateArchive *movie, MMU32 scene, MMPrivateArchive *draft, MMI32 source, MMU32 group)
{
    const MMMovieArchiveEditor input = mm_private_archive_editor(draft);
    const MMMovieArchiveEditor output = mm_private_archive_editor(movie);
    const MMChunkAccess chunks = mm_chunk_edit_access(&output.edit);
    DraftSoundLinks links;
    SceneFrameEdit frames;
    int result;
    links.movie = movie;
    links.draft = draft;
    links.editor = &output;
    links.scene = scene;
    init_frame_edit(&frames, &output, scene);
    if (mm_chunk_link_number(&chunks, MM_SCENE_CHUNK, scene, 0, MM_SCENE_FRAME_GROUP, &frames.previous) != MM_CHUNK_OK)
    {
        mm_storage_dispose(&frames.storage);
        return MM_SOUND_ARCHIVE_READ_FRAMES;
    }
    result = read_sound_draft(&input, group, &frames);
    if (result == MM_SOUND_ARCHIVE_OK)
        result = rebind_draft_sounds(&frames.group, frames.big, source, 0, &links);
    if (result == MM_SOUND_ARCHIVE_OK && !publish_frames(&frames, &frames.group))
        result = frames.result == MM_SCENE_ARCHIVE_EDIT_LINK_FRAMES ? MM_SOUND_ARCHIVE_LINK_FRAMES :
            MM_SOUND_ARCHIVE_WRITE_FRAMES;
    mm_storage_dispose(&frames.storage);
    return result;
}

void *mm_scene_read_event_group(int start, int native_big, int *order, const MMSceneReadGroupServices *s)
{
    int loaded_order;
    void *group = s->read(s->context, &loaded_order);
    if (!group)
        return NULL;
    if ((loaded_order != MM_SCENE_GROUP_NATIVE_ORDER && loaded_order != MM_SCENE_GROUP_OTHER_ORDER) ||
        !mm_scene_valid_events(
            group, (loaded_order == MM_SCENE_GROUP_NATIVE_ORDER) == (native_big != 0), start, &s->groups))
    {
        s->release(s->context, group);
        return NULL;
    }
    if (order)
        *order = loaded_order;
    return group;
}
typedef struct SceneEventChild
{
    int created, linked, had_previous;
    MMChunkChild link, previous;
} SceneEventChild;

static int add_event_child(const MMMovieArchiveEditor *editor, SceneEventChild *child, void *group,
                           const MMSceneEventGroups *groups)
{
    MMStorageWriter writer;
    MMU32 bytes = groups->wire_size(group);
    if (!bytes || !editor->add(editor->context, child->link.type, bytes, &child->link.number, &writer))
        return 0;
    child->created = 1;
    return groups->write(group, editor->system, &writer);
}

static int link_event_child(const MMMovieArchiveEditor *editor, MMU32 scene, SceneEventChild *child)
{
    child->linked = mm_chunk_adopt(&editor->edit, MM_SCENE_CHUNK, scene, &child->link, 1) == MM_CHUNK_OK;
    return child->linked;
}

static int write_event_pair(const MMMovieArchiveEditor *editor, MMU32 scene, void *frames, void *starts,
                             const MMSceneEventGroups *groups)
{
    SceneEventChild children[2] = {{0}, {0}};
    MMChunkAccess chunks;
    MMU32 row;
    int i, success;
    children[0].link.type = MM_SCENE_FRAME_GROUP;
    children[1].link.type = MM_SCENE_START_GROUP;
    children[1].link.slot = 1;
    chunks = mm_chunk_edit_access(&editor->edit);
    if (mm_chunk_find(&chunks, MM_SCENE_CHUNK, scene, &row) == MM_CHUNK_OK)
        for (i = 0; i < 2; ++i)
            children[i].had_previous = mm_chunk_child_exact(&chunks, row, children[i].link.slot, children[i].link.type,
                                                             &children[i].previous) == MM_CHUNK_OK;
    success = add_event_child(editor, &children[0], frames, groups) &&
              add_event_child(editor, &children[1], starts, groups) &&
              link_event_child(editor, scene, &children[0]) && link_event_child(editor, scene, &children[1]);
    for (i = 0; i < 2; ++i)
    {
        const SceneEventChild *child = &children[i];
        if (success && child->had_previous)
            mm_chunk_unlink(&editor->edit, MM_SCENE_CHUNK, scene, &child->previous);
        else if (!success && child->linked)
            mm_chunk_unlink(&editor->edit, MM_SCENE_CHUNK, scene, &child->link);
        else if (!success && child->created)
            mm_chunk_delete(&editor->edit, child->link.type, child->link.number);
    }
    return success;
}

int mm_scene_archive_write_events(const MMMovieArchiveEditor *editor, MMU32 scene, void *frames, void *starts,
                                   const MMSceneEventGroups *groups)
{
    const unsigned short one = 1;
    const int big = *(const unsigned char *)&one == 0;
    return mm_scene_valid_events(frames, big, 0, &groups->groups) &&
           mm_scene_valid_events(starts, big, 1, &groups->groups) &&
           write_event_pair(editor, scene, frames, starts, groups);
}

static MMU32 wire_group_size(void *group)
{
    return mm_scene_group_wire_size(group);
}

static int write_wire_group(void *group, int system, const MMStorageWriter *writer)
{
    const unsigned short one = 1;
    return mm_scene_group_write(group, system, *(const unsigned char *)&one == 0, writer);
}

int mm_scene_archive_write_groups(const MMMovieArchiveEditor *editor, MMU32 scene,
                                  MMGroup *frames, MMGroup *starts)
{
    MMSceneEventGroups groups;
    groups.groups = mm_scene_group_wire_services();
    groups.wire_size = wire_group_size;
    groups.write = write_wire_group;
    return mm_scene_archive_write_events(editor, scene, frames, starts, &groups);
}

int mm_scene_archive_write_tracks(const MMMovieArchiveEditor *editor, MMU32 scene,
                                  MMSceneTrack *frames, MMSceneTrack *starts)
{
    return mm_scene_archive_write_groups(editor, scene, &frames->rows, &starts->rows);
}

typedef struct SceneEventBytes
{
    const unsigned char *data;
    MMU32 size;
} SceneEventBytes;

static MMU32 event_bytes_size(void *group)
{
    return ((const SceneEventBytes *)group)->size;
}

static int write_event_bytes(void *group, int system, const MMStorageWriter *writer)
{
    const SceneEventBytes *bytes = (const SceneEventBytes *)group;
    (void)system;
    return writer->write_at(writer->context, 0, bytes->data, bytes->size);
}

static const MMSceneEventGroups encoded_groups = {{0}, event_bytes_size, write_event_bytes};

int mm_scene_archive_create(const MMMovieArchiveEditor *editor, const MMSceneState *state, MMU32 *number)
{
    unsigned char empty[MM_SCENE_EMPTY_GROUP_BYTES];
    SceneEventBytes events;
    int created, success;
    *number = 0xffffffffUL;
    events.data = empty;
    events.size = sizeof(empty);
    if (!mm_scene_encode_empty_group(editor->system, editor->big_endian, empty))
        return 0;
    created = editor->add(editor->context, MM_SCENE_CHUNK, MM_SCENE_HEADER_BYTES, number, NULL);
    success = created && mm_scene_archive_write(editor, *number, state) &&
              write_event_pair(editor, *number, &events, &events, &encoded_groups);
    if (!success && created)
        mm_chunk_delete(&editor->edit, MM_SCENE_CHUNK, *number);
    if (!success)
        *number = 0xffffffffUL;
    return success;
}

int mm_scene_archive_opening_background(const MMMovieArchiveEditor *editor, MMU32 scene, MMI32 first_frame,
                                        MMI32 source, MMU32 background)
{
    unsigned char empty[MM_SCENE_EMPTY_GROUP_BYTES], initial[MM_SCENE_BACKGROUND_GROUP_BYTES];
    SceneEventBytes frames, starts;
    frames.data = empty;
    frames.size = sizeof(empty);
    starts.data = initial;
    starts.size = sizeof(initial);
    return mm_scene_encode_empty_group(editor->system, editor->big_endian, empty) &&
           mm_scene_encode_background_group(editor->system, editor->big_endian, first_frame, source,
                                            background, initial) &&
           write_event_pair(editor, scene, &frames, &starts, &encoded_groups);
}
