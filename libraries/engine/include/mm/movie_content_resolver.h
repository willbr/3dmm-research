#ifndef MM_ENGINE_MOVIE_CONTENT_RESOLVER_H
#define MM_ENGINE_MOVIE_CONTENT_RESOLVER_H

#include "movie_session.h"
#include "mm/content_vfs.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMMovieContent MMMovieContent;
typedef struct MMMovieArchiveProvider
{
    void *context;
    /* On success, publish an owned handle and its borrowed stream. On failure,
     * return a movie result and leave ownership with the provider. */
    int (*open)(void *, const char *location, void **handle, MMReadStream *);
    void (*close)(void *, void *handle);
} MMMovieArchiveProvider;

/* The movie, mounted VFS and provider context are borrowed and must outlive
 * the resolver. Keep mounts stable and serialize use. Close after the last
 * query. Content indexes and stream handles are opened on demand and cached. */
MMMovieContent *mm_movie_content_open(const MMMovieSession *, const MMVfs *, const MMMovieArchiveProvider *);
void mm_movie_content_close(MMMovieContent *);

/* MMMovieSourceRead callback. Looks up the authored source name and finds the
 * exact asset in mounted .3cn files in VFS order. */
int mm_movie_content_source(void *, const MMMovieAsset *, MMReadStream *);

typedef enum MMMovieMountResult
{
    MM_MOVIE_MOUNT_EMPTY, MM_MOVIE_MOUNT_OK, MM_MOVIE_MOUNT_FAILED, MM_MOVIE_MOUNT_MEMORY
} MMMovieMountResult;
typedef int MMMovieArchiveMount(void *, MMI32 source, const char *path, int *added);

/* Admit only .3cn members in VFS order. Stop on failure and leave mounts
 * already accepted by the host available for a retry. On success, added
 * reports whether any archive was new. An empty source needs no host calls. */
MMMovieMountResult mm_movie_content_mount_source(const MMVfs *, const char *name, MMI32 source,
                                                  MMMovieArchiveMount *, void *context, int *added);

typedef struct MMMovieSourceDependencies
{
    void *context;
    /* Borrow each kept name until the next mutation. NULL ends enumeration. */
    const char *(*dependency_name)(void *, size_t slot, size_t *bytes);
    int (*add_library)(void *, const char *name);
    int (*load_defaults)(void *);
} MMMovieSourceDependencies;

/* A bundled movie keeps its own declarations and package selection.
 * For a plain movie, record canonical stock names once in encounter order
 * and load the catalogue's defaults on the first portable source. Commit
 * defaults_loaded only after the host publishes the mounts and declarations. */
int mm_movie_content_prepare_source(const char *name, size_t bytes, int bundled, int *defaults_loaded,
                                    const MMMovieSourceDependencies *);

#ifdef __cplusplus
}
#endif
#endif
