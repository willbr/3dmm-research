#include "actor_archive_internal.h"
#include "mm/actor_path.h"
#include "sound_archive_internal.h"
#include "mm/actor_effect.h"
#include "mm/actor_math.h"
#include "mm/collections.h"
#include "mm/private_archive.h"
#include "mm/scene_data.h"
#include "mm/wide.h"
#include <stdlib.h>
#include <string.h>

#define ACTOR_TYPE 0x41435452UL
#define SCENE_TYPE 0x5343454eUL
#define EVENTS_TYPE 0x47474145UL
#define ROUTE_TYPE 0x50415448UL
#define THUMB_TYPE 0x5448554dUL
#define MATERIAL_TYPE 0x4d54524cUL

static MMActorEventTable *read_event_group(const MMMovieArchiveEditor *editor, MMU32 number)
{
    MMReadStream stream;
    void *group;
    MMActorEventServices services = mm_actor_events_services(NULL);
    return editor->read(editor->context, EVENTS_TYPE, number, &stream) &&
           mm_actor_read_events_stream(&stream, &services, &group) == MM_MOVIE_OK ? group : NULL;
}

MMActorEventTable *mm_actor_archive_read_event_draft(const MMMovieArchiveEditor *editor)
{
    return read_event_group(editor, 0);
}

MMActorEventTable *mm_actor_archive_read_event_group(const MMMovieArchiveEditor *editor, MMU32 actor, MMU32 *number)
{
    const MMChunkAccess chunks = mm_chunk_edit_access(&editor->edit);
    MMActorEventTable *group;
    MMU32 source;
    if (mm_chunk_link_number(&chunks, ACTOR_TYPE, actor, 0, EVENTS_TYPE, &source) != MM_CHUNK_OK)
        return NULL;
    group = read_event_group(editor, source);
    if (group && number)
        *number = source;
    return group;
}

typedef struct TrackWrite
{
    MMActorEventTable *group;
    int system;
} TrackWrite;

static int write_track_payload(void *p, const MMStorageWriter *writer)
{
    const TrackWrite *track = p;
    return mm_actor_events_write(track->group, track->system, 0, writer);
}

static int write_track(const MMMovieArchiveEditor *editor, MMActorEventTable *group, MMU32 *number,
                       const MMU32 *attach, int replace)
{
    MMStorageWriter writer;
    MMChunkChild link = {EVENTS_TYPE, 0, 0};
    TrackWrite track;
    MMU32 size = mm_actor_events_wire_size(group);
    if (!size)
        return 0;
    track.group = group;
    track.system = editor->system;
    if (replace)
        return editor->replace(editor->context, EVENTS_TYPE, *number, size, write_track_payload, &track);
    if (!editor->add(editor->context, EVENTS_TYPE, size, number, &writer))
        return 0;
    link.number = *number;
    return (!attach || mm_chunk_adopt(&editor->edit, ACTOR_TYPE, *attach, &link, 1) == MM_CHUNK_OK) &&
        write_track_payload(&track, &writer);
}

static int encode_track(const MMMovieArchiveEditor *editor, MMActorEventTable *group, MMU32 *number,
                        const MMU32 *attach, int replace)
{
    MMActorEventTable *wire;
    MMActorEventServices services = mm_actor_events_services(NULL);
    int result;
    wire = (MMActorEventTable *)mm_actor_write_events(group, &services);
    if (!wire)
        return 0;
    result = write_track(editor, wire, number, attach, replace);
    mm_actor_events_release(wire);
    return result;
}

int mm_actor_archive_write_event_group(const MMMovieArchiveEditor *editor, MMActorEventTable *group, MMU32 *number,
                                       const MMU32 *attach)
{
    return encode_track(editor, group, number, attach, 0);
}

int mm_actor_archive_write_route(const MMMovieArchiveEditor *editor, MMU32 actor, const void *points, MMU32 count)
{
    MMCollectionHeader header;
    MMStorageWriter writer;
    MMChunkChild route = {ROUTE_TYPE, 0, 0};
    return mm_actor_path_layout(count, editor->system, &header) &&
        editor->add(editor->context, route.type, header.header_bytes + header.first_bytes, &route.number, &writer) &&
        mm_chunk_adopt(&editor->edit, ACTOR_TYPE, actor, &route, 1) == MM_CHUNK_OK &&
        mm_actor_path_write_rows(points, &header, &writer);
}

int mm_actor_archive_write_stationary(const MMMovieArchiveEditor *editor, MMU32 actor, MMI32 frame,
                                      const unsigned short angles[3])
{
    MMActorStationaryTrack track;
    MMActorEventTable *group;
    MMU32 number;
    int result;
    group = mm_actor_events_create(NULL, 0, 0);
    if (!group)
        return 0;
    mm_actor_stationary_track(&track, frame, angles);
    result = mm_actor_events_insert(group, 0, sizeof(track.entrance), &track.entrance, &track.events[0]) &&
        mm_actor_events_insert(group, 1, sizeof(track.action), track.action, &track.events[1]) &&
        mm_actor_events_insert(group, 2, sizeof(track.step), &track.step, &track.events[2]) &&
        mm_actor_archive_write_route(editor, actor, &track.route, 1) &&
        mm_actor_archive_write_event_group(editor, group, &number, &actor);
    mm_actor_events_release(group);
    return result;
}

int mm_actor_archive_replace_event_group(const MMMovieArchiveEditor *editor, MMU32 actor, MMActorEventTable *group)
{
    MMChunkAccess chunks;
    MMU32 existing;
    chunks = mm_chunk_edit_access(&editor->edit);
    return mm_chunk_link_number(&chunks, ACTOR_TYPE, actor, 0, EVENTS_TYPE, &existing) == MM_CHUNK_OK &&
        encode_track(editor, group, &existing, NULL, 1);
}

static int rebind_events(const MMMovieArchiveEditor *editor, MMU32 actor,
                         const MMMovieEmbeddedArchive *materials, const MMU32 *scene)
{
    MMActorEventTable *events;
    MMActorEvent event;
    MMActorCostume costume;
    MMActorSound sound;
    MMChunkChild previous = {EVENTS_TYPE, 0, 0}, replacement = {EVENTS_TYPE, 0xffffffffUL, 0};
    MMU32 i, number;
    void *payload;
    int changed = 0, ok = 0;
    events = mm_actor_archive_read_event_group(editor, actor, &previous.number);
    if (!events)
        return 0;
    for (i = 0; i < events->rows.count; ++i)
    {
        memcpy(&event, mm_actor_events_fixed(events, i), sizeof(event));
        payload = mm_actor_events_payload(events, i, NULL);
        if (event.aet == MM_ACTOR_COSTUME)
        {
            memcpy(&costume, payload, sizeof(costume));
            if (costume.custom || costume.tag.sid != 0 || costume.tag.type != MATERIAL_TYPE)
                continue;
            number = costume.tag.number;
            if (!mm_movie_archive_embed_tag(materials, MM_ACTOR_CHUNK, actor, &costume.tag))
                goto done;
            if (costume.tag.number != number)
            {
                memcpy(payload, &costume, sizeof(costume));
                changed = 1;
            }
        }
        else if (scene && event.aet == MM_ACTOR_SOUND)
        {
            memcpy(&sound, payload, sizeof(sound));
            if (sound.tag.sid != 0)
                continue;
            number = sound.tag.number;
            if (!mm_movie_archive_sound_number(&editor->edit, *scene, sound.child, &number))
                goto done;
            if (sound.tag.number != number)
            {
                sound.tag.number = number;
                memcpy(payload, &sound, sizeof(sound));
                changed = 1;
            }
        }
    }
    if (changed)
    {
        if (!mm_actor_archive_write_event_group(editor, events, &replacement.number, NULL) ||
            mm_chunk_adopt(&editor->edit, ACTOR_TYPE, actor, &replacement, 1) != MM_CHUNK_OK)
        {
            if (replacement.number != 0xffffffffUL)
                mm_chunk_delete(&editor->edit, replacement.type, replacement.number);
            goto done;
        }
        mm_chunk_unlink(&editor->edit, ACTOR_TYPE, actor, &previous);
    }
    ok = 1;
done:
    mm_actor_events_release(events);
    return ok;
}

int mm_actor_archive_rebind_materials(const MMMovieArchiveEditor *editor, MMU32 actor,
                                     const MMMovieEmbeddedArchive *materials)
{
    return rebind_events(editor, actor, materials, NULL);
}

int mm_actor_archive_rebind_snapshot(const MMMovieArchiveEditor *editor, MMU32 scene, MMU32 actor,
                                     const MMMovieEmbeddedArchive *materials)
{
    MMActorHeader header;
    MMReadStream stream;
    const MMChunkAccess chunks = mm_chunk_edit_access(&editor->edit);
    MMU32 number;
    if (!editor->read(editor->context, MM_ACTOR_CHUNK, actor, &stream) || !mm_actor_read_header(&stream, &header))
        return 0;
    if (header.source_id == 0)
    {
        number = header.template_number;
        if (mm_actor_template_link(&chunks, actor, 0, 1, &header.template_number) != MM_CHUNK_OK)
            return 0;
        if (number != header.template_number &&
            !editor->put(editor->context, MM_ACTOR_CHUNK, actor, &header, sizeof(header)))
            return 0;
    }
    return rebind_events(editor, actor, materials, &scene);
}

static int replace_track(const MMMovieArchiveEditor *editor, MMU32 actor, MMU32 old, MMU32 events)
{
    MMChunkChild link = {EVENTS_TYPE, 0, 0};
    link.number = old;
    mm_chunk_unlink(&editor->edit, ACTOR_TYPE, actor, &link);
    link.number = events;
    return mm_chunk_adopt(&editor->edit, ACTOR_TYPE, actor, &link, 1) == MM_CHUNK_OK
        ? MM_ACTOR_EDIT_ARCHIVE_OK : MM_ACTOR_EDIT_ARCHIVE_LINK_EVENTS;
}

static int link_events(const MMMovieArchiveEditor *editor, MMU32 actor, MMU32 events)
{
    MMChunkAccess chunks;
    MMU32 old;
    chunks = mm_chunk_edit_access(&editor->edit);
    if (mm_chunk_link_number(&chunks, ACTOR_TYPE, actor, 0, EVENTS_TYPE, &old) != MM_CHUNK_OK)
        return MM_ACTOR_EDIT_ARCHIVE_READ_EVENTS;
    return replace_track(editor, actor, old, events);
}

int mm_actor_archive_install_events(const MMMovieArchiveEditor *editor, MMU32 actor, MMActorEventTable *events)
{
    MMU32 number;
    return mm_actor_archive_write_event_group(editor, events, &number, NULL) &&
           link_events(editor, actor, number) == MM_ACTOR_EDIT_ARCHIVE_OK;
}

int mm_actor_archive_import_events(MMPrivateArchive *candidate, MMU32 actor, MMPrivateArchive *source)
{
    MMMovieArchiveEditor editor = mm_private_archive_editor(candidate);
    MMU32 number;
    if (!mm_private_archive_copy(source, candidate, EVENTS_TYPE, 0, 0, &number))
        return MM_ACTOR_EDIT_ARCHIVE_COPY;
    return link_events(&editor, actor, number);
}

static int rewrite_track(const MMMovieArchiveEditor *editor, MMU32 actor,
                         int (*edit)(MMActorEventTable *, const void *), const void *changes)
{
    MMActorEventTable *runtime;
    MMU32 old, number;
    int result;
    runtime = mm_actor_archive_read_event_group(editor, actor, &old);
    if (!runtime)
        return MM_ACTOR_EDIT_ARCHIVE_READ_EVENTS;
    result = edit(runtime, changes);
    if (result == MM_ACTOR_EDIT_ARCHIVE_OK)
        result = mm_actor_archive_write_event_group(editor, runtime, &number, NULL)
            ? replace_track(editor, actor, old, number) : MM_ACTOR_EDIT_ARCHIVE_WRITE_EVENTS;
    mm_actor_events_release(runtime);
    return result;
}

static int replace_material(MMActorEventTable *group, const void *changes)
{
    MMActorEvent event;
    MMActorCostume costume = {0};
    MMU32 row;
    costume.tag.type = MATERIAL_TYPE;
    costume.tag.number = *(const MMU32 *)changes;
    for (row = group->rows.count; row > 0;)
    {
        --row;
        memcpy(&event, mm_actor_events_fixed(group, row), sizeof(event));
        if (event.aet == MM_ACTOR_COSTUME && !mm_actor_events_delete(group, row))
            return MM_ACTOR_EDIT_ARCHIVE_EDIT_EVENTS;
    }
    for (row = 0; row < group->rows.count; ++row)
    {
        memcpy(&event, mm_actor_events_fixed(group, row), sizeof(event));
        if (event.aet == MM_ACTOR_ADD)
        {
            event.aet = MM_ACTOR_COSTUME;
            if (!mm_actor_events_insert(group, ++row, sizeof(costume), &costume, &event))
                return MM_ACTOR_EDIT_ARCHIVE_EDIT_EVENTS;
        }
    }
    return MM_ACTOR_EDIT_ARCHIVE_OK;
}

int mm_actor_archive_set_material(const MMMovieArchiveEditor *editor, MMU32 actor, MMU32 material)
{
    return rewrite_track(editor, actor, replace_material, &material);
}

typedef struct Shape
{
    MMActorMatrix rotation;
    MMActorStretch stretch;
    int rotate, resize;
} Shape;

static int replace_shape(MMActorEventTable *group, const void *changes)
{
    const Shape *shape = (const Shape *)changes;
    MMActorEvent event;
    MMActorMatrix original, combined;
    MMActorStretch stretch;
    void *data;
    MMU32 row;
    for (row = 0; row < group->rows.count; ++row)
    {
        memcpy(&event, mm_actor_events_fixed(group, row), sizeof(event));
        if (shape->rotate && (event.aet == MM_ACTOR_ROTATE_FORWARD || event.aet == MM_ACTOR_ROTATE_HERE))
        {
            data = mm_actor_events_payload(group, row, NULL);
            memcpy(&original, data, sizeof(original));
            mm_matrix_multiply(&combined, &shape->rotation, &original);
            memcpy(data, &combined, sizeof(combined));
        }
        if (shape->resize && event.aet == MM_ACTOR_STRETCH)
        {
            data = mm_actor_events_payload(group, row, NULL);
            memcpy(&stretch, data, sizeof(stretch));
            stretch.rScaleX = mm_fixed_mul(stretch.rScaleX, shape->stretch.rScaleX);
            stretch.rScaleY = mm_fixed_mul(stretch.rScaleY, shape->stretch.rScaleY);
            stretch.rScaleZ = mm_fixed_mul(stretch.rScaleZ, shape->stretch.rScaleZ);
            memcpy(data, &stretch, sizeof(stretch));
        }
        if (event.aet == MM_ACTOR_ADD)
        {
            if (shape->rotate)
            {
                event.aet = MM_ACTOR_ROTATE_FORWARD;
                if (!mm_actor_events_insert(group, ++row, sizeof(shape->rotation), &shape->rotation, &event))
                    return MM_ACTOR_EDIT_ARCHIVE_EDIT_EVENTS;
            }
            if (shape->resize)
            {
                event.aet = MM_ACTOR_STRETCH;
                if (!mm_actor_events_insert(group, ++row, sizeof(shape->stretch), &shape->stretch, &event))
                    return MM_ACTOR_EDIT_ARCHIVE_EDIT_EVENTS;
            }
        }
    }
    return MM_ACTOR_EDIT_ARCHIVE_OK;
}

static int apply_shape(const MMMovieArchiveEditor *editor, MMU32 actor, const MMActorArchivePose *pose)
{
    Shape shape = {0};
    unsigned i;
    for (i = 0; i < 9; ++i)
    {
        float value = pose->rotation[i];
        if (!(value >= -32768.0f && value < 32768.0f))
            return MM_ACTOR_EDIT_ARCHIVE_RANGE;
        shape.rotate |= value != (i % 4 == 0 ? 1.0f : 0.0f);
        shape.rotation.m[i / 3][i % 3] = (MMI32)(value * 65536.0f);
    }
    for (i = 0; i < 3; ++i)
    {
        float value = pose->scale[i];
        if (!(value >= -32768.0f && value < 32768.0f))
            return MM_ACTOR_EDIT_ARCHIVE_RANGE;
        shape.resize |= value != 1.0f;
    }
    shape.stretch.rScaleX = (MMI32)(pose->scale[0] * 65536.0f);
    shape.stretch.rScaleY = (MMI32)(pose->scale[1] * 65536.0f);
    shape.stretch.rScaleZ = (MMI32)(pose->scale[2] * 65536.0f);
    return shape.rotate || shape.resize ? rewrite_track(editor, actor, replace_shape, &shape)
                                        : MM_ACTOR_EDIT_ARCHIVE_OK;
}

static int actor_slot(const MMChunkAccess *chunks, MMU32 scene, MMU32 actor, MMU32 *slot)
{
    MMChunkChild child;
    MMU32 position, i;
    if (mm_chunk_find(chunks, SCENE_TYPE, scene, &position) == MM_CHUNK_OK)
        for (i = 0; mm_chunk_child_at(chunks, position, i, &child) == MM_CHUNK_OK; ++i)
            if (child.type == ACTOR_TYPE && child.number == actor)
            {
                *slot = child.slot;
                return 1;
            }
    return 0;
}

static int find_actor_link(const MMMovieArchiveEditor *editor, MMU32 scene, MMI32 actor_id,
                           int strict, MMChunkChild *link, MMActorHeader *header)
{
    MMChunkAccess chunks;
    MMChunkChild child;
    MMU32 position, i;
    chunks = mm_chunk_edit_access(&editor->edit);
    if (mm_chunk_find(&chunks, SCENE_TYPE, scene, &position) != MM_CHUNK_OK)
        return MM_CHUNK_NOT_FOUND;
    for (i = 0; mm_chunk_child_at(&chunks, position, i, &child) == MM_CHUNK_OK; ++i)
    {
        if (child.type != ACTOR_TYPE)
            continue;
        if (!mm_actor_archive_read_actor(editor, child.number, header))
        {
            if (strict)
                return MM_CHUNK_BAD_FILE;
            continue;
        }
        if (header->actor_id == actor_id)
        {
            *link = child;
            return MM_CHUNK_OK;
        }
    }
    return MM_CHUNK_NOT_FOUND;
}

int mm_actor_archive_find(const MMMovieArchiveEditor *editor, MMU32 scene, MMI32 actor_id, MMU32 *actor)
{
    MMChunkChild link;
    MMActorHeader header;
    if (find_actor_link(editor, scene, actor_id, 0, &link, &header) != MM_CHUNK_OK)
        return 0;
    *actor = link.number;
    return 1;
}

int mm_actor_archive_read_actor(const MMMovieArchiveEditor *editor, MMU32 actor, MMActorHeader *header)
{
    MMReadStream stream;
    return editor->read(editor->context, ACTOR_TYPE, actor, &stream) && mm_actor_read_header(&stream, header);
}

static int copy_actor(const MMMovieArchiveEditor *editor, MMU32 actor, const MMActorHeader *header,
                      int share_track, const MMU32 *events, MMU32 *copy)
{
    MMChunkAccess chunks;
    MMChunkChild child;
    MMChunkEntry original;
    MMU32 position, i;
    if (!editor->add(editor->context, ACTOR_TYPE, sizeof(*header), copy, NULL) ||
        !editor->put(editor->context, ACTOR_TYPE, *copy, header, sizeof(*header)))
        return MM_ACTOR_EDIT_ARCHIVE_COPY;
    chunks = mm_chunk_edit_access(&editor->edit);
    if (mm_chunk_find(&chunks, ACTOR_TYPE, actor, &position) != MM_CHUNK_OK ||
        mm_chunk_at(&chunks, position, &original) != MM_CHUNK_OK)
        return MM_ACTOR_EDIT_ARCHIVE_CHILD;
    for (i = 0; i < original.child_count; ++i)
    {
        if (mm_chunk_child_at(&chunks, position, i, &child) != MM_CHUNK_OK)
            return MM_ACTOR_EDIT_ARCHIVE_CHILD;
        if (!share_track && (child.type == ROUTE_TYPE || child.type == EVENTS_TYPE))
            continue;
        if (events && child.type == EVENTS_TYPE && child.slot == 0)
            child.number = *events;
        if (mm_chunk_adopt(&editor->edit, ACTOR_TYPE, *copy, &child, 1) != MM_CHUNK_OK)
            return MM_ACTOR_EDIT_ARCHIVE_CHILD;
    }
    return MM_ACTOR_EDIT_ARCHIVE_OK;
}

int mm_actor_archive_copy_actor(const MMMovieArchiveEditor *editor, MMU32 actor, const MMActorHeader *header,
                                int share_track, MMU32 *copy)
{
    return copy_actor(editor, actor, header, share_track, NULL, copy);
}

static int read_bound_sound(MMActorEventTable *group, MMU32 row, const MMMovieSoundArchiveCue *cue, MMActorSound *sound)
{
    MMActorEvent event;
    memcpy(&event, mm_actor_events_fixed(group, row), sizeof(event));
    if (event.aet != MM_ACTOR_SOUND || event.nfrm != cue->frame)
        return 0;
    memcpy(sound, mm_actor_events_payload(group, row, NULL), sizeof(*sound));
    return sound->style == cue->style && sound->cel == cue->cel && (sound->queue != 0) == (cue->queue != 0);
}

static int sound_binding_ordinal(MMActorEventTable *track, const MMMovieSoundArchiveCue *cue, MMI32 local_source,
                                 MMU32 *ordinal)
{
    MMActorSound sound;
    MMU32 row;
    *ordinal = 0;
    for (row = 0; row < track->rows.count; ++row)
        if (read_bound_sound(track, row, cue, &sound))
        {
            if (!sound.tag.sid && cue->source == local_source && cue->child == sound.child)
                return 1;
            if (mm_sound_archive_match(cue, &sound.tag, sound.child, sound.queue))
                return 1;
            ++*ordinal;
        }
    return 0;
}

int mm_movie_archive_rebind_actor_sound(const MMMovieArchiveEditor *movie, MMU32 scene,
    const MMMovieArchiveEditor *source, MMU32 actor, const MMMovieArchiveEditor *events,
    MMI32 local_source, MMMovieSoundArchiveCue *cue)
{
    MMActorEventTable *track;
    MMActorSound sound;
    MMU32 ordinal, row, stored;
    int found = 0;
    if (!mm_actor_archive_find(movie, scene, cue->actor, &stored))
        return 0;
    track = events ? mm_actor_archive_read_event_draft(events) : mm_actor_archive_read_event_group(source, actor, NULL);
    if (!track)
        return 0;
    found = sound_binding_ordinal(track, cue, local_source, &ordinal);
    mm_actor_events_release(track);
    if (!found || !(track = mm_actor_archive_read_event_group(movie, stored, NULL)))
        return 0;
    found = 0;
    for (row = 0; row < track->rows.count; ++row)
        if (read_bound_sound(track, row, cue, &sound) && ordinal-- == 0)
        {
            cue->source = sound.tag.sid;
            cue->number = sound.tag.number;
            cue->child = sound.child;
            found = 1;
            break;
        }
    mm_actor_events_release(track);
    return found;
}

static int edit_sound(MMActorEventTable *group, const MMMovieSoundArchiveEdit *edit)
{
    const MMMovieSoundArchiveCue *cue = edit->cue;
    MMActorSound sound;
    MMU32 row;
    void *data;
    for (row = 0; row < group->rows.count; ++row)
    {
        if (!read_bound_sound(group, row, cue, &sound) ||
            !mm_sound_archive_match(cue, &sound.tag, sound.child, sound.queue))
            continue;
        data = mm_actor_events_payload(group, row, NULL);
        if (edit->remove)
            return mm_actor_events_delete(group, row);
        sound.volume = edit->volume;
        sound.loop = edit->loop;
        sound.queue = edit->queue;
        memcpy(data, &sound, sizeof(sound));
        return 1;
    }
    return 0;
}

int mm_actor_archive_edit_sound(const MMMovieArchiveEditor *editor, MMU32 scene, const MMMovieSoundArchiveEdit *edit)
{
    MMActorHeader header;
    MMChunkChild link;
    MMActorEventTable *group;
    MMU32 number, copy;
    int result;
    result = find_actor_link(editor, scene, edit->cue->actor, 1, &link, &header);
    if (result != MM_CHUNK_OK)
        return result == MM_CHUNK_BAD_FILE ? MM_SOUND_ARCHIVE_READ_ACTOR : MM_SOUND_ARCHIVE_READ_TRACK;
    group = mm_actor_archive_read_event_group(editor, link.number, NULL);
    if (!group)
        return MM_SOUND_ARCHIVE_READ_TRACK;
    result = MM_SOUND_ARCHIVE_OK;
    if (!edit_sound(group, edit))
        result = MM_SOUND_ARCHIVE_NO_CUE;
    else if (!mm_actor_archive_write_event_group(editor, group, &number, NULL))
        result = MM_SOUND_ARCHIVE_WRITE_TRACK;
    mm_actor_events_release(group);
    if (result != MM_SOUND_ARCHIVE_OK)
        return result;
    if (copy_actor(editor, link.number, &header, 1, &number, &copy) != MM_ACTOR_EDIT_ARCHIVE_OK)
        return MM_SOUND_ARCHIVE_COPY_ACTOR;
    mm_chunk_unlink(&editor->edit, SCENE_TYPE, scene, &link);
    link.number = copy;
    return mm_chunk_adopt(&editor->edit, SCENE_TYPE, scene, &link, 1) == MM_CHUNK_OK
        ? MM_SOUND_ARCHIVE_OK : MM_SOUND_ARCHIVE_LINK_ACTOR;
}

int mm_actor_archive_place(const MMMovieArchiveEditor *editor, const MMActorArchivePose *pose)
{
    MMChunkAccess chunks;
    MMActorHeader header;
    MMChunkChild actor = {ACTOR_TYPE, 0, 0}, thumb = {THUMB_TYPE, 0, 0};
    MMU32 copy, i;
    int result;
    chunks = mm_chunk_edit_access(&editor->edit);
    actor.number = pose->actor;
    if (!actor_slot(&chunks, pose->scene, pose->actor, &actor.slot))
        return MM_ACTOR_EDIT_ARCHIVE_SCENE;
    if (!mm_actor_archive_read_actor(editor, pose->actor, &header))
        return MM_ACTOR_EDIT_ARCHIVE_HEADER;
    for (i = 0; i < 3; ++i)
    {
        MMI32 translated;
        if (!mm_actor_offset_coordinate(mm_signed_word(header.translation[i]), pose->translation[i], &translated))
            return MM_ACTOR_EDIT_ARCHIVE_RANGE;
        header.translation[i] = (MMU32)translated;
    }
    result = mm_actor_archive_copy_actor(editor, pose->actor, &header, 1, &copy);
    if (result != MM_ACTOR_EDIT_ARCHIVE_OK)
        return result;
    if (pose->appearance && !pose->appearance(pose->context, copy))
        return MM_ACTOR_EDIT_ARCHIVE_APPEARANCE;
    result = apply_shape(editor, copy, pose);
    if (result != MM_ACTOR_EDIT_ARCHIVE_OK)
        return result;
    mm_chunk_unlink(&editor->edit, SCENE_TYPE, pose->scene, &actor);
    actor.number = copy;
    if (mm_chunk_adopt(&editor->edit, SCENE_TYPE, pose->scene, &actor, 1) != MM_CHUNK_OK)
        return MM_ACTOR_EDIT_ARCHIVE_LINK_ACTOR;
    chunks = mm_chunk_edit_access(&editor->edit);
    if (mm_chunk_link_number(&chunks, SCENE_TYPE, pose->scene, thumb.slot, thumb.type, &thumb.number) == MM_CHUNK_OK)
        mm_chunk_unlink(&editor->edit, SCENE_TYPE, pose->scene, &thumb);
    return MM_ACTOR_EDIT_ARCHIVE_OK;
}

typedef struct AnimationTrack
{
    MMPrivateArchive *candidate, *source;
    const MMMovieArchiveEditor *editor;
    const MMActorArchiveAnimation *edit;
} AnimationTrack;

static int install_animation_track(void *context, MMU32 actor)
{
    const AnimationTrack *track = (const AnimationTrack *)context;
    const MMMovieArchiveEditor *editor = track->editor;
    const MMActorArchiveAnimation *edit = track->edit;
    MMActorHeader header;
    MMChunkAccess chunks;
    MMChunkChild route = {ROUTE_TYPE, 0, 0};
    MMU32 replacement, events;
    chunks = mm_chunk_edit_access(&editor->edit);
    if (mm_chunk_link_number(&chunks, ACTOR_TYPE, actor, route.slot, route.type, &route.number) != MM_CHUNK_OK ||
        !mm_actor_archive_read_actor(editor, actor, &header) ||
        !mm_private_archive_copy(track->source, track->candidate, route.type, 0, 0, &replacement) ||
        !mm_private_archive_copy(track->source, track->candidate, EVENTS_TYPE, 0, 0, &events))
        return 0;
    mm_chunk_unlink(&editor->edit, ACTOR_TYPE, actor, &route);
    route.number = replacement;
    header.last_frame = edit->actor_last;
    return mm_chunk_adopt(&editor->edit, ACTOR_TYPE, actor, &route, 1) == MM_CHUNK_OK &&
        link_events(editor, actor, events) == MM_ACTOR_EDIT_ARCHIVE_OK &&
        editor->put(editor->context, ACTOR_TYPE, actor, &header, sizeof(header)) &&
        (!edit->appearance || edit->appearance(edit->context, track->candidate, actor));
}

int mm_actor_archive_install_track(const MMMovieArchiveEditor *editor, MMU32 actor, const MMActorTrack *track,
                                   MMI32 last)
{
    const MMChunkAccess chunks = mm_chunk_edit_access(&editor->edit);
    MMChunkChild route = {ROUTE_TYPE, 0, 0};
    MMActorHeader header;
    MMU32 events;
    if (!mm_actor_archive_read_actor(editor, actor, &header) ||
        mm_chunk_link_number(&chunks, ACTOR_TYPE, actor, route.slot, route.type, &route.number) != MM_CHUNK_OK ||
        !mm_actor_archive_write_event_group(editor, track->events, &events, NULL))
        return 0;
    mm_chunk_unlink(&editor->edit, ACTOR_TYPE, actor, &route);
    header.last_frame = last;
    return mm_actor_archive_write_route(editor, actor, track->route->storage.buffers[0].data, track->route->rows.count) &&
        link_events(editor, actor, events) == MM_ACTOR_EDIT_ARCHIVE_OK &&
        editor->put(editor->context, ACTOR_TYPE, actor, &header, sizeof(header));
}

MMI32 mm_actor_archive_animation_last(MMI32 scene_last, MMI32 previous_actor_last, MMI32 actor_last, MMI32 edited_last)
{
    if (previous_actor_last <= scene_last && actor_last > edited_last)
        edited_last = actor_last;
    return edited_last > scene_last ? edited_last : scene_last;
}

int mm_actor_archive_animate(MMPrivateArchive *candidate, MMPrivateArchive *source,
                             const MMActorArchiveAnimation *edit, int *scene_result)
{
    const float offset[3] = {0};
    static const float rotation[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    static const float scale[3] = {1, 1, 1};
    const MMMovieArchiveEditor editor = mm_private_archive_editor(candidate);
    AnimationTrack track;
    MMActorArchivePose pose;
    MMSceneState range;
    MMI32 last;
    int result;
    if (!mm_actor_archive_find(&editor, edit->scene, edit->actor_id, &pose.actor))
        return MM_ACTOR_EDIT_ARCHIVE_SCENE;
    track.candidate = candidate;
    track.source = source;
    track.editor = &editor;
    track.edit = edit;
    pose.scene = edit->scene;
    pose.translation = offset;
    pose.rotation = edit->rotation ? edit->rotation : rotation;
    pose.scale = edit->scale ? edit->scale : scale;
    pose.context = &track;
    pose.appearance = install_animation_track;
    result = mm_actor_archive_place(&editor, &pose);
    if (result != MM_ACTOR_EDIT_ARCHIVE_OK)
        return result;
    if (!mm_scene_archive_read_header(&editor, edit->scene, &range))
    {
        *scene_result = MM_SCENE_ARCHIVE_EDIT_READ_SCENE;
        return result;
    }
    last = mm_actor_archive_animation_last(range.lastFrame, edit->previous_actor_last, edit->actor_last, edit->edited_last);
    *scene_result = last > range.lastFrame
        ? mm_scene_archive_set_range(&editor, edit->scene, range.firstFrame, last)
        : MM_SCENE_ARCHIVE_EDIT_OK;
    return result;
}
