/* Fill policy moved from Kauai gfxwin.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "graphics_gdi_fill.h"
#include <windows.h>

static void draw_pass(HDC dc, int rop, const MMGdiFillServices *services)
{
    SetROP2(dc, rop);
    services->draw(services->context);
}

static void solid_fill(MMGdiBrushSelection *selection, HDC dc, const MMPixelColorInk *ink,
                       const MMGdiFillServices *services)
{
    int selected;
    if (ink->mode == MM_PIXEL_CLEAR)
        return;
    if (ink->mode == MM_PIXEL_INVERT)
    {
        selected = mm_gdi_brush_stock(selection, dc, WHITE_BRUSH);
        services->brush_result(services->context, 1, selected);
        draw_pass(dc, R2_XORPEN, services);
    }
    else
    {
        MMU32 colour = services->resolve_colour(services->context, ink->rgb);
        selected = mm_gdi_brush_solid(selection, dc, ink->rgb, colour);
        services->brush_result(services->context, 0, selected);
        draw_pass(dc, R2_COPYPEN, services);
    }
}

static void mask_colours(HDC dc)
{
    SetTextColor(dc, PALETTERGB(255, 255, 255));
    SetBkColor(dc, PALETTERGB(0, 0, 0));
}

void mm_gdi_fill(MMGdiBrushSelection *selection, void *native_dc, const MMPixelColorBrush *source,
                 const MMGdiFillServices *services)
{
    HDC dc = (HDC)native_dc;
    MMPixelColorBrush brush = *source;
    int selected;
    if (!mm_pixel_normalize_brush(&brush))
    {
        solid_fill(selection, dc, &brush.foreground, services);
        return;
    }

    selected = mm_gdi_brush_pattern(selection, dc, brush.pattern);
    services->brush_result(services->context, 1, selected);
    if (brush.foreground.mode == MM_PIXEL_INVERT)
    {
        mask_colours(dc);
        draw_pass(dc, R2_XORPEN, services);
        if (brush.background.mode == MM_PIXEL_CLEAR)
            return;
    }
    if (brush.foreground.mode == MM_PIXEL_COLOR)
    {
        SetTextColor(dc, services->resolve_colour(services->context, brush.foreground.rgb));
        SetBkColor(dc, services->resolve_colour(services->context, brush.background.rgb));
        draw_pass(dc, R2_COPYPEN, services);
    }
    else
    {
        mask_colours(dc);
        draw_pass(dc, R2_MERGENOTPEN, services);
        SetBkColor(dc, services->resolve_colour(services->context, brush.background.rgb));
        draw_pass(dc, R2_MASKPEN, services);
    }
}
