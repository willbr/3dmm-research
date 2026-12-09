#ifndef MM_PREVIEW_SCENE_SOUND_H
#define MM_PREVIEW_SCENE_SOUND_H

#include "caption_scene.h"
#include "frame_sound.h"
#include "movie_sound_schedule.h"
#include "preview_media.h"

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
    MMI32 frame, kind, delay_ticks; /* Movie clock ticks at 60 Hz. */
} MMPreviewScenePause;

typedef int MMPreviewCueSink(void *, const MMPreviewCue *);
typedef int MMPreviewSoundPlay(void *, const MMPreviewCue *, MMAudioCounter offset);

typedef struct MMPreviewSceneSoundServices
{
    void *context;
    int (*actors)(void *, void *output, MMPreviewCueSink *);
    MMPreviewSoundPlay *play;
} MMPreviewSceneSoundServices;

int mm_preview_scene_sound_init(MMPreviewSceneSound *, const MMStorageAllocator *);
void mm_preview_scene_sound_clear(MMPreviewSceneSound *);
/* Appends copy the borrowed rows and return 1 or -1 for allocation failure. */
int mm_preview_scene_sound_cue(MMPreviewSceneSound *, const MMPreviewCue *);
int mm_preview_scene_sound_pause(MMPreviewSceneSound *, MMI32 frame, MMI32 kind, MMI32 delay_ticks);
/* Playback order and pause selection use the shared frame-sound evaluator.
 * Current-frame actor cues are borrowed from the host via a synchronous sink.
 * A null play callback evaluates waits without dispatching any cues. */
int mm_preview_scene_sound_enter(MMPreviewSceneSound *, MMI32 frame, int restore_music, double fps,
                                 const MMPreviewSceneSoundServices *, MMPolledFrameWait *);

const MMPreviewCue *mm_preview_scene_sound_cues(const MMPreviewSceneSound *);
const MMPreviewScenePause *mm_preview_scene_sound_pauses(const MMPreviewSceneSound *);

typedef struct MMPreviewPresentation
{
    MMPreviewSceneSound *sound;
    MMCaptionScene *captions;
} MMPreviewPresentation;

void mm_preview_presentation_clear(MMPreviewPresentation *);
MMPreviewOwnedPresentationOutput mm_preview_presentation_output(MMPreviewPresentation *);

typedef struct MMPreviewSoundAnalysis
{
    void *context;
    const MMCaptionFonts *fonts;
    int (*scene)(void *, size_t, MMMovieTimingRange *, const MMPreviewOwnedPresentationOutput *);
    int (*cue)(void *, const MMPreviewCue *, MMMovieAudioTiming *);
} MMPreviewSoundAnalysis;
/* Build the remaining scenes from a synchronous presentation reader and a
 * media timing reader. Both return positive on success and borrow their
 * arguments for the call. The builder owns presentation scratch, calculates
 * holds and orders cues with their origin scene. Failure leaves the completed
 * scene prefix. Optional layout_status receives the caption error or zero. */
int mm_preview_sound_schedule_extend(MMMovieSoundSchedule *, size_t count, const MMPreviewSoundAnalysis *,
                                     int *layout_status);

struct MMMovieSceneOrder;
struct MMMovieRangeJournal;
/* Stage or update cached timing using the common scene prefix. A change in
 * scene identity drops that scene and the suffix. Range edits reuse the
 * authored holds, cues, and media lengths. Results use MM_SOUND_REFRAME_*.
 * Staging always produces a detached owner on success. Updating preserves
 * the existing owner when its published inputs still match or on failure. */
int mm_preview_sound_schedule_stage(const MMMovieSoundSchedule *, double fps, const struct MMMovieSceneOrder *,
                                    const struct MMMovieRangeJournal *, MMMovieSoundSchedule **);
int mm_preview_sound_schedule_update(MMMovieSoundSchedule **, const struct MMMovieSceneOrder *,
                                     const struct MMMovieRangeJournal *);

void mm_preview_timing_cue(MMMovieTimingCue *, const MMPreviewCue *, const MMMovieAudioTiming *);
MMPreviewCue mm_preview_timing_native_cue(const MMMovieTimingCue *);
/* Emit the active voices in submission order with their 48 kHz playback
 * offsets. The callback borrows the cue and its queue flag reflects the
 * resumed lane. Returns 1 on success, 0 on rejection or -1 on allocation
 * failure. A rejected cue stops submission. */
int mm_preview_sound_resume(const MMMovieSoundSchedule *, size_t scene, double frame, void *,
                             MMPreviewSoundPlay *);

#ifdef __cplusplus
}
#endif
#endif
