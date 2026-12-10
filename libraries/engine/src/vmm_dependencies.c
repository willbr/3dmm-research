/* Licensed under the MIT License. */
#include "mm/vmm_dependencies.h"
#include "mm/collections.h"
#include "mm/vxp_package.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct MMVmmDependencyList
{
    MMCollectionStorage storage;
    MMU32 count;
    void (*release_archive)(void *);
};

struct MMVmmPackageCatalog
{
    MMVmmCatalogEntry *rows;
    size_t count, capacity;
};

MMVmmPackageCatalog *mm_vmm_package_catalog_create(void)
{
    return calloc(1, sizeof(MMVmmPackageCatalog));
}

void mm_vmm_package_catalog_close(MMVmmPackageCatalog *catalog)
{
    if (catalog)
    {
        size_t i;
        for (i = 0; i < catalog->count; ++i)
            free((void *)catalog->rows[i].id);
        free(catalog->rows);
        free(catalog);
    }
}

int mm_vmm_package_catalog_append(MMVmmPackageCatalog *catalog, const MMVmmCatalogEntry *entry)
{
    const MMVmmCatalogEntry source = *entry;
    const size_t id = strlen(source.id) + 1, name = strlen(source.name) + 1, short_name = strlen(source.short_name) + 1;
    MMVmmCatalogEntry *row;
    char *text;
    if (name > (size_t)-1 - id || short_name > (size_t)-1 - id - name)
        return 0;
    if (catalog->count == catalog->capacity)
    {
        const size_t limit = (size_t)-1 / sizeof(*row);
        const size_t capacity = catalog->capacity ? catalog->capacity * 2 : 8;
        if (catalog->capacity > limit / 2 || !(row = realloc(catalog->rows, capacity * sizeof(*row))))
            return 0;
        catalog->rows = row;
        catalog->capacity = capacity;
    }
    text = malloc(id + name + short_name);
    if (!text)
        return 0;
    row = catalog->rows + catalog->count++;
    row->id = text;
    row->name = text + id;
    row->short_name = text + id + name;
    row->enabled = source.enabled;
    memcpy(text, source.id, id);
    memcpy(text + id, source.name, name);
    memcpy(text + id + name, source.short_name, short_name);
    return 1;
}

void mm_vmm_package_catalog_replace(MMVmmPackageCatalog *catalog, MMVmmPackageCatalog *prepared)
{
    const MMVmmPackageCatalog previous = *catalog;
    *catalog = *prepared;
    *prepared = previous;
    mm_vmm_package_catalog_close(prepared);
}

size_t mm_vmm_package_catalog_count(const MMVmmPackageCatalog *catalog)
{
    return catalog ? catalog->count : 0;
}

const MMVmmCatalogEntry *mm_vmm_package_catalog_at(const MMVmmPackageCatalog *catalog, size_t slot)
{
    return slot < mm_vmm_package_catalog_count(catalog) ? catalog->rows + slot : NULL;
}

size_t mm_vmm_package_catalog_find(const MMVmmPackageCatalog *catalog, const char *id)
{
    size_t slot;
    const size_t count = mm_vmm_package_catalog_count(catalog);
    for (slot = 0; slot < count; ++slot)
        if (!strcmp(id, catalog->rows[slot].id))
            return slot;
    return MM_VMM_NO_CATALOG_ENTRY;
}

const MMVmmCatalogEntry *mm_vmm_package_catalog_match(const MMVmmPackageCatalog *catalog, const char *name,
                                                     const char *short_name)
{
    size_t slot;
    const size_t count = mm_vmm_package_catalog_count(catalog);
    for (slot = 0; slot < count; ++slot)
    {
        const MMVmmCatalogEntry *row = catalog->rows + slot;
        if (!mm_vxp_compare_names(name, row->name) && (!short_name || !mm_vxp_compare_names(short_name, row->short_name)))
            return row;
    }
    return NULL;
}

MMVmmDependencyList *mm_vmm_dependency_list_create(void (*release_archive)(void *))
{
    MMVmmDependencyList *list = calloc(1, sizeof(*list));
    if (!list)
        return NULL;
    if (mm_storage_init(&list->storage, NULL) != MM_STORAGE_OK)
    {
        free(list);
        return NULL;
    }
    list->release_archive = release_archive;
    return list;
}

void mm_vmm_dependency_list_truncate(MMVmmDependencyList *list, size_t count)
{
    MMVmmRetainedDependency *rows = (MMVmmRetainedDependency *)list->storage.buffers[0].data;
    while (list->count > count)
    {
        MMVmmRetainedDependency *row = rows + --list->count;
        if (row->archive)
            list->release_archive(row->archive);
        free((void *)row->name);
    }
}

void mm_vmm_dependency_list_close(MMVmmDependencyList *list)
{
    if (list)
    {
        mm_vmm_dependency_list_truncate(list, 0);
        mm_storage_dispose(&list->storage);
        free(list);
    }
}

static int append_row(MMVmmDependencyList *list, const MMVmmRetainedDependency *row)
{
    MMArray records = {0};
    records.storage = &list->storage;
    records.width = sizeof(*row);
    records.count = list->count;
    records.free_count = -1;
    if (mm_array_add(&records, row, NULL) != MM_STORAGE_OK)
        return 0;
    list->count = records.count;
    return 1;
}

int mm_vmm_dependency_list_append(MMVmmDependencyList *list, const MMVmmRetainedDependency *source)
{
    MMVmmRetainedDependency row = *source;
    char *name;
    if (!row.name || row.name_length == (size_t)-1 || (row.archive && !list->release_archive))
        return 0;
    if (!row.archive && (row.archive_length.low || row.archive_length.high))
        return 0;
    name = malloc(row.name_length + 1);
    if (!name)
        return 0;
    memcpy(name, row.name, row.name_length);
    name[row.name_length] = 0;
    row.name = name;
    if (!append_row(list, &row))
    {
        free(name);
        return 0;
    }
    return 1;
}

int mm_vmm_dependency_list_add_library(MMVmmDependencyList *list, const char *name)
{
    return mm_vmm_dependency_list_add_library_counted(list, name, strlen(name));
}

int mm_vmm_dependency_list_add_library_counted(MMVmmDependencyList *list, const char *name, size_t length)
{
    MMVmmRetainedDependency row = {0};
    row.name = name;
    row.name_length = length;
    return mm_vmm_dependency_list_append(list, &row);
}

size_t mm_vmm_dependency_list_count(const MMVmmDependencyList *list)
{
    return list->count;
}

const MMVmmRetainedDependency *mm_vmm_dependency_list_at(const MMVmmDependencyList *list, size_t index)
{
    const MMVmmRetainedDependency *rows = (const MMVmmRetainedDependency *)list->storage.buffers[0].data;
    return index < list->count ? rows + index : NULL;
}

static int has_archive(const MMVmmRetainedDependency *row)
{
    return row->archive_length.low || row->archive_length.high;
}

int mm_vmm_dependency_list_has_embedded(const MMVmmDependencyList *list)
{
    const MMVmmRetainedDependency *rows = (const MMVmmRetainedDependency *)list->storage.buffers[0].data;
    MMU32 i;
    for (i = 0; i < list->count; ++i)
        if (has_archive(rows + i))
            return 1;
    return 0;
}

MMVmmResult mm_vmm_read_dependencies(const MMVmmReader *reader, MMU32 max_entries, int required,
                                    const MMVmmInputArchives *archives, MMVmmRetainedBundle *result)
{
    MMVmmDirectory directory = {0};
    MMVmmDependencyList *list;
    size_t i;
    MMVmmResult status = required ? mm_vmm_read(reader, max_entries, &directory)
                                  : mm_vmm_read_input(reader, max_entries, &directory);
    if (status != MM_VMM_OK)
        return status;
    list = mm_vmm_dependency_list_create(archives->release);
    if (!list)
        status = MM_VMM_NO_MEMORY;
    for (i = 0; status == MM_VMM_OK && i < directory.count; ++i)
    {
        MMVmmEntry *entry = directory.entries + i;
        MMVmmRetainedDependency row = {0};
        row.name = entry->name;
        row.name_length = entry->name_length;
        row.archive_offset = entry->archive_offset;
        row.archive_length.low = entry->archive_length;
        if (has_archive(&row))
            status = archives->retain(archives->context, row.archive_offset, row.archive_length, &row.archive);
        if (status != MM_VMM_OK)
            break;
        if (!append_row(list, &row))
        {
            if (row.archive)
                archives->release(row.archive);
            status = MM_VMM_NO_MEMORY;
            break;
        }
        entry->name = NULL;
    }
    if (status == MM_VMM_OK)
    {
        result->dependencies = list;
        result->movie_offset = directory.movie_offset;
        result->movie_length = directory.movie_length;
    }
    else
        mm_vmm_dependency_list_close(list);
    mm_vmm_dispose(&directory);
    return status;
}

typedef struct NamedSlot
{
    const char *name;
    size_t length, index;
} NamedSlot;

static int compare_names(const NamedSlot *a, const NamedSlot *b)
{
    int order = mm_vxp_compare_names(a->name, b->name);
    if (order) return order;
    return (a->length > b->length) - (a->length < b->length);
}

static int order_names(const void *a, const void *b)
{
    const NamedSlot *left = (const NamedSlot *)a;
    const NamedSlot *right = (const NamedSlot *)b;
    int order = compare_names(left, right);
    if (order) return order;
    return (left->index > right->index) - (left->index < right->index);
}

static unsigned char *repeated_names(const MMVmmRetainedDependency *entries, size_t count)
{
    unsigned char *repeated;
    NamedSlot *names;
    size_t i, next = 0;
    if (count > (size_t)-1 / sizeof(*names)) return NULL;
    repeated = (unsigned char *)calloc(count, 1);
    names = (NamedSlot *)malloc(count * sizeof(*names));
    if (!repeated || !names) { free(repeated); free(names); return NULL; }
    for (i = 0; i < count; ++i)
        if (has_archive(entries + i))
        {
            names[next].name = entries[i].name;
            names[next].length = entries[i].name_length;
            names[next++].index = i;
        }
    qsort(names, next, sizeof(*names), order_names);
    for (i = 1; i < next; ++i)
        if (!compare_names(names + i - 1, names + i))
            repeated[names[i - 1].index] = repeated[names[i].index] = 1;
    free(names);
    return repeated;
}

static int seen_name(const MMVmmDependencyServices *services, const char *name, size_t kept)
{
    size_t i;
    for (i = 0; i < kept; ++i)
        if (!mm_vxp_compare_names(name, services->kept_name(services->context, i))) return 1;
    return 0;
}

static MMVmmDependencyResult resolve_package(const MMVmmDependencyServices *services,
    const MMVmmDependencyPackages *packages, const MMVmmPackageCatalog *catalog,
    const MMVmmRetainedDependency *row, size_t index, int repeated, int writable, size_t *kept)
{
    void *context = services->context;
    MMVmmPackage *package = NULL;
    MMVmmPackageIdentity identity;
    const MMVmmCatalogEntry *installed = repeated ? NULL : mm_vmm_package_catalog_match(catalog, row->name, NULL);
    const char *resolved_name;
    MMVmmDependencyResult status = MM_VMM_DEPENDENCIES_OK;
    if (!installed)
    {
        if (!packages->open(packages->context, row, &package, &identity))
            return MM_VMM_DEPENDENCY_IO;
        if (mm_vxp_compare_names(row->name, identity.name))
        {
            status = MM_VMM_PACKAGE_NAME_MISMATCH;
            goto finish;
        }
        if (repeated)
            installed = mm_vmm_package_catalog_match(catalog, row->name, identity.short_name);
    }
    if (!services->select(context, index, installed ? installed->id : NULL, package, &resolved_name))
        status = MM_VMM_DEPENDENCY_IO;
    else if (!writable || !seen_name(services, resolved_name, *kept))
    {
        if (services->keep(context))
            ++*kept;
        else
            status = MM_VMM_DEPENDENCY_IO;
    }
finish:
    if (package)
        packages->close(package);
    return status;
}

MMVmmDependencyResult mm_vmm_resolve_dependencies(const MMVmmDependencyList *list, MMVmmCatalogMode mode,
    const MMVmmDependencyServices *services, const MMVmmDependencyPackages *packages,
    MMVmmDependencyList *external, size_t *failed)
{
    const MMVmmRetainedDependency *entries = (const MMVmmRetainedDependency *)list->storage.buffers[0].data;
    const size_t count = list->count;
    const size_t before = external ? external->count : 0;
    const MMVmmPackageCatalog *catalog = NULL;
    void *context = services->context;
    unsigned char *repeated = NULL;
    size_t i, kept = 0;
    int catalog_open = 0, writable = mode == MM_VMM_WRITABLE_CATALOG;
    MMVmmDependencyResult status = MM_VMM_DEPENDENCIES_OK;
    *failed = count;
    if (external == list)
        return MM_VMM_DEPENDENCY_IO;
    if (writable)
    {
        for (i = 0; i < count; ++i)
            if (!has_archive(entries + i) && !services->library_available(context, i))
            {
                *failed = i;
                return MM_VMM_LIBRARY_MISSING;
            }
    }
    else if (count)
    {
        repeated = repeated_names(entries, count);
        if (!repeated) return MM_VMM_DEPENDENCIES_MEMORY;
    }

    for (i = 0; i < count; ++i)
    {
        if (!has_archive(entries + i))
        {
            if (!writable && !services->library_available(context, i)) { status = MM_VMM_LIBRARY_MISSING; break; }
            if (external && !mm_vmm_dependency_list_add_library_counted(external, entries[i].name, entries[i].name_length))
            {
                status = MM_VMM_DEPENDENCIES_MEMORY;
                break;
            }
            continue;
        }
        if (!catalog_open)
        {
            if (!services->open_catalog(context, &catalog)) { status = MM_VMM_DEPENDENCY_IO; break; }
            catalog_open = 1;
        }
        status = resolve_package(services, packages, catalog, entries + i, i, repeated && repeated[i], writable, &kept);
        if (status != MM_VMM_DEPENDENCIES_OK) break;
    }
    free(repeated);
    if (external && status != MM_VMM_DEPENDENCIES_OK)
        mm_vmm_dependency_list_truncate(external, before);
    *failed = i;
    return status;
}

static const char *const library_names[] = {"3dmm", "Nickelodeon", "Doraemon", "3DMM Expansion Pack"};

const char *mm_vmm_library_name(MMVmmLibrary library)
{
    return library >= MM_VMM_BASE_LIBRARY && library < MM_VMM_LIBRARY_COUNT ? library_names[library] : NULL;
}

MMVmmLibrary mm_vmm_library_id(const char *name)
{
    int i;
    for (i = 0; i < MM_VMM_LIBRARY_COUNT; ++i)
        if (!mm_vxp_compare_names(name, library_names[i])) return (MMVmmLibrary)i;
    return MM_VMM_UNKNOWN_LIBRARY;
}

int mm_vmm_source_id_matches(MMI32 source, const char *id, size_t length)
{
    char decimal[12]; /* Sign, ten digits and terminator for a 32-bit ID. */
    const int count = sprintf(decimal, "%ld", (long)source);
    return length == (size_t)count && !memcmp(id, decimal, length);
}

MMVmmStockLibraries mm_vmm_stock_product_libraries(const MMI32 *sources, const char *id, size_t length)
{
    MMVmmStockLibraries stock = 0;
    int library;
    for (library = MM_VMM_NICKELODEON; library < MM_VMM_LIBRARY_COUNT; ++library)
        if (mm_vmm_source_id_matches(sources[library - MM_VMM_NICKELODEON], id, length))
            stock |= 1u << library;
    return stock;
}

int mm_vmm_stock_library_available(MMVmmStockLibraries stock, MMVmmLibrary library)
{
    return library == MM_VMM_BASE_LIBRARY ||
        (library >= MM_VMM_NICKELODEON && library < MM_VMM_LIBRARY_COUNT && (stock & (1u << library)));
}

MMVmmDependencyResult mm_vmm_append_available_stock(MMVmmDependencyList *list, MMVmmStockLibraries stock)
{
    const size_t before = list->count;
    int library;
    for (library = MM_VMM_NICKELODEON; library < MM_VMM_LIBRARY_COUNT; ++library)
    {
        if (mm_vmm_stock_library_available(stock, (MMVmmLibrary)library) &&
            !mm_vmm_dependency_list_add_library(list, library_names[library]))
        {
            mm_vmm_dependency_list_truncate(list, before);
            return MM_VMM_DEPENDENCIES_MEMORY;
        }
    }
    return MM_VMM_DEPENDENCIES_OK;
}

static int order_slots(const void *a, const void *b)
{
    size_t left = *(const size_t *)a, right = *(const size_t *)b;
    return (left > right) - (left < right);
}

MMVmmDependencyResult mm_vmm_save_active_dependencies(const MMVmmEntry *entries, size_t count,
                                                       size_t *slots, size_t *selected)
{
    NamedSlot *rows;
    size_t i, used = 0, output = 1;
    slots[0] = MM_VMM_SAVE_BASE;
    if (count)
    {
        if (count > (size_t)-1 / sizeof(*rows)) return MM_VMM_DEPENDENCIES_MEMORY;
        rows = (NamedSlot *)malloc(count * sizeof(*rows));
        if (!rows) return MM_VMM_DEPENDENCIES_MEMORY;
        for (i = 0; i < count; ++i)
        {
            if (entries[i].name_length == 4 && !mm_vxp_compare_names(entries[i].name, library_names[MM_VMM_BASE_LIBRARY]))
                continue;
            rows[used].name = entries[i].name;
            rows[used].length = entries[i].name_length;
            rows[used++].index = i;
        }
        qsort(rows, used, sizeof(*rows), order_names);
        for (i = 0; i < used; ++i)
            if (i == 0 || compare_names(rows + i - 1, rows + i))
                slots[output++] = rows[i].index;
        free(rows);
        if (output > 2) qsort(slots + 1, output - 1, sizeof(*slots), order_slots);
    }
    *selected = output;
    return MM_VMM_DEPENDENCIES_OK;
}

MMVmmDependencyResult mm_vmm_save_storyboard_dependencies(const MMVmmEntry *entries, size_t count,
                                                           MMVmmStoryboardPackage inspect, void *context,
                                                           size_t *slots, size_t *selected)
{
    size_t i, output = 0;
    int storyboard;
    for (i = 0; i < count; ++i)
    {
        storyboard = 0;
        if (entries[i].archive_length && !inspect(context, i, &storyboard)) return MM_VMM_DEPENDENCY_IO;
        if (!storyboard) slots[output++] = i;
    }
    slots[output++] = MM_VMM_SAVE_STORYBOARD;
    *selected = output;
    return MM_VMM_DEPENDENCIES_OK;
}
