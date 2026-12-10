/* Licensed under the MIT License. */
#ifndef MM_ENGINE_MOVIE_PACKAGE_H
#define MM_ENGINE_MOVIE_PACKAGE_H
#include "movie_publish.h"
#include "movie_save.h"
#include "vmm_dependencies.h"
#include "mm/content_vfs.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMMoviePackageState MMMoviePackageState;
typedef struct MMMoviePackageSelection MMMoviePackageSelection;
struct MMVmmWriteHooks;

typedef struct MMMoviePackageEntry
{
    const char *id, *name;
    void *installation;
} MMMoviePackageEntry;

/* An append copies both strings and takes the installation on success. Rows
 * remain in insertion order. A borrowed row survives until the next append
 * or the last release. A selection is immutable once accepted by a document. */
MMMoviePackageSelection *mm_movie_package_selection_create(void (*release_installation)(void *));
void mm_movie_package_selection_close(MMMoviePackageSelection *);
int mm_movie_package_selection_append(MMMoviePackageSelection *, const MMMoviePackageEntry *);
size_t mm_movie_package_selection_count(const MMMoviePackageSelection *);
const MMMoviePackageEntry *mm_movie_package_selection_at(const MMMoviePackageSelection *, size_t);

typedef int MMMoviePackageReadMembers(void *, const MMMoviePackageEntry *, MMVfsVisit *, void *);
typedef struct MMMoviePackageFiles
{
    MMMoviePackageReadMembers *read;
    int (*file_size)(void *, const char *location, MMVfsPosition *);
    int archives_first;
} MMMoviePackageFiles;

/* Read members from each selected installation in selection order. The reader
 * supplies borrowed UTF-8 name and location pairs, stops on a rejected visit
 * and returns an MM_VFS status. The VFS copies the effective rows and
 * publishes them with the optional rollback snapshot after validation. */
int mm_movie_package_mount(MMVfs *, const MMMoviePackageSelection *, const MMMoviePackageFiles *, void *context,
                           MMVfsPortableMounts **previous);

typedef struct MMMoviePackageSaveFiles
{
    const char *movie, *destination;
    const struct MMVmmWriteHooks *hooks;
    void *context;
    /* A UTF-8 path borrowed until the next lookup. Called for each winning
     * archive in save order. NULL reports a lookup failure. */
    const char *(*archive_path)(void *, const MMMoviePackageEntry *);
    /* Append one owned archive handle on success. Each handle in the save
     * plan is released by release_archive after publication or failure. */
    MMVmmResult (*retain_archive)(MMVmmDependencyList *, const char *name, const char *path);
    void (*release_archive)(void *);
    MMMoviePublishResult (*publish)(const char *, const char *, const MMVmmDependencyList *,
        const MMVmmRetainedDependency *, const struct MMVmmWriteHooks *, MMVmmResult *);
} MMMoviePackageSaveFiles;

typedef struct MMMoviePackageSaveResult
{
    MMVmmDependencyResult plan;
    MMVmmResult archive, write;
    MMMoviePublishResult publish;
} MMMoviePackageSaveResult;

typedef int MMMoviePackageWrite(void *, const MMMoviePackageSaveFiles *, MMMoviePackageSaveResult *);

typedef struct MMMoviePackageHost
{
    MMMoviePackageFiles files;
    /* Resolve one exact catalog ID. Return one with an owned installation,
     * zero for a missing ID, or a negative result for a provider failure.
     * The returned ID and display name stay valid until release. */
    int (*resolve)(void *context, const char *id, MMMoviePackageEntry *);
    void (*release_installation)(void *);
    void (*release_document)(void *);
    /* Validate the host names and lend UTF-8 paths and file services to one
     * synchronous write. Report the returned diagnostics before returning. */
    int (*with_save_files)(void *document, void *working, void *destination, MMMoviePackageWrite *, void *);
    void (*invalidate)(void);
    /* Optional browser refresh after applying a new selection and marking the movie. */
    void (*refresh_browser)(void);
} MMMoviePackageHost;

typedef enum MMMoviePackageResult
{
    MM_MOVIE_PACKAGE_CHANGED, MM_MOVIE_PACKAGE_UNCHANGED, MM_MOVIE_PACKAGE_MEMORY, MM_MOVIE_PACKAGE_MOUNT_FAILED,
    MM_MOVIE_PACKAGE_INVALID_ID, MM_MOVIE_PACKAGE_RESOLVE_FAILED, MM_MOVIE_PACKAGE_NO_DOCUMENT
} MMMoviePackageResult;

typedef struct MMMoviePackageCatalog
{
    void *context;
    const MMVmmPackageCatalog *entries;
    /* On success transfer an installation, including its borrowed ID and name. */
    int (*resolve)(void *, const char *id, MMMoviePackageEntry *);
    void (*release_installation)(void *);
} MMMoviePackageCatalog;

/* Build an owning selection of enabled packages in catalogue order.
 * A failed resolution releases all staged installations and leaves out intact. */
MMMoviePackageResult mm_movie_package_select_defaults(const MMMoviePackageCatalog *, MMMoviePackageSelection **out);

/* The VFS is borrowed. The state owns the active selection and is retained by
 * its documents. Defaults consumes a selection on CHANGED. Open consumes
 * a selection on CHANGED or UNCHANGED. Only a successful
 * open consumes the native document and its optional external library list
 * and publishes the movie container.
 * Optional mount_error receives the MM_VFS status only on MOUNT_FAILED. */
MMMoviePackageState *mm_movie_package_state_create(MMVfs *, const MMMoviePackageHost *);
void mm_movie_package_state_close(MMMoviePackageState *);
MMMoviePackageResult mm_movie_package_defaults(MMMoviePackageState *, MMMoviePackageSelection *, void *context,
                                               int *mount_error);
size_t mm_movie_package_active_count(const MMMoviePackageState *);
MMMoviePackageResult mm_movie_package_open(MMMoviePackageState *, void *document, int bundled,
    MMMoviePackageSelection *, MMVmmDependencyList *libraries, void *context, MMMovieContainer *, int *mount_error);
/* Resolve and mount the requested IDs in order for the attached movie. A
 * change invalidates source data, marks the movie for autosave and refreshes
 * the browser in that order. An unchanged selection or failure keeps the
 * current mounts, document and save flags. */
MMMoviePackageResult mm_movie_package_apply(MMMovieSaveState *, const char *const *ids, size_t count,
                                            void *context, int *mount_error);
/* NULL when there is no package document. The selection is borrowed until the
 * next successful apply or movie close. */
const MMMoviePackageSelection *mm_movie_package_selection(const MMMovieSaveState *);

/* The host appends a retained archive to the supplied list. */
typedef int MMMoviePackageRetainArchive(void *, const MMMoviePackageEntry *, MMVmmDependencyList *);

/* Append every default archive in selection order, then publish the VFS.
 * A failed retain or mount removes this operation's appended declarations.
 * Optional mount_error is written only if the VFS rejects the selection. */
MMVmmDependencyResult mm_movie_package_mount_defaults(MMVfs *, const MMMoviePackageSelection *, MMVmmDependencyList *,
    const MMMoviePackageFiles *, MMMoviePackageRetainArchive *, void *context, int *mount_error);

/* Select base, libraries and packages by display name in VMM order. The
 * optional library list contains external declarations. A failed plan rolls
 * back its appended entries. The output and input lists must be distinct. */
MMVmmDependencyResult mm_movie_package_save_dependencies(const MMMoviePackageSelection *,
    const MMVmmDependencyList *libraries, MMMoviePackageRetainArchive *, void *, MMVmmDependencyList *);

#ifdef __cplusplus
}
#endif
#endif
