/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef KAUAI_FONT_LOCATIONS_H
#define KAUAI_FONT_LOCATIONS_H
#include "font_freetype.h"
#include "mm/file_font_host.h"
#include "studio_font_host.h"
namespace KauaiFonts
{
inline FacePtr OpenFileFont(const MMFileFontHost *host, Text family, std::int32_t pixels, bool bold, bool italic,
                            bool underline)
{
    return FacePtr(mm_studio_font_open_file(host, NativeText(family), pixels, bold, italic, underline));
}
} // namespace KauaiFonts
#endif
