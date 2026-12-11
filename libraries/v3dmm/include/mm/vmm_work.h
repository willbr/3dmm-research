/* Licensed under the MIT License. */
#ifndef MM_VMM_WORK_H
#define MM_VMM_WORK_H
#include "mm/movie_working_archive.h"
#include "mm/vmm_dependencies.h"
#include "mm/vxp_package.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMVmmWork MMVmmWork;
struct MMVmmPackage;
struct MMVxpFiles;

/* Reserve an exclusive working directory inside the supplied UTF-8 parent.
 * A null parent uses the native temporary directory. The returned paths are
 * absolute and last until close. */
MMVmmWork *mm_vmm_work_create(const char *parent, const char *prefix, MMVmmResult *);
const char *mm_vmm_work_directory(const MMVmmWork *);
void mm_vmm_work_close(MMVmmWork *);
/* Transfer a workspace into a working archive. A path outside the workspace
 * remains borrowed, and a workspace for auxiliary files can omit it. */
MMMovieWorkingArchive mm_vmm_work_archive(MMVmmWork *, const char *path);
/* Reserve a unique, flat filename in the exclusive workspace root.
 * The owner removes the file on close, including a partial write. */
const char *mm_vmm_work_reserve_file(MMVmmWork *, const char *leaf, MMVmmResult *);
/* Create one working movie from an exact retained range. On failure
 * the result path is untouched and a partially copied file is removed.
 * Close removes the successfully staged movie. */
MMVmmResult mm_vmm_work_stage_movie(MMVmmWork *, const MMVmmReader *, const char **path);
/* Reuse a workspace already holding packages, or reserve one under parent.
 * Publish a new owner only after staging the movie. On failure a new
 * reservation is removed and both outputs are unchanged. */
MMVmmResult mm_vmm_work_prepare_movie(MMVmmWork **, const char *parent, const char *prefix,
                                     const MMVmmReader *, const char **path);
/* Extract one validated package into a new directory for its authored slot.
 * The optional reporter receives each closed member's full UTF-8 path.
 * On success the paths last until close. Discard reported paths on failure,
 * which removes the new files and directory and leaves other slots intact. */
typedef int (*MMVmmWorkMember)(void *, const MMVxpMember *, const char *path);
MMVxpResult mm_vmm_work_stage_package(MMVmmWork *, MMU32 slot, struct MMVmmPackage *, MMVmmWorkMember, void *context);

typedef struct MMVmmStagedPackage
{
    const char *directory;
    const struct MMVxpFiles *files;
} MMVmmStagedPackage;

/* Publish the sorted member catalogue and UTF-8 directory after extraction.
 * Both are borrowed from the workspace until close. Failure leaves the
 * output and prior slots untouched. */
MMVxpResult mm_vmm_work_stage_package_catalog(MMVmmWork *, MMU32 slot, struct MMVmmPackage *, MMVmmStagedPackage *);

typedef struct MMVmmMovieAdmission
{
    MMMovieWorkingArchive archive;
    MMVmmDependencyList *dependencies;
} MMVmmMovieAdmission;

typedef struct MMVmmAdmissionServices
{
    void *context;
    const char *prefix;
    MMVmmCatalogMode catalog_mode;
    /* Optional. Borrow the returned path through staging. A null path on
     * success selects the native temporary directory. */
    MMVmmResult (*workspace_parent)(void *, const char **);
    /* A writable catalogue resolves before staging and receives no workspace.
     * A private catalogue receives the workspace after the movie is ready. */
    MMVmmResult (*packages)(void *, const MMVmmDependencyList *, MMVmmWork *);
} MMVmmAdmissionServices;

/* Open a retained bundle, resolve packages through the supplied policy, and
 * stage its working movie. An edited movie reuses the original bundle's
 * declarations and borrows edited_movie as the result path. Its owner must
 * outlive the admission being opened. Other paths live in the returned
 * workspace. Plain probes return MM_VMM_NOT_BUNDLE. Failure
 * releases native staging and leaves the output untouched. Initialize the
 * output to zero before first use. A successful admission replaces the
 * previous workspace and dependencies together. */
MMVmmResult mm_vmm_admit_movie(const char *source, int required, const char *edited_movie,
                               const MMVmmAdmissionServices *, MMVmmMovieAdmission *);
void mm_vmm_admission_close(MMVmmMovieAdmission *);

#ifdef __cplusplus
}
#endif
#endif
