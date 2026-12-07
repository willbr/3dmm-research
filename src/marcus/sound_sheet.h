#ifndef MARCUS_SOUND_SHEET_H
#define MARCUS_SOUND_SHEET_H

#include "mm/movie_sound_schedule.h"
#include "player.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MarcusSoundSheetTrackName;
struct MarcusSoundSheetCueNames;
struct MMPreviewCue;
typedef struct MarcusSoundSheet
{
    MMMovieSoundSheet model;
    struct MarcusSoundSheetTrackName *tracks;
    struct MarcusSoundSheetCueNames *cues;
} MarcusSoundSheet;

typedef struct MarcusSoundSheetNames
{
    void *context;
    const char *(*actor)(void *, MMI32 id);
    /* Return success with a NULL name when the archive has no title. */
    int (*sound)(void *, const struct MMPreviewCue *, const char **name);
} MarcusSoundSheetNames;

enum { MARCUS_SOUND_SHEET_FAILED, MARCUS_SOUND_SHEET_OK, MARCUS_SOUND_SHEET_MEMORY };
/* Initialize to zero. Build replaces the entire sheet only on success.
 * Name callbacks borrow UTF-8 strings through the next callback. They must
 * not reenter or unwind through this operation. */
int marcus_sound_sheet_build(MarcusSoundSheet *, const MMMovieSoundSchedule *, size_t scene,
                             const MarcusSoundSheetNames *);

struct MMPreviewSession;
struct MarcusActorNames;
struct MMMovieSceneOrder;
struct MMMovieRangeJournal;
struct MMMovieSceneArchiveJournal;
struct MMMovieActorTrackJournal;
struct MMMovieActorMembershipJournal;
typedef struct MarcusSoundScheduleRead
{
    struct MMPreviewSession *session;
    const struct MMMovieSceneOrder *order;
    const struct MMMovieRangeJournal *ranges;
    MMMovieSoundSchedule *staged;
} MarcusSoundScheduleRead;

typedef int MarcusExtendSoundSchedule(void *, MMMovieSoundSchedule *, const struct MMMovieSceneOrder *,
                                      const struct MMMovieRangeJournal *, size_t scene_count);
int marcus_sound_schedule_prepare(const MarcusSoundScheduleRead *, int scene, MarcusExtendSoundSchedule *, void *);

typedef struct MarcusSoundSheetRead
{
    MarcusSoundScheduleRead schedule;
    size_t base_scene_count;
    const struct MMMovieSceneArchiveJournal *sounds, *captions;
    const struct MMMovieActorTrackJournal *tracks;
    const struct MMMovieActorMembershipJournal *members;
    int defer_new_scene;
    const struct MarcusActorNames *actors;
} MarcusSoundSheetRead;

/* Clear the previous selection's labels. An empty new scene may defer until
 * the base schedule is ready. Extend may install a new live schedule. */
int marcus_sound_sheet_prepare(MarcusSoundSheet *, const MarcusSoundSheetRead *, int scene,
                               MarcusExtendSoundSchedule *, void *context);

void marcus_sound_sheet_clear(MarcusSoundSheet *);
const MMMovieSoundSheetCue *marcus_sound_sheet_cue(const MarcusSoundSheet *, int index);
int marcus_sound_sheet_sound(const MarcusSoundSheet *, int index, MarcusSound *);
int marcus_sound_sheet_track(const MarcusSoundSheet *, int index, MarcusSoundTrack *);

struct MMSdlMovieAudio;
enum { MARCUS_SOUND_MIX_INVALID, MARCUS_SOUND_MIX_OK, MARCUS_SOUND_MIX_MEMORY };
/* A layer keeps its mixer identity when its row changes or leaves the sheet. */
int marcus_sound_mix_track(const MarcusSoundSheet *, MMI32 scene, int index, struct MMSdlMovieAudio *, MarcusSoundTrack *);
int marcus_sound_mix_set(const MarcusSoundSheet *, MMI32 scene, int index, struct MMSdlMovieAudio *, int muted, int solo);

/* Last scene-level cue at the given sheet frame and style, or -1. */
int marcus_sound_sheet_last(const MarcusSoundSheet *, long frame, int style);

#ifdef __cplusplus
}
#endif
#endif
