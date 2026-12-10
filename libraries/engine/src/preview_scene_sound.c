#include "mm/preview_scene_sound.h"
#include "mm/collections.h"
#include "mm/movie_scene_journal.h"
#include "mm/scene_data.h"
#include <stdlib.h>
#include <string.h>

static int append(MMCollectionStorage *storage, MMU32 width, MMU32 *count, const void *row)
{
    MMArray array = {0};
    array.storage = storage;
    array.width = width;
    array.count = *count;
    array.free_count = -1;
    storage->min_grow[0] = storage->buffers[0].capacity ? storage->buffers[0].capacity : 8 * width;
    if (mm_array_insert(&array, array.count, row, 1) != MM_STORAGE_OK)
        return -1;
    *count = array.count;
    return 1;
}

int mm_preview_scene_sound_init(MMPreviewSceneSound *scene, const MMStorageAllocator *allocator)
{
    scene->cue_count = scene->pause_count = scene->actor_count = 0;
    scene->transition = 0;
    return mm_storage_init(&scene->cues, allocator) == MM_STORAGE_OK &&
           mm_storage_init(&scene->pauses, allocator) == MM_STORAGE_OK &&
           mm_storage_init(&scene->actors, allocator) == MM_STORAGE_OK;
}

void mm_preview_scene_sound_clear(MMPreviewSceneSound *scene)
{
    mm_storage_dispose(&scene->cues);
    mm_storage_dispose(&scene->pauses);
    mm_storage_dispose(&scene->actors);
    scene->cue_count = scene->pause_count = scene->actor_count = 0;
    scene->transition = 0;
}

int mm_preview_scene_sound_cue(MMPreviewSceneSound *scene, const MMPreviewCue *cue)
{
    return append(&scene->cues, sizeof(*cue), &scene->cue_count, cue);
}

int mm_preview_scene_sound_pause(MMPreviewSceneSound *scene, MMI32 frame, MMI32 kind, MMI32 delay_ticks)
{
    MMPreviewScenePause pause;
    pause.frame = frame;
    pause.kind = kind;
    pause.delay_ticks = delay_ticks;
    return append(&scene->pauses, sizeof(pause), &scene->pause_count, &pause);
}

const MMPreviewScenePause *mm_preview_scene_sound_pauses(const MMPreviewSceneSound *scene)
{
    return (const MMPreviewScenePause *)scene->pauses.buffers[0].data;
}

const MMPreviewCue *mm_preview_scene_sound_cues(const MMPreviewSceneSound *scene)
{
    return (const MMPreviewCue *)scene->cues.buffers[0].data;
}

static void order_read(void *p, MMU32 index, MMPreviewCue *out)
{
    *out = ((const MMPreviewCue *)p)[index];
}

static void order_write(void *p, MMU32 index, const MMPreviewCue *cue)
{
    ((MMPreviewCue *)p)[index] = *cue;
}

static void order_scene_cues(MMPreviewSceneSound *scene, MMU32 number)
{
    MMPreviewCueOrder order = {NULL, 0, NULL, order_read, order_write};
    order.context = scene->cues.buffers[0].data;
    order.count = scene->cue_count;
    mm_preview_cues_sort(MM_SCENE_CHUNK, number, &order);
}

typedef struct FrameEntry
{
    MMPreviewSceneSound *scene;
    const MMPreviewSceneSoundServices *services;
} FrameEntry;

static int append_actor(void *p, const MMPreviewCue *cue)
{
    MMPreviewSceneSound *scene = p;
    return append(&scene->actors, sizeof(*cue), &scene->actor_count, cue);
}

static int collect_actors(void *p, size_t *count)
{
    FrameEntry *entry = p;
    const MMPreviewSceneSoundServices *services = entry->services;
    if (services->play && services->actors && !services->actors(services->context, entry->scene, append_actor))
        return 0;
    *count = entry->scene->actor_count;
    return 1;
}

static const MMPreviewCue *cue_at(const FrameEntry *entry, int actor, size_t row)
{
    const MMCollectionStorage *storage = actor ? &entry->scene->actors : &entry->scene->cues;
    return (const MMPreviewCue *)storage->buffers[0].data + row;
}

static void read_cue(void *p, int actor, size_t row, MMFrameSoundCue *out)
{
    const MMPreviewCue *cue = cue_at(p, actor, row);
    out->frame = cue->frame;
    out->style = cue->style;
    out->actor = cue->actor;
    out->queued = cue->queue;
    out->motion = cue->motion;
}

static int play_cue(void *p, int actor, size_t row, MMAudioCounter offset)
{
    const FrameEntry *entry = p;
    const MMPreviewSceneSoundServices *services = entry->services;
    return services->play(services->context, cue_at(entry, actor, row), offset);
}

static void read_pause(void *p, size_t row, MMI32 *frame, MMPolledFrameWait *out)
{
    const FrameEntry *entry = p;
    const MMPreviewScenePause *pause = mm_preview_scene_sound_pauses(entry->scene) + row;
    *frame = pause->frame;
    out->kind = pause->kind;
    out->milliseconds = (double)pause->delay_ticks * 1000.0 / MM_PLAYBACK_TICKS_PER_SECOND;
}

int mm_preview_scene_sound_enter(MMPreviewSceneSound *scene, MMI32 frame, int restore_music, double fps,
                                const MMPreviewSceneSoundServices *services, MMPolledFrameWait *wait)
{
    FrameEntry entry;
    MMFrameSoundServices reader;
    int status;
    entry.scene = scene;
    entry.services = services;
    reader.context = &entry;
    reader.scene_count = services->play ? scene->cue_count : 0;
    reader.pause_count = scene->pause_count;
    reader.actor_cues = collect_actors;
    reader.cue = read_cue;
    reader.play = play_cue;
    reader.pause = read_pause;
    status = mm_frame_sound_enter(frame, restore_music, fps, &reader, wait);
    scene->actor_count = 0;
    return status;
}

void mm_preview_presentation_clear(MMPreviewPresentation *presentation)
{
    mm_preview_scene_sound_clear(presentation->sound);
    mm_caption_scene_clear(presentation->captions);
}

static void reset_presentation(void *p)
{
    mm_preview_presentation_clear(p);
}

static void presentation_transition(void *p, MMI32 kind)
{
    ((MMPreviewPresentation *)p)->sound->transition = kind;
}

static int presentation_caption(void *p, MMPreviewOwnedCaption *caption)
{
    return mm_caption_scene_take(((MMPreviewPresentation *)p)->captions, caption);
}

static int presentation_pause(void *p, MMI32 frame, MMI32 kind, MMI32 delay_ticks)
{
    return mm_preview_scene_sound_pause(((MMPreviewPresentation *)p)->sound, frame, kind, delay_ticks);
}

static int presentation_cue(void *p, const MMPreviewCue *cue)
{
    return mm_preview_scene_sound_cue(((MMPreviewPresentation *)p)->sound, cue);
}

MMPreviewOwnedPresentationOutput mm_preview_presentation_output(MMPreviewPresentation *presentation)
{
    MMPreviewOwnedPresentationOutput out = {
        NULL, reset_presentation, presentation_transition, presentation_caption, presentation_pause, presentation_cue, NULL};
    out.context = presentation;
    return out;
}

typedef struct TimingRead
{
    const MMPreviewPresentation *scene;
    const MMCaptionFonts *fonts;
    int layout_status;
} TimingRead;

static void timing_caption(void *p, size_t row, MMMovieTimingCaption *result)
{
    const TimingRead *input = p;
    const MMCaptionSource *caption = &input->scene->captions->rows[row].source;
    result->first = caption->first;
    result->top = caption->layout.box.top;
    result->bottom = caption->layout.box.bottom;
    result->story = caption->story;
}

static int timing_height(void *p, size_t row, MMI32 *height)
{
    TimingRead *input = p;
    input->layout_status = mm_caption_scene_measure(&input->scene->captions->rows[row].source, input->fonts, height);
    return !input->layout_status;
}

static void timing_pause(void *p, size_t row, MMMovieTimingPause *result)
{
    const TimingRead *input = p;
    const MMPreviewScenePause *pause = mm_preview_scene_sound_pauses(input->scene->sound) + row;
    result->frame = pause->frame;
    result->kind = pause->kind;
    result->delay_ticks = pause->delay_ticks;
}

static int presentation_timing(const MMPreviewPresentation *scene, const MMCaptionFonts *fonts,
                               MMMovieTimingHolds *timing)
{
    TimingRead reader;
    MMMovieTimingPresentation input = {NULL, 0, 0, 0, timing_caption, timing_height, timing_pause};
    int status;
    reader.scene = scene;
    reader.fonts = fonts;
    reader.layout_status = 0;
    input.context = &reader;
    input.transition = scene->sound->transition;
    input.caption_count = fonts && fonts->face ? scene->captions->count : 0;
    input.pause_count = scene->sound->pause_count;
    status = mm_movie_timing_holds_collect(timing, &input);
    return status == MM_SOUND_COLLECT_MEMORY ? MM_CAPTION_RUNS_MEMORY : reader.layout_status;
}

typedef struct ScheduleRead
{
    const MMPreviewSoundAnalysis *source;
    MMPreviewPresentation presentation;
    int layout_status;
} ScheduleRead;

static int schedule_scene(void *p, size_t index, MMMovieTimingRange *range, MMMovieTimingHolds *holds, size_t *count)
{
    ScheduleRead *reader = p;
    const MMPreviewSoundAnalysis *source = reader->source;
    MMPreviewOwnedPresentationOutput output = mm_preview_presentation_output(&reader->presentation);
    output.reset(output.context);
    if (source->scene(source->context, index, range, &output) <= 0)
        return 0;
    reader->layout_status = presentation_timing(&reader->presentation, source->fonts, holds);
    if (reader->layout_status)
        return 0;
    order_scene_cues(reader->presentation.sound, range->chunk);
    *count = reader->presentation.sound->cue_count;
    return 1;
}

static int schedule_cue(void *p, size_t index, MMMovieTimingCue *out)
{
    const ScheduleRead *reader = p;
    const MMPreviewSoundAnalysis *source = reader->source;
    const MMPreviewCue *cue = mm_preview_scene_sound_cues(reader->presentation.sound) + index;
    MMMovieAudioTiming audio = {0};
    if (source->cue(source->context, cue, &audio) <= 0)
        return 0;
    mm_preview_timing_cue(out, cue, &audio);
    return 1;
}

int mm_preview_sound_schedule_extend(MMMovieSoundSchedule *schedule, size_t count,
                                     const MMPreviewSoundAnalysis *source, int *layout_status)
{
    MMPreviewSceneSound sound = {0};
    MMCaptionScene captions = {0};
    ScheduleRead reader;
    MMMovieSoundAnalysis input = {NULL, schedule_scene, schedule_cue};
    int status = MM_SOUND_COLLECT_MEMORY;
    if (layout_status)
        *layout_status = 0;
    if (mm_movie_sound_schedule_size(schedule) >= count)
        return MM_SOUND_COLLECT_OK;
    reader.source = source;
    reader.presentation.sound = &sound;
    reader.presentation.captions = &captions;
    reader.layout_status = 0;
    input.context = &reader;
    if (mm_preview_scene_sound_init(&sound, NULL) && mm_caption_scene_init(&captions))
        status = mm_movie_sound_schedule_extend(schedule, count, &input);
    mm_preview_scene_sound_clear(&sound);
    mm_caption_scene_dispose(&captions);
    if (layout_status)
        *layout_status = reader.layout_status;
    return status;
}

typedef struct SeekRanges
{
    const MMMovieSceneOrder *order;
    const MMMovieRangeJournal *ranges;
} SeekRanges;

static int seek_range(void *context, size_t index, MMMovieTimingRange *range)
{
    const SeekRanges *view = context;
    MMMovieSessionScene scene;
    if (!mm_movie_scene_order_at(view->order, view->ranges, (MMU32)index, &scene))
        return 0;
    range->chunk = scene.number;
    range->first = scene.first_frame;
    range->last = scene.last_frame;
    return 1;
}

static size_t seek_prefix(const MMMovieSoundSchedule *schedule, SeekRanges *view, int *changed)
{
    const size_t count = mm_movie_sound_schedule_size(schedule);
    MMMovieTimingRange before, after;
    size_t i;
    *changed = 0;
    for (i = 0; i < count && i < view->order->count; ++i)
    {
        mm_movie_sound_schedule_range(schedule, i, &before);
        seek_range(view, i, &after);
        if (before.chunk != after.chunk)
            break;
        if (before.first != after.first || before.last != after.last)
            *changed = 1;
    }
    *changed = *changed || i != count;
    return i;
}

int mm_preview_sound_schedule_stage(const MMMovieSoundSchedule *schedule, double fps, const MMMovieSceneOrder *order,
                                    const MMMovieRangeJournal *ranges, MMMovieSoundSchedule **out)
{
    SeekRanges view;
    MMMovieSoundSchedule *empty;
    size_t count;
    int changed;
    if (!schedule)
    {
        empty = mm_movie_sound_schedule_create(fps > 0 ? 1.0 / fps : 1.0 / 6);
        if (!empty)
            return MM_SOUND_REFRAME_MEMORY;
        *out = empty;
        return MM_SOUND_REFRAME_OK;
    }
    view.order = order;
    view.ranges = ranges;
    count = seek_prefix(schedule, &view, &changed);
    return mm_movie_sound_schedule_reframe_read(schedule, count, &view, seek_range, out);
}

int mm_preview_sound_schedule_update(MMMovieSoundSchedule **schedule, const MMMovieSceneOrder *order,
                                     const MMMovieRangeJournal *ranges)
{
    SeekRanges view;
    MMMovieSoundSchedule *replacement;
    size_t count;
    int changed, status;
    if (!*schedule)
        return MM_SOUND_REFRAME_OK;
    view.order = order;
    view.ranges = ranges;
    count = seek_prefix(*schedule, &view, &changed);
    if (!changed)
        return MM_SOUND_REFRAME_OK;
    status = mm_movie_sound_schedule_reframe_read(*schedule, count, &view, seek_range, &replacement);
    if (status == MM_SOUND_REFRAME_OK)
    {
        mm_movie_sound_schedule_destroy(*schedule);
        *schedule = replacement;
    }
    return status;
}

void mm_preview_timing_cue(MMMovieTimingCue *out, const MMPreviewCue *cue, const MMMovieAudioTiming *audio)
{
    memset(out, 0, sizeof(*out));
    out->frame = cue->frame;
    out->source = cue->source;
    out->actor = cue->actor;
    out->style = cue->style;
    out->volume = cue->volume;
    out->sound_type = cue->type;
    out->sound_number = cue->number;
    out->scene_type = cue->scene_type;
    out->scene_number = cue->scene_number;
    out->child = cue->child;
    out->motion_cel = cue->motion_cel;
    out->audio_kind = audio->kind;
    out->resolved_source = audio->source;
    out->resolved_type = audio->type;
    out->resolved_chunk = audio->number;
    out->seconds = audio->seconds;
    out->flags = (cue->actor_sound ? MM_TIMING_ACTOR_SOUND : 0) | (cue->loop ? MM_TIMING_LOOP : 0) |
                 (cue->queue ? MM_TIMING_QUEUE : 0) | (cue->silent ? MM_TIMING_SILENT : 0) |
                 (cue->motion ? MM_TIMING_MOTION : 0);
}

MMPreviewCue mm_preview_timing_native_cue(const MMMovieTimingCue *timing)
{
    MMPreviewCue cue;
    cue.frame = timing->frame;
    cue.source = timing->source;
    cue.actor = timing->actor;
    cue.style = timing->style;
    cue.volume = timing->volume;
    cue.motion_cel = timing->motion_cel;
    cue.type = timing->sound_type;
    cue.number = timing->sound_number;
    cue.scene_type = timing->scene_type;
    cue.scene_number = timing->scene_number;
    cue.child = timing->child;
    cue.actor_sound = (timing->flags & MM_TIMING_ACTOR_SOUND) != 0;
    cue.loop = (timing->flags & MM_TIMING_LOOP) != 0;
    cue.queue = (timing->flags & MM_TIMING_QUEUE) != 0;
    cue.silent = (timing->flags & MM_TIMING_SILENT) != 0;
    cue.motion = (timing->flags & MM_TIMING_MOTION) != 0;
    return cue;
}

int mm_preview_sound_resume(const MMMovieSoundSchedule *schedule, size_t scene, double frame, void *context,
                             MMPreviewSoundPlay *emit)
{
    MMScheduledResume *pending;
    size_t row, count, capacity = mm_movie_sound_schedule_sound_count(schedule, scene);
    int status = -1;
    if (!capacity)
        return 1;
    if (capacity > (size_t)-1 / sizeof(*pending))
        return -1;
    pending = malloc(capacity * sizeof(*pending));
    if (!pending)
        return -1;
    if (mm_movie_sound_schedule_resume(schedule, scene, frame, pending, &count))
    {
        status = 1;
        for (row = 0; row < count && status; ++row)
        {
            const MMScheduledResume *sound = pending + row;
            MMMovieTimingScene source;
            MMPreviewCue cue;
            mm_movie_sound_schedule_source(schedule, sound->scene, &source);
            cue = mm_preview_timing_native_cue(source.cues + sound->source_row);
            cue.queue = sound->queue;
            status = emit(context, &cue,
                          mm_frame_sound_cue_offset(mm_frame_sound_resume_samples(sound->seconds), cue.queue)) > 0;
        }
    }
    free(pending);
    return status;
}
