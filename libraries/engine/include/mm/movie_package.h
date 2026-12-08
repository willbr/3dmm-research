/* Licensed under the MIT License. */
#ifndef MM_ENGINE_MOVIE_PACKAGE_H
#define MM_ENGINE_MOVIE_PACKAGE_H
#include "movie_save.h"
#include "mm/content_vfs.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMMoviePackageState MMMoviePackageState;
typedef struct MMMoviePackageDocument MMMoviePackageDocument;

typedef struct MMMoviePackageHost
{
    int (*same_selection)(const void *, const void *);
    /* Replaces the portable mounts transactionally. When previous is non-null,
     * save their previous state using mm_vfs_stage_portable. */
    int (*mount)(void *context, const void *selection, MMVfsPortableMounts **previous);
    void (*release_selection)(void *);
    void (*release_document)(void *);
    int (*save)(void *document, const void *selection, void *working, void *destination);
    void (*invalidate)(void);
} MMMoviePackageHost;

typedef enum MMMoviePackageResult
{
    MM_MOVIE_PACKAGE_CHANGED, MM_MOVIE_PACKAGE_UNCHANGED, MM_MOVIE_PACKAGE_MEMORY, MM_MOVIE_PACKAGE_MOUNT_FAILED
} MMMoviePackageResult;

/* The VFS is borrowed. The state owns the active selection and is retained by
 * its documents. Native selections are immutable and are consumed on CHANGED
 * by defaults and apply, and on CHANGED or UNCHANGED by open. Only a successful
 * open consumes the native document and publishes the movie container. */
MMMoviePackageState *mm_movie_package_state_create(MMVfs *, const MMMoviePackageHost *);
void mm_movie_package_state_close(MMMoviePackageState *);
MMMoviePackageResult mm_movie_package_defaults(MMMoviePackageState *, void *selection, size_t count, void *context);
size_t mm_movie_package_active_count(const MMMoviePackageState *);
MMMoviePackageResult mm_movie_package_open(MMMoviePackageState *, void *document, int bundled,
                                           void *selection, size_t count, void *context, MMMovieContainer *);
MMMoviePackageResult mm_movie_package_apply(MMMoviePackageDocument *, void *selection, size_t count, void *context);
const void *mm_movie_package_selection(const MMMoviePackageDocument *);
const MMMovieContainerServices *mm_movie_package_container_services(void);

#ifdef __cplusplus
}
#endif
#endif
