/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "font_gdi.h"
#include "font_gdi_raster.h"
#include "pixel_canvas.h"
#ifdef KAUAI_FREETYPE
#include "font_freetype.h"
#include "mm/freetype_host.h"
#endif
#include <cstring>
#include <utility>

namespace KauaiFonts
{
namespace
{
MMGdiText NativeText(Text text)
{
    return {text.data, text.units, TextUnit(text.encoding)};
}

using NativeFace = std::unique_ptr<MMGdiFace, decltype(&mm_gdi_face_close)>;

class GdiFace final : public Face
{
    NativeFace face;

  public:
    explicit GdiFace(NativeFace native) : face(std::move(native)) {}

    bool Measure(Text text, Metrics &metrics) override
    {
        MMFontCellMetrics cell;
        MMI32 advance;
        if (!mm_gdi_face_measure(face.get(), NativeText(text), &cell, &advance))
            return false;
        metrics = {advance, cell.cell_height, cell.ascent, cell.leading};
        return true;
    }

    bool Rasterize(Text text, Mask &mask, bool opaqueBackground) override
    {
        return mm_gdi_face_rasterize(face.get(), NativeText(text), opaqueBackground, &mask) != 0;
    }

    bool Paint32(Text text, const KauaiPixels::Surface32 &destination, const Placement &placement,
                 std::uint32_t foreground, Background background, std::uint32_t backgroundColor,
                 Image32 &image) override
    {
        const MMPixelSurface source{destination.pixels, destination.width, destination.height, destination.pitch, 32};
        const auto &logical = placement.logical;
        const auto &cell = placement.cell;
        const MMFontPlacement native{{logical.left, logical.top, logical.right, logical.bottom},
                                     {cell.left, cell.top, cell.right, cell.bottom}};
        return mm_gdi_face_paint32(face.get(), NativeText(text), &source, &native, foreground,
                                   static_cast<int>(background), backgroundColor, &image) != 0;
    }
};
} // namespace

std::unique_ptr<Face> CreateGdiFace(void *nativeFont)
{
    NativeFace native(mm_gdi_face_open(nativeFont), mm_gdi_face_close);
    if (!native)
        return nullptr;
    return std::make_unique<GdiFace>(std::move(native));
}

std::unique_ptr<Face> CreateStudioFace(void *nativeFont)
{
    RecordNativeFontBootstrap();
#ifdef KAUAI_FREETYPE
    if (std::strcmp(StudioFontProvider(), "freetype") == 0)
    {
        int underline = 0;
        auto *native = mm_freetype_open_gdi_font(nativeFont, &underline);
        auto face = WrapFreeTypeFace(native, underline != 0);
        if (face)
        {
            RecordFontFace(true);
            return face;
        }
        RecordFontCreationFallback();
    }
#endif
    RecordFontFace(false);
    return CreateGdiFace(nativeFont);
}
} // namespace KauaiFonts
