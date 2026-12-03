#ifndef MM_PREVIEW_SCENE_SOUND_H
#define MM_PREVIEW_SCENE_SOUND_H

#include "frame_sound.h"
#include "preview_metadata.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMPreviewSceneSound
{
    MMCollectionStorage cues, pauses, actors;
    MMU32 cue_count, pause_count, actor_count;
    MMI32 transition;
} MMPreviewSceneSound;

typedef struct MMPreviewScenePause
{
    MMI32 frame, kind, milliseconds;
} MMPreviewScenePause;

typedef int MMPreviewCueSink(void *, const MMPreviewCue *);

typedef struct MMPreviewSceneSoundServices
{
    void *context;
    int (*actors)(void *, void *output, MMPreviewCueSink *);
    int (*play)(void *, const MMPreviewCue *, MMAudioCounter offset);
} MMPreviewSceneSoundServices;

int mm_preview_scene_sound_init(MMPreviewSceneSound *, const MMStorageAllocator *);
void mm_preview_scene_sound_clear(MMPreviewSceneSound *);
/* Appends copy the borrowed rows and return 1 or -1 for allocation failure. */
int mm_preview_scene_sound_cue(MMPreviewSceneSound *, const MMPreviewCue *);
int mm_preview_scene_sound_pause(MMPreviewSceneSound *, MMI32 frame, MMI32 kind, MMI32 milliseconds);
/* Playback order and pause selection use the shared frame-sound evaluator.
 * Current-frame actor cues are borrowed from the host via a synchronous sink.
 * A null play callback evaluates waits without dispatching any cues. */
int mm_preview_scene_sound_enter(MMPreviewSceneSound *, MMI32 frame, int restore_music, double fps,
                                 const MMPreviewSceneSoundServices *, MMPolledFrameWait *);

const MMPreviewCue *mm_preview_scene_sound_cues(const MMPreviewSceneSound *);
const MMPreviewScenePause *mm_preview_scene_sound_pauses(const MMPreviewSceneSound *);
void mm_preview_scene_sound_order_cues(MMPreviewSceneSound *, MMU32 scene_type, MMU32 scene);

#ifdef __cplusplus
}
#endif
#endif
