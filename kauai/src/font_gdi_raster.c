/* Licensed under the MIT License. */
#include "font_gdi_raster.h"
#include <limits.h>
#include <stdlib.h>
#include <windows.h>

typedef struct GdiFace
{
    MMFontFace provider;
    HDC dc;
    HFONT normal, monochrome;
} GdiFace;

static int select_object(HDC dc, HGDIOBJ object)
{
    HGDIOBJ previous = SelectObject(dc, object);
    return previous && previous != HGDI_ERROR;
}

static int valid_text(MMGdiText text)
{
    return (text.data || !text.count) && text.count <= INT_MAX && (text.unit == 1 || text.unit == 2);
}

static int measure_text(HDC dc, MMGdiText text, int wide_metrics, MMFontCellMetrics *cell, MMI32 *advance)
{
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

unsigned mm_gdi_measure_bounds(void *native_dc, MMGdiText text, MMPixelPoint anchor, int horizontal, int vertical,
                               MMPixelRect *bounds)
{
    static const MMPixelRect empty = {0};
    MMFontCellMetrics cell;
    MMI32 advance;

    if (!measure_text((HDC)native_dc, text, text.unit == 2, &cell, &advance))
    {
        *bounds = empty;
        return 0;
    }
    return mm_font_native_bounds(&cell, advance, anchor.x, anchor.y, horizontal, vertical, bounds);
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

static int draw_text(HDC dc, MMGdiText text, MMI32 x, MMI32 y, int opaque, MMU32 ink, const MMU32 *paper)
{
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

int mm_gdi_draw_text_pass(void *native_dc, MMGdiText text, MMPixelPoint origin, int opaque, int black_ink,
                          void *context, MMGdiTextResolveColour resolve)
{
    MMU32 ink, paper;
    if ((opaque && !resolve(context, MM_GDI_TEXT_PAPER, &paper)) ||
        !resolve(context, black_ink ? MM_GDI_TEXT_BLACK_INK : MM_GDI_TEXT_INK, &ink))
        return 0;
    draw_text((HDC)native_dc, text, origin.x, origin.y, opaque, ink, opaque ? &paper : NULL);
    return 1;
}

static void close_face(void *context)
{
    GdiFace *face = context;
    if (face->dc)
        DeleteDC(face->dc);
    if (face->normal)
        DeleteObject(face->normal);
    if (face->monochrome)
        DeleteObject(face->monochrome);
    free(face);
}

static int measure_face(void *context, MMFontText text, MMFontFaceMetrics *out)
{
    GdiFace *face = context;
    if (!valid_text(text) || !select_object(face->dc, face->normal))
        return 0;
    if (!text.data)
        text.data = text.unit == 1 ? (const void *)"" : (const void *)L"";
    return measure_text(face->dc, text, 1, &out->cell, &out->advance);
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
    MMFontMaskBuffer *out;
} GdiRaster;

static int draw_mask(void *context, int opaque)
{
    const GdiRaster *raster = context;
    const MMU32 white = RGB(255, 255, 255);
    int drawn = draw_text(raster->dc, raster->text, raster->origin, raster->origin, opaque, white,
                          opaque ? &white : NULL);
    GdiFlush();
    return drawn;
}

static int allocate_mask(void *context, size_t bytes, int opaque, MMGlyphPlanes *planes)
{
    const GdiRaster *raster = context;
    return mm_font_mask_allocate(raster->out, bytes, opaque, planes);
}

static int rasterize_face(void *context, MMFontText text, int opaque, MMFontMaskBuffer *out)
{
    GdiFace *face = context;
    MMFontFaceMetrics metrics;
    MMPixelSurface surface;
    GdiBitmap bitmap = {0};
    GdiRaster raster;
    MMFontGdiMask services = {NULL, draw_mask, allocate_mask};
    int ok = 0;

    mm_font_mask_clear(out);
    if (!measure_face(face, text, &metrics))
        return 0;
    if (!text.count)
        return 1;
    if (!mm_font_gdi_mask_surface(metrics.advance, metrics.cell.cell_height, &surface, &raster.origin))
        return 0;
    raster.dc = face->dc;
    raster.text = text;
    raster.out = out;
    services.context = &raster;
    if (create_bitmap(&bitmap, face->dc, surface.width, surface.height, &surface) &&
        select_object(face->dc, face->monochrome))
    {
        mm_gdi_set_text_alignment(face->dc, MM_FONT_ALIGN_LEFT, MM_FONT_ALIGN_TOP);
        ok = mm_font_gdi_raster_mask(&surface, raster.origin, opaque, &services, &out->bounds);
    }
    close_bitmap(&bitmap, face->dc);
    if (!ok)
        mm_font_mask_clear(out);
    return ok;
}

typedef struct GdiPaint
{
    GdiFace *face;
    MMGdiText text;
    MMU32 ink, paper;
    MMFontImageBuffer *out;
    GdiBitmap bitmap;
} GdiPaint;

static void *allocate_image(void *context, size_t count)
{
    const GdiPaint *paint = context;
    return mm_font_image_allocate(paint->out, count);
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
    drawn = draw_text(dc, paint->text, x, y, opaque, paint->ink, &paint->paper);
    GdiFlush();
    return drawn;
}

static int paint_face(void *context, MMFontText text, const MMPixelSurface *source,
                       const MMFontPlacement *placement, MMU32 ink, int mode, MMU32 paper, MMFontImageBuffer *out)
{
    GdiFace *face = context;
    MMFontFaceMetrics metrics;
    GdiPaint paint = {0};
    MMFontGdiPaint services = {NULL, allocate_image, create_patch, draw_patch};
    MMPixelRect bounds;
    int ok;

    mm_font_image_clear(out);
    if (!measure_face(face, text, &metrics))
        return 0;
    if (!text.count)
        return mm_pixel_surface_valid(source);
    paint.face = face;
    paint.text = text;
    paint.ink = RGB(ink >> 16, ink >> 8, ink);
    paint.paper = RGB(paper >> 16, paper >> 8, paper);
    paint.out = out;
    services.context = &paint;
    ok = mm_font_gdi_paint32(source, placement, metrics.cell.cell_height, metrics.cell.leading, mode, &services, &bounds);
    close_bitmap(&paint.bitmap, face->dc);
    if (ok)
        mm_font_image_set_bounds(out, &bounds);
    else
        mm_font_image_clear(out);
    return ok;
}

MMFontFace *mm_gdi_face_open(void *native_font)
{
    static const MMFontFaceOps ops = {close_face, measure_face, rasterize_face, paint_face};
    LOGFONTW description;
    GdiFace *face;

    if (!native_font || GetObjectW((HFONT)native_font, sizeof(description), &description) != (int)sizeof(description))
        return NULL;
    face = calloc(1, sizeof(*face));
    if (!face)
        return NULL;
    face->normal = CreateFontIndirectW(&description);
    description.lfQuality = NONANTIALIASED_QUALITY;
    face->monochrome = CreateFontIndirectW(&description);
    face->dc = CreateCompatibleDC(NULL);
    if (!face->dc || !face->normal || !face->monochrome)
    {
        close_face(face);
        return NULL;
    }
    face->provider.context = face;
    face->provider.ops = &ops;
    return &face->provider;
}
