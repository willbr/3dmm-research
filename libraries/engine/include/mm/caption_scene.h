#ifndef MM_CAPTION_SCENE_H
#define MM_CAPTION_SCENE_H

#include "caption_runs.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMCaptionSource
{
    MMCaptionInput layout;
    MMI32 first, end;
    MMU32 chunk, background;
    int story;
} MMCaptionSource;

typedef struct MMStoredCaption
{
    MMCaptionSource source;
    MMCaptionProperty *properties;
    MMCaptionRuns runs;
} MMStoredCaption;

typedef struct MMCaptionScene
{
    MMCaptionPresentation presentation;
    MMStoredCaption *rows, *draft;
    size_t count, capacity, mask_bytes;
} MMCaptionScene;

typedef int MMCaptionRead(const void *, size_t index, MMCaptionSource *);

int mm_caption_scene_init(MMCaptionScene *);
void mm_caption_scene_dispose(MMCaptionScene *);
void mm_caption_scene_clear(MMCaptionScene *);
/* Copy authored descriptors, text and formatting in scene order. The reader
 * lends its data through installation. Failure preserves the previous scene. */
int mm_caption_scene_load(MMCaptionScene *, size_t count, const void *, MMCaptionRead *);
struct MMPreviewOwnedCaption;
/* Take an authored caption during scene staging. Successful transfer zeros the
 * source, and failure leaves ownership with the decoder. */
int mm_caption_scene_take(MMCaptionScene *, struct MMPreviewOwnedCaption *);
int mm_caption_scene_publish(MMCaptionScene *, MMI32 frame);
void mm_caption_scene_clear_draft(MMCaptionScene *);
/* Replace the draft and lay it out against the scene's mask budget. A failed
 * draft leaves the authored rows intact and clears the draft preview. */
int mm_caption_scene_draft(MMCaptionScene *, const MMCaptionSource *, const MMCaptionFonts *);
/* Consume the owned row once allocation succeeds, including on layout failure. */
int mm_caption_scene_draft_owned(MMCaptionScene *, struct MMPreviewOwnedCaption *, const MMCaptionFonts *);
int mm_caption_scene_layout(MMCaptionScene *, MMStoredCaption *, const MMCaptionFonts *);
int mm_caption_scene_measure(const MMCaptionSource *, const MMCaptionFonts *, MMI32 *height);
MMStoredCaption *mm_caption_scene_row(MMCaptionScene *, size_t row);

/* Return the layout status. Cache the layout of each active scrolling row. */
int mm_caption_scene_measure_scroll(MMCaptionScene *, MMI32 frame, const MMCaptionFonts *, int *needs_scroll);
const MMCaptionCaretStop *mm_caption_scene_stops(const MMCaptionScene *, int *count, int *scroll);
int mm_caption_scene_caret(MMCaptionScene *, MMI32 offset);

struct MMCaptionRasterCache;
typedef struct MMCaptionScenePaint
{
    const MMCaptionFonts *fonts;
    struct MMCaptionRasterCache *rasters;
    const void *palette;
    MMU32 (*colour)(const void *, MMU32);
} MMCaptionScenePaint;

enum { MM_CAPTION_SCENE_RASTER_METRICS = -10, MM_CAPTION_SCENE_RASTER_SOURCE = -11 };
/* The palette and fonts are borrowed through the draw. Return zero on success,
 * a layout error, or a high-resolution raster error. */
int mm_caption_scene_paint(MMCaptionScene *, MMI32 frame, const MMU32 *hidden, int edit_draft,
                               const MMCaptionOutput *, const MMCaptionScenePaint *);

#ifdef __cplusplus
}
#endif
#endif
