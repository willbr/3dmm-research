/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "font_catalog.h"
#include "mm/font_catalog.h"
#include <algorithm>
#include <exception>
#include <new>
namespace KauaiFonts
{
namespace
{
struct File
{
    KauaiFiles::FileHandle value;
    ~File()
    {
        KauaiFiles::Close(value);
    }
};
struct Directory
{
    KauaiFiles::DirectoryHandle value = nullptr;
    ~Directory()
    {
        if (value)
            KauaiFiles::CloseDirectory(value);
    }
};
bool Read(const FontPath &path, std::vector<std::uint8_t> &bytes)
{
    KauaiFiles::OpenOptions options;
    options.denyWrite = false;
    File file = {KauaiFiles::Open(path.c_str(), options)};
    std::uint32_t size = 0;
    if (!file.value || !KauaiFiles::Size(file.value, &size) || !size || size > INT32_MAX)
        return false;
    bytes.resize(size);
    return KauaiFiles::Read(file.value, bytes.data(), size);
}
MMFontCatalogSource CatalogSource(const std::vector<FontSource> &sources)
{
    return {&sources, sources.size(), [](const void *context, std::size_t index, MMFontCatalogFace *out) {
        const auto &face = (*static_cast<const std::vector<FontSource> *>(context))[index].info;
        *out = {face.family.data(), face.family.size(), face.bitmapPixels, face.bold, face.italic};
    }};
}
bool IsFont(const FontPath &path)
{
    auto dot = path.find_last_of(static_cast<KauaiFiles::PathChar>('.'));
    if (dot == FontPath::npos)
        return false;
    std::string extension;
    for (auto i = dot; i < path.size(); ++i)
    {
        if (path[i] > 127 || path[i] < 0)
            return false;
        const auto ch = static_cast<char>(path[i]);
        extension.push_back(ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch + ('a' - 'A')) : ch);
    }
    return extension == ".ttf" || extension == ".otf" || extension == ".ttc" || extension == ".otc" ||
           extension == ".fon" || extension == ".fnt" || extension == ".dfont";
}
} // namespace
bool FontCatalog::AddFile(const FontPath &path)
{
    try
    {
        std::vector<std::uint8_t> bytes;
        std::vector<FontInfo> faces;
        if (!Read(path, bytes) || !InspectFreeTypeFont(bytes, faces))
            return false;
        std::vector<FontSource> additions;
        for (const auto &face : faces)
        {
            const auto duplicate = std::find_if(sources.begin(), sources.end(), [&](const FontSource &source) {
                return source.path == path && source.info.faceIndex == face.faceIndex;
            });
            if (duplicate == sources.end())
                additions.push_back({path, face});
        }
        sources.reserve(sources.size() + additions.size());
        for (auto &source : additions)
            sources.push_back(std::move(source));
        return true;
    }
    catch (const std::bad_alloc &)
    {
        return false;
    }
}
bool FontCatalog::AddMemory(std::vector<std::uint8_t> bytes)
{
    try
    {
        std::vector<FontInfo> faces;
        if (!InspectFreeTypeFont(bytes, faces))
            return false;
        auto data = std::make_shared<const std::vector<std::uint8_t>>(std::move(bytes));
        std::vector<FontSource> additions;
        for (const auto &face : faces)
            additions.push_back({{}, face, data});
        sources.reserve(sources.size() + additions.size());
        for (auto &source : additions)
            sources.push_back(std::move(source));
        return true;
    }
    catch (const std::bad_alloc &)
    {
        return false;
    }
}
bool FontCatalog::AddDirectory(const FontPath &path)
{
    return AddDirectoryDepth(path, 0);
}
bool FontCatalog::AddTree(const FontPath &path, unsigned maximumDepth)
{
    return maximumDepth <= 32 && AddDirectoryDepth(path, maximumDepth);
}
bool FontCatalog::AddDirectoryDepth(const FontPath &path, unsigned depth)
{
    try
    {
        FontPath prefix = path;
        if (prefix.empty())
            return false;
        if (!KauaiFiles::IsSeparator(prefix.back()))
            prefix += KauaiFiles::Separator();
        Directory directory;
        KauaiFiles::DirectoryEntry entry;
        auto state =
            KauaiFiles::First((prefix + static_cast<KauaiFiles::PathChar>('*')).c_str(), &directory.value, &entry);
        std::vector<FontPath> paths, directories;
        for (; state == KauaiFiles::Iteration::Entry; state = KauaiFiles::Next(directory.value, &entry))
        {
            if (entry.info.link ||
                (entry.name[0] == '.' && (!entry.name[1] || (entry.name[1] == '.' && !entry.name[2]))))
                continue;
            if (entry.info.directory)
            {
                if (depth)
                    directories.push_back(prefix + entry.name);
            }
            else if (IsFont(entry.name))
                paths.push_back(prefix + entry.name);
        }
        if (state == KauaiFiles::Iteration::Error)
            return false;
        std::sort(paths.begin(), paths.end());
        for (const auto &file : paths)
            AddFile(file);
        std::sort(directories.begin(), directories.end());
        bool complete = true;
        for (const auto &directory : directories)
            complete = AddDirectoryDepth(directory, depth - 1) && complete;
        return complete;
    }
    catch (const std::bad_alloc &)
    {
        return false;
    }
}
const FontSource *FontCatalog::Find(const std::string &family, const FreeTypeOptions &options) const
{
    const auto catalog = CatalogSource(sources);
    std::size_t selected;
    return mm_font_catalog_select(&catalog, family.data(), family.size(), options.pixels, options.bold, options.italic,
                                  &selected) ? &sources[selected] : nullptr;
}
std::vector<FamilyInfo> FontCatalog::Families(bool includeBitmaps) const
{
    struct FamiliesView
    {
        const std::vector<FontSource> &sources;
        std::vector<FamilyInfo> result;
        std::exception_ptr error;
    } view{sources, {}, {}};
    const auto catalog = CatalogSource(sources);
    if (!mm_font_catalog_families(&catalog, includeBitmaps, [](void *context, std::size_t index) -> int {
        auto &view = *static_cast<FamiliesView *>(context);
        try
        {
            const auto &face = view.sources[index].info;
            view.result.push_back({face.family, face.fixedPitch});
            return 1;
        }
        catch (...) { view.error = std::current_exception(); return 0; }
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
    try
    {
        const auto source = Find(family, options);
        std::vector<std::uint8_t> bytes;
        if (!source)
            return nullptr;
        if (source->bytes)
            bytes = *source->bytes;
        else if (!Read(source->path, bytes))
            return nullptr;
        options.faceIndex = source->info.faceIndex;
        // Legacy bitmap fonts select a real strike. They do not
        // multiply the bitmap to approximate an unsupported character height.
        // Explicit bitmapScale remains available to callers requesting scaling.
        return CreateFreeTypeFace(std::move(bytes), options);
    }
    catch (const std::bad_alloc &)
    {
        return nullptr;
    }
}
} // namespace KauaiFonts
