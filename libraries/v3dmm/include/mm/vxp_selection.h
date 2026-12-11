/* Licensed under the MIT License. */
#ifndef MM_VXP_SELECTION_H
#define MM_VXP_SELECTION_H
#include "mm/movie_package.h"
#include "mm/vmm_work.h"
#include "mm/vxp_installed.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef int MMVxpReadStock(void *, MMVmmStockLibraries *);

typedef struct MMVxpWritableSelectionResult
{
    size_t failed;
    MMVmmResult opened;
    MMVxpCatalogResult package;
} MMVxpWritableSelectionResult;

typedef struct MMVxpWritableMovieServices
{
    void *context;
    MMVxpInstalledCatalog *catalog;
    MMVxpSelectionServices selection;
    /* Read current availability only after opening a retained bundle. */
    MMVxpReadStock *read_stock;
    MMVxpCatalogPathError *workspace_error;
    /* The callback borrows the authored dependencies until it returns. */
    void (*failed)(void *, const MMVmmDependencyList *, MMVmmDependencyResult, const MMVxpWritableSelectionResult *);
} MMVxpWritableMovieServices;

typedef struct MMVxpWritableMovie
{
    MMVmmMovieAdmission bundle;
    MMMoviePackageSelection *selection;
    MMVmmDependencyList *libraries;
} MMVxpWritableMovie;

/* After recognizing a bundle, collect available stock and preflight its
 * authored libraries before importing embedded packages. Stage under the
 * catalogue's work directory, or use native temporary storage without a
 * catalogue. Publish the selection, library list and workspace together.
 * Initialize output to zero.
 * Failure keeps the previous output and any completed catalogue imports. */
MMVmmResult mm_vxp_installed_admit_movie(const char *source, int required, const MMVxpWritableMovieServices *,
                                        MMVxpWritableMovie *);
void mm_vxp_writable_movie_close(MMVxpWritableMovie *);

/* Activate an admitted bundle. Success moves its archive, selection and
 * libraries into the document and releases the authored dependencies.
 * Failure keeps the entire admission available for retry or disposal. */
MMMoviePackageResult mm_vxp_writable_movie_activate(MMVxpWritableMovie *, MMMoviePackageState *,
                                                    void *mount_context, MMMovieContainer *, int *mount_error);

/* Select enabled installations in catalogue order. A null catalogue has
 * no defaults. On failure the caller keeps its previous output. */
MMMoviePackageResult mm_vxp_installed_select_defaults(MMVxpInstalledCatalog *, const MMVxpSelectionServices *,
    MMMoviePackageSelection **, MMVxpCatalogResult *);

/* Select enabled defaults for startup (null out) or a loose movie. Only
 * a movie open reads stock and takes ownership of its declarations. Failure
 * preserves the active mounts and caller's output. */
MMMoviePackageResult mm_vxp_installed_activate_defaults(MMVxpInstalledCatalog *, const MMVxpSelectionServices *,
    MMMoviePackageState *, void *mount_context, MMMovieContainer *out, MMVxpReadStock *, void *stock_context,
    MMVxpCatalogResult *, int *mount_error);

typedef struct MMVxpMovieOpenServices
{
    const MMVxpWritableMovieServices *writable;
    MMVxpReadStock *read_loose_stock;
    /* Optional host filename binding before a bundle's mounts are activated. */
    int (*bind_working_path)(void *, const char *);
    void *mount_context;
} MMVxpMovieOpenServices;

typedef struct MMVxpMovieOpenResult
{
    MMVmmResult admission;
    /* Set after a successful admission or a non-bundle probe. */
    MMMoviePackageResult activation;
    MMVxpCatalogResult defaults;
    int mount;
} MMVxpMovieOpenResult;

/* Open a bundle or, after a non-bundle probe, activate the loose
 * movie defaults. The stock and filename callbacks use writable->context.
 * Return one on success and publish bundled and out together. On failure
 * retain the prior mounts, bundled flag and container. Durable imports
 * remain in the catalogue. */
int mm_vxp_installed_open_movie(const char *source, int required, const MMVxpMovieOpenServices *,
    MMMoviePackageState *, int *bundled, MMMovieContainer *out, MMVxpMovieOpenResult *);

typedef struct MMVxpMovieSaveResult
{
    MMMoviePackageSaveResult written;
    const char *path; /* Borrow the input that failed absolute path resolution. */
    int path_error;
} MMVxpMovieSaveResult;

/* Resolve the UTF-8 paths and run the document's synchronous writer with the
 * installed VXP archive reader and native atomic VMM publisher. */
int mm_vxp_write_movie_package(const char *movie, const char *destination, const MMVmmWriteHooks *,
                               MMMoviePackageWrite *, void *writer, MMVxpMovieSaveResult *);

/* Resolve requested IDs and publish their mounts for the current movie.
 * The mount context is borrowed separately from the catalogue services. */
MMMoviePackageResult mm_vxp_installed_apply_packages(MMVxpInstalledCatalog *, const MMVxpSelectionServices *,
    MMMovieSaveState *, const char *const *ids, size_t count, void *mount_context, int *mount_error,
    MMVxpCatalogResult *);

#ifdef __cplusplus
}
#endif
#endif
