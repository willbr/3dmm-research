/* Licensed under the MIT License. */
#ifndef MM_V3DMM_VMM_FILE_H
#define MM_V3DMM_VMM_FILE_H
#include "mm/vmm_dependencies.h"
#include "mm/vmm_source.h"
#include "mm/vxp_zip.h"
#include "mm/movie_publish.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMVmmFileBundle
{
    MMVmmSource *source;
    MMVmmRetainedBundle ranges;
} MMVmmFileBundle;

/* Validate one native input. Required opens report an inaccessible input,
 * while probes treat it as a non-bundle. Success transfers the source for
 * the movie and a separate owned list whose embedded rows each retain the
 * source. Close the source and list independently. Failure leaves output
 * untouched and closes the input. */
MMVmmResult mm_vmm_open_retained_file(const char *path, MMU32 max_entries, int required, MMVmmFileBundle *);

/* Retain the whole UTF-8 file as a dependency. The list must release native
 * sources through mm_vmm_source_close. Failure leaves it unchanged. */
MMVmmResult mm_vmm_retain_archive_file(MMVmmDependencyList *, const char *name, const char *path);

typedef struct MMVmmPackage MMVmmPackage;
/* The ZIP and its failed slot are borrowed for the diagnostic call. */
typedef void (*MMVmmPackageError)(void *, MMVxpResult, MMZip *, MMU32 failed_slot);

/* Validate the retained VXP range using the default package budgets. The
 * owner keeps both the ZIP and its metadata alive until close. Failure
 * leaves output unchanged and reports ZIP diagnostics through the callback. */
MMVmmResult mm_vmm_package_open(const MMVmmRetainedDependency *, MMVmmPackage **,
                               MMVmmPackageError report, void *context);
const MMVxpPackage *mm_vmm_package_metadata(const MMVmmPackage *);
MMVxpResult mm_vmm_package_materialize(MMVmmPackage *, const char *directory,
                                      MMVxpMaterializeMember, void *context);
void mm_vmm_package_close(MMVmmPackage *);

/* Copy a validated input range or write a complete VMM to an unused UTF-8
 * staging path. A failed write removes its partial file. Bundle readers
 * borrow their inputs for the call. The archive array follows entry order,
 * with empty readers for external libraries. The caller publishes the file. */
MMVmmResult mm_vmm_copy_file(const char *path, const MMVmmReader *input);
MMVmmResult mm_vmm_write_file(const char *path, const MMVmmReader *movie, const MMVmmEntry *entries,
                              const MMVmmReader *archives, size_t count);

typedef struct MMVmmWriteHooks
{
    void *context;
    /* Optional filesystem identity check for the movie and each selected
     * embedded archive against the final destination. A nonzero result
     * prevents the write. Exact path matches are always rejected. */
    int (*same_file)(void *, const char *source, const char *destination);
    /* Optional storyboard inspection diagnostic. The ZIP, when present,
     * is borrowed for the callback. A failed slot may have no name. */
    MMVmmPackageError package_error;
} MMVmmWriteHooks;

/* Borrow the list of native sources and open every selected range before
 * creating a new output. A replacement, if supplied, filters old
 * storyboard packages and appends the new one. Hooks may be NULL. */
MMVmmResult mm_vmm_write_retained_file(const char *path, const MMVmmReader *movie,
                                      const MMVmmDependencyList *, const MMVmmRetainedDependency *replacement,
                                      const MMVmmWriteHooks *);

/* Write the native movie and retained dependencies into a reserved candidate
 * while checking aliases against the final destination. The caller owns the
 * staging location and publishes only after this returns MM_VMM_OK. */
MMVmmResult mm_vmm_write_movie_candidate(const char *movie, const char *candidate, const char *destination,
                                         const MMVmmDependencyList *, const MMVmmRetainedDependency *replacement,
                                         const MMVmmWriteHooks *);

/* Reserve, write and replace the destination in one native transaction.
 * write_result receives the candidate writer's result, or MM_VMM_OK if
 * staging stopped before the writer ran. */
MMMoviePublishResult mm_vmm_publish_movie(const char *movie, const char *destination, const MMVmmDependencyList *,
                                           const MMVmmRetainedDependency *replacement, const MMVmmWriteHooks *,
                                           MMVmmResult *write_result);

#ifdef __cplusplus
}
#endif
#endif
