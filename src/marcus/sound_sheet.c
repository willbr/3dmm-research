#include "sound_sheet.h"
#include "actor_names.h"
#include "mm/movie_scene_journal.h"
#include "mm/movie_title.h"
#include "mm/native_text.h"
#include "mm/preview_scene_sound.h"
#include "mm/preview_session.h"
#include "sdl_movie_audio.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct MarcusSoundSheetTrackName
{
    char name[sizeof(((MarcusSoundTrack *)0)->name)];
} MarcusSoundSheetTrackName;

typedef struct MarcusSoundSheetCueNames
{
    char name[sizeof(((MarcusSound *)0)->name)];
    char owner[sizeof(((MarcusSound *)0)->owner)];
} MarcusSoundSheetCueNames;

static int append_label(char *label, size_t capacity, const char *text)
{
    size_t offset = strlen(label), length = strlen(text), count = length;
    if (count >= capacity - offset)
    {
        count = capacity - offset - 1;
        while (count && ((unsigned char)text[count] & 0xc0) == 0x80)
            --count;
    }
    memcpy(label + offset, text, count);
    label[offset + count] = 0;
    return count == length;
}

static const char *owner_name(int actor_sound, MMI32 actor, char *fallback, const MarcusSoundSheetNames *names)
{
    const char *name;
    if (!actor_sound)
        return "Scene";
    name = names->actor(names->context, actor);
    if (name)
        return name;
    sprintf(fallback, "Actor %ld", (long)actor);
    return fallback;
}

static void label_track(MarcusSoundSheetTrackName *label, const MMMovieSoundTrack *track, const MarcusSoundSheetNames *names)
{
    char fallback[32];
    const char *kind = track->style == MARCUS_SOUND_MUSIC ? "Music" : track->style == MARCUS_SOUND_SPEECH ? "Speech" :
                       track->style == MARCUS_SOUND_EFFECT ? "Effects" : "Sound";
    const char *owner = owner_name(track->actor_sound, track->actor, fallback, names);
    if (append_label(label->name, sizeof(label->name), owner) &&
        append_label(label->name, sizeof(label->name), " / "))
        append_label(label->name, sizeof(label->name), kind);
}

static int label_cue(MarcusSoundSheetCueNames *label, const MMMovieTimingCue *cue, const MarcusSoundSheetNames *names)
{
    char fallback[32];
    const char *name = "Stop / silence";
    if (!(cue->flags & MM_TIMING_SILENT))
    {
        const MMPreviewCue native = mm_preview_timing_native_cue(cue);
        name = NULL;
        if (!names->sound(names->context, &native, &name))
            return 0;
        if (!name)
        {
            sprintf(fallback, "Sound %lu", (unsigned long)cue->sound_number);
            name = fallback;
        }
    }
    append_label(label->name, sizeof(label->name), name);
    name = owner_name((cue->flags & MM_TIMING_ACTOR_SOUND) != 0, cue->actor, fallback, names);
    append_label(label->owner, sizeof(label->owner), name);
    return 1;
}

void marcus_sound_sheet_clear(MarcusSoundSheet *sheet)
{
    mm_movie_sound_sheet_dispose(&sheet->model);
    free(sheet->tracks);
    free(sheet->cues);
    sheet->tracks = NULL;
    sheet->cues = NULL;
}

static void *labels(size_t count, size_t width)
{
    return count && count <= (size_t)-1 / width ? calloc(count, width) : NULL;
}

int marcus_sound_sheet_build(MarcusSoundSheet *out, const MMMovieSoundSchedule *schedule, size_t scene,
                             const MarcusSoundSheetNames *names)
{
    MarcusSoundSheet next = {0};
    size_t i;
    if (scene >= mm_movie_sound_schedule_size(schedule))
        return MARCUS_SOUND_SHEET_FAILED;
    if (!mm_movie_sound_schedule_sheet(schedule, scene, &next.model))
        return MARCUS_SOUND_SHEET_MEMORY;
    next.tracks = (MarcusSoundSheetTrackName *)labels(next.model.track_count, sizeof(*next.tracks));
    next.cues = (MarcusSoundSheetCueNames *)labels(next.model.cue_count, sizeof(*next.cues));
    if ((next.model.track_count && !next.tracks) || (next.model.cue_count && !next.cues))
    {
        marcus_sound_sheet_clear(&next);
        return MARCUS_SOUND_SHEET_MEMORY;
    }
    for (i = 0; i < next.model.track_count; ++i)
        label_track(next.tracks + i, next.model.tracks + i, names);
    for (i = 0; i < next.model.cue_count; ++i)
        if (!label_cue(next.cues + i, &next.model.cues[i].source, names))
        {
            marcus_sound_sheet_clear(&next);
            return MARCUS_SOUND_SHEET_FAILED;
        }
    marcus_sound_sheet_clear(out);
    *out = next;
    return MARCUS_SOUND_SHEET_OK;
}

static const MMMovieSoundSchedule *schedule_view(const MarcusSoundScheduleRead *read)
{
    return read->staged ? read->staged : mm_preview_session_seek_schedule(read->session);
}

int marcus_sound_schedule_prepare(const MarcusSoundScheduleRead *read, int scene,
                                   MarcusExtendSoundSchedule *extend, void *context)
{
    size_t count;
    if (scene < 0 || (size_t)scene >= read->order->count)
        return 0;
    count = (size_t)scene + 1;
    if (mm_movie_sound_schedule_size(schedule_view(read)) >= count)
        return 1;
    return extend(context, read->staged, read->order, read->ranges, count) > 0;
}

static int timing_overrides(const MarcusSoundSheetRead *read)
{
    const MMMovieActorMembership *members;
    MMU32 i;
    if (read->sounds->count || read->captions->count || read->tracks->count ||
        read->members->count != read->members->additions)
        return 1;
    members = mm_movie_membership_journal_data(read->members);
    for (i = 0; i < read->members->count; ++i)
        if (members[i].kind == MM_MOVIE_ACTOR_PASTED && members[i].membership == MM_ACTOR_MEMBERSHIP_ADDED)
            return 1;
    return 0;
}

typedef struct LiveSheetNames
{
    MMPreviewSession *session;
    const MarcusActorNames *actors;
    MMMovieTitle title;
    char utf8[MM_STRING_UTF8_MAX + 1];
} LiveSheetNames;

static const char *live_actor_name(void *context, MMI32 actor)
{
    const LiveSheetNames *names = context;
    return names->actors ? marcus_actor_names_get(names->actors, actor, NULL) : NULL;
}

static int live_sound_name(void *context, const MMPreviewCue *cue, const char **out)
{
    LiveSheetNames *names = context;
    const void *text;
    size_t bytes;
    *out = NULL;
    if (!mm_preview_session_sound_title(names->session, cue, &names->title))
        return 1;
    text = mm_movie_title_text(&names->title);
    /* The narrow preview codec has already supplied the display bytes. */
    if (names->title.unit == 1)
        *out = text;
    else if (mm_string_text_utf8(mm_native_text_host(), text, names->title.count, names->title.unit,
                                 names->utf8, sizeof(names->utf8) - 1, &bytes) > 0)
    {
        names->utf8[bytes] = 0;
        *out = names->utf8;
    }
    return 1;
}

int marcus_sound_sheet_prepare(MarcusSoundSheet *sheet, const MarcusSoundSheetRead *read, int scene,
                               MarcusExtendSoundSchedule *extend, void *context)
{
    LiveSheetNames live;
    MarcusSoundSheetNames names = {NULL, live_actor_name, live_sound_name};
    marcus_sound_sheet_clear(sheet);
    /* Defer carried sounds for an empty new scene until the base analysis finishes. */
    if (read->defer_new_scene && (size_t)scene >= read->base_scene_count && !timing_overrides(read) &&
        mm_movie_sound_schedule_size(schedule_view(&read->schedule)) < read->base_scene_count)
        return MARCUS_SOUND_SHEET_OK;
    if (marcus_sound_schedule_prepare(&read->schedule, scene, extend, context) <= 0)
        return MARCUS_SOUND_SHEET_FAILED;
    live.session = read->schedule.session;
    live.actors = read->actors;
    names.context = &live;
    return marcus_sound_sheet_build(sheet, schedule_view(&read->schedule), (size_t)scene, &names);
}

const MMMovieSoundSheetCue *marcus_sound_sheet_cue(const MarcusSoundSheet *sheet, int index)
{
    return index >= 0 && (size_t)index < sheet->model.cue_count ? sheet->model.cues + index : NULL;
}

int marcus_sound_sheet_sound(const MarcusSoundSheet *sheet, int index, MarcusSound *out)
{
    const MMMovieSoundSheetCue *extent = marcus_sound_sheet_cue(sheet, index);
    const MMMovieTimingCue *cue;
    if (!extent || !out)
        return 0;
    cue = &extent->source;
    memset(out, 0, sizeof(*out));
    memcpy(out->name, sheet->cues[index].name, sizeof(out->name));
    memcpy(out->owner, sheet->cues[index].owner, sizeof(out->owner));
    out->track = (int)extent->track;
    out->carried = extent->carried;
    out->origin_scene = (int)extent->origin_scene;
    out->origin_frame = extent->origin_frame;
    out->frame = extent->frame;
    out->timeline_frame = extent->timeline_frame;
    out->end_frame = extent->end_frame;
    out->actor_id = cue->actor;
    out->source_id = cue->source;
    out->style = cue->style;
    out->volume = cue->volume;
    out->motion_cel = cue->motion_cel;
    out->chunk = cue->sound_number;
    out->child = cue->child;
    out->actor_sound = (cue->flags & MM_TIMING_ACTOR_SOUND) != 0;
    out->loop = (cue->flags & MM_TIMING_LOOP) != 0;
    out->queue = (cue->flags & MM_TIMING_QUEUE) != 0;
    out->silent = (cue->flags & MM_TIMING_SILENT) != 0;
    out->motion = (cue->flags & MM_TIMING_MOTION) != 0;
    return 1;
}

static const MMMovieSoundTrack *sheet_track_at(const MarcusSoundSheet *sheet, int index)
{
    if (!sheet || index < 0 || (size_t)index >= sheet->model.track_count)
        return NULL;
    return sheet->model.tracks + index;
}

int marcus_sound_sheet_track(const MarcusSoundSheet *sheet, int index, MarcusSoundTrack *out)
{
    const MMMovieSoundTrack *track = sheet_track_at(sheet, index);
    if (!out || !track)
        return 0;
    memset(out, 0, sizeof(*out));
    memcpy(out->name, sheet->tracks[index].name, sizeof(out->name));
    out->actor_sound = track->actor_sound;
    out->actor_id = track->actor;
    out->style = track->style;
    out->cue_count = (int)track->cue_count;
    return 1;
}

static MMAudioCounter mix_lane(const MMMovieSoundTrack *track)
{
    return mm_movie_audio_lane(track->actor_sound, track->actor, track->style);
}

int marcus_sound_mix_track(const MarcusSoundSheet *sheet, MMI32 scene, int index,
                           MMSdlMovieAudio *audio, MarcusSoundTrack *out)
{
    if (scene < 0 || !marcus_sound_sheet_track(sheet, index, out))
        return 0;
    mm_sdl_movie_audio_track_mix(audio, mix_lane(sheet->model.tracks + index), &out->muted, &out->solo, &out->audible);
    return 1;
}

int marcus_sound_mix_set(const MarcusSoundSheet *sheet, MMI32 scene, int index, MMSdlMovieAudio *audio, int muted, int solo)
{
    const MMMovieSoundTrack *track = sheet_track_at(sheet, index);
    if (scene < 0 || !track || (muted != 0 && muted != 1) || (solo != 0 && solo != 1))
        return MARCUS_SOUND_MIX_INVALID;
    return mm_sdl_movie_audio_set_mix(audio, mix_lane(track), muted, solo) ? MARCUS_SOUND_MIX_OK : MARCUS_SOUND_MIX_MEMORY;
}

int marcus_sound_sheet_last(const MarcusSoundSheet *sheet, long frame, int style)
{
    size_t row = sheet->model.cue_count;
    while (row)
    {
        const MMMovieSoundSheetCue *cue = sheet->model.cues + --row;
        if (!(cue->source.flags & MM_TIMING_ACTOR_SOUND) && cue->frame == frame && cue->source.style == style)
            return row <= INT_MAX ? (int)row : -1;
    }
    return -1;
}
