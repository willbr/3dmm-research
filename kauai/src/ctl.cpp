/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************
    Author: ShonK
    Project: Kauai
    Reviewed:
    Copyright (c) Microsoft Corporation

    Standard controls.

***************************************************************************/
#include "frame.h"
ASSERTNAME

#ifdef WIN
achar _szCtlProp[] = PszLit("Control");
#endif // WIN

RTCLASS(Control)
RTCLASS(ScrollBar)
RTCLASS(WindowSizeBox)

/***************************************************************************
    Constructor for a control.
***************************************************************************/
Control::Control(PGraphicsObjectBlock pgcb) : GraphicsObject(pgcb)
{
    _hctl = hNil;
}

/***************************************************************************
    Destructor for controls.
***************************************************************************/
Control::~Control(void)
{
    if (_hctl != hNil)
    {
#ifdef MAC
        RC rc;
        GraphicsEnvironment gnv(this);

        rc.Zero();
        gnv.ClipRc(&rc);
        gnv.Set();
        DisposeControl(_hctl);
        gnv.Restore();
#endif // MAC
#ifdef WIN
        RemoveProp(_hctl, _szCtlProp);
        DestroyWindow(_hctl);
#endif // WIN
        _hctl = hNil;
    }
}

/***************************************************************************
    Sets the OS control for the Control.  If this fails, it frees the control.
***************************************************************************/
bool Control::_FSetHctl(HControl hctl)
{
    Assert(_hctl == hNil, "Control already has an OS control");
    if (hctl != hNil)
    {
#ifdef MAC
        SetCRefCon(hctl, (long)this);
#endif // MAC
#ifdef WIN
        if (!SetProp(hctl, _szCtlProp, (HANDLE)this))
        {
            DestroyWindow(hctl);
            return fFalse;
        }
#endif // WIN
        _hctl = hctl;
    }
    return fTrue;
}

/***************************************************************************
    Return the Control associated with the given HControl.
***************************************************************************/
PControl Control::PctlFromHctl(HControl hctl)
{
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

/***************************************************************************
    The control may have been moved - move the OS control.
***************************************************************************/
void Control::_NewRc(void)
{
    RC rc;
    SystemRectangle rcs;
    CoreNative::WindowHandle hwnd;

    if (_hctl == hNil)
        return;

    hwnd = _HwndGetRc(&rc);
    Assert(hwnd != hNil, "control isn't based in an hwnd");
    rcs = SystemRectangle(rc);
#ifdef MAC
    SystemRectangle rcsOld = (*_hctl)->contrlRect;

    if (!EqualRect(&rcs, &rcsOld))
    {
        GraphicsEnvironment gnv(this);

        // clip out everything - hide it, then move and size it
        // don't make it visible again - we do that in the Draw
        // routine
        rc.Zero();
        gnv.ClipRc(&rc);
        gnv.Set();
        HideControl(_hctl);
        MoveControl(_hctl, rcs.left, rcs.top);
        SizeControl(_hctl, rcs.right - rcs.left, rcs.bottom - rcs.top);
        gnv.Restore();
    }
#endif // MAC
#ifdef WIN
    MoveWindow(_hctl, rcs.left, rcs.top, rcs.right - rcs.left, rcs.bottom - rcs.top, fFalse);
    InvalidateRect(_hctl, pvNil, fFalse);
#endif // WIN
}

#ifdef MAC
/***************************************************************************
    Draw routine for a control.
***************************************************************************/
void Control::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    if (_hctl == hNil)
        return;
    if (pgnv->Pgpt() == Pgpt())
    {
        pgnv->Set();
        if (!(*_hctl)->contrlVis)
            ShowControl(_hctl);
        else
            Draw1Control(_hctl);
        pgnv->Restore();
    }
    else
    {
        RC rc;
        GraphicsEnvironment gnv(this);

        gnv.Set();
        if (!(*_hctl)->contrlVis)
            ShowControl(_hctl);
        else
            Draw1Control(_hctl);
        gnv.Restore();
        GetRcVis(&rc, cooLocal);
        pgnv->CopyPixels(&gnv, &rc, &rc);
    }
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

/***************************************************************************
    Get the standard rectangles for document window scroll bars.  grfscb
    should contain fscbHorz or fscbVert.
***************************************************************************/
void ScrollBar::GetStandardRc(ulong grfscb, RC *prcAbs, RC *prcRel)
{
    if (FPure(grfscb & fscbVert))
    {
        prcRel->ypTop = krelZero;
        prcRel->xpLeft = prcRel->xpRight = prcRel->ypBottom = krelOne;
        prcAbs->ypTop = -!(grfscb & fscbShowTop);
        prcAbs->xpLeft = -ScrollBar::DxpNormal() + !(grfscb & fscbShowRight);
        prcAbs->xpRight = !(grfscb & fscbShowRight);
        prcAbs->ypBottom = -ScrollBar::DypNormal() + 1 + !(grfscb & fscbShowBottom);
    }
    else
    {
        prcRel->xpLeft = krelZero;
        prcRel->ypTop = prcRel->xpRight = prcRel->ypBottom = krelOne;
        prcAbs->ypTop = -ScrollBar::DypNormal() + !(grfscb & fscbShowBottom);
        prcAbs->xpLeft = -!(grfscb & fscbShowLeft);
        prcAbs->xpRight = -ScrollBar::DxpNormal() + 1 + !(grfscb & fscbShowRight);
        prcAbs->ypBottom = !(grfscb & fscbShowBottom);
    }
}

/***************************************************************************
    Get the standard client window rectangle (assuming the given set of
    scroll bars).
***************************************************************************/
void ScrollBar::GetClientRc(ulong grfscb, RC *prcAbs, RC *prcRel)
{
    prcRel->ypTop = prcRel->xpLeft = krelZero;
    prcRel->ypBottom = prcRel->xpRight = krelOne;
    prcAbs->Zero();
    if (grfscb & fscbVert)
        prcAbs->xpRight = -ScrollBar::DxpNormal() + !(grfscb & fscbShowRight);
    if (grfscb & fscbHorz)
        prcAbs->ypBottom = -ScrollBar::DypNormal() + !(grfscb & fscbShowBottom);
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

#ifdef MAC
/***************************************************************************
    The hwnd has been activated or deactivated - redraw and validate.
***************************************************************************/
void ScrollBar::_ActivateHwnd(bool fActive)
{
    if (_scroll.minimum < _scroll.maximum)
    {
        GraphicsEnvironment gnv(this);

        gnv.Set();
        SetCtlMax(_Hctl(), (short)(fActive ? MM_SCROLLBAR_THUMB_MAX : 0));
        if (fActive)
            SetCtlValue(_Hctl(), (short)mm_scrollbar_thumb(&_scroll));
        gnv.Restore();
        if (!(*_Hctl())->contrlVis)
        {
            ValidRc(pvNil, kginDraw);
            InvalRc(pvNil, kginDraw); // this makes it visible
        }
    }
}

/***************************************************************************
    Handle mouse tracking for a scroll bar.
***************************************************************************/
void ScrollBar::MouseDown(long xp, long yp, long cact, ulong grfcust)
{
    SystemPoint pts;
    short in;
    PT pt;
    bool fDown, fLit;
    Command cmd;

    GraphicsEnvironment gnv(this);

    pts.h = (short)xp + (*_Hctl())->contrlRect.left;
    pts.v = (short)yp + (*_Hctl())->contrlRect.top;
    in = TestControl(_Hctl(), pts);
    switch (in)
    {
    default:
        break;

    case inThumb:
        gnv.Set();
        in = TrackControl(_Hctl(), pts, pvNil);
        gnv.Restore();

        // send the final position - this will get recorded
        // note that the _Hctl() has the wrong value so the
        // gob should call SetValue in response to this command
        vpcex->EnqueueCid(cidEndScroll, PgobPar(), pvNil, Hid(),
                          mm_scrollbar_track_value(&_scroll, GetCtlValue(_Hctl())));
        break;

    case inUpButton:
    case inDownButton:
    case inPageUp:
    case inPageDown:
        fDown = fTrue;
        pt.xp = xp;
        pt.yp = yp;
        for (;; GetPtMouse(&pt, &fDown))
        {
            // get the new hilite state
            pts.h = (short)pt.xp + (*_Hctl())->contrlRect.left;
            pts.v = (short)pt.yp + (*_Hctl())->contrlRect.top;
            fLit = fDown && (TestControl(_Hctl(), pts) == in);

            // hilite the scroll bar appropriately
            gnv.Set();
            if (fLit)
                HiliteControl(_Hctl(), in);
            else
                HiliteControl(_Hctl(), 0);
            gnv.Restore();

            // see if we're done
            if (!fDown)
                break;

            if (fLit)
            {
                // send the command - this doesn't get recorded
                ClearPb(&cmd, size(cmd));
                cmd.cid = cidDoScroll;
                cmd.pcmh = PgobPar();
                cmd.rglw[0] = Hid();
                switch (in)
                {
                case inUpButton:
                    cmd.rglw[1] = scaLineUp;
                    break;
                case inPageUp:
                    cmd.rglw[1] = scaPageUp;
                    break;
                case inDownButton:
                    cmd.rglw[1] = scaLineDown;
                    break;
                case inPageDown:
                    cmd.rglw[1] = scaPageDown;
                    break;
                default:
                    BugVar("what is the in value?", &in);
                    cmd.rglw[1] = scaNil;
                    break;
                }
                cmd.pcmh->FDoCmd(&cmd);
            }
        }

        // send the final position - this will get recorded
        vpcex->EnqueueCid(cidEndScroll, PgobPar(), pvNil, Hid(), _scroll.value);
        break;
    }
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

    Command cmd{PgobPar(), routed.id, pvNil, {Hid(), routed.argument, routed.track_value, 0}};
    if (routed.id == MM_DOC_SCROLL_END)
    {
        vpcex->EnqueueCmd(&cmd);
        mm_scrollbar_end_sent(&_scroll);
    }
    else
        cmd.pcmh->FDoCmd(&cmd);
}

#endif // WIN

/***************************************************************************
    Static method to create a window size box.
***************************************************************************/
PWindowSizeBox WindowSizeBox::PwsbNew(PGraphicsObject pgob, ulong grfgob)
{
    RC rcRel, rcAbs;
    PWindowSizeBox pwsb;

    rcRel.xpLeft = rcRel.xpRight = rcRel.ypTop = rcRel.ypBottom = krelOne;
    rcAbs.xpLeft = -ScrollBar::DxpNormal() + 1;
    rcAbs.ypTop = -ScrollBar::DypNormal() + 1;
    rcAbs.xpRight = rcAbs.ypBottom = 1;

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
    CoreNative::WindowHandle hwnd;
    RC rc;

    hwnd = PgobPar()->Hwnd();
    Assert(hwnd != hNil, "hwnd nil");
    GetRcVis(&rc, cooLocal);

    if (pgnv->Pgpt() == Pgpt())
    {
        pgnv->ClipRc(&rc);
        pgnv->Set();
        DrawGrowIcon(&hwnd->port);
        pgnv->Restore();
    }
    else
    {
        GraphicsEnvironment gnv(this);

        gnv.ClipRc(&rc);
        gnv.Set();
        DrawGrowIcon(&hwnd->port);
        gnv.Restore();
        pgnv->CopyPixels(&gnv, &rc, &rc);
    }
}

/***************************************************************************
    The hwnd has been activated or deactivated - redraw and validate.
***************************************************************************/
void WindowSizeBox::_ActivateHwnd(bool fActive)
{
    ValidRc(pvNil, kginDraw);
    InvalRc(pvNil, kginDraw);
}
#endif // MAC
