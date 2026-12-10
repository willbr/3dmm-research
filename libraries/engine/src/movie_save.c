/* Movie save transactions converted from engine/movie.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/movie_save.h"
#include "mm/movie_archive_edit.h"
#include "mm/movie_rollcall.h"
#include "mm/movie_root.h"
#include "mm/movie_sound.h"
#include "mm/private_archive_cache.h"
#include "mm/document_lifecycle.h"
#include "mm/file_owner.h"
#include "mm/scene_store.h"
#include <stdlib.h>
#include <string.h>
#define NIL_NUMBER ((MMU32)0xffffffffUL)

typedef struct MovieSaveRequest
{
    MMMovieSaveCommand command;
    void *value;
    int flag;
} MovieSaveRequest;

static int save_in_scope(void *context, const MMMovieSceneServices *scene)
{
    const MovieSaveRequest *request = context;
    const MMMovieSaveServices *save = scene->working_save;
    if (!save)
        return 0;
    switch (request->command)
    {
    case MM_MOVIE_SAVE_FLUSH:
        mm_movie_save_flush(save);
        return 1;
    case MM_MOVIE_SAVE_FORGET_NAME:
        mm_movie_save_release(1, save);
        return 1;
    case MM_MOVIE_SAVE_ENSURE_AUTOSAVE:
        return mm_movie_save_ensure(request->value, save);
    case MM_MOVIE_SAVE_AUTOSAVE:
        return mm_movie_autosave(request->value, request->flag, save);
    case MM_MOVIE_SAVE_GET_NAME:
        return mm_movie_save_name(request->value, save);
    case MM_MOVIE_SAVE_WRITE:
        return mm_movie_save_to(request->value, request->flag, save);
    case MM_MOVIE_SAVE_NEEDS_CONTAINER:
        return mm_movie_needs_container(save);
    }
    return 0;
}

int mm_movie_save_dispatch(void *movie, MMMovieSceneScope with_scenes, MMMovieSaveCommand command, void *value, int flag)
{
    MovieSaveRequest request;
    request.command = command;
    request.value = value;
    request.flag = flag;
    return with_scenes(movie, save_in_scope, &request);
}

void mm_movie_save_init(MMMovieSaveState *state)
{
    memset(state, 0, sizeof(*state));
}

void mm_movie_document_init(MMMovieDocumentState *document, unsigned title_unit)
{
    mm_movie_state_init(&document->movie, title_unit);
    mm_movie_scenes_init(&document->scenes);
    mm_movie_save_init(&document->save);
}

void mm_movie_save_mark_edit(MMMovieSaveState *state, int dirty)
{
    state->autosaveDirty = dirty != 0;
}

int mm_movie_save_dirty(const MMMovieSaveState *state)
{
    return state->autosaveDirty || state->documentDirty;
}

typedef struct MMMovieSaveStage
{
    struct MMMovieSaveStage *next;
    MMMovieSavePath path;
} MMMovieSaveStage;

static MMChunkOwnerStorage *archive_storage(void *resources, const MMMovieSaveServices *s)
{
    return s->archive_storage ? s->archive_storage(resources) : mm_resource_cache_reader(resources)->storage;
}

static void discard_stage(MMMovieSaveStage *stage)
{
    if (stage->path.release)
        stage->path.release(stage->path.owner);
    free(stage);
}

static MMMovieSaveStage *reserve_stage(const MMMovieSaveServices *s, void *destination)
{
    MMMovieSaveStage *stage = calloc(1, sizeof(*stage));
    const MMBlockFileServices *files = s->files;
    if (!stage)
        return NULL;
    if (s->data->resources)
        files = archive_storage(s->data->resources, s)->block_files;
    else if (s->working_cache && s->working_cache->archives)
        files = s->working_cache->archives->blocks;
    if (!s->stage_path(s->stage_context, files, destination, &stage->path))
    {
        if (s->stage_path_issue)
            s->stage_path_issue(s->context);
        discard_stage(stage);
        return NULL;
    }
    return stage;
}

static void finish_stage(MMMovieSaveState *state, MMMovieSaveStage *stage, int used)
{
    if (used && stage->path.release)
    {
        stage->path.name = NULL;
        stage->next = state->staging;
        state->staging = stage;
    }
    else
        discard_stage(stage);
}

void mm_movie_save_dispose_paths(MMMovieSaveState *state)
{
    while (state->staging)
    {
        MMMovieSaveStage *stage = state->staging;
        state->staging = stage->next;
        discard_stage(stage);
    }
}

int mm_movie_container_commit(const MMMovieContainer *container)
{
    return container->document && container->services->commit(container->document);
}
void mm_movie_save_release(int clear_name, const MMMovieSaveServices *s)
{
    s->state->file_provider = NULL;
    mm_archive_backing_release(&s->state->saved_file);
    if (clear_name)
        s->state->nameValid = 0;
}

static MMArchiveBacking retain_current_file(const MMMovieSaveServices *s, void *path,
                                            const MMBlockFileServices **provider)
{
    const MMChunkOwnerStorage *storage = archive_storage(s->data->resources, s);
    const MMChunkReopenState *opened = &storage->owner->files;
    const MMBlockFileServices *files = storage->block_files;
    MMArchiveBacking backing = {0};
    int matches;
    if (!opened->invalid_main && opened->main_file && files && files->retain && files->release &&
        files->names && files->names->matches &&
        files->names->matches(files->context, opened->main_file, path, &matches) && matches)
    {
        backing = mm_archive_backing_file(files, opened->main_file);
        *provider = files;
        return mm_archive_backing_retain(&backing);
    }
    return backing;
}

static int acquire_saved_file(void *path, const MMMovieSaveServices *s)
{
    const MMBlockFileServices *provider = s->files;
    MMArchiveBacking backing = {0};
    if (path && s->working_cache && s->data->resources)
        backing = retain_current_file(s, path, &provider);
    if (!backing.owner)
        backing = mm_archive_backing_file(provider, mm_block_file_acquire(provider, path));
    if (!backing.owner)
        return 0;
    s->state->saved_file = backing;
    s->state->file_provider = provider;
    s->state->nameValid = 1;
    return 1;
}
int mm_movie_save_bind(void *path, const MMMovieSaveServices *s)
{
    mm_movie_save_release(0, s);
    if (!acquire_saved_file(path, s))
        return 0;
    s->state->readOnly = s->read_only(s->context, path);
    return 1;
}
void mm_movie_save_flush(const MMMovieSaveServices *s)
{
    if (s->state->nameValid)
        mm_block_file_flush(s->state->file_provider, s->state->saved_file.owner);
}
int mm_movie_save_name(void *output, const MMMovieSaveServices *s)
{
    if (s->state->containerNamed)
        s->copy_filename(s->context, output, s->container_name);
    else
        mm_block_file_copy_name(s->state->file_provider, s->state->saved_file.owner, output);
    return s->state->nameValid;
}
MMI32 mm_movie_save_command(MMI32 command, MMI32 save, MMI32 save_as,
                                       const MMMovieSaveState *state)
{
    return command == save && state->readOnly ? save_as : command;
}

#define VIEW_SAVE(operation, value) s->call(s->context, MM_MOVIE_VIEW_SAVE_##operation, value)

int mm_movie_view_save(const MMMovieDocumentState *document, MMI32 command, const MMMovieViewSaveServices *s)
{
    const int status = document->movie.sceneCount > 0 ? VIEW_SAVE(DOCUMENT, command) : VIEW_SAVE(EMPTY, 0);
    return status < 0 ? status : 1;
}

static int view_scan_unused_sounds(void *context, const MMMovieSoundServices *sound)
{
    (void)context;
    return mm_movie_sound_unused(NULL, sound);
}

int mm_movie_view_close(MMMovieDocumentState *document, MMI32 save_command, int assume_yes, int keep_views,
                        const MMMovieViewSaveServices *s)
{
    MMMovieSaveState *state = &document->save;
    int status, cleanup, save_sounds = 0, long_op = 0, accepted = 1;

    state->closing = 1;
    if (!mm_movie_save_dirty(state))
    {
        status = s->with_sound(s->context, view_scan_unused_sounds, NULL);
        if (status < 0)
            goto finish;
        save_sounds = status && !state->readOnly && state->nameValid;
    }

    /* A clean named movie can still need a save to purge unused sounds. */
    if (!save_sounds && document->movie.sceneCount > 0)
    {
        accepted = VIEW_SAVE(QUERY_CLOSE, assume_yes ? MM_DOC_ASSUME_YES : 0);
        if (accepted < 0)
        {
            status = accepted;
            goto finish;
        }
    }

    long_op = 1;
    status = VIEW_SAVE(BEGIN_LONG_OP, 0);
    if (status >= 0)
        status = save_sounds ? VIEW_SAVE(DOCUMENT, save_command) : accepted;

finish:
    state->closing = 0;
    if (!long_op)
        return status;

    if (status > 0 && !keep_views)
    {
        cleanup = VIEW_SAVE(CLOSE_VIEWS, 0);
        if (cleanup < 0)
            status = cleanup;
    }
    /* The movie and state may have been freed by CLOSE_VIEWS. */
    cleanup = VIEW_SAVE(END_LONG_OP, 0);
    return status < 0 || cleanup >= 0 ? status : cleanup;
}

#undef VIEW_SAVE

static MMArchiveWriter movie_writer(void *resources, const MMMovieSaveServices *s)
{
    return s->archive ? s->archive(resources) : mm_resource_cache_writer(resources);
}

static int is_temporary(void *resources, const MMMovieSaveServices *s)
{
    const MMChunkOwnerStorage *storage = archive_storage(resources, s);
    int temporary;
    return mm_block_file_is_temp(storage->block_files, storage->owner->files.main_file, &temporary) && temporary;
}

static void set_temporary(void *resources, const MMMovieSaveServices *s)
{
    const MMChunkOwnerStorage *storage = archive_storage(resources, s);
    mm_block_file_set_temp(storage->block_files, storage->owner->files.main_file, 1);
}

static void archive_options(void *resources, const MMMovieSaveServices *s, MMU32 flags, MMU32 mask)
{
    if (mm_chunk_owner_set_options(archive_storage(resources, s), flags, mask) != MM_CHUNK_OK && s->archive_options_issue)
        s->archive_options_issue(s->context);
}

int mm_movie_save_archive(void *resources, void *path, const MMMovieSaveServices *s)
{
    MMChunkOwnerStorage *storage = archive_storage(resources, s);
    if (mm_chunk_owner_save(storage, path, s->archive_scratch, MM_MOVIE_CREATOR, s->archive_system) == MM_CHUNK_OK)
        return 1;
    if (s->archive_write_issue)
        s->archive_write_issue(s->context, !path && storage->owner->files.invalid_main);
    return 0;
}

static int refresh_root(void *resources, const MMMovieSaveServices *s)
{
    const MMChunkEdit edit = movie_writer(resources, s).edit;
    const MMChunkAccess chunks = mm_chunk_edit_access(&edit);
    MMChunkEntry root;
    MMU32 row;
    if (mm_chunk_type_at(&chunks, MM_SOUND_MOVIE, 0, &root, &row) != MM_CHUNK_OK)
    {
        s->missing_root(s->context);
        return 0;
    }
    s->data->movieNumber = root.number;
    return 1;
}
int mm_movie_save_temporary(const MMMovieSaveServices *s)
{
    void *resources = s->data->resources;
    if (!is_temporary(resources, s))
    {
        MMMovieSaveStage *stage = reserve_stage(s, NULL);
        int saved;
        if (!stage)
            return 0;
        saved = mm_movie_save_archive(resources, stage->path.name, s);
        finish_stage(s->state, stage, saved);
        if (!saved)
            return 0;
        archive_options(resources, s, MM_CHUNK_TEMP, MM_CHUNK_TEMP);
        return refresh_root(resources, s);
    }
    return 1;
}
int mm_movie_save_resources(const MMMovieSaveServices *s)
{
    MMMovieSaveStage *stage;
    if (s->data->resources)
        return 1;
    stage = reserve_stage(s, NULL);
    if (!stage)
        return 0;
    s->data->resources = s->working_cache ? mm_private_archive_open_named_cache(s->working_cache, stage->path.name, 1, 0)
                                          : s->create_resources(s->context, stage->path.name);
    finish_stage(s->state, stage, s->data->resources != NULL);
    if (!s->data->resources)
        return 0;
    s->state->autosaveDirty = 1;
    return mm_movie_autosave(0, 0, s);
}
int mm_movie_save_ensure(MMResourceCache **output, const MMMovieSaveServices *s)
{
    if (!mm_movie_save_resources(s))
        return 0;
    if (output)
        *output = s->data->resources;
    return mm_movie_save_temporary(s);
}
static int clean_actors(const MMMovieSaveServices *s)
{
    MMRollCallTable *actors = &s->data->actors;
    MMRollCallActor row;
    MMU32 i = 0;
    MMTag tag;
    while (mm_rollcall_table_extra(actors, i, &row))
    {
        if (row.data.reference_count == 0)
        {
            tag = mm_movie_rollcall_tag(&row);
            if (!mm_rollcall_table_delete(actors, i))
                return 0;
            mm_tag_close(&tag, s->tags);
        }
        else
            ++i;
    }
    s->rollcall_changed(s->context);
    return 1;
}
static MMU32 saved_child(const MMChunkEdit *edit, MMU32 type, MMU32 slot, const MMMovieSaveServices *s)
{
    const MMChunkAccess chunks = mm_chunk_edit_access(edit);
    MMU32 number;
    if (mm_chunk_link_number(&chunks, MM_SOUND_MOVIE, s->data->movieNumber, slot, type, &number) != MM_CHUNK_OK)
        return NIL_NUMBER;
    return number;
}
static int adopt_child(const MMChunkEdit *edit, const MMChunkChild *child, const MMMovieSaveServices *s)
{
    const int result = mm_chunk_adopt(edit, MM_MOVIE_CHUNK, s->data->movieNumber, child, 1);
    if (result == MM_CHUNK_NOT_FOUND && s->archive_issue)
        s->archive_issue(s->context, MM_MOVIE_ARCHIVE_MISSING_CHILD);
    return result == MM_CHUNK_OK;
}
static void unlink_child(const MMChunkEdit *edit, MMU32 movie, const MMChunkChild *child,
                         const MMMovieSaveServices *s)
{
    if (mm_chunk_unlink(edit, MM_MOVIE_CHUNK, movie, child) != MM_CHUNK_OK && s->archive_issue)
        s->archive_issue(s->context, MM_MOVIE_ARCHIVE_UNLINK_FAILED);
}
static void discard_chunk(const MMChunkEdit *edit, MMU32 type, MMU32 number, const MMMovieSaveServices *s)
{
    if (mm_chunk_delete(edit, type, number) != MM_CHUNK_OK && s->archive_issue)
        s->archive_issue(s->context, MM_MOVIE_ARCHIVE_DELETE_FAILED);
}

static int write_source_table(const MMArchiveWriter *archive, MMChunkChild *child, const MMMovieSaveServices *s)
{
    MMOwnedBlock block;
    MMBlockIO io;
    MMStorageWriter writer;
    MMU32 bytes;
    int ok;
    if (!s->source_names || !archive->payloads ||
        mm_owned_block_init(&block, archive->payloads->handles, archive->payloads->files) != MM_DATA_OK)
        return 0;
    bytes = mm_source_names_wire_size(s->source_names);
    if (!bytes || mm_archive_add_block(archive, child->type, bytes, &child->number, &block) != MM_CHUNK_OK)
        return 0;
    ok = mm_owned_block_io(&block, &io) == MM_DATA_OK && mm_block_io_writer(&io, &writer) == MM_DATA_OK &&
         mm_source_names_write(s->source_names, &writer, archive->big_endian) == MM_STORAGE_OK;
    mm_owned_block_clear(&block);
    if (ok && adopt_child(&archive->edit, child, s))
        return 1;
    discard_chunk(&archive->edit, child->type, child->number, s);
    return 0;
}

int mm_movie_save_write_scene(void *scene, MMU32 *number, const MMMovieSaveServices *s)
{
    if (s->with_scene_store)
        return mm_scene_store_scoped_cache(number, s->data->resources, &s->scene_text, s->tags, scene,
                                          s->with_scene_store);
    return s->write_scene(s->context, scene, number);
}

int mm_movie_autosave(void *path, int clean_rollcall, const MMMovieSaveServices *s)
{
    void *file;
    MMChunkOwnerStorage *storage;
    MMArchiveWriter archive;
    const MMChunkEdit *edit = &archive.edit;
    MMChunkChild scene = {MM_SAVE_SCENE, 0, 0}, sources = {MM_SAVE_TABLE, 0, 1};
    MMChunkChild actors = {MM_ROLLCALL_CHUNK, 0, MM_ROLLCALL_SLOT}, old_actors = actors;
    MMChunkChild old_scene = {MM_SAVE_SCENE, NIL_NUMBER, 0}, old_sources = {MM_SAVE_TABLE, 0, 1};
    int success, retry = 1;
    if (s->state->container.document && s->is_vmm(path))
        return mm_movie_save_to(path, 0, s);
    if (!s->data->resources)
        return 0;
    file = s->data->resources;
    if (!s->state->autosaveDirty && !path && !s->state->closing)
        return 1;
    s->long_op(s->context, 1);
    if (!path && !is_temporary(file, s) && !mm_movie_save_temporary(s))
        goto fail_end;
    archive = movie_writer(file, s);
retry_save:
    if (s->data->movieNumber == NIL_NUMBER && !mm_movie_create_root(&archive, &s->data->movieNumber))
        goto fail;
    if (s->scenes->open)
    {
        if (!mm_movie_save_write_scene(s->scenes->open, &scene.number, s))
            goto fail;
        scene.slot = old_scene.slot = (MMU32)s->scenes->index;
        old_scene.number = saved_child(edit, scene.type, scene.slot, s);
        if (old_scene.number == NIL_NUMBER)
            s->missing_scene(s->context);
        if (!adopt_child(edit, &scene, s))
        {
            discard_chunk(edit, scene.type, scene.number, s);
            goto fail;
        }
    }
    if (clean_rollcall && !clean_actors(s))
        goto fail_scene;
    old_actors.number = saved_child(edit, actors.type, actors.slot, s);
    if (!mm_movie_write_rollcall(&archive, s->data->movieNumber, &s->data->actors, &actors.number))
        goto fail_scene;
    old_sources.number = saved_child(edit, sources.type, sources.slot, s);
    if (!write_source_table(&archive, &sources, s))
        goto fail_actors;
    if (old_scene.number != NIL_NUMBER && !mm_movie_archive_preserve_scene_assets(edit, old_scene.number))
        goto fail_sources;
    if (!mm_chunk_title_write(&s->data->title, file, MM_MOVIE_CHUNK, s->data->movieNumber, &s->titles))
        goto fail_sources;
    if (old_scene.number != NIL_NUMBER)
        unlink_child(edit, s->data->movieNumber, &old_scene, s);
    if (old_actors.number != NIL_NUMBER)
        unlink_child(edit, s->data->movieNumber, &old_actors, s);
    if (old_sources.number != NIL_NUMBER)
        unlink_child(edit, s->data->movieNumber, &old_sources, s);
    if (path)
    {
        void *saved_file = s->state->saved_file.owner;
        int rebind = 0;
        if ((!saved_file || s->state->file_provider == s->files) &&
            mm_block_file_find(s->files, path) == saved_file)
        {
            rebind = saved_file != NULL;
            mm_movie_save_release(1, s);
        }
        mm_movie_save_gc(file, s);
        success = mm_movie_save_archive(file, path, s);
        if (rebind)
            acquire_saved_file(path, s);
        if (!success)
            goto fail;
    }
    else if (!mm_movie_save_archive(file, NULL, s))
        goto fail;
    mm_movie_save_mark_edit(s->state, 0);
    s->state->documentDirty = 1;
    s->update_title(s->context, path);
    s->long_op(s->context, 0);
    return 1;
fail_sources:
    unlink_child(edit, s->data->movieNumber, &sources, s);
fail_actors:
    unlink_child(edit, s->data->movieNumber, &actors, s);
fail_scene:
    if (s->scenes->open)
        unlink_child(edit, s->data->movieNumber, &scene, s);
fail:
    storage = archive_storage(file, s);
    if (mm_chunk_owner_error(storage) != MM_FILE_ERROR_NONE)
    {
        mm_chunk_owner_reset_error(storage, MM_FILE_ERROR_NONE);
        if (s->retry_enabled && retry && path)
        {
            MMMovieSaveStage *stage = reserve_stage(s, path);
            int copied = 0;
            if (stage)
            {
                copied = mm_movie_save_archive(file, stage->path.name, s);
                finish_stage(s->state, stage, copied);
            }
            if (copied)
            {
                set_temporary(file, s);
                s->clear_errors(s->context);
                retry = 0;
                goto retry_save;
            }
        }
        s->save_error(s->context);
    }
fail_end:
    s->long_op(s->context, 0);
    return 0;
}
int mm_movie_save_to(void *path, int remember, const MMMovieSaveServices *s)
{
    const MMMovieContainer *container = &s->state->container;
    void *file, *working;
    int bundle;
    if (!s->data->resources)
        return 0;
    file = s->data->resources;
    bundle = s->is_vmm(path);
    if (bundle && !container->document)
    {
        s->bad_file(s->context);
        return 0;
    }
    if (container->document && (bundle || mm_movie_needs_container(s)))
    {
        if (!bundle)
            return container->services->package(container->document, NULL, path);
        {
            MMMovieSaveStage *stage = reserve_stage(s, NULL);
            int saved;
            if (!stage)
                return 0;
            working = stage->path.name;
            saved = mm_movie_autosave(working, 1, s);
            finish_stage(s->state, stage, saved);
            if (!saved)
                return 0;
        }
        set_temporary(file, s);
        if (!refresh_root(file, s))
            return 0;
        if (!container->services->package(container->document, working, path))
        {
            s->update_title(s->context, s->state->containerNamed ? s->container_name : 0);
            return 0;
        }
        s->clear_undo(s->context);
        if (remember)
        {
            mm_movie_save_bind(working, s);
            s->copy_filename(s->context, s->container_name, path);
            s->state->containerNamed = 1;
            s->state->readOnly = s->read_only(s->context, path);
        }
        s->update_title(s->context, path);
        s->state->documentDirty = 0;
        return 1;
    }
    if (!mm_movie_autosave(path, 1, s))
        return 0;
    s->clear_undo(s->context);
    archive_options(file, s, MM_CHUNK_ADD_EXTRA, MM_CHUNK_ADD_EXTRA | MM_CHUNK_TEMP);
    if (remember)
        mm_movie_save_bind(path, s);
    if (!refresh_root(file, s))
        return 0;
    s->state->documentDirty = 0;
    return 1;
}
int mm_movie_needs_container(const MMMovieSaveServices *s)
{
    const MMMovieContainer *container = &s->state->container;
    MMTagList tags;
    MMU32 i;
    MMTagCached tag;
    int portable = 0;
    if (!container->document)
        return 0;
    if (s->state->containerNamed || container->services->bundled(container->document))
        return 1;
    if (!s->source_archive(s->context, 6) || !s->data->resources)
        return 0;
    if (!mm_movie_autosave(0, 0, s))
        return 1;
    if (!mm_movie_save_tags(&tags, s))
        return 1;
    for (i = 0; i < tags.count; ++i)
    {
        mm_tag_list_get(&tags, i, &tag);
        portable |= tag.tag.sid == 6;
    }
    mm_tag_list_dispose(&tags);
    return portable;
}
int mm_movie_save_tags(MMTagList *tags, const MMMovieSaveServices *s)
{
    MMMovieSceneSource source = {0};
    MMSceneCollectServices collect;
    MMChunkAccess chunks;
    MMChunkChild child;
    MMU32 root, scene = 0;
    if (mm_tag_list_init(tags, s->allocator.resize || s->allocator.release ? &s->allocator : 0) != MM_STORAGE_OK)
        return 0;
    if (s->tag_graph)
        source.graph = s->tag_graph(s->data->resources);
    else if (s->data->session)
        source.movie = s->data->session;
    else
        source.graph = mm_movie_cache_graph(s->data->resources);
    collect.graph = *mm_movie_scene_source_graph(&source);
    collect.graph.access(collect.graph.context, &chunks);
    if (mm_chunk_find(&chunks, MM_SOUND_MOVIE, s->data->movieNumber, &root) != MM_CHUNK_OK)
        return 1;
    collect.context = s->context;
    collect.read = mm_movie_scene_tag_reader(&source);
    collect.actor_diagnostic = s->actor_tag_issue;
    collect.diagnostic = s->scene_tag_issue;
    while (mm_chunk_child_exact(&chunks, root, scene++, MM_SAVE_SCENE, &child) == MM_CHUNK_OK)
        if (!mm_scene_collect_tags(child.number, tags, &collect))
        {
            mm_tag_list_dispose(tags);
            return 0;
        }
    return 1;
}
int mm_movie_save_assets(void *file, const MMMovieSaveServices *s)
{
    static const MMU32 types[] = {MM_SAVE_MATERIAL, MM_SAVE_TEMPLATE};
    MMChunkAccess chunks;
    MMChunkEdit edit;
    MMChunkEntry entry;
    MMCollectionStorage storage;
    MMArray doomed;
    MMU32 chunk[2], i, ordinal, row, tag_index;
    size_t type;
    MMTagList tags;
    MMTagCached tag;
    int used, result = 1;
    if (!mm_movie_save_tags(&tags, s))
        return 1;
    if (mm_storage_init(&storage, s->allocator.resize || s->allocator.release ? &s->allocator : 0) !=
        MM_STORAGE_OK)
    {
        mm_tag_list_dispose(&tags);
        return 0;
    }
    memset(&doomed, 0, sizeof(doomed));
    doomed.storage = &storage;
    doomed.width = sizeof(chunk);
    doomed.free_count = -1;
    edit = movie_writer(file, s).edit;
    chunks = mm_chunk_edit_access(&edit);
    for (type = 0; type < sizeof(types) / sizeof(types[0]); ++type)
    {
        for (ordinal = 0; mm_chunk_type_at(&chunks, types[type], ordinal, &entry, &row) == MM_CHUNK_OK; ++ordinal)
        {
            /* The graph owns non-loner resources reachable through other chunks. */
            if (entry.parent_count && !(entry.flags & MM_CHUNK_LONER))
                continue;
            used = 0;
            for (tag_index = 0; tag_index < tags.count; ++tag_index)
            {
                mm_tag_list_get(&tags, tag_index, &tag);
                if (tag.tag.sid != 0)
                    break;
                if (tag.tag.type == entry.type && tag.tag.number == entry.number)
                {
                    used = 1;
                    break;
                }
            }
            chunk[0] = entry.type;
            chunk[1] = entry.number;
            if (!used && mm_array_add(&doomed, chunk, 0) != MM_STORAGE_OK)
            {
                result = 0;
                goto done;
            }
        }
    }
    for (i = 0; i < doomed.count; ++i)
    {
        memcpy(chunk, storage.buffers[0].data + i * sizeof(chunk), sizeof(chunk));
        discard_chunk(&edit, chunk[0], chunk[1], s);
        if (file == s->data->resources)
        {
            MMResourceCache *cache = s->tags->cache(s->data->resources);
            MMResourceBlockReader reader = chunk[0] == MM_SAVE_MATERIAL ? s->material_reader : s->template_reader;
            if (cache)
                mm_resource_cache_priority(cache, MM_RESOURCE_TOSS_PRIORITY, chunk[0], chunk[1], reader, 0);
        }
    }
done:
    mm_tag_list_dispose(&tags);
    mm_storage_dispose(&storage);
    return result;
}
void mm_movie_save_sounds(int purge_all, const MMMovieSaveServices *s)
{
    MMChunkAccess chunks;
    MMChunkEdit edit;
    MMChunkEntry root, sound;
    MMChunkChild child, payload;
    MMU32 root_row, sound_row, i, movie = s->data->movieNumber;
    void *file;
    if (!(file = s->data->resources))
        return;
    edit = movie_writer(file, s).edit;
    chunks = mm_chunk_edit_access(&edit);
    if (mm_chunk_find(&chunks, MM_SOUND_MOVIE, movie, &root_row) != MM_CHUNK_OK ||
        mm_chunk_at(&chunks, root_row, &root) != MM_CHUNK_OK)
    {
        s->bad_child(s->context);
        return;
    }
    for (i = root.child_count; i > 0; --i)
    {
        if (mm_chunk_child_at(&chunks, root_row, i - 1, &child) != MM_CHUNK_OK)
        {
            s->bad_child(s->context);
            return;
        }
        if (child.type != MM_SOUND_CHUNK)
            continue;
        if (mm_chunk_find(&chunks, child.type, child.number, &sound_row) != MM_CHUNK_OK ||
            mm_chunk_at(&chunks, sound_row, &sound) != MM_CHUNK_OK)
        {
            s->bad_child(s->context);
            return;
        }
        if (sound.parent_count > 1 ||
            (!purge_all && mm_chunk_child_type(&chunks, sound_row, MM_SOUND_PAYLOAD_SLOT, 0, &payload) == MM_CHUNK_OK))
            continue;
        unlink_child(&edit, movie, &child, s);
        /* Dropping a sound subtree can shift the movie row in the live index. */
        if (i > 1)
        {
            chunks = mm_chunk_edit_access(&edit);
            if (mm_chunk_find(&chunks, MM_SOUND_MOVIE, movie, &root_row) != MM_CHUNK_OK)
            {
                s->bad_child(s->context);
                return;
            }
        }
    }
}
int mm_movie_save_gc(void *file, const MMMovieSaveServices *s)
{
    void *working;
    int unused, valid, result = mm_movie_save_assets(file, s);
    if (s->state->closing && (working = s->data->resources))
    {
        const MMChunkEdit edit = movie_writer(working, s).edit;
        const MMChunkAccess chunks = mm_chunk_edit_access(&edit);
        if (mm_movie_sound_scan_unused(&chunks, &unused, &valid) != MM_CHUNK_OK)
            s->bad_sound_index(s->context);
        if (unused)
            mm_movie_save_sounds(!valid || s->purge_sounds(s->context), s);
    }
    return result;
}
