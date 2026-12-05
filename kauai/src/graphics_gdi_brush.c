/* Brush selection moved from Kauai gfxwin.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "graphics_gdi_brush.h"
#include <string.h>
#include <windows.h>

enum BrushKind
{
    BRUSH_PATTERN = 1,
    BRUSH_SOLID,
    BRUSH_STOCK
};

static HBRUSH select_brush(HDC dc, HBRUSH brush)
{
    HGDIOBJ previous = brush ? SelectObject(dc, brush) : NULL;
    return previous == HGDI_ERROR ? NULL : (HBRUSH)previous;
}

static void release_brush(HBRUSH brush, int kind)
{
    if (brush && kind != BRUSH_STOCK)
        DeleteObject(brush);
}

static int replace_brush(MMGdiBrushSelection *selection, HDC dc, HBRUSH brush, int kind)
{
    HBRUSH previous = select_brush(dc, brush);
    if (!previous)
    {
        release_brush(brush, kind);
        return 0;
    }
    release_brush((HBRUSH)selection->brush, selection->kind);
    if (!selection->previous)
        selection->previous = previous;
    selection->brush = brush;
    selection->kind = kind;
    return 1;
}

int mm_gdi_brush_pattern(MMGdiBrushSelection *selection, void *dc, const unsigned char pattern[8])
{
    WORD rows[8];
    unsigned row;
    HBITMAP bitmap;
    HBRUSH brush;

    if (selection->kind == BRUSH_PATTERN && !memcmp(selection->key.pattern, pattern, sizeof(selection->key.pattern)))
        return 1;
    for (row = 0; row < 8; ++row)
        rows[row] = (WORD)~(unsigned)pattern[row];
    bitmap = CreateBitmap(8, 8, 1, 1, rows);
    if (!bitmap)
        return 0;
    brush = CreatePatternBrush(bitmap);
    DeleteObject(bitmap);
    if (!replace_brush(selection, (HDC)dc, brush, BRUSH_PATTERN))
        return 0;
    memcpy(selection->key.pattern, pattern, sizeof(selection->key.pattern));
    return 1;
}

int mm_gdi_brush_solid(MMGdiBrushSelection *selection, void *dc, MMU32 colour_key, MMU32 native_colour)
{
    if (selection->kind == BRUSH_SOLID && selection->key.colour == colour_key)
        return 1;
    if (!replace_brush(selection, (HDC)dc, CreateSolidBrush((COLORREF)native_colour), BRUSH_SOLID))
        return 0;
    selection->key.colour = colour_key;
    return 1;
}

int mm_gdi_brush_stock(MMGdiBrushSelection *selection, void *dc, int stock)
{
    if (selection->kind == BRUSH_STOCK && selection->key.stock == stock)
        return 1;
    if (!replace_brush(selection, (HDC)dc, (HBRUSH)GetStockObject(stock), BRUSH_STOCK))
        return 0;
    selection->key.stock = stock;
    return 1;
}

void mm_gdi_brush_clear(MMGdiBrushSelection *selection, void *borrowed_dc)
{
    static const MMGdiBrushSelection empty = {0};
    HDC dc = (HDC)borrowed_dc;
    HBRUSH brush = (HBRUSH)selection->brush;
    if (dc && brush && GetCurrentObject(dc, OBJ_BRUSH) == brush &&
        !select_brush(dc, (HBRUSH)selection->previous) && selection->kind != BRUSH_STOCK)
        select_brush(dc, (HBRUSH)GetStockObject(WHITE_BRUSH));
    release_brush(brush, selection->kind);
    *selection = empty;
}
