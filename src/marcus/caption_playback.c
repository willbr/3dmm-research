/* Licensed under the MIT License. */
#include "caption_playback.h"
#include "mm/caption_scene.h"
#include "mm/freetype_caption.h"
#include "mm/preview_frame.h"
#include "mm/preview_session.h"

int marcus_caption_install_draft(MMCaptionScene *captions, MMPreviewOwnedCaption *draft, MMCaptionFontHost *host)
{
    const MMCaptionFonts fonts = mm_caption_font_host_services(host);
    const int status = mm_caption_scene_draft_owned(captions, draft, &fonts);
    return mm_caption_font_host_memory_failed(host) ? MM_CAPTION_RUNS_MEMORY : status;
}

int marcus_caption_paint_frame(MMPreviewSession *session, MMPreviewImage *image, int authored,
                               const MMU32 *hidden, int editing, MMCaptionFontHost *host)
{
    MMCaptionFonts fonts;
    int status;
    if (!host)
        return mm_preview_frame_paint_captions(session, image, authored, hidden, editing, NULL);
    fonts = mm_caption_font_host_services(host);
    status = mm_preview_frame_paint_captions(session, image, authored, hidden, editing, &fonts);
    return mm_caption_font_host_memory_failed(host) ? MM_CAPTION_RUNS_MEMORY : status;
}

const char *marcus_caption_playback_error(int status)
{
    switch (status)
    {
    case MM_CAPTION_RUNS_BOUNDS: return "Caption bounds or text exceed the playback layout limits.";
    case MM_CAPTION_RUNS_FONT: return "Cannot open a movie caption font.";
    case MM_CAPTION_RUNS_MEASURE: return "Cannot measure a movie caption run.";
    case MM_CAPTION_RUNS_RASTER: return "Cannot rasterize a movie caption run.";
    case MM_CAPTION_RUNS_CARET: return "Cannot measure a movie caption caret.";
    case MM_CAPTION_RUNS_BUDGET: return "Movie caption runs exceed the 128 MiB scene budget.";
    case MM_CAPTION_SCENE_RASTER_METRICS: return "Cannot render a high-resolution caption glyph.";
    case MM_CAPTION_SCENE_RASTER_SOURCE: return "Cannot render a high-resolution caption run.";
    case MM_CAPTION_LAYOUT_STALLED: return "Caption layout did not advance.";
    default: return NULL;
    }
}
