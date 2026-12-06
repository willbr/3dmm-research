/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

    popup.cpp: Popup menu classes

    Primary Author: ******
             MenuPopupFont: ******
    Review Status: REVIEWED - any changes to this file must be reviewed!


***************************************************************************/
#include "studio.h"
ASSERTNAME

RTCLASS(MenuPopup)
RTCLASS(MenuPopupFont)

BEGIN_CMD_MAP(MenuPopup, BrowserDisplay)
ON_CID_GEN(cidSelIdle, &MenuPopup::FCmdSelIdle, pvNil)
END_CMD_MAP_NIL()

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
    long cthum;
    long cfrm;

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

    // Need to adjust the size if cthum <= cfrm
    // New height should be dypTop + cthum * dypFrm + dypTop
    cthum = pmp->_Cthum();
    cfrm = pmp->_page.capacity;

    if (cthum <= cfrm)
    {
        PGraphicsObject pgob;
        long dypFrm;
        long dypTop;
        RC rc;
        RC rcAbs;
        RC rcRel;

        pgob = vpapp->Pkwa()->PgobFromHid(pmp->_kidFrmFirst);
        AssertPo(pgob, 0);
        pgob->GetRc(&rc, cooParent);
        dypFrm = rc.Dyp();
        dypTop = rc.ypTop;
        pmp->GetPos(&rcAbs, &rcRel);
        if (fMoveTop)
            rcAbs.ypTop = rcAbs.ypBottom - (dypTop + LwMul(cthum, dypFrm) + dypTop);
        else
            rcAbs.ypBottom = rcAbs.ypTop + (dypTop + LwMul(cthum, dypFrm) + dypTop);
        pmp->SetPos(&rcAbs, &rcRel);
    }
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

    if (_ckiRoot.ctg == kctgTyth)
    {
        ThumbnailDescriptor thd{};

        _pglthd->Get(ithumSelect, &thd);
        vpcex->EnqueueCid(_cid, _pcmh, pvNil, thd.grfontMask, thd.grfont);
        return;
    }
    vpcex->EnqueueCid(_cid, _pcmh, pvNil, ithumSelect, sid);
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

    long ithum;

    if (_ckiRoot.ctg == kctgTyth)
    {
        ThumbnailDescriptor thd{};

        ithum = _pglthd->IvMac();
        while (ithum-- > 0)
        {
            _pglthd->Get(ithum, &thd);
            if (thd.grfont == (thumSelect & thd.grfontMask))
                break;
        }
        Assert(ithum >= 0 || ithum == ivNil, "Returning invalid ithum");
    }
    else
        ithum = MenuPopup_PAR::_IthumFromThum(thumSelect, sidSelect);
    return ithum;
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
    pmpfnt->_AdjustRc(pmpfnt->_Cthum(), pmpfnt->_page.capacity);

    AssertPo(pmpfnt, 0);
    return pmpfnt;

LFail:
    ReleasePpo(&pmpfnt);
    return pvNil;
}

/***************************************************************************
    Set the font of the TextGraphicsObject to the font listed in the menu item
***************************************************************************/
bool MenuPopupFont::_FSetThumFrame(long istn, PGraphicsObject pgobPar)
{
    if (MenuPopupFont_PAR::_FSetThumFrame(istn, pgobPar))
    {
        PTextGraphicsObject ptgob = (PTextGraphicsObject)pgobPar->PgobFirstChild();
        LegacyLong onn;

        /* By the time we get this far, MenuPopupFont_PAR should have already checked
            these */
        Assert(ptgob != pvNil, "No TextGraphicsObject for the text");
        Assert(ptgob->FIs(kclsTextGraphicsObject), "GraphicsObject isn't a TextGraphicsObject");

        _pgst->GetExtra(istn, &onn);
        ptgob->SetFont(onn);
        ptgob->SetAlign(tahLeft, tavCenter);
        return fTrue;
    }
    return fFalse;
}

/***************************************************************************
    Tell the studio that the font was selected
***************************************************************************/
void MenuPopupFont::_ApplySelection(long ithumSelect, long sid)
{
    AssertThis(0);

    LegacyLong onn;

    _pgst->GetExtra(ithumSelect, &onn);
    vpcex->EnqueueCid(cidTextSetFont, _pstdio, pvNil, onn);
}

/***************************************************************************
    Hide the scroll arrows if necessary
***************************************************************************/
void MenuPopupFont::_AdjustRc(long cthum, long cfrm)
{
    PGraphicsObject pgob;
    long dypFrm;
    long dypTop;
    RC rc;
    RC rcAbs;
    RC rcRel;

    /* Still need to adjust if cthum == cfrm to hide scroll arrows */
    if (cthum > cfrm)
        return;

    /* For the font popup, the GOBs that are interesting for adjusting the
        entire browser are actually the parents of the thumbnail frames */
    pgob = vapp.Pkwa()->PgobFromHid(_kidFrmFirst);
    AssertPo(pgob, 0);
    pgob = pgob->PgobPar();
    AssertPo(pgob, 0);
    pgob->GetRc(&rc, cooParent);
    dypFrm = rc.Dyp();
    dypTop = rc.ypTop;

    GetPos(&rcAbs, &rcRel);
    rcAbs.ypBottom = rcAbs.ypTop + (dypTop + LwMul(cthum, dypFrm) + dypTop);
    SetPos(&rcAbs, &rcRel);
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
