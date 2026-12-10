#ifndef MARCUS_PREVIEW_MOUNTS_H
#define MARCUS_PREVIEW_MOUNTS_H

#include "timing_request.h"
#include "mm/movie_source_ids.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMPreviewSession;
typedef struct MarcusPreviewMountSnapshot
{
    MarcusTimingMount *mounts;
    char *paths;
    void **leases;
    MMU32 count;
    void (*release)(void *);
} MarcusPreviewMountSnapshot;

/* Start with a zeroed snapshot. Capture copies paths and preserves session
 * order. The registry's file is borrowed for pin(), which returns an
 * independent lease or NULL on failure. Release can run on a worker.
 * Keep the session and registry stable during capture. Failure preserves
 * the previous snapshot. */
int marcus_preview_mounts_capture(MarcusPreviewMountSnapshot *, const struct MMPreviewSession *,
                                  const MMMovieSourceIds *, void *(*pin)(const void *), void (*release)(void *));
void marcus_preview_mounts_dispose(MarcusPreviewMountSnapshot *);

#ifdef __cplusplus
}
#endif

#endif
