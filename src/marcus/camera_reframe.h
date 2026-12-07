#ifndef MARCUS_CAMERA_REFRAME_H
#define MARCUS_CAMERA_REFRAME_H

#include "player.h"
#include "mm/types.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

struct MMPreviewSession;
struct MMMovieSourceIds;
struct MMMovieActorTrackJournal;
struct MMMoviePoseJournal;
struct MarcusEventFiles;
struct MMPreviewFrameActorDiagnostics;

typedef struct MarcusReframeRequest
{
    struct MMPreviewSession *session;
    struct MMMovieSourceIds *sources;
    const MarcusScene *scenes;
    size_t scene_count;
    unsigned long document;
    MMI32 frame, retail_source;
    MMU32 camera;
} MarcusReframeRequest;

typedef struct MarcusReframeDraft
{
    struct MMMovieActorTrackJournal *tracks;
    struct MMMoviePoseJournal *poses;
} MarcusReframeDraft;

typedef struct MarcusReframeHost
{
    void *context;
    int (*cancel_previews)(void *);
    /* The host owns the private journals until commit or return. */
    int (*begin)(void *, MarcusReframeDraft *);
    /* Installs the staged tracks and poses as one edit in the current session. */
    int (*commit)(void *, MMU32 scene);
    const struct MarcusEventFiles *files;
    const struct MMPreviewFrameActorDiagnostics *diagnostics;
} MarcusReframeHost;

enum
{
    MARCUS_REFRAME_FAILED = -1, MARCUS_REFRAME_VIEW = -2, MARCUS_REFRAME_CAMERA = -3,
    MARCUS_REFRAME_SOURCE = -4, MARCUS_REFRAME_MEMORY = -5
};

/* Returns an MM_SCENE_REFRAME status or one of the negative results above.
 * Host callbacks do not unwind through the controller. */
int marcus_reframe_scene(const MarcusReframeRequest *, const MarcusImage *, const MarcusReframeHost *);

#ifdef __cplusplus
}
#endif
#endif
