/* Licensed under the MIT License. */
#ifndef MM_ENGINE_FONT_METRICS_H
#define MM_ENGINE_FONT_METRICS_H
#include "types.h"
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

#ifdef __cplusplus
}
#endif
#endif
