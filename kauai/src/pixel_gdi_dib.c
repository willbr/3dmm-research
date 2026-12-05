/* Offscreen DIB construction moved from Kauai gfxwin.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "pixel_gdi_dib.h"
#include <string.h>
#include <windows.h>

typedef struct GdiDibInfo
{
    BITMAPINFOHEADER header;
    union
    {
        RGBQUAD colours[256];
        WORD indices[256];
        DWORD masks[3];
    } table;
} GdiDibInfo;

static UINT fill_table(GdiDibInfo *info, MMI32 depth, const void *colours, MMI32 colour_count)
{
    MMI32 i, capacity;
    if (depth == 16 || depth == 32)
    {
        info->header.biCompression = BI_BITFIELDS;
        info->table.masks[0] = depth == 16 ? 0x7c00 : 0x00ff0000;
        info->table.masks[1] = depth == 16 ? 0x03e0 : 0x0000ff00;
        info->table.masks[2] = depth == 16 ? 0x001f : 0x000000ff;
    }
    if (depth > 8)
        return DIB_RGB_COLORS;

    capacity = 1 << depth;
    info->header.biClrUsed = (DWORD)capacity;
    if (colours)
    {
        if (colour_count > capacity)
            colour_count = capacity;
        memcpy(info->table.colours, colours, (size_t)colour_count * sizeof(RGBQUAD));
    }
    else if (depth == 1)
    {
        info->table.colours[1].rgbRed = 255;
        info->table.colours[1].rgbGreen = 255;
        info->table.colours[1].rgbBlue = 255;
    }
    else
    {
        for (i = 0; i < capacity; ++i)
            info->table.indices[i] = (WORD)i;
        return DIB_PAL_COLORS;
    }
    return DIB_RGB_COLORS;
}

static int create_dib(MMGdiDib *out, HDC dc, MMI32 width, MMI32 height, MMI32 depth,
                      const void *colours, MMI32 colour_count)
{
    GdiDibInfo info = {0};
    MMGdiDib staged = {0};
    HDC screen = NULL;
    UINT usage;
    size_t bytes;

    if (width <= 0 || height <= 0 || colour_count < 0 ||
        !mm_pixel_layout(width, height, depth, 4, &staged.surface.pitch, &bytes))
        return 0;
    info.header.biSize = sizeof(info.header);
    info.header.biWidth = width;
    info.header.biHeight = -height;
    info.header.biPlanes = 1;
    info.header.biBitCount = (WORD)depth;
    info.header.biSizeImage = (DWORD)bytes;
    usage = fill_table(&info, depth, colours, colour_count);
    if (!dc)
    {
        screen = GetDC(NULL);
        if (!screen)
            return 0;
        dc = screen;
    }
    staged.bitmap = CreateDIBSection(dc, (const BITMAPINFO *)&info, usage, &staged.surface.pixels, NULL, 0);
    if (screen)
        ReleaseDC(NULL, screen);
    if (!staged.bitmap || !staged.surface.pixels)
    {
        mm_gdi_dib_clear(&staged);
        return 0;
    }
    staged.surface.width = width;
    staged.surface.height = height;
    staged.surface.depth = depth;
    *out = staged;
    return 1;
}

int mm_gdi_offscreen_open(MMGdiOffscreen *out, void *reference_dc, const MMPixelRect *bounds, MMI32 depth,
                          const void *colours, MMI32 colour_count, int (*ensure_palette)(void))
{
    MMGdiOffscreen staged = {0};
    MMI32 width, height;

    if (!mm_pixel_rect_extent(bounds, &width, &height) || !width || !height)
        return 0;
    staged.dc = CreateCompatibleDC(reference_dc);
    if (!staged.dc)
        return 0;
    if (((depth == 4 || depth == 8) && (!ensure_palette || !ensure_palette())) ||
        !create_dib(&staged.dib, NULL, width, height, depth, depth == 1 ? NULL : colours, colour_count))
    {
        mm_gdi_offscreen_close(&staged);
        return 0;
    }
    *out = staged;
    return 1;
}

void mm_gdi_offscreen_close(MMGdiOffscreen *offscreen)
{
    if (offscreen->dc)
        DeleteDC(offscreen->dc);
    offscreen->dc = NULL;
    mm_gdi_dib_clear(&offscreen->dib);
}

int mm_gdi_dib_select(const MMGdiDib *dib, void *dc)
{
    HGDIOBJ previous = SelectObject(dc, dib->bitmap);
    if (!previous || previous == HGDI_ERROR)
        return 0;
    DeleteObject(previous);
    return 1;
}

int mm_gdi_mirror_create(MMGdiDib *out, void *dc, const MMPixelSurface *cpu, const void *colours)
{
    MMGdiDib staged = {0};
    if (!dc || !cpu->pixels || !create_dib(&staged, dc, cpu->width, cpu->height, cpu->depth, colours, 256))
        return 0;
    if (staged.surface.pitch != cpu->pitch || !mm_gdi_dib_select(&staged, dc))
    {
        mm_gdi_dib_clear(&staged);
        return 0;
    }
    *out = staged;
    return 1;
}

void mm_gdi_dib_clear(MMGdiDib *dib)
{
    static const MMGdiDib empty = {0};
    if (dib->bitmap)
        DeleteObject(dib->bitmap);
    *dib = empty;
}
