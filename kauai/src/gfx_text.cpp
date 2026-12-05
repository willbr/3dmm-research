/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
// Shared Studio text layout and rasterization; native font selection is an adapter.
#include "font_host.h"
#include "mm/font_paint.h"
#include "pixel_canvas.h"
#include <cstring>
#include <exception>
#include <new>
#include "frame.h"
#undef size
ASSERTNAME

bool GraphicsPort::_FSelectTextFace(const MMFontFaceKey &key, KauaiFonts::Face *(*open)(const MMFontFaceKey &))
{
    struct Open
    {
        decltype(open) face;
        std::exception_ptr error;
    } attempt{open, {}};
    const MMFontFaceProvider provider{&attempt,
        [](void *context, const MMFontFaceKey *key) -> void * {
            auto &attempt = *static_cast<Open *>(context);
            try { return attempt.face(*key); }
            catch (const std::bad_alloc &) { return nullptr; }
            catch (...) { attempt.error = std::current_exception(); return nullptr; }
        },
        [](void *face) { delete static_cast<KauaiFonts::Face *>(face); }};
    const bool ready = mm_font_face_cache_select(&_textFace, &key, &provider) != nullptr;
    if (attempt.error)
        std::rethrow_exception(attempt.error);
    return ready;
}

bool GraphicsPort::_FPortableTextFace(FontDescription *font)
{
    const MMFontFaceKey key{font->onn, font->dyp, font->grfont, nullptr};
    return _FSelectTextFace(key, [](const MMFontFaceKey &key) {
        String family;
        vntl.GetStn(key.family, &family);
        return KauaiFonts::CreateStudioFace(
            {family.Prgch(), static_cast<std::size_t>(family.Cch()),
             sizeof(achar) == 2 ? KauaiFonts::Encoding::utf16 : KauaiFonts::Encoding::legacyBytes},
            key.pixels, (key.style & fontBold) != 0, (key.style & fontItalic) != 0,
            (key.style & fontUnderline) != 0).release();
    });
}

bool GraphicsPort::_FHostText(achar *text, long count, SystemPoint point, FontDescription *font,
                              MMFontPlacement &placement, KauaiFonts::Mask *mask, bool opaque)
{
    if (count < 0 || !_FEnsureTextFace(font))
        return false;
    static_assert(int(tahLeft) == MM_FONT_ALIGN_LEFT && int(tahCenter) == MM_FONT_ALIGN_CENTER &&
                  int(tahRight) == MM_FONT_ALIGN_RIGHT && int(tavTop) == MM_FONT_ALIGN_TOP &&
                  int(tavCenter) == MM_FONT_ALIGN_MIDDLE && int(tavBaseline) == MM_FONT_ALIGN_BASELINE &&
                  int(tavBottom) == MM_FONT_ALIGN_BOTTOM, "legacy text alignment values");
    struct Run
    {
        KauaiFonts::Face &face;
        KauaiFonts::Text text;
        KauaiFonts::Mask *mask;
        std::exception_ptr error;
    } run{*static_cast<KauaiFonts::Face *>(_textFace.face),
          {text, static_cast<std::size_t>(count),
           sizeof(achar) == 2 ? KauaiFonts::Encoding::utf16 : KauaiFonts::Encoding::legacyBytes}, mask, {}};
    const MMFontRunProvider provider{&run,
        [](void *context, MMFontCellMetrics *cell, MMI32 *advance) -> int {
            auto &run = *static_cast<Run *>(context);
            KauaiFonts::Metrics metrics;
            try
            {
                if (!run.face.Measure(run.text, metrics))
                    return 0;
            }
            catch (...)
            {
                run.error = std::current_exception();
                return 0;
            }
            *cell = {metrics.ascent, metrics.cellHeight, metrics.externalLeading};
            *advance = metrics.advance;
            return 1;
        },
        mask ? +[](void *context, int opaque) -> int {
            auto &run = *static_cast<Run *>(context);
            try { return run.face.Rasterize(run.text, *run.mask, opaque != 0); }
            catch (...) { run.error = std::current_exception(); return 0; }
        } : nullptr};
    const bool ready = mm_font_layout_run(&provider, point.x, point.y, font->tah, font->tav, opaque, &placement) != 0;
    if (run.error)
        std::rethrow_exception(run.error);
    return ready;
}

namespace
{
template <class Operation>
int TextDrawCallback(std::exception_ptr &error, Operation operation)
{
    try
    {
        return operation();
    }
    catch (...)
    {
        error = std::current_exception();
        return 0;
    }
}

int TextColourMode(AbstractColor colour)
{
    if (colour == kacrClear)
        return MM_PIXEL_CLEAR;
    return colour == kacrInvert ? MM_PIXEL_INVERT : MM_PIXEL_COLOR;
}
}

bool GraphicsPort::_FDrawPixelText(achar *text, long count, SystemPoint point, GraphicsDrawingData *drawing,
                                   FontDescription *font)
{
    struct Draw
    {
        GraphicsPort &port;
        GraphicsDrawingData *drawing;
        FontDescription *font;
        achar *text;
        long count;
        SystemPoint point;
        KauaiFonts::Mask mask;
        std::exception_ptr error;
    } draw{*this, drawing, font, text, count, point, {}, {}};
    const MMFontDrawRun services{&draw,
        [](void *) -> int {
            // Native GDI quantizes this depth through its own smoothing path.
            return std::strcmp(KauaiFonts::StudioFontProvider(), "freetype") == 0;
        },
        [](void *context, int paper, MMU32 *rgb) -> int {
            auto &draw = *static_cast<Draw *>(context);
            return TextDrawCallback(draw.error, [&] {
                GraphicsDrawingData fill;
                auto *brushDrawing = draw.drawing;
                if (paper)
                {
                    fill = *brushDrawing;
                    fill.grfgdd = fgddFill;
                    fill.acrFore = brushDrawing->acrBack;
                    brushDrawing = &fill;
                }
                KauaiPixels::Brush brush;
                if (!draw.port._FGetPixelBrush(brushDrawing, brush) || brush.foreground.mode != KauaiPixels::InkMode::color)
                    return false;
                *rgb = brush.foreground.rgb;
                return true;
            });
        },
        [](void *context, int mask, int opaque, MMFontPlacement *placement) -> int {
            auto &draw = *static_cast<Draw *>(context);
            return TextDrawCallback(draw.error, [&] {
                return draw.port._FHostText(draw.text, draw.count, draw.point, draw.font, *placement,
                                            mask ? &draw.mask : nullptr, opaque != 0);
            });
        },
        [](void *context, const MMFontPlacement *placement, MMU32 ink, int mode, MMU32 paper) -> int {
            auto &draw = *static_cast<Draw *>(context);
            return TextDrawCallback(draw.error, [&] {
                return draw.port._FDrawIndexedText(draw.drawing, *placement, draw.mask, ink, mode, paper);
            });
        },
        [](void *context, const MMFontPlacement *placement, MMU32 ink, int mode, MMU32 paper) -> int {
            auto &draw = *static_cast<Draw *>(context);
            return TextDrawCallback(draw.error, [&] {
                auto &port = draw.port;
                RC clip;
                if (draw.drawing->prcsClip)
                    clip = *draw.drawing->prcsClip;
                const KauaiFonts::Text input{draw.text, static_cast<std::size_t>(draw.count),
                    sizeof(achar) == 2 ? KauaiFonts::Encoding::utf16 : KauaiFonts::Encoding::legacyBytes};
                const auto &logical = placement->logical;
                const auto &cell = placement->cell;
                const KauaiFonts::Placement packedPlacement{{logical.left, logical.top, logical.right, logical.bottom},
                                                            {cell.left, cell.top, cell.right, cell.bottom}};
                port.Flush();
                auto *face = static_cast<KauaiFonts::Face *>(port._textFace.face);
                return face->DrawPacked(input,
                    {port._prgbPixels, port._rcOff.Dxp(), port._rcOff.Dyp(), port._cbRow, port._cbitPixel},
                    packedPlacement, ink, static_cast<KauaiFonts::Background>(mode), paper,
                    draw.drawing->prcsClip ? &clip : nullptr, port._pregnClip);
            });
        },
        font->grfont & fontBoxed ? +[](void *context, const MMPixelRect *bounds) {
            auto &draw = *static_cast<Draw *>(context);
            TextDrawCallback(draw.error, [&] {
                SystemRectangle rectangle{bounds->left, bounds->top, bounds->right, bounds->bottom};
                GraphicsDrawingData frame = *draw.drawing;
                frame.grfgdd = fgddFrame | fgddPattern;
                frame.dxpPen = frame.dypPen = 1;
                frame.apt = vaptGray;
                frame.apt.MoveOrigin(-draw.port._ptBase.xp, -draw.port._ptBase.yp);
                frame.acrBack = kacrClear;
                draw.port.DrawRcs(&rectangle, &frame);
                return true;
            });
        } : nullptr};
    const bool drawn = mm_font_draw_run(_prgbPixels ? _cbitPixel : 0, TextColourMode(drawing->acrFore),
                                       TextColourMode(drawing->acrBack), &services) != 0;
    if (draw.error)
        std::rethrow_exception(draw.error);
    return drawn;
}

bool GraphicsPort::_FDrawIndexedText(GraphicsDrawingData *drawing, const MMFontPlacement &placement,
                                     const KauaiFonts::Mask &mask, MMU32 ink, int mode, MMU32 paper)
{
    static_assert(sizeof(Color) == 4, "indexed text palette layout");
    RC clip;
    if (drawing->prcsClip)
        clip = *drawing->prcsClip;
    struct IndexedPaint
    {
        GraphicsPort &port;
        GraphicsDrawingData *drawing;
    } paint{*this, drawing};
    const MMFontIndexedPaint services{&paint,
        [](void *context, const MMPixelRect *bounds) {
            auto &paint = *static_cast<IndexedPaint *>(context);
            SystemRectangle rectangle{bounds->left, bounds->top, bounds->right, bounds->bottom};
            GraphicsDrawingData fill = *paint.drawing;
            fill.grfgdd = fgddFill;
            fill.acrFore = paint.drawing->acrBack;
            paint.port.DrawRcs(&rectangle, &fill);
        },
        [](void *context, MMPixelMono *mono, unsigned char *paperReference) {
            auto &paint = *static_cast<IndexedPaint *>(context);
            paint.port.Flush();
            paint.port._EnsurePalette();
            const auto state = paint.port._MonochromeBrushState(paint.drawing);
            *mono = {state.backgroundRgb, state.backgroundReference, state.foregroundReference,
                     state.alternateReference, state.collapseEqualColors};
            if (paint.port._cbitPixel == 1)
                *paperReference = paint.port._PixelColorReference(paint.drawing->acrBack);
        },
        [](void *context, MMU32 taggedBgr) { static_cast<IndexedPaint *>(context)->port._SetPixelBackgroundColor(taggedBgr); }};
    const MMPixelImage target{{_prgbPixels, _rcOff.Dxp(), _rcOff.Dyp(), _cbRow, _cbitPixel},
                              reinterpret_cast<const unsigned char *>(_rgclrPixels), 1 << _cbitPixel};
    const MMFontPaintMask coverage{{mask.left, mask.top, mask.width, mask.height}, mask.pitch,
                                   mask.coverage.data(), mask.background.data(), mask.coverage.size(),
                                   mask.background.size()};
    const MMPixelRect bounds = drawing->prcsClip ? MMPixelRect{clip.xpLeft, clip.ypTop, clip.xpRight, clip.ypBottom}
                                                 : MMPixelRect{};
    return mm_font_draw_indexed(&target, &placement, &coverage, ink, mode, paper, drawing->prcsClip ? &bounds : nullptr,
                                _pregnClip ? _pregnClip->Geometry() : nullptr, &services) != 0;
}
