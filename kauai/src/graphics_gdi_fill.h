/* Licensed under the MIT License. */
#ifndef KAUAI_GRAPHICS_GDI_FILL_H
#define KAUAI_GRAPHICS_GDI_FILL_H
#include "graphics_gdi_brush.h"
#include "mm/pixel_paint.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMGdiFillServices
{
    void *context;
    MMU32 (*resolve_colour)(void *, MMU32 logical_colour);
    void (*brush_result)(void *, int reset_monochrome_cache, int selected);
    void (*draw)(void *);
} MMGdiFillServices;

/* The input ink's rgb field carries the abstract colour key. Resolve it
 * when applying a colour pass. Draw runs once per pass after setting the DC. */
void mm_gdi_fill(MMGdiBrushSelection *, void *dc, const MMPixelColorBrush *, const MMGdiFillServices *);

#ifdef __cplusplus
}
#endif
#endif
