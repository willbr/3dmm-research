/* Licensed under the MIT License. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#include <unistd.h>
#endif
#include "mm/native_path.h"
#include "mm/native_stage.h"
#include "mm/native_stdio.h"
#include "mm/vxp_installed.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char first_id[] = "1111111111111111111111111111111111111111111111111111111111111111";
static const char second_id[] = "2222222222222222222222222222222222222222222222222222222222222222";
static const MMVxpInstallation first = {first_id, "First", "Author", "first", "", 1};
static const MMVxpInstallation second = {second_id, "Second", "Author", "second", "", 1};

static MMVxpFiles *fingerprints(const char *stamp, const char *member_filename)
{
    MMVxpFile file = {"", "package.vxp", first_id, "", {33, 1}, 1};
    MMVxpFiles *files = mm_vxp_files_create();
    file.stamp = stamp;
    assert(files && mm_vxp_files_append(files, &file));
    file.name = "stage.3cn";
    file.filename = member_filename;
    file.bytes.high = 0;
    assert(mm_vxp_files_append(files, &file));
    return files;
}

typedef struct Import
{
    MMVxpFiles *files;
    int abort, calls;
} Import;

static int import_legacy(void *context, MMVxpDbImportRow *append, void *writer)
{
    Import *input = context;
    ++input->calls;
    assert(append(writer, &first, input->files));
    return !input->abort;
}

static int count_installation(void *context, const MMVxpInstallation *row, MMVxpFiles *members)
{
    int *count = context;
    assert(mm_vxp_files_count(members) == 1);
    assert(!strcmp(mm_vxp_files_at(members, 0)->name, "stage.3cn"));
    assert(!strcmp(row->hash, *count ? second_id : first_id));
    ++*count;
    mm_vxp_files_close(members);
    return 1;
}

typedef struct PathFailure
{
    MMVxpCatalogPathOperation operation;
    int calls, error;
} PathFailure;

static void catalog_path_error(void *context, MMVxpCatalogPathOperation operation, const char *path, int error)
{
    PathFailure *failure = context;
    assert(path && *path);
    failure->operation = operation;
    failure->error = error;
    ++failure->calls;
}

static void test_catalog_paths(void)
{
    char *root = NULL, *database = NULL, *blocked, *expected, *legacy;
    PathFailure failure = {MM_VXP_CATALOG_PATH_STATUS, 0, 0};
    const MMVxpInstallServices services = {0};
    MMVxpCatalogResult result;
    MMVxpInstalledCatalog *catalog;
    MMNativeStage *stage;
    FILE *json;
    const char *directory;
    int stage_status;
    stage = mm_native_stage_open(".", "vxp-catalog-paths-", "caf\xc3\xa9", &stage_status);
    assert(stage && stage_status == MM_NATIVE_STAGE_OK);
    directory = mm_native_stage_path(stage);
    assert(mm_vxp_installed_catalog_paths_utf8(directory, 0, &root, &database, NULL, NULL) ==
           MM_VXP_CATALOG_PATH_ABSENT && !root && !database && mm_native_path_exists_utf8(directory, NULL) == 0);
    assert(mm_vxp_installed_catalog_paths_utf8(directory, 1, &root, &database, NULL, NULL) ==
           MM_VXP_CATALOG_PATH_READY && mm_native_path_is_directory_utf8(root, NULL) == 1 &&
           mm_native_path_exists_utf8(database, NULL) == 0);
    expected = mm_native_child_path_utf8(root, "catalog.sqlite3");
    assert(expected && !strcmp(database, expected));
    free(root);
    free(database);
    root = database = NULL;

    legacy = mm_native_child_path_utf8(directory, "catalog.json");
    json = legacy ? mm_native_stdio_open_output_utf8(legacy) : NULL;
    assert(json && fputs("[]", json) >= 0 && fclose(json) == 0);
    assert(mm_vxp_installed_catalog_paths_utf8(directory, 0, &root, &database, NULL, NULL) ==
           MM_VXP_CATALOG_PATH_READY && !strcmp(database, expected));
    catalog = mm_vxp_installed_catalog_open(root, database, &services, NULL, NULL, &result);
    assert(catalog && result.status == MM_VXP_INSTALL_OK && mm_native_path_is_regular_utf8(database, NULL) == 1);
    mm_vxp_installed_catalog_close(catalog);
    free(root);
    free(database);
    root = database = NULL;

    blocked = mm_native_child_path_utf8(legacy, "catalogue");
    assert(blocked && mm_vxp_installed_catalog_paths_utf8(blocked, 1, &root, &database, catalog_path_error, &failure) ==
           MM_VXP_CATALOG_PATH_FAILED && !root && !database);
    assert(failure.calls == 1 && failure.operation == MM_VXP_CATALOG_PATH_CREATE && failure.error);
#ifndef _WIN32
    assert(unlink(expected) == 0 && symlink("missing.sqlite3", expected) == 0);
    assert(mm_vxp_installed_catalog_paths_utf8(directory, 0, &root, &database, catalog_path_error, &failure) ==
           MM_VXP_CATALOG_PATH_FAILED && !root && !database);
    assert(failure.calls == 2 && failure.operation == MM_VXP_CATALOG_PATH_SYMLINK && !failure.error);
    assert(unlink(legacy) == 0);
    assert(mm_vxp_installed_catalog_paths_utf8(directory, 0, &root, &database, catalog_path_error, &failure) ==
           MM_VXP_CATALOG_PATH_ABSENT && failure.calls == 2);
#endif
    free(blocked);
    free(expected);
    free(legacy);
    assert(mm_native_stage_remove_tree(stage));
}

static void test_installed_catalog(void)
{
    int status;
    MMNativeStage *directory = mm_native_stage_open(NULL, "vxp-catalog-test-", NULL, &status);
    const MMVxpInstallServices services = {0};
    MMVxpCatalogResult result;
    MMVxpInstalledCatalog *catalog;
    assert(directory && status == MM_NATIVE_STAGE_OK);
    catalog = mm_vxp_installed_catalog_open(mm_native_stage_directory(directory), ":memory:", &services, NULL, NULL,
                                            &result);
    assert(catalog && result.status == MM_VXP_INSTALL_OK);
    assert(!mm_vmm_package_catalog_count(mm_vxp_installed_catalog_entries(catalog)));
    assert(!mm_vxp_installed_catalog_resolve(catalog, first_id, 0, &services, NULL, &result) &&
           result.status == MM_VXP_INSTALL_INVALID_ID);
    mm_vxp_installed_catalog_close(catalog);
    mm_native_stage_close(directory);
}

static int open_lazy_catalog(void *context, const char *root, const char *database, MMVxpInstalledCatalog **opened)
{
    const MMVxpInstallServices services = {0};
    MMVxpCatalogResult result;
    int *calls = context;
    ++*calls;
    *opened = mm_vxp_installed_catalog_open(root, database, &services, NULL, NULL, &result);
    return *opened != NULL;
}

static void test_lazy_catalog(void)
{
    MMVxpLazyCatalog owner = {0};
    MMVxpInstalledCatalog *catalog = NULL, *cached;
    int status, calls = 0;
    MMNativeStage *stage = mm_native_stage_open(".", "vxp-lazy-catalog-", NULL, &status);
    const char *directory;
    char *legacy, *database;
    FILE *file;
    assert(stage && status == MM_NATIVE_STAGE_OK);
    directory = mm_native_stage_directory(stage);
    legacy = mm_native_child_path_utf8(directory, "catalog.json");
    database = mm_native_child_path_utf8(directory, "catalog.sqlite3");
    assert(legacy && database);
    assert(mm_vxp_lazy_catalog_get_utf8(&owner, directory, open_lazy_catalog, NULL, &calls, &catalog) ==
           MM_VXP_CATALOG_PATH_ABSENT && !catalog && !calls);
    file = mm_native_stdio_open_output_utf8(legacy);
    assert(file && fputs("invalid JSON", file) >= 0 && fclose(file) == 0);
    assert(mm_vxp_lazy_catalog_get_utf8(&owner, directory, open_lazy_catalog, NULL, &calls, &catalog) ==
           MM_VXP_CATALOG_PATH_ABSENT && !catalog && !calls && mm_native_path_exists_utf8(database, NULL) == 0);

    mm_vxp_lazy_catalog_close(&owner);
    assert(mm_vxp_lazy_catalog_get_utf8(&owner, directory, open_lazy_catalog, NULL, &calls, &catalog) ==
           MM_VXP_CATALOG_PATH_FAILED && !catalog && calls == 1);
    file = mm_native_stdio_open_output_utf8(legacy);
    assert(file && fputs("[]", file) >= 0 && fclose(file) == 0);
    assert(mm_vxp_lazy_catalog_get_utf8(&owner, directory, open_lazy_catalog, NULL, &calls, &catalog) ==
           MM_VXP_CATALOG_PATH_READY && catalog && calls == 2);
    cached = catalog;
    assert(mm_vxp_lazy_catalog_get_utf8(&owner, directory, open_lazy_catalog, NULL, &calls, &catalog) ==
           MM_VXP_CATALOG_PATH_READY && catalog == cached && calls == 2);
    mm_vxp_lazy_catalog_close(&owner);
    free(database);
    free(legacy);
    assert(mm_native_stage_remove_tree(stage));
}

int main(void)
{
    MMVxpDbError error;
    MMVxpDatabase *db = mm_vxp_db_open(":memory:", &error);
    MMVmmPackageCatalog *snapshot = mm_vmm_package_catalog_create();
    MMVxpFiles *stored;
    MMVxpFiles *changed;
    Import input;
    int count = 0, created, enabled;

    assert(db && snapshot);
    input.files = fingerprints("old", "1.3cn");
    input.calls = 0;
    input.abort = 1;
    assert(!mm_vxp_db_migrate(db, import_legacy, &input));
    assert(mm_vxp_db_read(db, snapshot, count_installation, &count) && !count);
    input.abort = 0;
    assert(mm_vxp_db_migrate(db, import_legacy, &input) && input.calls == 2);
    assert(mm_vxp_db_migrate(db, import_legacy, &input) && input.calls == 2);

    assert(mm_vxp_db_set_enabled(db, first_id, 0));
    assert(mm_vxp_db_install(db, &first, input.files, &created) && !created);
    assert(mm_vxp_db_install(db, &second, input.files, &created) && created);
    assert(mm_vxp_db_repair(db, &first, input.files, &enabled) && !enabled);
    assert(mm_vxp_db_read(db, snapshot, count_installation, &count) && count == 2);
    assert(!mm_vmm_package_catalog_at(snapshot, 0)->enabled && mm_vmm_package_catalog_at(snapshot, 1)->enabled);
    mm_vmm_package_catalog_close(snapshot);

    changed = fingerprints("new", "2.3cn");
    assert(!mm_vxp_db_verified(db, first_id, changed));
    mm_vxp_files_close(changed);
    stored = mm_vxp_db_files(db, first_id);
    assert(stored && mm_vxp_files_at(stored, 0)->bytes.high == 1 && mm_vxp_files_at(stored, 0)->bytes.low == 33);
    assert(!strcmp(mm_vxp_files_at(stored, 0)->stamp, "old"));
    assert(!strcmp(mm_vxp_files_at(stored, 1)->stamp, "old"));
    mm_vxp_files_close(stored);
    changed = fingerprints("new", "1.3cn");
    assert(mm_vxp_db_verified(db, first_id, changed));
    mm_vxp_files_close(changed);
    stored = mm_vxp_db_files(db, first_id);
    assert(stored && !strcmp(mm_vxp_files_at(stored, 0)->stamp, "new"));
    assert(!strcmp(mm_vxp_files_at(stored, 1)->stamp, "new"));
    mm_vxp_files_close(stored);

    mm_vxp_files_close(input.files);
    mm_vxp_db_close(db);
    test_installed_catalog();
    test_catalog_paths();
    test_lazy_catalog();
    puts("VXP catalogue transactions, installed snapshots and fingerprint rollback passed.");
    return 0;
}
