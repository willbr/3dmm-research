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
    int paths, managers, allocations, probes, builds, retries, leaf_calls, leaf_at, prepare, issues;
    char leaf_drives[2];
    int create_fail, begin_fail, open_failure_at, add_fail, file_count, next_calls, begins, archive_count, expect_media;
    int iterators, closes, filtered;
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
static int access_source(void *p, MMI32 sid, const MMFilenameValue *output)
{
    Host *h = (Host *)p;
    CHECK(sid >= 0);
    event(h, 'A');
    if (output && h->access == MM_SOURCE_AVAILABLE)
        set_directory(output, 0);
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
    {
        set_directory(path, 0);
        if (h->begin_fail)
        {
            unsigned char narrow[250];
            unsigned short wide[250];
            int i;
            for (i = 0; i < 250; ++i)
                narrow[i] = wide[i] = (unsigned short)(i == 249 ? '\\' : 'x');
            CHECK(mm_string_value_append(&path->path, path_unit == 1 ? (const void *)narrow : (const void *)wide,
                                         250));
        }
    }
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
    CHECK(h->begin_fail ? mm_string_value_count(&path->path) == 255 : directory_id(path) == 10);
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
static void moved(void *p)
{
    ++((Host *)p)->issues;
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
    s.moved_open_source = moved;
    return s;
}
static void finish(Host *h)
{
    CHECK(mm_source_dispose(&h->catalogue) == MM_STORAGE_OK);
    CHECK(!h->paths && !h->managers && !h->allocations && !h->file_count && !h->catalogue.count && !h->iterators);
    CHECK(mm_source_dispose(&h->catalogue) == MM_STORAGE_OK);
}
static MMResourceManager *lookup(Host *, MMI32, int, const MMSourceServices *);

static void lookup_cases(void)
{
    Host h;
    MMSourceServices s;
    MMSourceRecord record;
    MMResourceManager *manager;
    MMSourcePath storage;
    MMFilenameValue directory = mm_source_path_view(&storage, path_unit);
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
    mm_filename_owned_init(&directory, NULL);
    CHECK(mm_source_media_path(&h.catalogue, 42, 0, &directory, &s) && directory_id(&directory) == 21);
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
    MMSourcePath storage;
    MMFilenameValue directory = mm_source_path_view(&storage, path_unit);
    int i;
    s = init(&h);
    h.access = MM_SOURCE_AVAILABLE;
    set_directory(&directory, 1);
    CHECK(mm_source_media_path(&h.catalogue, 42, 1, &directory, &s) && directory_id(&directory) == 20 &&
          !h.catalogue.count);
    CHECK(mm_source_local_path(&h.catalogue, 42, &directory, &s) && directory_id(&directory) == 10 &&
          !h.catalogue.count);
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
enum { ARCHIVE_TYPE = 0x33434eL };

static unsigned character(const void *path, size_t index)
{
    return path_unit == 1 ? ((const unsigned char *)path)[index] : ((const unsigned short *)path)[index];
}

static const char *archive_leaf(unsigned index)
{
    CHECK(index < 2);
    return index == 0 ? "Z.3CN" : "A.3CN";
}

static void raw_leaf(void *out, const char *leaf)
{
    size_t i, count = strlen(leaf) + 1;
    if (path_unit == 1)
        memcpy(out, leaf, count);
    else
        for (i = 0; i < count; ++i)
            ((unsigned short *)out)[i] = (unsigned char)leaf[i];
}

static int next_file(void *p, void *iterator, void *name, MMI32 capacity, MMFilenameEnumInfo *info)
{
    Host *h = p;
    unsigned index = h->next_calls;
    CHECK(iterator == h && h->iterators == 1 && capacity >= 6);
    info->directory = info->hidden = info->system = info->link = 0;
    if (h->filtered == 1)
    {
        h->filtered = 2;
        raw_leaf(name, "D.TXT");
        return MM_FILENAME_CASE_ENTRY;
    }
    ++h->next_calls;
    event(h, 'Q');
    if (index >= (unsigned)h->archive_count)
        return MM_FILENAME_CASE_END;
    raw_leaf(name, archive_leaf(index));
    return MM_FILENAME_CASE_ENTRY;
}

static int first_file(void *p, const void *pattern, void **iterator, void *name, MMI32 capacity,
                       MMFilenameEnumInfo *info)
{
    Host *h = p;
    CHECK(character(pattern, 0) == (h->expect_media ? 'M' : 'L') && character(pattern, 1) == ':' &&
          character(pattern, 2) == '\\' && character(pattern, 3) == (path_unit == 1 ? 0xe9U : 0x03a9U) &&
          character(pattern, 4) == '\\' && character(pattern, 5) == '*' && !character(pattern, 6));
    CHECK(!h->iterators);
    ++h->iterators;
    ++h->begins;
    event(h, h->expect_media ? 'M' : 'L');
    *iterator = h;
    return next_file(p, h, name, capacity, info);
}

static void close_files(void *p, void *iterator)
{
    Host *h = p;
    CHECK(iterator == h && h->iterators == 1);
    --h->iterators;
    ++h->closes;
}

static unsigned upper(void *context, unsigned ch)
{
    (void)context;
    return ch >= 'a' && ch <= 'z' ? ch - 'a' + 'A' : ch;
}

static int separator(void *context, unsigned ch)
{
    (void)context;
    return ch == '\\';
}

static void check_leaf(const void *path, const char *leaf)
{
    size_t i;
    for (i = 0; i <= strlen(leaf); ++i)
        CHECK(character(path, i) == (unsigned char)leaf[i]);
}

static MMI32 full_path(void *context, const void *input, void *output, MMI32 capacity)
{
    Host *h = context;
    check_leaf(input, "retry.3cn");
    CHECK(capacity > 12);
    event(h, 'F');
    if (!h->prepare)
        return 0;
    raw_leaf(output, "P:\\retry.3cn");
    return 12;
}

static int file_info(void *context, const void *name, MMFilenameInfo *info)
{
    Host *h = context;
    unsigned drive = character(name, 0);
    CHECK(drive == 'L' || drive == 'M');
    CHECK(h->leaf_calls < 2);
    h->leaf_drives[h->leaf_calls] = (char)drive;
    check_leaf((const unsigned char *)name + 5 * path_unit, "retry.3cn");
    event(h, 'E');
    info->directory = info->hidden = info->system = 0;
    return ++h->leaf_calls == h->leaf_at ? MM_FILENAME_FOUND : MM_FILENAME_MISSING;
}

static void check_file_path(const MMFilenameValue *path, int drive)
{
    const void *text = path->path.buffer;
    size_t start = drive == 'P' ? 3 : 5;
    CHECK(path->state->type == ARCHIVE_TYPE && character(text, 1) == (unsigned)drive);
    CHECK(character(text, 2) == ':' && character(text, 3) == '\\');
    if (start == 5)
        CHECK(character(text, 4) == (path_unit == 1 ? 0xe9U : 0x03a9U) && character(text, 5) == '\\');
    check_leaf((const unsigned char *)text + (start + 1) * path_unit, "retry.3cn");
}

static void file_search_cases(void)
{
    static const unsigned char narrow[] = "retry.3cn";
    static const unsigned short wide[] = {'r','e','t','r','y','.','3','c','n'};
    Host h;
    MMSourceServices s;
    MMSourcePath storage, leaf_storage;
    MMFilenameValue output = mm_source_path_view(&storage, path_unit);
    MMFilenameValue text = mm_source_path_view(&leaf_storage, path_unit);
    MMFilenameCaseHost files = {0};
    files.path.context = &h;
    files.path.full_path = full_path;
    files.path.value.upper = upper;
    files.path.value.separator = separator;
    files.path.info = file_info;
    mm_filename_owned_init(&output, NULL);
    mm_string_value_set(&text.path, path_unit == 1 ? (const void *)narrow : (const void *)wide, 9);

    s = init(&h);
    h.prepare = 0;
    set_directory(&output, 0);
    CHECK(!mm_source_find_file(&h.catalogue, 42, 1, &text.path, &output, &files, &s));
    CHECK(!strcmp(h.log, "F") && output.state->type == MM_FILENAME_NIL);
    finish(&h);

    s = init(&h);
    h.media = 1;
    CHECK(!mm_source_find_file(&h.catalogue, 42, 1, &text.path, &output, &files, &s) && !h.leaf_calls && !h.retries);
    check_file_path(&output, 'P');
    finish(&h);

    s = init(&h);
    h.exists = 1;
    h.leaf_at = 1;
    CHECK(mm_source_find_file(&h.catalogue, 42, 0, &text.path, &output, &files, &s) && h.leaf_calls == 1);
    check_file_path(&output, 'L');
    finish(&h);

    s = init(&h);
    h.exists = 1;
    CHECK(!mm_source_find_file(&h.catalogue, 42, 1, &text.path, &output, &files, &s));
    CHECK(h.leaf_calls == 1 && h.retries == 1);
    check_file_path(&output, 'L');
    finish(&h);

    s = init(&h);
    h.exists = h.media = 1;
    h.leaf_at = 2;
    CHECK(mm_source_find_file(&h.catalogue, 42, 0, &text.path, &output, &files, &s));
    CHECK(h.leaf_calls == 2 && h.leaf_drives[0] == 'L' && h.leaf_drives[1] == 'M');
    check_file_path(&output, 'M');
    finish(&h);

    s = init(&h);
    h.exists = h.media = 1;
    CHECK(!mm_source_find_file(&h.catalogue, 42, 0, &text.path, &output, &files, &s));
    CHECK(h.leaf_calls == 2 && output.state->type == MM_FILENAME_NIL && !mm_string_value_count(&output.path));
    finish(&h);

    s = init(&h);
    h.access = MM_SOURCE_AVAILABLE;
    h.leaf_at = 2;
    CHECK(mm_source_find_file(&h.catalogue, 42, 0, &text.path, &output, &files, &s));
    CHECK(h.leaf_calls == 2 && h.leaf_drives[0] == 'L' && h.leaf_drives[1] == 'L' && !h.catalogue.count);
    check_file_path(&output, 'L');
    finish(&h);
}

static MMFilenameEnumHost file_services(Host *h)
{
    MMFilenameEnumHost files = {0};
    files.path.value.upper = upper;
    files.path.value.separator = separator;
    files.context = h;
    files.first = first_file;
    files.next = next_file;
    files.close = close_files;
    return files;
}

static void probe_cases(void)
{
    Host h;
    MMSourcePath storage;
    MMFilenameValue directory = mm_source_path_view(&storage, path_unit);
    MMFilenameEnumHost files = file_services(&h);
    int exists;
    memset(&h, 0, sizeof(h));
    set_directory(&directory, 0);
    h.filtered = 1;
    h.archive_count = 2;
    CHECK(mm_source_probe_archives(&directory, &files, ARCHIVE_TYPE, &exists) && exists);
    CHECK(h.filtered == 2 && h.next_calls == 1 && h.closes == 1 && !h.iterators);
    memset(&h, 0, sizeof(h));
    CHECK(mm_source_probe_archives(&directory, &files, ARCHIVE_TYPE, &exists) && !exists);
    CHECK(h.begins == 1 && h.closes == 1 && !h.iterators);
}

static int explicit_archive(void *p, MMI32 sid, MMI32 type, MMU32 index, const MMFilenameValue *name)
{
    Host *h = p;
    union { char narrow[6]; unsigned short wide[6]; } leaf;
    CHECK(sid >= 0 && type == ARCHIVE_TYPE && h->archive && !h->begins);
    ++h->next_calls;
    event(h, 'Q');
    if (index >= (MMU32)h->archive_count)
        return 0;
    set_directory(name, h->expect_media);
    raw_leaf(&leaf, archive_leaf(index));
    CHECK(mm_string_value_append(&name->path, &leaf, 5));
    name->state->type = ARCHIVE_TYPE;
    return 1;
}
static void release_file(void *p)
{
    BuildCache *file = p;
    Host *h = file->host;
    CHECK(h->file_count > 0);
    --h->file_count;
    event(h, 'f');
}
static MMResourceCache *open_file(void *p, MMFilenameValue *name, MMI32 budget, int media)
{
    Host *h = (Host *)p;
    BuildCache *file;
    const char *leaf;
    size_t i;
    CHECK(budget == 128 && media == h->expect_media);
    CHECK(name->state->type == ARCHIVE_TYPE && mm_string_value_count(&name->path) == 10);
    CHECK(character(name->path.buffer, 1) == (media ? 'M' : 'L'));
    leaf = archive_leaf(h->next_calls - 1);
    for (i = 0; i < 5; ++i)
        CHECK(character(name->path.buffer, 6 + i) == (unsigned char)leaf[i]);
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
    MMFilenameEnumHost files = file_services(h);
    MMSourceBuildServices build = {NULL, NULL, 128, ARCHIVE_TYPE, NULL, explicit_archive, open_file};
    rows.context = h;
    build.owner = &h->manager_allocator;
    build.storage = &rows;
    build.files = &files;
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
        h.filtered = mode == 0;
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
        CHECK(h.closes == h.begins && !h.iterators);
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
        file_search_cases();
        probe_cases();
        build_cases();
    }
    generated_sources();
    puts("source C89 checks passed");
    return 0;
}
