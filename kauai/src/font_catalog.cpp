/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "font_catalog.h"
#include "mm/freetype_face.h"
#include <exception>
#include <new>
#include <utility>

namespace KauaiFonts
{
FontCatalog::~FontCatalog()
{
    mm_font_sources_clear(&sources);
}

FontCatalog::FontCatalog(FontCatalog &&other) noexcept : sources(std::exchange(other.sources, {}))
{
}

FontCatalog &FontCatalog::operator=(FontCatalog &&other) noexcept
{
    if (this != &other)
    {
        mm_font_sources_clear(&sources);
        sources = std::exchange(other.sources, {});
    }
    return *this;
}

bool FontCatalog::AddFile(const FontPath &path)
{
    return mm_font_sources_add_file(&sources, path.c_str(), mm_freetype_inspect) != 0;
}

bool FontCatalog::AddMemory(MMFontBytes &bytes)
{
    return mm_font_sources_add_memory(&sources, &bytes, mm_freetype_inspect) != 0;
}

bool FontCatalog::AddDirectory(const FontPath &path)
{
    return AddTree(path, 0);
}

bool FontCatalog::AddTree(const FontPath &path, unsigned maximumDepth)
{
    return mm_font_sources_add_tree(&sources, path.c_str(), maximumDepth, mm_freetype_inspect) != 0;
}

const MMFontSource *FontCatalog::Find(const std::string &family, const FreeTypeOptions &options) const
{
    const auto catalog = mm_font_sources_catalog(&sources);
    std::size_t selected;
    if (!mm_font_catalog_select(&catalog, family.data(), family.size(), options.pixels, options.bold, options.italic,
                                &selected))
        return nullptr;
    return &sources.faces[selected];
}

std::vector<FamilyInfo> ReadFontFamilies(const MMFontSources &sources, bool includeBitmaps)
{
    struct FamiliesView
    {
        const MMFontSources &sources;
        std::vector<FamilyInfo> result;
        std::exception_ptr error;
    } view{sources, {}, {}};
    const auto catalog = mm_font_sources_catalog(&sources);
    if (!mm_font_catalog_families(&catalog, includeBitmaps, [](void *context, std::size_t index) -> int {
        auto &state = *static_cast<FamiliesView *>(context);
        const auto &info = state.sources.faces[index].info;
        try
        {
            state.result.push_back({std::string(info.face.family, info.face.family_length), !!info.fixed_pitch});
            return 1;
        }
        catch (...)
        {
            state.error = std::current_exception();
            return 0;
        }
    }, &view))
    {
        if (view.error)
            std::rethrow_exception(view.error);
        throw std::bad_alloc();
    }
    return std::move(view.result);
}

std::vector<FamilyInfo> FontCatalog::Families(bool includeBitmaps) const
{
    return ReadFontFamilies(sources, includeBitmaps);
}

std::unique_ptr<Face> FontCatalog::Open(const std::string &family, FreeTypeOptions options) const
{
    return OpenFreeTypeSource(Find(family, options), options);
}
} // namespace KauaiFonts
