/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "font_services.h"
#include "mm/font_paint.h"
#include "pixel_canvas.h"
#include "pixel_buffer.h"
#include <exception>
#include "kauai_core.h"
#include "region.h"
#undef size
ASSERTNAME
namespace KauaiFonts
{
bool Face::DrawPacked(Text text, const KauaiPixels::PackedSurface &destination, const Placement &placement,
                      std::uint32_t foreground, Background background, std::uint32_t backgroundColor, const RC *clip,
                      Region *region)
{
    struct Paint
    {
        Face &face;
        Text text;
        const Placement &placement;
        std::uint32_t foreground;
        Background background;
        std::uint32_t backgroundColor;
        KauaiPixels::PixelBuffer snapshot, words;
        Image32 image;
        std::exception_ptr error;
    } paint{*this, text, placement, foreground, background, backgroundColor, {}, {}, {}, {}};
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
            try
            {
                const KauaiPixels::Surface32 surface{source->pixels, source->width, source->height, source->pitch};
                if (!paint.face.Paint32(paint.text, surface, paint.placement, paint.foreground, paint.background,
                                        paint.backgroundColor, paint.image))
                    return 0;
                const auto &image = paint.image;
                *out = {image.pixels.data(), image.pixels.size(), image.left, image.top, image.width, image.height};
                return 1;
            }
            catch (...)
            {
                paint.error = std::current_exception();
                return 0;
            }
        }};
    const MMPixelSurface target{destination.pixels, destination.width, destination.height, destination.pitch,
                                 destination.depth};
    const MMPixelRect bounds = clip ? MMPixelRect{clip->xpLeft, clip->ypTop, clip->xpRight, clip->ypBottom}
                                    : MMPixelRect{};
    const bool drawn = mm_font_draw_packed(&target, clip ? &bounds : nullptr, region ? region->Geometry() : nullptr,
                                          &services) != 0;
    if (paint.error)
        std::rethrow_exception(paint.error);
    return drawn;
}
} // namespace KauaiFonts
