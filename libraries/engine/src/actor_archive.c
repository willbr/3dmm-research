#include "actor_archive_internal.h"
#include "movie_session_internal.h"
#include "mm/actor_motion.h"
#include "mm/collections.h"
#include "mm/movie_sound.h"
#include "mm/rollcall_storage.h"
#include "mm/scene_data.h"
#include "mm/template_create.h"
#include "mm/wide.h"
#include <stdlib.h>
#include <string.h>

#define ACTOR_TYPE 0x41435452UL
#define SCENE_TYPE 0x5343454eUL
#define START_TYPE 0x47475354UL
#define THUMB_TYPE 0x5448554dUL
#define MOVIE_TYPE 0x4d564945UL
#define ROLLCALL_TYPE 0x47535420UL
#define FRAME_INVALID 2147483647L
#define FRAME_MIN (-2147483647L - 1L)

typedef struct SoundLink
{
    MMU32 source, copied, slot;
} SoundLink;

static int shift_frame(MMI32 *frame, MMWide delta)
{
    MMWide shifted;
    if (*frame == FRAME_INVALID)
        return 1;
    shifted = mm_wide_add(mm_wide_i32(*frame), delta);
    if (mm_wide_compare(shifted, mm_wide_i32(FRAME_MIN)) < 0 ||
        mm_wide_compare(shifted, mm_wide_i32(FRAME_INVALID)) >= 0)
        return 0;
    *frame = mm_signed_word(shifted.low);
    return 1;
}

static int map_source(const MMActorArchiveHost *host, MMI32 *source)
{
    if (*source > 0 && host->map_source && !host->map_source(host->source_map, *source, source))
        return MM_ACTOR_ARCHIVE_SOURCE;
    return MM_ACTOR_ARCHIVE_OK;
}

static int embed(const MMActorArchiveHost *host, MMU32 parent_type, MMU32 parent, MMU32 type,
                 MMU32 source, MMU32 *copied, MMU32 *slot)
{
    MMChunkAccess chunks;
    const MMMovieArchiveEditor *editor = host->destination;
    MMChunkChild link;
    if (!host->copy_asset(host->context, type, source, copied))
        return MM_ACTOR_ARCHIVE_COPY_ASSET;
    chunks = mm_chunk_edit_access(&editor->edit);
    if (!mm_movie_archive_next_child(&chunks, parent_type, parent, type, slot))
        return MM_ACTOR_ARCHIVE_SLOT;
    link.type = type;
    link.number = *copied;
    link.slot = *slot;
    if (mm_chunk_adopt(&editor->edit, parent_type, parent, &link, 1) != MM_CHUNK_OK)
        return parent_type == SCENE_TYPE ? MM_ACTOR_ARCHIVE_ADOPT_SOUND : MM_ACTOR_ARCHIVE_ADOPT_ASSET;
    return MM_ACTOR_ARCHIVE_OK;
}

static int retarget(const MMActorArchiveHost *host, MMU32 owner_type, MMU32 owner, MMTag *tag)
{
    MMU32 slot;
    if (tag->sid == 0)
        return embed(host, owner_type, owner, tag->type, tag->number, &tag->number, &slot);
    return map_source(host, &tag->sid);
}

/* Rewrite font references in the descriptor's original byte order. */
static MMU32 text_word(const unsigned char *bytes, int big)
{
    MMU32 value;
    int i;
    value = 0;
    for (i = 0; i < 4; ++i)
        value = (value << 8) | bytes[big ? i : 3 - i];
    return value;
}

static void put_text_word(unsigned char *bytes, MMU32 value, int big)
{
    int i;
    for (i = 0; i < 4; ++i)
    {
        bytes[big ? 3 - i : i] = (unsigned char)(value & 255U);
        value >>= 8;
    }
}

static int receive_text_descriptor(void *out, const MMReadStream *stream)
{
    return stream->length == MM_ACTOR_ARCHIVE_TEXT_BYTES && mm_read_exact(stream, 0, out, stream->length);
}

static int read_text_descriptor(const MMMovieArchiveEditor *editor, MMU32 text,
                                unsigned char bytes[MM_ACTOR_ARCHIVE_TEXT_BYTES], int *big)
{
    if (mm_movie_archive_visit_payload(editor, MM_TDT, text, receive_text_descriptor, bytes) <= 0)
        return MM_ACTOR_ARCHIVE_READ_TEXT;
    *big = bytes[0] == 0 && bytes[1] == 1;
    if (!*big && (bytes[0] != 1 || bytes[1] != 0))
        return MM_ACTOR_ARCHIVE_TEXT_ORDER;
    return MM_ACTOR_ARCHIVE_OK;
}

static int write_text_descriptor(const MMMovieArchiveEditor *editor, MMU32 text,
                                 const unsigned char bytes[MM_ACTOR_ARCHIVE_TEXT_BYTES])
{
    return editor->put(editor->context, MM_TDT, text, bytes, MM_ACTOR_ARCHIVE_TEXT_BYTES) &&
           mm_chunk_set_flag(&editor->edit, MM_TDT, text, MM_CHUNK_PACKED, 0) == MM_CHUNK_OK;
}

int mm_actor_archive_set_font_source(const MMMovieArchiveEditor *editor, MMU32 text_template, MMI32 source)
{
    const MMChunkAccess chunks = mm_movie_archive_chunks(editor);
    MMChunkEntry text;
    MMU32 parent, position;
    unsigned char bytes[MM_ACTOR_ARCHIVE_TEXT_BYTES];
    int big;
    if (mm_chunk_find(&chunks, MM_TMPL, text_template, &parent) != MM_CHUNK_OK ||
        mm_session_child(&chunks, parent, 0, MM_TDT, &text, &position) != MM_CHUNK_OK ||
        read_text_descriptor(editor, text.number, bytes, &big) != MM_ACTOR_ARCHIVE_OK)
        return 0;
    put_text_word(bytes + 8, (MMU32)source, big);
    if (text.flags & MM_CHUNK_PACKED)
        return write_text_descriptor(editor, text.number, bytes);
    return editor->patch(editor->context, MM_TDT, text.number, 8, bytes + 8, 4);
}

int mm_actor_archive_keep_text_font(const MMMovieArchiveEditor *editor, MMU32 previous, MMU32 replacement)
{
    const MMChunkAccess chunks = mm_movie_archive_chunks(editor);
    MMChunkChild font;
    unsigned char before[MM_ACTOR_ARCHIVE_TEXT_BYTES], after[MM_ACTOR_ARCHIVE_TEXT_BYTES];
    MMU32 old_text, new_text, source;
    int old_big, new_big;
    if (mm_chunk_link_number(&chunks, MM_TMPL, previous, 0, MM_TDT, &old_text) != MM_CHUNK_OK ||
        mm_chunk_link_number(&chunks, MM_TMPL, replacement, 0, MM_TDT, &new_text) != MM_CHUNK_OK ||
        read_text_descriptor(editor, old_text, before, &old_big) != MM_ACTOR_ARCHIVE_OK ||
        read_text_descriptor(editor, new_text, after, &new_big) != MM_ACTOR_ARCHIVE_OK)
        return 0;
    source = text_word(before + 8, old_big);
    font.type = text_word(before + 16, old_big);
    font.number = text_word(before + 20, old_big);
    if (!source &&
        (!mm_movie_archive_next_child(&chunks, MM_TMPL, replacement, font.type, &font.slot) ||
         mm_chunk_adopt(&editor->edit, MM_TMPL, replacement, &font, 0) != MM_CHUNK_OK))
        return 0;
    put_text_word(after + 8, source, new_big);
    put_text_word(after + 16, font.type, new_big);
    put_text_word(after + 20, font.number, new_big);
    return write_text_descriptor(editor, new_text, after);
}

static int retarget_template(const MMActorArchiveHost *host, MMU32 copied, MMActorHeader *header)
{
    MMChunkAccess chunks;
    const MMMovieArchiveEditor *editor = host->destination;
    MMU32 text;
    unsigned char bytes[MM_ACTOR_ARCHIVE_TEXT_BYTES];
    MMTag font;
    int big, result;
    if (header->source_id != 0)
        return map_source(host, &header->source_id);
    chunks = mm_movie_archive_chunks(editor);
    if (mm_actor_template_link(&chunks, copied, 0, 0, &header->template_number) != MM_CHUNK_OK)
        return MM_ACTOR_ARCHIVE_TEMPLATE;
    if (mm_chunk_link_number(&chunks, MM_TMPL, header->template_number, 0, MM_TDT, &text) != MM_CHUNK_OK)
        return MM_ACTOR_ARCHIVE_OK;
    result = read_text_descriptor(editor, text, bytes, &big);
    if (result != MM_ACTOR_ARCHIVE_OK)
        return result;
    font.sid = mm_signed_word(text_word(bytes + 8, big));
    font.cache = NULL;
    font.type = text_word(bytes + 16, big);
    font.number = text_word(bytes + 20, big);
    result = retarget(host, MM_TMPL, header->template_number, &font);
    if (result != MM_ACTOR_ARCHIVE_OK)
        return result;
    put_text_word(bytes + 8, (MMU32)font.sid, big);
    put_text_word(bytes + 20, font.number, big);
    if (!write_text_descriptor(editor, text, bytes))
        return MM_ACTOR_ARCHIVE_WRITE_TEXT;
    return MM_ACTOR_ARCHIVE_OK;
}

static int retarget_sound(const MMActorArchiveRequest *request, const MMActorArchiveHost *host,
                          MMArray *sounds, MMActorSound *sound)
{
    MMChunkAccess chunks;
    SoundLink *links, link;
    MMU32 first, end, middle;
    int result;
    if (sound->tag.sid != 0)
        return map_source(host, &sound->tag.sid);
    link.source = sound->tag.number;
    chunks = mm_chunk_edit_access(&host->source->edit);
    mm_chunk_link_number(&chunks, SCENE_TYPE, request->source_scene,
                         sound->child, MM_SOUND_CHUNK, &link.source);

    links = (SoundLink *)sounds->storage->buffers[0].data;
    first = 0;
    end = sounds->count;
    while (first < end)
    {
        middle = first + (end - first) / 2;
        if (links[middle].source < link.source)
            first = middle + 1;
        else
            end = middle;
    }
    if (first < sounds->count && links[first].source == link.source)
        link = links[first];
    else
    {
        result = embed(host, SCENE_TYPE, request->destination_scene, MM_SOUND_CHUNK,
                       link.source, &link.copied, &link.slot);
        if (result != MM_ACTOR_ARCHIVE_OK)
            return result;
        if (mm_array_insert(sounds, first, &link, 1) != MM_STORAGE_OK)
            return MM_ACTOR_ARCHIVE_MEMORY;
    }
    sound->tag.number = link.copied;
    sound->child = link.slot;
    return MM_ACTOR_ARCHIVE_OK;
}

static int retarget_events(const MMActorArchiveRequest *request, const MMActorArchiveHost *host,
                           MMU32 copied, MMWide delta, MMActorEventTable *events, MMArray *sounds)
{
    MMU32 i;
    MMActorEvent event;
    MMActorCostume costume;
    MMActorSound sound;
    void *fixed;
    int result;
    for (i = 0; i < events->rows.count; ++i)
    {
        fixed = mm_actor_events_fixed(events, i);
        memcpy(&event, fixed, sizeof(event));
        if (!shift_frame(&event.nfrm, delta))
            return MM_ACTOR_ARCHIVE_FRAME;
        memcpy(fixed, &event, sizeof(event));
        if (event.aet == MM_ACTOR_COSTUME)
        {
            memcpy(&costume, mm_actor_events_payload(events, i, NULL), sizeof(costume));
            if (costume.custom)
                continue;
            result = retarget(host, ACTOR_TYPE, copied, &costume.tag);
            if (result != MM_ACTOR_ARCHIVE_OK)
                return result;
            memcpy(mm_actor_events_payload(events, i, NULL), &costume, sizeof(costume));
        }
        else if (event.aet == MM_ACTOR_SOUND)
        {
            memcpy(&sound, mm_actor_events_payload(events, i, NULL), sizeof(sound));
            if (sound.no_sound)
                continue;
            result = retarget_sound(request, host, sounds, &sound);
            if (result != MM_ACTOR_ARCHIVE_OK)
                return result;
            memcpy(mm_actor_events_payload(events, i, NULL), &sound, sizeof(sound));
        }
    }
    return MM_ACTOR_ARCHIVE_OK;
}

int mm_actor_archive_transfer_events(const MMActorArchiveRequest *request, const MMActorArchiveHost *host,
                                     const MMMovieArchiveEditor *draft, MMU32 *actor, MMActorHeader *out)
{
    MMActorHeader header;
    MMU32 copied;
    MMWide delta;
    MMActorEventTable *events;
    const MMMovieArchiveEditor *editor = host->destination;
    MMCollectionStorage storage;
    MMArray sounds;
    int result;
    if (!mm_actor_archive_read_actor(host->source, request->actor, &header) ||
        !host->clone_actor(host->context, request->actor, &copied))
        return MM_ACTOR_ARCHIVE_CLONE;
    delta = mm_wide_subtract(mm_wide_i32(request->destination_frame), mm_wide_i32(request->source_frame));
    if (!shift_frame(&header.first_frame, delta) || !shift_frame(&header.last_frame, delta))
        return MM_ACTOR_ARCHIVE_FRAME;
    header.actor_id = request->actor_id;
    result = retarget_template(host, copied, &header);
    if (result != MM_ACTOR_ARCHIVE_OK)
        return result;
    if (!editor->put(editor->context, ACTOR_TYPE, copied, &header, sizeof(header)))
        return MM_ACTOR_ARCHIVE_WRITE_HEADER;
    events = draft ? mm_actor_archive_read_event_draft(draft) :
                     mm_actor_archive_read_event_group(host->source, request->actor, NULL);
    if (!events)
        return MM_ACTOR_ARCHIVE_READ_EVENTS;
    mm_storage_init(&storage, NULL);
    storage.min_grow[0] = sizeof(SoundLink) * 16;
    sounds.storage = &storage;
    sounds.width = sizeof(SoundLink);
    sounds.count = 0;
    sounds.free_count = -1;
    sounds.allocated = 0;
    sounds.trash_unused = 0;
    result = retarget_events(request, host, copied, delta, events, &sounds);
    mm_storage_dispose(&storage);
    if (result == MM_ACTOR_ARCHIVE_OK && !mm_actor_archive_replace_event_group(editor, copied, events))
        result = MM_ACTOR_ARCHIVE_WRITE_EVENTS;
    mm_actor_events_release(events);
    if (result != MM_ACTOR_ARCHIVE_OK)
        return result;
    *actor = copied;
    if (out)
        *out = header;
    return MM_ACTOR_ARCHIVE_OK;
}

int mm_actor_archive_transfer(const MMActorArchiveRequest *request, const MMActorArchiveHost *host,
                              MMU32 *actor, MMActorHeader *out)
{
    return mm_actor_archive_transfer_events(request, host, NULL, actor, out);
}

typedef struct StartAppend
{
    const MMMovieArchiveEditor *editor;
    MMU32 number, slot;
    MMI32 first_frame;
    int result;
} StartAppend;

static int write_start(void *context, const unsigned char *bytes, MMU32 count)
{
    StartAppend *start = context;
    const MMMovieArchiveEditor *editor = start->editor;
    MMStorageWriter writer;
    return editor->add(editor->context, START_TYPE, count, &start->number, &writer) &&
           writer.write_at(writer.context, 0, bytes, count);
}

static int append_start_actor(void *context, const MMReadStream *stream)
{
    StartAppend *start = context;
    start->result = mm_scene_append_start_actor(stream, start->editor->system, start->first_frame, start->slot,
                                               write_start, start);
    return 1;
}

static int register_scene(const MMMovieArchiveEditor *editor, const MMActorArchivePlacement *placement)
{
    MMChunkChild actor = {ACTOR_TYPE, 0, 0}, group = {START_TYPE, 0, 1}, thumb = {THUMB_TYPE, 0, 0};
    const MMU32 scene = placement->scene;
    MMChunkAccess chunks = mm_movie_archive_chunks(editor);
    StartAppend start;
    actor.number = placement->actor;
    if (!mm_movie_archive_next_child(&chunks, SCENE_TYPE, scene, actor.type, &actor.slot))
        return MM_ACTOR_REGISTER_SLOT;
    start.editor = editor;
    start.first_frame = placement->first_frame;
    start.slot = actor.slot;
    if (mm_chunk_link_number(&chunks, SCENE_TYPE, scene, group.slot, group.type, &group.number) != MM_CHUNK_OK ||
        mm_movie_archive_visit_payload(editor, group.type, group.number, append_start_actor, &start) <= 0)
        return MM_ACTOR_REGISTER_SCENE_READ;
    if (start.result == MM_MOVIE_BAD_FILE)
        return MM_ACTOR_REGISTER_SCENE_DATA;
    if (start.result == MM_MOVIE_MEMORY)
        return MM_ACTOR_REGISTER_MEMORY;
    if (start.result != MM_MOVIE_OK ||
        mm_chunk_adopt(&editor->edit, SCENE_TYPE, scene, &actor, 1) != MM_CHUNK_OK)
        return MM_ACTOR_REGISTER_SCENE_WRITE;
    mm_chunk_unlink(&editor->edit, SCENE_TYPE, scene, &group);
    group.number = start.number;
    if (mm_chunk_adopt(&editor->edit, SCENE_TYPE, scene, &group, 1) != MM_CHUNK_OK)
        return MM_ACTOR_REGISTER_SCENE_LINK;
    if (placement->invalidate_thumbnail)
    {
        chunks = mm_chunk_edit_access(&editor->edit);
        if (mm_chunk_link_number(&chunks, SCENE_TYPE, scene, thumb.slot, thumb.type, &thumb.number) == MM_CHUNK_OK)
            mm_chunk_unlink(&editor->edit, SCENE_TYPE, scene, &thumb);
    }
    return MM_ACTOR_REGISTER_OK;
}

static MMU32 removed_references(const MMI32 *actors, MMU32 count, MMI32 actor)
{
    MMU32 low = 0, high = count, end;
    while (low < high)
    {
        const MMU32 middle = low + (high - low) / 2;
        if (actors[middle] < actor)
            low = middle + 1;
        else
            high = middle;
    }
    for (end = low; end < count && actors[end] == actor; ++end)
        ;
    return end - low;
}

typedef struct RegisterRollCall
{
    const MMMovieArchiveEditor *editor;
    const MMActorArchiveName *name;
    const MMI32 *remove;
    MMU32 remove_count;
    MMRollCallTable *table;
    int replaced, result;
} RegisterRollCall;

static int receive_rollcall_update(void *context, const MMReadStream *stream)
{
    RegisterRollCall *read = context;
    const MMMovieArchiveEditor *editor = read->editor;
    const MMActorArchiveName *name = read->name;
    MMRollCallTable input;
    MMMemoryStream row;
    MMMovieActor actor;
    unsigned char bytes[MM_MOVIE_ACTOR_BYTES];
    MMU32 i, characters, references_removed;
    const void *text;
    int big;
    read->result = MM_ACTOR_REGISTER_MEMORY;
    if (mm_rollcall_table_init(&input, 0, editor->text_unit, editor->system, 0, NULL) != MM_STORAGE_OK)
        return 1;
    read->result = MM_ACTOR_REGISTER_ROLL_DATA;
    if (mm_rollcall_table_read(&input, stream, editor->convert_text, editor->context, &big) != MM_STORAGE_OK ||
        input.stride != MM_MOVIE_ACTOR_BYTES + 4)
        goto done;
    for (i = 0; i < input.count; ++i)
    {
        if (!mm_rollcall_table_name(&input, i, &text, &characters) ||
            !mm_rollcall_table_extra(&input, i, bytes) ||
            !mm_memory_stream_init(&row, bytes, sizeof(bytes)) ||
            mm_movie_read_actor(&row.stream, big, &actor, NULL) != MM_MOVIE_OK)
            goto done;
        references_removed = removed_references(read->remove, read->remove_count, actor.actor_id);
        if (references_removed)
        {
            read->replaced = 1;
            if (actor.reference_count <= 0 || (MMU32)actor.reference_count <= references_removed)
                continue;
            actor.reference_count -= (MMI32)references_removed;
        }
        if (name && name->replace_existing && actor.actor_id == name->actor.actor_id)
        {
            MMI32 references = actor.reference_count;
            actor = name->actor;
            actor.reference_count = references;
            text = name->text;
            characters = name->characters;
            read->replaced = 1;
        }
        mm_movie_write_actor(&actor, bytes, editor->big_endian);
        if (!mm_rollcall_table_add(read->table, text, characters, bytes))
        {
            read->result = MM_ACTOR_REGISTER_MEMORY;
            goto done;
        }
    }
    read->result = MM_ACTOR_REGISTER_OK;
done:
    mm_rollcall_table_dispose(&input);
    return 1;
}

static int write_rollcall(const MMMovieArchiveEditor *editor, MMU32 movie, const MMActorArchiveName *name,
                          const MMI32 *remove, MMU32 remove_count)
{
    const MMChunkAccess chunks = mm_movie_archive_chunks(editor);
    MMRollCallTable table;
    MMStorageWriter writer;
    MMChunkChild roll = {ROLLCALL_TYPE, 0, 0};
    MMU32 size;
    unsigned char bytes[MM_MOVIE_ACTOR_BYTES];
    int had_roll, result;
    RegisterRollCall read = {0};
    had_roll = mm_chunk_link_number(&chunks, MOVIE_TYPE, movie, roll.slot, roll.type, &roll.number) == MM_CHUNK_OK;
    if (!had_roll && !name)
        return MM_ACTOR_REGISTER_OK;
    if (mm_rollcall_table_init(&table, MM_MOVIE_ACTOR_BYTES, editor->text_unit, editor->system, 0, NULL) !=
        MM_STORAGE_OK)
        return MM_ACTOR_REGISTER_MEMORY;
    result = MM_ACTOR_REGISTER_OK;
    if (had_roll)
    {
        read.editor = editor;
        read.name = name;
        read.remove = remove;
        read.remove_count = remove_count;
        read.table = &table;
        result = mm_movie_archive_visit_payload(editor, roll.type, roll.number, receive_rollcall_update, &read) > 0 ?
            read.result : MM_ACTOR_REGISTER_ROLL_READ;
    }
    if (result != MM_ACTOR_REGISTER_OK)
        goto done;
    if (!read.replaced)
    {
        if (!name)
            goto done;
        mm_movie_write_actor(&name->actor, bytes, editor->big_endian);
        if (!mm_rollcall_table_add(&table, name->text, name->characters, bytes))
        {
            result = MM_ACTOR_REGISTER_MEMORY;
            goto done;
        }
    }
    size = mm_rollcall_table_wire_size(&table);
    if (had_roll)
        mm_chunk_unlink(&editor->edit, MOVIE_TYPE, movie, &roll);
    if (!size || !editor->add(editor->context, roll.type, size, &roll.number, &writer) ||
        mm_rollcall_table_write(&table, &writer, editor->big_endian) != MM_STORAGE_OK ||
        mm_chunk_adopt(&editor->edit, MOVIE_TYPE, movie, &roll, 1) != MM_CHUNK_OK)
        result = MM_ACTOR_REGISTER_ROLL_WRITE;
done:
    mm_rollcall_table_dispose(&table);
    return result;
}

int mm_actor_archive_register(const MMMovieArchiveEditor *editor, MMU32 movie,
                              const MMActorArchivePlacement *placement, const MMActorArchiveName *name)
{
    int result;
    if (placement)
    {
        result = register_scene(editor, placement);
        if (result != MM_ACTOR_REGISTER_OK)
            return result;
    }
    return write_rollcall(editor, movie, name, NULL, 0);
}

int mm_actor_archive_remove(const MMMovieArchiveEditor *editor, MMU32 scene, MMU32 actor)
{
    MMMovieArchiveRoot root;
    MMActorHeader header;
    return mm_movie_archive_ensure_root(editor, &root) == MM_MOVIE_SCENE_ARCHIVE_OK && !root.created &&
           mm_actor_archive_read_actor(editor, actor, &header) && mm_scene_archive_remove_actor(editor, scene, actor) &&
           write_rollcall(editor, root.number, NULL, &header.actor_id, 1) == MM_ACTOR_REGISTER_OK;
}

typedef struct SceneActorReferences
{
    const MMMovieArchiveEditor *editor;
    MMArray actors;
} SceneActorReferences;

static int collect_actor_reference(void *context, MMU32 actor)
{
    SceneActorReferences *references = context;
    MMActorHeader header;
    return mm_actor_archive_read_actor(references->editor, actor, &header) &&
           mm_array_add(&references->actors, &header.actor_id, NULL) == MM_STORAGE_OK;
}

static int compare_actor_ids(const void *left, const void *right)
{
    const MMI32 a = *(const MMI32 *)left, b = *(const MMI32 *)right;
    return (a > b) - (a < b);
}

int mm_actor_archive_remove_scene(const MMMovieArchiveEditor *editor, MMU32 movie, const MMChunkChild *scene)
{
    SceneActorReferences references = {0};
    MMCollectionStorage storage;
    int result = 0;
    if (scene->type != MM_SCENE_CHUNK)
        return 0;
    mm_storage_init(&storage, NULL);
    references.editor = editor;
    references.actors.storage = &storage;
    references.actors.width = sizeof(MMI32);
    references.actors.free_count = -1;
    if (!mm_scene_archive_visit_actors(editor, scene->number, &references, collect_actor_reference))
        goto done;
    if (references.actors.count)
    {
        qsort(storage.buffers[0].data, references.actors.count, sizeof(MMI32), compare_actor_ids);
        if (write_rollcall(editor, movie, NULL, (const MMI32 *)storage.buffers[0].data, references.actors.count) !=
            MM_ACTOR_REGISTER_OK)
            goto done;
    }
    result = mm_movie_archive_preserve_scene_assets(&editor->edit, scene->number) &&
             mm_chunk_unlink(&editor->edit, MM_MOVIE_CHUNK, movie, scene) == MM_CHUNK_OK;
done:
    mm_storage_dispose(&storage);
    return result;
}
