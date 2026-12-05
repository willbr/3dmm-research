/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "font_services.h"
#include "mm/font_paint.h"
#include "pixel_canvas.h"
namespace KauaiFonts
{
bool Measure(Face &face, Text text, Metrics &metrics)
{
    MMFontFaceMetrics native{{metrics.ascent, metrics.cellHeight, metrics.externalLeading}, metrics.advance};
    const bool measured = mm_font_face_measure(&face, NativeText(text), &native) != 0;
    metrics = {native.advance, native.cell.cell_height, native.cell.ascent, native.cell.leading};
    return measured;
}
bool Rasterize(Face &face, Text text, Mask &mask, bool opaqueBackground)
{
    return mm_font_face_rasterize(&face, NativeText(text), opaqueBackground, &mask) != 0;
}
bool Paint32(Face &face, Text text, const KauaiPixels::Surface32 &destination, const Placement &placement,
             std::uint32_t foreground, Background background, std::uint32_t backgroundColor, Image32 &image)
{
    static_assert(static_cast<int>(Background::transparent) == MM_FONT_PAINT_TRANSPARENT &&
                  static_cast<int>(Background::opaque) == MM_FONT_PAINT_OPAQUE &&
                  static_cast<int>(Background::invert) == MM_FONT_PAINT_INVERT, "text background modes");
    const MMPixelSurface source{destination.pixels, destination.width, destination.height, destination.pitch, 32};
    const auto native = NativePlacement(placement);
    return mm_font_face_paint32(&face, NativeText(text), &source, &native, foreground,
                                 static_cast<int>(background), backgroundColor, &image) != 0;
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
