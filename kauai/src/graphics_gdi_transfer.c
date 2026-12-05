/* Native bitmap transfers moved from Kauai gfxwin.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "graphics_gdi_transfer.h"
#include "mm/wide.h"
#include <windows.h>
/* DrawDib uses none of the multimedia format or stream declarations. */
#define NOMMREG
#define NOAVIFILE
#define NOMSACM
#include <vfw.h>

static MMI32 extent(MMI32 start, MMI32 end)
{
    return mm_signed_word((MMU32)end - (MMU32)start);
}

static RECT native_rect(const MMPixelRect *rectangle)
{
    RECT rect;
    rect.left = rectangle->left;
    rect.top = rectangle->top;
    rect.right = rectangle->right;
    rect.bottom = rectangle->bottom;
    return rect;
}

static void set_mono_colours(HDC dc)
{
    SetTextColor(dc, PALETTERGB(255, 255, 255));
    SetBkColor(dc, PALETTERGB(0, 0, 0));
}

static void stretch(HDC dc, const MMPixelRect *destination, HDC source_dc, const MMPixelRect *source, DWORD rop)
{
    StretchBlt(dc, destination->left, destination->top, extent(destination->left, destination->right),
               extent(destination->top, destination->bottom), source_dc, source->left, source->top,
               extent(source->left, source->right), extent(source->top, source->bottom), rop);
}

int mm_gdi_copy_pixels(void *dc, const MMPixelRect *destination, const MMPixelRect *source,
                       const MMGdiCopySource *input)
{
    void *source_dc;
    set_mono_colours((HDC)dc);
    input->ensure_palette(input->context);
    SetStretchBltMode((HDC)dc, COLORONCOLOR);
    if (!input->prepare(input->context, &source_dc))
        return 0;
    stretch((HDC)dc, destination, (HDC)source_dc, source, SRCCOPY);
    return 1;
}

void mm_gdi_draw_dib(void *drawdib, void *dc, void *bitmap_info, const MMPixelRect *destination)
{
    set_mono_colours((HDC)dc);
    DrawDibDraw((HDRAWDIB)drawdib, (HDC)dc, destination->left, destination->top,
                extent(destination->left, destination->right), extent(destination->top, destination->bottom),
                (BITMAPINFOHEADER *)bitmap_info, NULL, 0, 0, -1, -1, DDF_BACKGROUNDPAL);
}

void mm_gdi_scroll(void *dc, const MMPixelRect *rectangle, MMI32 dx, MMI32 dy)
{
    RECT rect = native_rect(rectangle);
    ScrollDC((HDC)dc, dx, dy, &rect, &rect, NULL, NULL);
}

MMGdiMaskedResult mm_gdi_draw_masked(const MMMaskedBitmap *bitmap, const MMPixelRect *destination,
                                     const MMPixelRect *source, const MMGdiMaskedTransfer *host)
{
    MMPixelRect local = {0};
    RECT background;
    MMGdiTransferSurface surface;
    MMGdiMaskedResult status;
    HDC dc;
    const int native_endian = mm_masked_native_big_endian();
    if (!mm_pixel_rect_extent(source, &local.right, &local.bottom) || local.right == 0 || local.bottom == 0)
        return MM_GDI_MASKED_SKIPPED;

    status = host->open_surface(&local, 1, &surface);
    if (status != MM_GDI_MASKED_COMPLETE)
        return status;
    mm_masked_blit_mask(bitmap, native_endian, surface.pixels, surface.pitch, local.bottom, 0, 0, &local);
    if (host->upload_surface)
        host->upload_surface(&surface);
    dc = (HDC)host->clip_target(host->context);
    if (dc)
    {
        set_mono_colours(dc);
        stretch(dc, destination, (HDC)surface.dc, &local, SRCPAINT);
    }
    host->close_surface(surface.owner);
    if (!dc)
        return MM_GDI_MASKED_SKIPPED;

    status = host->open_surface(&local, 8, &surface);
    if (status != MM_GDI_MASKED_COMPLETE)
        return status;
    background = native_rect(&local);
    FillRect((HDC)surface.dc, &background, (HBRUSH)GetStockObject(WHITE_BRUSH));
    if (host->surface_drawn)
        host->surface_drawn(surface.owner);
    host->flush();
    mm_masked_blit8(bitmap, native_endian, surface.pixels, surface.pitch, local.bottom, 0, 0, &local, NULL);
    if (host->upload_surface)
        host->upload_surface(&surface);
    stretch(dc, destination, (HDC)surface.dc, &local, SRCAND);
    host->target_drawn(host->context);
    host->close_surface(surface.owner);
    return MM_GDI_MASKED_COMPLETE;
}
