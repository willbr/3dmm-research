/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "font_services.h"
#include "mm/font_paint.h"
#include "pixel_canvas.h"
#include <new>
namespace KauaiFonts
{
bool Face::Paint32(Text text, const KauaiPixels::Surface32 &destination, const Placement &placement,
                   std::uint32_t foreground, Background background, std::uint32_t backgroundColor, Image32 &image)
{
    image = {};
    static_assert(static_cast<int>(Background::transparent) == MM_FONT_PAINT_TRANSPARENT &&
                  static_cast<int>(Background::opaque) == MM_FONT_PAINT_OPAQUE &&
                  static_cast<int>(Background::invert) == MM_FONT_PAINT_INVERT, "text background modes");
    const MMPixelSurface source{destination.pixels, destination.width, destination.height, destination.pitch, 32};
    if (!mm_pixel_surface_valid(&source) ||
        (background != Background::transparent && background != Background::opaque && background != Background::invert))
        return false;
    Mask mask;
    if (!Rasterize(text, mask, background == Background::opaque))
        return false;
    const MMFontPlacement native{{placement.logical.left, placement.logical.top,
                                  placement.logical.right, placement.logical.bottom},
                                 {placement.cell.left, placement.cell.top, placement.cell.right, placement.cell.bottom}};
    const MMFontPaintMask coverage{{mask.left, mask.top, mask.width, mask.height}, mask.pitch,
                                   mask.coverage.data(), mask.background.data(), mask.coverage.size(),
                                   mask.background.size()};
    MMPixelRect bounds;
    if (!mm_font_paint32(&source, &native, &coverage, foreground, static_cast<int>(background), backgroundColor,
                         &image, [](void *context, std::size_t count) -> void * {
            auto &pixels = static_cast<Image32 *>(context)->pixels;
            if (count > pixels.max_size())
                return nullptr;
            try
            {
                pixels.resize(count);
                return pixels.data();
            }
            catch (const std::bad_alloc &)
            {
                return nullptr;
            }
        }, &bounds))
        return false;
    image.left = bounds.left;
    image.top = bounds.top;
    image.width = bounds.right - bounds.left;
    image.height = bounds.bottom - bounds.top;
    return true;
}
bool Place(const Metrics &metrics, std::int32_t x, std::int32_t y, Horizontal horizontal, Vertical vertical,
           Placement &placement)
{
    static_assert(static_cast<int>(Horizontal::left) == MM_FONT_ALIGN_LEFT &&
                  static_cast<int>(Horizontal::center) == MM_FONT_ALIGN_CENTER &&
                  static_cast<int>(Horizontal::right) == MM_FONT_ALIGN_RIGHT &&
                  static_cast<int>(Vertical::top) == MM_FONT_ALIGN_TOP &&
                  static_cast<int>(Vertical::center) == MM_FONT_ALIGN_MIDDLE &&
                  static_cast<int>(Vertical::baseline) == MM_FONT_ALIGN_BASELINE &&
                  static_cast<int>(Vertical::bottom) == MM_FONT_ALIGN_BOTTOM, "legacy text alignment values");
    const MMFontCellMetrics cell{metrics.ascent, metrics.cellHeight, metrics.externalLeading};
    MMFontPlacement native;
    if (!mm_font_place(&cell, metrics.advance, x, y, static_cast<int>(horizontal), static_cast<int>(vertical), &native))
        return false;
    placement.logical = {native.logical.left, native.logical.top, native.logical.right, native.logical.bottom};
    placement.cell = {native.cell.left, native.cell.top, native.cell.right, native.cell.bottom};
    return true;
}
} // namespace KauaiFonts
