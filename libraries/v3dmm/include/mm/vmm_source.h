/* Licensed under the MIT License. */
#ifndef MM_V3DMM_VMM_SOURCE_H
#define MM_V3DMM_VMM_SOURCE_H
#include "mm/native_input.h"
#include "mm/native_files.h"
#include "mm/vmm_wire.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMVmmSource MMVmmSource;

/* A source owns its UTF-8 filename. A named source defers opening until a
 * range is read. An open source keeps the same file even if its filename is
 * replaced. References can be retained and released on different threads. */
MMVmmSource *mm_vmm_source_named(const char *path);
MMVmmResult mm_vmm_source_open(const char *path, MMVmmSource **);
/* Open the regular file itself, rejecting a link at the leaf. */
MMVmmResult mm_vmm_source_open_nofollow(const char *path, MMVmmSource **);
MMVmmSource *mm_vmm_source_retain(MMVmmSource *);
void mm_vmm_source_close(void *);
const char *mm_vmm_source_path(const MMVmmSource *);
MMNativeFileMatch mm_vmm_source_match_path(const MMVmmSource *, const char *path);
/* Length of an open source. A named source has zero length until opened. */
MMWide mm_vmm_source_length(const MMVmmSource *);

typedef struct MMVmmSourceRange
{
    MMVmmSource *source;
    MMNativeInputRange bytes;
} MMVmmSourceRange;

/* Publish an owned range on success and leave the output untouched on
 * failure. The reader borrows the range until its owner closes it. */
MMVmmResult mm_vmm_source_open_range(MMVmmSource *, MMWide offset, MMWide length, MMVmmSourceRange *);
MMVmmReader mm_vmm_source_range_reader(MMVmmSourceRange *);
void mm_vmm_source_range_close(MMVmmSourceRange *);

#ifdef __cplusplus
}
#endif
#endif
