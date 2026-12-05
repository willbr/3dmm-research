/* Licensed under the MIT License. */
#include "font_gdi_raster.h"
#include <limits.h>
#include <stdlib.h>
#include <windows.h>

struct MMGdiFace
{
    HDC dc;
    HFONT normal, monochrome;
};

static int select_object(HDC dc, HGDIOBJ object)
{
    HGDIOBJ previous = SelectObject(dc, object);
    return previous && previous != HGDI_ERROR;
}

MMGdiFace *mm_gdi_face_open(void *native_font)
{
    LOGFONTW description;
    MMGdiFace *face;

    if (!native_font || GetObjectW((HFONT)native_font, sizeof(description), &description) != (int)sizeof(description))
        return NULL;
    face = calloc(1, sizeof(*face));
    if (!face)
        return NULL;
    face->normal = CreateFontIndirectW(&description);
    description.lfQuality = NONANTIALIASED_QUALITY;
    face->monochrome = CreateFontIndirectW(&description);
    face->dc = CreateCompatibleDC(NULL);
    if (face->dc && face->normal && face->monochrome)
        return face;
    mm_gdi_face_close(face);
    return NULL;
}

void mm_gdi_face_close(MMGdiFace *face)
{
    if (!face)
        return;
    if (face->dc)
        DeleteDC(face->dc);
    if (face->normal)
        DeleteObject(face->normal);
    if (face->monochrome)
        DeleteObject(face->monochrome);
    free(face);
}

int mm_gdi_face_measure(MMGdiFace *face, MMGdiText text, MMFontCellMetrics *cell, MMI32 *advance)
{
    SIZE extent;
    TEXTMETRICW metrics;
    int measured;

    if ((!text.data && text.count) || text.count > INT_MAX || (text.unit != 1 && text.unit != 2) ||
        !select_object(face->dc, face->normal))
        return 0;
    if (text.unit == 1)
        measured = GetTextExtentPoint32A(face->dc, text.data ? text.data : "", (int)text.count, &extent);
    else
        measured = GetTextExtentPoint32W(face->dc, text.data ? text.data : L"", (int)text.count, &extent);
    if (!measured || !GetTextMetricsW(face->dc, &metrics))
        return 0;
    cell->ascent = metrics.tmAscent;
    cell->cell_height = metrics.tmHeight;
    cell->leading = metrics.tmExternalLeading;
    *advance = extent.cx;
    return 1;
}

typedef struct GdiBitmap
{
    HBITMAP bitmap;
    HGDIOBJ previous;
} GdiBitmap;

static int create_bitmap(GdiBitmap *bitmap, HDC dc, MMI32 width, MMI32 height, MMPixelSurface *surface)
{
    BITMAPINFO info = {0};
    void *pixels = NULL;
    HGDIOBJ previous;

    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    bitmap->bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, NULL, 0);
    if (!bitmap->bitmap || !pixels)
        return 0;
    previous = SelectObject(dc, bitmap->bitmap);
    if (!previous || previous == HGDI_ERROR)
        return 0;
    bitmap->previous = previous;
    surface->pixels = pixels;
    surface->width = width;
    surface->height = height;
    surface->pitch = width * 4;
    surface->depth = 32;
    return 1;
}

static void close_bitmap(const GdiBitmap *bitmap, HDC dc)
{
    if (bitmap->previous)
        SelectObject(dc, bitmap->previous);
    if (bitmap->bitmap)
        DeleteObject(bitmap->bitmap);
}

static int draw_text(HDC dc, MMGdiText text, MMI32 x, MMI32 y)
{
    const int drawn = text.unit == 1 ? TextOutA(dc, x, y, text.data, (int)text.count)
                                    : TextOutW(dc, x, y, text.data, (int)text.count);
    GdiFlush();
    return drawn;
}

typedef struct GdiRaster
{
    HDC dc;
    MMGdiText text;
    MMI32 origin;
    void *context;
    int (*allocate)(void *, size_t, int, MMGlyphPlanes *);
} GdiRaster;

static int draw_mask(void *context, int opaque)
{
    const GdiRaster *raster = context;
    if (opaque)
    {
        SetBkMode(raster->dc, OPAQUE);
        SetBkColor(raster->dc, RGB(255, 255, 255));
    }
    return draw_text(raster->dc, raster->text, raster->origin, raster->origin);
}

static int allocate_mask(void *context, size_t bytes, int opaque, MMGlyphPlanes *planes)
{
    const GdiRaster *raster = context;
    return raster->allocate(raster->context, bytes, opaque, planes);
}

int mm_gdi_face_rasterize(MMGdiFace *face, MMGdiText text, int opaque, MMGlyphBounds *bounds, void *context,
                          int (*allocate)(void *, size_t, int, MMGlyphPlanes *))
{
    MMFontCellMetrics cell;
    MMI32 advance;
    MMPixelSurface surface;
    GdiBitmap bitmap = {0};
    GdiRaster raster;
    MMFontGdiMask services = {NULL, draw_mask, allocate_mask};
    int ok = 0;

    if (!mm_gdi_face_measure(face, text, &cell, &advance))
        return 0;
    if (!text.count)
    {
        const MMGlyphBounds empty = {0};
        *bounds = empty;
        return 1;
    }
    if (!mm_font_gdi_mask_surface(advance, cell.cell_height, &surface, &raster.origin))
        return 0;
    raster.dc = face->dc;
    raster.text = text;
    raster.context = context;
    raster.allocate = allocate;
    services.context = &raster;
    if (create_bitmap(&bitmap, face->dc, surface.width, surface.height, &surface) &&
        select_object(face->dc, face->monochrome))
    {
        SetTextAlign(face->dc, TA_LEFT | TA_TOP);
        SetBkMode(face->dc, TRANSPARENT);
        SetTextColor(face->dc, RGB(255, 255, 255));
        ok = mm_font_gdi_raster_mask(&surface, raster.origin, opaque, &services, bounds);
    }
    close_bitmap(&bitmap, face->dc);
    return ok;
}

typedef struct GdiPaint
{
    MMGdiFace *face;
    MMGdiText text;
    COLORREF ink, paper;
    void *context;
    void *(*allocate)(void *, size_t);
    GdiBitmap bitmap;
} GdiPaint;

static void *allocate_image(void *context, size_t count)
{
    const GdiPaint *paint = context;
    return paint->allocate(paint->context, count);
}

static int create_patch(void *context, MMI32 width, MMI32 height, MMPixelSurface *surface)
{
    GdiPaint *paint = context;
    return create_bitmap(&paint->bitmap, paint->face->dc, width, height, surface);
}

static int draw_patch(void *context, MMI32 x, MMI32 y, int opaque)
{
    const GdiPaint *paint = context;
    HDC dc = paint->face->dc;
    if (!select_object(dc, paint->face->normal))
        return 0;
    SetTextAlign(dc, TA_LEFT | TA_TOP);
    SetBkMode(dc, opaque ? OPAQUE : TRANSPARENT);
    SetTextColor(dc, paint->ink);
    SetBkColor(dc, paint->paper);
    return draw_text(dc, paint->text, x, y);
}

int mm_gdi_face_paint32(MMGdiFace *face, MMGdiText text, const MMPixelSurface *source,
                       const MMFontPlacement *placement, MMU32 ink, int mode, MMU32 paper, MMPixelRect *bounds,
                       void *context, void *(*allocate)(void *, size_t))
{
    MMFontCellMetrics cell;
    MMI32 advance;
    GdiPaint paint = {0};
    MMFontGdiPaint services = {NULL, allocate_image, create_patch, draw_patch};
    int ok;

    if (!mm_gdi_face_measure(face, text, &cell, &advance))
        return 0;
    if (!text.count)
    {
        const MMPixelRect empty = {0};
        if (!mm_pixel_surface_valid(source))
            return 0;
        *bounds = empty;
        return 1;
    }
    paint.face = face;
    paint.text = text;
    paint.ink = RGB(ink >> 16, ink >> 8, ink);
    paint.paper = RGB(paper >> 16, paper >> 8, paper);
    paint.context = context;
    paint.allocate = allocate;
    services.context = &paint;
    ok = mm_font_gdi_paint32(source, placement, cell.cell_height, cell.leading, mode, &services, bounds);
    close_bitmap(&paint.bitmap, face->dc);
    return ok;
}
