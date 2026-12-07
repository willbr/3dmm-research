/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

    popup.cpp: Popup menu classes

    Primary Author: ******
             MenuPopupFont: ******
    Review Status: REVIEWED - any changes to this file must be reviewed!


***************************************************************************/
#include "studio.h"
#include <exception>
#include "document_storage_host.h"
#include "mm/wide.h"
ASSERTNAME

RTCLASS(MenuPopup)
RTCLASS(MenuPopupFont)

BEGIN_CMD_MAP(MenuPopup, BrowserDisplay)
ON_CID_GEN(cidSelIdle, &MenuPopup::FCmdSelIdle, pvNil)
END_CMD_MAP_NIL()

namespace {

static_assert(MM_STUDIO_BROWSER_STYLE_ROOT == kctgTyth, "Studio text style thumbnail type");

struct PopupLayoutHost : DocumentStorageHost
{
    PGraphicsObject popup;
    long firstFrame;
    RC relative;
    const MMStudioBrowserPopupServices services{this, Measure, Position};

    PopupLayoutHost(PGraphicsObject popup, long firstFrame)
        : DocumentStorageHost(nullptr), popup(popup), firstFrame(firstFrame) {}

    static int Measure(void *context, int useFrameParent, MMPixelRect *row, MMPixelRect *absolute)
    {
        auto &host = *static_cast<PopupLayoutHost *>(context);
        return host.Guard([&]() -> int {
            auto frame = vapp.Pkwa()->PgobFromHid(host.firstFrame);
            AssertPo(frame, 0);
            if (!frame)
                return 0;
            if (useFrameParent)
            {
                frame = frame->PgobPar();
                AssertPo(frame, 0);
                if (!frame)
                    return 0;
            }
            RC bounds;
            frame->GetRc(&bounds, cooParent);
            *row = {bounds.xpLeft, bounds.ypTop, bounds.xpRight, bounds.ypBottom};
            host.popup->GetPos(&bounds, &host.relative);
            *absolute = {bounds.xpLeft, bounds.ypTop, bounds.xpRight, bounds.ypBottom};
            return 1;
        });
    }

    static int Position(void *context, const MMPixelRect *rect)
    {
        auto &host = *static_cast<PopupLayoutHost *>(context);
        return host.Guard([&] {
            RC absolute(rect->left, rect->top, rect->right, rect->bottom);
            host.popup->SetPos(&absolute, &host.relative);
            return 1;
        });
    }
};

void ResizePopup(PGraphicsObject popup, long firstFrame, long count, long capacity, bool anchorBottom,
                 MMStudioBrowserPopupKind kind)
{
    PopupLayoutHost host(popup, firstFrame);
    mm_studio_browser_resize_popup(count, capacity, anchorBottom, kind, &host.services);
    host.Rethrow();
}

} // namespace

/***************************************************************************
    Create a new popup menu
***************************************************************************/
PMenuPopup MenuPopup::PmpNew(long kidParent, long kidMenu, PResourceCache prca, PCommand pcmd, BrowserSelectionFlags bws, long ithumSelect, long sidSelect,
               ChunkIdentification ckiRoot, ChunkTagOrType ctg, PCommandHandler pcmh, long cid, bool fMoveTop)
{
    AssertPo(prca, 0);
    AssertVarMem(pcmd);
    AssertPo(pcmh, 0);

    PMenuPopup pmp;
    GraphicsObjectBlock gcb;
    PStudio pstdio;

    pstdio = vpapp->Pstdio();
    if (pvNil == pstdio)
    {
        Bug("pstdio is nil");
        return pvNil;
    }

    if (!_FBuildGcb(&gcb, kidParent, kidMenu))
        return pvNil;

    pmp = NewObj MenuPopup(&gcb);
    if (pvNil == pmp)
        goto LFail;
    if (!pmp->_FInitGok(prca, kidMenu))
        goto LFail;
    if (!pmp->FInit(pcmd, bws, ithumSelect, sidSelect, ckiRoot, ctg, pstdio, pvNil, fFalse, 1))
    {
        goto LFail;
    }

    //
    // Add ourselves as a CommandHandler with a high priority so that we can
    // filter out SelIdle messages
    //
    if (!vpcex->FAddCmh(pmp, -1000))
    {
        goto LFail;
    }
    if (!pmp->FDraw())
        goto LFail;

    pmp->_cid = cid;
    pmp->_pcmh = pcmh;

    ResizePopup(pmp, pmp->_kidFrmFirst, pmp->_Cthum(), pmp->_page.capacity, fMoveTop,
                mm_studio_browser_popup_kind(pmp->_ckiRoot.ctg));
    AssertPo(pmp, 0);
    return pmp;
LFail:
    ReleasePpo(&pmp);
    return pvNil;
}

/***************************************************************************
    Enqueue a cid saying what was selected
***************************************************************************/
void MenuPopup::_ApplySelection(long ithumSelect, long sid)
{
    AssertThis(0);

    const auto rows = _pglthd->CoreRows();
    MMStudioBrowserPopupPayload payload;
    const bool found = mm_studio_browser_popup_payload(mm_studio_browser_popup_kind(_ckiRoot.ctg), &rows, nullptr,
                                                       ithumSelect, sid, &payload);
    Assert(found, "Missing popup selection payload");
    if (found)
        vpcex->EnqueueCid(_cid, _pcmh, pvNil, payload.first, payload.second);
}

/******************************************************************************
    _IthumFromThum
        Override the default BWRL routine so that we can map a font bitfield
        to the proper ithum.


    Arguments:
        long thumSelect
        long sidSelect

    Returns:

    Keywords:

************************************************************ PETED ***********/
long MenuPopup::_IthumFromThum(long thumSelect, long sidSelect)
{
    AssertBaseThis(0);
    const auto rows = _pglthd->CoreRows();
    int warn;
    const long index = mm_studio_browser_find_popup(mm_studio_browser_popup_kind(_ckiRoot.ctg), &rows, _bws,
                                                    mm_signed_word(static_cast<MMU32>(thumSelect)), sidSelect, &warn);
    if (warn)
        Warn("Selection not available");
    return index;
}

/***************************************************************************
    Do selection idle processing.  Make sure not to change any selection
    states.
***************************************************************************/
bool MenuPopup::FCmdSelIdle(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    MenuPopup_PAR::FCmdSelIdle(pcmd);
    return fTrue;
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of the MenuPopup.
***************************************************************************/
void MenuPopup::AssertValid(LegacyUlong grf)
{
    MenuPopup_PAR::AssertValid(fobjAllocated);
    AssertBasePo(_pcmh, 0);
}

/***************************************************************************
    Mark memory used by the MenuPopup
***************************************************************************/
void MenuPopup::MarkMem(void)
{
    AssertThis(0);
    MenuPopup_PAR::MarkMem();
    MarkMemObj(_pcmh);
}
#endif // DEBUG

//
//
//
//  MenuPopupFont (font menu) stuff begins here
//
//
//

BEGIN_CMD_MAP(MenuPopupFont, BrowserDisplay)
ON_CID_GEN(cidSelIdle, &MenuPopupFont::FCmdSelIdle, pvNil)
END_CMD_MAP_NIL()

/***************************************************************************
    Create a new font menu
***************************************************************************/
PMenuPopupFont MenuPopupFont::PmpfntNew(PResourceCache prca, long kidParent, long kidMenu, PCommand pcmd, long ithumSelect, PStringTable_GST pgst)
{
    AssertPo(prca, 0);
    AssertVarMem(pcmd);
    AssertPo(pgst, 0);

    PMenuPopupFont pmpfnt;
    GraphicsObjectBlock gcb;
    PStudio pstdio = vpapp->Pstdio();

    if (pstdio == pvNil)
    {
        Bug("pstdio is nil");
        return pvNil;
    }

    if (pgst->CbExtra() != size(LegacyLong))
    {
        Bug("StringTable_GST CbExtra isn't the right size for an onn");
        return pvNil;
    }

    if (!_FBuildGcb(&gcb, kidParent, kidMenu))
        return pvNil;

    pmpfnt = NewObj MenuPopupFont(&gcb);
    if (pmpfnt == pvNil)
        return pvNil;

    pmpfnt->_pgst = pgst;
    pmpfnt->_pgst->AddRef();

    if (!pmpfnt->_FInitGok(prca, kidMenu))
        goto LFail;

    if (!pmpfnt->FInit(pcmd, ithumSelect, ithumSelect, pstdio, fFalse, 1))
        goto LFail;

    //
    // Add ourselves as a CommandHandler with a high priority so that we can
    // filter out SelIdle messages
    //
    if (!vpcex->FAddCmh(pmpfnt, -1000))
    {
        goto LFail;
    }

    if (!pmpfnt->FDraw())
        goto LFail;
    ResizePopup(pmpfnt, pmpfnt->_kidFrmFirst, pmpfnt->_Cthum(), pmpfnt->_page.capacity, false,
                MM_STUDIO_BROWSER_POPUP_FONT);

    AssertPo(pmpfnt, 0);
    return pmpfnt;

LFail:
    ReleasePpo(&pmpfnt);
    return pvNil;
}

/***************************************************************************
    Tell the studio that the font was selected
***************************************************************************/
void MenuPopupFont::_ApplySelection(long ithumSelect, long sid)
{
    AssertThis(0);

    const auto labels = _pgst->CoreStrings();
    MMStudioBrowserPopupPayload payload;
    const bool found = mm_studio_browser_popup_payload(MM_STUDIO_BROWSER_POPUP_FONT, nullptr, &labels,
                                                       ithumSelect, sid, &payload);
    Assert(found, "Missing font for the selected row");
    if (found)
        vpcex->EnqueueCid(cidTextSetFont, _pstdio, pvNil, payload.first, payload.second);
}

/***************************************************************************
    Do selection idle processing.  Make sure not to change any selection
    states.
***************************************************************************/
bool MenuPopupFont::FCmdSelIdle(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    MenuPopupFont_PAR::FCmdSelIdle(pcmd);
    return fTrue;
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of the MenuPopupFont.
***************************************************************************/
void MenuPopupFont::AssertValid(LegacyUlong grf)
{
    MenuPopupFont_PAR::AssertValid(0);
}

/***************************************************************************
    Mark memory used by the MenuPopupFont
***************************************************************************/
void MenuPopupFont::MarkMem(void)
{
    AssertThis(0);
    MenuPopupFont_PAR::MarkMem();
}
#endif // DEBUG
