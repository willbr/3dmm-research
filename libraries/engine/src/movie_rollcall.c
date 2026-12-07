/* Movie roll-call editing converted from engine/movie.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/movie_rollcall.h"
#include "mm/wide.h"
MMTag mm_movie_rollcall_tag(const MMRollCallActor *row)
{
    MMTag tag;
    tag.sid = row->data.source_id;
    tag.cache = row->cache;
    tag.type = row->data.template_type;
    tag.number = row->data.template_number;
    return tag;
}
static void set_tag(MMRollCallActor *row, const MMTag *tag)
{
    row->data.source_id = tag->sid;
    row->cache = tag->cache;
    row->data.template_type = tag->type;
    row->data.template_number = tag->number;
}
MMI32 mm_movie_rollcall_find(const MMRollCallTable *table, MMI32 id, MMRollCallActor *row)
{
    MMU32 i;
    if (!table)
        return -1;
    for (i = 0; i < table->count; ++i)
    {
        if (mm_rollcall_table_extra(table, i, row) && row->data.actor_id == id)
            return (MMI32)i;
    }
    return -1;
}
int mm_movie_rollcall_get(const MMRollCallTable *table, MMI32 index, MMI32 *id, const void **name,
                         MMU32 *count, MMI32 *refs, MMTag *tag)
{
    MMRollCallActor row;
    if (!table || index < 0 || !mm_rollcall_table_extra(table, (MMU32)index, &row) ||
        !mm_rollcall_table_name(table, (MMU32)index, name, count))
        return 0;
    *id = row.data.actor_id;
    *refs = row.data.reference_count;
    if (tag)
        *tag = mm_movie_rollcall_tag(&row);
    return 1;
}
int mm_movie_rollcall_name(const MMRollCallTable *table, MMI32 id, const void **name, MMU32 *count)
{
    MMRollCallActor row;
    MMI32 index = mm_movie_rollcall_find(table, id, &row);
    return index != -1 && mm_rollcall_table_name(table, (MMU32)index, name, count);
}
int mm_movie_rollcall_rename(MMI32 id, const void *name, MMU32 count, const MMMovieRollCallServices *s)
{
    MMRollCallActor row;
    MMRollCallTable *table = &s->data->actors;
    MMI32 index = mm_movie_rollcall_find(table, id, &row);
    if (index == -1 || !mm_rollcall_table_rename(table, (MMU32)index, name, count))
        return 0;
    s->changed(s->context);
    return 1;
}
int mm_movie_rollcall_has(const MMRollCallTable *table, MMI32 index, MMU32 flag)
{
    MMRollCallActor row;
    return table && index >= 0 && mm_rollcall_table_extra(table, (MMU32)index, &row) &&
           (row.data.browser_flags & flag) != 0;
}
static int browser_kind(const MMRollCallActor *row, int props)
{
    return ((row->data.browser_flags & MM_MOVIE_PROP) != 0) == (props != 0);
}
MMI32 mm_movie_rollcall_browser_count(const MMRollCallTable *table, int props)
{
    MMRollCallActor row;
    MMU32 index;
    MMI32 count = 0;
    if (!table)
        return 0;
    for (index = 0; mm_rollcall_table_extra(table, index, &row); ++index)
        if (row.data.reference_count && browser_kind(&row, props))
            ++count;
    return count;
}
MMI32 mm_movie_rollcall_browser_row(const MMRollCallTable *table, int props, MMI32 thumbnail, MMI32 *id)
{
    MMRollCallActor row;
    MMU32 index;
    if (!table || thumbnail < 0)
        return -1;
    for (index = 0; mm_rollcall_table_extra(table, index, &row); ++index)
    {
        if (!row.data.reference_count || !browser_kind(&row, props))
            continue;
        if (!thumbnail)
        {
            if (id)
                *id = row.data.actor_id;
            return (MMI32)index;
        }
        --thumbnail;
    }
    return -1;
}
MMI32 mm_movie_rollcall_browser_thumbnail(const MMRollCallTable *table, int props, MMI32 id)
{
    MMRollCallActor row;
    MMU32 index;
    MMI32 thumbnail = 0;
    if (!table)
        return -1;
    for (index = 0; mm_rollcall_table_extra(table, index, &row); ++index)
    {
        int matches_kind = browser_kind(&row, props);
        if (row.data.actor_id == id)
            return matches_kind ? thumbnail : -1;
        if (matches_kind && row.data.reference_count)
            ++thumbnail;
    }
    return -1;
}
void mm_movie_rollcall_change_tag(MMI32 id, const MMTag *tag, const MMMovieRollCallServices *s)
{
    MMRollCallActor row;
    MMRollCallTable *table = &s->data->actors;
    MMI32 index = mm_movie_rollcall_find(table, id, &row);
    if (index == -1)
    {
        s->diagnostic(s->context, MM_ROLLCALL_NO_ACTOR);
        return;
    }
    set_tag(&row, tag);
    mm_rollcall_table_set_extra(table, (MMU32)index, &row);
}
int mm_movie_rollcall_add(void *actor, const void *name, MMU32 count, const MMMovieRollCallServices *s)
{
    MMRollCallActor row;
    MMTag old, fresh;
    MMRollCallTable *table = &s->data->actors;
    MMI32 index, id = s->actor_id(actor);
    if (!table->stride)
        return 0;
    if (id != -1)
    {
        index = mm_movie_rollcall_find(table, id, &row);
        if (index != -1)
        {
            row.data.reference_count = mm_signed_word((MMU32)row.data.reference_count + 1U);
            s->actor_tag(actor, &fresh);
            old = mm_movie_rollcall_tag(&row);
            if (mm_tag_compare(&old, &fresh, s->tags) != 0)
            {
                mm_tag_close(&old, s->tags);
                set_tag(&row, &fresh);
                mm_tag_dup(&fresh, s->tags);
            }
            mm_rollcall_table_set_extra(table, (MMU32)index, &row);
            s->changed(s->context);
            return 1;
        }
    }
    else
    {
        id = s->data->actorIdLimit;
        s->data->actorIdLimit = mm_signed_word((MMU32)id + 1U);
        s->set_actor_id(actor, id);
    }
    row.data.actor_id = s->actor_id(actor);
    row.data.browser_flags = 0;
    if (s->is_prop(actor))
    {
        row.data.browser_flags |= MM_MOVIE_PROP;
        if (s->is_text(actor))
            row.data.browser_flags |= MM_MOVIE_TEXT;
    }
    row.data.reference_count = 1;
    s->actor_tag(actor, &fresh);
    if (!mm_tag_open(&fresh, s->data->resources, NULL, s->tags))
        return 0;
    set_tag(&row, &fresh);
    if (!name || !mm_rollcall_table_add(table, name, count, &row))
    {
        mm_tag_close(&fresh, s->tags);
        return 0;
    }
    s->changed(s->context);
    return 1;
}
void mm_movie_rollcall_remove_id(MMI32 id, int delete_last, const MMMovieRollCallServices *s)
{
    MMRollCallActor row;
    MMTag tag;
    MMRollCallTable *table = &s->data->actors;
    MMI32 index = mm_movie_rollcall_find(table, id, &row);
    if (index == -1)
    {
        s->diagnostic(s->context, MM_ROLLCALL_BAD_REMOVE);
        return;
    }
    row.data.reference_count = mm_signed_word((MMU32)row.data.reference_count - 1U);
    if (row.data.reference_count < 0)
        s->diagnostic(s->context, MM_ROLLCALL_UNDERFLOW);
    if (delete_last && row.data.reference_count == 0)
    {
        tag = mm_movie_rollcall_tag(&row);
        mm_tag_close(&tag, s->tags);
        mm_rollcall_table_delete(table, (MMU32)index);
    }
    else
        mm_rollcall_table_set_extra(table, (MMU32)index, &row);
    if (row.data.reference_count == 0)
        s->changed(s->context);
}

void mm_movie_rollcall_remove(void *actor, int delete_last, const MMMovieRollCallServices *s)
{
    mm_movie_rollcall_remove_id(s->actor_id(actor), delete_last, s);
}
