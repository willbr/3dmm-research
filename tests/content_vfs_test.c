#include "mm/content_vfs.h"
#include "mm/stock_content.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(value)                                                                                                   \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(value))                                                                                                  \
        {                                                                                                              \
            fprintf(stderr, "VFS line %d: %s\n", __LINE__, #value);                                                    \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)
typedef struct Memory
{
    int opened, closed;
    MMVfsPosition last;
} Memory;
static void *memory_open(void *context, const char *location)
{
    Memory *memory;
    memory = (Memory *)context;
    if (strcmp(location, "first"))
        return NULL;
    ++memory->opened;
    return memory;
}
static size_t memory_read(void *context, void *handle, MMVfsPosition position, void *buffer, size_t count)
{
    Memory *memory;
    unsigned char *bytes;
    size_t i;
    memory = (Memory *)context;
    if (handle != context)
        return 0;
    memory->last = position;
    bytes = (unsigned char *)buffer;
    for (i = 0; i < count; ++i)
        bytes[i] = (unsigned char)((position.low + i) & 255);
    return count;
}
static void memory_close(void *context, void *handle)
{
    Memory *memory;
    memory = (Memory *)context;
    if (handle == context)
        ++memory->closed;
}
typedef struct PortableSizes
{
    MMVfsPosition archive, thumbnail;
    char order[2];
    size_t inspected;
} PortableSizes;
static int portable_size(void *context, const char *location, MMVfsPosition *size)
{
    PortableSizes *sizes = (PortableSizes *)context;
    if (sizes->inspected >= sizeof(sizes->order))
        return 0;
    if (!strcmp(location, "archive"))
    {
        sizes->order[sizes->inspected++] = 'C';
        *size = sizes->archive;
        return 1;
    }
    if (!strcmp(location, "thumb"))
    {
        sizes->order[sizes->inspected++] = 'T';
        *size = sizes->thumbnail;
        return 1;
    }
    return 0;
}
static int portable_mounts(MMVfs *vfs)
{
    MMVfsMount files[] = {{"A.3TH", "thumb"}, {"Z.3cn", "archive"},
                          {"Z.3cn", "shadowed"}, {"notes.txt", NULL}};
    MMVfsMount broken = {"another.3cn", "missing"};
    PortableSizes sizes = {{0, 0xffffffffUL}, {0, 5}, {0, 0}, 0};
    MMVfsPortableCheck check = {NULL, portable_size, {1, 4}, 0};
    check.context = &sizes;
    CHECK(mm_vfs_replace_portable(vfs, files, 4, &check) == MM_VFS_OK);
    CHECK(sizes.inspected == 2 && !memcmp(sizes.order, "TC", 2));
    CHECK(!strcmp(mm_vfs_resolve(vfs, "v3dmm", "Z.3cn"), "archive"));
    CHECK(!mm_vfs_resolve(vfs, "v3dmm", "notes.txt") && !mm_vfs_resolve(vfs, "v3dmm", "B.3cn"));
    CHECK(!strcmp(mm_vfs_resolve(vfs, "3dmovie", "B.3cn"), "second"));
    check.archives_first = 1;
    --check.budget.low;
    files[0].name = "B.3th";
    sizes.inspected = 0;
    CHECK(mm_vfs_replace_portable(vfs, files, 4, &check) == MM_VFS_BUDGET);
    CHECK(sizes.inspected == 2 && !memcmp(sizes.order, "CT", 2));
    CHECK(!mm_vfs_resolve(vfs, "v3dmm", "B.3th"));
    CHECK(mm_vfs_replace_portable(vfs, &broken, 1, &check) == MM_VFS_IO);
    CHECK(!mm_vfs_resolve(vfs, "v3dmm", "another.3cn"));
    CHECK(!strcmp(mm_vfs_resolve(vfs, "v3dmm", "A.3th"), "thumb"));
    sizes.inspected = 0;
    check.budget.high = check.budget.low = sizes.archive.high = 0xffffffffUL;
    CHECK(mm_vfs_replace_portable(vfs, files, 4, &check) == MM_VFS_BUDGET);
    files[2].name = "z.3cn";
    sizes.inspected = 0;
    CHECK(mm_vfs_replace_portable(vfs, files, 4, &check) == MM_VFS_CASE && sizes.inspected == 0);
    CHECK(!strcmp(mm_vfs_resolve(vfs, "v3dmm", "Z.3cn"), "archive"));
    return 0;
}

typedef struct PortableStream
{
    size_t offered, inspected;
    int fail;
} PortableStream;

static int read_portable_stream(void *context, MMVfsVisit *visit, void *receiver)
{
    PortableStream *stream = context;
    MMVfsMount file;
    char name[32], location[32];
    unsigned i;
    file.name = name;
    file.location = location;
    for (i = 0; i < 12; ++i)
    {
        sprintf(name, "archive-%02u.3cn", i);
        sprintf(location, "location-%02u", i);
        ++stream->offered;
        if (!visit(receiver, &file) || (stream->fail && i == 4))
            return MM_VFS_IO;
    }
    memset(name, 0, sizeof(name));
    memset(location, 0, sizeof(location));
    return MM_VFS_OK;
}

static int stream_size(void *context, const char *location, MMVfsPosition *size)
{
    PortableStream *stream = context;
    char expected[32];
    sprintf(expected, "location-%02u", (unsigned)stream->inspected++);
    size->high = 0;
    size->low = 1;
    return !strcmp(location, expected);
}

static int streamed_mounts(MMVfs *vfs)
{
    PortableStream stream = {0};
    MMVfsPortableCheck check = {NULL, stream_size, {0, 12}, 1};
    MMVfsPortableMounts *previous = NULL, *saved;
    check.context = &stream;
    CHECK(mm_vfs_stage_portable_from(vfs, read_portable_stream, &stream, &check, &previous) == MM_VFS_OK);
    CHECK(previous && stream.offered == 12 && stream.inspected == 12);
    CHECK(!strcmp(mm_vfs_resolve(vfs, "v3dmm", "archive-11.3cn"), "location-11"));
    CHECK(!mm_vfs_resolve(vfs, "v3dmm", "Z.3cn"));
    saved = previous;
    stream.offered = stream.inspected = 0;
    stream.fail = 1;
    CHECK(mm_vfs_stage_portable_from(vfs, read_portable_stream, &stream, &check, &previous) == MM_VFS_IO);
    CHECK(previous == saved && stream.offered == 5 && !stream.inspected);
    CHECK(!strcmp(mm_vfs_resolve(vfs, "v3dmm", "archive-11.3cn"), "location-11"));
    mm_vfs_restore_portable(vfs, previous);
    CHECK(!strcmp(mm_vfs_resolve(vfs, "v3dmm", "Z.3cn"), "archive"));
    CHECK(!strcmp(mm_vfs_resolve(vfs, "3dmovie", "B.3cn"), "second"));
    return 0;
}

static int scan_directory(void *context, const char *directory, MMVfsVisit *visit, void *mounts)
{
    const MMVfsMount files[] = {{"P.3CN", "pack"}, {"cover.3TH", "cover"}, {".3cn", "hidden"},
                                {"readme.txt", "readme"}};
    const MMVfsMount collision = {"p.3cn", "other"};
    const int mode = *(const int *)context;
    size_t i;
    if (strcmp(directory, "fixture"))
        return MM_VFS_IO;
    for (i = 0; i < sizeof(files) / sizeof(files[0]); ++i)
        if (!visit(mounts, files + i))
            return MM_VFS_IO;
    if (mode == 1)
        return MM_VFS_IO;
    if (mode == 2 && !visit(mounts, &collision))
        return MM_VFS_IO;
    return MM_VFS_OK;
}

static int directory_mounts(MMVfs *vfs)
{
    int mode = 1;
    CHECK(mm_vfs_mount_directory(vfs, "pack", "fixture", scan_directory, &mode) == MM_VFS_IO);
    CHECK(!mm_vfs_mounted(vfs, "pack"));
    mode = 2;
    CHECK(mm_vfs_mount_directory(vfs, "pack", "fixture", scan_directory, &mode) == MM_VFS_CASE);
    CHECK(!mm_vfs_mounted(vfs, "pack"));
    mode = 0;
    CHECK(mm_vfs_mount_directory(vfs, "pack", "fixture", scan_directory, &mode) == MM_VFS_OK);
    CHECK(!strcmp(mm_vfs_resolve(vfs, "pack", "p.3cn"), "pack"));
    CHECK(!strcmp(mm_vfs_resolve(vfs, "pack", "cover.3th"), "cover"));
    CHECK(!mm_vfs_resolve(vfs, "pack", ".3cn") && !mm_vfs_resolve(vfs, "pack", "readme.txt"));
    return 0;
}

typedef struct StockCase
{
    MMStockStatus managed, external, root_short, root_title, parent_short, parent_title;
    int root_mount, parent_mount;
    int archive_mode;
    char order[16];
    size_t count;
} StockCase;

static void stock_step(StockCase *test, char step)
{
    test->order[test->count++] = step;
    test->order[test->count] = 0;
}

static MMStockStatus stock_probe(void *context, MMStockLocation location, const char *child)
{
    StockCase *test = context;
    int title = child && !strcmp(child, "Long title");
    if (location == MM_STOCK_MANAGED)
    {
        stock_step(test, 'm');
        return test->managed;
    }
    if (location == MM_STOCK_EXTERNAL)
    {
        stock_step(test, 'e');
        return test->external;
    }
    if (location == MM_STOCK_CONTENT)
    {
        stock_step(test, title ? 't' : 's');
        return title ? test->root_title : test->root_short;
    }
    stock_step(test, title ? 'l' : 'p');
    return title ? test->parent_title : test->parent_short;
}

static int stock_publish(void *context, MMStockLocation location, const char *child, const char *source)
{
    StockCase *test = context;
    (void)child;
    if (strcmp(source, "Short"))
        return -1;
    switch (location)
    {
    case MM_STOCK_MANAGED: stock_step(test, 'M'); return 1;
    case MM_STOCK_EXTERNAL: stock_step(test, 'E'); return 1;
    case MM_STOCK_CONTENT: stock_step(test, 'R'); return test->root_mount;
    default: stock_step(test, 'P'); return test->parent_mount;
    }
}

static int stock_mounts(void)
{
    const StockCase empty = {0};
    StockCase test = {0};
    MMStockMount host = {NULL, stock_probe, stock_publish};
    const char *child;

    host.context = &test;
    test.managed = MM_STOCK_INVALID;
    test.root_short = MM_STOCK_READY;
    CHECK(mm_stock_mount_expansion(MM_STOCK_LOOSE, 1, 0, "Long title", "Short", &host));
    CHECK(!strcmp(test.order, "m"));
    test = empty;
    test.managed = MM_STOCK_READY;
    CHECK(mm_stock_mount_expansion(MM_STOCK_LOOSE, 1, 0, "Long title", "Short", &host));
    CHECK(!strcmp(test.order, "mM"));
    test = empty;
    CHECK(mm_stock_mount_expansion(MM_STOCK_LOOSE, 0, 0, "Long title", "Short", &host));
    CHECK(mm_stock_mount_expansion(MM_STOCK_LOOSE, 1, 1, "Long title", "Short", &host));
    CHECK(!test.count);
    test.root_short = test.root_title = test.parent_title = MM_STOCK_READY;
    test.parent_mount = 1;
    CHECK(mm_stock_mount_expansion(MM_STOCK_LOOSE, 1, 0, "Long title", "Short", &host));
    CHECK(!strcmp(test.order, "msRplP"));
    test.count = 0;
    test.root_mount = -1;
    CHECK(!mm_stock_mount_expansion(MM_STOCK_LOOSE, 1, 0, "Long title", "Short", &host));
    CHECK(!strcmp(test.order, "msR"));
    test.count = 0;
    test.managed = MM_STOCK_INVALID;
    CHECK(mm_stock_mount_expansion(MM_STOCK_MEDIA, 0, 1, "Long title", "Short", &host));
    CHECK(!strcmp(test.order, "lP"));
    test.count = 0;
    test.managed = MM_STOCK_MISSING;
    test.external = MM_STOCK_READY;
    CHECK(mm_stock_find_directory(stock_probe, &test, MM_STOCK_CONTENT, "Long title", "Short", &child) ==
          MM_STOCK_READY && !strcmp(child, "Long title"));
    CHECK(mm_stock_mount_expansion(MM_STOCK_CATALOGUE, 1, 0, "Long title", "Short", &host));
    CHECK(!strcmp(test.order, "tmeE"));
    test.count = 0;
    test.root_title = MM_STOCK_ERROR;
    CHECK(mm_stock_find_directory(stock_probe, &test, MM_STOCK_CONTENT, "Long title", "Short", &child) ==
          MM_STOCK_ERROR && child == NULL);
    CHECK(!strcmp(test.order, "t"));
    return 0;
}

static int external_directory(void *context, const char *child, MMVfsVisit *visit, void *receiver)
{
    static const MMVfsMount entries[] = {
        {"actor.3th", "one"}, {"ACTOR.3TH", "duplicate"}, {"notes.txt", "extra"}, {"BkGdS.3Cn", "two"}};
    StockCase *test = (StockCase *)context;
    const size_t end = !strcmp(child, "Long title") && test->archive_mode == 0 ? 3 : 4;
    size_t i;
    stock_step(test, 'r');
    for (i = 0; i < end; ++i)
        if (!visit(receiver, &entries[i]))
            return MM_VFS_IO;
    return test->archive_mode == 2 ? MM_VFS_IO : MM_VFS_OK;
}

static int stock_external_archives(void)
{
    static const char *const required[] = {"Actor.3TH", "BKGDS.3CN"};
    StockCase test = {0};
    MMStockStatus status;
    const char *child;
    test.root_title = test.root_short = MM_STOCK_READY;
    CHECK(mm_stock_inspect_external(stock_probe, external_directory, &test, "Long title", "Short", required, 2,
                                    &status, &child) == MM_VFS_OK);
    CHECK(status == MM_STOCK_INVALID && !strcmp(child, "Long title") && !strcmp(test.order, "tr"));
    test.count = 0;
    test.root_title = MM_STOCK_MISSING;
    CHECK(mm_stock_inspect_external(stock_probe, external_directory, &test, "Long title", "Short", required, 2,
                                    &status, &child) == MM_VFS_OK);
    CHECK(status == MM_STOCK_READY && !strcmp(child, "Short") && !strcmp(test.order, "tsr"));
    test.count = 0;
    test.root_short = MM_STOCK_MISSING;
    CHECK(mm_stock_inspect_external(stock_probe, external_directory, &test, "Long title", "Short", required, 2,
                                    &status, &child) == MM_VFS_OK);
    CHECK(status == MM_STOCK_MISSING && !child && !strcmp(test.order, "ts"));
    test.count = 0;
    test.root_title = MM_STOCK_READY;
    test.archive_mode = 2;
    CHECK(mm_stock_inspect_external(stock_probe, external_directory, &test, "Long title", "Short", required, 2,
                                    &status, &child) == MM_VFS_IO);
    CHECK(status == MM_STOCK_MISSING && !child && !strcmp(test.order, "tr"));
    test.count = 0;
    test.root_title = MM_STOCK_ERROR;
    CHECK(mm_stock_inspect_external(stock_probe, external_directory, &test, "Long title", "Short", required, 2,
                                    &status, &child) == MM_VFS_IO);
    CHECK(status == MM_STOCK_MISSING && !child && !strcmp(test.order, "t"));
    return 0;
}

static int stock_source_access(void)
{
    static const char doraemon[] = "Doraemon Character Kit", nickelodeon[] = "N3DMMExp";
    static const char counted[] = "N3DMMExp\0extra";
    static const char sentinel[] = "previous path";
    MMStockAccessState packs[MM_STOCK_EXPANSION_COUNT] = {
        {1, 0, MM_STOCK_INVALID, MM_STOCK_READY, "invalid managed nick"},
        {1, 0, MM_STOCK_READY, MM_STOCK_READY, "managed dora"},
        {1, 0, MM_STOCK_MISSING, MM_STOCK_READY, NULL}};
    const char *path = sentinel;
    CHECK(mm_stock_resolve_access(nickelodeon, sizeof(nickelodeon) - 1, doraemon, sizeof(doraemon) - 1, packs,
                                  &path) == MM_STOCK_ACCESS_MISSING);
    CHECK(!strcmp(path, "invalid managed nick"));
    CHECK(mm_stock_resolve_access(counted, sizeof(counted) - 1, doraemon, sizeof(doraemon) - 1, packs,
                                  &path) == MM_STOCK_ACCESS_AVAILABLE);
    CHECK(!strcmp(path, "managed dora"));
    path = sentinel;
    packs[MM_STOCK_NICK].enabled = 0;
    CHECK(mm_stock_resolve_access(nickelodeon, sizeof(nickelodeon) - 1, NULL, 0, packs, &path) ==
          MM_STOCK_ACCESS_DISABLED && path == sentinel);
    CHECK(mm_stock_resolve_access("Expansions", 10, NULL, 0, packs, &path) == MM_STOCK_ACCESS_LEGACY && path == sentinel);
    packs[MM_STOCK_FRANKIE].enabled = 0;
    packs[MM_STOCK_FRANKIE].external = MM_STOCK_INVALID;
    CHECK(mm_stock_resolve_access("Expansions", 10, NULL, 0, packs, &path) == MM_STOCK_ACCESS_DISABLED && path == sentinel);
    packs[MM_STOCK_FRANKIE].external = MM_STOCK_MISSING;
    CHECK(mm_stock_resolve_access("Expansions", 10, NULL, 0, packs, &path) == MM_STOCK_ACCESS_LEGACY && path == sentinel);
    packs[MM_STOCK_FRANKIE].remove = 1;
    CHECK(mm_stock_resolve_access("Expansions", 10, NULL, 0, packs, &path) == MM_STOCK_ACCESS_DISABLED && path == sentinel);
    CHECK(mm_stock_resolve_access("v3dmm", 5, "Unknown", 7, packs, &path) == MM_STOCK_ACCESS_LEGACY && path == sentinel);
    return 0;
}

typedef struct RetailCase
{
    int root, upper, lower, scanned, direct, children, fail_child;
} RetailCase;

static int retail_root(void *context)
{
    return ((RetailCase *)context)->root;
}
static int retail_file(void *context, const char *name)
{
    RetailCase *test = context;
    return !strcmp(name, "BKGDS.3CN") ? test->upper : test->lower;
}
static int retail_children(void *context, MMStockRetailVisit *visit, void *visitor)
{
    static const char *const children[] = {"Expansions", "3D Movie Maker", "3DMovie", "3DMM"};
    RetailCase *test = context;
    while (test->scanned < (int)(sizeof(children) / sizeof(*children)))
        if (!visit(visitor, children[test->scanned++]))
            return 0;
    return 1;
}
static int retail_mount(void *context, const char *child, const char *source)
{
    RetailCase *test = context;
    if (strcmp(source, "3dmovie"))
        return -1;
    if (!child)
    {
        ++test->direct;
        return 0;
    }
    ++test->children;
    if (test->fail_child)
        return -1;
    return !strcmp(child, "3DMovie");
}
static int retail_mounts(void)
{
    RetailCase test = {0};
    MMStockRetailMount host = {NULL, retail_root, retail_file, retail_children, retail_mount};
    host.context = &test;
    CHECK(mm_stock_mount_retail(MM_STOCK_RETAIL_DISCOVER, &host) && !test.direct && !test.scanned);
    test.root = 1;
    CHECK(mm_stock_mount_retail(MM_STOCK_RETAIL_DIRECT, &host) && test.direct == 1 && !test.scanned);
    test.lower = 1;
    CHECK(mm_stock_mount_retail(MM_STOCK_RETAIL_DISCOVER, &host) && test.direct == 2 && !test.scanned);
    test.upper = -1;
    CHECK(!mm_stock_mount_retail(MM_STOCK_RETAIL_DISCOVER, &host) && test.direct == 2 && !test.scanned);
    test.upper = test.lower = 0;
    CHECK(mm_stock_mount_retail(MM_STOCK_RETAIL_DISCOVER, &host) && test.scanned == 3 && test.children == 2);
    test.scanned = test.children = 0;
    test.fail_child = 1;
    CHECK(!mm_stock_mount_retail(MM_STOCK_RETAIL_DISCOVER, &host) && test.scanned == 2 && test.children == 1);
    return 0;
}

typedef struct ProductPublication
{
    const MMStockProduct *expected;
    size_t count, seen;
} ProductPublication;

static int published_product(void *context, const MMStockProduct *row)
{
    ProductPublication *test = context;
    const MMStockProduct *expected;
    if (test->seen == test->count)
        return 0;
    expected = test->expected + test->seen++;
    return row->unit == expected->unit && row->id_length == expected->id_length &&
        row->title_length == expected->title_length &&
        !memcmp(row->id, expected->id, row->unit * row->id_length) &&
        !memcmp(row->title, expected->title, row->unit * row->title_length);
}

typedef struct RegistryProducts
{
    ProductPublication publication;
    const MMStockRegistryValue *values;
    unsigned long count, reads, oversized, failure;
} RegistryProducts;

static MMStockRegistryReadResult registry_product(void *context, unsigned long index, MMStockRegistryValue *value)
{
    RegistryProducts *test = context;
    if (index != test->reads++ || index == test->failure)
        return MM_STOCK_REGISTRY_ERROR;
    if (index == test->count)
        return MM_STOCK_REGISTRY_DONE;
    if (index == test->oversized)
        return MM_STOCK_REGISTRY_OVERSIZED;
    *value = test->values[index];
    return MM_STOCK_REGISTRY_VALUE;
}

static int registry_publication(void *context, const MMStockProduct *row)
{
    return published_product(&((RegistryProducts *)context)->publication, row);
}

static int stock_registry_products(void)
{
    static const MMStockRegistryValue values[] = {
        {"1", "First\0extra", 1, sizeof("First\0extra") - 1, 1}, {0},
        {"2", "Binary", 1, 6, 0}, {"", "", 0, 0, 1},
        {"3", "Last", 1, 4, 1}, {"4", "Overlong name", MM_STOCK_PRODUCT_FIELD_LIMIT + 1, 13, 1},
        {"5", "Overlong data", 1, MM_STOCK_PRODUCT_FIELD_LIMIT + 2, 1}};
    static const MMStockProduct expected[] = {
        {"1", "First", 1, 5, 1}, {"", "", 0, 0, 1}, {"3", "Last", 1, 4, 1}};
    static const unsigned short wide_name[] = {0x0200, '8'};
    static const unsigned short wide_title[] = {0x0100, 'X', 0, 'Y'};
    static unsigned short limit[MM_STOCK_PRODUCT_FIELD_LIMIT + 1];
    static const MMStockRegistryValue wide[] = {
        {wide_name, wide_title, 2, sizeof(wide_title), 1}, {wide_name, wide_title, 2, sizeof(wide_title) - 1, 1},
        {wide_name, limit, 2, sizeof(limit), 1}, {wide_name, limit, 2, sizeof(limit) - sizeof(*limit), 1}};
    static const MMStockProduct wide_expected[] = {
        {wide_name, wide_title, 2, 2, 2}, {wide_name, limit, 2, MM_STOCK_PRODUCT_FIELD_LIMIT, 2}};
    RegistryProducts test = {{expected, 3, 0}, values, sizeof(values) / sizeof(values[0]), 0, 1, ULONG_MAX};
    MMStockProductSnapshot *snapshot = NULL, *saved;
    const MMStockProduct *row;
    size_t i;
    CHECK(!mm_stock_read_registry_products(3, registry_product, registry_publication, &test) && !test.reads);
    CHECK(mm_stock_read_registry_products(1, registry_product, registry_publication, &test));
    CHECK(test.reads == test.count + 1 && test.publication.seen == test.publication.count);
    test.reads = test.publication.seen = 0;
    test.failure = 3;
    CHECK(!mm_stock_read_registry_products(1, registry_product, registry_publication, &test));
    CHECK(test.reads == 4 && test.publication.seen == 1);
    test.reads = test.publication.seen = 0;
    test.failure = ULONG_MAX;
    test.publication.count = 1;
    CHECK(!mm_stock_read_registry_products(1, registry_product, registry_publication, &test));
    CHECK(test.reads == 4 && test.publication.seen == 1);

    for (i = 0; i < sizeof(limit) / sizeof(limit[0]); ++i)
        limit[i] = 0x0100;
    test.reads = test.publication.seen = 0;
    test.values = wide;
    test.count = sizeof(wide) / sizeof(wide[0]);
    test.oversized = ULONG_MAX;
    test.publication.expected = wide_expected;
    test.publication.count = sizeof(wide_expected) / sizeof(wide_expected[0]);
    CHECK(mm_stock_read_registry_products(2, registry_product, registry_publication, &test));
    CHECK(test.reads == test.count + 1 && test.publication.seen == test.publication.count);
    test.reads = 0;
    CHECK(mm_stock_product_snapshot_read_registry(2, registry_product, &test, &snapshot));
    CHECK(mm_stock_product_snapshot_count(snapshot) == 2);
    row = mm_stock_product_snapshot_at(snapshot, 1);
    limit[0] = 'x';
    CHECK(row && row->unit == 2 && row->title_length == MM_STOCK_PRODUCT_FIELD_LIMIT &&
          ((const unsigned short *)row->title)[0] == 0x0100 &&
          !((const unsigned short *)row->title)[MM_STOCK_PRODUCT_FIELD_LIMIT]);
    saved = snapshot;
    test.reads = 0;
    test.failure = 1;
    CHECK(!mm_stock_product_snapshot_read_registry(2, registry_product, &test, &snapshot) &&
          test.reads == 2 && snapshot == saved && mm_stock_product_snapshot_at(snapshot, 1) == row);
    mm_stock_product_snapshot_close(snapshot);
    return 0;
}

static int stock_content_roots(void)
{
    static const char counted[] = {'/', 'r', 0, 'x'};
    static const unsigned short unicode_path[] = {'C', ':', '\\', 0x0100, 0x0143};
    static const unsigned short wrong_drive[] = {0x0143, ':', '/', 'x'};
    static const unsigned short wrong_separator[] = {0x012f, '/', 'x'};
    static const unsigned short embedded_zero[] = {'/', 0x0100, 0};
    char bound[MM_STOCK_CONTENT_ROOT_LIMIT + 1];
    CHECK(mm_stock_content_root_valid(NULL, 0, 1, 0));
    CHECK(mm_stock_content_root_valid(NULL, 0, 2, 1));
    CHECK(!mm_stock_content_root_valid("/", 1, 3, 0));
    CHECK(mm_stock_content_root_valid("/", 1, 1, 0));
    CHECK(!mm_stock_content_root_valid("/", 1, 1, 1));
    CHECK(!mm_stock_content_root_valid("//", 2, 1, 1));
    CHECK(mm_stock_content_root_valid("\\/x", 3, 1, 1));
    CHECK(mm_stock_content_root_valid("z:/", 3, 1, 1));
    CHECK(!mm_stock_content_root_valid("z:x", 3, 1, 1));
    CHECK(!mm_stock_content_root_valid("z:/", 3, 1, 0));
    CHECK(mm_stock_content_root_valid(counted, 2, 1, 0));
    CHECK(!mm_stock_content_root_valid(counted, sizeof(counted), 1, 0));
    CHECK(mm_stock_content_root_valid(unicode_path, 5, 2, 1));
    CHECK(!mm_stock_content_root_valid(wrong_drive, 4, 2, 1));
    CHECK(!mm_stock_content_root_valid(wrong_separator, 3, 2, 1));
    CHECK(!mm_stock_content_root_valid(wrong_separator, 3, 2, 0));
    CHECK(mm_stock_content_root_valid(embedded_zero, 2, 2, 0));
    CHECK(!mm_stock_content_root_valid(embedded_zero, 3, 2, 0));

    memset(bound, 'x', sizeof(bound));
    bound[0] = '/';
    CHECK(mm_stock_content_root_valid(bound, sizeof(bound) - 1, 1, 0));
    CHECK(!mm_stock_content_root_valid(bound, sizeof(bound), 1, 0));
    bound[1] = '/';
    CHECK(mm_stock_content_root_valid(bound, sizeof(bound) - 1, 1, 1));
    CHECK(!mm_stock_content_root_valid(bound, sizeof(bound), 1, 1));
    return 0;
}

static int stock_products_tsv(void)
{
    static const char valid[] = "# comment\twith\rbytes\r\n\r\n001\tFirst\r\n+2\tCaf\xe9/CAFE\n001\tLast\r";
    static const char invalid[] = "001\tFirst\n+2\tSecond\r\r\n";
    static const char nul_in_comment[] = "001\tFirst\n# ignore\0this\n";
    static const MMStockProduct expected[] = {
        {"001", "First", 3, 5, 1}, {"+2", "Caf\xe9/CAFE", 2, 9, 1}, {"001", "Last", 3, 4, 1}};
    static const MMStockExpansionProduct packs[MM_STOCK_EXPANSION_COUNT] = {{0}};
    static const char line[] = "11\tCaf\xe9/CAFE\n";
    ProductPublication test = {expected, sizeof(expected) / sizeof(expected[0]), 0};
    MMStockProductSnapshot *snapshot = NULL, *saved, *published = NULL;
    const MMStockProduct *row;
    char manifest[17 * (sizeof(line) - 1)];
    char *padded;
    MMStockTsvResult exact, oversized;
    size_t i;
    CHECK(mm_stock_parse_products_tsv(NULL, 0, published_product, &test) == MM_STOCK_TSV_OK && !test.seen);
    CHECK(mm_stock_parse_products_tsv(valid, sizeof(valid) - 1, published_product, &test) == MM_STOCK_TSV_OK);
    CHECK(test.seen == test.count);
    test.seen = 0;
    CHECK(mm_stock_parse_products_tsv(nul_in_comment, sizeof(nul_in_comment) - 1, published_product, &test) ==
          MM_STOCK_TSV_INVALID && !test.seen);
    CHECK(mm_stock_parse_products_tsv(invalid, sizeof(invalid) - 1, published_product, &test) ==
          MM_STOCK_TSV_INVALID && test.seen == 1);
    test.seen = 0;
    test.count = 1;
    CHECK(mm_stock_parse_products_tsv(valid, sizeof(valid) - 1, published_product, &test) ==
          MM_STOCK_TSV_VISITOR && test.seen == 1);

    padded = malloc(MM_STOCK_PRODUCTS_TSV_LIMIT + 1);
    CHECK(padded);
    memset(padded, '#', MM_STOCK_PRODUCTS_TSV_LIMIT + 1);
    test.seen = 0;
    exact = mm_stock_parse_products_tsv(padded, MM_STOCK_PRODUCTS_TSV_LIMIT, published_product, &test);
    oversized = mm_stock_parse_products_tsv(padded, MM_STOCK_PRODUCTS_TSV_LIMIT + 1, published_product, &test);
    free(padded);
    CHECK(exact == MM_STOCK_TSV_OK && oversized == MM_STOCK_TSV_INVALID && !test.seen);

    for (i = 0; i < 17; ++i)
        memcpy(manifest + i * (sizeof(line) - 1), line, sizeof(line) - 1);
    manifest[0] = '2';
    CHECK(mm_stock_product_snapshot_parse_tsv(manifest, sizeof(manifest), 2, &snapshot) == MM_STOCK_TSV_OK);
    memset(manifest, 0, sizeof(manifest));
    CHECK(mm_stock_product_snapshot_count(snapshot) == 17);
    row = mm_stock_product_snapshot_at(snapshot, 16);
    CHECK(row && row->unit == 2 && row->title_length == 9 && ((const unsigned short *)row->title)[3] == 0xe9 &&
          !((const unsigned short *)row->title)[9]);
    saved = snapshot;
    CHECK(mm_stock_product_snapshot_parse_tsv(invalid, sizeof(invalid) - 1, 2, &snapshot) == MM_STOCK_TSV_INVALID &&
          snapshot == saved && mm_stock_product_snapshot_at(snapshot, 16) == row);
    CHECK(mm_stock_product_snapshot_publish(snapshot, packs, 2, &published) == MM_STOCK_PRODUCTS_OK);
    mm_stock_product_snapshot_close(snapshot);
    CHECK(mm_stock_product_snapshot_count(published) == 19);
    row = mm_stock_product_snapshot_at(published, 0);
    CHECK(row && ((const unsigned short *)row->id)[0] == '2' && ((const unsigned short *)row->title)[3] == 0xe9);
    mm_stock_product_snapshot_close(published);
    return 0;
}

static int stock_product_source_ids(void)
{
    static const char *const invalid[] = {"", " ", "+", "-17", "0", "+000", "17 ", "+ 17", "0x17", "12tail"};
    static const char counted[] = {'0', '1', '7', '\0', '9'};
    static const unsigned short wide_id[] = {0x0120, '+', '0', 0x0132, '3'};
    static const unsigned short wide_title[] = {'K', 'i', 't', '/', 'D', 'o', 'r', 'a', 'e', 'm', 'o', 'n'};
    char limit[sizeof(int) * CHAR_BIT + 2];
    MMStockProduct row = {NULL, "n3dmm EXPANSION/Doraemon", 0, sizeof("n3dmm EXPANSION/Doraemon") - 1, 1};
    size_t i;
    int source = -1;
    for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i)
    {
        row.id = invalid[i];
        row.id_length = strlen(invalid[i]);
        CHECK(mm_stock_product_source_id(&row, &source) == MM_STOCK_UNKNOWN_EXPANSION && source == -1);
    }
    row.id = counted;
    row.id_length = sizeof(counted);
    CHECK(mm_stock_product_source_id(&row, &source) == MM_STOCK_UNKNOWN_EXPANSION && source == -1);
    row.id_length = 3;
    CHECK(mm_stock_product_source_id(&row, &source) == MM_STOCK_NICK && source == 17);
    row.id = limit;
    row.id_length = (size_t)sprintf(limit, "%d0", INT_MAX) - 1;
    CHECK(mm_stock_product_source_id(&row, &source) == MM_STOCK_NICK && source == INT_MAX);
    ++row.id_length;
    CHECK(mm_stock_product_source_id(&row, &source) == MM_STOCK_UNKNOWN_EXPANSION && source == INT_MAX);

    row.id = wide_id;
    row.id_length = sizeof(wide_id) / sizeof(wide_id[0]);
    row.title = wide_title;
    row.title_length = sizeof(wide_title) / sizeof(wide_title[0]);
    row.unit = 2;
    CHECK(mm_stock_product_source_id(&row, &source) == MM_STOCK_DORAEMON && source == 23);
    row.title_length = 3;
    CHECK(mm_stock_product_source_id(&row, &source) == MM_STOCK_UNKNOWN_EXPANSION && source == 23);
    return 0;
}

static int stock_definitions(void)
{
    const MMStockExpansionDefinition *nick = mm_stock_expansion_definition(MM_STOCK_NICK);
    const MMStockExpansionDefinition *doraemon = mm_stock_expansion_definition(MM_STOCK_DORAEMON);
    const MMStockExpansionDefinition *frankie = mm_stock_expansion_definition(MM_STOCK_FRANKIE);
    CHECK(nick && doraemon && frankie && !mm_stock_expansion_definition(MM_STOCK_UNKNOWN_EXPANSION));
    CHECK(!strcmp(nick->label, "Nickelodeon") && !strcmp(doraemon->label, "Doraemon") &&
          !strcmp(frankie->label, "Frankie's Expansion"));
    CHECK(nick->default_source_id == 3 && doraemon->default_source_id == 4 && frankie->default_source_id == 5);
    CHECK(nick->archive_count == 10 && doraemon->archive_count == 8 && frankie->archive_count == 16);
    CHECK(!strcmp(frankie->archives[5], "MTRLPACK1old.3CN") && !strcmp(frankie->archives[13], "TMPLPACK1actors.3TH"));
    CHECK(mm_stock_expansion_identify(nick->source_folder, strlen(nick->source_folder)) == MM_STOCK_NICK);
    CHECK(mm_stock_expansion_identify(doraemon->source_title, strlen(doraemon->source_title)) == MM_STOCK_DORAEMON);
    CHECK(mm_stock_expansion_identify("Expansions", 10) == MM_STOCK_FRANKIE &&
          mm_stock_expansion_identify("EXPANSIONS", 10) == MM_STOCK_FRANKIE);
    return 0;
}

static int stock_products(void)
{
    static const unsigned short padded[] = {'0', '2', '3'};
    static const unsigned short custom[] = {'T', 0x03a9, '/', 'K'};
    MMStockProduct legacy[] = {
        {padded, custom, 3, 4, 2},
        {"23", "Localized/DORAEMON", 2, 18, 1},
        {"6", "Virtual3dmm/v3dmm", 1, 17, 1}
    };
    MMStockExpansionProduct packs[MM_STOCK_EXPANSION_COUNT] = {
        {17, 1, 0, 0, 0}, {23, 0, 1, 1, 0}, {29, 1, 0, 1, 1}
    };
    static const MMStockProduct expected[] = {
        {padded, custom, 3, 4, 2},
        {"6", "Virtual3dmm/v3dmm", 1, 17, 1},
        {"2", "3D Movie Maker/3D Movie", 1, sizeof("3D Movie Maker/3D Movie") - 1, 1},
        {"23", "Doraemon Character Kit/DORAEMON", 2, 31, 1}
    };
    static const MMStockProduct fallback[] = {
        {"2", "3D Movie Maker/3D Movie", 1, sizeof("3D Movie Maker/3D Movie") - 1, 1},
        {"6", "Virtual3dmm/v3dmm", 1, 17, 1}
    };
    static const MMStockProduct base = {"7", "3DMovie/Original", 1, 16, 1};
    ProductPublication test = {expected, sizeof(expected) / sizeof(expected[0]), 0};
    MMStockProductSnapshot *snapshot = NULL, *fallback_snapshot = NULL, *unchanged;
    const MMStockProduct *row;
    MMStockProduct reverse;
    unsigned short transient_id[] = {'0', '2', '3'};
    CHECK(mm_stock_product_expansion(legacy + 1) == MM_STOCK_DORAEMON);
    CHECK(mm_stock_expansion_identify("Nickelodeon", 11) == MM_STOCK_UNKNOWN_EXPANSION);
    CHECK(mm_stock_publish_products(legacy, 3, packs, published_product, &test) == MM_STOCK_PRODUCTS_OK);
    CHECK(test.seen == test.count);

    legacy[0].id = transient_id;
    CHECK(mm_stock_product_snapshot_create(legacy, 3, packs, 2, &snapshot) == MM_STOCK_PRODUCTS_OK);
    transient_id[1] = '9';
    CHECK(mm_stock_product_snapshot_count(snapshot) == test.count);
    row = mm_stock_product_snapshot_at(snapshot, 0);
    CHECK(row && row->unit == 2 && row->id_length == 3 && row->title_length == 4 &&
          !memcmp(row->id, padded, sizeof(padded)) && !memcmp(row->title, custom, sizeof(custom)) &&
          !((const unsigned short *)row->id)[3] && !((const unsigned short *)row->title)[4]);
    CHECK(mm_stock_product_snapshot_read_reverse(snapshot, 0, &reverse) && reverse.unit == 2 &&
          reverse.id_length == 2 && ((const unsigned short *)reverse.id)[0] == '2' &&
          ((const unsigned short *)reverse.id)[1] == '3' && !((const unsigned short *)reverse.id)[2] &&
          ((const unsigned short *)reverse.title)[0] == 'D' && !((const unsigned short *)reverse.title)[31]);
    CHECK(mm_stock_product_snapshot_read_reverse(snapshot, test.count - 1, &reverse) && reverse.id == row->id);
    CHECK(!mm_stock_product_snapshot_at(snapshot, test.count) &&
          !mm_stock_product_snapshot_read_reverse(snapshot, test.count, &reverse) && reverse.id == row->id);
    unchanged = snapshot;
    CHECK(mm_stock_product_snapshot_create(legacy, 3, packs, 1, &snapshot) == MM_STOCK_PRODUCTS_INVALID &&
          snapshot == unchanged);
    legacy[0].id = padded;

    test.seen = 0;
    packs[MM_STOCK_FRANKIE].remove = 0;
    packs[MM_STOCK_FRANKIE].source_id = 23;
    legacy[2].title = "Other";
    legacy[2].title_length = 5;
    CHECK(mm_stock_publish_products(legacy, 3, packs, published_product, &test) == MM_STOCK_PRODUCTS_SOURCE_CONFLICT);
    CHECK(!test.seen);
    packs[MM_STOCK_FRANKIE].remove = 1;
    CHECK(mm_stock_publish_products(legacy, 3, packs, published_product, &test) == MM_STOCK_PRODUCTS_PORTABLE_CONFLICT);
    CHECK(!test.seen);
    CHECK(mm_stock_product_snapshot_create(legacy, 3, packs, 2, &snapshot) == MM_STOCK_PRODUCTS_PORTABLE_CONFLICT &&
          snapshot == unchanged && mm_stock_product_snapshot_at(snapshot, 0) == row);
    packs[MM_STOCK_DORAEMON].source_id = 2;
    CHECK(mm_stock_publish_products(NULL, 0, packs, published_product, &test) == MM_STOCK_PRODUCTS_SOURCE_CONFLICT);
    CHECK(!test.seen);

    packs[MM_STOCK_DORAEMON].enabled = 0;
    test.expected = fallback;
    test.count = 2;
    CHECK(mm_stock_publish_products(NULL, 0, packs, published_product, &test) == MM_STOCK_PRODUCTS_OK);
    CHECK(test.seen == 2);
    CHECK(mm_stock_product_snapshot_create(NULL, 0, packs, 1, &fallback_snapshot) == MM_STOCK_PRODUCTS_OK);
    CHECK(mm_stock_product_snapshot_count(fallback_snapshot) == 2);
    CHECK(mm_stock_product_snapshot_read_reverse(fallback_snapshot, 0, &reverse) && reverse.unit == 1 &&
          !strcmp(reverse.id, "6") && !strcmp(reverse.title, "Virtual3dmm/v3dmm"));
    mm_stock_product_snapshot_close(fallback_snapshot);
    mm_stock_product_snapshot_close(snapshot);
    test.expected = &base;
    test.count = 1;
    test.seen = 0;
    CHECK(mm_stock_publish_products(&base, 1, packs, published_product, &test) == MM_STOCK_PRODUCTS_VISITOR);
    CHECK(test.seen == 1);
    return 0;
}

int main(void)
{
    Memory memory;
    MMVfsProvider provider;
    MMVfs *vfs;
    MMVfsFile *file;
    MMVfsMount first[2], second, bad[2], entry;
    MMVfsPosition position;
    unsigned char bytes[4];
    char key[80];
    size_t cursor;
    memset(&memory, 0, sizeof(memory));
    provider.context = &memory;
    provider.open = memory_open;
    provider.read_at = memory_read;
    provider.close = memory_close;
    vfs = mm_vfs_create(&provider);
    CHECK(vfs);
    CHECK(mm_vfs_source_key("Localized product/3DMovie", NULL, key, sizeof(key)) && !strcmp(key, "3dmovie"));
    CHECK(mm_vfs_source_key("Nickelodeon", "N3DMMExp", key, sizeof(key)) && !strcmp(key, "n3dmmexp"));
    CHECK(mm_vfs_source_key("Custom package", "CUSTOM", key, sizeof(key)) && !strcmp(key, "custom"));
    CHECK(mm_vfs_source_key_counted("Localized title\\Virtual3DMMsuffix", sizeof("Localized title\\Virtual3DMM") - 1,
                                   key, sizeof(key)) && !strcmp(key, "v3dmm"));
    CHECK(!mm_vfs_source_key("3dmm", NULL, key, 4));
    first[0].name = "B.3cn";
    first[0].location = "first";
    first[1].name = "A.3th";
    first[1].location = "thumbnail";
    CHECK(mm_vfs_mount(vfs, "Virtual3dmm/v3dmm", first, 2, 0) == MM_VFS_OK);
    second.name = "B.3cn";
    second.location = "second";
    CHECK(mm_vfs_mount(vfs, "v3dmm", &second, 1, 0) == MM_VFS_OK);
    CHECK(!strcmp(mm_vfs_resolve(vfs, "V3DMM", "b.3CN"), "first"));
    CHECK(mm_vfs_mount(vfs, "3dmovie", &second, 1, 0) == MM_VFS_OK);
    CHECK(!strcmp(mm_vfs_resolve(vfs, "3dmm", "B.3cn"), "second"));
    bad[0].name = "new.3cn";
    bad[0].location = "new";
    bad[1].name = "b.3cn";
    bad[1].location = "wrong-case";
    CHECK(mm_vfs_mount(vfs, "v3dmm", bad, 2, 0) == MM_VFS_CASE);
    CHECK(!mm_vfs_resolve(vfs, "v3dmm", "new.3cn"));
    bad[0].name = "../escape.3cn";
    CHECK(mm_vfs_mount(vfs, "v3dmm", bad, 1, 1) == MM_VFS_NAME);
    CHECK(!strcmp(mm_vfs_resolve(vfs, "v3dmm", "B.3cn"), "first"));
    cursor = 0;
    CHECK(mm_vfs_next(vfs, "v3dmm", &cursor, &entry) && !strcmp(entry.name, "A.3th"));
    CHECK(mm_vfs_next(vfs, "v3dmm", &cursor, &entry) && !strcmp(entry.name, "B.3cn"));
    CHECK(!mm_vfs_next(vfs, "v3dmm", &cursor, &entry));
    cursor = 0;
    CHECK(mm_vfs_next_extension(vfs, "Virtual3DMM", ".3CN", &cursor, &entry) && !strcmp(entry.name, "B.3cn"));
    CHECK(!mm_vfs_next_extension(vfs, "Virtual3DMM", ".3CN", &cursor, &entry) && !strcmp(entry.name, "B.3cn"));
    second.name = "caf\351.3cn";
    second.location = "first";
    CHECK(mm_vfs_mount(vfs, "v3dmm", &second, 1, 0) == MM_VFS_OK);
    CHECK(!strcmp(mm_vfs_resolve(vfs, "v3dmm", "caf\351.3CN"), "first"));
    file = mm_vfs_open(vfs, "v3dmm", "b.3cn");
    CHECK(file && memory.opened == 1);
    position.high = 0;
    position.low = 0xfffffffeUL;
    CHECK(mm_vfs_seek(file, position));
    CHECK(mm_vfs_read(file, bytes, 4) == 4 && bytes[0] == 254 && bytes[2] == 0);
    position = mm_vfs_tell(file);
    CHECK(position.high == 1 && position.low == 2 && memory.last.high == 0);
    CHECK(portable_mounts(vfs) == 0);
    CHECK(streamed_mounts(vfs) == 0);
    CHECK(directory_mounts(vfs) == 0);
    CHECK(mm_vfs_mount(vfs, "v3dmm", NULL, 0, 1) == MM_VFS_OK);
    CHECK(!mm_vfs_mounted(vfs, "v3dmm") && mm_vfs_mounted(vfs, "3dmovie"));
    mm_vfs_destroy(vfs);
    CHECK(mm_vfs_read(file, bytes, 1) == 1 && memory.last.high == 1);
    mm_vfs_close(file);
    CHECK(memory.closed == 1);
    CHECK(stock_mounts() == 0);
    CHECK(stock_external_archives() == 0);
    CHECK(stock_source_access() == 0);
    CHECK(stock_registry_products() == 0);
    CHECK(stock_content_roots() == 0);
    CHECK(stock_products_tsv() == 0);
    CHECK(stock_product_source_ids() == 0);
    CHECK(stock_definitions() == 0);
    CHECK(stock_products() == 0);
    CHECK(retail_mounts() == 0);
    puts("C89 VFS: aliases, namespaces, precedence, atomic mounts, portable budgets, casing, traversal and 64-bit streams passed.");
    return 0;
}
