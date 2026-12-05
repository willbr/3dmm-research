/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
// Port lifetime-independent geometry and clipping; no window-system operations.
#ifdef KAUAI_SDL3
#include "sdl_host.h"
#include "pixel_canvas.h"
#endif
#include "mm/font_paint.h"
#include "mm/pixel_port.h"
#include <cstring>
#include "frame.h"
ASSERTNAME
RTCLASS(GraphicsPort)
long vcactRealize;

/***************************************************************************
    Clip to the region specified by *ppregn.  *ppregn is set to the previous
    clip region (may be pvNil).  The GraphicsPort takes over ownership of the region
    and relinquishes ownership of the old region.
***************************************************************************/
void GraphicsPort::ClipToRegn(PRegion *ppregn)
{
    if (_ptBase.xp != 0 || _ptBase.yp != 0)
    {
        if (pvNil != *ppregn)
            (*ppregn)->Offset(-_ptBase.xp, -_ptBase.yp);
        if (pvNil != _pregnClip)
            _pregnClip->Offset(_ptBase.xp, _ptBase.yp);
    }
    SwapVars(&_pregnClip, ppregn);
#ifdef WIN
    mm_gdi_clip_invalidate(&_nativeContext.clip);
#elif defined(MAC)
    _fNewClip = fTrue;
#endif
}

/***************************************************************************
    Set the base PT for the GraphicsPort.  This affects the mapping of any attached
    GNVs.
***************************************************************************/
void GraphicsPort::SetPtBase(PT *ppt)
{
    AssertThis(0);
    AssertVarMem(ppt);
    _ptBase = *ppt;
}

/***************************************************************************
    Get the base PT for the GraphicsPort.
***************************************************************************/
void GraphicsPort::GetPtBase(PT *ppt)
{
    AssertThis(0);
    AssertVarMem(ppt);
    *ppt = _ptBase;
}

#if defined(WIN) || defined(KAUAI_SDL3)
/***************************************************************************
    Borrow the port's pixels until the matching Unlock call.
***************************************************************************/
byte *GraphicsPort::PrgbLockPixels(RC *bounds)
{
    AssertThis(0);
    AssertNilOrVarMem(bounds);
    if (!_prgbPixels)
        return nullptr;
#ifdef WIN
    _FlushBeforePixelAccess();
#endif
    if (!mm_pixel_access_lock(&_pixelAccess))
    {
        Bug("Too many pixel locks");
        return nullptr;
    }
    if (bounds)
        *bounds = _rcOff;
    return _prgbPixels;
}

void GraphicsPort::Lock()
{
#ifdef WIN
    AssertThis(0);
#endif
    if (!mm_pixel_access_lock(&_pixelAccess))
        Bug("Too many pixel locks");
}

void GraphicsPort::Unlock()
{
    if (!mm_pixel_access_unlock(&_pixelAccess))
        Bug("Unmatched unlock call");
}

static_assert(int(tahLeft) == MM_FONT_ALIGN_LEFT && int(tahCenter) == MM_FONT_ALIGN_CENTER &&
              int(tahRight) == MM_FONT_ALIGN_RIGHT && int(tavTop) == MM_FONT_ALIGN_TOP &&
              int(tavCenter) == MM_FONT_ALIGN_MIDDLE && int(tavBaseline) == MM_FONT_ALIGN_BASELINE &&
              int(tavBottom) == MM_FONT_ALIGN_BOTTOM, "legacy text alignment values");

static_assert(kbIndexAcr == MM_PIXEL_LOGICAL_INDEX_TAG && kluAcrClear == MM_PIXEL_LOGICAL_CLEAR &&
              kluAcrInvert == MM_PIXEL_LOGICAL_INVERT, "legacy logical colour tags");

void GraphicsPort::_DrawTextFrame(GraphicsDrawingData *drawing, const MMPixelRect &bounds)
{
    SystemRectangle rectangle{bounds.left, bounds.top, bounds.right, bounds.bottom};
    GraphicsDrawingData frame = *drawing;
    frame.grfgdd = fgddFrame | fgddPattern;
    frame.dxpPen = frame.dypPen = 1;
    frame.apt = vaptGray;
    frame.apt.MoveOrigin(-_ptBase.xp, -_ptBase.yp);
    frame.acrBack = kacrClear;
    DrawRcs(&rectangle, &frame);
}
#endif

#if defined(WIN) && !defined(KAUAI_SDL3)
bool GraphicsPort::_FCopyIndexedDouble(const MMPixelSurface &input, const SystemRectangle &source,
                                       const SystemRectangle &destination, GraphicsDrawingData *drawing)
{
    const MMPixelSurface target{_prgbPixels, _rcOff.Dxp(), _rcOff.Dyp(), _cbRow, _cbitPixel};
    const MMPixelRect from{source.left, source.top, source.right, source.bottom};
    const MMPixelRect to{destination.left, destination.top, destination.right, destination.bottom};
    const auto clip = drawing->prcsClip;
    const MMPixelRect clipped = clip ? MMPixelRect{clip->xpLeft, clip->ypTop, clip->xpRight, clip->ypBottom}
                                    : MMPixelRect{};
    const MMPixelCopyView view{&from, &to, clip ? &clipped : nullptr, _pregnClip ? _pregnClip->Geometry() : nullptr};
    return mm_pixel_port_double_indexed(&target, &input, &view, [](void *) { Flush(); }, nullptr) != 0;
}
#endif

void GraphicsPort::CopyIndexedPixels(const MMPixelSurface &input, SystemRectangle *destination,
                                     GraphicsDrawingData *drawing)
{
    if (input.depth != 8 || !mm_pixel_surface_valid(&input))
        return;
    SystemRectangle source{0, 0, input.width, input.height};
    RC bounds(source);
#ifdef KAUAI_SDL3
    const MMPixelImage sourceImage{input, reinterpret_cast<const byte *>(_prgclr), 256};
    if (_FDrawPackedCopy(sourceImage, &source, destination, drawing, nullptr))
        return;
#elif defined(WIN)
    if (_cbitPixel == 8 && !_nativePalette.private_table && _FCopyIndexedDouble(input, source, *destination, drawing))
        return;
#endif
    auto port = PgptNewOffscreen(&bounds, 8);
    if (!port)
        return;
    auto pixels = port->PrgbLockPixels();
    const auto pitch = port->CbRow();
    const auto *row = static_cast<const byte *>(input.pixels);
    for (MMI32 y = 0; y < input.height; ++y)
        std::memcpy(pixels + size_t(y) * pitch, row + size_t(y) * input.pitch, input.width);
    port->Unlock();
    CopyPixels(port, &source, destination, drawing);
    Flush();
    port->Release();
}

#ifdef DEBUG
/***************************************************************************
    Mark memory for the GraphicsPort.
***************************************************************************/
void GraphicsPort::MarkMem(void)
{
    AssertValid(0);
    GraphicsPort_PAR::MarkMem();
    MarkMemObj(_pregnClip);
}

/******************************************************************************
    Assert the validity of a polygon descriptor.
******************************************************************************/
void OLY::AssertValid(LegacyUlong grf)
{
    AssertThisMem();
    AssertPvCb(rgpts, LwMul(Cpts(), size(SystemPoint)));
}

#endif // DEBUG

// The original six-point line footprint, shared by native and CPU ports.
void BuildLinePolygon(OLY *poly, SystemPoint first, SystemPoint last, LegacyLong penX, LegacyLong penY)
{
    MMPixelPoint footprint[6];
    mm_graphics_line_polygon({static_cast<MMI32>(first.x), static_cast<MMI32>(first.y)},
                             {static_cast<MMI32>(last.x), static_cast<MMI32>(last.y)},
                             {static_cast<MMI32>(penX), static_cast<MMI32>(penY)}, footprint);
    poly->cpts = 6;
    for (int i = 0; i < 6; ++i)
    {
        poly->rgpts[i].x = footprint[i].x;
        poly->rgpts[i].y = footprint[i].y;
    }
}

#ifdef KAUAI_SDL3
PGraphicsPort GraphicsPort::PgptNewSDLWindow(CoreNative::WindowHandle window)
{
    auto &host = KauaiSDL::Main();
    if (!host.IsWindow(window))
        return nullptr;
    RC bounds(0, 0, host.Width(), host.Height());
    auto port = PgptNewOffscreen(&bounds, 32);
    if (port)
        host.BindPixels(port->_prgbPixels, port->_cbRow);
    return port;
}

void GraphicsPort::PresentTransitionFrame()
{
    KauaiSDL::Main().PresentBoundPixels(_prgbPixels);
}
#endif
