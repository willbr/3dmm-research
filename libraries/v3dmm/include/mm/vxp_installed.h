/* Licensed under the MIT License. */
#ifndef MM_VXP_INSTALLED_H
#define MM_VXP_INSTALLED_H
#include "mm/vxp_install.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMVfs;
struct MMMoviePackageEntry;
struct MMMoviePackageSelection;
typedef struct MMVxpInstalledCatalog MMVxpInstalledCatalog;
typedef struct MMVxpInstalledMembers MMVxpInstalledMembers;

typedef struct MMVxpCatalogResult
{
    MMVxpInstallStatus status;
    MMVxpInstallResult install;
    MMVxpDbError database;
    int refreshed;
} MMVxpCatalogResult;

/* Optional view of the same read transaction that prepares the identities.
 * The visitor owns the listed member files. Keep its rows private until
 * refreshed is set on success. */
typedef struct MMVxpCatalogView
{
    void *context;
    MMVxpDbVisit *visit;
} MMVxpCatalogView;

typedef enum MMVxpCatalogPathStatus
{
    MM_VXP_CATALOG_PATH_READY, MM_VXP_CATALOG_PATH_ABSENT, MM_VXP_CATALOG_PATH_MEMORY, MM_VXP_CATALOG_PATH_FAILED
} MMVxpCatalogPathStatus;

typedef enum MMVxpCatalogPathOperation
{
    MM_VXP_CATALOG_PATH_STATUS, MM_VXP_CATALOG_PATH_ABSOLUTE, MM_VXP_CATALOG_PATH_CREATE,
    MM_VXP_CATALOG_PATH_CANONICAL, MM_VXP_CATALOG_PATH_LINK_STATUS, MM_VXP_CATALOG_PATH_SYMLINK
} MMVxpCatalogPathOperation;

/* Borrow the failing UTF-8 path during the report. */
typedef void MMVxpCatalogPathError(void *, MMVxpCatalogPathOperation, const char *path, int native_error);

/* With create, ensure the directory exists. Otherwise require an existing
 * SQLite or legacy catalogue and leave missing stores alone. Return owned
 * canonical root and SQLite paths on success (free with free()), leaving
 * both outputs untouched otherwise. Reject a SQLite symlink at the leaf. */
MMVxpCatalogPathStatus mm_vxp_installed_catalog_paths_utf8(const char *directory, int create, char **root,
    char **database, MMVxpCatalogPathError *, void *context);

/* Borrow a canonical root and checked SQLite path. Open and migrate using
 * the supplied diagnostic services, then retain the ordered identities.
 * Package files are verified only when a selected entry is resolved. */
MMVxpInstalledCatalog *mm_vxp_installed_catalog_open(const char *root, const char *database,
    const MMVxpInstallServices *, MMVxpLegacyDiagnostic *, const MMVxpCatalogView *, MMVxpCatalogResult *);
void mm_vxp_installed_catalog_close(MMVxpInstalledCatalog *);
const char *mm_vxp_installed_catalog_root(const MMVxpInstalledCatalog *);
/* The snapshot address stays valid through writes and repairs. Its rows are replaced. */
const MMVmmPackageCatalog *mm_vxp_installed_catalog_entries(const MMVxpInstalledCatalog *);

typedef struct MMVxpLazyCatalog
{
    MMVxpInstalledCatalog *catalog;
    int checked;
} MMVxpLazyCatalog;

/* Open the admitted paths and transfer a nonnull catalogue on success. */
typedef int MMVxpOpenAdmittedCatalog(void *, const char *root, const char *database, MMVxpInstalledCatalog **);

/* Zero-initialize the owner and serialize its use. Cache an open catalogue
 * or a confirmed absence. Either result is borrowed until close, with NULL
 * for absence. Failures leave the owner retryable and output untouched. */
MMVxpCatalogPathStatus mm_vxp_lazy_catalog_get_utf8(MMVxpLazyCatalog *, const char *directory,
    MMVxpOpenAdmittedCatalog *, MMVxpCatalogPathError *, void *context, MMVxpInstalledCatalog **);
void mm_vxp_lazy_catalog_close(MMVxpLazyCatalog *);

typedef struct MMVxpCatalogLookup
{
    MMVxpLazyCatalog *owner;
    const char *directory;
    MMVxpOpenAdmittedCatalog *open;
    MMVxpCatalogPathError *path_error;
    void *context;
} MMVxpCatalogLookup;

/* A null lookup means there is no installed catalogue. */
MMVxpCatalogPathStatus mm_vxp_catalog_lookup(const MMVxpCatalogLookup *, MMVxpInstalledCatalog **);

MMVxpInstalledMembers *mm_vxp_installed_catalog_resolve(MMVxpInstalledCatalog *, const char *id, int force,
    const MMVxpInstallServices *, const MMVxpCatalogView *, MMVxpCatalogResult *);
/* The returned views remain valid until the member owner is closed. */
const MMVxpFiles *mm_vxp_installed_members_files(const MMVxpInstalledMembers *);
const char *mm_vxp_installed_members_directory(const MMVxpInstalledMembers *);
/* Transfer the verified files and leave the directory owned by members. */
MMVxpFiles *mm_vxp_installed_members_take_files(MMVxpInstalledMembers *);
void mm_vxp_installed_members_close(void *);

/* Lend an entry's identity and archive path until the member owner closes.
 * Appending the entry to a movie selection transfers the owner on success. */
void mm_vxp_installed_movie_entry(MMVxpInstalledMembers *, struct MMMoviePackageEntry *);
const char *mm_vxp_installed_movie_archive(void *, const struct MMMoviePackageEntry *);

/* Publish the durable install or enable update before refreshing identities
 * and the optional host view. If refresh fails, callers can retry the write
 * with the previous snapshot and keep its rows until refresh succeeds. */
void mm_vxp_installed_catalog_install(MMVxpInstalledCatalog *, const MMVmmRetainedDependency *,
    const MMVxpInstallServices *, const MMVxpCatalogView *, MMVxpCatalogResult *);
void mm_vxp_installed_catalog_set_enabled(MMVxpInstalledCatalog *, const char *id, int enabled,
    const MMVxpCatalogView *, MMVxpCatalogResult *);

typedef struct MMVxpSelectionServices
{
    const MMVxpInstallServices *install;
    const MMVxpCatalogView *view;
    void *view_context;
    /* Publish the optional staged view after each successful refresh. */
    void (*publish_view)(void *);
} MMVxpSelectionServices;

typedef struct MMVxpWritableSelectionServices
{
    void *context;
    MMVmmStockLibraries stock;
    /* Borrow an open catalogue after the stock library preflight. */
    int (*open)(void *, MMVxpInstalledCatalog **);
    MMVxpSelectionServices selection;
} MMVxpWritableSelectionServices;

typedef struct MMVxpWritableSelectionResult
{
    size_t failed;
    MMVmmResult opened;
    MMVxpCatalogResult package;
} MMVxpWritableSelectionResult;

/* Resolve a bundle against a writable catalogue and return an owned selection
 * in authored order. Failure leaves the output and external declarations
 * untouched. Completed catalogue imports remain installed. */
MMVmmDependencyResult mm_vxp_installed_select_bundle(const MMVmmDependencyList *,
    const MMVxpWritableSelectionServices *, MMVmmDependencyList *external,
    struct MMMoviePackageSelection **, MMVxpWritableSelectionResult *);

typedef void MMVxpMountFileError(void *, const char *location);
typedef struct MMVxpDefaultMountResult
{
    MMVxpCatalogResult package;
    MMVmmResult archive;
    int mount;
} MMVxpDefaultMountResult;

/* A null catalogue has no defaults. Resolve enabled entries in catalogue
 * order, retain their archive ranges and publish the mounts together. On
 * failure the prior dependency rows and mounts stay available. */
MMVmmDependencyResult mm_vxp_installed_mount_defaults(MMVxpInstalledCatalog *, struct MMVfs *,
    MMVmmDependencyList *, const MMVxpInstallServices *, MMVxpMountFileError *, void *, MMVxpDefaultMountResult *);

typedef struct MMVxpDefaultSource
{
    const MMVxpCatalogLookup *lookup;
    struct MMVfs *files;
    const MMVxpInstallServices *install;
    MMVxpMountFileError *file_error;
    MMVxpCatalogPathStatus catalog_status;
    MMVmmDependencyResult mount_status;
    MMVxpDefaultMountResult mount;
} MMVxpDefaultSource;

/* Load defaults for mm_movie_content_prepare_source. Resolve the catalogue
 * lazily and mount in one dependency/VFS transaction. File diagnostics use
 * the install context. */
int mm_vxp_load_default_source(void *, MMVmmDependencyList *);

#ifdef __cplusplus
}
#endif
#endif
