/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef KAUAI_FONT_HOST_H
#define KAUAI_FONT_HOST_H
#include "font_services.h"
#include "studio_font_host.h"
namespace KauaiFonts
{
inline FacePtr CreateStudioFace(Text family, std::int32_t pixels, bool bold, bool italic, bool underline)
{
    return FacePtr(mm_studio_font_open(NativeText(family), pixels, bold, italic, underline));
}
struct ProviderStats
{
    std::uint64_t portable = 0, native = 0, fallback = 0, nativeDraws = 0, nativeMeasurements = 0;
    std::uint64_t nativeBootstraps = 0;
    std::uint64_t portableEnumerations = 0, nativeEnumerations = 0;
};
inline ProviderStats FontProviderStats()
{
    const auto stats = mm_studio_font_stats();
    const auto value = [](MMRuntimeCounter count) { return std::uint64_t(count.high) << 32 | count.low; };
    return {value(stats.portable), value(stats.native), value(stats.fallback), value(stats.native_draws),
            value(stats.native_measurements), value(stats.native_bootstraps), value(stats.portable_enumerations),
            value(stats.native_enumerations)};
}
inline const char *StudioFontProvider() { return mm_studio_font_provider_name(); }
} // namespace KauaiFonts
#endif
