#ifndef MARCUS_FRAME_PREVIEWS_H
#define MARCUS_FRAME_PREVIEWS_H
#include "player.h"
#include "preview_cache.h"
#include "preview_process.h"
#include "scene_render_snapshot.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusFramePreviewSource
{
    const char *resources, *content;
    int scene, cameras, models;
    const MarcusFileLease *movie_file;
    MarcusSceneRenderSnapshot *snapshot;
} MarcusFramePreviewSource;

typedef struct MarcusFramePreviewHost
{
    void *context;
    int (*load)(void *, MMU32 chunk, MarcusPreviewReply *);
    void (*store)(void *, MMU32 chunk, const MarcusPreviewPacket *);
    void (*release)(void *);
} MarcusFramePreviewHost;

/* A successful start takes the optional host lease and retains the movie
 * file or scene snapshot until join. The source strings are copied.
 * Cache callbacks run on the worker and must not unwind. */
MarcusFramePreviews *marcus_frame_preview_worker_start(const MarcusFramePreviewSource *, const MarcusFramePreviewHost *);
/* Model mode uses position.scene as the card ID and position.frame as the
 * template chunk. A successful start takes the cache. */
MarcusFramePreviews *marcus_model_preview_worker_start(const MarcusFramePreviewSource *, MarcusPreviewCache *);

#ifdef __cplusplus
}
#endif
#endif
