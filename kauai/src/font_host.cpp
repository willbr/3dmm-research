/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "font_host.h"
#include <cstdlib>
#include <cstring>
#include <new>
#ifdef KAUAI_FREETYPE
#include "font_locations.h"
#include "font_names.h"
#include "mm/file_font_locations.h"
#include "studio_caption_fonts.h"
#include "mm/freetype_face.h"
#include "platform_text.h"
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
    static const bool initialized = [] {
        const std::unique_ptr<MMOwnedFileFontLocations, decltype(&mm_file_font_locations_destroy)> locations{
            mm_file_font_locations_default(), mm_file_font_locations_destroy};
        if (!locations)
            throw std::bad_alloc();
        return host.Initialize(*mm_file_font_locations_get(locations.get()));
    }();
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

bool FileFontHost::Initialize(const MMFileFontLocations &locations)
{
    return mm_file_font_host_configure(&host, &locations, mm_freetype_inspect, [](const MMFontSource *source) -> int {
        const MMFreeTypeRequest request{MM_FILE_FONT_DEFAULT_PIXELS, 0, 1, 0, 0, 1, 1, nullptr};
        const std::unique_ptr<MMFreeTypeFace, decltype(&mm_freetype_close)> face{
            mm_freetype_open_source(source, &request), mm_freetype_close};
        const MMFreeTypeText text{"Ag", 2, 1};
        MMFreeTypeMetrics metrics;
        return face && mm_freetype_measure(face.get(), KauaiText::Services(), &text, &metrics) &&
               metrics.cell.cell_height > 0;
    }) != 0;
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

#ifdef KAUAI_FREETYPE
MMCaptionFontHost *mm_studio_caption_font_host_create(void)
{
    const MMCaptionInstalledFonts installed{nullptr,
        [](void *) -> const MMFileFontHost * {
            try
            {
                return KauaiFonts::StudioFonts().NativeHost();
            }
            catch (const std::bad_alloc &)
            {
                return nullptr;
            }
        },
        [](void *, int opened) {
            if (opened)
                KauaiFonts::RecordFontFace(true);
            else
                KauaiFonts::RecordFontCreationFallback();
        }};
    return mm_caption_font_host_create(KauaiText::Services(), &installed);
}
#endif
