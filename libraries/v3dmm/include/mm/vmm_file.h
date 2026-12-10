/* Licensed under the MIT License. */
#ifndef MM_V3DMM_VMM_FILE_H
#define MM_V3DMM_VMM_FILE_H
#include "mm/native_input.h"
#include "mm/vmm_dependencies.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Open one native input and validate its bundle directory. Required opens
 * report an inaccessible input, while probes treat it as a non-bundle.
 * The input starts empty and is live during archive retention. On success
 * the caller keeps it open for the retained archive and movie ranges. On
 * failure the input is closed and the result is untouched. */
MMVmmResult mm_vmm_open_retained_file(const char *path, MMNativeInput *, MMU32 max_entries, int required,
                                     const MMVmmInputArchives *, MMVmmRetainedBundle *);

/* Copy a validated input range or write a complete VMM to an unused UTF-8
 * staging path. A failed write removes its partial file. Bundle readers
 * borrow their inputs for the call. The archive array follows entry order,
 * with empty readers for external libraries. The caller publishes the file. */
MMVmmResult mm_vmm_copy_file(const char *path, const MMVmmReader *input);
MMVmmResult mm_vmm_write_file(const char *path, const MMVmmReader *movie, const MMVmmEntry *entries,
                              const MMVmmReader *archives, size_t count);

typedef struct MMVmmRetainedInputs
{
    void *context;
    /* On success return an exact reader for the retained range and its
     * owned handle. On failure the callback cleans up any partial open. */
    MMVmmResult (*open)(void *, const MMVmmRetainedDependency *, void **handle, MMVmmReader *);
    void (*close)(void *, void *handle);
    int (*is_storyboard)(void *, const MMVmmRetainedDependency *, int *);
} MMVmmRetainedInputs;

/* Borrow the list and prepare every selected reader before creating the
 * output. A replacement, if supplied, filters old storyboard packages
 * and appends the new one. Close readers on success or failure. */
MMVmmResult mm_vmm_write_retained_file(const char *path, const MMVmmReader *movie,
                                      const MMVmmDependencyList *, const MMVmmRetainedDependency *replacement,
                                      const MMVmmRetainedInputs *);

#ifdef __cplusplus
}
#endif
#endif
