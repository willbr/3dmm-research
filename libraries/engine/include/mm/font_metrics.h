/* Licensed under the MIT License. */
#ifndef MM_ENGINE_FONT_METRICS_H
#define MM_ENGINE_FONT_METRICS_H
#include "pixel_raster.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMFontCellMetrics
{
    MMI32 ascent, cell_height, leading;
} MMFontCellMetrics;

typedef struct MMFontOutlineMetrics
{
    unsigned short pixels, units_per_em, win_ascent, win_descent;
    short ascender, descender, line_gap;
    const unsigned char *vdmx;
    size_t vdmx_size;
} MMFontOutlineMetrics;

typedef struct MMFontMetricInput
{
    long ascender, descender, height; /* Native FreeType metrics in signed 26.6 units. */
    MMI32 bitmap_scale;              /* Use one for outline faces. */
    const MMFontCellMetrics *override_cell;
    const MMFontOutlineMetrics *outline;
    const MMFontCellMetrics *winfnt;
} MMFontMetricInput;

/* Optional sources take precedence over the native metrics in this order:
 * host override, legacy outline tables, WinFNT header. An absent or unusable
 * VDMX table falls back to the scaled OS/2 extents. WinFNT values are unscaled.
 * Failure leaves the published cell intact. */
int mm_font_cell_metrics(const MMFontMetricInput *, MMFontCellMetrics *);

enum { MM_FONT_ALIGN_LEFT, MM_FONT_ALIGN_CENTER, MM_FONT_ALIGN_RIGHT };
enum { MM_FONT_ALIGN_TOP, MM_FONT_ALIGN_MIDDLE, MM_FONT_ALIGN_BASELINE, MM_FONT_ALIGN_BOTTOM };
enum { MM_FONT_INVALID_HORIZONTAL = 1, MM_FONT_INVALID_VERTICAL = 2 };

typedef struct MMFontPlacement
{
    MMPixelRect logical; /* Includes external leading for layout and boxes. */
    MMPixelRect cell;    /* Glyph origin and opaque background. */
} MMFontPlacement;

/* Place a measured run relative to the anchor. Failure preserves both
 * rectangles. Odd-width centering keeps the legacy logical and cell origins. */
int mm_font_place(const MMFontCellMetrics *, MMI32 advance, MMI32 x, MMI32 y, int horizontal, int vertical,
                  MMFontPlacement *);

/* Place GDI's measured logical bounds with native LONG arithmetic. Invalid
 * alignments use left or top and return the corresponding diagnostic bits. */
unsigned mm_font_native_bounds(const MMFontCellMetrics *, MMI32 advance, MMI32 x, MMI32 y,
                               int horizontal, int vertical, MMPixelRect *);

typedef struct MMFontRunProvider
{
    void *context;
    int (*measure)(void *, MMFontCellMetrics *, MMI32 *advance);
    int (*rasterize)(void *, int opaque); /* Optional for measurement alone. */
} MMFontRunProvider;

/* Place one measured run, then request its mask if the provider supplies a
 * rasterizer. Measurement or placement failure leaves the rectangles intact.
 * A successful placement remains available if mask production fails. */
int mm_font_layout_run(const MMFontRunProvider *, MMI32 x, MMI32 y, int horizontal, int vertical, int opaque,
                       MMFontPlacement *);

#ifdef __cplusplus
}
#endif
#endif
