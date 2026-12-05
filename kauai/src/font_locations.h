/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef KAUAI_FONT_LOCATIONS_H
#define KAUAI_FONT_LOCATIONS_H
#include "font_freetype.h"
#include "mm/file_font_host.h"
namespace KauaiFonts
{
class FileFontHost
{
    MMFileFontHost host{};

  public:
    FileFontHost() = default;
    ~FileFontHost();
    FileFontHost(const FileFontHost &) = delete;
    FileFontHost &operator=(const FileFontHost &) = delete;
    // Transactional: a failed discovery leaves an existing host usable.
    bool Initialize(const MMFileFontLocations &locations);
    const MMFileFontHost *NativeHost() const { return &host; }
    bool Families(std::vector<FamilyInfo> &families) const;
    std::unique_ptr<Face> Open(Text family, std::int32_t pixels, bool bold, bool italic, bool underline) const;
};
} // namespace KauaiFonts
#endif
