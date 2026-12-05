/* Licensed under the MIT License. */
#ifndef KAUAI_GRAPHICS_GDI_BRUSH_H
#define KAUAI_GRAPHICS_GDI_BRUSH_H
#include "mm/types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMGdiBrushSelection
{
    void *brush, *previous;
    int kind;
    union
    {
        unsigned char pattern[8];
        MMU32 colour;
        int stock;
    } key;
} MMGdiBrushSelection;

/* Start with a zeroed selection for a single DC. A failed replacement
 * leaves the selected brush and its cache key intact. */
int mm_gdi_brush_pattern(MMGdiBrushSelection *, void *dc, const unsigned char pattern[8]);
/* Cache by the logical colour. The host supplies the resolved COLORREF. */
int mm_gdi_brush_solid(MMGdiBrushSelection *, void *dc, MMU32 colour_key, MMU32 native_colour);
int mm_gdi_brush_stock(MMGdiBrushSelection *, void *dc, int stock);

/* Restore the original brush if the port's brush is still selected. Pass
 * null after closing an owned DC. Release only brushes the port created. */
void mm_gdi_brush_clear(MMGdiBrushSelection *, void *borrowed_dc);

#ifdef __cplusplus
}
#endif
#endif
