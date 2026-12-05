/* Licensed under the MIT License. */
#ifndef KAUAI_FONT_GDI_RASTER_H
#define KAUAI_FONT_GDI_RASTER_H
#include "mm/font_face.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef MMFontText MMGdiText;

/* Borrow the HDC and use its selected font. The port uses the metrics entry
 * point for its build profile; the raster face uses wide cell metrics.
 * Failure leaves both outputs intact. */
int mm_gdi_measure_text(void *native_dc, MMGdiText, int wide_metrics, MMFontCellMetrics *, MMI32 *advance);

/* Set the GDI text alignment for the requested font alignment. Vertical
 * centering uses TA_TOP with the position calculated from the run bounds. */
void mm_gdi_set_text_alignment(void *native_dc, int horizontal, int vertical);

/* Draw counted text on a borrowed HDC, preserving its font and alignment.
 * Colours are native COLORREF values. Null paper keeps the current background
 * colour. The caller flushes or publishes pixels at its usual boundary. */
int mm_gdi_draw_text(void *native_dc, MMGdiText, MMI32 x, MMI32 y, int opaque, MMU32 ink, const MMU32 *paper);

/* Clone the borrowed HFONT. The face owns its fonts and drawing context. */
MMFontFace *mm_gdi_face_open(void *native_font);

#ifdef __cplusplus
}
#endif
#endif
