#ifndef MM_CAPTION_RUNS_H
#define MM_CAPTION_RUNS_H

#include "mm/caption_render.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMCaptionInput
{
    MMTextBoxBounds box;
    const unsigned short *text;
    size_t length;
    MMI32 pixels;
    MMCaptionFont font;
    size_t properties;
    const void *property_context;
    void (*property)(const void *, size_t, MMCaptionProperty *);
} MMCaptionInput;

typedef struct MMCaptionMetrics
{
    MMI32 advance, ascent, cell_height, leading;
} MMCaptionMetrics;

typedef struct MMCaptionRaster
{
    MMCaptionMask geometry;
    const unsigned char *ink, *paper;
    MMI32 ascent;
    float density;
} MMCaptionRaster;

typedef struct MMCaptionMaskOwner
{
    MMCaptionRaster raster;
    size_t bytes;
    void *owner;
    void (*release)(void *);
} MMCaptionMaskOwner;

typedef struct MMCaptionRun
{
    MMCaptionMaskOwner mask;
    MMCaptionStyle style;
    unsigned short *text;
    MMI32 length, x, y, ascent, height;
} MMCaptionRun;

typedef struct MMCaptionRuns
{
    size_t *scene_bytes; /* Borrowed counter, shared by a scene and its draft. */
    size_t mask_bytes, count, stop_count;
    MMCollectionStorage storage;
    MMI32 height;
    int ready;
} MMCaptionRuns;

typedef struct MMCaptionFonts
{
    void *context;
    int (*face)(void *, const MMCaptionStyle *);
    int (*measure)(void *, const unsigned short *, MMI32, MMCaptionMetrics *);
    int (*mask)(void *, const unsigned short *, MMI32, MMCaptionMaskOwner *);
} MMCaptionFonts;

enum
{
    MM_CAPTION_RUNS_BOUNDS = -3, MM_CAPTION_RUNS_FONT = -4,
    MM_CAPTION_RUNS_MEASURE = -5, MM_CAPTION_RUNS_RASTER = -6,
    MM_CAPTION_RUNS_CARET = -7, MM_CAPTION_RUNS_BUDGET = -8,
    MM_CAPTION_RUNS_MEMORY = -9
};

/* Start with a zeroed owner. An installed layout is reused until cleared.
 * Failure releases all staged masks and leaves the shared byte count intact.
 * Font services return one for success and zero for failure, with no unwind.
 * Successful mask construction transfers its owner. */
int mm_caption_runs_layout(MMCaptionRuns *, const MMCaptionInput *, const MMCaptionFonts *,
                                size_t *scene_bytes, size_t budget, int editing);
void mm_caption_runs_clear(MMCaptionRuns *);
const MMCaptionCaretStop *mm_caption_runs_stops(const MMCaptionRuns *);
int mm_caption_runs_caret(const MMCaptionRuns *, MMCaptionPresentation *, MMI32 offset,
                             MMI32 top, MMI32 bottom);

/* A high-resolution raster is borrowed through the draw of the current run. */
typedef struct MMCaptionPaintServices
{
    void *context;
    MMU32 (*colour)(void *, MMU32 colour);
    int (*raster)(void *, const MMCaptionRun *, int scale, MMCaptionRaster *);
} MMCaptionPaintServices;
int mm_caption_runs_paint(const MMCaptionRuns *, MMCaptionCanvas *, const MMTextBoxBounds *,
                               MMI32 scroll, MMU32 background, const MMCaptionPaintServices *);

#ifdef __cplusplus
}
#endif
#endif
