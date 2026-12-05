/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************
    Author: ShonK
    Project: Kauai
    Reviewed:
    Copyright (c) Microsoft Corporation

    Standard controls.

***************************************************************************/
#ifdef MAC
#include <exception>
#include <new>
#endif
#include "frame.h"
ASSERTNAME
#ifdef MAC
#include "document_storage_host.h"
#endif

#ifdef WIN
achar _szCtlProp[] = PszLit("Control");
#endif // WIN

RTCLASS(Control)
RTCLASS(ScrollBar)
RTCLASS(WindowSizeBox)

#if defined(WIN) || defined(MAC)
static const MMNativeControlServices kControlServices{
    [](void *owner, void *handle) noexcept -> int {
#ifdef MAC
        SetCRefCon(static_cast<HControl>(handle), (long)owner);
        return 1;
#else
        return SetProp(static_cast<HControl>(handle), _szCtlProp, owner) != 0;
#endif
    },
    [](void *handle) noexcept {
#ifdef MAC
        SetCRefCon(static_cast<HControl>(handle), 0);
#else
        RemoveProp(static_cast<HControl>(handle), _szCtlProp);
#endif
    },
    [](void *owner, void *handle) noexcept {
#ifdef MAC
        RC rc;
        GraphicsEnvironment gnv(static_cast<PControl>(owner));
        rc.Zero();
        gnv.ClipRc(&rc);
        gnv.Set();
        DisposeControl(static_cast<HControl>(handle));
        gnv.Restore();
#else
        (void)owner;
        DestroyWindow(static_cast<HControl>(handle));
#endif
    }};
#endif

/***************************************************************************
    Constructor for a control.
***************************************************************************/
Control::Control(PGraphicsObjectBlock pgcb) : GraphicsObject(pgcb), _control{}
{
}

/***************************************************************************
    Destructor for controls.
***************************************************************************/
Control::~Control(void)
{
#if defined(WIN) || defined(MAC)
    mm_native_control_release(&_control, this, &kControlServices);
#endif
}

/***************************************************************************
    Sets the OS control for the Control.  If this fails, it frees the control.
***************************************************************************/
bool Control::_FSetHctl(HControl hctl)
{
    Assert(_Hctl() == hNil, "Control already has an OS control");
#if defined(WIN) || defined(MAC)
    return mm_native_control_attach(&_control, this, hctl, &kControlServices) > 0;
#else
    return hctl == hNil;
#endif
}

/***************************************************************************
    Return the Control associated with the given HControl.
***************************************************************************/
PControl Control::PctlFromHctl(HControl hctl)
{
    if (hctl == hNil)
        return pvNil;
#ifdef MAC
    return (PControl)GetCRefCon(hctl);
#endif // MAC
#ifdef WIN
    return (PControl)GetProp(hctl, _szCtlProp);
#endif // WIN
#if !defined(WIN) && !defined(MAC)
    return pvNil; // Native control handles do not exist in the SDL host.
#endif
}

#ifdef MAC
struct MacControlPort
{
    PGraphicsObject owner;
    PGraphicsEnvironment destination;
    RC *clip;
    alignas(GraphicsEnvironment) unsigned char storage[sizeof(GraphicsEnvironment)];
    PGraphicsEnvironment active = nullptr;
    bool ownsPort = false;
    DocumentStorageHost errors{nullptr};

    MacControlPort(PGraphicsObject owner, PGraphicsEnvironment destination, RC *clip = nullptr)
        : owner(owner), destination(destination), clip(clip)
    {
    }

    ~MacControlPort()
    {
        if (ownsPort)
            active->~GraphicsEnvironment();
    }

    static int Begin(void *context, int direct)
    {
        auto &port = *static_cast<MacControlPort *>(context);
        return port.errors.Guard([&] {
            port.active = direct ? port.destination : ::new (port.storage) GraphicsEnvironment(port.owner);
            port.ownsPort = !direct;
            if (port.clip)
                port.active->ClipRc(port.clip);
            port.active->Set();
            return 1;
        });
    }

    static int BeginLocal(void *context) { return Begin(context, 0); }

    static int Visible(void *handle) { return (*static_cast<HControl>(handle))->contrlVis != 0; }

    static void Restore(void *context)
    {
        static_cast<MacControlPort *>(context)->active->Restore();
    }

    static int Copy(void *context)
    {
        auto &port = *static_cast<MacControlPort *>(context);
        return port.errors.Guard([&] {
            RC visible;
            if (port.clip)
                visible = *port.clip;
            else
                port.owner->GetRcVis(&visible, cooLocal);
            port.destination->CopyPixels(port.active, &visible, &visible);
            return 1;
        });
    }

    static int Validate(void *context)
    {
        auto &port = *static_cast<MacControlPort *>(context);
        return port.errors.Guard([&] {
            port.owner->ValidRc(pvNil, kginDraw);
            return 1;
        });
    }

    static int Invalidate(void *context)
    {
        auto &port = *static_cast<MacControlPort *>(context);
        return port.errors.Guard([&] {
            port.owner->InvalRc(pvNil, kginDraw);
            return 1;
        });
    }
};

static const MMNativeControlRefreshServices kControlRefresh{MacControlPort::Validate, MacControlPort::Invalidate};
#endif

/***************************************************************************
    The control may have been moved - move the OS control.
***************************************************************************/
void Control::_NewRc(void)
{
#if defined(WIN) || defined(MAC)
    if (!_Hctl())
        return;
    RC rc;
    const auto hwnd = _HwndGetRc(&rc);
    Assert(hwnd != hNil, "control isn't based in an hwnd");
    const auto native = SystemRectangle(rc);
    const MMPixelRect bounds{native.left, native.top, native.right, native.bottom};
#ifdef MAC
    static const MMNativeControlResizeServices services{
        [](void *handle, MMPixelRect *current) {
            const auto &rect = (*static_cast<HControl>(handle))->contrlRect;
            *current = {rect.left, rect.top, rect.right, rect.bottom};
        },
        MacControlPort::BeginLocal,
        [](void *handle) { HideControl(static_cast<HControl>(handle)); },
        [](void *handle, const MMPixelRect *rect) {
            const auto control = static_cast<HControl>(handle);
            MoveControl(control, rect->left, rect->top);
            SizeControl(control, rect->right - rect->left, rect->bottom - rect->top);
        },
        MacControlPort::Restore,
        nullptr};
    RC empty(0, 0, 0, 0);
    MacControlPort port(this, nullptr, &empty);
    mm_native_control_resize(&_control, &bounds, &services, &port);
    port.errors.Rethrow();
#else
    static const MMNativeControlResizeServices services{
        nullptr, nullptr, nullptr,
        [](void *handle, const MMPixelRect *rect) {
            MoveWindow(static_cast<HControl>(handle), rect->left, rect->top, rect->right - rect->left,
                       rect->bottom - rect->top, fFalse);
        },
        nullptr,
        [](void *handle) { InvalidateRect(static_cast<HControl>(handle), pvNil, fFalse); }};
    mm_native_control_resize(&_control, &bounds, &services, nullptr);
#endif
#endif
}

#ifdef MAC
void Control::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    const auto hctl = _Hctl();
    if (!hctl)
        return;
    static const MMNativeControlDrawServices services{
        MacControlPort::Begin,
        MacControlPort::Visible,
        [](void *handle) { ShowControl(static_cast<HControl>(handle)); },
        [](void *handle) { Draw1Control(static_cast<HControl>(handle)); },
        MacControlPort::Restore,
        MacControlPort::Copy};
    MacControlPort port(this, pgnv);
    mm_native_control_draw(hctl, pgnv->Pgpt() == Pgpt(), &services, &port);
    port.errors.Rethrow();
}
#endif // MAC

/***************************************************************************
    Static method to create a scroll bar.
***************************************************************************/
PScrollBar ScrollBar::PscbNew(PGraphicsObjectBlock pgcb, ulong grfscb, long val, long valMin, long valMax)
{
    Assert(FPure(grfscb & fscbHorz) != FPure(grfscb & fscbVert), "exactly one of (fscbHorz,fscbVert) should be set");
    PScrollBar pscb;
    GraphicsObjectBlock gcb;

    if (grfscb & fscbStandardRc)
    {
        gcb.Set(pgcb->_hid, pgcb->_pgob, pgcb->_grfgob, pgcb->_gin);
        GetStandardRc(grfscb, &gcb._rcAbs, &gcb._rcRel);
        pgcb = &gcb;
    }

    if (pvNil == (pscb = NewObj ScrollBar(pgcb)))
        return pvNil;

    if (!pscb->_FCreate(val, valMin, valMax, grfscb))
        ReleasePpo(&pscb);

    return pscb;
}

/***************************************************************************
    Static method to return the normal width of a vertical scroll bar.
***************************************************************************/
long ScrollBar::DxpNormal(void)
{
#ifdef WIN
    static int _dxp = 0;

    if (_dxp > 0)
        return _dxp;
    return (_dxp = GetSystemMetrics(SM_CXVSCROLL));
#endif // WIN
#ifndef WIN
    return 16;
#endif
}

/***************************************************************************
    Static method to return the normal width of a horizontal scroll bar.
***************************************************************************/
long ScrollBar::DypNormal(void)
{
#ifdef WIN
    static int _dyp = 0;

    if (_dyp > 0)
        return _dyp;
    return (_dyp = GetSystemMetrics(SM_CYHSCROLL));
#endif // WIN
#ifndef WIN
    return 16;
#endif
}

static MMPixelPoint ScrollbarDimensions(ulong flags = fscbVert | fscbHorz)
{
    return {(flags & fscbVert) ? static_cast<MMI32>(ScrollBar::DxpNormal()) : 0,
            (flags & fscbHorz) ? static_cast<MMI32>(ScrollBar::DypNormal()) : 0};
}

static RC NativeControlRect(const MMPixelRect &rect)
{
    return RC(rect.left, rect.top, rect.right, rect.bottom);
}

/***************************************************************************
    Get the standard rectangles for document window scroll bars.  grfscb
    should contain fscbHorz or fscbVert.
***************************************************************************/
void ScrollBar::GetStandardRc(ulong grfscb, RC *prcAbs, RC *prcRel, long startInset)
{
    MMPixelRect absolute, relative;
    mm_scrollbar_standard_bounds(grfscb, ScrollbarDimensions(), startInset, &absolute, &relative);
    *prcRel = NativeControlRect(relative);
    *prcAbs = NativeControlRect(absolute);
}

/***************************************************************************
    Get the standard client window rectangle (assuming the given set of
    scroll bars).
***************************************************************************/
void ScrollBar::GetClientRc(ulong grfscb, RC *prcAbs, RC *prcRel)
{
    MMPixelRect absolute, relative;
    mm_scrollbar_client_bounds(grfscb, ScrollbarDimensions(grfscb), &absolute, &relative);
    *prcRel = NativeControlRect(relative);
    *prcAbs = NativeControlRect(absolute);
}

/***************************************************************************
    Create the actual system scroll bar.
***************************************************************************/
bool ScrollBar::_FCreate(long val, long valMin, long valMax, ulong grfscb)
{
#if !defined(WIN) && !defined(MAC)
    // Studio's scripted scrollbars are GOBs. Native document-window controls
    // need a separate implementation; never report a missing widget as created.
    return fFalse;
#else
    Assert(_Hctl() == hNil, "scb already created");
    RC rc;
    SystemRectangle rcs;
    CoreNative::WindowHandle hwnd;
    HControl hctl;

    if ((hwnd = _HwndGetRc(&rc)) == hNil)
    {
        Bug("can only add controls to hwnd based gobs");
        return fFalse;
    }
    rcs = SystemRectangle(rc);

#ifdef MAC
    GraphicsEnvironment gnv(this);
    gnv.Set();
    hctl = NewControl(&hwnd->port, &rcs, (byte *)"\p", fTrue, 0, 0, 0, scrollBarProc, 0);
    gnv.Restore();
    if (hctl == hNil || !_FSetHctl(hctl))
        return fFalse;
    ValidRc(pvNil);
#endif // MAC
#ifdef WIN
    hctl = CreateWindow(PszLit("SCROLLBAR"), PszLit(""), ((grfscb & fscbVert) ? SBS_VERT : SBS_HORZ) | WS_CHILD | WS_VISIBLE,
                        rcs.left, rcs.top, rcs.right - rcs.left, rcs.bottom - rcs.top, hwnd, hNil, vwig.hinst, pvNil);
    if (hctl == hNil || !_FSetHctl(hctl))
        return fFalse;
    SetScrollRange(hctl, SB_CTL, 0, MM_SCROLLBAR_THUMB_MAX, fFalse);
    SetScrollPos(hctl, SB_CTL, 0, fFalse);
#endif // WIN

    SetValMinMax(val, valMin, valMax, MacWin(fTrue, fFalse));
    return fTrue;
#endif
}

/***************************************************************************
    Set the value of the scroll bar.
***************************************************************************/
void ScrollBar::SetVal(long val, bool fRedraw)
{
    if (!mm_scrollbar_set_value(&_scroll, val))
        return;
#if defined(WIN) || defined(MAC)
    const auto thumb = mm_scrollbar_thumb(&_scroll);
#endif

#ifdef MAC
    // REVIEW shonk: Mac: implement fRedraw false
    GraphicsEnvironment gnv(this);
    gnv.Set();
    SetCtlValue(_Hctl(), (short)thumb);
    gnv.Restore();
#endif // MAC
#ifdef WIN
    SetScrollPos(_Hctl(), SB_CTL, thumb, fRedraw);
#endif // WIN
}

/***************************************************************************
    Set the min and max of the scroll bar.
***************************************************************************/
void ScrollBar::SetValMinMax(long val, long valMin, long valMax, bool fRedraw)
{
    if (!mm_scrollbar_set_range(&_scroll, val, valMin, valMax))
        return;
#if defined(WIN) || defined(MAC)
    const auto thumb = mm_scrollbar_thumb(&_scroll);
#endif

#ifdef MAC
    // REVIEW shonk: Mac: implement fRedraw false
    GraphicsEnvironment gnv(this);
    gnv.Set();
    if (_scroll.maximum == _scroll.minimum)
        SetCtlMax(_Hctl(), 0);
    else
        SetCtlMax(_Hctl(), (short)MM_SCROLLBAR_THUMB_MAX);
    SetCtlValue(_Hctl(), (short)thumb);
    gnv.Restore();
#endif // MAC
#ifdef WIN
    SetScrollPos(_Hctl(), SB_CTL, thumb, fRedraw);
#endif // WIN
}

#if defined(WIN) || defined(MAC)
static void SendScrollbarCommand(PScrollBar bar, const MMScrollbarCommand &routed)
{
    Command cmd{bar->PgobPar(), routed.id, pvNil, {bar->Hid(), routed.argument, routed.track_value, 0}};
    if (routed.id == MM_DOC_SCROLL_END)
        vpcex->EnqueueCmd(&cmd);
    else
        cmd.pcmh->FDoCmd(&cmd);
}
#endif

#ifdef MAC
/***************************************************************************
    The hwnd has been activated or deactivated - redraw and validate.
***************************************************************************/
void ScrollBar::_ActivateHwnd(bool fActive)
{
    static const MMNativeScrollbarActivationServices services{
        MacControlPort::BeginLocal,
        [](void *handle, MMI32 maximum) { SetCtlMax(static_cast<HControl>(handle), (short)maximum); },
        [](void *handle, MMI32 thumb) { SetCtlValue(static_cast<HControl>(handle), (short)thumb); },
        MacControlPort::Restore, MacControlPort::Visible, kControlRefresh};
    MacControlPort port(this, nullptr);
    mm_native_control_activate_scrollbar(_Hctl(), &_scroll, fActive, &services, &port);
    port.errors.Rethrow();
}

static const short kMacScrollbarParts[] = {0, inPageUp, inPageDown, inUpButton, inDownButton, inThumb};

struct MacScrollbarTracking
{
    PScrollBar owner;
    HControl control;
    GraphicsEnvironment port;
    DocumentStorageHost errors{nullptr};

    MacScrollbarTracking(PScrollBar owner, HControl control) : owner(owner), control(control), port(owner) {}

    SystemPoint NativePoint(MMPixelPoint point) const
    {
        SystemPoint native;
        native.h = (short)point.x + (*control)->contrlRect.left;
        native.v = (short)point.y + (*control)->contrlRect.top;
        return native;
    }
};

/***************************************************************************
    Handle mouse tracking for a scroll bar.
***************************************************************************/
void ScrollBar::MouseDown(long xp, long yp, long cact, ulong grfcust)
{
    const auto control = _Hctl();
    if (!control)
        return;
    static const MMScrollbarPointerServices services{
        [](void *context, MMPixelPoint point) -> MMI32 {
            auto &host = *static_cast<MacScrollbarTracking *>(context);
            const auto part = TestControl(host.control, host.NativePoint(point));
            for (MMI32 action = MM_DOC_SCROLL_PAGE_UP; action <= MM_DOC_SCROLL_TO_VALUE; ++action)
                if (kMacScrollbarParts[action] == part)
                    return action;
            return MM_DOC_SCROLL_NONE;
        },
        [](void *context, MMPixelPoint *sample) {
            auto &host = *static_cast<MacScrollbarTracking *>(context);
            return host.errors.Guard([&] {
                PT point;
                bool held;
                host.owner->GetPtMouse(&point, &held);
                if (held)
                    *sample = {point.xp, point.yp};
                return held ? 1 : 0;
            });
        },
        [](void *context, MMI32 action) {
            auto &host = *static_cast<MacScrollbarTracking *>(context);
            host.port.Set();
            HiliteControl(host.control, kMacScrollbarParts[action]);
            host.port.Restore();
        },
        [](void *context, MMPixelPoint point) -> MMI32 {
            auto &host = *static_cast<MacScrollbarTracking *>(context);
            host.port.Set();
            TrackControl(host.control, host.NativePoint(point), pvNil);
            host.port.Restore();
            return GetCtlValue(host.control);
        },
        [](void *context, const MMScrollbarCommand *routed) {
            auto &host = *static_cast<MacScrollbarTracking *>(context);
            return host.errors.Guard([&] {
                SendScrollbarCommand(host.owner, *routed);
                return 1;
            });
        }};
    MacScrollbarTracking host(this, control);
    const MMPixelPoint point{static_cast<MMI32>(xp), static_cast<MMI32>(yp)};
    mm_scrollbar_track_pointer(&_scroll, point, &services, &host);
    host.errors.Rethrow();
}
#endif // MAC

#ifdef WIN
static_assert(SB_LINEUP == MM_SCROLLBAR_LINE_UP && SB_LINEDOWN == MM_SCROLLBAR_LINE_DOWN &&
              SB_PAGEUP == MM_SCROLLBAR_PAGE_UP && SB_PAGEDOWN == MM_SCROLLBAR_PAGE_DOWN &&
              SB_THUMBPOSITION == MM_SCROLLBAR_THUMB_POSITION && SB_THUMBTRACK == MM_SCROLLBAR_THUMB_TRACK &&
              SB_TOP == MM_SCROLLBAR_TOP && SB_BOTTOM == MM_SCROLLBAR_BOTTOM && SB_ENDSCROLL == MM_SCROLLBAR_END,
              "scrollbar notification IDs");

/***************************************************************************
    Called in response to a Win WM_HSCROLL or WM_VSCROLL message.
***************************************************************************/
void ScrollBar::TrackScroll(long sb, long lwVal)
{
    AssertThis(0);
    MMScrollbarCommand routed;
    if (!mm_scrollbar_track(&_scroll, sb, lwVal, &routed))
        return;

    SendScrollbarCommand(this, routed);
    if (routed.id == MM_DOC_SCROLL_END)
        mm_scrollbar_end_sent(&_scroll);
}

#endif // WIN

/***************************************************************************
    Static method to create a window size box.
***************************************************************************/
PWindowSizeBox WindowSizeBox::PwsbNew(PGraphicsObject pgob, ulong grfgob)
{
    MMPixelRect absolute, relative;
    PWindowSizeBox pwsb;
    mm_scrollbar_size_box_bounds(ScrollbarDimensions(), &absolute, &relative);
    auto rcAbs = NativeControlRect(absolute);
    auto rcRel = NativeControlRect(relative);

    GraphicsObjectBlock gcb(khidSizeBox, pgob, grfgob, kginDefault, &rcAbs, &rcRel);
    if ((pwsb = NewObj WindowSizeBox(&gcb)) == pvNil)
        return pvNil;

    Assert(pwsb->PgobPar() != pvNil, "nil parent");
    Assert(pwsb->PgobPar()->Hwnd() != hNil, "parent of size box doesn't have an hwnd");

#ifdef WIN
    RC rc;
    SystemRectangle rcs;
    CoreNative::WindowHandle hwnd;
    HControl hctl;

    hwnd = pwsb->_HwndGetRc(&rc);
    rcs = SystemRectangle(rc);

    hctl = CreateWindow(PszLit("SCROLLBAR"), PszLit(""), SBS_SIZEBOX | WS_CHILD | WS_VISIBLE, rcs.left, rcs.top,
                        rcs.right - rcs.left, rcs.bottom - rcs.top, hwnd, hNil, vwig.hinst, pvNil);

    if (hctl == hNil || !pwsb->_FSetHctl(hctl))
        ReleasePpo(&pwsb);
#endif

    return pwsb;
}

#ifdef MAC
/***************************************************************************
    Draw the size box icon.
***************************************************************************/
void WindowSizeBox::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    const auto hwnd = PgobPar()->Hwnd();
    Assert(hwnd != hNil, "hwnd nil");
    RC visible;
    GetRcVis(&visible, cooLocal);
    static const MMNativeControlDrawServices services{
        MacControlPort::Begin, nullptr, nullptr,
        [](void *handle) { DrawGrowIcon(&static_cast<CoreNative::WindowHandle>(handle)->port); },
        MacControlPort::Restore, MacControlPort::Copy};
    MacControlPort port(this, pgnv, &visible);
    mm_native_control_draw(hwnd, pgnv->Pgpt() == Pgpt(), &services, &port);
    port.errors.Rethrow();
}

/***************************************************************************
    The hwnd has been activated or deactivated - redraw and validate.
***************************************************************************/
void WindowSizeBox::_ActivateHwnd(bool fActive)
{
    MacControlPort port(this, nullptr);
    mm_native_control_refresh(&kControlRefresh, &port);
    port.errors.Rethrow();
}
#endif // MAC
