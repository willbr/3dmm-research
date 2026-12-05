/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************
    Author: ShonK
    Project: Kauai
    Reviewed:
    Copyright (c) Microsoft Corporation

    Graphic object class.

***************************************************************************/
#include "frame.h"
ASSERTNAME


#define kswKindGob 0x526F

/***************************************************************************
    Create the screen gob.  If fgobEnsureHwnd is set, ensures that the
    screen gob has an OS window associated with it.
***************************************************************************/
bool GraphicsObject::FInitScreen(ulong grfgob, long ginDef)
{
    PGraphicsObject pgob;

    switch (ginDef)
    {
    case kginDraw:
    case kginMark:
    case kginSysInval:
        _ginDefGob = ginDef;
        break;
    }

    if ((pgob = NewObj GraphicsObject(khidScreen)) == pvNil)
        return fFalse;
    Assert(pgob == PgobScreen(), 0);

    if (grfgob & fgobEnsureHwnd)
    {
        // REVIEW shonk: create the hwnd and attach it
        RawRtn();
    }

    return fTrue;
}

/***************************************************************************
    Make the GraphicsObject a wrapper for the given system window.
***************************************************************************/
bool GraphicsObject::FAttachHwnd(HWND hwnd)
{
    if (_hwnd != hNil)
    {
        ReleasePpo(&_pgpt);
        _ForgetHwnd();
    }
    if (hwnd != hNil)
    {
        if ((_pgpt = GraphicsPort::PgptNew(&hwnd->port)) == pvNil)
            return fFalse;
        _hwnd = hwnd;
        if (_hwnd->windowKind != dialogKind)
            _hwnd->windowKind = kswKindGob;
        _hwnd->refCon = (long)this;
        SetRcFromHwnd();
    }
    return fTrue;
}

void GraphicsObject::_ForgetHwnd(void)
{
    if (_hwnd != hNil)
        _hwnd->refCon = 0;
    _hwnd = hNil;
}

/***************************************************************************
    Find the GraphicsObject associated with the given hwnd (if there is one).
***************************************************************************/
PGraphicsObject GraphicsObject::PgobFromHwnd(HWND hwnd)
{
    Assert(hwnd != hNil, "nil hwnd");
    PGraphicsObject pgob;

    if (hwnd->windowKind != kswKindGob && hwnd->windowKind != dialogKind)
        return pvNil;
    pgob = (PGraphicsObject)hwnd->refCon;
    AssertNilOrPo(pgob, 0);
    return pgob;
}

/***************************************************************************
    Static method to get the next
***************************************************************************/
HWND GraphicsObject::HwndMdiActive(void)
{
    HWND hwnd;

    if (hNil == (hwnd = (HWND)FrontWindow()))
        return hNil;
    if (hwnd->windowKind < userKind)
        return hNil;
    const auto screen = PgobScreen();
    if (screen && screen->_hwnd == hwnd)
        return hNil;
    return hwnd;
}

/***************************************************************************
    Creates a new MDI window and returns it.  This is normally then
    attached to a gob.
***************************************************************************/
HWND GraphicsObject::_HwndNewMdi(PSTZ pstzTitle)
{
    HWND hwnd;
    SystemRectangle rcs;
    static long _cact = 0;

    rcs = qd.screenBits.bounds;
    rcs.top += GetMBarHeight() + 25; // menu bar and title
    rcs.left += 5;
    rcs.right -= 105;
    rcs.bottom -= 105;
    OffsetRect(&rcs, _cact * 20, _cact * 20);
    _cact = (_cact + 1) % 5;

    hwnd = (HWND)NewCWindow(pvNil, &rcs, (byte *)pstzTitle, fTrue, documentProc, GrafPtr(-1), fTrue, 0);
    if (hNil != hwnd && pvNil != vpmubCur)
        vpmubCur->FAddListCid(cidChooseWnd, (long)hwnd, pstzTitle);
    return hwnd;
}

/***************************************************************************
    Destroy an hwnd.
***************************************************************************/
void GraphicsObject::_DestroyHwnd(HWND hwnd)
{
    if (pvNil != vpmubCur)
        vpmubCur->FRemoveListCid(cidChooseWnd, (long)hwnd);
    DisposeWindow((PPRT)hwnd);
}

/***************************************************************************
    The grow area has been hit, track it and resize the window.
***************************************************************************/
void GraphicsObject::TrackGrow(PEVT pevt)
{
    Assert(_hwnd != hNil, "gob has no hwnd");
    Assert(pevt->what == mouseDown, "wrong EVT");

    long lw;
    RC rc;
    SystemRectangle rcs;

    GetMinMax(&rc);
    rcs = SystemRectangle(rc);
    if ((lw = GrowWindow(&_hwnd->port, pevt->where, &rcs)) != 0)
    {
        SizeWindow(&_hwnd->port, SwLow(lw), SwHigh(lw), fFalse);
        _SetRcCur();
    }
}

/***************************************************************************
    Gets the current mouse location in this gob's coordinates (if ppt is
    not nil) and determines if the mouse button is down (if pfDown is
    not nil).
***************************************************************************/
void GraphicsObject::GetPtMouse(PT *ppt, bool *pfDown)
{
    if (ppt != pvNil)
    {
        SystemPoint pts;
        long xp, yp;
        PGraphicsObject pgob;
        PPRT pprtSav, pprt;

        xp = yp = 0;
        for (pgob = this; pgob != pvNil && pgob->_hwnd == hNil; pgob = pgob->PgobPar())
        {
            xp += pgob->_CurrentBounds().left;
            yp += pgob->_CurrentBounds().top;
        }

        if (pvNil != pgob)
            pprt = &pgob->_hwnd->port;
        else
            GetWMgrPort(&pprt);
        GetPort(&pprtSav);
        SetPort(pprt);
        GetMouse(&pts);
        SetPort(pprtSav);

        *ppt = pts;
        ppt->xp -= xp;
        ppt->yp -= yp;
    }
    if (pfDown != pvNil)
        *pfDown = FPure(Button());
}

/***************************************************************************
    Makes sure the GraphicsObject is clean (no update is pending).
***************************************************************************/
void GraphicsObject::Clean(void)
{
    AssertThis(0);
    HWND hwnd;
    RC rc, rcT;
    SystemRectangle rcs;
    PPRT pprt;

    if (hNil == (hwnd = _HwndGetRc(&rc)))
        return;

    vpappb->InvalMarked(hwnd);
    rcs = (*hwnd->updateRgn)->rgnBBox;
    GetPort(&pprt);
    SetPort(&hwnd->port);
    GlobalToLocal((SystemPoint *)&rcs);
    GlobalToLocal((SystemPoint *)&rcs + 1);
    rcT = rcs;
    if (!rc.FIntersect(&rcT))
    {
        SetPort(pprt);
        return;
    }

    BeginUpdate(&hwnd->port);
    vpappb->UpdateHwnd(hwnd, &rc);
    EndUpdate(&hwnd->port);
    SetPort(pprt);
}

/***************************************************************************
    Set the window name.
***************************************************************************/
void GraphicsObject::SetHwndName(PSTZ pstz)
{
    if (hNil == _hwnd)
    {
        Bug("GraphicsObject doesn't have an hwnd");
        return;
    }
    if (pvNil != vpmubCur)
    {
        vpmubCur->FChangeListCid(cidChooseWnd, (long)_hwnd, pvNil, (long)_hwnd, pstz);
    }
    SetWTitle(&_hwnd->port, (byte *)pstz);
}

/***************************************************************************
    Static method.  If this hwnd is one of our MDI windows, make it the
    active MDI window.
***************************************************************************/
void GraphicsObject::MakeHwndActive(HWND hwnd)
{
    Assert(hwnd != hNil, "nil hwnd");
    GraphicsObjectTreeEnumerator gte;
    ulong grfgte;
    PGraphicsObject pgob;

    gte.Init(PgobScreen(), fgteNil);
    while (gte.FNextGob(&pgob, &grfgte, fgteNil))
    {
        if (pgob->_hwnd == hwnd)
        {
            SelectWindow(&hwnd->port);
            return;
        }
    }
}
