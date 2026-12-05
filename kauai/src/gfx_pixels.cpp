/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
// Shared CPU-backed drawing for the original Studio GraphicsPort. Native
// synchronization, palette activation and color references stay in adapters.
#include "pixel_canvas.h"
#include "dib_frame.h"
#include "sdl_surface.h"
#include "text_draw_callback.h"
#include <vector>
#include <new>
#include "frame.h"
#undef size
ASSERTNAME

bool GraphicsPort::DrawVideoFrame(const KauaiPixels::DibFrame &frame, SystemRectangle *rectangle,
                                  GraphicsDrawingData *drawing)
{
    if (!_prgbPixels || _cbitPixel != 32)
        return false;
    RC clip;
    if (drawing->prcsClip)
        clip = *drawing->prcsClip;
    Flush();
    return KauaiPixels::DrawDibFrame({_prgbPixels, _rcOff.Dxp(), _rcOff.Dyp(), _cbRow}, frame, RC(*rectangle),
                                     drawing->prcsClip ? &clip : nullptr, _pregnClip);
}
MMPixelLogicalBrush GraphicsPort::_LogicalPixelBrush(const GraphicsDrawingData &drawing)
{
    return {drawing.acrFore._lu, drawing.acrBack._lu, drawing.grfgdd & fgddPattern ? drawing.apt.rgb : nullptr};
}

MMPixelMono GraphicsPort::_MonochromeBrushState(const MMPixelLogicalBrush &brush, bool selectBrush)
{
    auto state = mm_pixel_mono_brush(selectBrush ? &_monoBrush : nullptr, _PixelBackgroundColor(),
                                     brush.foreground, brush.background, brush.pattern);
    // Resolve reference tags through the active palette after synchronizing the DC.
    AbstractColor colour;
    colour._lu = brush.foreground;
    state.foreground_reference = _PixelColorReference(colour);
    if (brush.pattern)
    {
        colour._lu = brush.background;
        state.alternate_reference = _PixelColorReference(colour);
    }
    return state;
}

bool GraphicsPort::_FDrawPixelShape(const MMPixelShape &shape, GraphicsDrawingData *drawing, bool hilite)
{
    if (!_prgbPixels)
        return false;
    _EnsurePalette();
    const auto palette = reinterpret_cast<const byte *>(_rgclrPixels);
    const MMPixelImage target{{_prgbPixels, _rcOff.Dxp(), _rcOff.Dyp(), _cbRow, _cbitPixel},
                              _cbitPixel <= 8 ? palette : nullptr, _cbitPixel <= 8 ? 1 << _cbitPixel : 0};
    const bool frame = !hilite && shape.kind != MM_PIXEL_SHAPE_POLYGON && (drawing->grfgdd & fgddFrame);
    const MMPixelShapePaint paint{_LogicalPixelBrush(*drawing), reinterpret_cast<const byte *>(_prgclr),
                                   _cclrPal, frame ? drawing->dxpPen : 0, frame ? drawing->dypPen : 0,
                                   frame, hilite};
    const auto clip = drawing->prcsClip;
    const MMPixelRect clipBounds = clip ? MMPixelRect{clip->xpLeft, clip->ypTop, clip->xpRight, clip->ypBottom}
                                       : MMPixelRect{};
    struct Draw
    {
        GraphicsPort &port;
        const MMPixelLogicalBrush &brush;
        std::exception_ptr error;
    } draw{*this, paint.brush, {}};
    const MMPixelShapeServices services{&draw,
        [](void *) {
            // Some bitmap and metafile fallbacks leave GDI work queued.
            GraphicsPort::Flush();
        },
        [](void *context, MMPixelMono *state) -> int {
            auto &draw = *static_cast<Draw *>(context);
            return KauaiFonts::TextDrawCallback(draw.error, [&] {
                *state = draw.port._MonochromeBrushState(draw.brush, true);
                return true;
            });
        }};
    const bool drawn = mm_pixel_draw_shape(&target, &shape, &paint, clip ? &clipBounds : nullptr,
                                           _pregnClip ? _pregnClip->Geometry() : nullptr, &services) != 0;
    if (draw.error)
        std::rethrow_exception(draw.error);
    return drawn;
}

bool GraphicsPort::_FDrawPixelRect(SystemRectangle *rectangle, GraphicsDrawingData *drawing, bool hilite)
{
    const MMPixelShape shape{MM_PIXEL_SHAPE_RECT,
        {rectangle->left, rectangle->top, rectangle->right, rectangle->bottom}, nullptr, 0, nullptr};
    return _FDrawPixelShape(shape, drawing, hilite);
}

bool GraphicsPort::_FDrawPixelOval(SystemRectangle *rectangle, GraphicsDrawingData *drawing)
{
    const MMPixelShape shape{MM_PIXEL_SHAPE_OVAL,
        {rectangle->left, rectangle->top, rectangle->right, rectangle->bottom}, nullptr, 0, nullptr};
    return _FDrawPixelShape(shape, drawing);
}

bool GraphicsPort::_FDrawPixelPolygon(const OLY *polygon, GraphicsDrawingData *drawing)
{
    if (polygon->cpts < 0)
        return false;
    const MMPixelShape shape{MM_PIXEL_SHAPE_POLYGON, {}, polygon->rgpts, static_cast<std::size_t>(polygon->cpts),
        [](const void *points, std::size_t index, MMPixelPoint *point) {
            const auto &source = static_cast<const SystemPoint *>(points)[index];
            *point = {source.x, source.y};
        }};
    return _FDrawPixelShape(shape, drawing);
}

bool GraphicsPort::FCopyIndexedSnapshot(PGraphicsPort source, SystemRectangle *sourceRect,
                                        SystemRectangle *destinationRect, bool dissolve)
{
    if (_cbitPixel != 8 || source->_cbitPixel != 32)
        return false;
    _EnsurePalette();
    Flush();
    return KauaiPixels::SnapshotIndexed(
        {_prgbPixels, _rcOff.Dxp(), _rcOff.Dyp(), _cbRow},
        {source->_prgbPixels, source->_rcOff.Dxp(), source->_rcOff.Dyp(), source->_cbRow}, RC(*sourceRect),
        RC(*destinationRect), _rgclrPixels, 256, dissolve);
}
bool GraphicsPort::FGetIndexedPalette(Color *colors)
{
    if (_cbitPixel != 8 || !colors)
        return false;
    _EnsurePalette();
    BltPb(_rgclrPixels, colors, sizeof(_rgclrPixels));
    return true;
}
bool GraphicsPort::_FDrawPackedCopy(const KauaiPixels::PackedSurface &input, SystemRectangle *sourceRect,
                                    SystemRectangle *destinationRect,
                                    GraphicsDrawingData *drawing)
{
    _EnsurePalette();
    RC src(*sourceRect), dst(*destinationRect), clip;
    if (drawing->prcsClip)
        clip = *drawing->prcsClip;
    Flush();
    KauaiPixels::PackedSurface destination = {_prgbPixels,
                                              _rcOff.Dxp(),
                                              _rcOff.Dyp(),
                                              _cbRow,
                                              _cbitPixel,
                                              _cbitPixel <= 8 ? _rgclrPixels : nullptr,
                                              _cbitPixel <= 8 ? 1 << _cbitPixel : 0};
    if (src.Dxp() == dst.Dxp() && src.Dyp() == dst.Dyp() && src.Dxp() > 0 && src.Dyp() > 0 &&
        (input.depth == 8 || input.depth == 32) && (destination.depth == 8 || destination.depth == 32))
    {
        RC bounds(0, 0, destination.width, destination.height);
        if (!bounds.FIntersect(&dst) || (drawing->prcsClip && !bounds.FIntersect(&clip)))
            return true;
        std::vector<KauaiPixels::DamageRect> clips;
        const MMPixelRect area{bounds.xpLeft, bounds.ypTop, bounds.xpRight, bounds.ypBottom};
        const auto collect = [](void *context, const MMPixelRect *rect) -> int {
            auto &list = *static_cast<std::vector<KauaiPixels::DamageRect> *>(context);
            try
            {
                list.push_back({rect->left, rect->top, rect->right, rect->bottom});
                return true;
            }
            catch (const std::bad_alloc &)
            {
                return false;
            }
        };
        if (mm_region_visit_rectangles(_pregnClip ? _pregnClip->Geometry() : nullptr, &area, collect, &clips) &&
            (clips.empty() ||
             KauaiSDL::BlitPixels(destination, input, {src.xpLeft, src.ypTop, src.xpRight, src.ypBottom},
                                  {dst.xpLeft, dst.ypTop, dst.xpRight, dst.ypBottom}, clips.data(), clips.size())))
            return true;
    }
    return KauaiPixels::CopyPacked(destination, input, src, dst, drawing->prcsClip ? &clip : nullptr, _pregnClip);
}

bool GraphicsPort::_FScrollPixels(SystemRectangle *prcs, long dxp, long dyp, GraphicsDrawingData *pgdd)
{
    // Reversed rectangles are outside the core API's contract. Preserve the
    // existing native fallback for those malformed legacy calls.
    if (_prgbPixels && prcs->left <= prcs->right && prcs->top <= prcs->bottom)
    {
        Flush();
        RC rectangle(*prcs), clip;
        if (pgdd->prcsClip)
            clip = *pgdd->prcsClip;
        if (_cbitPixel == 8)
        {
            KauaiPixels::Surface8 surface = {_prgbPixels, _rcOff.Dxp(), _rcOff.Dyp(), _cbRow};
            if (KauaiPixels::Scroll(surface, rectangle, dxp, dyp, pgdd->prcsClip ? &clip : nullptr, _pregnClip))
                return true;
        }
        else if (_cbitPixel == 32)
        {
            KauaiPixels::Surface32 surface = {_prgbPixels, _rcOff.Dxp(), _rcOff.Dyp(), _cbRow};
            if (KauaiPixels::Scroll(surface, rectangle, dxp, dyp, pgdd->prcsClip ? &clip : nullptr, _pregnClip))
                return true;
        }
        else
        {
            KauaiPixels::PackedSurface surface = {_prgbPixels, _rcOff.Dxp(), _rcOff.Dyp(), _cbRow, _cbitPixel};
            // Preserve the original monochrome byte-edge copy order.
            if (KauaiPixels::Scroll(surface, rectangle, dxp, dyp, pgdd->prcsClip ? &clip : nullptr, _pregnClip, {true}))
                return true;
        }
    }
    return false;
}

bool GraphicsPort::_FCopyPixels(PGraphicsPort pgptSrc, SystemRectangle *prcsSrc, SystemRectangle *prcsDst,
                                GraphicsDrawingData *pgdd)
{
    if (!_prgbPixels || !pgptSrc->_prgbPixels)
        return false;

    const auto depth = pgptSrc->_cbitPixel;
    const MMPixelSurface source{pgptSrc->_prgbPixels, pgptSrc->_rcOff.Dxp(), pgptSrc->_rcOff.Dyp(), pgptSrc->_cbRow,
                                depth};
    if (depth == 8 && _cbitPixel == 8 && !pgptSrc->_PixelOwnPalette() && !_PixelOwnPalette() &&
        _FCopyIndexedDouble(source, RC(*prcsSrc), RC(*prcsDst), pgdd))
        return true;

    pgptSrc->_EnsurePalette();
    const KauaiPixels::PackedSurface input{source.pixels, source.width, source.height, source.pitch, depth,
                                          depth <= 8 ? pgptSrc->_rgclrPixels : nullptr, depth <= 8 ? 1 << depth : 0};
    _fPixelColorOnColor = true;
    return _FDrawPackedCopy(input, prcsSrc, prcsDst, pgdd);
}

bool GraphicsPort::_FDrawPixelMbmp(PMaskedBitmapMBMP pmbmp, SystemRectangle *prcs, GraphicsDrawingData *pgdd)
{
    RC rcSrc, rcDst(*prcs), rcClip = rcDst;
    if (pgdd->prcsClip && !rcClip.FIntersect(pgdd->prcsClip))
        return true;
    GetMaskedBitmapBounds(pmbmp, &rcSrc);
    if (rcSrc.FEmpty())
        return true;
    if ((_cbitPixel == 1 || _cbitPixel == 4 || _cbitPixel == 16 || _cbitPixel == 24) && _prgbPixels && _prgclr &&
        _cclrPal > 0)
    {
        _EnsurePalette();
        Flush();
        if (DrawMaskedBitmapPacked(pmbmp, {_prgbPixels, _rcOff.Dxp(), _rcOff.Dyp(), _cbRow, _cbitPixel,
                                _cbitPixel == 4 ? _rgclrPixels : nullptr, _cbitPixel == 4 ? 16 : 0},
                               rcDst, _prgclr, _cclrPal, &rcClip, _pregnClip, !_fPixelColorOnColor))
        {
            if (_cbitPixel == 1)
            {
                _SetPixelBackgroundColor(0x02000000); // Legacy PALETTERGB black.
            }
            return true;
        }
    }
    if (_cbitPixel == 32 && _prgbPixels && _prgclr && _cclrPal > 0)
    {
        Flush();
        KauaiPixels::Surface32 surface = {_prgbPixels, _rcOff.Dxp(), _rcOff.Dyp(), _cbRow};
        if (DrawMaskedBitmap32(pmbmp, surface, rcDst, _prgclr, _cclrPal, &rcClip, _pregnClip))
            return true;
    }
    if (_cbitPixel == 8 && _prgbPixels && (rcSrc.Dxp() != rcDst.Dxp() || rcSrc.Dyp() != rcDst.Dyp()))
    {
        _EnsurePalette();
        Flush();
        KauaiPixels::Surface8 surface = {_prgbPixels, _rcOff.Dxp(), _rcOff.Dyp(), _cbRow};
        if (!_PixelOwnPalette() && DrawMaskedBitmap8(pmbmp, surface, rcDst, &rcClip, _pregnClip))
            return true;
        if (_PixelOwnPalette())
        {
            KauaiPixels::MaskedTransfer8 transfer;
            if (KauaiPixels::ResolveMaskedTransfer8(_prgclr, _cclrPal, _rgclrPixels, 256, transfer) &&
                DrawMaskedBitmap8(pmbmp, surface, rcDst, transfer, &rcClip, _pregnClip, !_fPixelColorOnColor))
                return true;
        }
    }
    if (_cbitPixel == 8 && _prgbPixels && rcSrc.Dxp() == rcDst.Dxp() && rcSrc.Dyp() == rcDst.Dyp())
    {
        if (!rcClip.FIntersect(&_rcOff))
            return true;
        Flush();
        DrawMaskedBitmap(pmbmp, _prgbPixels, _cbRow, _rcOff.Dyp(), rcDst.xpLeft - rcSrc.xpLeft, rcDst.ypTop - rcSrc.ypTop, &rcClip,
                    _pregnClip);
        return true;
    }
    return false;
}
