#ifndef MARCUS_VMM_WORK_H
#define MARCUS_VMM_WORK_H
#include "mm/types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusVmmWork MarcusVmmWork;
enum { MARCUS_VMM_WORK_OK, MARCUS_VMM_WORK_MEMORY, MARCUS_VMM_WORK_DIRECTORY };

/* Reserve an exclusive working directory inside the supplied UTF-8
 * temporary directory. Paths returned by this owner last until close. */
MarcusVmmWork *marcus_vmm_work_create(const char *temporary, int *status);
void marcus_vmm_work_close(MarcusVmmWork *);
/* Track the movie destination before copying into it. */
const char *marcus_vmm_work_movie(MarcusVmmWork *);
/* Reserve the directory for one synchronous package extraction. Record each
 * closed output before starting the next package. An extractor must remove
 * the outputs it has created if recording fails. */
const char *marcus_vmm_work_package(MarcusVmmWork *, MMU32 index, int *status);
int marcus_vmm_work_record_member(MarcusVmmWork *, const char *leaf);

#ifdef __cplusplus
}
#endif
#endif
