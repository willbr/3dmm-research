/* Licensed under the MIT License. */
#include "mm/native_stage.h"
#include "mm/vxp_installed.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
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
    puts("VXP catalogue transactions, installed snapshots and fingerprint rollback passed.");
    return 0;
}
