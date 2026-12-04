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
#include "live_edits.h"
#include "mm/preview.h"

class MarcusPreviewMounts
{
    MarcusPreviewMountSnapshot snapshot{};

  public:
    MarcusPreviewMounts() = default;
    MarcusPreviewMounts(const MarcusPreviewMounts &) = delete;
    MarcusPreviewMounts &operator=(const MarcusPreviewMounts &) = delete;
    ~MarcusPreviewMounts() { marcus_preview_mounts_dispose(&snapshot); }

    void Capture(const MM::Preview &preview, const MMMovieSourceIds &ids)
    {
        using FileLease = std::shared_ptr<MarcusMovieFile>;
        if (!marcus_preview_mounts_capture(&snapshot, &preview.NativeSession(), &ids,
            [](const void *file) noexcept -> void * { return new (std::nothrow) FileLease(MarcusEditFile::File(file)); },
            [](void *lease) noexcept { delete static_cast<FileLease *>(lease); }))
            throw std::bad_alloc();
    }
    const MarcusTimingMount *Data() const { return snapshot.mounts; }
    MMU32 Count() const { return snapshot.count; }
};
#endif

#endif
