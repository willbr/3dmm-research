#include "mm/content_vfs.h"
#include <stdio.h>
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
    CHECK(mm_vfs_mount(vfs, "v3dmm", NULL, 0, 1) == MM_VFS_OK);
    CHECK(!mm_vfs_mounted(vfs, "v3dmm") && mm_vfs_mounted(vfs, "3dmovie"));
    mm_vfs_destroy(vfs);
    CHECK(mm_vfs_read(file, bytes, 1) == 1 && memory.last.high == 1);
    mm_vfs_close(file);
    CHECK(memory.closed == 1);
    puts("C89 VFS: aliases, namespaces, precedence, atomic mounts, portable budgets, casing, traversal and 64-bit streams passed.");
    return 0;
}
