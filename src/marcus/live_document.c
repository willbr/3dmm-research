#include "live_document.h"
#include "mm/scene_edit.h"
#include <stdio.h>
#include <string.h>

int marcus_scene_rows_init(MarcusSceneRows *rows, const MMStorageAllocator *allocator)
{
    rows->count = 0;
    return mm_storage_init(&rows->storage, allocator) == MM_STORAGE_OK;
}

void marcus_scene_rows_dispose(MarcusSceneRows *rows)
{
    mm_storage_dispose(&rows->storage);
    rows->count = 0;
}

int marcus_scene_rows_resize(MarcusSceneRows *rows, size_t count)
{
    if (count > (MM_STORAGE_LIMIT - 1) / sizeof(MarcusScene) ||
        mm_storage_ensure(&rows->storage, (MMU32)(count * sizeof(MarcusScene)), (MMU32)(count * sizeof(MMU32)), 0) !=
            MM_STORAGE_OK)
        return 0;
    rows->count = count;
    return 1;
}

int marcus_scene_rows_saved_thumbnail(const MarcusSceneRows *rows, const MarcusSceneRows *base, size_t index,
                                       const MMMoviePoseJournal *poses, const MMMovieActorTrackJournal *costumes,
                                       const MMMovieActorMembershipJournal *members, const MMMovieCameraJournal *cameras)
{
    const MarcusScene *scenes = (const MarcusScene *)rows->storage.buffers[0].data;
    const MarcusScene *original = (const MarcusScene *)base->storage.buffers[0].data;
    const MMMovieCameraEdit *edits;
    MMU32 scene, i, count;
    MMI32 first;
    if (index >= rows->count || index >= base->count || scenes[index].first_frame != original[index].first_frame)
        return 0;
    scene = (MMU32)scenes[index].chunk;
    first = (MMI32)scenes[index].first_frame;
    if (mm_movie_pose_journal_has_scene(poses, scene) || mm_movie_track_journal_has_scene(costumes, scene) ||
        mm_movie_membership_journal_started(members, scene, first))
        return 0;
    edits = mm_movie_camera_journal_find(cameras, scene, &count);
    for (i = 0; i < count; ++i)
        if (mm_scene_camera_frame(first, edits[i].frame) == first)
            return 0;
    return 1;
}

int marcus_scene_order_append(MMMovieSceneOrder *order, MMMovieSceneDefinitions *definitions,
                               const MarcusSceneRows *base, const MMPreviewLiveScene *definition)
{
    const MarcusScene *scenes = (const MarcusScene *)base->storage.buffers[0].data;
    const MMU32 *slots = (const MMU32 *)base->storage.buffers[1].data;
    MMMovieSceneOrder initial;
    MMMovieSceneSlot row;
    size_t i;
    int result = -1;
    if (order->ready)
        return mm_movie_scene_order_insert(order, definitions, order->count, definition);
    if (!mm_movie_scene_order_init(&initial, &order->storage.allocator))
        return -1;
    for (i = 0; i < base->count; ++i)
    {
        row.scene.number = (MMU32)scenes[i].chunk;
        row.scene.first_frame = (MMI32)scenes[i].first_frame;
        row.scene.last_frame = (MMI32)scenes[i].last_frame;
        row.scene.transition = (MMI32)scenes[i].transition;
        row.slot = slots[i];
        if (!mm_movie_scene_order_append(&initial, &row))
            goto done;
    }
    initial.ready = 1;
    result = mm_movie_scene_order_insert(&initial, definitions, initial.count, definition);
    if (result > 0)
    {
        const MMMovieSceneOrder previous = *order;
        *order = initial;
        initial = previous;
    }
done:
    mm_movie_scene_order_dispose(&initial);
    return result;
}

static const char *scene_name(const MarcusSceneRows *base, const MMMovieSceneSlot *row)
{
    const MarcusScene *scenes = (const MarcusScene *)base->storage.buffers[0].data;
    const MMU32 *slots = (const MMU32 *)base->storage.buffers[1].data;
    size_t i;
    for (i = 0; i < base->count; ++i)
        if ((MMU32)scenes[i].chunk == row->scene.number && slots[i] == row->slot)
            return scenes[i].name;
    return NULL;
}

int marcus_scene_rows_rebuild(MarcusSceneRows *rows, const MarcusSceneRows *base,
                              const MMMovieSceneOrder *order, const MMMovieRangeJournal *ranges)
{
    const MMMovieSceneSlot *ordered = mm_movie_scene_order_data(order);
    const MarcusScene *original = (const MarcusScene *)base->storage.buffers[0].data;
    const MMU32 *original_slots = (const MMU32 *)base->storage.buffers[1].data;
    MarcusScene *scenes;
    MMU32 *slots;
    size_t i;
    if (!marcus_scene_rows_resize(rows, order->ready ? order->count : base->count))
        return 0;
    scenes = (MarcusScene *)rows->storage.buffers[0].data;
    slots = (MMU32 *)rows->storage.buffers[1].data;
    for (i = 0; i < rows->count; ++i)
    {
        MarcusScene *scene = scenes + i;
        const MMMovieSceneRange *range;
        if (order->ready)
        {
            const MMMovieSceneSlot *row = ordered + i;
            const char *name = scene_name(base, row);
            memset(scene, 0, sizeof(*scene));
            if (name)
                memcpy(scene->name, name, sizeof(scene->name));
            else
                sprintf(scene->name, "Scene %lu", (unsigned long)(i + 1));
            scene->chunk = row->scene.number;
            scene->first_frame = row->scene.first_frame;
            scene->last_frame = row->scene.last_frame;
            scene->transition = row->scene.transition;
            slots[i] = row->slot;
        }
        else
        {
            *scene = original[i];
            slots[i] = original_slots[i];
        }
        range = mm_movie_range_journal_find(ranges, (MMU32)scene->chunk);
        if (range)
        {
            scene->first_frame = range->first;
            scene->last_frame = range->last;
        }
    }
    return 1;
}

int marcus_live_document_mount_boards(const MarcusBoardStore *store, const MarcusLiveDocumentServices *s)
{
    const MarcusStoredBoard *boards = marcus_board_store_data(store);
    MMU32 i;
    for (i = 0; i < store->count; ++i)
        if (boards[i].source && !s->mount(s->context, boards[i].source, marcus_stored_board_file(boards + i)))
            return 0;
    return 1;
}

static int mount_edit_sources(const MarcusLiveDocument *doc, const MarcusLiveDocumentServices *s)
{
    const MMMovieActorMembership *actors = mm_movie_membership_journal_data(doc->definitions.members);
    const MMMovieActorTextEdit *texts = mm_movie_text_journal_data(doc->texts);
    const MMMovieActorTrackEdit *tracks = mm_movie_track_journal_data(doc->tracks);
    MMU32 i;
    if (!s->resources(s->context))
        return 0;
    if ((doc->definitions.members->additions ||
         mm_movie_scene_definitions_uses_source(doc->definitions.scenes, doc->retail_source)) &&
        !s->retail(s->context))
        return 0;
    if (!marcus_live_document_mount_boards(doc->boards, s))
        return 0;
    for (i = 0; i < doc->definitions.members->count; ++i)
        if (actors[i].membership == MM_ACTOR_MEMBERSHIP_ADDED && actors[i].kind == MM_MOVIE_ACTOR_SOURCE &&
            actors[i].draft.source.file && !s->mount(s->context, actors[i].actor.source, actors[i].draft.source.file))
            return 0;
    for (i = 0; i < doc->texts->count; ++i)
        if (!s->mount(s->context, texts[i].source, texts[i].file))
            return 0;
    for (i = 0; i < doc->tracks->count; ++i)
        if (!s->mount(s->context, tracks[i].source, tracks[i].file))
            return 0;
    return 1;
}

int marcus_live_document_apply(const MarcusLiveDocument *doc, const MarcusLiveDocumentServices *s,
                               MarcusSceneRows *scenes, const MarcusSceneRows *base,
                               MarcusActorNames *names, const MarcusActorNames *base_names)
{
    MMMovieLiveDefinitions definitions = doc->definitions;
    MMPreviewLiveDefinitions preview = mm_movie_definitions_preview(&definitions);
    const MMMovieActorMembership *actors = mm_movie_membership_journal_data(definitions.members);
    MMU32 i;
    MarcusActorNames staged;
    int status = MARCUS_LIVE_DOCUMENT_MEMORY;
    if (!mount_edit_sources(doc, s) || !s->install(s->context, &preview))
        return MARCUS_LIVE_DOCUMENT_FAILED;
    if (!marcus_actor_names_init(&staged, &names->storage.allocator))
        return MARCUS_LIVE_DOCUMENT_MEMORY;
    if (!marcus_actor_names_copy(&staged, base_names))
        goto done;
    for (i = 0; i < definitions.members->count; ++i)
        if (actors[i].membership == MM_ACTOR_MEMBERSHIP_ADDED && actors[i].kind == MM_MOVIE_ACTOR_SOURCE &&
            !marcus_actor_names_set(&staged, actors[i].actor.actor_id, actors[i].draft.source.name,
                                    strlen(actors[i].draft.source.name)))
            goto done;
    if (!s->text_names(s->context, doc->texts, &staged))
        status = MARCUS_LIVE_DOCUMENT_FAILED;
    else if (marcus_scene_rows_rebuild(scenes, base, doc->order, doc->ranges))
    {
        marcus_actor_names_swap(names, &staged);
        status = MARCUS_LIVE_DOCUMENT_OK;
    }
done:
    marcus_actor_names_dispose(&staged);
    return status;
}
