#include "playback_scene.h"
#include <limits.h>

void marcus_playback_presentation_clear(MarcusPlaybackPresentation *presentation)
{
    mm_preview_scene_sound_clear(presentation->sound);
    mm_caption_scene_clear(presentation->captions);
}

static void reset_presentation(void *p)
{
    marcus_playback_presentation_clear(p);
}

static void presentation_transition(void *p, MMI32 kind)
{
    ((MarcusPlaybackPresentation *)p)->sound->transition = kind;
}

static int presentation_caption(void *p, MMPreviewOwnedCaption *caption)
{
    return mm_caption_scene_take(((MarcusPlaybackPresentation *)p)->captions, caption);
}

static int presentation_pause(void *p, MMI32 frame, MMI32 kind, MMI32 duration)
{
    return mm_preview_scene_sound_pause(((MarcusPlaybackPresentation *)p)->sound, frame, kind, duration);
}

static int presentation_cue(void *p, const MMPreviewCue *cue)
{
    return mm_preview_scene_sound_cue(((MarcusPlaybackPresentation *)p)->sound, cue);
}

MMPreviewOwnedPresentationOutput marcus_playback_presentation_output(MarcusPlaybackPresentation *presentation)
{
    MMPreviewOwnedPresentationOutput out = {
        NULL, reset_presentation, presentation_transition, presentation_caption, presentation_pause, presentation_cue};
    out.context = presentation;
    return out;
}

int marcus_playback_scene_timing_range(const MarcusScene *scene, MMMovieTimingRange *range)
{
#if ULONG_MAX > 0xffffffffUL
    if (scene->chunk > 0xffffffffUL || scene->first_frame < (-2147483647L - 1) ||
        scene->first_frame > 2147483647L || scene->last_frame < (-2147483647L - 1) ||
        scene->last_frame > 2147483647L)
        return 0;
#endif
    range->chunk = (MMU32)scene->chunk;
    range->first = (MMI32)scene->first_frame;
    range->last = (MMI32)scene->last_frame;
    return 1;
}

typedef struct TimingRead
{
    const MarcusPlaybackPresentation *scene;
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
    result->milliseconds = pause->milliseconds;
}

int marcus_playback_presentation_timing(const MarcusPlaybackPresentation *scene, const MMCaptionFonts *fonts,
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
    input.caption_count = scene->captions->count;
    input.pause_count = scene->sound->pause_count;
    status = mm_movie_timing_holds_collect(timing, &input);
    return status == MM_SOUND_COLLECT_MEMORY ? MM_CAPTION_RUNS_MEMORY : reader.layout_status;
}
