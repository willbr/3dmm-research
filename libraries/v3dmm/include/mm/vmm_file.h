/* Licensed under the MIT License. */
#ifndef MM_V3DMM_VMM_FILE_H
#define MM_V3DMM_VMM_FILE_H
#include "mm/vmm_wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Copy a validated input range or write a complete VMM to an unused UTF-8
 * staging path. A failed write removes its partial file. Bundle readers
 * borrow their inputs for the call. The archive array follows entry order,
 * with empty readers for external libraries. The caller publishes the file. */
MMVmmResult mm_vmm_copy_file(const char *path, const MMVmmReader *input);
MMVmmResult mm_vmm_write_file(const char *path, const MMVmmReader *movie, const MMVmmEntry *entries,
                              const MMVmmReader *archives, size_t count);

#ifdef __cplusplus
}
#endif
#endif
