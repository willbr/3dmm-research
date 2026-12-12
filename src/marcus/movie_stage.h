/* Licensed under the MIT License. */
#ifndef MARCUS_MOVIE_STAGE_H
#define MARCUS_MOVIE_STAGE_H
#include "mm/vmm_work.h"

#ifdef __cplusplus
extern "C" {
#endif

enum
{
    MARCUS_WORKING_MOVIE, MARCUS_WORKING_BOARD, MARCUS_WORKING_TIMING, MARCUS_WORKING_PREVIEW,
    MARCUS_WORKING_POSTER, MARCUS_WORKING_RECORDING
};
typedef struct MarcusWorkingFile
{
    MMVmmWork *work;
    const char *path;
} MarcusWorkingFile;

/* Reserve a private file, optionally filled with an exact writable copy.
 * Paths are UTF-8. A null parent uses the native temporary directory. A null
 * leaf uses the default for the kind. Failure leaves the output unchanged.
 * On success the caller owns work and borrows path. */
MMVmmResult marcus_stage_open(int kind, const char *parent, const char *leaf, const char *source, MarcusWorkingFile *);

struct MarcusFileLease;
/* The returned lease owns the staged file and its workspace. Failure leaves
 * the output unchanged. */
MMVmmResult marcus_stage_lease(int kind, const char *parent, const char *leaf, const char *source,
                               struct MarcusFileLease **);

#ifdef __cplusplus
}
#endif
#endif
