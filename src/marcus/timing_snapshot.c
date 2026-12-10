#include "timing_snapshot.h"
#include "timing_analysis.h"
#include "timing_request.h"
#include "movie_fonts.h"
#include "mm/preview_frame.h"
#include "mm/preview_session.h"
#include "playback_scene.h"
#include <stdlib.h>

static int mount_source(void *context, MMI32 source, const char *path)
{
    return mm_preview_frame_file_mount(context, source, path) == MM_PREVIEW_SESSION_OK;
}

static int read_preference(const char *text, long maximum, int *out)
{
    char *end;
    const long value = strtol(text, &end, 10);
    if (end == text || *end || value < 0 || value > maximum)
        return 0;
    *out = (int)value;
    return 1;
}

int marcus_timing_snapshot_write(const char *movie, const char *resources, const char *request,
                                 const char *output, const char *rate, const char *modifier, const char *fonts)
{
    MarcusTimingSceneSnapshot snapshot = {0};
    const MMMovieRangeJournal ranges = {0};
    MarcusTimingAnalysis analysis;
    MMPreviewSession *session = NULL;
    MarcusBundledFonts *catalog = NULL;
    MarcusPlaybackRate settings;
    int written = 0;

    if (!read_preference(rate, 4, &settings.rate) || !read_preference(modifier, 2, &settings.modifier) ||
        mm_preview_frame_file_open(movie, resources, &session) != MM_PREVIEW_SESSION_OK)
        return 0;
    if (!marcus_timing_request_read(request, &snapshot, session, mount_source) ||
        mm_preview_session_timing_actors(session, &snapshot.members, &snapshot.tracks) <= 0 ||
        mm_preview_session_scene_sounds(session, &snapshot.sounds) <= 0 ||
        mm_preview_session_scene_captions(session, &snapshot.captions) <= 0)
        goto done;
    if (fonts && *fonts)
    {
        catalog = marcus_bundled_fonts_open(fonts, NULL);
        if (!catalog)
            goto done;
    }

    marcus_playback_apply_rate(session, &settings);
    analysis.order = &snapshot.order;
    analysis.ranges = &ranges;
    analysis.added = &snapshot.added;
    analysis.fonts = catalog;
    if (marcus_timing_analyze(session, NULL, snapshot.order.count, &analysis, NULL) == MM_SOUND_COLLECT_OK)
        written = marcus_timing_write_file(session, snapshot.order.count, output, MARCUS_TIMING_SNAPSHOT_LIMIT);
done:
    marcus_bundled_fonts_close(catalog);
    marcus_timing_request_dispose(&snapshot);
    mm_preview_frame_file_close(session);
    return written;
}
