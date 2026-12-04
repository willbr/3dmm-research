#ifndef MARCUS_FRAME_PREVIEWS_H
#define MARCUS_FRAME_PREVIEWS_H
#include "player.h"
#include "preview_process.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusFramePreviewSource
{
    const char *movie, *resources, *content, *fonts, *argument;
    int scene, snapshot, cameras, models;
} MarcusFramePreviewSource;

typedef struct MarcusFramePreviewHost
{
    void *context;
    int (*load)(void *, MMU32 chunk, MarcusPreviewReply *);
    void (*store)(void *, MMU32 chunk, const MarcusPreviewPacket *);
    void (*release)(void *);
} MarcusFramePreviewHost;

/* A successful start takes the host lease and borrows the source strings
 * until release. Cache callbacks run on the worker and must not unwind. */
MarcusFramePreviews *marcus_frame_preview_worker_start(const MarcusFramePreviewSource *, const MarcusFramePreviewHost *);

#ifdef __cplusplus
}
#include "movie_input.h"
#include "preview_cache.h"

struct MarcusSceneRenderSnapshot;
// Model mode uses position.scene as the card ID and position.frame as the
// template chunk. Each model can report its own error.
MarcusFramePreviews *MarcusStartFramePreviews(std::shared_ptr<MarcusMovieFile> movie, std::string resources,
    std::string content, int scene, bool cameras = false, bool models = false, MarcusPreviewCache cache = {},
    std::shared_ptr<const MarcusSceneRenderSnapshot> snapshot = {});
#endif
#endif
