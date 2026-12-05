/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "font_services.h"
#include "mm/font_paint.h"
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
    struct Paint
    {
        Face &face;
        MMFontText text;
        MMFontPlacement placement;
        MMU32 foreground;
        int mode;
        MMU32 paper;
        KauaiPixels::PixelBuffer snapshot, words;
        Image32 image;
    } paint{face, NativeText(text), NativePlacement(placement), foreground, static_cast<int>(background),
            backgroundColor, {}, {}, {}};
    const MMFontPackedPaint services{&paint,
        [](void *context, MMI32 width, MMI32 height, MMI32 depth, MMPixelSurface *out) -> int {
            auto &paint = *static_cast<Paint *>(context);
            auto &buffer = depth == 32 ? paint.snapshot : paint.words;
            if (!buffer.Init(width, height, depth))
                return 0;
            *out = {buffer.Pixels(), width, height, buffer.Pitch(), depth};
            return 1;
        },
        [](void *context, const MMPixelSurface *source, MMFontPaintImage *out) -> int {
            auto &paint = *static_cast<Paint *>(context);
            if (!mm_font_face_paint32(&paint.face, paint.text, source, &paint.placement,
                                       paint.foreground, paint.mode, paint.paper, &paint.image))
                return 0;
            *out = paint.image.view;
            return 1;
        }};
    const MMPixelSurface target{destination.pixels, destination.width, destination.height, destination.pitch,
                                 destination.depth};
    const MMPixelRect bounds = clip ? MMPixelRect{clip->xpLeft, clip->ypTop, clip->xpRight, clip->ypBottom}
                                    : MMPixelRect{};
    return mm_font_draw_packed(&target, clip ? &bounds : nullptr, region ? region->Geometry() : nullptr, &services) != 0;
}
} // namespace KauaiFonts
