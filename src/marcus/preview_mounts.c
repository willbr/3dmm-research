#include "preview_mounts.h"
#include "mm/preview_session.h"
#include <stdlib.h>
#include <string.h>

void marcus_preview_mounts_dispose(MarcusPreviewMountSnapshot *snapshot)
{
    MMU32 i;
    for (i = 0; i < snapshot->count; ++i)
        if (snapshot->leases[i])
            snapshot->release(snapshot->leases[i]);
    free(snapshot->leases);
    free(snapshot->paths);
    free(snapshot->mounts);
    memset(snapshot, 0, sizeof(*snapshot));
}

static int copy_paths(MarcusPreviewMountSnapshot *snapshot, const MMPreviewSession *session)
{
    const size_t count = session->mount_count;
    MMU32 i;
    MMI32 source;
    const char *path;
    char *next;
    size_t bytes, total = 0;
    if (!count)
        return 1;
    if (count > (size_t)-1 / sizeof(*snapshot->mounts) || count > (size_t)-1 / sizeof(*snapshot->leases))
        return 0;
    for (i = 0; i < session->mount_count; ++i)
    {
        if (!mm_preview_session_content_at(session, i, &source, &path, &bytes) || bytes >= (size_t)-1 - total)
            return 0;
        total += bytes + 1;
    }
    snapshot->paths = malloc(total);
    snapshot->mounts = malloc(count * sizeof(*snapshot->mounts));
    snapshot->leases = calloc(count, sizeof(*snapshot->leases));
    if (!snapshot->paths || !snapshot->mounts || !snapshot->leases)
        return 0;
    snapshot->count = session->mount_count;
    next = snapshot->paths;
    for (i = 0; i < snapshot->count; ++i)
    {
        MarcusTimingMount *mount = snapshot->mounts + i;
        if (!mm_preview_session_content_at(session, i, &mount->source, &path, &bytes))
            return 0;
        memcpy(next, path, bytes);
        next[bytes] = 0;
        mount->path = next;
        next += bytes + 1;
    }
    return 1;
}

int marcus_preview_mounts_capture(MarcusPreviewMountSnapshot *snapshot, const MMPreviewSession *session,
                                  const MMMovieSourceIds *ids, void *(*pin)(const void *), void (*release)(void *))
{
    MarcusPreviewMountSnapshot staged = {0};
    MMU32 i;
    void *file;
    staged.release = release;
    if (!copy_paths(&staged, session))
        goto failed;
    for (i = 0; i < staged.count; ++i)
        if (mm_movie_source_ids_find(ids, staged.mounts[i].source, &file) && file && !(staged.leases[i] = pin(file)))
            goto failed;
    marcus_preview_mounts_dispose(snapshot);
    *snapshot = staged;
    return 1;
failed:
    marcus_preview_mounts_dispose(&staged);
    return 0;
}
