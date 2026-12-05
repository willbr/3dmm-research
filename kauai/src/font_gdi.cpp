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
        mask = {};
        MMGlyphBounds bounds;
        const auto allocate = [](void *context, std::size_t bytes, int opaque, MMGlyphPlanes *planes) -> int {
            auto &out = *static_cast<Mask *>(context);
            if (bytes > out.coverage.max_size())
                return 0;
            try
            {
                out.coverage.resize(bytes);
                if (opaque)
                    out.background.resize(bytes);
            }
            catch (const std::bad_alloc &)
            {
                return 0;
            }
            *planes = {out.coverage.data(), opaque ? out.background.data() : nullptr};
            return 1;
        };
        if (!mm_gdi_face_rasterize(face.get(), NativeText(text), opaqueBackground, &bounds, &mask, allocate))
        {
            mask = {};
            return false;
        }
        mask.left = bounds.left;
        mask.top = bounds.top;
        mask.width = mask.pitch = bounds.width;
        mask.height = bounds.height;
        return true;
    }

    bool Paint32(Text text, const KauaiPixels::Surface32 &destination, const Placement &placement,
                 std::uint32_t foreground, Background background, std::uint32_t backgroundColor,
                 Image32 &image) override
    {
        image = {};
        const MMPixelSurface source{destination.pixels, destination.width, destination.height, destination.pitch, 32};
        const auto &logical = placement.logical;
        const auto &cell = placement.cell;
        const MMFontPlacement native{{logical.left, logical.top, logical.right, logical.bottom},
                                     {cell.left, cell.top, cell.right, cell.bottom}};
        const auto allocate = [](void *context, std::size_t count) -> void * {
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
        };
        MMPixelRect bounds;
        if (!mm_gdi_face_paint32(face.get(), NativeText(text), &source, &native, foreground,
                                 static_cast<int>(background), backgroundColor, &bounds, &image, allocate))
        {
            image = {};
            return false;
        }
        image.left = bounds.left;
        image.top = bounds.top;
        image.width = bounds.right - bounds.left;
        image.height = bounds.bottom - bounds.top;
        return true;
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
