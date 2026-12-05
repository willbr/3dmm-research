/* Graphics port DC lifetime moved from Kauai gfxwin.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "graphics_gdi_context.h"
#include "picture_gdi.h"
#include <windows.h>

static int attach(MMGdiContext *context, HDC dc, MMGdiContextKind kind, HWND window)
{
    HGDIOBJ pen, previous;
    if (!dc)
        return 0;

    context->dc = dc;
    context->window = window;
    context->kind = kind;
    pen = GetStockObject(NULL_PEN);
    previous = pen ? SelectObject(dc, pen) : NULL;
    context->previous_pen = previous == HGDI_ERROR ? NULL : previous;
    mm_gdi_brush_stock(&context->brush, dc, WHITE_BRUSH);
    mm_gdi_font_selection_init(&context->font, dc);
    mm_gdi_clip_init(&context->clip, dc);
    SetPolyFillMode(dc, WINDING);
    return 1;
}

int mm_gdi_context_borrow(MMGdiContext *context, void *dc)
{
    return attach(context, (HDC)dc, MM_GDI_CONTEXT_BORROWED, NULL);
}

int mm_gdi_context_open_window(MMGdiContext *context, void *native_window)
{
    HWND window = (HWND)native_window;
    return window && attach(context, GetDC(window), MM_GDI_CONTEXT_WINDOW, window);
}

int mm_gdi_context_open_memory(MMGdiContext *context, void *reference_dc)
{
    return attach(context, CreateCompatibleDC((HDC)reference_dc), MM_GDI_CONTEXT_MEMORY, NULL);
}

int mm_gdi_context_open_metafile(MMGdiContext *context, const MMPixelRect *bounds)
{
    return attach(context, (HDC)mm_gdi_metafile_begin(bounds), MM_GDI_CONTEXT_METAFILE, NULL);
}

int mm_gdi_context_take_offscreen(MMGdiContext *context, MMGdiOffscreen *offscreen)
{
    static const MMGdiOffscreen empty = {0};
    if (!offscreen->dib.bitmap || !attach(context, (HDC)offscreen->dc, MM_GDI_CONTEXT_MEMORY, NULL))
        return 0;
    context->dib = offscreen->dib;
    *offscreen = empty;
    if (mm_gdi_dib_select(&context->dib, context->dc))
        return 1;
    mm_gdi_context_close(context);
    return 0;
}

void *mm_gdi_context_finish_metafile(MMGdiContext *context)
{
    void *picture;
    if (context->kind != MM_GDI_CONTEXT_METAFILE)
        return NULL;
    picture = mm_gdi_metafile_finish(context->dc);
    context->dc = NULL;
    return picture;
}

void mm_gdi_context_close(MMGdiContext *context)
{
    static const MMGdiContext empty = {0};
    HDC dc = context->dc;
    const int borrowed = context->kind == MM_GDI_CONTEXT_BORROWED || context->kind == MM_GDI_CONTEXT_WINDOW;
    if (context->kind == MM_GDI_CONTEXT_MEMORY)
    {
        if (dc)
            DeleteDC(dc);
        mm_gdi_dib_clear(&context->dib);
    }
    else if (context->kind == MM_GDI_CONTEXT_METAFILE)
        mm_gdi_metafile_discard(dc);

    mm_gdi_brush_clear(&context->brush, borrowed ? dc : NULL);
    mm_gdi_font_selection_clear(&context->font, borrowed ? dc : NULL);
    if (borrowed && context->previous_pen && GetCurrentObject(dc, OBJ_PEN) == GetStockObject(NULL_PEN))
        SelectObject(dc, context->previous_pen);
    if (context->kind == MM_GDI_CONTEXT_WINDOW)
        ReleaseDC(context->window, dc);
    *context = empty;
}
