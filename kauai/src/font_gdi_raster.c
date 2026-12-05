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

static int valid_text(MMGdiText text)
{
    return (text.data || !text.count) && text.count <= INT_MAX && (text.unit == 1 || text.unit == 2);
}

int mm_gdi_measure_text(void *native_dc, MMGdiText text, int wide_metrics, MMFontCellMetrics *cell, MMI32 *advance)
{
    HDC dc = (HDC)native_dc;
    MMFontCellMetrics measured;
    SIZE extent;
    int ok;

    if (!dc || !valid_text(text))
        return 0;
    if (wide_metrics)
    {
        TEXTMETRICW metrics;
        if (!GetTextMetricsW(dc, &metrics))
            return 0;
        measured.ascent = metrics.tmAscent;
        measured.cell_height = metrics.tmHeight;
        measured.leading = metrics.tmExternalLeading;
    }
    else
    {
        TEXTMETRICA metrics;
        if (!GetTextMetricsA(dc, &metrics))
            return 0;
        measured.ascent = metrics.tmAscent;
        measured.cell_height = metrics.tmHeight;
        measured.leading = metrics.tmExternalLeading;
    }
    if (text.unit == 1)
        ok = GetTextExtentPoint32A(dc, text.data, (int)text.count, &extent);
    else
        ok = GetTextExtentPoint32W(dc, text.data, (int)text.count, &extent);
    if (!ok)
        return 0;
    *cell = measured;
    *advance = extent.cx;
    return 1;
}

void mm_gdi_set_text_alignment(void *native_dc, int horizontal, int vertical)
{
    static const UINT horizontal_flags[] = {TA_LEFT, TA_CENTER, TA_RIGHT};
    static const UINT vertical_flags[] = {TA_TOP, TA_TOP, TA_BASELINE, TA_BOTTOM};
    if (horizontal < MM_FONT_ALIGN_LEFT || horizontal > MM_FONT_ALIGN_RIGHT)
        horizontal = MM_FONT_ALIGN_LEFT;
    if (vertical < MM_FONT_ALIGN_TOP || vertical > MM_FONT_ALIGN_BOTTOM)
        vertical = MM_FONT_ALIGN_TOP;
    SetTextAlign((HDC)native_dc, horizontal_flags[horizontal] | vertical_flags[vertical]);
}

int mm_gdi_draw_text(void *native_dc, MMGdiText text, MMI32 x, MMI32 y, int opaque, MMU32 ink, const MMU32 *paper)
{
    HDC dc = (HDC)native_dc;
    if (!dc || !valid_text(text))
        return 0;
    SetBkMode(dc, opaque ? OPAQUE : TRANSPARENT);
    if (paper)
        SetBkColor(dc, *paper);
    SetTextColor(dc, ink);
    if (text.unit == 1)
        return TextOutA(dc, x, y, text.data, (int)text.count);
    return TextOutW(dc, x, y, text.data, (int)text.count);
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
    if (!valid_text(text) || !select_object(face->dc, face->normal))
        return 0;
    if (!text.data)
        text.data = text.unit == 1 ? (const void *)"" : (const void *)L"";
    return mm_gdi_measure_text(face->dc, text, 1, cell, advance);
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
    const MMU32 white = RGB(255, 255, 255);
    int drawn = mm_gdi_draw_text(raster->dc, raster->text, raster->origin, raster->origin, opaque, white,
                                opaque ? &white : NULL);
    GdiFlush();
    return drawn;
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
        mm_gdi_set_text_alignment(face->dc, MM_FONT_ALIGN_LEFT, MM_FONT_ALIGN_TOP);
        ok = mm_font_gdi_raster_mask(&surface, raster.origin, opaque, &services, bounds);
    }
    close_bitmap(&bitmap, face->dc);
    return ok;
}

typedef struct GdiPaint
{
    MMGdiFace *face;
    MMGdiText text;
    MMU32 ink, paper;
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
    int drawn;
    if (!select_object(dc, paint->face->normal))
        return 0;
    mm_gdi_set_text_alignment(dc, MM_FONT_ALIGN_LEFT, MM_FONT_ALIGN_TOP);
    drawn = mm_gdi_draw_text(dc, paint->text, x, y, opaque, paint->ink, &paint->paper);
    GdiFlush();
    return drawn;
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
