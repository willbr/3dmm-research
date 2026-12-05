/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "font_services.h"
#include "mm/font_metrics.h"
#include "pixel_canvas.h"
#include <algorithm>
#include <cstring>
#include <limits>
namespace KauaiFonts
{
bool Face::Paint32(Text text, const KauaiPixels::Surface32 &destination, const Placement &placement,
                   std::uint32_t foreground, Background background, std::uint32_t backgroundColor, Image32 &image)
{
    image = {};
    if (!destination.pixels || destination.width <= 0 || destination.height <= 0 || destination.width > INT32_MAX / 4 ||
        destination.pitch < destination.width * 4 ||
        std::uint64_t(destination.pitch) * destination.height > std::numeric_limits<std::size_t>::max() ||
        (background != Background::transparent && background != Background::opaque && background != Background::invert))
        return false;
    Mask mask;
    if (!Rasterize(text, mask, background == Background::opaque) || mask.width < 0 || mask.height < 0 ||
        mask.pitch < mask.width || std::uint64_t(mask.pitch) * mask.height > mask.coverage.size() ||
        (!mask.background.empty() && std::uint64_t(mask.pitch) * mask.height > mask.background.size()))
        return false;
    const auto originX = std::int64_t(placement.cell.left) + mask.left,
               originY = std::int64_t(placement.cell.top) + mask.top;
    std::int64_t left = originX, top = originY, right = left + mask.width, bottom = top + mask.height;
    if (background == Background::invert || (background == Background::opaque && mask.background.empty()))
    {
        const auto &bounds = background == Background::invert ? placement.logical : placement.cell;
        left = std::min<std::int64_t>(left, bounds.left);
        right = std::max<std::int64_t>(right, bounds.right);
        top = std::min<std::int64_t>(top, bounds.top);
        bottom = std::max<std::int64_t>(bottom, bounds.bottom);
    }
    left = std::max<std::int64_t>(left, 0);
    top = std::max<std::int64_t>(top, 0);
    right = std::min<std::int64_t>(right, destination.width);
    bottom = std::min<std::int64_t>(bottom, destination.height);
    if (left >= right || top >= bottom)
        return true;
    const auto width = right - left, height = bottom - top;
    const auto count = static_cast<std::size_t>(width * height);
    if (count > image.pixels.max_size())
        return false;
    try
    {
        image.pixels.resize(count);
    }
    catch (const std::bad_alloc &)
    {
        return false;
    }
    const auto blend = [](std::uint32_t before, std::uint32_t color, std::uint8_t alpha) {
        if (!alpha)
            return before;
        std::uint32_t result = 0;
        for (unsigned shift = 0; shift < 24; shift += 8)
            result |=
                (((((before >> shift) & 255) * (255 - alpha) + ((color >> shift) & 255) * alpha + 127) / 255) << shift);
        return result;
    };
    const auto inside = [](const Bounds &bounds, std::int64_t x, std::int64_t y) {
        return x >= bounds.left && x < bounds.right && y >= bounds.top && y < bounds.bottom;
    };
    for (std::int32_t y = 0; y < height; ++y)
        for (std::int32_t x = 0; x < width; ++x)
        {
            const auto px = x + left, py = y + top;
            std::uint32_t pixel;
            std::memcpy(&pixel,
                        static_cast<const std::uint8_t *>(destination.pixels) + std::size_t(py) * destination.pitch +
                            px * 4,
                        4);
            const auto mx = px - originX, my = py - originY;
            const bool covered = mx >= 0 && mx < mask.width && my >= 0 && my < mask.height;
            const auto offset = covered ? static_cast<std::size_t>(my) * mask.pitch + static_cast<std::size_t>(mx) : 0;
            if (background == Background::invert && inside(placement.logical, px, py))
                pixel ^= 0xFFFFFF;
            if (background == Background::opaque)
            {
                const auto alpha = mask.background.empty() ? (inside(placement.cell, px, py) ? 255 : 0)
                                   : covered               ? mask.background[offset]
                                                           : 0;
                pixel = blend(pixel, backgroundColor, static_cast<std::uint8_t>(alpha));
            }
            if (covered)
                pixel = blend(pixel, foreground, mask.coverage[offset]);
            image.pixels[static_cast<std::size_t>(y) * width + x] = pixel;
        }
    image.left = static_cast<std::int32_t>(left);
    image.top = static_cast<std::int32_t>(top);
    image.width = static_cast<std::int32_t>(width);
    image.height = static_cast<std::int32_t>(height);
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
