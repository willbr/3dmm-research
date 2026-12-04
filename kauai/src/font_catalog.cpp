/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "font_catalog.h"
#include "mm/font_files.h"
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
    return mm_font_sources_add_file(&sources, path.c_str(), InspectFontSource) != 0;
}

bool FontCatalog::AddMemory(MMFontBytes &bytes)
{
    return mm_font_sources_add_memory(&sources, &bytes, InspectFontSource) != 0;
}

bool FontCatalog::AddDirectory(const FontPath &path)
{
    return AddTree(path, 0);
}

bool FontCatalog::AddTree(const FontPath &path, unsigned maximumDepth)
{
    return mm_font_files_visit(path.c_str(), maximumDepth, [](void *context, const MMNativePathChar *file) -> int {
        // An unreadable or unsupported font does not stop discovery.
        mm_font_sources_add_file(static_cast<MMFontSources *>(context), file, InspectFontSource);
        return 1;
    }, &sources);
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

std::vector<FamilyInfo> FontCatalog::Families(bool includeBitmaps) const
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

std::unique_ptr<Face> FontCatalog::Open(const std::string &family, FreeTypeOptions options) const
{
    const auto source = Find(family, options);
    MMFontBytes bytes{};
    if (!source || !mm_font_source_read(source, &bytes))
        return nullptr;
    options.faceIndex = source->info.face_index;
    // Explicit bitmapScale controls enlargement of a real bitmap strike.
    return CreateNativeFreeTypeFace(bytes, options);
}
} // namespace KauaiFonts
