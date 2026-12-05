/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef KAUAI_FONT_SERVICES_H
#define KAUAI_FONT_SERVICES_H
#include "mm/font_face.h"
#include <cstddef>
#include <cstdint>
#include <vector>
#include <string>
#include <memory>
class RC;
class Region;
namespace KauaiPixels
{
struct Surface32;
struct PackedSurface;
}
namespace KauaiFonts
{
struct FamilyInfo
{
    std::string name; // UTF-8 legacy family identifier.
    bool fixedPitch = false;
};
enum class Encoding
{
    legacyBytes,
    utf16
};
inline unsigned TextUnit(Encoding encoding)
{
    if (encoding == Encoding::legacyBytes)
        return 1;
    if (encoding == Encoding::utf16)
        return 2;
    return 0;
}
struct Text
{
    const void *data;
    std::size_t units;
    Encoding encoding = Encoding::legacyBytes;
};
inline MMFontText NativeText(Text text)
{
    return {text.data, text.units, TextUnit(text.encoding)};
}
// Decode counted host text to UTF-8, preserving empty strings and embedded
// NULs. Malformed UTF-16 fails; this does not rewrite stored movie strings.
bool TextToUtf8(Text text, std::string &utf8);
struct Metrics
{
    std::int32_t advance = 0, cellHeight = 0, ascent = 0, externalLeading = 0;
};
struct Mask : MMFontMaskBuffer
{
    Mask() : MMFontMaskBuffer{} {}
    ~Mask() { mm_font_mask_clear(this); }
    Mask(const Mask &) = delete;
    Mask &operator=(const Mask &) = delete;
};
enum class Horizontal
{
    left,
    center,
    right
};
enum class Vertical
{
    top,
    center,
    baseline,
    bottom
};
struct Bounds
{
    std::int32_t left, top, right, bottom;
};
struct Placement
{
    Bounds logical; // Includes external leading, for legacy layout and boxes.
    Bounds cell;    // GDI-compatible opaque background and glyph cell origin.
};
inline MMFontPlacement NativePlacement(const Placement &placement)
{
    const auto &logical = placement.logical;
    const auto &cell = placement.cell;
    return {{logical.left, logical.top, logical.right, logical.bottom}, {cell.left, cell.top, cell.right, cell.bottom}};
}
enum class Background
{
    transparent,
    opaque,
    invert
};
struct Image32 : MMFontImageBuffer
{
    Image32() : MMFontImageBuffer{} {}
    ~Image32() { mm_font_image_clear(this); }
    Image32(const Image32 &) = delete;
    Image32 &operator=(const Image32 &) = delete;
    const MMU32 *Pixels() const { return static_cast<const MMU32 *>(view.pixels); }
};
using Face = MMFontFace;
struct FaceDeleter
{
    void operator()(Face *face) const { mm_font_face_close(face); }
};
using FacePtr = std::unique_ptr<Face, FaceDeleter>;

bool Measure(Face &, Text, Metrics &);
bool Rasterize(Face &, Text, Mask &, bool opaqueBackground = false);
// The destination stays read-only. The patch owns separate storage.
bool Paint32(Face &, Text, const KauaiPixels::Surface32 &, const Placement &, std::uint32_t, Background,
             std::uint32_t, Image32 &);
// Paint and clip into RGB555/BGR24/BGRX32 storage. Failure leaves the
// destination unchanged. Native GDI RGB555 smoothing uses its own path.
bool DrawPacked(Face &, Text, const KauaiPixels::PackedSurface &, const Placement &, std::uint32_t, Background,
                std::uint32_t, const RC *clip = nullptr, Region *region = nullptr);
bool Place(const Metrics &metrics, std::int32_t x, std::int32_t y, Horizontal horizontal, Vertical vertical,
           Placement &placement);
} // namespace KauaiFonts
#endif
