/* Licensed under the MIT License. */
#include "mm/vmm_dependencies.h"
#include "mm/vxp_catalog.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

struct MMVmmPackage
{
    struct Fixture *owner;
    size_t index;
};

typedef struct Fixture
{
    MMVmmPackageCatalog *catalog;
    MMVmmPackageIdentity embedded[4];
    size_t kept_count;
    const char *kept[4], *pending;
    size_t selections[4];
    int available, writable, opened, selected, checked, inspected;
    MMVmmPackage package;
    int released, live, keep_package;
    int reject_selection, reject_keep;
} Fixture;

static int library_available(void *context, size_t index)
{
    Fixture *f = (Fixture *)context;
    assert(index == 1 && !f->live);
    ++f->checked;
    return f->available;
}

static int open_catalog(void *context, const MMVmmPackageCatalog **catalog)
{
    Fixture *f = (Fixture *)context;
    assert(!f->opened && (!f->writable || f->checked));
    f->opened = 1;
    *catalog = f->catalog;
    return 1;
}

static int embedded(void *context, const MMVmmRetainedDependency *row,
                    MMVmmPackage **package, MMVmmPackageIdentity *identity)
{
    Fixture *f = (Fixture *)context;
    const size_t index = row->archive_offset.low == 56 ? 0 : 2;
    assert(!row->archive_offset.high && (row->archive_offset.low == 56 || row->archive_offset.low == 61));
    assert(f->opened && !f->live);
    ++f->inspected;
    f->live = 1;
    f->package.owner = f;
    f->package.index = index;
    *package = &f->package;
    *identity = f->embedded[index];
    return 1;
}

static void close_package(MMVmmPackage *package)
{
    Fixture *f = package->owner;
    assert(package == &f->package && f->live);
    f->live = 0;
    ++f->released;
}

static int select_package(void *context, size_t index, const char *id, MMVmmPackage *package, const char **name)
{
    Fixture *f = (Fixture *)context;
    const size_t slot = id ? mm_vmm_package_catalog_find(f->catalog, id) : MM_VMM_NO_CATALOG_ENTRY;
    assert(!!package == f->live);
    if (package)
        assert(package == &f->package && package->index == index);
    else
        assert(id);
    f->keep_package = !!package;
    f->selections[f->selected++] = slot;
    if (f->reject_selection && index == 2)
        return 0;
    if (slot == MM_VMM_NO_CATALOG_ENTRY)
    {
        f->pending = f->embedded[index].name;
        if (f->writable)
        {
            MMVmmPackageCatalog *fresh = mm_vmm_package_catalog_create();
            MMVmmCatalogEntry row = {0};
            size_t i;
            assert(fresh);
            for (i = 0; i < mm_vmm_package_catalog_count(f->catalog); ++i)
                assert(mm_vmm_package_catalog_append(fresh, mm_vmm_package_catalog_at(f->catalog, i)));
            row.id = "imported";
            row.name = f->embedded[index].name;
            row.short_name = f->embedded[index].short_name;
            row.enabled = 1;
            assert(mm_vmm_package_catalog_append(fresh, &row));
            mm_vmm_package_catalog_replace(f->catalog, fresh);
        }
    }
    else f->pending = mm_vmm_package_catalog_at(f->catalog, slot)->name;
    *name = f->pending;
    return 1;
}

static const char *kept_name(void *context, size_t index)
{
    return ((Fixture *)context)->kept[index];
}

static int keep(void *context)
{
    Fixture *f = (Fixture *)context;
    assert(f->keep_package == f->live);
    if (f->reject_keep && f->kept_count == 1)
        return 0;
    f->kept[f->kept_count++] = f->pending;
    return 1;
}

static const Fixture initial = {
    NULL,
    {{"stage", "FIRST"}, {NULL, NULL}, {"STAGE", "Second"}, {NULL, NULL}},
    0, {NULL}, NULL, {0}, 1, 0, 0, 0, 0, 0,
    {NULL, 0}, 0, 0, 0, 0, 0
};

static MMVmmPackageCatalog *installed_catalog(int stage)
{
    MMVmmPackageCatalog *catalog = mm_vmm_package_catalog_create();
    char display[] = "Stage";
    MMVmmCatalogEntry saved = {NULL, NULL, "First", 0};
    const MMVmmCatalogEntry other = {"other-id", "Other", "Old", 1};
    assert(catalog);
    if (stage)
    {
        saved.id = "stage-id";
        saved.name = display;
        assert(mm_vmm_package_catalog_append(catalog, &saved));
        display[0] = 'x';
        assert(mm_vmm_package_catalog_match(catalog, "STAGE", "first") == mm_vmm_package_catalog_at(catalog, 0));
        assert(mm_vmm_package_catalog_find(catalog, "STAGE-ID") == MM_VMM_NO_CATALOG_ENTRY);
    }
    assert(mm_vmm_package_catalog_append(catalog, &other));
    return catalog;
}

typedef struct SaveFixture
{
    size_t inspected, fail_slot;
} SaveFixture;
static int inspect_storyboard(void *context, size_t slot, int *storyboard)
{
    SaveFixture *f = (SaveFixture *)context;
    assert(slot >= 2); /* The first two entries are external libraries. */
    ++f->inspected;
    if (slot == f->fail_slot) return 0;
    *storyboard = slot == 2 || slot == 4;
    return 1;
}

static MMVmmDependencyList *test_available_stock(void)
{
    static const MMI32 sources[] = {17, 23, -2147483647L - 1L};
    static const MMI32 shared[] = {0, 0, 2147483647L};
    MMVmmDependencyList *libraries = mm_vmm_dependency_list_create(NULL);
    MMVmmStockLibraries stock;
    assert(libraries);
    assert(mm_vmm_stock_library_available(0, MM_VMM_BASE_LIBRARY));
    assert(!mm_vmm_stock_library_available(0, MM_VMM_UNKNOWN_LIBRARY));
    assert(!mm_vmm_stock_product_libraries(sources, "017", 3));
    assert(!mm_vmm_stock_product_libraries(sources, "+23", 3));
    assert(!mm_vmm_stock_product_libraries(sources, "23 ", 3));
    assert(!mm_vmm_stock_product_libraries(sources, "23\0", 3));
    stock = mm_vmm_stock_product_libraries(shared, "0", 1);
    assert(mm_vmm_stock_library_available(stock, MM_VMM_NICKELODEON));
    assert(mm_vmm_stock_library_available(stock, MM_VMM_DORAEMON));
    assert(!mm_vmm_stock_library_available(stock, MM_VMM_EXPANSION_PACK));
    stock = mm_vmm_stock_product_libraries(shared, "2147483647", 10);
    assert(mm_vmm_stock_library_available(stock, MM_VMM_EXPANSION_PACK));

    stock = mm_vmm_stock_product_libraries(sources, "-2147483648", 11);
    stock |= mm_vmm_stock_product_libraries(sources, "17", 2);
    assert(!mm_vmm_stock_library_available(stock, MM_VMM_DORAEMON));
    assert(mm_vmm_append_available_stock(libraries, stock) == MM_VMM_DEPENDENCIES_OK);
    assert(mm_vmm_dependency_list_count(libraries) == 2 &&
           !strcmp(mm_vmm_dependency_list_at(libraries, 0)->name, "Nickelodeon") &&
           !strcmp(mm_vmm_dependency_list_at(libraries, 1)->name, "3DMM Expansion Pack"));
    return libraries;
}

static void test_save(void)
{
    static const MMVmmEntry rows[] = {
        {"Doraemon", 8, 0, {0, 0}}, {"3DMM", 4, 0, {0, 0}},
        {"New", 3, 1, {0, 0}}, {"dOrAeMoN", 8, 1, {0, 0}},
        {"new", 3, 1, {0, 0}}, {"A package", 9, 1, {0, 0}}
    };
    size_t slots[7], selected;
    SaveFixture f = {0, 6};
    assert(mm_vmm_library_id("3dmm") == MM_VMM_BASE_LIBRARY);
    assert(mm_vmm_library_id("NiCkElOdEoN") == MM_VMM_NICKELODEON);
    assert(mm_vmm_library_id("Missing") == MM_VMM_UNKNOWN_LIBRARY);
    assert(!strcmp(mm_vmm_library_name(MM_VMM_EXPANSION_PACK), "3DMM Expansion Pack"));
    assert(mm_vmm_save_active_dependencies(NULL, 0, slots, &selected) == MM_VMM_DEPENDENCIES_OK);
    assert(selected == 1 && slots[0] == MM_VMM_SAVE_BASE);
    assert(mm_vmm_save_active_dependencies(rows, 6, slots, &selected) == MM_VMM_DEPENDENCIES_OK);
    assert(selected == 4 && slots[0] == MM_VMM_SAVE_BASE && slots[1] == 0 && slots[2] == 2 && slots[3] == 5);
    assert(mm_vmm_save_storyboard_dependencies(rows, 6, inspect_storyboard, &f, slots, &selected) ==
           MM_VMM_DEPENDENCIES_OK);
    assert(f.inspected == 4 && selected == 5 && slots[0] == 0 && slots[1] == 1 && slots[2] == 3 &&
           slots[3] == 5 && slots[4] == MM_VMM_SAVE_STORYBOARD);
    f.fail_slot = 3;
    f.inspected = 0;
    assert(mm_vmm_save_storyboard_dependencies(rows, 6, inspect_storyboard, &f, slots, &selected) == MM_VMM_DEPENDENCY_IO);
    assert(f.inspected == 2 && selected == 5);
}

static void release_range(void *archive)
{
    ++*(int *)archive;
}

static void test_retained(void)
{
    MMVmmDependencyList *list = mm_vmm_dependency_list_create(release_range);
    char name[] = "MixedCase";
    int first_released = 0, second_released = 0;
    MMVmmRetainedDependency row = {0};
    const MMVmmRetainedDependency *saved;
    assert(list && mm_vmm_dependency_list_add_library(list, "3dmm"));
    row.name = name;
    row.name_length = strlen(name);
    row.archive_offset.low = 31;
    row.archive_offset.high = 1;
    row.archive_length.low = 77;
    row.archive = &first_released;
    assert(mm_vmm_dependency_list_append(list, &row));
    name[0] = 'm';
    row.archive_offset.low = 108;
    row.archive = &second_released;
    assert(mm_vmm_dependency_list_append(list, &row));
    memset(name, 0, sizeof(name));
    assert(mm_vmm_dependency_list_count(list) == 3 && mm_vmm_dependency_list_has_embedded(list));
    saved = mm_vmm_dependency_list_at(list, 1);
    assert(saved && !strcmp(saved->name, "MixedCase") && saved->name_length == 9 &&
           saved->archive_offset.low == 31 && saved->archive_offset.high == 1 &&
           saved->archive_length.low == 77 && saved->archive == &first_released);
    saved = mm_vmm_dependency_list_at(list, 2);
    assert(saved && !strcmp(saved->name, "mixedCase") && saved->archive_offset.low == 108 &&
           saved->archive == &second_released);
    mm_vmm_dependency_list_truncate(list, 2);
    assert(!first_released && second_released == 1 && !mm_vmm_dependency_list_at(list, 2));
    mm_vmm_dependency_list_truncate(list, 1);
    assert(first_released == 1 && !mm_vmm_dependency_list_has_embedded(list));
    assert(!strcmp(mm_vmm_dependency_list_at(list, 0)->name, "3dmm"));
    mm_vmm_dependency_list_close(list);
    assert(first_released == 1 && second_released == 1);
}

typedef struct BundleFixture
{
    size_t reads, retained, fail;
    int released[3];
} BundleFixture;

static const unsigned char bundle_bytes[] =
    "v3dmm\1\4\0\0\0"
    "\1\0\0\0\5\0Stage"
    "\0\0\0\0\5\0Stock"
    "\1\0\0\0\5\0sTAGE"
    "\1\0\0\0\5\0Other"
    "\xf0\x0b" "1\xfe\xeb"
    "\xf0\x0b" "2\xfe\xeb"
    "\xf0\x0b" "3\xfe\xeb"
    "CHN2";

static int read_bundle(void *context, MMWide offset, void *bytes, size_t count)
{
    BundleFixture *f = context;
    assert(!offset.high && offset.low <= sizeof(bundle_bytes) - 1 &&
           count <= sizeof(bundle_bytes) - 1 - offset.low);
    ++f->reads;
    memcpy(bytes, bundle_bytes + offset.low, count);
    return 1;
}

static MMVmmResult retain_bundle_range(void *context, MMWide offset, MMWide length, void **archive)
{
    BundleFixture *f = context;
    const size_t slot = f->retained++;
    assert(f->reads == 17 && slot < 3);
    assert(!offset.high && offset.low == 56 + 5 * slot && !length.high && length.low == 1);
    if (slot == f->fail)
        return MM_VMM_READ_FAILED;
    *archive = &f->released[slot];
    return MM_VMM_OK;
}

static void test_bundle_open(const MMVmmReader *reader, const MMVmmInputArchives *archives)
{
    BundleFixture *f = archives->context;
    MMVmmReader truncated = *reader;
    MMVmmRetainedBundle result = {0};
    truncated.length.low -= 1;
    result.movie_length.low = 77;
    assert(mm_vmm_read_dependencies(&truncated, 4, 1, archives, &result) == MM_VMM_SHORT_READ);
    assert(!result.dependencies && result.movie_length.low == 77 && !f->retained);
    f->reads = 0;
    f->fail = 1;
    assert(mm_vmm_read_dependencies(reader, 4, 1, archives, &result) == MM_VMM_READ_FAILED);
    assert(!result.dependencies && result.movie_length.low == 77 && f->retained == 2 &&
           f->released[0] == 1 && f->released[1] == 0 && f->released[2] == 0);
}

static const char file_hash[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
static const char wrong_hash[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

typedef struct VxpFileFixture
{
    const char *stamp;
    unsigned hashes;
    int corrupt_member, touch_member;
} VxpFileFixture;

static int observe_vxp_file(void *context, const MMVxpFile *file, MMVxpFileObservation *observation)
{
    VxpFileFixture *f = context;
    assert(!strcmp(file->filename, *file->name ? "2.3cn" : "package.vxp"));
    observation->bytes = file->bytes;
    observation->stamp = f->stamp;
    return 1;
}

static int digest_vxp_file(void *context, const MMVxpFile *file, char *output)
{
    VxpFileFixture *f = context;
    ++f->hashes;
    if (f->touch_member && *file->name)
        f->stamp = "after hash";
    memcpy(output, f->corrupt_member && *file->name ? wrong_hash : file_hash, MM_SHA256_TEXT_BYTES);
    return 1;
}

static void test_vxp_files(void)
{
    VxpFileFixture f = {"10", 0, 0, 0};
    MMVxpFileServices services = {NULL, observe_vxp_file, digest_vxp_file};
    MMVxpFile row = {"stage.3cn", "2.3cn", file_hash, "10", {12, 0}, 1};
    MMVxpFiles *files = mm_vxp_files_create();
    int changed;
    services.context = &f;
    assert(files && mm_vxp_files_append(files, &row));
    row.name = "";
    row.filename = "package.vxp";
    row.bytes.low = 48;
    assert(mm_vxp_files_append(files, &row));
    mm_vxp_files_sort(files);
    assert(mm_vxp_files_count(files) == 2 && mm_vxp_files_member_count(files) == 1);
    assert(!*mm_vxp_files_at(files, 0)->name);
    assert(mm_vxp_files_find(files, "stage.3cn") == mm_vxp_files_at(files, 1));
    assert(mm_vxp_files_verify(files, 0, &services, &changed) == MM_VXP_FILES_OK && !changed && !f.hashes);
    assert(mm_vxp_files_verify(files, 1, &services, &changed) == MM_VXP_FILES_OK && changed && f.hashes == 2);

    f.stamp = "11";
    f.corrupt_member = 1;
    changed = -1;
    assert(mm_vxp_files_verify(files, 0, &services, &changed) == MM_VXP_FILES_HASH_CHANGED && changed == -1);
    assert(f.hashes == 4 && !strcmp(mm_vxp_files_at(files, 0)->stamp, "10"));
    f.corrupt_member = 0;
    f.touch_member = 1;
    assert(mm_vxp_files_verify(files, 0, &services, &changed) == MM_VXP_FILES_UNSTABLE && changed == -1);
    assert(!strcmp(mm_vxp_files_at(files, 0)->stamp, "10") && !strcmp(mm_vxp_files_at(files, 1)->stamp, "10"));

    f.stamp = "12";
    f.touch_member = 0;
    assert(mm_vxp_files_verify(files, 0, &services, &changed) == MM_VXP_FILES_OK && changed);
    assert(!strcmp(mm_vxp_files_at(files, 0)->stamp, "12") && !strcmp(mm_vxp_files_at(files, 1)->stamp, "12"));
    mm_vxp_files_close(files);
}

int main(void)
{
    Fixture f;
    BundleFixture input = {0};
    MMVmmReader reader = {NULL, {sizeof(bundle_bytes) - 1, 0}, read_bundle};
    MMVmmInputArchives archives = {NULL, retain_bundle_range, release_range};
    MMVmmRetainedBundle bundle = {0};
    MMVmmDependencyList *libraries = test_available_stock();
    MMVmmPackageCatalog *catalog = installed_catalog(1);
    size_t failed;
    MMVmmDependencyServices io = {NULL, library_available, open_catalog, select_package, kept_name, keep};
    MMVmmDependencyPackages packages = {NULL, embedded, close_package};
    reader.context = archives.context = &input;
    test_bundle_open(&reader, &archives);
    memset(&input, 0, sizeof(input));
    input.fail = 3;
    assert(mm_vmm_read_dependencies(&reader, 4, 0, &archives, &bundle) == MM_VMM_OK);
    assert(mm_vmm_dependency_list_count(bundle.dependencies) == 4 && input.retained == 3 &&
           bundle.movie_offset.low == 69 && bundle.movie_length.low == 4 &&
           !bundle.movie_offset.high && !bundle.movie_length.high);
    assert(!strcmp(mm_vmm_dependency_list_at(bundle.dependencies, 2)->name, "sTAGE") &&
           !mm_vmm_dependency_list_at(bundle.dependencies, 1)->archive);
    io.context = packages.context = &f;
    f = initial;
    f.catalog = catalog;
    assert(mm_vmm_resolve_dependencies(bundle.dependencies, MM_VMM_PRIVATE_CONTENT, &io, &packages, NULL, &failed) ==
           MM_VMM_DEPENDENCIES_OK);
    assert(failed == 4 && f.checked == 1 && f.inspected == 2 && mm_vmm_dependency_list_count(libraries) == 2);
    assert(f.released == 2 && !f.live);
    assert(f.kept_count == 3 && f.selections[0] == 0 && f.selections[1] == MM_VMM_NO_CATALOG_ENTRY && f.selections[2] == 1);
    assert(!strcmp(f.kept[0], "Stage") && !strcmp(f.kept[1], "STAGE") && !strcmp(f.kept[2], "Other"));

    f = initial;
    f.catalog = catalog;
    f.writable = 1;
    f.available = 0;
    assert(mm_vmm_resolve_dependencies(bundle.dependencies, MM_VMM_WRITABLE_CATALOG, &io, &packages, libraries, &failed) ==
           MM_VMM_LIBRARY_MISSING);
    assert(failed == 1 && !f.opened && !f.selected && !f.inspected && mm_vmm_dependency_list_count(libraries) == 2);

    f = initial;
    f.catalog = catalog;
    f.writable = 1;
    mm_vmm_package_catalog_replace(catalog, installed_catalog(0));
    assert(mm_vmm_resolve_dependencies(bundle.dependencies, MM_VMM_WRITABLE_CATALOG, &io, &packages, libraries, &failed) ==
           MM_VMM_DEPENDENCIES_OK);
    assert(f.inspected == 1 && f.checked == 1 && f.selected == 3 && mm_vmm_dependency_list_count(libraries) == 3);
    assert(f.released == 1 && !f.live);
    assert(!strcmp(mm_vmm_dependency_list_at(libraries, 2)->name, "Stock") &&
           !mm_vmm_dependency_list_at(libraries, 2)->archive_length.low);
    assert(f.kept_count == 2 && f.selections[0] == MM_VMM_NO_CATALOG_ENTRY && f.selections[1] == 1 && f.selections[2] == 0);
    assert(!strcmp(f.kept[0], "stage") && !strcmp(f.kept[1], "Other"));

    f = initial;
    f.catalog = catalog;
    mm_vmm_package_catalog_replace(catalog, installed_catalog(1));
    f.embedded[2].name = "Wrong package";
    assert(mm_vmm_resolve_dependencies(bundle.dependencies, MM_VMM_PRIVATE_CONTENT, &io, &packages, libraries, &failed) ==
           MM_VMM_PACKAGE_NAME_MISMATCH);
    assert(failed == 2 && f.selected == 1 && f.inspected == 2 && mm_vmm_dependency_list_count(libraries) == 3);
    assert(f.released == 2 && !f.live);

    f = initial;
    f.catalog = catalog;
    f.reject_selection = 1;
    assert(mm_vmm_resolve_dependencies(bundle.dependencies, MM_VMM_PRIVATE_CONTENT, &io, &packages, libraries, &failed) ==
           MM_VMM_DEPENDENCY_IO);
    assert(failed == 2 && f.selected == 2 && f.kept_count == 1 && f.released == 2 && !f.live);
    assert(mm_vmm_dependency_list_count(libraries) == 3);

    f = initial;
    f.catalog = catalog;
    f.reject_keep = 1;
    assert(mm_vmm_resolve_dependencies(bundle.dependencies, MM_VMM_PRIVATE_CONTENT, &io, &packages, libraries, &failed) ==
           MM_VMM_DEPENDENCY_IO);
    assert(failed == 2 && f.selected == 2 && f.kept_count == 1 && f.released == 2 && !f.live);
    assert(mm_vmm_dependency_list_count(libraries) == 3);
    mm_vmm_package_catalog_close(catalog);
    mm_vmm_dependency_list_close(libraries);
    mm_vmm_dependency_list_close(bundle.dependencies);
    assert(input.released[0] == 1 && input.released[1] == 1 && input.released[2] == 1);
    test_save();
    test_retained();
    test_vxp_files();
    puts("VMM dependency resolution, retained ranges, save order and generated storyboard replacement passed.");
    return 0;
}
