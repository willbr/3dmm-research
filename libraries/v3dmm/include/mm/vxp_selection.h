/* Licensed under the MIT License. */
#ifndef MM_VXP_SELECTION_H
#define MM_VXP_SELECTION_H
#include "mm/movie_package.h"
#include "mm/vxp_installed.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Select enabled installations in catalogue order. A null catalogue has
 * no defaults. On failure the caller keeps its previous output. */
MMMoviePackageResult mm_vxp_installed_select_defaults(MMVxpInstalledCatalog *, const MMVxpSelectionServices *,
    MMMoviePackageSelection **, MMVxpCatalogResult *);

/* Resolve requested IDs and publish their mounts for the current movie.
 * The mount context is borrowed separately from the catalogue services. */
MMMoviePackageResult mm_vxp_installed_apply_packages(MMVxpInstalledCatalog *, const MMVxpSelectionServices *,
    MMMovieSaveState *, const char *const *ids, size_t count, void *mount_context, int *mount_error,
    MMVxpCatalogResult *);

#ifdef __cplusplus
}
#endif
#endif
