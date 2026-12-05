/* Licensed under the MIT License. */
#ifndef KAUAI_FONT_GDI_RASTER_H
#define KAUAI_FONT_GDI_RASTER_H
#include "mm/font_face.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef MMFontText MMGdiText;

/* Measure a counted run using the selected font and its ANSI or wide
 * metrics. Return MM_FONT_INVALID_* flags for invalid alignment. A failed
 * measurement gives an empty rectangle and no alignment diagnostic. */
unsigned mm_gdi_measure_bounds(void *native_dc, MMGdiText, MMPixelPoint anchor, int horizontal, int vertical,
                               MMPixelRect *bounds);

/* Set the GDI text alignment for the requested font alignment. Vertical
 * centering uses TA_TOP with the position calculated from the run bounds. */
void mm_gdi_set_text_alignment(void *native_dc, int horizontal, int vertical);

typedef enum MMGdiTextColour
{
    MM_GDI_TEXT_PAPER,
    MM_GDI_TEXT_INK,
    MM_GDI_TEXT_BLACK_INK
} MMGdiTextColour;

typedef int (*MMGdiTextResolveColour)(void *, MMGdiTextColour, MMU32 *native_colour);

/* Resolve opaque paper before ink. A transparent pass keeps the last
 * background colour. The resolver may stop output before the DC changes.
 * Once output is attempted, the caller flushes or publishes as usual even
 * if GDI reports failure. Callbacks must not throw. */
int mm_gdi_draw_text_pass(void *native_dc, MMGdiText, MMPixelPoint origin, int opaque, int black_ink,
                          void *context, MMGdiTextResolveColour);

/* Clone the borrowed HFONT. The face owns its fonts and drawing context. */
MMFontFace *mm_gdi_face_open(void *native_font);

#ifdef __cplusplus
}
#endif
#endif
