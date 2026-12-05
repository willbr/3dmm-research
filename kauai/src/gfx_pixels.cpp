/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
// Shared CPU-backed drawing for the original Studio GraphicsPort. Native
// synchronization, palette activation and color references stay in adapters.
#include "pixel_canvas.h"
#include "dib_frame.h"
#include "mm/dib_frame.h"
#include "sdl_surface.h"
#include "text_draw_callback.h"
#include "frame.h"
#undef size
ASSERTNAME

MMDibDrawTarget GraphicsPort::_VideoDrawTarget(const SystemRectangle &rectangle, const GraphicsDrawingData &drawing,
                                              MMPixelRect &clip)
{
    MMPixelSurface target{};
    if (_prgbPixels)
        target = {_prgbPixels, _rcOff.Dxp(), _rcOff.Dyp(), _cbRow, _cbitPixel};
    if (const auto bounds = drawing.prcsClip)
        clip = {bounds->xpLeft, bounds->ypTop, bounds->xpRight, bounds->ypBottom};
    return {target, {rectangle.left, rectangle.top, rectangle.right, rectangle.bottom},
            drawing.prcsClip ? &clip : nullptr, _pregnClip ? _pregnClip->Geometry() : nullptr,
            Flush, KauaiSDL::StorageOverlaps};
}

bool GraphicsPort::DrawVideoFrame(const KauaiPixels::DibFrame &frame, SystemRectangle *rectangle,
                                  GraphicsDrawingData *drawing)
{
    return DrawDecodedVideoFrame(frame.CoreFrame(), rectangle, drawing);
}

bool GraphicsPort::DrawDecodedVideoFrame(const MMDibFrame &frame, SystemRectangle *rectangle,
                                         GraphicsDrawingData *drawing)
{
    MMPixelRect clip;
    const auto target = _VideoDrawTarget(*rectangle, *drawing, clip);
    return mm_dib_port_draw_frame(&target, &frame.buffer.surface, frame.buffer.bytes, frame.source_depth) != 0;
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
bool GraphicsPort::_FDrawPackedCopy(const MMPixelImage &input, SystemRectangle *sourceRect,
                                    SystemRectangle *destinationRect, GraphicsDrawingData *drawing,
                                    PGraphicsPort sourcePort)
{
    if (!_prgbPixels)
        return false;
    const MMPixelImage target{{_prgbPixels, _rcOff.Dxp(), _rcOff.Dyp(), _cbRow, _cbitPixel},
                              _cbitPixel <= 8 ? reinterpret_cast<const byte *>(_rgclrPixels) : nullptr,
                              _cbitPixel <= 8 ? 1 << _cbitPixel : 0};
    const MMPixelRect source{sourceRect->left, sourceRect->top, sourceRect->right, sourceRect->bottom};
    const MMPixelRect destination{destinationRect->left, destinationRect->top, destinationRect->right,
                                 destinationRect->bottom};
    const auto clip = drawing->prcsClip;
    const MMPixelRect clipBounds = clip ? MMPixelRect{clip->xpLeft, clip->ypTop, clip->xpRight, clip->ypBottom}
                                       : MMPixelRect{};
    const MMPixelCopyView view{&source, &destination, clip ? &clipBounds : nullptr,
                               _pregnClip ? _pregnClip->Geometry() : nullptr};
    const bool sharedPalette = !_PixelOwnPalette() && (!sourcePort || !sourcePort->_PixelOwnPalette());
    struct Copy
    {
        GraphicsPort &target;
        PGraphicsPort source;
        std::exception_ptr error;
    } copy{*this, sourcePort, {}};
    const MMPixelPortCopyServices services{&copy,
        [](void *context) -> int {
            auto &copy = *static_cast<Copy *>(context);
            return KauaiFonts::TextDrawCallback(copy.error, [&] {
                if (copy.source)
                    copy.source->_EnsurePalette();
                else if (!_prgclr)
                    return false;
                copy.target._fPixelColorOnColor = true;
                copy.target._EnsurePalette();
                return true;
            });
        },
        [](void *) { GraphicsPort::Flush(); },
        KauaiSDL::StorageOverlaps, KauaiSDL::BlitPixels};
    const bool drawn = mm_pixel_port_copy(&target, &input, &view, sharedPalette, &services) != 0;
    if (copy.error)
        std::rethrow_exception(copy.error);
    return drawn;
}

bool GraphicsPort::_FScrollPixels(SystemRectangle *prcs, long dxp, long dyp, GraphicsDrawingData *pgdd)
{
    if (!_prgbPixels)
        return false;
    const MMPixelSurface surface{_prgbPixels, _rcOff.Dxp(), _rcOff.Dyp(), _cbRow, _cbitPixel};
    const MMPixelRect rectangle{prcs->left, prcs->top, prcs->right, prcs->bottom};
    const auto clip = pgdd->prcsClip;
    const MMPixelRect clipBounds = clip ? MMPixelRect{clip->xpLeft, clip->ypTop, clip->xpRight, clip->ypBottom}
                                       : MMPixelRect{};
    return mm_pixel_port_scroll(&surface, &rectangle, dxp, dyp, clip ? &clipBounds : nullptr,
                                _pregnClip ? _pregnClip->Geometry() : nullptr, [](void *) { Flush(); }, nullptr) != 0;
}

bool GraphicsPort::_FCopyPixels(PGraphicsPort pgptSrc, SystemRectangle *prcsSrc, SystemRectangle *prcsDst,
                                GraphicsDrawingData *pgdd)
{
    if (!_prgbPixels || !pgptSrc->_prgbPixels)
        return false;
    const auto depth = pgptSrc->_cbitPixel;
    const MMPixelImage input{{pgptSrc->_prgbPixels, pgptSrc->_rcOff.Dxp(), pgptSrc->_rcOff.Dyp(), pgptSrc->_cbRow,
                             depth}, depth <= 8 ? reinterpret_cast<const byte *>(pgptSrc->_rgclrPixels) : nullptr,
                             depth <= 8 ? 1 << depth : 0};
    return _FDrawPackedCopy(input, prcsSrc, prcsDst, pgdd, pgptSrc);
}

bool GraphicsPort::_FDrawPixelMbmp(const MMMaskedBitmap &bitmap, const MMMaskedDraw &draw)
{
    if (!_prgbPixels)
        return false;
    const MMPixelSurface surface{_prgbPixels, _rcOff.Dxp(), _rcOff.Dyp(), _cbRow, _cbitPixel};
    const bool indexedPalette = _cbitPixel == 4 || _cbitPixel == 8;
    const MMMaskedPort port{{surface, indexedPalette ? reinterpret_cast<const byte *>(_rgclrPixels) : nullptr,
                              indexedPalette ? 1 << _cbitPixel : 0},
                             reinterpret_cast<const byte *>(_prgclr), _cclrPal, _PixelOwnPalette(),
                             _fPixelColorOnColor, _pregnClip ? _pregnClip->Geometry() : nullptr};
    struct Draw
    {
        GraphicsPort &port;
        std::exception_ptr error;
    } context{*this, {}};
    const MMMaskedPortServices services{&context,
        [](void *context, int syncPalette) -> int {
            auto &draw = *static_cast<Draw *>(context);
            return KauaiFonts::TextDrawCallback(draw.error, [&] {
                if (syncPalette)
                    draw.port._EnsurePalette();
                Flush();
                return true;
            });
        },
        [](void *context, MMU32 background) {
            static_cast<Draw *>(context)->port._SetPixelBackgroundColor(background);
        }};
    const bool done = mm_masked_draw_port(&bitmap, &draw, &port, &services) != 0;
    if (context.error)
        std::rethrow_exception(context.error);
    return done;
}
