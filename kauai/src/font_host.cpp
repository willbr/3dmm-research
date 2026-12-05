/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "font_host.h"
#include <cstdlib>
#include <cstring>
#include <new>
#ifdef KAUAI_FREETYPE
#include "font_locations.h"
#include "font_names.h"
#include "studio_caption_fonts.h"
#include "platform_text.h"
#endif
namespace KauaiFonts
{
namespace
{
ProviderStats stats; // Studio's UI-thread service, like the graphics ports.
} // namespace
#ifdef KAUAI_FREETYPE
bool ReadFileFontFamilies(const MMFileFontHost *host, std::vector<FamilyInfo> &families)
{
    families.clear();
    std::vector<FamilyInfo> result;
    if (!host || !mm_file_font_host_families(host, [](void *context, const char *name, size_t length, int fixedPitch) -> int {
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
std::unique_ptr<Face> OpenFileFont(const MMFileFontHost *host, Text family, std::int32_t pixels, bool bold, bool italic,
                                   bool underline)
{
    try
    {
        std::string name;
        if (!host || !NameToUtf8(family, name))
            return nullptr;
        FreeTypeOptions request;
        request.pixels = pixels;
        request.bold = bold;
        request.italic = italic;
        request.underline = underline;
        request.legacyCellMetrics = true;
        const auto source = mm_file_font_host_find(host, name.data(), name.size(), pixels, bold, italic);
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
#ifdef KAUAI_FREETYPE
    return ReadFileFontFamilies(mm_studio_file_font_host(), families);
#else
    families.clear();
    return false;
#endif
}
std::unique_ptr<Face> CreateStudioFace(Text family, std::int32_t pixels, bool bold, bool italic, bool underline)
{
#ifdef KAUAI_FREETYPE
    auto face = OpenFileFont(mm_studio_file_font_host(), family, pixels, bold, italic, underline);
    if (face)
        RecordFontFace(true);
    else
        RecordFontCreationFallback();
    return face;
#else
    return nullptr;
#endif
}
} // namespace KauaiFonts

#ifdef KAUAI_FREETYPE
MMCaptionFontHost *mm_studio_caption_font_host_create(void)
{
    const MMCaptionInstalledFonts installed{nullptr,
        [](void *) { return mm_studio_file_font_host(); },
        [](void *, int opened) {
            if (opened)
                KauaiFonts::RecordFontFace(true);
            else
                KauaiFonts::RecordFontCreationFallback();
        }};
    return mm_caption_font_host_create(KauaiText::Services(), &installed);
}
#endif
