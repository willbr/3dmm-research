/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "frame.h"
ASSERTNAME


/***************************************************************************
    Create the screen gob.  If fgobEnsureHwnd is set, ensures that the
    screen gob has an OS window associated with it.
***************************************************************************/
bool GraphicsObject::FInitScreen(ulong grfgob, long ginDef)
{
    const auto window = _HwndApp();
    if ((grfgob & fgobEnsureHwnd) && !window)
        return fFalse;
    PGraphicsObject pgob;
    GraphicsObjectBlock gcb(khidScreen, pvNil);

    switch (ginDef)
    {
    case kginDraw:
    case kginMark:
    case kginSysInval:
        _ginDefGob = ginDef;
        break;
    }

    if (pvNil == (pgob = NewObj GraphicsObject(&gcb)))
        return fFalse;
    Assert(pgob == PgobScreen(), 0);

    if (!pgob->FAttachHwnd(window))
    {
        ReleasePpo(&pgob);
        return fFalse;
    }

    return fTrue;
}

/***************************************************************************
    Make the GraphicsObject a wrapper for the given system window.
***************************************************************************/
bool GraphicsObject::FAttachHwnd(CoreNative::WindowHandle hwnd)
{
    if (_hwnd != hNil)
    {
        ReleasePpo(&_pgpt);
        _ForgetHwnd();
    }
    if (hwnd != hNil)
    {
        if (pvNil == (_pgpt = GraphicsPort::PgptNewHwnd(hwnd)))
            return fFalse;
        _hwnd = hwnd;
        SetRcFromHwnd();
    }
    return fTrue;
}

void GraphicsObject::_ForgetHwnd(void)
{
    _hwnd = hNil;
}

/***************************************************************************
    Find the GraphicsObject associated with the given hwnd (if there is one).
***************************************************************************/
PGraphicsObject GraphicsObject::PgobFromHwnd(CoreNative::WindowHandle hwnd)
{
    // NOTE: we used to use SetProp and GetProp for this, but profiling
    // indicated that GetProp is very slow.
    Assert(hwnd != hNil, "nil hwnd");
    GraphicsObjectTreeEnumerator gte;
    ulong grfgte;
    PGraphicsObject pgob;

    gte.Init(PgobScreen(), fgteNil);
    while (gte.FNextGob(&pgob, &grfgte, fgteNil))
    {
        if (pgob->_hwnd == hwnd)
            return pgob;
    }
    return pvNil;
}
