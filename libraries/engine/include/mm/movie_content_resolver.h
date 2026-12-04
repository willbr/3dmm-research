#ifndef MM_ENGINE_MOVIE_CONTENT_RESOLVER_H
#define MM_ENGINE_MOVIE_CONTENT_RESOLVER_H

#include "movie_session.h"
#include "movie_source_ids.h"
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
    MM_MOVIE_MOUNT_EMPTY, MM_MOVIE_MOUNT_OK, MM_MOVIE_MOUNT_FAILED, MM_MOVIE_MOUNT_MEMORY, MM_MOVIE_MOUNT_COLLISION
} MMMovieMountResult;
typedef int MMMovieArchiveMount(void *, MMI32 source, const char *path, int *added);

/* Admit only .3cn members in VFS order. Stop on failure and leave mounts
 * already accepted by the host available for a retry. On success, added
 * reports whether any archive was new. An empty source needs no host calls. */
MMMovieMountResult mm_movie_content_mount_source(const MMVfs *, const char *name, MMI32 source,
                                                  MMMovieArchiveMount *, void *context, int *added);

typedef struct MMMovieGeneratedSources
{
    MMCollectionStorage storage;
    MMU32 count;
} MMMovieGeneratedSources;
int mm_movie_generated_sources_init(MMMovieGeneratedSources *, const MMStorageAllocator *);
void mm_movie_generated_sources_clear(MMMovieGeneratedSources *);
/* Record the first name for each canonical key and reuse its ID on aliases.
 * Retail always maps to the caller's retail source. Return 1 on success, 0
 * for an unusable name or an exhausted cursor, or -1 for allocation failure.
 * A failure leaves the dependency list and output ID intact. */
int mm_movie_generated_source_assign(MMMovieGeneratedSources *, MMMovieSourceIds *, MMI32 retail, const char *name,
                                      MMI32 *id);

typedef struct MMMovieGeneratedMount
{
    void *context;
    int (*same_file)(const void *, const void *);
    void (*retain_file)(void *);
    int (*mount_file)(void *, MMI32 source, const void *file, int *added);
    int (*prepare_source)(void *, const char *name, const MMVfs **);
    MMMovieArchiveMount *mount_archive;
    void (*sources_changed)(void *);
} MMMovieGeneratedMount;

/* Declared IDs and IDs bound to a different file reject mounting. A new
 * binding retains the same lease used by edit journals. It survives a
 * failed mount so accepted archives stay alive and the same ID can retry.
 * Invalidate source caches only when a complete mount adds an archive. */
MMMovieMountResult mm_movie_content_mount_generated(MMMovieSourceIds *, MMI32 source, void *file,
                                                     const MMMovieGeneratedSources *, const MMMovieGeneratedMount *);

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
