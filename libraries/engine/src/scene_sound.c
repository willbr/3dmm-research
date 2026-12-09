/* Scene sound packets converted from engine/scene.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/scene_sound.h"
#include "mm/frame_sound.h"
#include "mm/movie_sound.h"
#include "mm/sound_resource.h"
#include "mm/scene_track.h"
#include "mm/wide.h"
#include <stdlib.h>
#include <string.h>
typedef char scene_sound_header_must_be_16_bytes[sizeof(MMSceneSound) == 16 ? 1 : -1];
static MMI32 packet_size(MMI32 count, MMU32 stride)
{
    MMU32 bytes;
    if (count < 0 || (MMU32)count > (2147483631UL / stride))
        return 0;
    bytes = MM_SCENE_SOUND_HEADER_BYTES + (MMU32)count * stride;
    return (size_t)bytes == bytes ? (MMI32)bytes : 0;
}
MMI32 mm_scene_sound_size(MMI32 count)
{
    return packet_size(count, sizeof(MMSceneSoundTag));
}
MMI32 mm_scene_sound_wire_size(MMI32 count)
{
    return packet_size(count, MM_SCENE_SOUND_WIRE_TAG_BYTES);
}
MMI32 mm_scene_sound_span(const void *data, MMI32 bytes)
{
    MMSceneSound header;
    MMI32 span;
    if (!data || bytes < MM_SCENE_SOUND_HEADER_BYTES)
        return 0;
    memcpy(&header, data, sizeof(header));
    span = mm_scene_sound_size(header.ctagc);
    return span <= bytes ? span : 0;
}
static size_t record_offset(MMI32 i)
{
    return MM_SCENE_SOUND_HEADER_BYTES + (size_t)i * sizeof(MMSceneSoundTag);
}
void mm_scene_sound_get_tag(const MMSceneSound *p, MMI32 i, MMSceneSoundTag *tag)
{
    memcpy(tag, (const unsigned char *)p + record_offset(i), sizeof(*tag));
}
void mm_scene_sound_put_tag(MMSceneSound *p, MMI32 i, const MMSceneSoundTag *tag)
{
    memcpy((unsigned char *)p + record_offset(i), tag, sizeof(*tag));
}
void *mm_scene_sound_buffer_allocate(MMI32 bytes, int clear, const MMSceneSoundMemory *memory)
{
    const MMStorageAllocator *allocator = memory->allocator;
    void *data;
    if (bytes <= 0 || (size_t)bytes != (MMU32)bytes)
        return NULL;
    data = allocator ? allocator->resize(allocator->context, NULL, 0, (MMU32)bytes, MM_STORAGE_NORMAL)
                     : malloc((size_t)bytes);
    if (data && clear)
        memset(data, 0, (size_t)bytes);
    return data;
}
void mm_scene_sound_buffer_free(void *data, MMI32 bytes, const MMSceneSoundMemory *memory)
{
    const MMStorageAllocator *allocator = memory->allocator;
    if (!data)
        return;
    if (allocator)
        allocator->release(allocator->context, data, (MMU32)bytes);
    else
        free(data);
}
void mm_scene_sound_tag_close(MMSceneSoundTag *tag, const MMSceneSoundMemory *memory)
{
    if (!tag->tag.sid && tag->tag.cache)
        mm_tag_close(&tag->tag, memory->tags);
}
static void retain_bound_tag(const MMSceneSoundTag *tag, const MMSceneSoundMemory *memory)
{
    if (!tag->tag.sid && tag->tag.cache)
        mm_tag_dup(&tag->tag, memory->tags);
}
void mm_scene_sound_retain(const MMSceneSound *p, const MMSceneSoundMemory *memory)
{
    MMSceneSoundTag tag;
    MMI32 i;
    for (i = 0; i < p->ctagc; ++i)
    {
        mm_scene_sound_get_tag(p, i, &tag);
        retain_bound_tag(&tag, memory);
    }
}
int mm_scene_sound_dispose(MMSceneSound *p, const MMSceneSoundMemory *memory)
{
    MMSceneSoundTag tag;
    MMI32 i, count;
    int valid;
    if (!p)
        return 1;
    count = p->ctagc;
    valid = count >= 0 && count < MM_SCENE_SOUND_COUNT_LIMIT &&
            p->sty >= 0 && p->sty < MM_SCENE_SOUND_STYLE_LIMIT;
    if (valid)
        for (i = 0; i < count; ++i)
        {
            mm_scene_sound_get_tag(p, i, &tag);
            mm_scene_sound_tag_close(&tag, memory);
            mm_scene_sound_put_tag(p, i, &tag);
        }
    mm_scene_sound_buffer_free(p, mm_scene_sound_size(count), memory);
    return valid;
}
static void *allocate_packet(MMI32 bytes, const MMSceneSoundPacketServices *s)
{
    return s->memory ? mm_scene_sound_buffer_allocate(bytes, 0, s->memory) : s->allocate(s->context, bytes);
}
static void retain_tag(const MMSceneSoundTag *tag, const MMSceneSoundPacketServices *s)
{
    if (s->memory)
        retain_bound_tag(tag, s->memory);
    else
        s->retain(s->context, tag);
}

MMSceneSound *mm_scene_sound_allocate(MMI32 count, const MMSceneSoundPacketServices *s)
{
    MMI32 bytes = mm_scene_sound_size(count);
    return bytes ? (MMSceneSound *)allocate_packet(bytes, s) : NULL;
}
MMSceneSound *mm_scene_sound_make(MMI32 volume, MMI32 style, int loop, MMI32 count,
                                  const MMSceneSoundTag *records, const MMSceneSoundPacketServices *s)
{
    MMSceneSound *p = mm_scene_sound_allocate(count, s);
    MMI32 i;
    if (!p)
        return NULL;
    p->vlm = volume;
    p->sty = style;
    p->fLoop = loop != 0;
    p->ctagc = count;
    for (i = 0; i < count; ++i)
    {
        mm_scene_sound_put_tag(p, i, records + i);
        retain_tag(records + i, s);
    }
    return p;
}
MMSceneSound *mm_scene_sound_duplicate(const MMSceneSound *source,
                                                  const MMSceneSoundPacketServices *s)
{
    MMI32 bytes = mm_scene_sound_size(source->ctagc), i;
    MMSceneSound *p;
    MMSceneSoundTag tag;
    if (!bytes)
        return NULL;
    p = (MMSceneSound *)allocate_packet(bytes, s);
    if (!p)
        return NULL;
    memcpy(p, source, (size_t)bytes);
    for (i = 0; i < p->ctagc; ++i)
    {
        mm_scene_sound_get_tag(p, i, &tag);
        retain_tag(&tag, s);
    }
    return p;
}
static void copy_group_sound(MMSceneSound *p, const void *source, MMI32 bytes, int retain_tags,
                             const MMSceneSoundPacketServices *s)
{
    MMI32 i;
    MMSceneSoundTag tag;
    memcpy(p, source, (size_t)bytes);
    for (i = 0; i < p->ctagc; ++i)
    {
        mm_scene_sound_get_tag(p, i, &tag);
        if (!retain_tags)
        {
            tag.tag.cache = NULL;
            mm_scene_sound_put_tag(p, i, &tag);
        }
        else if (!tag.tag.sid)
            retain_tag(&tag, s);
    }
}
MMSceneSound *mm_scene_sound_group(void *group, MMI32 index, int retain_tags,
                                              const MMSceneSoundPacketServices *s)
{
    MMSceneSound *p;
    const void *source;
    MMI32 size = s->group_size(s->context, group, index), bytes;
    if (size < MM_SCENE_SOUND_HEADER_BYTES)
        return NULL;
    source = s->group_data(s->context, group, index);
    bytes = mm_scene_sound_span(source, size);
    if (bytes <= MM_SCENE_SOUND_HEADER_BYTES)
        return NULL;
    p = (MMSceneSound *)allocate_packet(bytes, s);
    if (p)
        copy_group_sound(p, s->group_data(s->context, group, index), bytes, retain_tags, s);
    return p;
}
MMSceneSound *mm_scene_sound_track(const MMSceneTrack *track, MMI32 index,
                                  const MMSceneSoundPacketServices *s)
{
    MMSceneSound *p;
    MMI32 size = 0, bytes;
    const void *source = mm_scene_track_payload(track, index, &size);
    bytes = mm_scene_sound_span(source, size);
    if (bytes <= MM_SCENE_SOUND_HEADER_BYTES)
        return NULL;
    p = (MMSceneSound *)allocate_packet(bytes, s);
    if (p)
        copy_group_sound(p, mm_scene_track_payload(track, index, NULL), bytes, 1, s);
    return p;
}
MMSceneSound *mm_scene_sound_append(const MMSceneSound *source, const MMSceneSoundTag *tag,
                                    const MMSceneSoundPacketServices *s)
{
    MMSceneSound *p;
    MMI32 bytes = mm_scene_sound_size(source->ctagc);
    if (!bytes)
        return NULL;
    p = mm_scene_sound_allocate(source->ctagc + 1, s);
    if (!p)
        return NULL;
    memcpy(p, source, (size_t)bytes);
    mm_scene_sound_put_tag(p, p->ctagc, tag);
    ++p->ctagc;
    retain_tag(tag, s);
    return p;
}
static MMU32 reverse(MMU32 n)
{
    return ((n & 255U) << 24) | ((n & 65280U) << 8) | ((n >> 8) & 65280U) | (n >> 24);
}
static MMU32 word(const unsigned char *p)
{
    MMU32 n;
    memcpy(&n, p, 4);
    return n;
}
static void put(unsigned char *p, MMU32 n)
{
    memcpy(p, &n, 4);
}
static MMU32 wire_word(const unsigned char *p, int swap)
{
    MMU32 n = word(p);
    return swap ? reverse(n) : n;
}
int mm_scene_sound_wire(const void *bytes, MMI32 size, int big_endian, MMSceneSoundWire *out)
{
    const unsigned short one = 1;
    const unsigned char *b = (const unsigned char *)bytes;
    const int swap = (*(const unsigned char *)&one == 0) != big_endian;
    MMI32 count, width;
    if (!b || size < MM_SCENE_SOUND_HEADER_BYTES)
        return 0;
    count = mm_signed_word(wire_word(b + 12, swap));
    if (count <= 0)
        return 0;
    width = mm_scene_sound_wire_size(count);
    if (!width || width > size)
        return 0;
    out->header.vlm = mm_signed_word(wire_word(b, swap));
    out->header.sty = mm_signed_word(wire_word(b + 4, swap));
    out->header.fLoop = mm_signed_word(wire_word(b + 8, swap));
    out->header.ctagc = count;
    out->records = b + MM_SCENE_SOUND_HEADER_BYTES;
    out->swap = swap;
    return 1;
}
void mm_scene_sound_wire_tag(const MMSceneSoundWire *wire, MMI32 i, MMU32 *child, MMTag *tag)
{
    const unsigned char *row = wire->records + (size_t)i * MM_SCENE_SOUND_WIRE_TAG_BYTES;
    *child = wire_word(row, wire->swap);
    tag->sid = mm_signed_word(wire_word(row + 4, wire->swap));
    tag->cache = NULL;
    tag->type = wire_word(row + 12, wire->swap);
    tag->number = wire_word(row + 16, wire->swap);
}
MMSceneSound *mm_scene_sound_decode(void *bytes, MMI32 size, int swap,
                                               const MMSceneSoundPacketServices *s)
{
    const unsigned short one = 1;
    unsigned char *b = (unsigned char *)bytes;
    MMSceneSoundWire wire;
    MMI32 width, i;
    MMSceneSoundTag tag = {0};
    MMSceneSound *p;
    if (!mm_scene_sound_wire(bytes, size, (*(const unsigned char *)&one == 0) != (swap != 0), &wire) ||
        !mm_scene_sound_size(wire.header.ctagc))
        return NULL;
    if (swap)
    {
        width = mm_scene_sound_wire_size(wire.header.ctagc);
        for (i = 0; i < width; i += 4)
            put(b + i, reverse(word(b + i)));
        wire.swap = 0;
    }
    p = mm_scene_sound_allocate(wire.header.ctagc, s);
    if (!p)
        return NULL;
    *p = wire.header;
    for (i = 0; i < p->ctagc; ++i)
    {
        mm_scene_sound_wire_tag(&wire, i, &tag.child, &tag.tag);
        mm_scene_sound_put_tag(p, i, &tag);
    }
    return p;
}
void *mm_scene_sound_encode(const MMSceneSound *p, MMI32 *size,
                                  const MMSceneSoundPacketServices *s)
{
    MMI32 width = mm_scene_sound_wire_size(p->ctagc), i;
    unsigned char *b, *q;
    MMSceneSoundTag tag;
    *size = 0;
    if (!width || !mm_scene_sound_size(p->ctagc))
        return NULL;
    b = (unsigned char *)allocate_packet(width, s);
    if (!b)
        return NULL;
    memcpy(b, p, 16);
    for (i = 0; i < p->ctagc; ++i)
    {
        mm_scene_sound_get_tag(p, i, &tag);
        q = b + MM_SCENE_SOUND_HEADER_BYTES + (size_t)i * MM_SCENE_SOUND_WIRE_TAG_BYTES;
        put(q, tag.child);
        put(q + 4, (MMU32)tag.tag.sid);
        put(q + 8, 0);
        put(q + 12, tag.tag.type);
        put(q + 16, tag.tag.number);
    }
    *size = width;
    return b;
}
static void enqueue_bound(MMFrameSoundQueue *queue, MMSoundOwner *sound, int loop, int queued,
                          MMI32 volume, int loop_tool, MMU32 start)
{
    MMFrameSoundRequest request = {0};
    request.sound = sound;
    request.style = mm_sound_owner_state(sound)->resource.style;
    request.loop = loop;
    request.queued = queued;
    request.volume = volume;
    request.priority = mm_sound_priority(request.style, loop_tool);
    request.offset = start;
    mm_frame_sound_queue_enqueue(queue, &request, 0);
}
void mm_scene_sound_audition_tag(const MMTag *tag, int loop, int queued, MMI32 volume,
                                 const MMSceneSoundPlayback *s)
{
    MMSoundOwner *sound = mm_tag_fetch_owned(tag, s->read_sound, mm_sound_owner_services(), 0, &s->tags);
    if (sound)
    {
        enqueue_bound(s->queue, sound, loop, queued, volume, loop, 0);
        mm_sound_owner_release(sound);
    }
}
static int resolve_bound(MMSceneSoundTag *tag, const MMSceneSoundPlayback *s)
{
    const MMMovieSoundServices movie = s->movie(s->context);
    return mm_movie_sound_resolve(&tag->tag, tag->child, MM_SOUND_NO_SCENE, NULL, &movie);
}
static MMSceneSound *playback_payload(const MMSceneTrack *track, MMI32 row, MMSceneSound *packet)
{
    return track ? mm_scene_track_payload(track, row, NULL) : packet;
}
static void play_packet(MMSceneSound *packet, const MMSceneTrack *track, MMI32 row, MMU32 start,
                        const MMSceneSoundPacketServices *s, const MMSceneSoundPlayback *bound)
{
    MMI32 i, priority;
    MMSceneSound *p = playback_payload(track, row, packet);
    int tool = p->fLoop != 0;
    void *sound;
    MMSceneSoundTag tag;
    for (i = 0; i < p->ctagc; ++i)
    {
        mm_scene_sound_get_tag(p, i, &tag);
        if (!tag.tag.sid)
        {
            int ready = bound ? resolve_bound(&tag, bound) : s->resolve(s->context, &tag);
            p = playback_payload(track, row, packet);
            mm_scene_sound_put_tag(p, i, &tag);
            if (!ready)
                continue;
        }
        sound = bound ? mm_tag_fetch_owned(&tag.tag, bound->read_sound, mm_sound_owner_services(), 0, &bound->tags)
                      : s->fetch(s->context, &tag);
        if (!sound)
            return;
        if (bound)
        {
            p = playback_payload(track, row, packet);
            enqueue_bound(bound->queue, sound, p->fLoop != 0, i != 0, p->vlm, tool, i == 0 ? start : 0);
            mm_sound_owner_release(sound);
        }
        else
        {
            priority = s->priority(s->context, sound, tool);
            s->enqueue(s->context, sound, p->fLoop != 0, i != 0, p->vlm, priority, i == 0 ? start : 0);
            s->release(s->context, sound);
        }
        p = playback_payload(track, row, packet);
    }
}
void mm_scene_sound_play(MMSceneSound *p, MMU32 start, const MMSceneSoundPacketServices *s)
{
    play_packet(p, NULL, 0, start, s, NULL);
}
void mm_scene_sound_play_bound(MMSceneSound *p, MMU32 start, const MMSceneSoundPlayback *s)
{
    play_packet(p, NULL, 0, start, NULL, s);
}
void mm_scene_sound_play_track(const MMSceneTrack *track, MMI32 row, MMU32 start, const MMSceneSoundPlayback *s)
{
    play_packet(NULL, track, row, start, NULL, s);
}
