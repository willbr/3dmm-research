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
struct MarcusTrackJournalOwner;
struct MarcusPoseJournalOwner;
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

typedef struct MarcusReframeHost
{
    void *context;
    int (*cancel_previews)(void *);
    /* Install both journals as one edit and retain them on success. */
    int (*commit)(void *, struct MarcusTrackJournalOwner *, struct MarcusPoseJournalOwner *);
    const struct MMMovieActorTrackJournal *tracks;
    const struct MMMoviePoseJournal *poses;
    const char *temporary_parent;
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
