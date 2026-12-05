/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
// Shared Studio text layout and rasterization; native font selection is an adapter.
#include "font_host.h"
#include "mm/font_paint.h"
#include "pixel_canvas.h"
#include <cstring>
#include <memory>
#include <new>
#include "frame.h"
#undef size
ASSERTNAME

bool GraphicsPort::_FPortableTextFace(FontDescription *font)
{
    if (!_fontFace || !_fontPortable || _fontDescription.onn != font->onn || _fontDescription.grfont != font->grfont ||
        _fontDescription.dyp != font->dyp)
    {
        std::unique_ptr<KauaiFonts::Face> face;
        String family;
        vntl.GetStn(font->onn, &family);
        try
        {
            face = KauaiFonts::CreateStudioFace(
                {family.Prgch(), static_cast<std::size_t>(family.Cch()),
                 sizeof(achar) == 2 ? KauaiFonts::Encoding::utf16 : KauaiFonts::Encoding::legacyBytes},
                font->dyp, (font->grfont & fontBold) != 0, (font->grfont & fontItalic) != 0,
                (font->grfont & fontUnderline) != 0);
        }
        catch (const std::bad_alloc &)
        {
            return false;
        }
        if (!face)
            return false;
        delete _fontFace;
        _fontFace = face.release();
        _fontPortable = true;
        _fontDescription = *font;
    }
    return true;
}

bool GraphicsPort::_FHostText(achar *text, long count, SystemPoint point, FontDescription *font,
                              KauaiFonts::Placement &placement, KauaiFonts::Mask *mask, bool opaque)
{
    if (count < 0 || !_FEnsureTextFace(font))
        return false;
    const KauaiFonts::Text input = {text, static_cast<std::size_t>(count),
                                    sizeof(achar) == 2 ? KauaiFonts::Encoding::utf16
                                                       : KauaiFonts::Encoding::legacyBytes};
    KauaiFonts::Metrics metrics;
    return _fontFace->Measure(input, metrics) &&
           KauaiFonts::Place(metrics, point.x, point.y, static_cast<KauaiFonts::Horizontal>(font->tah),
                             static_cast<KauaiFonts::Vertical>(font->tav), placement) &&
           (!mask || _fontFace->Rasterize(input, *mask, opaque));
}

bool GraphicsPort::_FDrawPixelText(achar *text, long count, SystemPoint point, GraphicsDrawingData *drawing,
                                   FontDescription *font)
{
    if (!_prgbPixels ||
        (_cbitPixel != 1 && _cbitPixel != 4 && _cbitPixel != 8 && _cbitPixel != 16 && _cbitPixel != 24 &&
         _cbitPixel != 32) ||
        drawing->acrFore == kacrClear || drawing->acrFore == kacrInvert)
        return false;
    // GDI's RGB555 smoothing uses a different quantization path from its
    // 32-bit renderer. Keep that provider on its native compatibility path.
    if (_cbitPixel == 16 && std::strcmp(KauaiFonts::StudioFontProvider(), "freetype") != 0)
        return false;
    KauaiPixels::Brush brush;
    if (!_FGetPixelBrush(drawing, brush) || brush.foreground.mode != KauaiPixels::InkMode::color)
        return false;
    KauaiFonts::Placement placement;
    KauaiFonts::Mask mask;
    const bool opaque = drawing->acrBack != kacrClear && drawing->acrBack != kacrInvert;
    if (!_FHostText(text, count, point, font, placement, _cbitPixel < 16 ? &mask : nullptr, opaque))
        return false;
    KauaiPixels::Brush background;
    if (opaque)
    {
        GraphicsDrawingData fill = *drawing;
        fill.grfgdd = fgddFill;
        fill.acrFore = drawing->acrBack;
        if (!_FGetPixelBrush(&fill, background) || background.foreground.mode != KauaiPixels::InkMode::color)
            return false;
    }
    RC clip;
    if (drawing->prcsClip)
        clip = *drawing->prcsClip;
    const auto mode = opaque                           ? KauaiFonts::Background::opaque
                      : drawing->acrBack == kacrInvert ? KauaiFonts::Background::invert
                                                       : KauaiFonts::Background::transparent;
    if (_cbitPixel >= 16)
    {
        const KauaiFonts::Text input = {text, static_cast<std::size_t>(count),
                                        sizeof(achar) == 2 ? KauaiFonts::Encoding::utf16
                                                           : KauaiFonts::Encoding::legacyBytes};
        Flush();
        if (!_fontFace->DrawPacked(input, {_prgbPixels, _rcOff.Dxp(), _rcOff.Dyp(), _cbRow, _cbitPixel}, placement,
                                   brush.foreground.rgb, mode, background.foreground.rgb,
                                   drawing->prcsClip ? &clip : nullptr, _pregnClip))
            return false;
    }
    else
    {
        static_assert(sizeof(Color) == 4, "indexed text palette layout");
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
        const MMFontPlacement native{{placement.logical.left, placement.logical.top, placement.logical.right,
                                      placement.logical.bottom},
                                     {placement.cell.left, placement.cell.top, placement.cell.right, placement.cell.bottom}};
        const MMFontPaintMask coverage{{mask.left, mask.top, mask.width, mask.height}, mask.pitch,
                                       mask.coverage.data(), mask.background.data(), mask.coverage.size(),
                                       mask.background.size()};
        const MMPixelRect bounds = drawing->prcsClip ? MMPixelRect{clip.xpLeft, clip.ypTop, clip.xpRight, clip.ypBottom}
                                                     : MMPixelRect{};
        if (!mm_font_draw_indexed(&target, &native, &coverage, brush.foreground.rgb, static_cast<int>(mode),
                                   background.foreground.rgb, drawing->prcsClip ? &bounds : nullptr,
                                   _pregnClip ? _pregnClip->Geometry() : nullptr, &services))
            return false;
    }
    if (font->grfont & fontBoxed)
    {
        SystemRectangle rectangle = {placement.logical.left, placement.logical.top, placement.logical.right,
                                     placement.logical.bottom};
        GraphicsDrawingData frame = *drawing;
        frame.grfgdd = fgddFrame | fgddPattern;
        frame.dxpPen = frame.dypPen = 1;
        frame.apt = vaptGray;
        frame.apt.MoveOrigin(-_ptBase.xp, -_ptBase.yp);
        frame.acrBack = kacrClear;
        DrawRcs(&rectangle, &frame);
    }
    return true;
}
