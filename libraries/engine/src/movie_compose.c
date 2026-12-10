/* Movie composition converted from engine/movie.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/movie_compose.h"
#include "mm/chunk_copy.h"
#include "mm/movie_archive_edit.h"
#include "mm/movie_rollcall.h"
#include "mm/movie_save.h"
#include "mm/movie_session.h"
#include "mm/movie_sound_archive.h"
#include "mm/movie_sound.h"
#include "mm/actor_archive.h"
#include "mm/actor_data.h"
#include "mm/scene_data.h"
#include "mm/scene_thumbnail.h"
#include "mm/wide.h"
#include <string.h>

static MMArchiveWriter compose_writer(void *resources, const MMMovieComposeServices *s)
{
    return s->archive ? s->archive(resources) : mm_resource_cache_writer(resources);
}

static void *compose_reader(void *resources, const MMMovieComposeServices *s)
{
    return s->archive_context ? s->archive_context(resources) : mm_resource_cache_reader(resources);
}

int mm_composite_scene(const MMCompositeMovie *state, MMU32 index, MMComposeScene *out)
{
    if (index >= state->scene_count)
        return 0;
    memcpy(out, state->rows.buffers[0].data + index * sizeof(*out), sizeof(*out));
    return 1;
}

int mm_composite_movie(const MMCompositeMovie *state, MMU32 index, MMComposeMovie *out)
{
    if (index >= state->movie_count)
        return 0;
    memcpy(out, state->rows.buffers[1].data + index * sizeof(*out), sizeof(*out));
    return 1;
}

static MMArray scene_array(MMCompositeMovie *state)
{
    MMArray array = {NULL, sizeof(MMComposeScene), 0, -1, 0, 0};
    array.storage = &state->rows;
    array.count = state->scene_count;
    return array;
}

static void put_scene(MMCompositeMovie *state, MMU32 index, const MMComposeScene *row)
{
    memcpy(state->rows.buffers[0].data + index * sizeof(*row), row, sizeof(*row));
}

int mm_composite_move_scene(MMCompositeMovie *state, MMU32 from, MMU32 before)
{
    MMArray array = scene_array(state);
    return mm_array_move(&array, from, before) == MM_STORAGE_OK;
}

int mm_composite_remove_scene(MMCompositeMovie *state, MMU32 index)
{
    MMComposeScene scene;
    if (!mm_composite_scene(state, index, &scene) || scene.deleted ||
        !mm_composite_move_scene(state, index, state->scene_count))
        return 0;
    scene.deleted = 1;
    put_scene(state, state->scene_count - 1, &scene);
    return 1;
}

int mm_composite_set_transition(MMCompositeMovie *state, MMU32 index, MMI32 transition)
{
    MMComposeScene scene;
    if (!mm_composite_scene(state, index, &scene))
        return 0;
    scene.transition = transition;
    put_scene(state, index, &scene);
    return 1;
}

void mm_composite_empty(MMCompositeMovie *state, void (*release)(void *), void (*release_thumbnail)(void *))
{
    MMComposeScene scene;
    MMComposeMovie movie;
    while (state->scene_count)
    {
        mm_composite_scene(state, state->scene_count - 1, &scene);
        --state->scene_count;
        release_thumbnail(scene.thumbnail);
    }
    while (state->movie_count)
    {
        mm_composite_movie(state, state->movie_count - 1, &movie);
        --state->movie_count;
        release(movie.resources);
    }
    if (state->rows.allocator.resize)
        mm_storage_dispose(&state->rows);
    memset(state, 0, sizeof(*state));
}

static const MMStorageAllocator *compose_allocator(const MMMovieComposeServices *s)
{
    return s->allocator.resize || s->allocator.release ? &s->allocator : NULL;
}
static int scene_link(const MMChunkEdit *edit, MMU32 movie, MMU32 slot, MMU32 *number)
{
    const MMChunkAccess chunks = mm_chunk_edit_access(edit);
    return mm_chunk_link_number(&chunks, MM_MOVIE_CHUNK, movie, slot, MM_SCENE_CHUNK, number) == MM_CHUNK_OK;
}

typedef struct ComposeThumbnail
{
    const MMMovieComposeServices *services;
    void *bitmap;
} ComposeThumbnail;

static int receive_thumbnail(void *context, const MMReadStream *stream)
{
    ComposeThumbnail *thumbnail = context;
    const MMMovieComposeServices *s = thumbnail->services;
    thumbnail->bitmap = s->decode_thumbnail(s->context, stream);
    return thumbnail->bitmap != NULL;
}

static void *read_thumbnail(MMU32 scene, const MMSceneIO *io, const MMMovieComposeServices *s)
{
    MMChunkAccess chunks;
    ComposeThumbnail thumbnail;
    MMU32 number;
    int decoded;
    if (io->graph)
        io->graph->access(io->graph->context, &chunks);
    else
        chunks = mm_chunk_edit_access(&io->archive->edit);
    if (mm_scene_thumbnail_link(&chunks, scene, &number) != MM_CHUNK_OK)
    {
        s->diagnostic(s->context, MM_COMPOSE_MISSING_THUMBNAIL);
        return NULL;
    }
    thumbnail.services = s;
    thumbnail.bitmap = NULL;
    if (io->graph)
        mm_movie_graph_chunk_payload(io->graph, MM_SCENE_THUMBNAIL_TYPE, number,
                                     receive_thumbnail, &thumbnail, &decoded);
    else
        mm_chunk_read_payload(io->archive->payloads, io->context, MM_SCENE_THUMBNAIL_TYPE, number,
                              receive_thumbnail, &thumbnail, &decoded);
    return thumbnail.bitmap;
}

typedef struct ComposeAdd
{
    const MMMovieComposeServices *services;
    MMCompositeMovie *state;
    MMI32 *insertion;
} ComposeAdd;

static int add_in_scope(void *context, const MMMovieSceneServices *scenes)
{
    const ComposeAdd *request = context;
    const MMMovieComposeServices *s = request->services;
    const MMMovieState *data = scenes->movie;
    MMCompositeMovie *state = request->state;
    MMI32 *insertion = request->insertion;
    MMArray array = scene_array(state);
    MMI32 inserted = 0, count = data->sceneCount;
    MMU32 position;
    MMComposeScene scene = {0};
    MMComposeMovie movie;
    MMChunkEdit edit;
    MMArchiveWriter archive;
    MMMovieSessionGraph graph;
    MMSceneIO io;
    if (count < 0 || *insertion < 0 || (MMU32)*insertion > state->scene_count ||
        (MMU32)count > (MM_STORAGE_LIMIT - 1) / sizeof(scene) - state->scene_count ||
        state->movie_count >= (MM_STORAGE_LIMIT - 1) / sizeof(movie))
        return 0;
    if ((s->temporary_before_save && !mm_movie_scene_temporary(scenes)) || !mm_movie_scene_autosave(scenes))
        return 0;
    if (!state->rows.allocator.resize && mm_storage_init(&state->rows, compose_allocator(s)) != MM_STORAGE_OK)
        return 0;
    if (mm_storage_ensure(&state->rows, (state->scene_count + (MMU32)count) * sizeof(scene),
                          (state->movie_count + 1) * sizeof(movie), 0) != MM_STORAGE_OK)
        goto fail;
    movie.resources = data->resources;
    movie.number = data->movieNumber;
    movie.actor_limit = data->actorIdLimit;
    if (count)
    {
        edit = mm_movie_scene_editor(movie.resources, scenes);
        archive = compose_writer(movie.resources, s);
        mm_movie_bound_graph(movie.resources, &graph, &scenes->session);
        io = mm_scene_graph_io(compose_reader(movie.resources, s), &archive, &s->titles, &graph);
    }
    position = (MMU32)*insertion;
    scene.movie = (MMI32)state->movie_count;
    while (inserted < count)
    {
        if (!scene_link(&edit, movie.number, (MMU32)inserted, &scene.number))
        {
            s->diagnostic(s->context, MM_COMPOSE_MISSING_SCENE);
            goto fail;
        }
        scene.child = (MMU32)inserted;
        if (inserted != scenes->state->index)
        {
            if (!mm_scene_transition_read(scene.number, data->title.unit, &scene.transition, &io))
                goto fail;
            scene.thumbnail = read_thumbnail(scene.number, &io, s);
            if (!scene.thumbnail)
                goto fail;
        }
        else
        {
            void *open = scenes->state->open;
            scene.transition = scenes->owners.state(scenes->owners.context, open)->data.transition;
            scene.thumbnail = s->thumbnail(open);
            if (!scene.thumbnail)
                goto fail;
            s->retain_thumbnail(scene.thumbnail);
        }
        if (mm_array_insert(&array, position + (MMU32)inserted, &scene, 1) != MM_STORAGE_OK)
        {
            s->release_thumbnail(scene.thumbnail);
            goto fail;
        }
        ++inserted;
    }
    s->retain_cache(movie.resources);
    memcpy(state->rows.buffers[1].data + state->movie_count * sizeof(movie), &movie, sizeof(movie));
    ++state->movie_count;
    state->scene_count = array.count;
    *insertion += inserted;
    return 1;
fail:
    while (inserted > 0)
    {
        --inserted;
        position = (MMU32)(*insertion + inserted);
        memcpy(&scene, state->rows.buffers[0].data + position * sizeof(scene), sizeof(scene));
        s->release_thumbnail(scene.thumbnail);
    }
    if (array.count > state->scene_count)
        mm_array_delete(&array, (MMU32)*insertion, array.count - state->scene_count);
    if (!state->movie_count)
        mm_composite_empty(state, s->release_cache, s->release_thumbnail);
    return 0;
}

int mm_movie_compose_add(MMCompositeMovie *state, MMI32 *insertion, const MMMovieComposeServices *s)
{
    ComposeAdd request;
    request.services = s;
    request.state = state;
    request.insertion = insertion;
    return s->with_scenes(s->context, add_in_scope, &request);
}
typedef struct ComposeReference
{
    MMU32 type, number;
} ComposeReference;

typedef struct ComposeAssets
{
    MMChunkEndpoint source, destination;
} ComposeAssets;

static int copy_reference(void *context, const MMTag *tag, MMU32 *copied, int *created)
{
    const ComposeAssets *assets = context;
    return mm_chunk_copy_reference(&assets->source, &assets->destination, tag->type, tag->number,
                                   copied, created) == MM_CHUNK_OK;
}

static int rebind(const MMChunkChild *node, const MMArchiveWriter *archive,
                  const MMMovieEmbeddedArchive *assets, void *destination, const MMMovieSessionGraph *graph,
                  unsigned text_unit, const MMMovieComposeServices *s)
{
    MMMovieArchiveFile file;
    MMMovieArchiveEditor editor;
    int ok;
    if (!mm_movie_archive_file_init(&file, destination, archive, &s->titles, graph))
        return 0;
    editor = mm_movie_archive_file_editor(&file, text_unit, s->rollcall.reader.convert);
    ok = node->type == MM_SCENE_CHUNK ? mm_movie_archive_rebind_backgrounds(&editor, assets, node->number)
                                     : mm_actor_archive_rebind_materials(&editor, node->number, assets);
    mm_movie_archive_file_clear(&file);
    return ok;
}

static int remap(MMU32 movie, MMI32 offset, ComposeAssets *imports, const MMMovieSceneServices *scenes,
                 const MMMovieComposeServices *s)
{
    MMChunkWalk walk;
    MMCollectionStorage visited;
    MMArray ids;
    MMChunkChild node, parent;
    ComposeReference reference;
    MMU32 flags, i;
    int actor, background;
    void *resources = scenes->movie->resources;
    void *destination = compose_reader(resources, s);
    const MMArchiveWriter archive = compose_writer(resources, s);
    const MMChunkGraph graph = mm_chunk_edit_graph(&archive.edit);
    MMMovieEmbeddedArchive assets = {0};
    MMMovieSessionGraph reader;
    int ok = 0;
    assets.context = imports;
    assets.copy_reference = copy_reference;
    assets.edit = archive.edit;
    if (imports || offset > 0)
        mm_movie_bound_graph(resources, &reader, &scenes->session);
    if (mm_storage_init(&visited, compose_allocator(s)) != MM_STORAGE_OK)
        return 0;
    memset(&ids, 0, sizeof(ids));
    ids.storage = &visited;
    ids.width = sizeof(reference);
    ids.free_count = -1;
    if (mm_chunk_walk_init(&walk, compose_allocator(s)) != MM_CHUNK_OK)
        goto storage;
    if (mm_chunk_walk_reset(&walk, &graph, MM_MOVIE_CHUNK, movie) != MM_CHUNK_OK)
        goto done;
    while (mm_chunk_walk_next(&walk, 0, &node, &parent, &flags))
    {
        if (imports && (flags & MM_WALK_ERROR))
            goto done;
        actor = node.type == MM_ACTOR_CHUNK;
        background = node.type == MM_SCENE_CHUNK && imports;
        if (!(flags & MM_WALK_PRE) || (!actor && !background))
            continue;
        for (i = 0; i < ids.count; ++i)
        {
            memcpy(&reference, visited.buffers[0].data + (size_t)i * sizeof(reference), sizeof(reference));
            if (reference.type == node.type && reference.number == node.number)
                break;
        }
        if (i < ids.count)
            continue;
        reference.type = node.type;
        reference.number = node.number;
        if (mm_array_add(&ids, &reference, 0) != MM_STORAGE_OK ||
            (actor && offset > 0 && !mm_actor_adjust_id(node.number, offset, &reader, &archive)) ||
            (imports && !rebind(&node, &archive, &assets, destination, &reader, scenes->movie->title.unit, s)))
            goto done;
    }
    ok = 1;
done:
    mm_chunk_walk_dispose(&walk);
storage:
    mm_storage_dispose(&visited);
    return ok;
}
static void close_source_row(MMRollCallTable *source, MMU32 index, const MMMovieComposeServices *s)
{
    MMRollCallActor row;
    if (mm_rollcall_table_extra(source, index, &row))
    {
        MMTag tag = mm_movie_rollcall_tag(&row);
        mm_tag_close(&tag, s->rollcall.reader.tags);
    }
}
static int merge(MMU32 movie, MMI32 offset, ComposeAssets *imports, const MMMovieSceneServices *scenes,
                 const MMMovieComposeServices *s)
{
    MMRollCallTable source, *destination = &scenes->movie->actors;
    MMRollCallActor row;
    const void *name;
    MMU32 count, appended = 0, i;
    int ok = 0;
    if (destination->stride != sizeof(row) + 4 ||
        mm_rollcall_table_init(&source, sizeof(row), destination->unit, destination->encoding,
                               destination->trash_unused, &destination->storage.allocator) != MM_STORAGE_OK)
        return 0;
    if (!mm_movie_load_bound_rollcall(scenes->movie->resources, movie, &source, NULL, &s->rollcall))
        goto done;
    for (; appended < source.count; ++appended)
    {
        if (!mm_rollcall_table_extra(&source, appended, &row) ||
            !mm_rollcall_table_name(&source, appended, &name, &count))
            goto fail;
        row.data.actor_id = mm_signed_word((MMU32)row.data.actor_id + (MMU32)offset);
        row.data.reference_count = 0;
        if (!mm_rollcall_table_add(destination, name, count, &row))
            goto fail;
    }
    if ((offset > 0 || imports) && !remap(movie, offset, imports, scenes, s))
        goto fail;
    ok = 1;
    goto done;
fail:
    for (i = appended; i > 0;)
    {
        close_source_row(&source, --i, s);
        mm_rollcall_table_delete(destination, destination->count - 1);
    }
    for (i = source.count; i > appended;)
        close_source_row(&source, --i, s);
done:
    mm_rollcall_table_dispose(&source);
    return ok;
}

typedef struct ComposeMerge
{
    const MMMovieComposeServices *services;
    MMU32 movie;
    MMI32 offset;
} ComposeMerge;

static int merge_in_scope(void *context, const MMMovieSceneServices *scenes)
{
    const ComposeMerge *request = context;
    return merge(request->movie, request->offset, NULL, scenes, request->services);
}

int mm_movie_compose_merge(MMU32 movie, MMI32 offset, const MMMovieComposeServices *s)
{
    ComposeMerge request;
    request.services = s;
    request.movie = movie;
    request.offset = offset;
    return s->with_scenes(s->context, merge_in_scope, &request);
}
static void delete_root(const MMChunkEdit *edit, MMU32 number, const MMMovieSceneServices *scenes)
{
    if (mm_chunk_delete(edit, MM_MOVIE_CHUNK, number) != MM_CHUNK_OK && scenes->archive_issue)
        scenes->archive_issue(scenes->context, MM_MOVIE_ARCHIVE_DELETE_FAILED);
}
static void validate_scenes(const MMChunkEdit *edit, MMU32 movie, const MMMovieComposeServices *s)
{
    const MMChunkAccess chunks = mm_chunk_edit_access(edit);
    MMChunkEntry root;
    MMChunkChild child;
    MMU32 row, i, previous = 0xffffffffUL;
    if (mm_chunk_find(&chunks, MM_MOVIE_CHUNK, movie, &row) != MM_CHUNK_OK ||
        mm_chunk_at(&chunks, row, &root) != MM_CHUNK_OK)
        return;
    for (i = 0; i < root.child_count; ++i)
    {
        if (mm_chunk_child_at(&chunks, row, i, &child) != MM_CHUNK_OK)
        {
            s->diagnostic(s->context, MM_COMPOSE_SCENE_ENUM);
            break;
        }
        if (child.type == MM_SCENE_CHUNK)
        {
            if (previous != 0xffffffffUL && child.slot <= previous)
                s->diagnostic(s->context, MM_COMPOSE_SCENE_ORDER);
            previous = child.slot;
        }
    }
}

static int start_actors(void *scene, const MMMovieSceneServices *scenes, const MMMovieComposeServices *s)
{
    return scenes->bind_runtime ? mm_movie_scene_start_events(scene, 1, scenes) : s->start_scene(scene);
}

static int add_actors(void *scene, const MMMovieSceneServices *scenes, const MMMovieComposeServices *s)
{
    return scenes->bind_content ? mm_movie_scene_roll_add(scene, scenes) : s->add_actors(scene);
}

static void remove_composed_scene(const MMComposeScene *descriptor, MMU32 slot, MMI32 old, const MMChunkEdit *edit,
                                   const MMMovieSceneServices *scenes, const MMMovieComposeServices *s)
{
    MMChunkChild link;
    void *scene;
    if (descriptor->child != (MMU32)old)
    {
        scene = mm_movie_scene_read(scenes->movie->resources, descriptor->number, NULL, scenes);
        if (!scene || !start_actors(scene, scenes, s))
            s->diagnostic(s->context, MM_COMPOSE_REMOVE_ACTORS);
    }
    else
    {
        scene = scenes->state->open;
        scenes->retain(scene);
    }
    if (scene)
    {
        if (scenes->bind_content)
            mm_movie_scene_roll_remove(scene, 1, scenes);
        else
            s->remove_actors(scene);
        scenes->release(scene);
    }
    link.type = MM_SCENE_CHUNK;
    link.number = descriptor->number;
    link.slot = slot;
    if (mm_chunk_unlink(edit, MM_MOVIE_CHUNK, scenes->movie->movieNumber, &link) != MM_CHUNK_OK && scenes->archive_issue)
        scenes->archive_issue(scenes->context, MM_MOVIE_ARCHIVE_UNLINK_FAILED);
    if (descriptor->child == (MMU32)old)
        mm_movie_scene_close_open(scenes);
}

typedef struct ComposeApply
{
    const MMMovieComposeServices *services;
    const MMCompositeMovie *state;
} ComposeApply;

static int apply_in_scope(void *context, const MMMovieSceneServices *scenes)
{
    const ComposeApply *request = context;
    const MMMovieComposeServices *s = request->services;
    const MMCompositeMovie *state = request->state;
    MMMovieState *data = scenes->movie;
    MMChunkEdit edit;
    MMArchiveWriter archive;
    MMMovieSessionGraph graph;
    MMSceneIO io;
    MMCollectionStorage cloned;
    MMI32 old = scenes->state->index, offset = 0, open_slot = -1;
    MMU32 i, copied = 0, retained = 0, deleted = 0, slot = 0, next_deleted, number, *roots = NULL;
    MMChunkChild *order;
    void *resources = data->resources, *file, *scene;
    MMComposeMovie movie;
    MMComposeScene descriptor;
    int status, ok = 0;
    if (!state->movie_count || mm_storage_init(&cloned, compose_allocator(s)) != MM_STORAGE_OK)
        return 0;
    file = compose_reader(resources, s);
    edit = mm_movie_scene_editor(resources, scenes);
    archive = compose_writer(resources, s);
    mm_movie_bound_graph(resources, &graph, &scenes->session);
    io = mm_scene_graph_io(file, &archive, &s->titles, &graph);
    for (i = 0; i < state->scene_count; ++i)
    {
        mm_composite_scene(state, i, &descriptor);
        if (!descriptor.deleted)
            ++retained;
        else if (!descriptor.movie)
            ++deleted;
    }
    if (mm_storage_ensure(&cloned, (state->movie_count - 1) * sizeof(*roots),
                          retained ? (retained + deleted) * sizeof(*order) : 0, 0) != MM_STORAGE_OK)
        goto done;
    roots = (MMU32 *)cloned.buffers[0].data;
    order = (MMChunkChild *)cloned.buffers[1].data;
    for (i = 0; i < state->movie_count; ++i)
    {
        mm_composite_movie(state, i, &movie);
        if (i > 0)
        {
            void *source = compose_reader(movie.resources, s);
            const MMArchiveWriter source_archive = compose_writer(movie.resources, s);
            MMChunkFileCopy source_binding, destination_binding;
            ComposeAssets imports;
            imports.source = mm_chunk_file_copy_endpoint(&source_binding, source, &source_archive,
                                                         &s->titles, data->title.unit, 1);
            imports.destination = mm_chunk_file_copy_endpoint(&destination_binding, file, &archive,
                                                              &s->titles, data->title.unit, 1);
            status = mm_chunk_copy(&imports.source, &imports.destination, MM_MOVIE_CHUNK, movie.number, 1, &movie.number);
            if (status != MM_CHUNK_OK)
            {
                if (status == MM_CHUNK_NOT_FOUND)
                    s->diagnostic(s->context, MM_COMPOSE_MISSING_COPY_ROOT);
                goto done;
            }
            if (!mm_movie_archive_link_imported_sounds(&graph, movie.number, &edit) ||
                !merge(movie.number, offset, &imports, scenes, s))
            {
                delete_root(&edit, movie.number, scenes);
                goto done;
            }
            s->retain_cache(resources);
            roots[copied++] = movie.number;
        }
        else if (movie.resources != resources || movie.number != data->movieNumber)
            s->diagnostic(s->context, MM_COMPOSE_BAD_BASE);
        offset = mm_signed_word((MMU32)offset + (MMU32)movie.actor_limit);
    }
    next_deleted = retained;
    for (i = 0; i < state->scene_count; ++i)
    {
        MMChunkChild link;
        mm_composite_scene(state, i, &descriptor);
        link.type = MM_SCENE_CHUNK;
        number = 0xffffffffU;
        if (descriptor.movie > 0)
        {
            if (!scene_link(&edit, roots[descriptor.movie - 1], descriptor.child, &number))
                goto done;
            if (!descriptor.deleted)
            {
                link.number = number;
                link.slot = slot;
                status = mm_chunk_adopt(&edit, MM_MOVIE_CHUNK, data->movieNumber, &link, 1);
                if (status != MM_CHUNK_OK)
                {
                    if (status == MM_CHUNK_NOT_FOUND && scenes->archive_issue)
                        scenes->archive_issue(scenes->context, MM_MOVIE_ARCHIVE_MISSING_CHILD);
                    goto done;
                }
                order[slot++] = link;
                if (!mm_movie_sound_adopt_scene(&edit, data->movieNumber, number, s->context, s->sound_issue))
                    goto done;
                scene = mm_movie_scene_read(resources, number, NULL, scenes);
                if (!scene || !start_actors(scene, scenes, s) || !add_actors(scene, scenes, s))
                    s->diagnostic(s->context, MM_COMPOSE_IMPORT_ACTORS);
                s->actor_tools(s->context);
                s->text_tools(s->context);
                if (scene)
                    scenes->release(scene);
            }
        }
        else if (descriptor.deleted)
        {
            if (!mm_movie_archive_preserve_scene_assets(&edit, descriptor.number))
                goto done;
            if (order)
            {
                link.number = descriptor.number;
                link.slot = descriptor.child;
                order[next_deleted++] = link;
            }
        }
        else
        {
            number = descriptor.number;
            link.number = number;
            link.slot = descriptor.child;
            order[slot++] = link;
        }
        if (descriptor.child != (MMU32)old || descriptor.movie != 0)
        {
            if (!descriptor.deleted && !mm_scene_transition_write(number, data->title.unit, descriptor.transition, &io))
                goto done;
        }
        else if (!descriptor.deleted)
        {
            MMSceneOwner *owner = scenes->owners.state(scenes->owners.context, scenes->state->open);
            owner->data.transition = descriptor.transition;
            open_slot = (MMI32)(slot - 1);
        }
    }
    if (order && mm_movie_archive_order_scenes(&edit, data->movieNumber, order, next_deleted) != MM_CHUNK_OK)
    {
        if (scenes->archive_issue)
            scenes->archive_issue(scenes->context, MM_MOVIE_ARCHIVE_MOVE_FAILED);
        goto done;
    }
    next_deleted = retained;
    for (i = 0; i < state->scene_count; ++i)
    {
        mm_composite_scene(state, i, &descriptor);
        if (!descriptor.movie && descriptor.deleted)
            remove_composed_scene(&descriptor, order ? next_deleted++ : descriptor.child, old, &edit, scenes, s);
    }
    if (open_slot >= 0)
        scenes->state->index = open_slot;
    data->sceneCount = mm_signed_word(slot);
    data->actorIdLimit = offset;
    mm_movie_save_mark_edit(scenes->save_state, 1);
    if (!data->sceneCount)
        s->scene_nuked(s->context);
    scenes->invalidate(scenes->context);
    scenes->rollcall_changed(scenes->context);
    if (s->validate_children)
        validate_scenes(&edit, data->movieNumber, s);
    ok = 1;
done:
    while (copied)
    {
        delete_root(&edit, roots[--copied], scenes);
        s->release_cache(resources);
    }
    mm_storage_dispose(&cloned);
    return ok;
}

int mm_movie_compose_apply(const MMCompositeMovie *state, const MMMovieComposeServices *s)
{
    ComposeApply request;
    request.services = s;
    request.state = state;
    return s->with_scenes(s->context, apply_in_scope, &request);
}
