/* Source catalogue policy converted from engine tagman.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/source.h"
#include "mm/filename_frame.h"
#include <string.h>
static MMArray view(MMSourceCatalogue *c)
{
    MMArray a;
    memset(&a, 0, sizeof(a));
    a.storage = &c->storage;
    a.width = sizeof(MMSourceRecord);
    a.count = c->count;
    a.free_count = -1;
    return a;
}
int mm_source_init(MMSourceCatalogue *c, unsigned path_unit,
                         const MMStorageAllocator *allocator)
{
    if (!c || path_unit > 2)
        return MM_STORAGE_ARGUMENT;
    memset(c, 0, sizeof(*c));
    if (mm_storage_init(&c->storage, allocator) != MM_STORAGE_OK)
        return MM_STORAGE_ARGUMENT;
    c->path_unit = path_unit;
    c->storage.min_grow[0] = 128;
    return MM_STORAGE_OK;
}
int mm_source_at(const MMSourceCatalogue *c, MMU32 i, MMSourceRecord *out)
{
    if (!c || !out || i >= c->count || c->count > c->storage.buffers[0].capacity / sizeof(*out))
        return MM_STORAGE_ARGUMENT;
    memcpy(out, c->storage.buffers[0].data + i * sizeof(*out), sizeof(*out));
    return MM_STORAGE_OK;
}
static void put(MMSourceCatalogue *c, MMU32 i, const MMSourceRecord *record)
{
    memcpy(c->storage.buffers[0].data + i * sizeof(*record), record, sizeof(*record));
}
static int append(MMSourceCatalogue *c, const MMSourceRecord *record, MMU32 *position)
{
    MMArray a = view(c);
    const int status = mm_array_add(&a, record, position);
    c->count = a.count;
    return status;
}
static MMU32 find(const MMSourceCatalogue *c, MMI32 sid, MMSourceRecord *record)
{
    MMU32 i;
    for (i = 0; i < c->count; ++i)
    {
        mm_source_at(c, i, record);
        if (record->sid == sid)
            break;
    }
    return i;
}
MMResourceManager *mm_source_registered_manager(const MMSourceCatalogue *c, MMI32 sid)
{
    MMSourceRecord record;
    return find(c, sid, &record) < c->count ? record.manager : NULL;
}
int mm_source_mount_cache(MMSourceCatalogue *c, MMI32 sid, MMResourceCache *cache)
{
    MMSourceRecord record = {0};
    MMResourceManager *manager;
    int status;
    if (!c || c->path_unit || sid <= 0 || !cache)
        return MM_STORAGE_ARGUMENT;
    manager = mm_source_registered_manager(c, sid);
    if (manager)
        return mm_resource_manager_add_cache(manager, cache, NULL);
    record.sid = sid;
    record.local_content = 1;
    record.manager = mm_resource_manager_create(NULL, &c->storage.allocator);
    if (!record.manager)
        return MM_STORAGE_MEMORY;
    status = mm_resource_manager_add_cache(record.manager, cache, NULL);
    if (status == MM_STORAGE_OK)
        status = append(c, &record, NULL);
    if (status != MM_STORAGE_OK)
        mm_resource_manager_destroy(record.manager);
    return status;
}
static void release_paths(MMSourceCatalogue *c, MMSourcePaths *paths)
{
    if (paths)
        c->storage.allocator.release(c->storage.allocator.context, paths, sizeof(*paths));
}

int mm_source_dispose(MMSourceCatalogue *c)
{
    MMU32 i;
    MMSourceRecord record;
    if (!c || c->storage.buffers[0].locks || c->storage.buffers[1].locks)
        return MM_STORAGE_LOCKED;
    for (i = 0; i < c->count; ++i)
    {
        mm_source_at(c, i, &record);
        mm_resource_manager_destroy(record.manager);
    }
    for (i = 0; i < c->count; ++i)
    {
        mm_source_at(c, i, &record);
        release_paths(c, record.paths);
    }
    c->count = 0;
    return mm_storage_dispose(&c->storage);
}
int mm_source_invalidate(MMSourceCatalogue *c, MMI32 sid)
{
    MMU32 i = c->count;
    MMSourceRecord record;
    MMArray a;
    if (c->storage.buffers[0].locks)
        return MM_STORAGE_LOCKED;
    while (i-- > 0)
    {
        mm_source_at(c, i, &record);
        if (record.sid != sid)
            continue;
        mm_resource_manager_destroy(record.manager);
        release_paths(c, record.paths);
        a = view(c);
        mm_array_delete(&a, i, 1);
        c->count = a.count;
    }
    return MM_STORAGE_OK;
}
MMFilenameValue mm_source_path_view(MMSourcePath *path, unsigned unit)
{
    return unit == 1 ? mm_filename_owned8_view(&path->narrow, NULL) : mm_filename_owned16_view(&path->wide, NULL);
}

static MMSourcePaths *new_paths(MMSourceCatalogue *c)
{
    MMSourcePaths *paths = c->storage.allocator.resize(c->storage.allocator.context, NULL, 0, sizeof(*paths),
                                                      MM_STORAGE_NORMAL);
    if (paths)
    {
        MMFilenameValue local = mm_source_path_view(&paths->local, c->path_unit);
        MMFilenameValue media = mm_source_path_view(&paths->media, c->path_unit);
        memset(paths, 0, sizeof(*paths));
        mm_filename_owned_init(&local, NULL);
        mm_filename_owned_init(&media, NULL);
    }
    return paths;
}

static int acquire(MMSourceCatalogue *c, MMI32 sid, MMSourcePaths *paths, MMSourceRecord *work,
                   MMU32 *position)
{
    MMSourceRecord record;
    MMU32 i = find(c, sid, &record);
    if (!c->path_unit)
        return 0;
    if (i == c->count)
    {
        memset(&record, 0, sizeof(record));
        record.sid = sid;
        record.local_content = 2;
        record.paths = new_paths(c);
        if (!record.paths)
            return 0;
        if (append(c, &record, &i) != MM_STORAGE_OK)
        {
            release_paths(c, record.paths);
            return 0;
        }
    }
    *work = record;
    *paths = *record.paths;
    work->paths = paths;
    *position = i;
    return 1;
}
static void publish(MMSourceCatalogue *c, MMU32 i, const MMSourceRecord *work)
{
    MMSourceRecord record;
    mm_source_at(c, i, &record);
    *record.paths = *work->paths;
    record.local_content = work->local_content;
    record.manager = work->manager;
    put(c, i, &record);
}
static int local(MMSourceCatalogue *c, MMSourceRecord *r, MMU32 i, const MMSourceServices *s)
{
    MMFilenameValue directory = mm_source_path_view(&r->paths->local, c->path_unit);
    int exists;
    if (r->local_content == 2)
    {
        if (directory.state->type == MM_FILENAME_NIL)
        {
            if (!s->build_local(s->context, r->sid, &directory, &exists))
                return 0;
            if (!exists)
                r->local_content = 0;
            publish(c, i, r);
        }
        if (r->local_content == 2)
        {
            if (s->archive_source(s->context, r->sid))
                exists = 1;
            else if (!s->content(s->context, &directory, &exists))
                return 0;
            r->local_content = exists != 0;
            publish(c, i, r);
        }
    }
    return 1;
}
typedef struct SourceArchiveScan
{
    union
    {
        MMFilenameFrame8 narrow;
        MMFilenameFrame16 wide;
    } storage;
    MMFilenameEnumState enumeration;
    MMFilenameEnumFrame frame;
} SourceArchiveScan;

static int begin_archive_scan(SourceArchiveScan *scan, const MMFilenameValue *directory,
                              const MMFilenameEnumHost *files, MMI32 type)
{
    MMU32 frame_bytes;
    if (directory->path.unit == 1)
    {
        mm_filename_frame8_init(&scan->storage.narrow);
        scan->frame = mm_filename_frame8_view(&scan->storage.narrow);
        frame_bytes = sizeof(scan->storage.narrow);
    }
    else
    {
        mm_filename_frame16_init(&scan->storage.wide);
        scan->frame = mm_filename_frame16_view(&scan->storage.wide);
        frame_bytes = sizeof(scan->storage.wide);
    }
    return mm_filename_enum_construct(&scan->enumeration, frame_bytes, NULL, NULL, 0) &&
           mm_filename_enum_init(&scan->enumeration, files, &scan->frame, directory, &type, 1, 0);
}

static int next_archive(SourceArchiveScan *scan, const MMFilenameEnumHost *files, const MMFilenameValue *name)
{
    MMSourcePath storage;
    MMFilenameValue scratch = mm_source_path_view(&storage, name->path.unit);
    mm_filename_owned_init(&scratch, NULL);
    return mm_filename_enum_next(&scan->enumeration, files, &scan->frame, name, NULL, 0, &scratch);
}

int mm_source_probe_archives(const MMFilenameValue *directory, const MMFilenameEnumHost *files, MMI32 type,
                             int *exists)
{
    SourceArchiveScan scan;
    MMSourcePath storage;
    MMFilenameValue name = mm_source_path_view(&storage, directory->path.unit);
    if (!begin_archive_scan(&scan, directory, files, type))
        return 0;
    mm_filename_owned_init(&name, NULL);
    *exists = next_archive(&scan, files, &name);
    mm_filename_enum_free(&scan.enumeration, files, &scan.frame);
    return 1;
}

static MMResourceManager *build_manager(const MMSourceCatalogue *c, const MMSourceRecord *source,
                                        int media, const MMSourceServices *s,
                                        const MMSourceBuildServices *build)
{
    MMResourceManager *manager = mm_resource_manager_create(build->owner, build->storage);
    MMFilenameValue directory = mm_source_path_view(media ? &source->paths->media : &source->paths->local,
                                                    c->path_unit);
    SourceArchiveScan scan;
    MMSourcePath storage;
    MMFilenameValue name = mm_source_path_view(&storage, c->path_unit);
    MMResourceCache *cache;
    MMU32 index;
    int archive, status, failed = 0;
    if (!manager)
        return NULL;
    archive = s->archive_source(s->context, source->sid);
    if (!archive && !begin_archive_scan(&scan, &directory, build->files, build->type))
        goto fail;
    mm_filename_owned_init(&name, NULL);
    for (index = 0; archive ? build->explicit_archive(s->context, source->sid, build->type, index, &name) :
                              next_archive(&scan, build->files, &name); ++index)
    {
        cache = build->open(s->context, &name, build->budget, media);
        if (!cache)
        {
            failed = 1;
            break;
        }
        status = mm_resource_manager_add_cache(manager, cache, NULL);
        mm_resource_cache_release(cache);
        if (status != MM_STORAGE_OK)
        {
            failed = 1;
            break;
        }
    }
    if (!archive)
        mm_filename_enum_free(&scan.enumeration, build->files, &scan.frame);
    if (!failed)
        return manager;
fail:
    mm_resource_manager_destroy(manager);
    return NULL;
}

MMResourceManager *mm_source_manager(MMSourceCatalogue *c, MMI32 sid, int local_only,
                                       const MMSourceServices *s, const MMSourceBuildServices *build)
{
    MMSourcePaths paths;
    MMSourceRecord r;
    MMFilenameValue directory;
    MMU32 i;
    int changed, access = s->access(s->context, sid, NULL);
    if (access == MM_SOURCE_DISABLED || access == MM_SOURCE_MISSING)
    {
        if (!local_only)
            s->retry(s->context, sid);
        return NULL;
    }
    if (!acquire(c, sid, &paths, &r, &i))
        return NULL;
setup:
    if (!local(c, &r, i, s))
        return NULL;
    if (r.local_content == 1)
    {
        if (!r.manager)
        {
            r.manager = build_manager(c, &r, 0, s, build);
            if (!r.manager)
                return NULL;
            publish(c, i, &r);
        }
        return r.manager;
    }
    if (!local_only)
    {
        directory = mm_source_path_view(&paths.media, c->path_unit);
        while (!s->find_media(s->context, sid, &directory, &changed))
        {
            if (!s->retry(s->context, sid))
                return NULL;
            if (!r.manager)
            {
                r.local_content = 2;
                directory = mm_source_path_view(&paths.local, c->path_unit);
                mm_filename_owned_init(&directory, NULL);
                goto setup;
            }
        }
        if (changed)
        {
            if (r.manager && s->moved_open_source)
                s->moved_open_source(s->context);
            publish(c, i, &r);
        }
    }
    if (!r.manager)
    {
        if (local_only)
            return NULL;
        r.manager = build_manager(c, &r, 1, s, build);
        if (!r.manager)
            return NULL;
        publish(c, i, &r);
    }
    return r.manager;
}
int mm_source_local_content(MMSourceCatalogue *c, MMI32 sid, int *exists,
                                  const MMSourceServices *s)
{
    MMSourcePaths paths;
    MMSourceRecord r;
    MMU32 i;
    if (!acquire(c, sid, &paths, &r, &i) || !local(c, &r, i, s))
        return 0;
    *exists = r.local_content == 1;
    return 1;
}
int mm_source_local_path(MMSourceCatalogue *c, MMI32 sid, const MMFilenameValue *output,
                         const MMSourceServices *s)
{
    MMSourcePaths paths;
    MMSourceRecord r;
    MMFilenameValue directory;
    MMU32 i;
    int exists, access = s->access(s->context, sid, output);
    if (access != MM_SOURCE_LEGACY)
        return access == MM_SOURCE_AVAILABLE;
    if (!acquire(c, sid, &paths, &r, &i))
        return 0;
    directory = mm_source_path_view(&paths.local, c->path_unit);
    if (directory.state->type == MM_FILENAME_NIL && (!s->build_local(s->context, sid, &directory, &exists) || !exists))
        return 0;
    publish(c, i, &r);
    mm_filename_owned_copy(output, &directory, 1, NULL);
    return 1;
}
int mm_source_media_path(MMSourceCatalogue *c, MMI32 sid, int ask, const MMFilenameValue *output,
                         const MMSourceServices *s)
{
    MMSourcePaths paths;
    MMSourceRecord r;
    MMFilenameValue directory;
    MMU32 i;
    int changed, access = s->access(s->context, sid, NULL);
    if (access != MM_SOURCE_LEGACY)
    {
        if (access != MM_SOURCE_AVAILABLE && ask)
            s->retry(s->context, sid);
        return access == MM_SOURCE_AVAILABLE;
    }
    if (!acquire(c, sid, &paths, &r, &i))
        return 0;
    directory = mm_source_path_view(&paths.media, c->path_unit);
    while (!s->find_media(s->context, sid, &directory, &changed))
    {
        if (!ask || !s->retry(s->context, sid))
            return 0;
    }
    if (changed)
        publish(c, i, &r);
    mm_filename_owned_copy(output, &directory, 1, NULL);
    return 1;
}
static int find_leaf(const MMFilenameValue *path, const MMStringValue *leaf, MMI32 type,
                     const MMFilenameCaseHost *files)
{
    const void *text = (const unsigned char *)leaf->buffer + leaf->unit;
    return mm_filename_set_leaf(path, &files->path.value, text, mm_string_value_count(leaf), type) &&
           mm_filename_resolve_case(path, files);
}

int mm_source_find_file(MMSourceCatalogue *c, MMI32 sid, int ask, const MMStringValue *leaf,
                        const MMFilenameValue *output, const MMFilenameCaseHost *files,
                        const MMSourceServices *s)
{
    MMI32 type;
    if (!mm_filename_build(output, &files->path, leaf, MM_FILENAME_NIL))
        return 0;
    type = output->state->type;
    if (!mm_source_local_path(c, sid, output, s))
        return 0;
    if (find_leaf(output, leaf, type, files))
        return 1;
    if (!mm_source_media_path(c, sid, ask, output, s))
        return 0;
    if (find_leaf(output, leaf, type, files))
        return 1;
    mm_filename_value_clear(output, &files->path.value);
    return 0;
}
