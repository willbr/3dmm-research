/* Licensed under the MIT License. */
#ifndef MM_V3DMM_VMM_FILE_H
#define MM_V3DMM_VMM_FILE_H
#include "mm/vmm_dependencies.h"
#include "mm/vmm_source.h"
#include "mm/vxp_zip.h"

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
    /* Optional filesystem check for each embedded archive selected for
     * writing. Return zero to reject its source as the destination. */
    int (*allow_archive)(void *, const char *source_path);
    /* Optional storyboard inspection diagnostic. The ZIP, when present,
     * is borrowed for the callback. A failed slot may have no name. */
    void (*package_error)(void *, MMVxpResult, MMZip *, MMU32 failed_slot);
} MMVmmWriteHooks;

/* Borrow the list of native sources and open every selected range before
 * creating a new output. A replacement, if supplied, filters old
 * storyboard packages and appends the new one. Hooks may be NULL. */
MMVmmResult mm_vmm_write_retained_file(const char *path, const MMVmmReader *movie,
                                      const MMVmmDependencyList *, const MMVmmRetainedDependency *replacement,
                                      const MMVmmWriteHooks *);

#ifdef __cplusplus
}
#endif
#endif
