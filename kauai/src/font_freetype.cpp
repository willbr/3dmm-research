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
struct Glyph
{
    MMGlyphPosition position{};
    MMGlyphMask mask{};

    Glyph() = default;
    Glyph(Glyph &&other) noexcept : position(other.position), mask(std::exchange(other.mask, {}))
    {
    }
    ~Glyph()
    {
        mm_glyph_mask_clear(&mask);
    }
};
using NativeFontData = std::unique_ptr<unsigned char, decltype(&std::free)>;

class FreeTypeFace final : public Face
{
    std::vector<std::uint8_t> bytes;
    NativeFontData nativeBytes{nullptr, std::free};
    std::unique_ptr<MMFreeTypeFace, decltype(&mm_freetype_close)> face{nullptr, mm_freetype_close};
    bool underline = false;

    bool Run(Text text, Metrics &metrics, std::vector<Glyph> *glyphs)
    {
        MMFreeTypeRun run;
        mm_freetype_begin_run(face.get(), &run);
        metrics = {0, run.cell.cell_height, run.cell.ascent, run.cell.leading};
        std::vector<std::uint32_t> characters;
        if (!mm_text_host_characters(KauaiText::Services(), text.data, text.units, TextUnit(text.encoding),
                                     run.byte_charmap, &characters, [](void *context, MMU32 character) -> int {
            try
            {
                static_cast<std::vector<std::uint32_t> *>(context)->push_back(character);
                return 1;
            }
            catch (...)
            {
                return 0;
            }
        }))
            return false;
        for (auto character : characters)
        {
            if (glyphs)
            {
                Glyph glyph;
                if (!mm_freetype_glyph(face.get(), character, &run.layout, &glyph.position, &glyph.mask))
                    return false;
                glyphs->push_back(std::move(glyph));
            }
            else if (!mm_freetype_glyph(face.get(), character, &run.layout, nullptr, nullptr))
                return false;
        }
        metrics.advance = run.layout.pen;
        return true;
    }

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
        try
        {
            return Run(text, metrics, nullptr);
        }
        catch (const std::bad_alloc &)
        {
            return false;
        }
    }
    bool Rasterize(Text text, Mask &mask, bool opaque) override
    {
        mask = {};
        try
        {
            Metrics metrics;
            std::vector<Glyph> glyphs;
            if (!Run(text, metrics, &glyphs))
                return false;
            const MMGlyphRun run{metrics.advance, metrics.ascent, metrics.cellHeight, opaque, underline,
                                 glyphs.size(), &glyphs, [](const void *context, std::size_t i, MMPositionedGlyph *out) {
                const auto &glyph = (*static_cast<const std::vector<Glyph> *>(context))[i];
                *out = {glyph.position.x, glyph.position.y, &glyph.mask};
            }};
            MMGlyphBounds bounds{};
            Mask result;
            if (!mm_glyph_run_compose(&run, &bounds, &result,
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
        catch (const std::bad_alloc &)
        {
            mask = {};
            return false;
        }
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
