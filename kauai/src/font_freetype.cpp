/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "font_freetype.h"
#include "mm/freetype_face.h"
#include "mm/freetype_host.h"
#include "platform_text.h"
#include <utility>
namespace KauaiFonts
{
namespace
{
using NativeFace = std::unique_ptr<MMFreeTypeFace, decltype(&mm_freetype_close)>;

MMFreeTypeData OwnFontBytes(std::vector<std::uint8_t> bytes)
{
    using FontBytes = std::vector<std::uint8_t>;
    auto owner = std::make_unique<FontBytes>(std::move(bytes));
    return {owner->data(), owner->size(), owner.release(), [](void *value) { delete static_cast<FontBytes *>(value); }};
}

struct NativeRequest
{
    MMFontCellMetrics cellOverride;
    MMFreeTypeRequest value;

    explicit NativeRequest(const FreeTypeOptions &request)
        : cellOverride{request.cellMetrics.ascent, request.cellMetrics.cellHeight, request.cellMetrics.externalLeading},
          value{request.pixels, request.faceIndex, request.bitmapScale, request.bold, request.italic,
                request.monochrome, request.legacyCellMetrics, request.useCellMetrics ? &cellOverride : nullptr}
    {
    }
};

class FreeTypeFace final : public Face
{
    NativeFace face;
    bool underline;

  public:
    FreeTypeFace(NativeFace face, bool underline) : face(std::move(face)), underline(underline)
    {
    }

  private:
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

std::unique_ptr<Face> WrapFreeTypeFace(MMFreeTypeFace *handle, bool underline)
{
    NativeFace face{handle, mm_freetype_close};
    if (!face)
        return nullptr;
    try
    {
        return std::make_unique<FreeTypeFace>(std::move(face), underline);
    }
    catch (const std::bad_alloc &)
    {
        return nullptr;
    }
}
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
        const NativeRequest native(options);
        MMFreeTypeData data = OwnFontBytes(std::move(bytes));
        return WrapFreeTypeFace(mm_freetype_open_owned(&data, &native.value), options.underline);
    }
    catch (const std::bad_alloc &)
    {
        return nullptr;
    }
}
#ifdef _WIN32
std::unique_ptr<Face> CreateGdiSelectedFreeTypeFace(std::vector<std::uint8_t> sfnt, const MMFreeTypeGdiRequest &selected,
                                                   bool underline)
{
    try
    {
        MMFreeTypeData data = sfnt.empty() ? MMFreeTypeData{} : OwnFontBytes(std::move(sfnt));
        return WrapFreeTypeFace(mm_freetype_open_gdi_selected(&selected, data.release ? &data : nullptr), underline);
    }
    catch (const std::bad_alloc &)
    {
        return nullptr;
    }
}
#endif

std::unique_ptr<Face> OpenFreeTypeSource(const MMFontSource *source, FreeTypeOptions options)
{
    const NativeRequest native(options);
    return WrapFreeTypeFace(mm_freetype_open_source(source, &native.value), options.underline);
}
} // namespace KauaiFonts
