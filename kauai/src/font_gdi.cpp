/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "font_gdi.h"
#include "font_gdi_raster.h"
#ifdef KAUAI_FREETYPE
#include "font_freetype.h"
#include "mm/freetype_host.h"
#endif
#include <cstring>

namespace KauaiFonts
{
FacePtr CreateGdiFace(void *nativeFont)
{
    return FacePtr(mm_gdi_face_open(nativeFont));
}

FacePtr CreateStudioFace(void *nativeFont)
{
    RecordNativeFontBootstrap();
#ifdef KAUAI_FREETYPE
    if (std::strcmp(StudioFontProvider(), "freetype") == 0)
    {
        int underline = 0;
        auto *native = mm_freetype_open_gdi_font(nativeFont, &underline);
        auto face = WrapFreeTypeFace(native, underline != 0);
        if (face)
        {
            RecordFontFace(true);
            return face;
        }
        RecordFontCreationFallback();
    }
#endif
    RecordFontFace(false);
    return CreateGdiFace(nativeFont);
}
} // namespace KauaiFonts
