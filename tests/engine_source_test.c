#include "mm/source.h"
#include "mm/movie_source_ids.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void check(int ok, int line)
{
    if (!ok)
    {
        fprintf(stderr, "source failed at %d\n", line);
        exit(1);
    }
}
#define CHECK(x) check((x), __LINE__)
struct Host;
typedef struct BuildCache
{
    struct Host *host;
    MMResourceCache cache;
    MMReference references;
} BuildCache;
typedef struct Host
{
    MMSourceCatalogue catalogue;
    int access, exists, content, archive, media, retry, install, fail_path, fail_alloc, fail_build, fail_probe;
    int paths, managers, allocations, probes, builds, retries, outputs, output, leaf_calls, leaf_at, prepare,
        cleared, issues;
    int create_fail, begin_fail, open_failure_at, add_fail, file_count, next_calls, begins, archive_count, expect_media;
    MMStorageAllocator manager_allocator;
    BuildCache files[2];
    char log[256];
    int used;
} Host;
static unsigned path_unit;
static void event(Host *h, char c)
{
    CHECK(h->used < 255);
    h->log[h->used++] = c;
    h->log[h->used] = 0;
}
static void reset(Host *h)
{
    h->used = 0;
    h->log[0] = 0;
}
static int directory_id(const MMFilenameValue *path)
{
    unsigned letter;
    CHECK(path->path.unit == path_unit);
    if (path->state->type == MM_FILENAME_NIL)
        return 0;
    CHECK(path->state->type == MM_FILENAME_DIRECTORY && mm_string_value_count(&path->path) == 5);
    if (path_unit == 1)
    {
        const unsigned char *text = path->path.buffer;
        CHECK(text[2] == ':' && text[3] == '\\' && text[4] == 0xe9 && text[5] == '\\');
        letter = text[1];
    }
    else
    {
        const unsigned short *text = path->path.buffer;
        CHECK(text[2] == ':' && text[3] == '\\' && text[4] == 0x03a9 && text[5] == '\\');
        letter = text[1];
    }
    CHECK(letter == 'L' || letter == 'M' || letter == 'N');
    return letter == 'L' ? 10 : 20 + (letter == 'N');
}

static void set_directory(const MMFilenameValue *path, int media)
{
    unsigned char narrow[] = {'L', ':', '\\', 0xe9, '\\'};
    unsigned short wide[] = {'L', ':', '\\', 0x03a9, '\\'};
    if (media)
        narrow[0] = wide[0] = media == 1 ? 'M' : 'N';
    path->state->type = MM_FILENAME_DIRECTORY;
    mm_filename_owned_set_path(path, path->path.unit == 1 ? (const void *)narrow : (const void *)wide, 5, NULL);
}
static void *resize(void *p, void *old, MMU32 before, MMU32 bytes, int priority)
{
    Host *h = (Host *)p;
    void *v;
    int paths = bytes == sizeof(MMSourcePaths) && !old;
    (void)priority;
    if (paths ? h->fail_path : h->fail_alloc)
        return NULL;
    v = malloc(bytes);
    CHECK(v != NULL);
    if (old)
    {
        memcpy(v, old, before < bytes ? before : bytes);
        free(old);
    }
    else
        ++h->allocations;
    if (paths)
        ++h->paths;
    return v;
}
static void release_memory(void *p, void *v, MMU32 bytes)
{
    Host *h = (Host *)p;
    if (bytes == sizeof(MMSourcePaths))
    {
        --h->paths;
        event(h, 'p');
    }
    --h->allocations;
    free(v);
}
static void *allocate_manager(void *p, void *old, MMU32 before, MMU32 bytes, int priority)
{
    Host *h = p;
    void *result;
    event(h, 'N');
    if (h->create_fail)
        return NULL;
    result = resize(p, old, before, bytes, priority);
    if (result)
        ++h->managers;
    return result;
}
static void free_manager(void *p, void *data, MMU32 bytes)
{
    Host *h = p;
    CHECK(h->managers > 0);
    --h->managers;
    event(h, 'm');
    release_memory(p, data, bytes);
}
static int access_source(void *p, MMI32 sid, int kind)
{
    Host *h = (Host *)p;
    CHECK(sid >= 0);
    event(h, 'A');
    if (kind && h->access == 1)
    {
        h->output = 77;
        ++h->outputs;
    }
    return h->access;
}
static int build_local(void *p, MMI32 sid, const MMFilenameValue *path, int *exists)
{
    Host *h = (Host *)p;
    (void)sid;
    ++h->builds;
    event(h, 'B');
    CHECK(!directory_id(path));
    if (h->fail_build)
        return 0;
    *exists = h->exists;
    if (*exists)
        set_directory(path, 0);
    return 1;
}
static int archives(void *p, MMI32 sid)
{
    Host *h = (Host *)p;
    (void)sid;
    event(h, 'H');
    return h->archive;
}
static int content(void *p, const MMFilenameValue *path, int *exists)
{
    Host *h = (Host *)p;
    CHECK(directory_id(path) == 10);
    ++h->probes;
    event(h, 'C');
    *exists = h->content;
    return !h->fail_probe;
}
static int find_media(void *p, MMI32 sid, const MMFilenameValue *path, int *changed)
{
    Host *h = (Host *)p;
    (void)sid;
    event(h, 'D');
    if (!h->media)
        return 0;
    *changed = directory_id(path) != 19 + h->media;
    set_directory(path, h->media);
    return 1;
}
static int retry(void *p, MMI32 sid)
{
    Host *h = (Host *)p;
    (void)sid;
    ++h->retries;
    event(h, 'R');
    if (h->install)
    {
        h->exists = h->content = 1;
        return 1;
    }
    return h->retry;
}
static void output(void *p, const MMFilenameValue *path)
{
    Host *h = (Host *)p;
    h->output = directory_id(path);
    ++h->outputs;
    event(h, 'O');
}
static void moved(void *p)
{
    ++((Host *)p)->issues;
}
static int prepare(void *p)
{
    Host *h = (Host *)p;
    event(h, 'F');
    return h->prepare;
}
static int leaf(void *p)
{
    Host *h = (Host *)p;
    event(h, 'E');
    return ++h->leaf_calls == h->leaf_at;
}
static void clear_output(void *p)
{
    Host *h = (Host *)p;
    h->output = 0;
    ++h->cleared;
    event(h, 'Z');
}
static MMSourceServices init(Host *h)
{
    MMStorageAllocator a;
    MMSourceServices s;
    memset(h, 0, sizeof(*h));
    h->prepare = 1;
    h->manager_allocator.context = h;
    h->manager_allocator.resize = allocate_manager;
    h->manager_allocator.release = free_manager;
    a.context = h;
    a.resize = resize;
    a.release = release_memory;
    CHECK(mm_source_init(&h->catalogue, path_unit, &a) == MM_STORAGE_OK);
    memset(&s, 0, sizeof(s));
    s.context = h;
    s.access = access_source;
    s.build_local = build_local;
    s.archive_source = archives;
    s.content = content;
    s.find_media = find_media;
    s.retry = retry;
    s.output = output;
    s.moved_open_source = moved;
    s.prepare_file = prepare;
    s.find_leaf = leaf;
    s.clear_output = clear_output;
    return s;
}
static void finish(Host *h)
{
    CHECK(mm_source_dispose(&h->catalogue) == MM_STORAGE_OK);
    CHECK(!h->paths && !h->managers && !h->allocations && !h->file_count && !h->catalogue.count);
    CHECK(mm_source_dispose(&h->catalogue) == MM_STORAGE_OK);
}
static MMResourceManager *lookup(Host *, MMI32, int, const MMSourceServices *);

static void lookup_cases(void)
{
    Host h;
    MMSourceServices s;
    MMSourceRecord record;
    MMResourceManager *manager;
    int exists;
    s = init(&h);
    h.access = MM_SOURCE_DISABLED;
    h.retry = 1;
    CHECK(!lookup(&h, 42, 1, &s) && !h.catalogue.count && !h.retries);
    CHECK(!lookup(&h, 42, 0, &s) && !h.catalogue.count && h.retries == 1);
    finish(&h);
    s = init(&h);
    h.exists = 1;
    CHECK(!lookup(&h, 42, 1, &s) && h.catalogue.count == 1 && !h.retries &&
          h.builds == 1);
    CHECK(!lookup(&h, 42, 1, &s) && h.builds == 1);
    h.install = 1;
    reset(&h);
    manager = lookup(&h, 42, 0, &s);
    CHECK(manager && h.retries == 1 && h.builds == 2 && h.managers == 1);
    CHECK(!strcmp(h.log, "ADRBHCNHLQ"));
    reset(&h);
    CHECK(lookup(&h, 42, 1, &s) == manager && !strcmp(h.log, "A"));
    h.access = MM_SOURCE_MISSING;
    reset(&h);
    CHECK(!lookup(&h, 42, 1, &s) && !strcmp(h.log, "A"));
    CHECK(h.managers == 1);
    CHECK(mm_source_invalidate(&h.catalogue, 42) == MM_STORAGE_OK && !h.paths && !h.managers &&
          !h.catalogue.count);
    finish(&h);
    s = init(&h);
    h.media = h.expect_media = 1;
    manager = lookup(&h, 42, 0, &s);
    CHECK(manager && !strcmp(h.log, "ABDNHMQ"));
    reset(&h);
    CHECK(lookup(&h, 42, 1, &s) == manager && !strcmp(h.log, "A"));
    h.media = 2;
    reset(&h);
    CHECK(lookup(&h, 42, 0, &s) == manager && !strcmp(h.log, "AD") && h.issues == 1);
    CHECK(mm_source_media_path(&h.catalogue, 42, 0, &s) && h.output == 21);
    h.media = 0;
    reset(&h);
    CHECK(!lookup(&h, 42, 0, &s) && !strcmp(h.log, "ADR") && h.managers == 1);
    finish(&h);
    s = init(&h);
    h.exists = 1;
    h.archive = 1;
    h.fail_probe = 1;
    CHECK(lookup(&h, 42, 1, &s) && !h.probes && !strcmp(h.log, "ABHNHQ"));
    finish(&h);
    s = init(&h);
    h.exists = 1;
    h.fail_probe = 1;
    exists = 99;
    CHECK(!mm_source_local_content(&h.catalogue, 42, &exists, &s) && exists == 99);
    CHECK(mm_source_at(&h.catalogue, 0, &record) == MM_STORAGE_OK && record.local_content == 2);
    h.fail_probe = 0;
    h.content = 1;
    CHECK(mm_source_local_content(&h.catalogue, 42, &exists, &s) && exists == 1 && h.builds == 1);
    finish(&h);
    s = init(&h);
    h.fail_path = 1;
    CHECK(!lookup(&h, 42, 1, &s) && !h.paths && !h.catalogue.count);
    h.fail_path = 0;
    h.fail_alloc = 1;
    CHECK(!lookup(&h, 42, 1, &s) && !h.paths && !h.catalogue.count);
    h.fail_alloc = 0;
    h.exists = h.content = 1;
    h.create_fail = 1;
    CHECK(!lookup(&h, 42, 1, &s) && h.catalogue.count == 1 && !h.managers);
    h.create_fail = 0;
    CHECK(lookup(&h, 42, 1, &s) && h.builds == 1);
    finish(&h);
}
static void paths_cases(void)
{
    Host h;
    MMSourceServices s;
    int i;
    s = init(&h);
    h.access = MM_SOURCE_AVAILABLE;
    h.output = 99;
    CHECK(mm_source_media_path(&h.catalogue, 42, 1, &s) && h.output == 99 && !h.outputs &&
          !h.catalogue.count);
    CHECK(mm_source_local_path(&h.catalogue, 42, &s) && h.output == 77 && h.outputs == 1 &&
          !h.catalogue.count);
    finish(&h);
    s = init(&h);
    h.exists = 1;
    h.media = 1;
    h.leaf_at = 2;
    CHECK(mm_source_find_file(&h.catalogue, 42, 0, &s) && h.output == 20 && h.leaf_calls == 2 &&
          !h.cleared);
    finish(&h);
    s = init(&h);
    h.media = 1;
    CHECK(!mm_source_find_file(&h.catalogue, 42, 1, &s) && !h.leaf_calls && !h.retries);
    finish(&h);
    s = init(&h);
    h.exists = h.media = 1;
    CHECK(!mm_source_find_file(&h.catalogue, 42, 0, &s) && h.cleared == 1 && h.output == 0 &&
          h.leaf_calls == 2);
    finish(&h);
    s = init(&h);
    h.exists = h.content = 1;
    for (i = 0; i < 8; ++i)
        CHECK(lookup(&h, i + 1, 1, &s) != NULL);
    CHECK(h.managers == 8 && h.catalogue.count == 8);
    CHECK(mm_source_invalidate(&h.catalogue, 3) == MM_STORAGE_OK && h.catalogue.count == 7 &&
          h.managers == 7);
    CHECK(mm_storage_lock(&h.catalogue.storage, 0) == MM_STORAGE_OK);
    CHECK(mm_source_invalidate(&h.catalogue, 1) == MM_STORAGE_LOCKED && h.catalogue.count == 7);
    CHECK(mm_source_dispose(&h.catalogue) == MM_STORAGE_LOCKED && h.managers == 7);
    CHECK(mm_storage_unlock(&h.catalogue.storage, 0) == MM_STORAGE_OK);
    reset(&h);
    finish(&h);
    CHECK(!strcmp(h.log, "mmmmmmmppppppp"));
}
static void *allocate_rows(void *p, void *old, MMU32 before, MMU32 bytes, int priority)
{
    Host *h = p;
    event(h, 'A');
    return h->add_fail ? NULL : resize(p, old, before, bytes, priority);
}
static int begin(void *p, const MMFilenameValue *directory, int media)
{
    Host *h = (Host *)p;
    CHECK(media == h->expect_media && directory_id(directory) == (media ? 20 : 10));
    ++h->begins;
    event(h, media ? 'M' : 'L');
    return !h->begin_fail;
}
static int next(void *p, MMI32 sid, MMU32 index, int archive)
{
    Host *h = (Host *)p;
    CHECK(sid >= 0 && archive == h->archive);
    ++h->next_calls;
    event(h, 'Q');
    return index < (MMU32)h->archive_count;
}
static void release_file(void *p)
{
    BuildCache *file = p;
    Host *h = file->host;
    CHECK(h->file_count > 0);
    --h->file_count;
    event(h, 'f');
}
static MMResourceCache *open_file(void *p, MMI32 budget, int media)
{
    Host *h = (Host *)p;
    BuildCache *file;
    CHECK(budget == 128 && media == h->expect_media);
    event(h, 'O');
    if (h->open_failure_at == h->next_calls)
        return NULL;
    CHECK(h->next_calls >= 1 && h->next_calls <= 2);
    file = &h->files[h->next_calls - 1];
    file->host = h;
    file->cache.owner = file;
    file->cache.references = &file->references;
    file->cache.services.destroy_owner = release_file;
    mm_reference_init(&file->references);
    ++h->file_count;
    return &file->cache;
}
static MMResourceManager *lookup(Host *h, MMI32 sid, int local_only, const MMSourceServices *s)
{
    MMStorageAllocator rows = {NULL, allocate_rows, release_memory};
    MMSourceBuildServices build = {NULL, NULL, 128, begin, next, open_file};
    rows.context = h;
    build.owner = &h->manager_allocator;
    build.storage = &rows;
    return mm_source_manager(&h->catalogue, sid, local_only, s, &build);
}
static void build_cases(void)
{
    Host h;
    MMSourceServices s;
    MMSourceRecord record;
    MMResourceManager *manager;
    int mode;
    for (mode = 0; mode < 8; ++mode)
    {
        s = init(&h);
        h.media = h.expect_media = mode == 7;
        h.exists = h.content = !h.media;
        h.archive_count = 2;
        h.create_fail = mode == 1;
        h.begin_fail = mode == 2;
        h.open_failure_at = mode == 3 ? 1 : mode == 6 ? 2 : 0;
        h.add_fail = mode == 4;
        h.archive = mode == 5;
        manager = lookup(&h, 42, !h.media, &s);
        CHECK((manager != NULL) == (mode == 0 || mode == 5 || mode == 7));
        CHECK(mm_source_at(&h.catalogue, 0, &record) == MM_STORAGE_OK && record.manager == manager);
        if (manager)
        {
            CHECK(manager->count == 2 && h.file_count == 2 && h.next_calls == 3 && h.begins == !h.archive);
            CHECK(mm_resource_manager_at(manager, 0) == &h.files[0].cache && h.files[0].references.count == 1);
            CHECK(mm_resource_manager_at(manager, 1) == &h.files[1].cache && h.files[1].references.count == 1);
        }
        else
            CHECK(!h.managers && !h.file_count);
        if (mode == 4)
            CHECK(!strcmp(h.log, "ABHCNHLQOAAfm"));
        if (mode == 6)
        {
            CHECK(!strcmp(h.log, "ABHCNHLQOAQOfm"));
            h.open_failure_at = h.next_calls = 0;
            manager = lookup(&h, 42, 1, &s);
            CHECK(manager && manager->count == 2 && h.builds == 1);
            CHECK(mm_source_invalidate(&h.catalogue, 42) == MM_STORAGE_OK && !h.file_count && !h.managers);
        }
        finish(&h);
    }
}
static int released_archives;
static void release_archive(void *archive)
{
    CHECK(*(int *)archive == 42);
    ++released_archives;
}

static void generated_sources(void)
{
    MMMovieSourceIds sources, reopened;
    MMStorageAllocator allocator = {NULL, resize, release_memory};
    Host h;
    MMI32 id;
    int archive = 42, duplicate = 99;
    void *found;
    memset(&h, 0, sizeof(h));
    allocator.context = &h;
    released_archives = 0;
    CHECK(mm_movie_source_ids_init(&sources, &allocator));
    CHECK(mm_movie_source_ids_init(&reopened, NULL));
    CHECK(mm_movie_source_ids_retail_alias(&sources, &id) && id == 2);
    h.fail_alloc = 1;
    CHECK(mm_movie_source_ids_add(&sources, 7, &archive) == MM_MOVIE_SOURCE_ID_MEMORY && !sources.count);
    CHECK(!mm_movie_source_ids_find(&sources, 7, NULL) && !released_archives);
    h.fail_alloc = 0;
    CHECK(mm_movie_source_ids_add(&sources, 7, NULL) == MM_MOVIE_SOURCE_ID_ADDED);
    CHECK(mm_movie_source_ids_retail_alias(&sources, &id) && id == 8);
    CHECK(mm_movie_source_ids_add(&sources, 0x7ffffffeL, NULL) == MM_MOVIE_SOURCE_ID_ADDED);
    CHECK(mm_movie_source_ids_retail_alias(&sources, &id) && id == 0x7fffffffL);
    CHECK(mm_movie_source_ids_add(&sources, 0x7fffffffL, NULL) == MM_MOVIE_SOURCE_ID_ADDED);
    CHECK(mm_movie_source_ids_add(&sources, 2, NULL) == MM_MOVIE_SOURCE_ID_ADDED);
    CHECK(mm_movie_source_ids_retail_alias(&sources, &id) && id == 3);
    CHECK(mm_movie_source_ids_take(&sources, 0x7ffffffdL, &id) && id == 0x7ffffffcL);
    CHECK(mm_movie_source_ids_add(&sources, id, &archive) == MM_MOVIE_SOURCE_ID_ADDED);
    CHECK(mm_movie_source_ids_add(&sources, id, &duplicate) == MM_MOVIE_SOURCE_ID_KNOWN);
    CHECK(mm_movie_source_ids_find(&sources, id, &found) && found == &archive);

    mm_movie_source_ids_limit(&reopened, sources.next);
    CHECK(mm_movie_source_ids_take(&reopened, 2, &id) && id == 0x7ffffffbL);
    mm_movie_source_ids_swap(&sources, &reopened);
    mm_movie_source_ids_clear(&reopened, release_archive);
    CHECK(released_archives == 1 && !h.allocations);
    CHECK(mm_movie_source_ids_take(&sources, 2, &id) && id == 0x7ffffffaL);
    mm_movie_source_ids_limit(&sources, 4);
    CHECK(mm_movie_source_ids_add(&sources, 4, NULL) == MM_MOVIE_SOURCE_ID_ADDED);
    CHECK(!mm_movie_source_ids_take(&sources, 3, &id) && id == 0x7ffffffaL);
    CHECK(mm_movie_source_ids_take(&sources, 2, &id) && id == 3);
    mm_movie_source_ids_clear(&sources, release_archive);
    CHECK(!mm_movie_source_ids_take(&sources, 2, &id) && released_archives == 1);
}

int main(void)
{
    for (path_unit = 1; path_unit <= 2; ++path_unit)
    {
        lookup_cases();
        paths_cases();
        build_cases();
    }
    generated_sources();
    puts("source C89 checks passed");
    return 0;
}
