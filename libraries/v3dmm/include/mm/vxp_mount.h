/* Licensed under the MIT License. */
#ifndef MM_VXP_MOUNT_H
#define MM_VXP_MOUNT_H
#include "mm/content_vfs.h"
#include "mm/vxp_installed.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Visit portable members in catalogue order. The visitor borrows the name
 * and absolute UTF-8 location until it returns. Stop on rejection and return
 * an MMVfsError. The stored filenames are flat names inside directory. */
int mm_vxp_read_mounts(const MMVxpFiles *, const char *directory, MMVfsVisit *, void *);
/* Measure a regular file, with optional legacy filename validation before
 * touching the file. Failure keeps the previous size. */
int mm_vxp_measure_mount_file(void *access, const char *location, MMVfsPosition *);

struct MMMoviePackageEntry;
/* Read an entry backed by an installed member owner. */
int mm_vxp_installed_movie_mounts(void *, const struct MMMoviePackageEntry *, MMVfsVisit *, void *);

#ifdef __cplusplus
}
#endif
#endif
