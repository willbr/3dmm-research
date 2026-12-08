#ifndef MARCUS_FRAME_PREVIEWS_H
#define MARCUS_FRAME_PREVIEWS_H
#include "player.h"
#include "preview_process.h"
#include "scene_render_snapshot.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusFramePreviewSource
{
    const char *movie, *resources, *content, *fonts, *argument;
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

/* A successful start takes the host lease and retains the movie file or
 * scene snapshot until join. Borrow any remaining source strings until
 * release. Cache callbacks run on the worker and must not unwind. */
MarcusFramePreviews *marcus_frame_preview_worker_start(const MarcusFramePreviewSource *, const MarcusFramePreviewHost *);

#ifdef __cplusplus
}
#include "movie_input.h"
#include "preview_cache.h"

// Model mode uses position.scene as the card ID and position.frame as the
// template chunk. Each model can report its own error.
MarcusFramePreviews *MarcusStartFramePreviews(const MarcusFileLease *movie, std::string resources,
    std::string content, int scene, bool cameras = false, bool models = false, MarcusPreviewCache cache = {},
    MarcusSceneRenderSnapshot *snapshot = nullptr);
#endif
#endif
