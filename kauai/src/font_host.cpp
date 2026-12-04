/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "font_host.h"
#include <cstdlib>
#include <cstring>
#ifdef KAUAI_FREETYPE
#include "font_locations.h"
#include "font_names.h"
#endif
namespace KauaiFonts
{
namespace
{
ProviderStats stats; // Studio's UI-thread service, like the graphics ports.
#ifdef KAUAI_FREETYPE
FileFontHost &StudioFonts()
{
    static FileFontHost host;
    static const bool initialized = host.Initialize(DefaultFontLocations());
    (void)initialized;
    return host;
}
#endif
} // namespace
#ifdef KAUAI_FREETYPE
FileFontHost::~FileFontHost()
{
    mm_file_font_host_clear(&host);
}

bool FileFontHost::Initialize(const FontLocations &locations)
{
    try
    {
        std::vector<MMFileFontRoot> roots;
        std::vector<MMFileFontName> fallbacks;
        roots.reserve(locations.roots.size());
        for (const auto &root : locations.roots)
            roots.push_back({root.path.c_str(), root.recursive});
        fallbacks.reserve(locations.systemFamilies.size());
        for (const auto &family : locations.systemFamilies)
            fallbacks.push_back({family.data(), family.size()});
        const MMFileFontLocations configuration{roots.data(), roots.size(), locations.systemBitmap.c_str(),
                                                fallbacks.data(), fallbacks.size()};
        return mm_file_font_host_configure(&host, &configuration, InspectFontSource, [](const MMFontSource *source) -> int {
            FreeTypeOptions request;
            request.pixels = MM_FILE_FONT_DEFAULT_PIXELS;
            request.legacyCellMetrics = true;
            const auto face = OpenFreeTypeSource(source, request);
            Metrics metrics;
            return face && face->Measure({"Ag", 2}, metrics) && metrics.cellHeight > 0;
        }) != 0;
    }
    catch (const std::bad_alloc &)
    {
        return false;
    }
}
bool FileFontHost::Families(std::vector<FamilyInfo> &families) const
{
    families.clear();
    std::vector<FamilyInfo> result;
    if (!mm_file_font_host_families(&host, [](void *context, const char *name, size_t length, int fixedPitch) -> int {
        auto &result = *static_cast<std::vector<FamilyInfo> *>(context);
        try
        {
            result.push_back({std::string(name, length), !!fixedPitch});
            return 1;
        }
        catch (const std::bad_alloc &)
        {
            return 0;
        }
    }, &result))
        return false;
    families.swap(result);
    return true;
}
std::unique_ptr<Face> FileFontHost::Open(Text family, std::int32_t pixels, bool bold, bool italic, bool underline) const
{
    try
    {
        std::string name;
        if (!NameToUtf8(family, name))
            return nullptr;
        FreeTypeOptions request;
        request.pixels = pixels;
        request.bold = bold;
        request.italic = italic;
        request.underline = underline;
        request.legacyCellMetrics = true;
        const auto source = mm_file_font_host_find(&host, name.data(), name.size(), pixels, bold, italic);
        return OpenFreeTypeSource(source, request);
    }
    catch (const std::bad_alloc &)
    {
        return nullptr;
    }
}
#endif
const char *StudioFontProvider()
{
#ifdef KAUAI_FREETYPE
#if defined(_WIN32) && !defined(KAUAI_PORTABLE_RUNTIME)
    const auto name = std::getenv("KAUAI_FONT_PROVIDER");
    return name && std::strcmp(name, "gdi") == 0 ? "gdi" : "freetype";
#else
    return "freetype";
#endif
#else
#if defined(_WIN32) && !defined(KAUAI_PORTABLE_RUNTIME)
    return "gdi";
#else
    return "none";
#endif
#endif
}
ProviderStats FontProviderStats()
{
    return stats;
}
void RecordFontFallback(bool measurement)
{
    if (std::strcmp(StudioFontProvider(), "freetype"))
        return;
    if (measurement)
        ++stats.nativeMeasurements;
    else
        ++stats.nativeDraws;
}
void RecordFontEnumeration(bool portable)
{
    if (portable)
        ++stats.portableEnumerations;
    else
        ++stats.nativeEnumerations;
}
void RecordNativeFontBootstrap()
{
    ++stats.nativeBootstraps;
}
void RecordFontFace(bool portable)
{
    if (portable)
        ++stats.portable;
    else
        ++stats.native;
}
void RecordFontCreationFallback()
{
    ++stats.fallback;
}
bool StudioFontFamilies(std::vector<FamilyInfo> &families)
{
    families.clear();
#ifdef KAUAI_FREETYPE
    try
    {
        return StudioFonts().Families(families);
    }
    catch (const std::bad_alloc &)
    {
        return false;
    }
#else
    return false;
#endif
}
std::unique_ptr<Face> CreateStudioFace(Text family, std::int32_t pixels, bool bold, bool italic, bool underline)
{
#ifdef KAUAI_FREETYPE
    try
    {
        auto face = StudioFonts().Open(family, pixels, bold, italic, underline);
        if (face)
            RecordFontFace(true);
        else
            RecordFontCreationFallback();
        return face;
    }
    catch (const std::bad_alloc &)
    {
        RecordFontCreationFallback();
        return nullptr;
    }
#else
    return nullptr;
#endif
}
} // namespace KauaiFonts
