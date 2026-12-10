/* Licensed under the MIT License. */
#ifndef MM_VMM_WORK_H
#define MM_VMM_WORK_H
#include "mm/vmm_wire.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMVmmWork MMVmmWork;

/* Reserve an exclusive working directory inside the supplied UTF-8
 * parent. Paths returned by this owner last until close. */
MMVmmWork *mm_vmm_work_create(const char *parent, const char *prefix, MMVmmResult *);
const char *mm_vmm_work_directory(const MMVmmWork *);
void mm_vmm_work_close(MMVmmWork *);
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
/* Reserve the directory for one synchronous package extraction. Record each
 * closed output before starting the next package. An extractor must remove
 * the outputs it has created if recording fails. */
const char *mm_vmm_work_package(MMVmmWork *, MMU32 index, MMVmmResult *);
int mm_vmm_work_record_member(MMVmmWork *, const char *leaf);

#ifdef __cplusplus
}
#endif
#endif
