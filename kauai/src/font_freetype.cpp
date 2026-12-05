/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "font_freetype.h"
#include "mm/freetype_face.h"
#include "platform_text.h"
#include <utility>
namespace KauaiFonts
{
namespace
{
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

} // namespace

FacePtr WrapFreeTypeFace(MMFreeTypeFace *handle, bool underline)
{
    return FacePtr(mm_freetype_bind_face(handle, KauaiText::Services(), underline));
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
FacePtr CreateFreeTypeFace(std::vector<std::uint8_t> bytes, const FreeTypeOptions &options)
{
    try
    {
        using FontBytes = std::vector<std::uint8_t>;
        const NativeRequest native(options);
        auto owner = std::make_unique<FontBytes>(std::move(bytes));
        MMFreeTypeData data{owner->data(), owner->size(), owner.release(),
                            [](void *value) { delete static_cast<FontBytes *>(value); }};
        return WrapFreeTypeFace(mm_freetype_open_owned(&data, &native.value), options.underline);
    }
    catch (const std::bad_alloc &)
    {
        return nullptr;
    }
}
FacePtr OpenFreeTypeSource(const MMFontSource *source, FreeTypeOptions options)
{
    const NativeRequest native(options);
    return WrapFreeTypeFace(mm_freetype_open_source(source, &native.value), options.underline);
}
} // namespace KauaiFonts
