/* Licensed under the MIT License. */
#ifndef MM_VMM_WORK_H
#define MM_VMM_WORK_H
#include "mm/vmm_wire.h"
#include "mm/vxp_package.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMVmmWork MMVmmWork;
struct MMVmmPackage;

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
/* Extract one validated package into a new directory for its authored slot.
 * The optional reporter receives each closed member's full UTF-8 path.
 * On success the paths last until close. Discard reported paths on failure,
 * which removes the new files and directory and leaves other slots intact. */
typedef int (*MMVmmWorkMember)(void *, const MMVxpMember *, const char *path);
MMVxpResult mm_vmm_work_stage_package(MMVmmWork *, MMU32 slot, struct MMVmmPackage *, MMVmmWorkMember, void *context);

#ifdef __cplusplus
}
#endif
#endif
