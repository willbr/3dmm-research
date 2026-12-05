/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************
    Author: ShonK
    Project: Kauai
    Reviewed:
    Copyright (c) Microsoft Corporation

    Standard controls (scroll bars, etc).

***************************************************************************/
#ifndef Control_H
#define Control_H

#include "core_native.h"
#include "mm/document_scroll.h"
#include "mm/native_control.h"
#include "mm/scrollbar.h"
#ifdef MAC
typedef ControlHandle HControl;
#else
using HControl = CoreNative::WindowHandle;
#endif

// general control
typedef class Control *PControl;
#define Control_PAR GraphicsObject
#define kclsControl 'CTL'
class Control : public Control_PAR
{
    RTCLASS_DEC

  private:
    MMNativeControlBinding _control;

  protected:
    Control(PGraphicsObjectBlock pgcb);
    ~Control(void);

    virtual void _NewRc(void);
    HControl _Hctl(void)
    {
        return static_cast<HControl>(_control.handle);
    }
    bool _FSetHctl(HControl hctl);

  public:
    static PControl PctlFromHctl(HControl hctl);

#ifdef MAC
    virtual void Draw(PGraphicsEnvironment pgnv, RC *prcClip);
#endif // MAC
};

// scroll bar
enum
{
    fscbNil = 0,
    fscbVert = MM_SCROLLBAR_VERTICAL,
    fscbHorz = MM_SCROLLBAR_HORIZONTAL,
    fscbStandardRc = 4,

    // These are for GetStandardRc and GetClientRc.  They indicate that
    // the controls should not hide the indicated edge (ie, the edge should
    // be just inside the parent's rectangle).
    fscbShowLeft = MM_SCROLLBAR_SHOW_LEFT,
    fscbShowRight = MM_SCROLLBAR_SHOW_RIGHT,
    fscbShowTop = MM_SCROLLBAR_SHOW_TOP,
    fscbShowBottom = MM_SCROLLBAR_SHOW_BOTTOM
};
#define kgrfscbShowHorz (fscbShowLeft | fscbShowRight)
#define kgrfscbShowVert (fscbShowTop | fscbShowBottom)
#define kgrfscbShowAll (kgrfscbShowHorz | kgrfscbShowVert)

// scroll action
enum
{
    scaNil = MM_DOC_SCROLL_NONE,
    scaPageUp = MM_DOC_SCROLL_PAGE_UP,
    scaPageDown = MM_DOC_SCROLL_PAGE_DOWN,
    scaLineUp = MM_DOC_SCROLL_LINE_UP,
    scaLineDown = MM_DOC_SCROLL_LINE_DOWN,
    scaToVal = MM_DOC_SCROLL_TO_VALUE,
};

typedef class ScrollBar *PScrollBar;
#define ScrollBar_PAR Control
#define kclsScrollBar 'SCB'
class ScrollBar : public ScrollBar_PAR
{
    RTCLASS_DEC

  private:
    MMScrollbar _scroll;

  protected:
    ScrollBar(PGraphicsObjectBlock pgcb) : Control(pgcb), _scroll{}
    {
    }
    bool _FCreate(long val, long valMin, long valMax, ulong grfscb);

#ifdef MAC
    virtual void _ActivateHwnd(bool fActive);
#endif // MAC

  public:
    static long DxpNormal(void);
    static long DypNormal(void);
    static void GetStandardRc(ulong grfscb, RC *prcAbs, RC *prcRel, long startInset = 0);
    static void GetClientRc(ulong grfscb, RC *prcAbs, RC *prcRel);
    static PScrollBar PscbNew(PGraphicsObjectBlock pgcb, ulong grfscb, long val = 0, long valMin = 0, long valMax = 0);

    void SetVal(long val, bool fRedraw = fTrue);
    void SetValMinMax(long val, long valMin, long valMax, bool fRedraw = fTrue);

    long Val(void)
    {
        return _scroll.value;
    }
    long ValMin(void)
    {
        return _scroll.minimum;
    }
    long ValMax(void)
    {
        return _scroll.maximum;
    }

#ifdef MAC
    virtual void MouseDown(long xp, long yp, long cact, ulong grfcust);
#endif // MAC
#ifdef WIN
    virtual void TrackScroll(long sb, long lwVal);
#endif // WIN
};

// size box
typedef class WindowSizeBox *PWindowSizeBox;
#define WindowSizeBox_PAR Control
#define kclsWindowSizeBox 'WSB'
class WindowSizeBox : public WindowSizeBox_PAR
{
    RTCLASS_DEC

  protected:
    WindowSizeBox(PGraphicsObjectBlock pgcb) : Control(pgcb)
    {
    }

#ifdef MAC
    virtual void _ActivateHwnd(bool fActive);
#endif // MAC

  public:
    static PWindowSizeBox PwsbNew(PGraphicsObject pgob, ulong grfgob);

#ifdef MAC
    virtual void Draw(PGraphicsEnvironment pgnv, RC *prcClip);
#endif // MAC
};

#endif //! Control_H
