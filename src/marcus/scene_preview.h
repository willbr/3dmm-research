#ifndef MARCUS_SCENE_PREVIEW_H
#define MARCUS_SCENE_PREVIEW_H

#include "preview_commands.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMPreviewSession;
typedef struct MarcusScenePreview MarcusScenePreview;

/* The owner keeps its native session and font provider on the calling thread.
 * Paths are borrowed for the call. Failure returns a printable diagnostic. */
MarcusScenePreview *marcus_scene_preview_open(const char *movie, const char *resources, const char *fonts,
                                              const char **failure);
void marcus_scene_preview_close(MarcusScenePreview *);
int marcus_scene_preview_apply(MarcusScenePreview *, const char *request, int scene);
/* Select or seek explicitly. Negative or invalid positions report an error. */
int marcus_scene_preview_select(MarcusScenePreview *, int scene);
int marcus_scene_preview_seek(MarcusScenePreview *, long frame);
const char *marcus_scene_preview_error(const MarcusScenePreview *);
struct MMPreviewSession *marcus_scene_preview_session(MarcusScenePreview *);
int marcus_scene_preview_selected(const MarcusScenePreview *);

int marcus_scene_preview_run(FILE *output, const char *movie, const char *resources, const char *fonts,
                             const char *request, int scene, int cameras, void *input, MarcusPreviewPositionRead);

#ifdef __cplusplus
}
#endif
#endif
