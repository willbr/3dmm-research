/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef KAUAI_FONT_GDI_H
#define KAUAI_FONT_GDI_H
#include "font_host.h"
#include "font_gdi_raster.h"
namespace KauaiFonts
{
// Private Windows bootstrap. The face clones the font; it never retains a
// borrowed HDC or requires GraphicsPort to draw or measure its text.
inline FacePtr CreateGdiFace(void *nativeFont) { return FacePtr(mm_gdi_face_open(nativeFont)); }
inline FacePtr CreateStudioFace(void *nativeFont) { return FacePtr(mm_studio_font_open_native(nativeFont)); }
} // namespace KauaiFonts
#endif
