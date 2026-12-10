/* Licensed under the MIT License. */
#ifndef MM_ENGINE_VMM_DEPENDENCIES_H
#define MM_ENGINE_VMM_DEPENDENCIES_H
#include "vmm_wire.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMVmmDependencyList MMVmmDependencyList;

typedef struct MMVmmRetainedDependency
{
    const char *name;
    size_t name_length;
    MMWide archive_offset, archive_length;
    void *archive;
} MMVmmRetainedDependency;

typedef enum MMVmmCatalogMode
{
    /* Verify external libraries before imports. Keep the first active display name. */
    MM_VMM_WRITABLE_CATALOG,
    /* For repeated declarations, validate each CFG and match its shortname too. */
    MM_VMM_PRIVATE_CONTENT
} MMVmmCatalogMode;

typedef enum MMVmmDependencyResult
{
    MM_VMM_DEPENDENCIES_OK,
    MM_VMM_DEPENDENCIES_MEMORY,
    MM_VMM_LIBRARY_MISSING,
    MM_VMM_PACKAGE_NAME_MISMATCH,
    MM_VMM_DEPENDENCY_IO
} MMVmmDependencyResult;

typedef struct MMVmmPackageIdentity
{
    const char *name, *short_name;
} MMVmmPackageIdentity;

typedef struct MMVmmPackage MMVmmPackage;

typedef struct MMVmmDependencyPackages
{
    void *context;
    /* Transfer a parsed package on success. Identity strings are borrowed
     * from that package. On failure release any partial handle. */
    int (*open)(void *, const MMVmmRetainedDependency *, MMVmmPackage **, MMVmmPackageIdentity *);
    void (*close)(MMVmmPackage *);
} MMVmmDependencyPackages;

typedef struct MMVmmPackageCatalog MMVmmPackageCatalog;
typedef struct MMVmmCatalogEntry
{
    const char *id, *name, *short_name;
    int enabled;
} MMVmmCatalogEntry;

#define MM_VMM_NO_CATALOG_ENTRY ((size_t)-1)

MMVmmPackageCatalog *mm_vmm_package_catalog_create(void);
void mm_vmm_package_catalog_close(MMVmmPackageCatalog *);
/* Copy one row in insertion order. Borrowed rows last until append,
 * replacement or close. Replace consumes a distinct prepared catalog and
 * preserves the destination object's address. */
int mm_vmm_package_catalog_append(MMVmmPackageCatalog *, const MMVmmCatalogEntry *);
void mm_vmm_package_catalog_replace(MMVmmPackageCatalog *, MMVmmPackageCatalog *prepared);
size_t mm_vmm_package_catalog_count(const MMVmmPackageCatalog *);
const MMVmmCatalogEntry *mm_vmm_package_catalog_at(const MMVmmPackageCatalog *, size_t);
size_t mm_vmm_package_catalog_find(const MMVmmPackageCatalog *, const char *id);
/* Match the first display name and optional short name. Matching folds ASCII
 * case and includes installed entries that are disabled as defaults. */
const MMVmmCatalogEntry *mm_vmm_package_catalog_match(const MMVmmPackageCatalog *, const char *name,
                                                     const char *short_name);

typedef struct MMVmmDependencyServices
{
    void *context;
    /* Callbacks use dependency indices in the original VMM order. Return
     * nonzero on success. */
    int (*library_available)(void *, size_t dependency);
    /* The catalog address remains valid through resolution. A private open
     * may return a null catalog. Imports can replace its rows in place. */
    int (*open_catalog)(void *, const MMVmmPackageCatalog **);
    /* An installed ID is borrowed from the catalog. If it is null, the
     * package was opened and its identity validated. If a package was opened,
     * it is borrowed through the keep call. Keep must own any data it retains.
     * The returned name is borrowed through the subsequent keep call. */
    int (*select)(void *, size_t dependency, const char *installed_id, MMVmmPackage *, const char **resolved_name);
    /* Previously kept names, from index zero. A new resolution starts empty. */
    const char *(*kept_name)(void *, size_t index);
    int (*keep)(void *);
} MMVmmDependencyServices;

/* Borrows the dependency list and builds an ordered selection using host-owned catalog and staging services.
 * Owns each parsed embedded package through selection and releases it before moving to the next row.
 * Keep the selection private until success. Imports performed by a writable catalog remain installed.
 * Optionally append the external declarations in authored order to a separate
 * list. Failure preserves the rows that were already in that list.
 * On a row failure failed receives its original index, otherwise count. */
MMVmmDependencyResult mm_vmm_resolve_dependencies(const MMVmmDependencyList *, MMVmmCatalogMode,
    const MMVmmDependencyServices *, const MMVmmDependencyPackages *, MMVmmDependencyList *external, size_t *failed);

typedef enum MMVmmLibrary
{
    MM_VMM_BASE_LIBRARY,
    MM_VMM_NICKELODEON,
    MM_VMM_DORAEMON,
    MM_VMM_EXPANSION_PACK,
    MM_VMM_LIBRARY_COUNT,
    MM_VMM_UNKNOWN_LIBRARY = -1
} MMVmmLibrary;

const char *mm_vmm_library_name(MMVmmLibrary);
MMVmmLibrary mm_vmm_library_id(const char *);

/* A bit per available expansion. Combine matches from the published products.
 * Configured source IDs start at Nickelodeon in library order. A product ID
 * must match the exact decimal spelling of a configured ID. */
typedef unsigned MMVmmStockLibraries;
int mm_vmm_source_id_matches(MMI32 source, const char *id, size_t length);
MMVmmStockLibraries mm_vmm_stock_product_libraries(const MMI32 *sources, const char *id, size_t length);
int mm_vmm_stock_library_available(MMVmmStockLibraries, MMVmmLibrary);
/* Append available expansions in library order. The save planner emits the
 * base library separately. A failed append leaves the list untouched. */
MMVmmDependencyResult mm_vmm_append_available_stock(MMVmmDependencyList *, MMVmmStockLibraries);

/* Keep authored order and repetitions. Append copies the counted name and
 * takes the archive handle on success. Embedded ranges require a handle.
 * Truncate and close release handles
 * through the supplied callback. */
MMVmmDependencyList *mm_vmm_dependency_list_create(void (*release_archive)(void *));
void mm_vmm_dependency_list_close(MMVmmDependencyList *);
int mm_vmm_dependency_list_append(MMVmmDependencyList *, const MMVmmRetainedDependency *);
int mm_vmm_dependency_list_add_library(MMVmmDependencyList *, const char *name);
int mm_vmm_dependency_list_add_library_counted(MMVmmDependencyList *, const char *name, size_t length);
void mm_vmm_dependency_list_truncate(MMVmmDependencyList *, size_t count);
size_t mm_vmm_dependency_list_count(const MMVmmDependencyList *);
/* The view is borrowed until the next mutation. NULL ends enumeration. */
const MMVmmRetainedDependency *mm_vmm_dependency_list_at(const MMVmmDependencyList *, size_t index);
int mm_vmm_dependency_list_has_embedded(const MMVmmDependencyList *);

typedef struct MMVmmRetainedBundle
{
    MMVmmDependencyList *dependencies;
    MMWide movie_offset, movie_length;
} MMVmmRetainedBundle;

typedef struct MMVmmInputArchives
{
    void *context;
    /* Pin each embedded range of the input after validating the entire directory.
     * On success return a non-null handle. On failure dispose any partial handle. */
    MMVmmResult (*retain)(void *, MMWide offset, MMWide length, void **archive);
    void (*release)(void *archive);
} MMVmmInputArchives;

/* Read or probe the wire directory and transfer its names and ranges into
 * an owned dependency list. The caller releases that list on success.
 * On failure result is untouched and every acquired archive is released. */
MMVmmResult mm_vmm_read_dependencies(const MMVmmReader *, MMU32 max_entries, int required,
                                    const MMVmmInputArchives *, MMVmmRetainedBundle *result);

#define MM_VMM_SAVE_BASE ((size_t)-1)
#define MM_VMM_SAVE_STORYBOARD ((size_t)-2)

/* Output storage holds count + 1 slots. The published count is unchanged on
 * failure. An active-catalog save emits the base dependency first, then the
 * first occurrence of each display name in input order. Pass libraries before
 * packages. Embedded archive I/O can be deferred until after this selection. */
MMVmmDependencyResult mm_vmm_save_active_dependencies(const MMVmmEntry *, size_t count,
                                                       size_t *slots, size_t *selected);

/* Copy authored declarations in order, except old storyboard packages. The
 * callback inspects only embedded entries and returns nonzero on success.
 * Append the generated replacement at the MM_VMM_SAVE_STORYBOARD slot. */
typedef int (*MMVmmStoryboardPackage)(void *, size_t slot, int *storyboard);
MMVmmDependencyResult mm_vmm_save_storyboard_dependencies(const MMVmmEntry *, size_t count,
                                                           MMVmmStoryboardPackage, void *,
                                                           size_t *slots, size_t *selected);

#ifdef __cplusplus
}
#endif
#endif
