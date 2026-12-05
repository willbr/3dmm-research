/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "font_services.h"
#include "pixel_canvas.h"
#include "pixel_buffer.h"
#include "kauai_core.h"
#include "region.h"
#undef size
ASSERTNAME
namespace KauaiFonts
{
bool DrawPacked(Face &face, Text text, const KauaiPixels::PackedSurface &destination, const Placement &placement,
                std::uint32_t foreground, Background background, std::uint32_t backgroundColor, const RC *clip,
                Region *region)
{
    const MMPixelSurface target{destination.pixels, destination.width, destination.height, destination.pitch,
                                 destination.depth};
    const MMPixelRect bounds = clip ? MMPixelRect{clip->xpLeft, clip->ypTop, clip->xpRight, clip->ypBottom}
                                    : MMPixelRect{};
    const auto native = NativePlacement(placement);
    return mm_font_face_draw_packed(&face, NativeText(text), &target, &native, foreground, static_cast<int>(background),
                                     backgroundColor, clip ? &bounds : nullptr, region ? region->Geometry() : nullptr,
                                     KauaiPixels::KauaiPixelBufferChanged) != 0;
}
} // namespace KauaiFonts
