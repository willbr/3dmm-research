/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "font_freetype.h"
#include "mm/freetype_face.h"
#include "platform_text.h"
#include <cstdlib>
#include <utility>
namespace KauaiFonts
{
namespace
{
using NativeFontData = std::unique_ptr<unsigned char, decltype(&std::free)>;

class FreeTypeFace final : public Face
{
    std::vector<std::uint8_t> bytes;
    NativeFontData nativeBytes{nullptr, std::free};
    std::unique_ptr<MMFreeTypeFace, decltype(&mm_freetype_close)> face{nullptr, mm_freetype_close};
    bool underline = false;

  public:
    bool Init(std::vector<std::uint8_t> data, const FreeTypeOptions &request)
    {
        bytes = std::move(data);
        return InitMemory(bytes.data(), bytes.size(), request);
    }
    bool Init(NativeFontData data, std::size_t size, const FreeTypeOptions &request)
    {
        nativeBytes = std::move(data);
        return InitMemory(nativeBytes.get(), size, request);
    }

  private:
    bool InitMemory(const unsigned char *data, std::size_t size, const FreeTypeOptions &request)
    {
        const MMFontCellMetrics cellOverride{request.cellMetrics.ascent, request.cellMetrics.cellHeight,
                                             request.cellMetrics.externalLeading};
        const MMFreeTypeRequest native{request.pixels, request.faceIndex, request.bitmapScale, request.bold,
                                       request.italic, request.monochrome, request.legacyCellMetrics,
                                       request.useCellMetrics ? &cellOverride : nullptr};
        face.reset(mm_freetype_open(data, size, &native));
        underline = request.underline;
        return face != nullptr;
    }
    bool Measure(Text text, Metrics &metrics) override
    {
        const MMFreeTypeText input{text.data, text.units, TextUnit(text.encoding)};
        MMFreeTypeMetrics measured;
        const bool ok = mm_freetype_measure(face.get(), KauaiText::Services(), &input, &measured);
        metrics = {measured.advance, measured.cell.cell_height, measured.cell.ascent, measured.cell.leading};
        return ok;
    }
    bool Rasterize(Text text, Mask &mask, bool opaque) override
    {
        mask = {};
        const MMFreeTypeText input{text.data, text.units, TextUnit(text.encoding)};
        MMGlyphBounds bounds;
        Mask result;
        if (!mm_freetype_rasterize(face.get(), KauaiText::Services(), &input, opaque, underline, &bounds, &result,
                                  [](void *context, std::size_t size, int opaque, MMGlyphPlanes *planes) -> int {
            auto &result = *static_cast<Mask *>(context);
            try
            {
                result.coverage.resize(size);
                planes->coverage = result.coverage.data();
                if (opaque)
                {
                    result.background.resize(size);
                    planes->background = result.background.data();
                }
                return 1;
            }
            catch (...)
            {
                return 0;
            }
        }))
            return false;
        result.left = bounds.left;
        result.top = bounds.top;
        result.width = result.pitch = bounds.width;
        result.height = bounds.height;
        mask = std::move(result);
        return true;
    }
};
} // namespace
bool InspectFreeTypeFont(const std::vector<std::uint8_t> &bytes, std::vector<FontInfo> &faces)
{
    faces.clear();
    std::vector<FontInfo> result;
    if (!mm_freetype_inspect(bytes.data(), bytes.size(), [](void *context, const MMFontSourceInfo *info) -> int {
        auto &rows = *static_cast<std::vector<FontInfo> *>(context);
        const auto &face = info->face;
        try
        {
            rows.push_back({std::string(face.family, face.family_length), info->face_index, face.bitmap_pixels,
                            !!face.bold, !!face.italic, !!info->fixed_pitch});
            return 1;
        }
        catch (...)
        {
            return 0;
        }
    }, &result))
        return false;
    faces.swap(result);
    return true;
}
std::unique_ptr<Face> CreateFreeTypeFace(std::vector<std::uint8_t> bytes, const FreeTypeOptions &options)
{
    try
    {
        std::unique_ptr<FreeTypeFace> face(new FreeTypeFace);
        if (!face->Init(std::move(bytes), options))
            return nullptr;
        return face;
    }
    catch (const std::bad_alloc &)
    {
        return nullptr;
    }
}
std::unique_ptr<Face> OpenFreeTypeSource(const MMFontSource *source, FreeTypeOptions options)
{
    MMFontBytes bytes{};
    if (!source || !mm_font_source_read(source, &bytes))
        return nullptr;
    options.faceIndex = source->info.face_index;
    NativeFontData data{bytes.data, std::free};
    try
    {
        auto face = std::make_unique<FreeTypeFace>();
        if (!face->Init(std::move(data), bytes.size, options))
            return nullptr;
        return face;
    }
    catch (const std::bad_alloc &)
    {
        return nullptr;
    }
}
} // namespace KauaiFonts
