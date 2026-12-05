/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef KAUAI_FONT_LOCATIONS_H
#define KAUAI_FONT_LOCATIONS_H
#include "font_freetype.h"
#include "mm/file_font_host.h"
namespace KauaiFonts
{
bool ReadFileFontFamilies(const MMFileFontHost *, std::vector<FamilyInfo> &families);
std::unique_ptr<Face> OpenFileFont(const MMFileFontHost *, Text family, std::int32_t pixels, bool bold, bool italic,
                                   bool underline);
} // namespace KauaiFonts
#endif
