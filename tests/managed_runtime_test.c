/* Licensed under the MIT License. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#include <unistd.h>
#endif
#include "mm/managed_pack.h"
#include "mm/managed_runtime.h"
#include "mm/native_files.h"
#include "mm/native_path.h"
#include "mm/native_stage.h"
#include "stock_iso_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "Managed runtime check failed at line %d: %s\n", __LINE__, #condition);                    \
            exit(EXIT_FAILURE);                                                                                        \
        }                                                                                                              \
    } while (0)

typedef struct Fixture
{
    char calls[32];
    size_t steps;
    int expected_source[MM_STOCK_EXPANSION_COUNT];
    const char *expected_path[MM_STOCK_EXPANSION_COUNT], *expected_external[MM_STOCK_EXPANSION_COUNT];
    MMManagedResult removal[MM_STOCK_EXPANSION_COUNT], inspection[MM_STOCK_EXPANSION_COUNT];
    size_t kept[MM_STOCK_EXPANSION_COUNT];
    MMStockExpansion inspect_fail;
    int save_fail;
} Fixture;

static void record(Fixture *fixture, char event)
{
    CHECK(fixture->steps + 1 < sizeof(fixture->calls));
    fixture->calls[fixture->steps++] = event;
    fixture->calls[fixture->steps] = '\0';
}

static void expect(Fixture *fixture, const char *calls)
{
    if (strcmp(fixture->calls, calls))
        fprintf(stderr, "Expected %s, got %s\n", calls, fixture->calls);
    CHECK(!strcmp(fixture->calls, calls));
    fixture->steps = 0;
    fixture->calls[0] = '\0';
}

typedef struct IsoStageFixture
{
    const char *expected;
    char failure;
    char output[1024], pending[1024], foreign[1024];
    FILE *locked;
} IsoStageFixture;

static void iso_step(void *context, char step)
{
    IsoStageFixture *fixture = (IsoStageFixture *)context;
    CHECK(*fixture->expected++ == step);
}

static void iso_fixture_path(char *path, size_t capacity, const char *directory, const char *leaf)
{
    CHECK(strlen(directory) + strlen(leaf) + 2 <= capacity);
    sprintf(path, "%s%c%s", directory, (char)mm_native_separator(), leaf);
}

static void iso_fixture_sentinel(const char *path)
{
    FILE *file = mm_native_stdio_open_output_utf8(path);
    CHECK(file && fputs("owned by someone else", file) >= 0 && fclose(file) == 0);
}

static void expect_pack_root(const char *settings, const char *override_path, int require_absolute,
                             const char *expected)
{
    char untouched[] = "unchanged";
    char *path = untouched;
    const MMManagedPackRootResult result = mm_managed_pack_root_utf8(settings, override_path, require_absolute, &path);
    if (expected)
    {
        CHECK(result == MM_MANAGED_PACK_ROOT_OK && path && !strcmp(path, expected));
        free(path);
    }
    else
        CHECK(result == MM_MANAGED_PACK_ROOT_RELATIVE && path == untouched);
}

static void test_pack_roots(void)
{
    expect_pack_root("", "", 0, "content/packs");
    expect_pack_root("", NULL, 1, NULL);
    expect_pack_root("settings.ini", "relative/packs", 0, "relative/packs");
    expect_pack_root("settings.ini", "relative/packs", 1, NULL);
#ifdef _WIN32
    expect_pack_root("C:/caf\xc3\xa9/settings.ini", "", 1, "C:/caf\xc3\xa9\\content/packs");
    expect_pack_root("C:\\settings.ini", NULL, 1, "C:\\content/packs");
    expect_pack_root("C:settings.ini", NULL, 0, "C:content/packs");
    expect_pack_root("C:settings.ini", NULL, 1, NULL);
    expect_pack_root("settings.ini", "C:\\one\\..\\packs", 1, "C:\\one\\..\\packs");
    expect_pack_root("settings.ini", "\\root-relative", 1, NULL);
    expect_pack_root("settings.ini", "C:drive-relative", 1, NULL);
    expect_pack_root("settings.ini", "///packs", 1, NULL);
    expect_pack_root("settings.ini", "\\\\server\\share\\packs", 1, "\\\\server\\share\\packs");
    expect_pack_root("settings.ini", "\\\\?\\C:\\packs", 1, "\\\\?\\C:\\packs");
#else
    expect_pack_root("/caf\xc3\xa9/settings.ini", "", 1, "/caf\xc3\xa9/content/packs");
    expect_pack_root("/settings.ini", NULL, 1, "/content/packs");
    expect_pack_root("other/settings.ini", NULL, 0, "other/content/packs");
    expect_pack_root("settings.ini", "/one/../packs", 1, "/one/../packs");
    expect_pack_root("settings.ini", "C:/drive-relative", 1, NULL);
#endif
}

static void test_generation_paths(void)
{
    const char generation[] = "g-0123456789abcdef0123456789abcdef";
    char counted[sizeof(generation) - 1], parent[1024], expected[1024], *path;
    int status, error;
    MMNativeStage *stage = mm_native_stage_open(".", "generation-test-", "store", &status);
    const char *root;
    CHECK(stage && status == MM_NATIVE_STAGE_OK);
    root = mm_native_stage_path(stage);
    iso_fixture_path(parent, sizeof(parent), root, ".pending");
    iso_fixture_path(expected, sizeof(expected), parent, generation);
    memcpy(counted, generation, sizeof(counted));
    CHECK(mm_managed_generation_path_utf8(root, ".pending", counted, sizeof(counted), &path, &error) ==
          MM_MANAGED_PATH_OK && !strcmp(path, expected) && !error);
    free(path);
    CHECK(mm_native_path_exists_utf8(root, &error) == 0);
    counted[sizeof(counted) - 1] = 0;
    CHECK(mm_managed_generation_path_utf8(root, ".pending", counted, sizeof(counted), &path, &error) ==
          MM_MANAGED_PATH_INVALID && !path && !error);
    CHECK(mm_native_directory_ensure_utf8(parent, &error) == 1);
    CHECK(mm_managed_generation_path_utf8(root, ".pending", generation, sizeof(generation) - 1, &path, &error) ==
          MM_MANAGED_PATH_OK && !strcmp(path, expected));
    free(path);
    CHECK(mm_native_path_exists_utf8(expected, &error) == 0);
#ifndef _WIN32
    CHECK(symlink("absent-generation", expected) == 0);
    CHECK(mm_managed_generation_path_utf8(root, ".pending", generation, sizeof(generation) - 1, &path, &error) ==
          MM_MANAGED_PATH_LINK && !strcmp(path, expected) && !error);
    free(path);
    CHECK(mm_native_path_is_symlink_utf8(expected));
    iso_fixture_path(parent, sizeof(parent), root, "doraemon");
    CHECK(symlink(".pending", parent) == 0);
    iso_fixture_path(expected, sizeof(expected), parent, generation);
    CHECK(mm_managed_generation_path_utf8(root, "doraemon", generation, sizeof(generation) - 1, &path, &error) ==
          MM_MANAGED_PATH_LINK && !strcmp(path, expected));
    free(path);
#endif
    CHECK(mm_native_stage_remove_tree(stage));
}

static void test_directory_publication(void)
{
    char source[1024], destination[1024], sentinel[1024];
    int status;
    MMNativeStage *stage = mm_native_stage_open(".", "publish-test-", "store", &status);
    const char *root;
    CHECK(stage && status == MM_NATIVE_STAGE_OK);
    root = mm_native_stage_path(stage);
    iso_fixture_path(source, sizeof(source), root, "pending");
    iso_fixture_path(destination, sizeof(destination), root, "installed");
    CHECK(mm_native_directory_ensure_utf8(source, NULL) == 1);
    CHECK(mm_native_directory_reserve_utf8(destination, NULL) == MM_NATIVE_DIRECTORY_CREATED);
    iso_fixture_path(sentinel, sizeof(sentinel), source, "pack.json");
    iso_fixture_sentinel(sentinel);
    CHECK(mm_native_directory_publish_utf8_result(source, destination) != 0);
    CHECK(mm_native_path_exists_utf8(sentinel, NULL) == 1);
    CHECK(mm_native_directory_remove_utf8(destination));
    CHECK(mm_native_directory_publish_utf8_result(source, destination) == 0);
    CHECK(mm_native_path_exists_utf8(source, NULL) == 0);
    iso_fixture_path(sentinel, sizeof(sentinel), destination, "pack.json");
    CHECK(mm_native_path_exists_utf8(sentinel, NULL) == 1);
    CHECK(mm_native_stage_remove_tree(stage));
}

static void pack_io_error(void *context, MMManagedDirectoryOperation operation, const char *path,
                          const char *other, int error)
{
    (void)context;
    (void)other;
    fprintf(stderr, "Unexpected pack I/O error %d for %s, native code %d\n", operation, path, error);
    CHECK(0);
}

static void write_pack_fixture(const char *path, const char *text)
{
    FILE *file = mm_native_stdio_open_output_utf8(path);
    CHECK(file && fputs(text, file) >= 0 && fclose(file) == 0);
}

static void expect_external(const char *root, const MMStockExpansionDefinition *definition, MMStockStatus expected,
                            const char *location)
{
    MMStockStatus status;
    char *path;
    CHECK(mm_stock_inspect_external_utf8(root, definition, &status, &path, NULL, NULL) == MM_VFS_OK);
    CHECK(status == expected && (location ? path && !strcmp(path, location) : !path));
    free(path);
}

static void test_external_directory(void)
{
    static const char *const files[] = {"FIRST.3CN", "SECOND.3TH"};
    static const MMStockExpansionDefinition definition = {"fixture", NULL, "Long title", "Short", 0, files, 2};
    char root[1024], title[1024], short_dir[1024], first[1024], second[1024];
    int status, error;
    MMNativeStage *workspace = mm_native_stage_open(".", "external-content-", NULL, &status);
    CHECK(workspace && status == MM_NATIVE_STAGE_OK);
    iso_fixture_path(root, sizeof(root), mm_native_stage_directory(workspace), "content-\xc3\xa9");
    iso_fixture_path(title, sizeof(title), root, definition.source_title);
    iso_fixture_path(short_dir, sizeof(short_dir), root, definition.source_folder);
    expect_external(root, &definition, MM_STOCK_MISSING, NULL);
    CHECK(mm_native_directory_ensure_utf8(short_dir, NULL) == 1);
    iso_fixture_path(first, sizeof(first), short_dir, "first.3cn");
    iso_fixture_path(second, sizeof(second), short_dir, "Second.3Th");
    write_pack_fixture(first, "");
    write_pack_fixture(second, "archive name fixture");
    write_pack_fixture(title, "not a directory");
    expect_external(root, &definition, MM_STOCK_READY, short_dir);
    CHECK(mm_native_remove_entry_utf8(title, &error) == 1);
#ifndef _WIN32
    CHECK(symlink(short_dir, title) == 0);
    expect_external(root, &definition, MM_STOCK_READY, title);
    CHECK(mm_native_remove_entry_utf8(title, &error) == 1);
#endif
    CHECK(mm_native_directory_ensure_utf8(title, NULL) == 1);
    expect_external(root, &definition, MM_STOCK_INVALID, title);
    iso_fixture_path(first, sizeof(first), title, files[0]);
    iso_fixture_path(second, sizeof(second), title, files[1]);
    CHECK(mm_native_directory_ensure_utf8(first, NULL) == 1);
    write_pack_fixture(second, "");
    expect_external(root, &definition, MM_STOCK_INVALID, title);
    CHECK(mm_native_directory_remove_utf8(first));
#ifndef _WIN32
    CHECK(symlink("SECOND.3TH", first) == 0);
    expect_external(root, &definition, MM_STOCK_READY, title);
    CHECK(mm_native_remove_entry_utf8(second, &error) == 1);
    expect_external(root, &definition, MM_STOCK_INVALID, title);
#else
    write_pack_fixture(first, "");
    expect_external(root, &definition, MM_STOCK_READY, title);
#endif
    CHECK(mm_native_stage_remove_tree(workspace));
}

static void expect_retail_mount(const char *root, MMStockRetailLayout layout, const char *name, const char *location,
                                const char *excluded)
{
    MMVfs *vfs = mm_vfs_create(NULL);
    const char *mounted;
    CHECK(vfs && mm_vfs_mount_retail_utf8(vfs, root, layout, NULL, NULL) == MM_VFS_OK);
    if (name)
    {
        char *expected = mm_native_normalized_path_utf8(location);
        mounted = mm_vfs_resolve(vfs, "3dmovie", name);
        CHECK(expected && mounted && !strcmp(mounted, expected));
        free(expected);
    }
    else
        CHECK(!mm_vfs_mounted(vfs, "3dmovie"));
    if (excluded)
        CHECK(!mm_vfs_resolve(vfs, "3dmovie", excluded));
    mm_vfs_destroy(vfs);
}

static int first_retail_fixture(void *context, const char *name)
{
    int *first = context;
    if (!strcmp(name, "3D Movie Maker"))
        *first = 1;
    else if (!strcmp(name, "3DMovie"))
        *first = 2;
    return !*first;
}

typedef struct MountFailure
{
    const char *path;
    int calls;
} MountFailure;

static void unopenable_mount(void *context, MMNativeScanOperation operation, const char *path, int error)
{
    MountFailure *failure = context;
    CHECK(operation == MM_NATIVE_SCAN_OPEN && !strcmp(path, failure->path) && error);
    ++failure->calls;
}

#ifndef _WIN32
static void retail_probe_failure(void *context, MMNativeScanOperation operation, const char *path, int error)
{
    int *reported = context;
    CHECK(operation == MM_NATIVE_SCAN_ENTRY && path && error);
    ++*reported;
}
#endif

static void test_native_retail_directory(void)
{
    char root[1024], title[1024], alias[1024], unrelated[1024], root_file[1024], title_file[1024], alias_file[1024];
    char sentinel[1024];
    int status, first = 0;
    MMNativeStage *workspace = mm_native_stage_open(".", "retail-content-", NULL, &status);
    CHECK(workspace && status == MM_NATIVE_STAGE_OK);
    iso_fixture_path(root, sizeof(root), mm_native_stage_directory(workspace), "roots-\xc3\xa9");
    expect_retail_mount(root, MM_STOCK_RETAIL_DISCOVER, NULL, NULL, NULL);
    iso_fixture_path(title, sizeof(title), root, "3D Movie Maker");
    iso_fixture_path(alias, sizeof(alias), root, "3DMovie");
    iso_fixture_path(unrelated, sizeof(unrelated), root, "Expansions");
    CHECK(mm_native_directory_ensure_utf8(title, NULL) == 1);
    CHECK(mm_native_directory_ensure_utf8(alias, NULL) == 1);
    CHECK(mm_native_directory_ensure_utf8(unrelated, NULL) == 1);
    iso_fixture_path(sentinel, sizeof(sentinel), unrelated, "ignored.3cn");
    write_pack_fixture(sentinel, "ignored");
    iso_fixture_path(root_file, sizeof(root_file), root, "root.3cn");
    write_pack_fixture(root_file, "explicit root");
    expect_retail_mount(root, MM_STOCK_RETAIL_DISCOVER, NULL, NULL, NULL);
    expect_retail_mount(root, MM_STOCK_RETAIL_DIRECT, "root.3cn", root_file, "ignored.3cn");
    {
        MMVfs *vfs = mm_vfs_create(NULL);
        MountFailure failure;
        failure.path = root_file;
        failure.calls = 0;
        CHECK(vfs && mm_vfs_mount_directory_utf8(vfs, "stock", root, NULL, NULL) == MM_VFS_OK);
        CHECK(mm_vfs_mount_directory_utf8(vfs, "stock", root_file, unopenable_mount, &failure) == MM_VFS_IO);
        CHECK(failure.calls == 1 && mm_vfs_resolve(vfs, "stock", "root.3cn"));
        mm_vfs_destroy(vfs);
    }

    iso_fixture_path(title_file, sizeof(title_file), title, "title.3cn");
    iso_fixture_path(alias_file, sizeof(alias_file), alias, "alias.3th");
    write_pack_fixture(alias_file, "alias directory");
    expect_retail_mount(root, MM_STOCK_RETAIL_DISCOVER, "alias.3th", alias_file, "root.3cn");
    write_pack_fixture(title_file, "title directory");
    CHECK(mm_native_visit_entries_utf8(root, first_retail_fixture, NULL, &first) == 0 && first);
    if (first == 1)
        expect_retail_mount(root, MM_STOCK_RETAIL_DISCOVER, "title.3cn", title_file, "alias.3th");
    else
        expect_retail_mount(root, MM_STOCK_RETAIL_DISCOVER, "alias.3th", alias_file, "title.3cn");

    iso_fixture_path(sentinel, sizeof(sentinel), root, "bkgds.3cn");
    write_pack_fixture(sentinel, "base archive");
    expect_retail_mount(root, MM_STOCK_RETAIL_DISCOVER, "bkgds.3cn", sentinel, "alias.3th");
#ifndef _WIN32
    {
        int reported = 0;
        MMVfs *vfs = mm_vfs_create(NULL);
        iso_fixture_path(sentinel, sizeof(sentinel), unrelated, "loop");
        CHECK(symlink("loop", sentinel) == 0);
        CHECK(vfs && mm_vfs_mount_retail_utf8(vfs, unrelated, MM_STOCK_RETAIL_DISCOVER,
                                              retail_probe_failure, &reported) == MM_VFS_IO);
        CHECK(reported == 1 && !mm_vfs_mounted(vfs, "3dmovie"));
        mm_vfs_destroy(vfs);
    }
#endif
    CHECK(mm_native_stage_remove_tree(workspace));
}

static void test_native_vfs_input(void)
{
    MMVfs *vfs = mm_vfs_create_native();
    MMVfsMount mount;
    MMVfsFile *opened, *replacement;
    MMVfsPosition start = {0, 0};
    char path[1024], moved[1024], bytes[8];
    void *append;
    int status;
    MMNativeStage *workspace = mm_native_stage_open(".", "vfs-input-", NULL, &status);
    CHECK(vfs && workspace && status == MM_NATIVE_STAGE_OK);
    iso_fixture_path(path, sizeof(path), mm_native_stage_directory(workspace), "caf\xc3\xa9.3cn");
    iso_fixture_path(moved, sizeof(moved), mm_native_stage_directory(workspace), "original.3cn");
    mount.name = "test.3cn";
    mount.location = path;
    CHECK(mm_vfs_mount(vfs, "3dmovie", &mount, 1, 0) == MM_VFS_OK);
    CHECK(!mm_vfs_open(vfs, "3dmovie", mount.name));

    write_pack_fixture(path, "abc");
    opened = mm_vfs_open(vfs, "3dmovie", mount.name);
    CHECK(opened && mm_vfs_read(opened, bytes, sizeof(bytes)) == 3 && !memcmp(bytes, "abc", 3));
    CHECK(mm_vfs_tell(opened).low == 3 && mm_vfs_read(opened, bytes, sizeof(bytes)) == 0);
    append = mm_native_file_open_append_utf8(path);
    CHECK(append && mm_native_file_write(append, "d", 1) && mm_native_file_close_checked(append));
    CHECK(mm_vfs_read(opened, bytes, sizeof(bytes)) == 1 && bytes[0] == 'd');

    CHECK(mm_native_path_rename_utf8(path, moved));
    write_pack_fixture(path, "new");
    replacement = mm_vfs_open(vfs, "3dmovie", mount.name);
    CHECK(replacement);
    mm_vfs_destroy(vfs);
    CHECK(mm_vfs_seek(opened, start));
    CHECK(mm_vfs_read(opened, bytes, sizeof(bytes)) == 4 && !memcmp(bytes, "abcd", 4));
    CHECK(mm_vfs_read(replacement, bytes, sizeof(bytes)) == 3 && !memcmp(bytes, "new", 3));
    mm_vfs_close(replacement);
    mm_vfs_close(opened);
    CHECK(mm_native_stage_remove_tree(workspace));
}

typedef struct FolderFixture
{
    const char *path;
    int reserve_calls, occupy;
    MMManagedDirectoryOperation expected_error;
    int errors;
} FolderFixture;

static int folder_generation(void *context, MMU32 words[4])
{
    static const MMU32 entropy[] = {0x01234567UL, 0x89abcdefUL, 0x01234567UL, 0x89abcdefUL};
    FolderFixture *fixture = context;
    ++fixture->reserve_calls;
    memcpy(words, entropy, sizeof(entropy));
    return 1;
}

static int bind_folder(void *context, const char *directory)
{
    FolderFixture *fixture = context;
    char path[1024];
    CHECK(!strcmp(directory, fixture->path));
    if (fixture->occupy)
    {
        iso_fixture_path(path, sizeof(path), directory, "DEMO.3CN");
        write_pack_fixture(path, "foreign");
    }
    return 1;
}

static void folder_error(void *context, MMManagedDirectoryOperation operation, const char *path,
                         const char *other, int error)
{
    FolderFixture *fixture = context;
    CHECK(operation == fixture->expected_error);
    CHECK(path && (operation == MM_MANAGED_FILE_COPY ? other && error : !other && !error));
    ++fixture->errors;
}

static void test_folder_admission(void)
{
    static const char *const names[] = {"DEMO.3CN"};
    static const MMStockExpansionDefinition definition = {"fixture", NULL, NULL, NULL, 0, names, 1};
    static const char generation[] = "g-0123456789abcdef0123456789abcdef";
    char source[1024], archive[1024], parent[1024], pending[1024], output[1024];
    const char *root, *detail;
    int status, error;
    FolderFixture fixture = {0};
    MMManagedStageServices services = {NULL, folder_generation, folder_error, bind_folder};
    MMManagedStage *staged;
    MMNativeStage *stage = mm_native_stage_open(".", "folder-stage-", "store", &status);
    FILE *sentinel;
    CHECK(stage && status == MM_NATIVE_STAGE_OK);
    root = mm_native_stage_path(stage);
    iso_fixture_path(source, sizeof(source), mm_native_stage_directory(stage), "source-\xc3\xa9");
    CHECK(mm_native_directory_ensure_utf8(source, NULL) == 1);
    iso_fixture_path(archive, sizeof(archive), source, "demo.3cn");
    iso_fixture_path(parent, sizeof(parent), root, ".pending");
    iso_fixture_path(pending, sizeof(pending), parent, generation);
    iso_fixture_path(output, sizeof(output), pending, names[0]);
    fixture.path = pending;
    services.context = &fixture;
    CHECK(mm_managed_stage(root, source, &definition, &services, &staged, &detail) == MM_MANAGED_INVALID_SOURCE);
    CHECK(!staged && detail == names[0] && !fixture.reserve_calls && !fixture.errors);
#ifndef _WIN32
    CHECK(symlink("absent.3cn", archive) == 0);
    CHECK(mm_managed_stage(root, source, &definition, &services, &staged, &detail) == MM_MANAGED_INVALID_SOURCE);
    CHECK(!staged && detail == names[0] && !fixture.reserve_calls && !fixture.errors);
    CHECK(mm_native_remove_entry_utf8(archive, &error) == 1);
    {
        char first[1024], second[1024];
        void *duplicate;
        iso_fixture_path(first, sizeof(first), source, "Extra.txt");
        iso_fixture_path(second, sizeof(second), source, "extra.TXT");
        write_pack_fixture(first, "first");
        duplicate = mm_native_file_create_output(second);
        if (duplicate)
        {
            CHECK(mm_native_file_close_checked(duplicate));
            CHECK(mm_managed_stage(root, source, &definition, &services, &staged, &detail) == MM_MANAGED_AMBIGUOUS_SOURCE);
            CHECK(!staged && !detail && !fixture.reserve_calls && !fixture.errors);
            CHECK(mm_native_remove_entry_utf8(second, &error) == 1);
        }
        CHECK(mm_native_remove_entry_utf8(first, &error) == 1);
    }
#endif
    CHECK(mm_native_path_exists_utf8(parent, &error) == 0);
    write_pack_fixture(archive, "not a content archive");
    fixture.expected_error = MM_MANAGED_FILE_ARCHIVE_INDEX;
    CHECK(mm_managed_stage(root, source, &definition, &services, &staged, &detail) == MM_MANAGED_HOST_ERROR);
    CHECK(!staged && fixture.reserve_calls == 1 && fixture.errors == 1 && mm_native_path_exists_utf8(pending, &error) == 0);
    fixture.occupy = 1;
    fixture.expected_error = MM_MANAGED_FILE_COPY;
    CHECK(mm_managed_stage(root, source, &definition, &services, &staged, &detail) == MM_MANAGED_HOST_ERROR);
    CHECK(!staged && fixture.reserve_calls == 2 && fixture.errors == 2);
    sentinel = mm_native_stdio_open_input_utf8(output);
    CHECK(sentinel && fgetc(sentinel) == 'f' && fclose(sentinel) == 0);
    CHECK(mm_native_stage_remove_tree(stage));
}

static void test_pack_inspection_and_retirement(void)
{
    static const char *const names[] = {"owned.3CN", "changed.3CN"};
    static const MMStockExpansionDefinition definition = {"fixture", NULL, NULL, NULL, 0, names, 2};
    static const char generation[] = "g-0123456789abcdef0123456789abcdef";
    static const char manifest_text[] = "{\"schema\":\"3dmm-managed-pack-1\",\"pack\":\"fixture\",\"files\":["
        "{\"name\":\"owned.3CN\",\"size\":3,\"sha256\":\"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\"},"
        "{\"name\":\"changed.3CN\",\"size\":3,\"sha256\":\"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\"}]}";
    char parent[1024], directory[1024], manifest[1024], owned[1024], changed[1024], unknown[1024], *inspected;
    const char *root, *detail;
    int status, error;
    size_t kept;
    MMNativeStage *stage = mm_native_stage_open(".", "managed-pack-", "store", &status);
    CHECK(stage && status == MM_NATIVE_STAGE_OK);
    root = mm_native_stage_path(stage);
    iso_fixture_path(parent, sizeof(parent), root, definition.key);
    iso_fixture_path(directory, sizeof(directory), parent, generation);
    iso_fixture_path(manifest, sizeof(manifest), directory, "pack.json");
    iso_fixture_path(owned, sizeof(owned), directory, names[0]);
    iso_fixture_path(changed, sizeof(changed), directory, names[1]);
    iso_fixture_path(unknown, sizeof(unknown), directory, "keep.txt");
    CHECK(mm_native_directory_ensure_utf8(directory, NULL) == 1);
    write_pack_fixture(manifest, manifest_text);
    write_pack_fixture(owned, "abc");
    write_pack_fixture(changed, "abc");
    CHECK(mm_managed_inspect(root, &definition, generation, sizeof(generation) - 1, 1, &inspected, &detail,
                             pack_io_error, NULL) == MM_MANAGED_OK && !detail && !strcmp(inspected, directory));
    free(inspected);
    write_pack_fixture(changed, "xyz");
    write_pack_fixture(unknown, "keep me");
    CHECK(mm_managed_inspect(root, &definition, generation, sizeof(generation) - 1, 0, &inspected, &detail,
                             pack_io_error, NULL) == MM_MANAGED_OK);
    free(inspected);
    CHECK(mm_managed_inspect(root, &definition, generation, sizeof(generation) - 1, 1, &inspected, &detail,
                             pack_io_error, NULL) == MM_MANAGED_FILE_CHANGED && !strcmp(inspected, directory));
    free(inspected);
#ifndef _WIN32
    CHECK(mm_native_remove_entry_utf8(changed, &error) == 1 && symlink("keep.txt", changed) == 0);
#endif
    CHECK(mm_managed_remove(root, &definition, generation, sizeof(generation) - 1, &kept, &detail,
                            pack_io_error, NULL) == MM_MANAGED_OK && kept == 1);
    CHECK(!mm_native_path_exists_utf8(owned, &error) && !mm_native_path_exists_utf8(manifest, &error));
    CHECK(mm_native_path_exists_utf8(changed, &error) == 1 && mm_native_path_exists_utf8(unknown, &error) == 1);
#ifndef _WIN32
    CHECK(mm_native_path_is_symlink_utf8(changed));
#endif
    CHECK(mm_managed_remove(root, &definition, generation, sizeof(generation) - 1, &kept, &detail,
                            pack_io_error, NULL) == MM_MANAGED_OK && kept == 1);
    CHECK(mm_native_stage_remove_tree(stage));
}

static const char iso_pending_generation[] = "g-fedcba9876543210fedcba9876543210";

#ifndef _WIN32
static void replace_iso_directory(const char *directory)
{
    char original[1024];
    CHECK(strlen(directory) + sizeof("-original") <= sizeof(original));
    sprintf(original, "%s-original", directory);
    CHECK(!mm_native_file_rename_utf8(directory, original) && symlink(original, directory) == 0);
}
#endif

static void iso_directory_error(void *context, MMManagedDirectoryOperation operation, const char *path,
                                const char *name, int native_error)
{
    IsoStageFixture *fixture = context;
    const MMStockExpansionDefinition *pack = mm_stock_expansion_definition(MM_STOCK_DORAEMON);
    char entry[1024];
    iso_step(context, 'E');
    if (fixture->failure != 'G')
        CHECK(!strcmp(path, fixture->output));
    switch (fixture->failure)
    {
    case 'G':
        CHECK(operation == MM_MANAGED_DIRECTORY_GENERATION && !name && !native_error);
        return;
    case 'C':
        CHECK(operation == MM_MANAGED_DIRECTORY_COLLISION && !name && !native_error);
        return;
    case 'L':
        CHECK(operation == MM_MANAGED_DIRECTORY_LINK && !name && !native_error);
        return;
    case 'A':
    case 'T':
        CHECK(operation == MM_MANAGED_DIRECTORY_REMOVE && name && !strcmp(name, pack->archives[0]) && native_error);
        break;
    case 'X':
    case 'R':
    case 'B':
        CHECK(operation == MM_MANAGED_DIRECTORY_REMOVE && !name && native_error);
        break;
    default:
        CHECK(0);
    }
    iso_fixture_path(entry, sizeof(entry), fixture->pending, "pack.json");
    CHECK(mm_native_path_is_regular_utf8(entry, NULL) == 1);
    if (fixture->failure == 'R')
    {
        iso_fixture_path(entry, sizeof(entry), fixture->pending, pack->archives[0]);
        write_pack_fixture(entry, "changed during import cleanup");
        iso_fixture_path(entry, sizeof(entry), fixture->pending, "keep.txt");
        iso_fixture_sentinel(entry);
    }
    if (fixture->failure == 'B')
    {
#ifdef _WIN32
        iso_fixture_path(entry, sizeof(entry), fixture->pending, pack->archives[0]);
        fixture->locked = mm_native_stdio_open_input_utf8(entry);
        CHECK(fixture->locked);
#else
        replace_iso_directory(fixture->pending);
#endif
    }
}

static void iso_import_error(void *context, const MMStockIsoSource *source, const char *output,
                             MMStockIsoResult result, const MMStockIsoImportError *error)
{
    const IsoStageFixture *fixture = context;
    iso_step(context, 'I');
    CHECK(source->pack == MM_STOCK_DORAEMON && !strcmp(output, fixture->output));
    CHECK(result == MM_STOCK_ISO_DISC_ERROR && error->disc == MM_STOCK_ISO_EXPANSION_DISC && error->native_error);
}

static int iso_pending_name(void *context, MMU32 words[4])
{
    static const MMU32 entropy[] = {0xfedcba98UL, 0x76543210UL, 0xfedcba98UL, 0x76543210UL};
    iso_step(context, 'N');
    memcpy(words, entropy, sizeof(entropy));
    return 1;
}

static int iso_pending_path(void *context, const char *directory)
{
    IsoStageFixture *fixture = context;
    const MMStockExpansionDefinition *pack = mm_stock_expansion_definition(MM_STOCK_DORAEMON);
    char archive[1024];
    size_t index;
    iso_step(context, 'S');
    CHECK(!strcmp(directory, fixture->pending));
    for (index = 0; index < pack->archive_count; ++index)
    {
        iso_fixture_path(archive, sizeof(archive), fixture->output, pack->archives[index]);
        CHECK(mm_native_path_is_regular_utf8(archive, NULL) == 1);
    }

    if (fixture->failure == 'S' || fixture->failure == 'X' || fixture->failure == 'R' || fixture->failure == 'B')
    {
        iso_fixture_path(fixture->foreign, sizeof(fixture->foreign), fixture->output, "keep.txt");
        iso_fixture_sentinel(fixture->foreign);
    }
    iso_fixture_path(archive, sizeof(archive), fixture->output, pack->archives[0]);
#ifdef _WIN32
    if (fixture->failure == 'A')
    {
        fixture->locked = mm_native_stdio_open_input_utf8(archive);
        CHECK(fixture->locked);
        memcpy(fixture->foreign, archive, strlen(archive) + 1);
    }
#else
    if (fixture->failure == 'K')
        CHECK(mm_native_path_delete_utf8(archive) && symlink(fixture->foreign, archive) == 0);
    else if (fixture->failure == 'T')
    {
        replace_iso_directory(fixture->output);
        memcpy(fixture->foreign, archive, strlen(archive) + 1);
    }
#endif
    return fixture->failure != 'S';
}

static void iso_pending_error(void *context, MMManagedDirectoryOperation operation, const char *path,
                              const char *other, int native_error)
{
    const IsoStageFixture *fixture = context;
    iso_step(context, 'P');
    CHECK(path);
    switch (fixture->failure)
    {
    case 'V':
        CHECK(operation == MM_MANAGED_FILE_ARCHIVE_INDEX && !other && !native_error);
        break;
    case 'F':
        CHECK(operation == MM_MANAGED_DIRECTORY_COLLISION && !other && !native_error);
        break;
    case 'K':
        CHECK(operation == MM_MANAGED_FILE_COPY && other && native_error);
        break;
    default:
        CHECK(0);
    }
}

/* Synthetic stock members contain one compact CHN2 TEST chunk with four bytes. */
enum { COMPACT_ARCHIVE_BYTES = 180 };

static void compact_archive(unsigned char archive[COMPACT_ARCHIVE_BYTES])
{
    static const unsigned char prefix[] = {
        'C', 'H', 'N', '2', ' ', 'C', 'O', 'S', 5, 0, 4, 0, 1, 0, 3, 3,
        0xb4, 0, 0, 0, 0x84, 0, 0, 0, 0x30, 0, 0, 0, 0xb4, 0, 0, 0
    };
    static const unsigned char body[] = {
        1, 3, 5, 7, 1, 0, 3, 3, 1, 0, 0, 0, 0x14, 0, 0, 0,
        0xff, 0xff, 0xff, 0xff, 0x14, 0, 0, 0, 'T', 'S', 'E', 'T', 1, 0, 0, 0,
        0x80, 0, 0, 0, 2, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x14, 0, 0, 0
    };
    memset(archive, 0, COMPACT_ARCHIVE_BYTES);
    memcpy(archive, prefix, sizeof(prefix));
    memcpy(archive + 128, body, sizeof(body));
}

static int write_stock_archive_iso(const char *path)
{
    unsigned char archive[COMPACT_ARCHIVE_BYTES];
    compact_archive(archive);
    return write_stock_iso_fixture_bytes(path, archive, sizeof(archive));
}

static void check_iso_stage_identity(const char *root, const char *other_root, const char *pending,
                                     const MMStockExpansionDefinition *pack, MMManagedStage *stage)
{
    char parent[1024], installed[1024], same_root[1024], manifest[1024], saved[1024];
    const char *detail;
    CHECK(stage && !strcmp(mm_managed_stage_generation(stage), iso_pending_generation));
    CHECK(!strcmp(mm_managed_stage_pending_path(stage), pending));
    CHECK(mm_managed_publish(other_root, stage, &detail, pack_io_error, NULL) == MM_MANAGED_WRONG_STORE);
    CHECK(mm_managed_discard(other_root, stage, &detail, pack_io_error, NULL) == MM_MANAGED_WRONG_STORE);
    CHECK(mm_native_path_exists_utf8(pending, NULL) == 1);

    iso_fixture_path(same_root, sizeof(same_root), root, "");
    CHECK(mm_managed_publish(same_root, stage, &detail, pack_io_error, NULL) == MM_MANAGED_OK);
    CHECK(!mm_managed_stage_pending_path(stage) && !strcmp(mm_managed_stage_generation(stage), iso_pending_generation));
    iso_fixture_path(parent, sizeof(parent), root, pack->key);
    iso_fixture_path(installed, sizeof(installed), parent, iso_pending_generation);
    CHECK(mm_native_path_exists_utf8(pending, NULL) == 0 && mm_native_path_exists_utf8(installed, NULL) == 1);
    CHECK(mm_managed_publish(root, stage, &detail, pack_io_error, NULL) == MM_MANAGED_OK);
    CHECK(mm_managed_discard(other_root, stage, &detail, pack_io_error, NULL) == MM_MANAGED_WRONG_STORE);
    iso_fixture_path(manifest, sizeof(manifest), installed, "pack.json");
    iso_fixture_path(saved, sizeof(saved), parent, "saved.json");
    CHECK(!mm_native_file_rename_utf8(manifest, saved));
    CHECK(mm_managed_discard(root, stage, &detail, pack_io_error, NULL) == MM_MANAGED_INVALID_JSON);
    CHECK(!mm_managed_stage_pending_path(stage) && !strcmp(mm_managed_stage_generation(stage), iso_pending_generation));
    CHECK(!mm_native_file_rename_utf8(saved, manifest));
    CHECK(mm_managed_discard(root, stage, &detail, pack_io_error, NULL) == MM_MANAGED_OK);
    CHECK(!*mm_managed_stage_generation(stage) && !mm_managed_stage_pending_path(stage));
    CHECK(mm_native_path_exists_utf8(installed, NULL) == 0);
    CHECK(mm_managed_discard(root, stage, &detail, pack_io_error, NULL) == MM_MANAGED_OK);
}

static void test_iso_staging(void)
{
    static const struct { const char *expected; char failure; } cases[] = {
        {"NS", 0}, {"E", 'G'}, {"E", 'C'}, {"I", 'I'}, {"NS", 'S'}, {"NSP", 'V'}, {"NP", 'F'},
        {"NSE", 'X'}, {"NSE", 'R'}, {"NSE", 'B'},
#ifdef _WIN32
        {"NSE", 'A'},
#else
        {"E", 'L'}, {"NSP", 'K'}, {"NSE", 'T'},
#endif
    };
    static const char generation[] = "g-0123456789abcdef0123456789abcdef";
    const MMStockExpansionDefinition *pack = mm_stock_expansion_definition(MM_STOCK_DORAEMON);
    IsoStageFixture fixture;
    MMManagedIsoStageServices host = {{NULL, iso_pending_name, iso_pending_error, iso_pending_path},
                                      iso_directory_error, iso_import_error};
    size_t i;
    host.pending.context = &fixture;
    for (i = 0; i < sizeof(cases) / sizeof(*cases); ++i)
    {
        MMStockIsoSource source = {MM_STOCK_DORAEMON, NULL, NULL, NULL};
        MMNativeStage *stage;
        MMManagedStage *staged;
        char image[1024], parent[1024], archive[1024], outside[1024];
        const char *root, *detail;
        int status, error;
        memset(&fixture, 0, sizeof(fixture));
        fixture.expected = cases[i].expected;
        fixture.failure = cases[i].failure;
        stage = mm_native_stage_open(".", "iso-stage-test-", "store", &status);
        CHECK(stage && status == MM_NATIVE_STAGE_OK);
        root = mm_native_stage_path(stage);
        iso_fixture_path(parent, sizeof(parent), root, ".imports");
        iso_fixture_path(fixture.output, sizeof(fixture.output), parent, generation);
        iso_fixture_path(archive, sizeof(archive), root, ".pending");
        iso_fixture_path(fixture.pending, sizeof(fixture.pending), archive, iso_pending_generation);
        iso_fixture_path(image, sizeof(image), mm_native_stage_directory(stage), "fixture.iso");
        iso_fixture_path(outside, sizeof(outside), mm_native_stage_directory(stage), "outside.txt");
        iso_fixture_sentinel(outside);

        source.image = image;
        if (fixture.failure == 'V')
            CHECK(write_stock_iso_fixture(image, "invalid archive"));
        else if (fixture.failure != 'I')
            CHECK(write_stock_archive_iso(image));
        if (fixture.failure == 'C' || fixture.failure == 'F')
        {
            const char *occupied = fixture.failure == 'C' ? fixture.output : fixture.pending;
            CHECK(mm_native_directory_ensure_utf8(occupied, &error) == 1);
            iso_fixture_path(fixture.foreign, sizeof(fixture.foreign), occupied, pack->archives[0]);
            iso_fixture_sentinel(fixture.foreign);
        }
#ifndef _WIN32
        if (fixture.failure == 'K')
            memcpy(fixture.foreign, outside, strlen(outside) + 1);
        if (fixture.failure == 'L')
        {
            CHECK(mm_native_directory_ensure_utf8(root, &error) == 1);
            CHECK(symlink(mm_native_stage_directory(stage), parent) == 0);
        }
#endif
        CHECK(mm_managed_stage_iso(&source, root, fixture.failure == 'G' ? ".." : generation, &host, &staged, &detail) ==
              (fixture.failure ? MM_MANAGED_HOST_ERROR : MM_MANAGED_OK));
        CHECK(!*fixture.expected && !detail && (staged != NULL) == !fixture.failure);
        if (fixture.locked)
            CHECK(fclose(fixture.locked) == 0);
        CHECK(mm_native_path_is_regular_utf8(outside, &error) == 1);
        if (*fixture.foreign)
            CHECK(mm_native_path_is_regular_utf8(fixture.foreign, &error) == 1);
        CHECK(mm_native_path_exists_utf8(fixture.output, &error) ==
              (fixture.failure && strchr("CSXRBAT", fixture.failure) != NULL));
        iso_fixture_path(archive, sizeof(archive), fixture.output, pack->archives[pack->archive_count - 1]);
        CHECK(mm_native_path_exists_utf8(archive, &error) == (fixture.failure == 'T'));

        iso_fixture_path(archive, sizeof(archive), fixture.pending, "pack.json");
        CHECK(mm_native_path_exists_utf8(archive, &error) == (!fixture.failure || fixture.failure == 'B'));
        if (fixture.failure == 'R')
        {
            iso_fixture_path(archive, sizeof(archive), fixture.pending, "keep.txt");
            CHECK(mm_native_path_exists_utf8(archive, &error) == 1);
            iso_fixture_path(archive, sizeof(archive), fixture.pending, pack->archives[0]);
            CHECK(mm_native_path_exists_utf8(archive, &error) == 1);
        }
        iso_fixture_path(archive, sizeof(archive), fixture.pending, pack->archives[pack->archive_count - 1]);
        CHECK(mm_native_path_exists_utf8(archive, &error) == (!fixture.failure || fixture.failure == 'B'));
#ifndef _WIN32
        if (fixture.failure == 'L')
            CHECK(mm_native_path_is_symlink_utf8(parent));
        if (fixture.failure == 'T')
            CHECK(mm_native_path_is_symlink_utf8(fixture.output));
        if (fixture.failure == 'B')
            CHECK(mm_native_path_is_symlink_utf8(fixture.pending));
#endif
        if (staged)
            check_iso_stage_identity(root, outside, fixture.pending, pack, staged);
        mm_managed_stage_destroy(staged);
        CHECK(mm_native_stage_remove_tree(stage));
    }
}

typedef struct EditFixture
{
    const char *root, *workspace;
    MMStockExpansion stage_fail;
    MMManagedPreference saved[MM_STOCK_EXPANSION_COUNT];
    MMManagedResult result;
    MMManagedDirectoryOperation operation;
    int stage_calls, save_calls, save_fail, errors, native_errors;
} EditFixture;

static int edit_generation(void *context, MMU32 words[4])
{
    memcpy(words, context, 4 * sizeof(*words));
    return 1;
}

static MMManagedStage *stage_edit(void *context, MMStockExpansion pack)
{
    EditFixture *fixture = context;
    const MMStockExpansionDefinition *definition = mm_stock_expansion_definition(pack);
    MMManagedStageServices services = {NULL, edit_generation, pack_io_error, NULL};
    MMU32 words[4] = {0x01234567UL, 0x89abcdefUL, 0x01234567UL, 0};
    unsigned char archive[COMPACT_ARCHIVE_BYTES];
    char source[1024], path[1024];
    MMManagedStage *stage;
    const char *detail;
    size_t i;
    ++fixture->stage_calls;
    if (pack == fixture->stage_fail)
        return NULL;
    words[3] = (MMU32)pack;
    services.context = words;
    compact_archive(archive);
    iso_fixture_path(source, sizeof(source), fixture->workspace, definition->key);
    CHECK(mm_native_directory_ensure_utf8(source, NULL) == 1);
    for (i = 0; i < definition->archive_count; ++i)
    {
        FILE *file;
        iso_fixture_path(path, sizeof(path), source, definition->archives[i]);
        file = mm_native_stdio_open_output_utf8(path);
        CHECK(file && fwrite(archive, 1, sizeof(archive), file) == sizeof(archive) && fclose(file) == 0);
    }
    CHECK(mm_managed_stage(fixture->root, source, definition, &services, &stage, &detail) == MM_MANAGED_OK);
    CHECK(stage && !detail);
    return stage;
}

static void edit_directory_error(void *context, MMManagedDirectoryOperation operation, const char *path,
                                 const char *other, int error)
{
    EditFixture *fixture = context;
    CHECK(path && !other && !error);
    fixture->operation = operation;
    ++fixture->native_errors;
}

static void edit_error(void *context, MMManagedResult result, const char *detail)
{
    EditFixture *fixture = context;
    CHECK(!detail);
    fixture->result = result;
    ++fixture->errors;
}

static int save_edits(void *context, const MMManagedPreference *rows)
{
    EditFixture *fixture = context;
    ++fixture->save_calls;
    if (fixture->save_fail)
        return 0;
    memcpy(fixture->saved, rows, sizeof(fixture->saved));
    return 1;
}

static void edit_installed_path(char *path, size_t capacity, const char *root, const MMManagedEdits *edits,
                                MMStockExpansion pack)
{
    char parent[1024];
    iso_fixture_path(parent, sizeof(parent), root, mm_stock_expansion_definition(pack)->key);
    iso_fixture_path(path, capacity, parent, edits->values[pack].generation);
}

static void test_commit(void)
{
    const MMManagedPreference settings[MM_STOCK_EXPANSION_COUNT] = {{"", 1, 0, 3}, {"", 1, 0, 4}, {"", 1, 0, 5}};
    const int enabled[MM_STOCK_EXPANSION_COUNT] = {1, 1, 1};
    int status, index;
    EditFixture fixture = {0};
    MMManagedEdits edits;
    MMManagedEditFiles files = {NULL, NULL, edit_directory_error, edit_error};
    char installed[MM_STOCK_EXPANSION_COUNT][1024];
    MMNativeStage *workspace = mm_native_stage_open(".", "edit-commit-", "store", &status);
    CHECK(workspace && status == MM_NATIVE_STAGE_OK);
    fixture.workspace = mm_native_stage_directory(workspace);
    fixture.root = files.root = mm_native_stage_path(workspace);
    files.context = &fixture;
    fixture.stage_fail = MM_STOCK_UNKNOWN_EXPANSION;
    fixture.save_fail = 1;
    mm_managed_edits_init(&edits, settings, enabled);
    for (index = 0; index < MM_STOCK_EXPANSION_COUNT; ++index)
    {
        const MMStockExpansion pack = (MMStockExpansion)index;
        CHECK(mm_managed_edits_install(&edits, pack, stage_edit, &fixture) == MM_MANAGED_EDIT_OK);
        CHECK(mm_managed_edits_has_stage(&edits, pack) && mm_managed_edits_pending_path(&edits, pack));
        edit_installed_path(installed[index], sizeof(installed[index]), fixture.root, &edits, pack);
    }

    CHECK(mm_native_directory_ensure_utf8(installed[MM_STOCK_DORAEMON], NULL) == 1);
    CHECK(!mm_managed_edits_commit(&edits, &files, save_edits, &fixture));
    CHECK(!fixture.save_calls && fixture.errors == 1 && fixture.native_errors == 1);
    CHECK(fixture.result == MM_MANAGED_HOST_ERROR && fixture.operation == MM_MANAGED_DIRECTORY_PUBLISH_COLLISION);
    CHECK(!mm_managed_edits_pending_path(&edits, MM_STOCK_NICK));
    CHECK(mm_managed_edits_pending_path(&edits, MM_STOCK_DORAEMON));
    CHECK(mm_managed_edits_pending_path(&edits, MM_STOCK_FRANKIE));
    CHECK(mm_native_directory_remove_utf8(installed[MM_STOCK_DORAEMON]));
    CHECK(!mm_managed_edits_commit(&edits, &files, save_edits, &fixture));
    CHECK(fixture.save_calls == 1 && fixture.errors == 1);
    for (index = 0; index < MM_STOCK_EXPANSION_COUNT; ++index)
    {
        const MMStockExpansion pack = (MMStockExpansion)index;
        CHECK(mm_managed_edits_has_stage(&edits, pack) && !mm_managed_edits_pending_path(&edits, pack));
        CHECK(!edits.original[index].generation[0]);
        CHECK(mm_native_path_exists_utf8(installed[index], NULL) == 1);
    }

    fixture.save_fail = 0;
    CHECK(mm_managed_edits_commit(&edits, &files, save_edits, &fixture));
    CHECK(fixture.save_calls == 2 && fixture.errors == 1);
    mm_managed_edits_cancel(&edits, &files);
    for (index = 0; index < MM_STOCK_EXPANSION_COUNT; ++index)
    {
        const MMStockExpansion pack = (MMStockExpansion)index;
        CHECK(!mm_managed_edits_has_stage(&edits, pack) && mm_managed_edits_is_managed(&edits, pack));
        CHECK(edits.original[index].generation[0] && !strcmp(edits.original[index].generation, fixture.saved[index].generation));
        CHECK(mm_native_path_exists_utf8(installed[index], NULL) == 1);
    }
    mm_managed_edits_dispose(&edits);
    CHECK(mm_native_stage_remove_tree(workspace));
}

static void test_edits(void)
{
    const MMManagedPreference settings[MM_STOCK_EXPANSION_COUNT] = {
        {"g-00000000000000000000000000000000", 0, 1, 3}, {"", 0, 0, 23}, {"", 1, 0, 5}};
    const int enabled[MM_STOCK_EXPANSION_COUNT] = {1, 0, 1};
    EditFixture fixture = {0};
    MMManagedEdits edits;
    MMManagedEditFiles files = {NULL, NULL, edit_directory_error, edit_error};
    char doraemon[1024], frankie[1024], path[1024], saved[1024];
    int status;
    const char *pending;
    MMNativeStage *workspace = mm_native_stage_open(".", "edit-cancel-", "store", &status);
    CHECK(workspace && status == MM_NATIVE_STAGE_OK);
    fixture.workspace = mm_native_stage_directory(workspace);
    fixture.root = files.root = mm_native_stage_path(workspace);
    files.context = &fixture;
    mm_managed_edits_init(&edits, settings, enabled);
    CHECK(mm_managed_edits_toggle_remove(&edits, MM_STOCK_NICK, &files) == MM_MANAGED_EDIT_OK);
    CHECK(edits.values[0].enabled && !edits.values[0].remove);
    mm_managed_edits_enable(&edits, MM_STOCK_NICK, 0);
    CHECK(mm_managed_edits_toggle_remove(&edits, MM_STOCK_NICK, &files) == MM_MANAGED_EDIT_OK);
    CHECK(edits.values[0].remove && !edits.values[0].enabled);
    CHECK(mm_managed_edits_toggle_remove(&edits, MM_STOCK_NICK, &files) == MM_MANAGED_EDIT_OK);
    CHECK(!edits.values[0].remove && !edits.values[0].enabled);
    CHECK(mm_managed_edits_install(&edits, MM_STOCK_NICK, stage_edit, &fixture) == MM_MANAGED_EDIT_ALREADY_MANAGED);
    CHECK(mm_managed_edits_toggle_remove(&edits, MM_STOCK_DORAEMON, &files) == MM_MANAGED_EDIT_READ_ONLY);
    CHECK(!fixture.stage_calls);

    fixture.stage_fail = MM_STOCK_DORAEMON;
    CHECK(mm_managed_edits_install(&edits, MM_STOCK_DORAEMON, stage_edit, &fixture) == MM_MANAGED_EDIT_FAILED);
    CHECK(!mm_managed_edits_is_managed(&edits, MM_STOCK_DORAEMON) && !edits.values[1].enabled);
    fixture.stage_fail = MM_STOCK_UNKNOWN_EXPANSION;
    CHECK(mm_managed_edits_install(&edits, MM_STOCK_DORAEMON, stage_edit, &fixture) == MM_MANAGED_EDIT_OK);
    CHECK(edits.values[1].generation[0] && edits.values[1].enabled && edits.values[1].source_id == 23);
    pending = mm_managed_edits_pending_path(&edits, MM_STOCK_DORAEMON);
    CHECK(pending && strlen(pending) < sizeof(path));
    memcpy(path, pending, strlen(pending) + 1);
    CHECK(mm_managed_edits_toggle_remove(&edits, MM_STOCK_DORAEMON, &files) == MM_MANAGED_EDIT_OK);
    CHECK(mm_native_path_exists_utf8(path, NULL) == 0);
    CHECK(!mm_managed_edits_is_managed(&edits, MM_STOCK_DORAEMON) && !edits.values[1].enabled);

    CHECK(mm_managed_edits_install(&edits, MM_STOCK_DORAEMON, stage_edit, &fixture) == MM_MANAGED_EDIT_OK);
    CHECK(mm_managed_edits_install(&edits, MM_STOCK_FRANKIE, stage_edit, &fixture) == MM_MANAGED_EDIT_OK);
    fixture.save_fail = 1;
    CHECK(!mm_managed_edits_commit(&edits, &files, save_edits, &fixture));
    CHECK(!mm_managed_edits_pending_path(&edits, MM_STOCK_DORAEMON));
    CHECK(!mm_managed_edits_pending_path(&edits, MM_STOCK_FRANKIE));
    edit_installed_path(doraemon, sizeof(doraemon), fixture.root, &edits, MM_STOCK_DORAEMON);
    edit_installed_path(frankie, sizeof(frankie), fixture.root, &edits, MM_STOCK_FRANKIE);
    iso_fixture_path(path, sizeof(path), doraemon, "pack.json");
    iso_fixture_path(saved, sizeof(saved), fixture.workspace, "saved.json");
    CHECK(!mm_native_file_rename_utf8(path, saved));

    CHECK(mm_managed_edits_toggle_remove(&edits, MM_STOCK_DORAEMON, &files) == MM_MANAGED_EDIT_FAILED);
    CHECK(fixture.errors == 1 && fixture.result == MM_MANAGED_INVALID_JSON);
    CHECK(edits.values[1].generation[0] && mm_managed_edits_has_stage(&edits, MM_STOCK_DORAEMON));
    mm_managed_edits_cancel(&edits, &files);
    CHECK(fixture.errors == 2 && fixture.result == MM_MANAGED_INVALID_JSON);
    CHECK(edits.values[0].remove && mm_managed_edits_has_stage(&edits, MM_STOCK_DORAEMON) &&
          !mm_managed_edits_has_stage(&edits, MM_STOCK_FRANKIE));
    CHECK(mm_native_path_exists_utf8(doraemon, NULL) == 1 && mm_native_path_exists_utf8(frankie, NULL) == 0);
    CHECK(!mm_native_file_rename_utf8(saved, path));
    mm_managed_edits_cancel(&edits, &files);
    CHECK(fixture.errors == 2 && mm_native_path_exists_utf8(doraemon, NULL) == 0);
    CHECK(!mm_managed_edits_is_managed(&edits, MM_STOCK_DORAEMON) &&
          !mm_managed_edits_is_managed(&edits, MM_STOCK_FRANKIE));

    CHECK(mm_managed_edits_install(&edits, MM_STOCK_FRANKIE, stage_edit, &fixture) == MM_MANAGED_EDIT_OK);
    pending = mm_managed_edits_pending_path(&edits, MM_STOCK_FRANKIE);
    CHECK(pending && strlen(pending) < sizeof(path));
    memcpy(path, pending, strlen(pending) + 1);
    mm_managed_edits_dispose(&edits);
    CHECK(!mm_managed_edits_has_stage(&edits, MM_STOCK_FRANKIE) && mm_native_path_exists_utf8(path, NULL) == 1);
    CHECK(mm_native_stage_remove_tree(workspace));
}

static int save(void *context)
{
    Fixture *fixture = context;
    record(fixture, 'S');
    return !fixture->save_fail;
}

static int removed(void *context, MMStockExpansion pack, MMManagedResult result, size_t kept, const char *detail)
{
    Fixture *fixture = context;
    record(fixture, (char)('a' + pack));
    CHECK(result == fixture->removal[pack] && kept == fixture->kept[pack] && !detail);
    return 1;
}

static int project(void *context, MMStockExpansion pack, const MMManagedPreferenceView *row,
                   const MMManagedStartupInspection *inspection)
{
    Fixture *fixture = context;
    const char *expected = fixture->expected_path[pack];
    const char *external = fixture->expected_external[pack];
    const char *path = inspection->managed_path;
    record(fixture, (char)('A' + pack));
    CHECK(row->source_id == fixture->expected_source[pack] && inspection->managed_result == fixture->inspection[pack] &&
          !inspection->managed_detail && inspection->external_result == MM_VFS_OK);
    CHECK(expected ? path && !strcmp(path, expected) && row->generation_length : !path && !row->generation_length);
    CHECK(inspection->external_status == (external ? MM_STOCK_INVALID : MM_STOCK_MISSING));
    CHECK(external ? inspection->external_path && !strcmp(inspection->external_path, external) : !inspection->external_path);
    return pack != fixture->inspect_fail;
}

static const MMStockProduct products[] = {
    {"17", "N3DMMExp", 2, sizeof("N3DMMExp") - 1, 1},
    {" +023", "Localized/Doraemon", 5, sizeof("Localized/Doraemon") - 1, 1},
    {"31", "N3DMM EXPANSION", 2, sizeof("N3DMM EXPANSION") - 1, 1},
    {"83 ", "N3DMMExp", 3, sizeof("N3DMMExp") - 1, 1},
    {"47", "Unrecognized", 2, sizeof("Unrecognized") - 1, 1}};

static void read_product(void *context, size_t index, MMStockProduct *row)
{
    record((Fixture *)context, (char)('0' + index));
    *row = products[index];
}

static void startup_install(EditFixture *fixture, MMStockExpansion pack, char generation[MM_MANAGED_GENERATION_BYTES],
                             char *path, size_t capacity)
{
    const MMStockExpansionDefinition *definition = mm_stock_expansion_definition(pack);
    MMManagedStage *stage = stage_edit(fixture, pack);
    const char *detail;
    char parent[1024];
    CHECK(stage && mm_managed_publish(fixture->root, stage, &detail, pack_io_error, NULL) == MM_MANAGED_OK);
    memcpy(generation, mm_managed_stage_generation(stage), MM_MANAGED_GENERATION_BYTES);
    mm_managed_stage_destroy(stage);
    iso_fixture_path(parent, sizeof(parent), fixture->root, definition->key);
    iso_fixture_path(path, capacity, parent, generation);
}

static void test_startup(void)
{
    const MMStockExpansionDefinition *nick = mm_stock_expansion_definition(MM_STOCK_NICK);
    char nick_generation[MM_MANAGED_GENERATION_BYTES], dora_generation[MM_MANAGED_GENERATION_BYTES];
    char nick_path[1024], dora_path[1024], dora_manifest[1024], backup[1024], changed[1024], unknown[1024];
    char retired[1024], content[1024], dora_external[1024];
    MMManagedPreferenceView saved[MM_STOCK_EXPANSION_COUNT] = {
        {NULL, 0, 1, 1, 3}, {NULL, 0, 1, 1, 4}, {"", 0, 1, 1, 5}};
    const MMManagedPreferenceView initial[MM_STOCK_EXPANSION_COUNT] = {
        {"", 0, 1, 0, 3}, {"", 0, 1, 0, 4}, {"", 0, 1, 0, 5}};
    MMManagedPreferenceView rows[MM_STOCK_EXPANSION_COUNT];
    Fixture fixture = {0};
    EditFixture setup = {0};
    MMManagedStartupServices services = {NULL, pack_io_error, NULL, removed, project, save,
                                         sizeof(products) / sizeof(products[0]), read_product};
    int status;
    MMNativeStage *workspace = mm_native_stage_open(".", "pack-startup-", "store", &status);
    CHECK(workspace && status == MM_NATIVE_STAGE_OK);
    setup.workspace = mm_native_stage_directory(workspace);
    setup.root = mm_native_stage_path(workspace);
    setup.stage_fail = MM_STOCK_UNKNOWN_EXPANSION;
    startup_install(&setup, MM_STOCK_NICK, nick_generation, nick_path, sizeof(nick_path));
    startup_install(&setup, MM_STOCK_DORAEMON, dora_generation, dora_path, sizeof(dora_path));
    iso_fixture_path(content, sizeof(content), setup.workspace, "external");
    iso_fixture_path(dora_external, sizeof(dora_external), content,
                     mm_stock_expansion_definition(MM_STOCK_DORAEMON)->source_title);
    CHECK(mm_native_directory_ensure_utf8(dora_external, NULL) == 1);
    fixture.expected_external[1] = dora_external;
    saved[0].generation = nick_generation;
    saved[0].generation_length = strlen(nick_generation);
    saved[1].generation = dora_generation;
    saved[1].generation_length = strlen(dora_generation);

    iso_fixture_path(changed, sizeof(changed), nick_path, nick->archives[0]);
    write_pack_fixture(changed, "changed archive");
    iso_fixture_path(unknown, sizeof(unknown), nick_path, "keep.txt");
    iso_fixture_sentinel(unknown);
    iso_fixture_path(retired, sizeof(retired), nick_path, nick->archives[nick->archive_count - 1]);
    iso_fixture_path(dora_manifest, sizeof(dora_manifest), dora_path, "pack.json");
    iso_fixture_path(backup, sizeof(backup), setup.workspace, "saved-dora.json");
    CHECK(!mm_native_file_rename_utf8(dora_manifest, backup));
    write_pack_fixture(dora_manifest, "invalid manifest");

    services.context = &fixture;
    fixture.expected_source[0] = 3;
    fixture.expected_source[1] = 4;
    fixture.expected_source[2] = 5;
    fixture.expected_path[1] = dora_path;
    fixture.removal[1] = MM_MANAGED_INVALID_JSON;
    fixture.inspection[1] = MM_MANAGED_INVALID_JSON;
    fixture.kept[0] = 1;
    fixture.inspect_fail = MM_STOCK_UNKNOWN_EXPANSION;
    memcpy(rows, saved, sizeof(rows));

    CHECK(mm_managed_startup(setup.root, content, rows, 0, &services));
    expect(&fixture, "aAbBCS");
    CHECK(!rows[0].enabled && !rows[0].remove && !rows[0].generation_length && !*rows[0].generation);
    CHECK(!rows[1].enabled && rows[1].remove && rows[1].generation == dora_generation);
    CHECK(rows[2].enabled && rows[2].remove && !rows[2].generation_length);
    CHECK(mm_native_path_exists_utf8(changed, NULL) == 1 && mm_native_path_exists_utf8(unknown, NULL) == 1);
    CHECK(mm_native_path_exists_utf8(retired, NULL) == 0);
    CHECK(mm_managed_startup(setup.root, content, rows, 0, &services));
    expect(&fixture, "AbBC");

    CHECK(!mm_native_file_rename_utf8(backup, dora_manifest));
    fixture.removal[1] = MM_MANAGED_OK;
    fixture.inspection[1] = MM_MANAGED_OK;
    rows[1].remove = 0;
    CHECK(mm_managed_startup(setup.root, content, rows, 0, &services));
    expect(&fixture, "ABC");

    rows[1].remove = 1;
    fixture.expected_path[1] = NULL;
    fixture.save_fail = 1;
    CHECK(!mm_managed_startup(setup.root, content, rows, 0, &services));
    expect(&fixture, "AbBCS");
    CHECK(!rows[1].remove && !rows[1].generation_length);
    CHECK(mm_native_path_exists_utf8(dora_path, NULL) == 0);
    fixture.save_fail = 0;
    rows[1] = saved[1];
    CHECK(mm_managed_startup(setup.root, content, rows, 0, &services));
    expect(&fixture, "AbBCS");

    fixture.inspect_fail = MM_STOCK_DORAEMON;
    memcpy(rows, saved, sizeof(rows));
    CHECK(!mm_managed_startup(setup.root, content, rows, 0, &services));
    expect(&fixture, "aAbB");

    fixture.inspect_fail = MM_STOCK_UNKNOWN_EXPANSION;
    memcpy(rows, initial, sizeof(rows));
    fixture.expected_source[0] = 31;
    fixture.expected_source[1] = 23;
    fixture.expected_source[2] = 5;
    CHECK(mm_managed_startup(setup.root, content, rows, 1, &services));
    expect(&fixture, "01234ABCS");
    CHECK(rows[0].source_id == 31 && rows[1].source_id == 23 && rows[2].source_id == 5);
    CHECK(mm_managed_startup(setup.root, content, rows, 0, &services));
    expect(&fixture, "ABC");
    CHECK(mm_native_stage_remove_tree(workspace));
}

int main(void)
{
    test_pack_roots();
    test_generation_paths();
    test_directory_publication();
    test_external_directory();
    test_native_retail_directory();
    test_native_vfs_input();
    test_folder_admission();
    test_pack_inspection_and_retirement();
    test_iso_staging();
    test_commit();
    test_edits();
    test_startup();
    return EXIT_SUCCESS;
}
