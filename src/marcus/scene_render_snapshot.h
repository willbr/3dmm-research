#ifndef MARCUS_SCENE_RENDER_SNAPSHOT_H
#define MARCUS_SCENE_RENDER_SNAPSHOT_H

#include "journal_owner.h"
#include "timing_request.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusSceneRenderSnapshot MarcusSceneRenderSnapshot;
struct MMPreviewSession;
struct MMMovieSourceIds;

typedef struct MarcusSceneRenderFiles
{
    const char *base, *fonts, *request;
    const MarcusFileLease *movie, *content, *request_file;
} MarcusSceneRenderFiles;

enum { MARCUS_RENDER_SNAPSHOT_OK, MARCUS_RENDER_SNAPSHOT_MEMORY, MARCUS_RENDER_SNAPSHOT_WRITE };
/* Copy paths, retain file leases and serialize the scene before returning.
 * The caller keeps the source files and journals live during this call. */
MarcusSceneRenderSnapshot *marcus_scene_render_snapshot_create(const MarcusSceneRenderFiles *, const MarcusWorkerScene *,
    const struct MMPreviewSession *, const struct MMMovieSourceIds *, int geometry_only, int *status);
MarcusSceneRenderSnapshot *marcus_scene_render_snapshot_pin(MarcusSceneRenderSnapshot *);
void marcus_scene_render_snapshot_release(MarcusSceneRenderSnapshot *);
const char *marcus_scene_render_base(const MarcusSceneRenderSnapshot *);
const char *marcus_scene_render_fonts(const MarcusSceneRenderSnapshot *);
const char *marcus_scene_render_request(const MarcusSceneRenderSnapshot *);

#ifdef __cplusplus
}
#include <memory>
using MarcusSceneRenderRef = std::unique_ptr<MarcusSceneRenderSnapshot, decltype(&marcus_scene_render_snapshot_release)>;
#endif
#endif
