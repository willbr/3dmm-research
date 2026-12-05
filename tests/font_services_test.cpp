/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "font_services.h"
#include "font_names.h"
#include "pixel_buffer.h"
#include "pixel_canvas.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "kauai_core.h"
#include "region.h"
#undef size
ASSERTNAME
void WarnProc(schar *, LegacyLong, schar *) {}
bool FAssertProc(schar *, LegacyLong, schar *, void *, LegacyLong) { std::abort(); }
struct TestFace
{
    bool invalid = false;
    int closes = 0;
};
static const MMFontFaceOps testFaceOps{
    [](void *context) { ++static_cast<TestFace *>(context)->closes; },
    [](void *, MMFontText, MMFontFaceMetrics *metrics) -> int {
        *metrics = {{1, 1, 0}, 2};
        return 1;
    },
    [](void *context, MMFontText, int, MMFontMaskBuffer *mask) -> int {
        MMGlyphPlanes planes;
        if (!mm_font_mask_allocate(mask, 2, 0, &planes))
            return 0;
        mask->bounds = {0, 0, static_cast<TestFace *>(context)->invalid ? 10 : 2, 1};
        planes.coverage[0] = 128;
        planes.coverage[1] = 255;
        return 1;
    },
    nullptr};
int main()
{
    using namespace KauaiFonts;
    for (const std::string name : {"Arial", "Caf\xC3\xA9", "\xE6\xBC\xA2", "\xF0\x9F\x8E\xAC"})
    {
        std::vector<std::uint8_t> encoded;
        std::string restored;
        if (!NameFromUtf8(name, Encoding::utf16, encoded) ||
            !NameToUtf8({encoded.data(), encoded.size() / 2, Encoding::utf16}, restored) || restored != name)
            return 1;
        if (NameFromUtf8(name, Encoding::legacyBytes, encoded) &&
            (!NameToUtf8({encoded.data(), encoded.size()}, restored) || restored != name))
            return 1;
    }
    for (const std::string invalid : {"", "\x80", "\xC0\xAF", "\xE0\x80\xAF", "\xED\xA0\x80", "\xF0\x80\x80\xAF",
                                      "\xF4\x90\x80\x80", "\xF5\x80\x80\x80", "\xE2\x82", "\xE2 A"})
    {
        std::vector<std::uint8_t> encoded = {1, 2};
        if (NameFromUtf8(invalid, Encoding::utf16, encoded) || !encoded.empty())
            return 1;
    }
    std::vector<std::uint8_t> encoded;
    std::string restored;
    const char16_t invalidUnits[] = {0xD800, 'A'};
    const char embedded[] = {'A', 0, 'B'};
    if (!TextToUtf8({embedded, 3}, restored) || restored != std::string(embedded, 3) ||
        !TextToUtf8({nullptr, 0}, restored) || !restored.empty())
        return 1;
    if (NameToUtf8({invalidUnits, 2, Encoding::utf16}, restored) || !restored.empty() ||
        NameToUtf8({embedded, 3}, restored) || NameToUtf8({nullptr, 1}, restored) ||
        NameFromUtf8(std::string(embedded, 3), Encoding::utf16, encoded))
        return 1;
    const Metrics metrics = {21, 12, 9, 3};
    Placement placement;
    if (!Place(metrics, 30, 40, Horizontal::center, Vertical::baseline, placement) || placement.logical.left != 20 ||
        placement.logical.right != 41 || placement.logical.top != 31 || placement.logical.bottom != 46 ||
        placement.cell.bottom != 43 || placement.cell.left != 19)
        return 1;
    if (!Place(metrics, 30, 40, Horizontal::right, Vertical::bottom, placement) || placement.logical.left != 9 ||
        placement.logical.top != 25 || placement.logical.bottom != 40 || placement.cell.top != 28 ||
        placement.cell.bottom != 40)
        return 1;
    if (Place(metrics, INT32_MAX, 0, Horizontal::left, Vertical::top, placement) ||
        Place({21, 12, 13, 0}, 0, 0, Horizontal::left, Vertical::top, placement))
        return 1;
    TestFace fixture;
    Face face{&fixture, &testFaceOps};
    std::uint32_t pixels[12];
    for (auto &pixel : pixels)
        pixel = 0x112233;
    KauaiPixels::Surface32 surface = {pixels, 4, 3, 16};
    Placement glyph;
    if (!Place({2, 1, 1, 0}, 1, 1, Horizontal::left, Vertical::top, glyph))
        return 1;
    Image32 image;
    if (!Paint32(face, {"A", 1}, surface, glyph, 0xFF0000, Background::transparent, 0, image) ||
        image.view.left != 1 || image.view.top != 1 || image.view.width != 2 || image.view.height != 1 ||
        image.Pixels()[0] != 0x881119 || image.Pixels()[1] != 0xFF0000)
        return 1;
    if (!Paint32(face, {"A", 1}, surface, glyph, 0xFF0000, Background::opaque, 0xFF, image) ||
        image.Pixels()[0] != 0x80007F)
        return 1;
    if (!Paint32(face, {"A", 1}, surface, glyph, 0xFF0000, Background::invert, 0, image) ||
        image.Pixels()[0] != 0xF76E66)
        return 1;
    // Frozen half-coverage red over white: preserve untouched packed samples,
    // clear RGB555's unused bit for ink and retain row padding/clip holes.
    for (int depth : {16, 24, 32})
    {
        const int pitch = depth == 16 ? 12 : depth == 24 ? 16 : 20;
        std::vector<std::uint8_t> packed(pitch * 3, 0xFF);
        auto before = packed;
        KauaiPixels::PackedSurface target{packed.data(), 4, 3, pitch, depth};
        RC clip(0, 0, 4, 3), hole(2, 1, 3, 2);
        auto region = Region::PregnNew(&clip);
        if (!region || !region->FDiffRc(&hole))
            return 1;
        const auto baseline = KauaiPixels::PixelBuffers();
        if (!DrawPacked(face, {"A", 1}, target, glyph, 0xFF0000, Background::transparent, 0, &clip, region))
            return 1;
        const auto drawn = KauaiPixels::PixelBuffers();
        const auto scratchCount = depth == 16 ? 2u : depth == 24 ? 1u : 0u;
        if (drawn.liveBuffers != baseline.liveBuffers || drawn.liveBytes != baseline.liveBytes ||
            drawn.allocations != baseline.allocations + scratchCount)
            return 1;
        const auto offset = pitch + depth / 8;
        if (depth == 16)
        {
            before[offset] = 0xEF;
            before[offset + 1] = 0x7D;
        }
        else
        {
            before[offset] = 0x7F;
            before[offset + 1] = 0x7F;
            before[offset + 2] = 0xFF;
            if (depth == 32)
                before[offset + 3] = 0;
        }
        if (packed != before)
            return 1;
        fixture.invalid = true;
        if (DrawPacked(face, {"A", 1}, target, glyph, 0, Background::opaque, 0, &clip, region) || packed != before)
            return 1;
        fixture.invalid = false;
        const auto rejected = KauaiPixels::PixelBuffers();
        if (rejected.liveBuffers != baseline.liveBuffers || rejected.liveBytes != baseline.liveBytes ||
            rejected.allocations != drawn.allocations + (depth != 32 ? 1u : 0u))
            return 1;
        // Overflow denies the snapshot before any destination read or publish.
        target.depth = 16;
        target.width = INT32_MAX;
        if (DrawPacked(face, {"A", 1}, target, glyph, 0, Background::transparent, 0) || packed != before)
            return 1;
        target.depth = 4;
        if (DrawPacked(face, {"A", 1}, target, glyph, 0, Background::transparent, 0) || packed != before)
            return 1;
        const auto denied = KauaiPixels::PixelBuffers();
        if (denied.liveBuffers != baseline.liveBuffers || denied.liveBytes != baseline.liveBytes ||
            denied.allocations != rejected.allocations)
            return 1;
        ReleasePpo(&region);
    }
    fixture.invalid = true;
    if (Paint32(face, {"A", 1}, surface, glyph, 0, Background::transparent, 0, image) ||
        image.view.count || image.view.pixels)
        return 1;
    for (auto pixel : pixels)
        if (pixel != 0x112233)
            return 1;
    mm_font_face_close(&face);
    if (fixture.closes != 1)
        return 1;
    std::puts("Font layout: alignment, baseline, external leading and overflow passed.");
    return 0;
}
