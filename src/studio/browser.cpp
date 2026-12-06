/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

  browser.cpp

  Author: Sean Selitrennikoff

  Date: March, 1995

    Review Status: Reviewed

  This file contains the browser display code.
  Browsers (abbrev Brws) include display, list and text classes.

    Studio Independent Browsers:
    BASE --> CommandHandler --> KidspaceGraphicObject	-->	BrowserDisplay  (Browser display class)
    BrowserDisplay --> BrowserList  (Browser list class; chunky based)
    BrowserDisplay --> BrowserText  (Browser text class)
    BrowserDisplay --> BrowserList --> BrowserNamedList  (Browser named list class)

    Studio Dependent Browsers:
    BrowserDisplay --> BrowserRollCall  (Roll call class)
    BrowserDisplay --> BrowserText --> BrowserAction  (Browser action class)
    BrowserDisplay --> BrowserList --> BrowserPropActor	(Browser prop/actor class)
    BrowserDisplay --> BrowserList --> BrowserBackground	(Browser background class)
    BrowserDisplay --> BrowserList --> BrowserCamera	(Browser camera class)
    BrowserDisplay --> BrowserList --> BrowserNamedList --> BrowserMusic (Browser music class)
    BrowserDisplay --> BrowserList --> BrowserNamedList --> BrowserMusic --> BrowserImportSound (Browser import sound class)

    Note: An "frm" refers to the displayed frames on any page.
    A "thum" is a generic Browser Thumbnail, which may be a
    chid, cno, cnoPar, gob, stn, etc.	A browser will display,
    over multiple pages, as many browser entities as there are
    thum's.

    This file contains the browser display code.

    To add additional browsers, create a derived class of
    the BrowserDisplay, BrowserList or BrowserText classes.

    If a browser is to be chunky file based, the BrowserList class can be used.
    It includes KidspaceGraphicObjectDescriptor chunks which are grandchildren of _ckiRoot (cnoNil
    implies wildcarding) and children of _ctgContent  - from .thd files
    entered in the registry of this product.
    The BrowserList class allows the option of displaying either all the thumbnails
    of a particular ctg across registry specified directories (eg, scenes,
    actors)
        -or-
    of filling frames from KidspaceGraphicObjectDescriptor thumbnails which are children of a single
    given chunk.

    Text class browsers (BrowserText) create child TGOBs for each frame.

    Only cidBrowserCancel and cidBrowserOk exit the browser.
    cidBrowserSelect is selection only, not application of the selection.

    On creation of a new browser,
     pcmd->rglw[0] = kid of Browser (type)
     pcmd->rglw[1] = kid first frame.  Thumb kid is this + kidBrowserThumbOffset
     pcmd->rglw[2] = kid of first control
     pcmd->rglw[3] = x,y offsets

    Upon exiting, some browser classes retain BrowserContext (or derived from BrowserContext)
    context information for optimization.

    The kid of a single frame may be overridden (eg, for project help) using
    the override prids.

***************************************************************************/

#include <exception>
#include "soc.h"
#include "document_storage_host.h"
#include "resource_archive_host.h"
#include "engine_movie_host.h"
#include "studio.h"
#include "handle_services.h"
#include "mm/browser_thumbnail.h"
#include "mm/studio_sound_browser.h"
#include "movie_sound.h"

ASSERTNAME

RTCLASS(BrowserContext)
RTCLASS(BrowserListContext)
RTCLASS(BrowserDisplay)
RTCLASS(BrowserList)
RTCLASS(BrowserText)
RTCLASS(BrowserAction)
RTCLASS(BrowserPropActor)
RTCLASS(BrowserBackground)
RTCLASS(BrowserCamera)
RTCLASS(BrowserNamedList)
RTCLASS(BrowserMusic)
RTCLASS(BrowserRollCall)
RTCLASS(BrowserImportSound)
RTCLASS(BrowserContentList)
RTCLASS(BrowserContentListWithStrings)
RTCLASS(ThumbnailFileEnumerator)

BEGIN_CMD_MAP(BrowserDisplay, KidspaceGraphicObject)
ON_CID_GEN(cidBrowserFwd, &BrowserDisplay::FCmdFwd, pvNil)
ON_CID_GEN(cidBrowserBack, &BrowserDisplay::FCmdBack, pvNil)
ON_CID_GEN(cidBrowserCancel, &BrowserDisplay::FCmdCancel, pvNil)
ON_CID_GEN(cidBrowserOk, &BrowserDisplay::FCmdOk, pvNil)
ON_CID_GEN(cidBrowserSelect, &BrowserDisplay::FCmdSelect, pvNil)
ON_CID_GEN(cidBrowserSelectThum, &BrowserDisplay::FCmdSelectThum, pvNil)
ON_CID_GEN(cidPortfolioFile, &BrowserDisplay::FCmdFile, pvNil)
ON_CID_GEN(cidBrowserChangeCel, &BrowserDisplay::FCmdChangeCel, pvNil)
ON_CID_GEN(cidBrowserDel, &BrowserDisplay::FCmdDel, pvNil)
END_CMD_MAP_NIL()

/****************************************************
 *
 * Create a browser display object
 *
 * Returns:
 *	A pointer to the object, else pvNil.
 *
 ****************************************************/
PBrowserDisplay BrowserDisplay::PbrwdNew(PResourceCache prca, long kidPar, long kidGlass)
{
    AssertPo(prca, 0);

    PBrowserDisplay pbrwd;
    GraphicsObjectBlock gcb;

    if (!_FBuildGcb(&gcb, kidPar, kidGlass))
        return pvNil;

    if ((pbrwd = NewObj BrowserDisplay(&gcb)) == pvNil)
        return pvNil;

    // Initialize the gok
    if (!pbrwd->_FInitGok(prca, kidGlass))
    {
        ReleasePpo(&pbrwd);
        return pvNil;
    }

    return pbrwd;
}

/****************************************************
 *
 * Build the GraphicsObject creation block
 *
 ****************************************************/
bool BrowserDisplay::_FBuildGcb(GraphicsObjectBlock *pgcb, long kidPar, long kidGlass)
{
    AssertVarMem(pgcb);

    PGraphicsObject pgobPar;
    RC rcRel;

    pgobPar = vapp.Pkwa()->PgobFromHid(kidPar);
    if (pvNil == pgobPar)
    {
        TrashVar(pgcb);
        return fFalse;
    }

#ifdef DEBUG
    Assert(pgobPar->FIs(kclsKidspaceGraphicObject), "Parent isn't a KidspaceGraphicObject");
    {
        PGraphicsObject pgob = vapp.Pkwa()->PgobFromHid(kidGlass);

        Assert(pgob == pvNil, "KidspaceGraphicObject already exists with given ID");
    }
#endif // DEBUG

    rcRel.Set(krelZero, krelZero, krelOne, krelOne);
    pgcb->Set(kidGlass, pgobPar, fgobNil, kginDefault, pvNil, &rcRel);
    return fTrue;
}

/****************************************************
 *
 * Initialize the Gok :
 * Do everything PgokNew would have done but didn't
 *
 ****************************************************/
bool BrowserDisplay::_FInitGok(PResourceCache prca, long kid)
{
    AssertBaseThis(0);
    AssertPo(prca, 0);

    if (!BrowserDisplay_PAR::_FInit(vapp.Pkwa(), kid, prca))
        return fFalse;
    if (!_FEnterState(ksnoInit))
        return fFalse;
    return fTrue;
}

/****************************************************
 *
 * Initialize a new browser object
 * Init knows how to either initialize or reinitialize
 * itself on reinstantiation of a browser.
 *
 * NOTE:  This does not display - see FDraw()
 *
 * On input,
 * ithumSelect is the thumbnail to be hilited
 * ithumDisplay is a thumbnail to be on the first
 *		page displayed
 * pcmd->rglw[0] = kid of Browser (type)
 * pcmd->rglw[1] = kid first frame.  Thumb kid is
 *	   this + kidBrowserThumbOffset
 * pcmd->rglw[2] = kid of first control
 * pcmd->rglw[3] = x,y offsets
 *
 ****************************************************/
void BrowserDisplay::Init(PCommand pcmd, long ithumSelect, long ithumDisplay, PStudio pstdio, bool fWrapScroll, long cthumScroll)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    // Split the initialization into two parts. The first part initializes the
    // state variables and can be done before the number of thumbnails on the
    // browser is known. The second part of the initialization relates to
    // browser display and requires the number of thumbnails to be known.

    _InitStateVars(pcmd, pstdio, fWrapScroll, cthumScroll);
    _InitFromData(pcmd, ithumSelect, ithumDisplay);
}

/****************************************************
 *
 * Initialize state variables for a new browser object.
 * A call will be made later to InitFromData to finish
 * the browser initialization based on thumbnail specific
 * information.
 *
 * On input,
 * pcmd->rglw[0] = kid of Browser (type)
 * pcmd->rglw[1] = kid first frame.  Thumb kid is
 *	   this + kidBrowserThumbOffset
 * pcmd->rglw[2] = kid of first control
 * pcmd->rglw[3] = x,y offsets
 *
 ****************************************************/
void BrowserDisplay::_InitStateVars(PCommand pcmd, PStudio pstdio, bool fWrapScroll, long cthumScroll)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    // Save parameters for this browser
    _pstdio = pstdio;
    _kidFrmFirst = pcmd->rglw[1];
    _kidControlFirst = pcmd->rglw[2];
    _dxpFrmOffset = SwHigh(pcmd->rglw[3]);
    _dypFrmOffset = SwLow(pcmd->rglw[3]);
    _cthumScroll = cthumScroll;
    _fWrapScroll = fWrapScroll;
    _fNoRepositionSel = fFalse;
}

/****************************************************
 *
 * Complete the initialization of  a new browser object.
 * The number of thumbnails for this browser has
 * already been determined. This call follows a
 * call to InitStateVars earlier.
 *
 * On input,
 * ithumSelect is the thumbnail to be hilited
 * ithumDisplay is a thumbnail to be on the first
 *		page displayed
 *
 ****************************************************/
void BrowserDisplay::_InitFromData(PCommand pcmd, long ithumSelect, long ithumDisplay)
{
    AssertThis(0);
    long cthum;

    // Context carryover
    if (_pbrcn != pvNil)
    {
        _pbrcn->brwdid = pcmd->rglw[0];
    }

    // Initialize variables
    cthum = _Cthum();
    AssertIn(ithumDisplay, -1, cthum);
    AssertIn(ithumSelect, -1, cthum);
    _ithumSelect = ithumSelect;
    _cfrmPageCur = 0;
    _cfrm = _CfrmCalc();
    _SetScrollState(); // Set the state of the scroll arrows

    // Adjust the display ifrm to begin at a page boundary
    if (ithumDisplay != ivNil)
        _ithumPageFirst = ithumDisplay;
    _SetVarForOverride();
    _CalcIthumPageFirst();
}

/****************************************************
 *
 * _SetVarForOverride : Projects may override kids
 *
 ****************************************************/
void BrowserDisplay::_SetVarForOverride(void)
{
    AssertThis(0);
    long thumOverride = -1;
    long thumSidOverride = -1;

    // Projects need to be able to hard wire one of the gob id's
    if (vpappb->FGetProp(kpridBrwsOverrideThum, &thumOverride) &&
        vpappb->FGetProp(kpridBrwsOverrideSidThum, &thumSidOverride) &&
        vpappb->FGetProp(kpridBrwsOverrideKidThum, &_kidThumOverride))
    {
        if (thumOverride >= 0)
        {
            _ithumOverride = _IthumFromThum(thumOverride, thumSidOverride);

            // Make sure this thum is on the displayed page
            _ithumPageFirst = _ithumOverride;
        }
        else
        {
            _kidThumOverride = -1;
            _ithumOverride = -1;
        }
    }
}

/****************************************************
 *
 * _GetThumFromIthum
 *
 ****************************************************/

void BrowserDisplay::_GetThumFromIthum(long ithum, LegacyLong *pThumSelect, long *psid)
{
    AssertThis(0);
    AssertVarMem(pThumSelect);
    AssertVarMem(psid);

    *pThumSelect = ithum;
    TrashVar(psid);
}

/****************************************************
 *
 * Count the number of frames possible per page
 *
 ****************************************************/
long BrowserDisplay::_CfrmCalc(void)
{
    AssertThis(0);

    PGraphicsObject pgob;
    long ifrm;

    for (ifrm = 0;; ifrm++)
    {
        //
        // If there is no KidspaceGraphicObjectDescriptor parent, there are no more thumbnail
        // slots on this page
        //
        pgob = vapp.Pkwa()->PgobFromHid(_kidFrmFirst + ifrm);
        if (pvNil == pgob)
        {
            return ifrm;
        }
        AssertPo(pgob, 0);
    }
    return 0;
}

/****************************************************
 *
 * Determine the first thumbnail to display on the page
 *
 ****************************************************/
void BrowserDisplay::_CalcIthumPageFirst(void)
{
    AssertThis(0);
    long cthum = _Cthum();

    // Place the selection as close to the top as _cthumScroll permits
    if (!_fNoRepositionSel || _cthumScroll == ivNil)
    {
        if (_cthumScroll != ivNil)
            _ithumPageFirst = _ithumPageFirst - (_ithumPageFirst % _cthumScroll);
        else
            _ithumPageFirst = _ithumPageFirst - (_ithumPageFirst % _cfrm);
    }

    // Verify that the viewed thumbnail is within range
    if (_ithumPageFirst >= cthum)
    {
        if (cthum == 0)
            _ithumPageFirst = 0;
        else if (_cthumScroll != ivNil)
            _ithumPageFirst = (cthum - 1) - ((cthum - 1) % _cthumScroll);
        else
            _ithumPageFirst = (cthum - 1) - ((cthum - 1) % _cfrm);
    }

    // Display a full last page if not wrapping around
    if (!_fWrapScroll && (_ithumPageFirst + _cfrm > cthum) && _cthumScroll != ivNil)
    {
        while ((_ithumPageFirst - _cthumScroll) + _cfrm >= cthum)
            _ithumPageFirst -= _cthumScroll;
        if (_ithumPageFirst < 0)
            _ithumPageFirst = 0;
    }
}

/****************************************************
 *
 * Browser Display
 *
 ****************************************************/
bool BrowserDisplay::FDraw(void)
{
    AssertThis(0);

    PGraphicsObject pgobPar;
    GraphicsObjectBlock gcb;
    long ithum;
    long ifrm;
    long cthum = _Cthum();

    _CalcIthumPageFirst();

    // Begin a new page
    _cfrmPageCur = 0;

    for (ifrm = 0; ifrm < _cfrm; ifrm++)
    {
        ithum = _ithumPageFirst + ifrm;
        // Release the previouly attached thum from this frame
        _ReleaseThumFrame(ifrm);

        pgobPar = vapp.Pkwa()->PgobFromHid(_kidFrmFirst + ifrm);
        if (pvNil == pgobPar)
            goto LContinue;
        Assert(pgobPar->FIs(kclsKidspaceGraphicObject), "Invalid class");

        if (ithum >= cthum)
        {
            // Render invisible
            ((PKidspaceGraphicObject)pgobPar)->FChangeState(kstBrowserInvisible); // Ignore error
            _FClearHelp(ifrm);                                  // Clear rollover help
            continue;
        }

        // Get next gob from list
        if (!_FSetThumFrame(ithum, pgobPar))
            goto LContinue;

        if (ithum == _ithumSelect)
        {
            ((PKidspaceGraphicObject)pgobPar)->FChangeState(kstBrowserSelected);
        }
        else
        {
            ((PKidspaceGraphicObject)pgobPar)->FChangeState(kstBrowserEnabled);
        }
    LContinue:
        if (ithum < cthum)
            _cfrmPageCur++;
    }

    // Update page number
    if (pvNil != _ptgobPage)
    {
        long pagen;
        long cpage;
        String stn;
        String stnT;
        pagen = (_cfrm == 0) ? 0 : (_ithumPageFirst / _cfrm);
        cpage = ((cthum - 1) / _cfrm) + 1;
        _pstdio->GetStnMisc(idsBrowserPage, &stnT);
        stn.FFormat(&stnT, pagen + 1, cpage);
        _ptgobPage->SetText(&stn);
    }

    return fTrue;
}

/****************************************************
 *
 * Find a unique hid for the current frame
 *
 ****************************************************/
long BrowserDisplay::_KidThumFromIfrm(long ifrm)
{
    AssertBaseThis(0);
    long kidThum;

    if (_ithumPageFirst + ifrm == _ithumOverride)
        kidThum = _kidThumOverride;
    else
        kidThum = GraphicsObject::HidUnique();

    return kidThum;
}

/****************************************************
 *
 * Compute the pgob of the parent for frame ifrm
 *
 ****************************************************/
PGraphicsObject BrowserDisplay::_PgobFromIfrm(long ifrm)
{
    AssertBaseThis(0);
    PGraphicsObject pgob;
    pgob = vapp.Pkwa()->PgobFromHid(_kidFrmFirst + ifrm);
    if (pvNil == pgob)
        return pvNil;
    return pgob->PgobLastChild();
}

/****************************************************
 *
 * Set the state of the scroll arrows for the Display
 *
 ****************************************************/
void BrowserDisplay::_SetScrollState(void)
{
    AssertThis(0);

    PGraphicsObject pgob;
    long st = (_Cthum() <= _cfrm) ? kstBrowserInvisible : kstBrowserEnabled;

    pgob = vapp.Pkwa()->PgobFromHid(_kidControlFirst);
    if (pvNil != pgob)
    {
        Assert(pgob->FIs(kclsKidspaceGraphicObject), "Invalid class");
        if (!((PKidspaceGraphicObject)pgob)->FChangeState(st))
            Warn("Failed to change state Page Fwd button");
    }

    pgob = vapp.Pkwa()->PgobFromHid(_kidControlFirst + 1);
    if (pvNil != pgob)
    {
        Assert(pgob->FIs(kclsKidspaceGraphicObject), "Invalid class");
        if (!((PKidspaceGraphicObject)pgob)->FChangeState(st))
            Warn("Failed to change state Page Back button");
    }
}

/****************************************************
 *
 * Browser Command Handler : Browser Forward
 *
 ****************************************************/
bool BrowserDisplay::FCmdFwd(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    long cthumAdd;

    // Default _cthumScroll -> page scrolling
    if (ivNil == _cthumScroll)
        cthumAdd = _cfrm;
    else
        cthumAdd = _cthumScroll;

    // If either wrapping or there is more to see, increment first thumbnail index
    if (_fWrapScroll || (_ithumPageFirst + _cfrm < _Cthum()))
        _ithumPageFirst += cthumAdd;

    if (_ithumPageFirst >= _Cthum())
    {
        _ithumPageFirst = 0;
    }

    FDraw(); // Ignore failure

    return fTrue;
}

/****************************************************
 *
 * Browser Command Handler :
 * Set viewing page based on thumSelect == rglw[0]
 * and sid == rglw[1]
 * rglw[2] -> Hilite
 * rglw[3] -> Update Lists
 *
 ****************************************************/
bool BrowserDisplay::FCmdSelectThum(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    if (pcmd->rglw[3] != 0)
    {
        if (!_FUpdateLists())
            return fTrue;
    }

    if (pcmd->rglw[2] > 0)
        _ithumSelect = _IthumFromThum(pcmd->rglw[0], pcmd->rglw[1]);
    else
        _ithumSelect = -1;
    _ithumPageFirst = _ithumSelect - (_ithumSelect % _cfrm);

    _SetScrollState(); // Set the state of the scroll arrows
    FDraw();           // Ignore failure
    return fTrue;
}

/****************************************************
 *
 * Browser Command Handler : Browser Back
 * Scroll back one page in the browser
 *
 ****************************************************/
bool BrowserDisplay::FCmdBack(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    if (_ithumPageFirst == 0)
    {
        if (_fWrapScroll)
        {
            // Wrap back to the last page
            _ithumPageFirst = _Cthum() - (_Cthum() % _cfrm);
        }
    }
    else
    {
        // Normal non-wrap page scroll back
        if (ivNil == _cthumScroll)
            _ithumPageFirst -= _cfrmPageCur;
        else
            _ithumPageFirst -= _cthumScroll;
    }

    // FDraw updates _cfrmPageCur
    FDraw(); // Ignore failure
    return fTrue;
}

/****************************************************
 *
 * Browser Command Handler : Browser Frame Selected
 * (Thumbnail clicked)
 *
 * The script is expected to make the BrowserOK call
 * FCmdSelect does not exit
 *
 * pcmd->rglw[0] is browser id of thumb
 *
 ****************************************************/
bool BrowserDisplay::FCmdSelect(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    long ifrmSelect = pcmd->rglw[0] - _kidFrmFirst;

    _UnhiliteCurFrm();
    _ithumSelect = _ithumPageFirst + ifrmSelect;
    _FHiliteFrm(ifrmSelect);

    // Handle any derived class special actions (eg previews)
    _ProcessSelection();
    return fTrue;
}

/****************************************************
 *
 * Create Tgob's for any of the text based browsers
 * These will be destroyed when the browser exits
 * NOTE:: FCreateAllTgob() requires previous initialization
 * of the override parameters from BrowserDisplay::Init()
 *
 ****************************************************/
bool BrowserDisplay::FCreateAllTgob(void)
{
    AssertThis(0);

    long ifrm;
    long hid;
    PTextGraphicsObject ptgob;
    RC rcAbs;
    RC rcRel;

    for (ifrm = 0; ifrm < _cfrm; ifrm++)
    {
        if (_ithumPageFirst + ifrm == _ithumOverride)
            hid = _kidThumOverride;
        else
            hid = hidNil;

        ptgob = TextGraphicsObject::PtgobCreate(_kidFrmFirst + ifrm, _idsFont, tavTop, hid);
        if (pvNil == ptgob)
            return fFalse;
        ptgob->SetAlign(tahLeft);

        ptgob->GetPos(&rcAbs, &rcRel);
        rcAbs.Inset(_dxpFrmOffset, _dypFrmOffset);
        ptgob->SetPos(&rcAbs, &rcRel);
    }

    return fTrue;
}

/****************************************************
 *
 * Hilite frame
 *
 ****************************************************/
bool BrowserDisplay::_FHiliteFrm(long ifrmSelect)
{
    AssertThis(0);
    AssertIn(ifrmSelect, 0, _cfrm);
    PGraphicsObject pgob;

    // Hilite currently selected frame
    AssertIn(ifrmSelect, 0, _cfrmPageCur);
    pgob = vapp.Pkwa()->PgobFromHid(_kidFrmFirst + ifrmSelect);
    if (pvNil == pgob)
        return fFalse;

    Assert(pgob->FIs(kclsKidspaceGraphicObject), "Invalid class");
    if (!((PKidspaceGraphicObject)pgob)->FChangeState(kstBrowserSelected))
    {
        _ithumSelect = ivNil;
        return fFalse;
    }
    return fTrue;
}

/****************************************************
 *
 * Unhilite currently selected Frame
 *
 ****************************************************/
void BrowserDisplay::_UnhiliteCurFrm(void)
{
    AssertThis(0);
    PGraphicsObject pgob;
    long ifrmSelectOld = _ithumSelect - _ithumPageFirst;

    // Unhilite currently selected frame
    if ((_ithumPageFirst <= _ithumSelect) && (_ithumPageFirst + _cfrmPageCur > _ithumSelect))
    {
        pgob = vapp.Pkwa()->PgobFromHid(_kidFrmFirst + ifrmSelectOld);
        if (pvNil == pgob)
            return;
        Assert(pgob->FIs(kclsKidspaceGraphicObject), "Invalid class");
        ((PKidspaceGraphicObject)pgob)->FChangeState(kstBrowserEnabled); // Ignore failure
    }
}

/****************************************************
 *
 * Browser Command Handler : Browser Cancel
 * Exit without applying selection
 *
 ****************************************************/
bool BrowserDisplay::FCmdCancel(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    vpsndm->StopAll();
    Release(); // OK/Cancel common cleanup

    return fTrue;
}

/****************************************************
 *
 * Browser cleanup for OK & Cancel
 *
 ****************************************************/
void BrowserDisplay::Release(void)
{
    _CacheContext();

    // Minimize the cache size on low mem machines
    _SetCbPcrmMin();
    BrowserDisplay_PAR::Release();
}

/****************************************************
 *
 * Browser Command Handler : Browser Ok
 * Apply selection & exit
 *
 ****************************************************/
bool BrowserDisplay::FCmdOk(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    long sid;
    LegacyLong thumSelect;

    _pstdio->SetDisplayCast(fFalse);

    if (ivNil != _ithumSelect)
    {
        // Get Selection from virtual function
        _GetThumFromIthum(_ithumSelect, &thumSelect, &sid);

        // Apply the selection (could take awhile)
        vapp.BeginLongOp();
        _ApplySelection(thumSelect, sid);
        vapp.EndLongOp();
    }

    // Cleanup & Dismiss browser
    Release();

    return fTrue;
}

/****************************************************
 *
 * BrowserDisplay _CacheContext
 *
 ****************************************************/
void BrowserDisplay::_CacheContext(void)
{
    if (_pbrcn != pvNil)
        _pbrcn->ithumPageFirst = _ithumPageFirst;
}

/****************************************************

   Browser Lists
   Derived from the BrowserDisplay display class

 ****************************************************/

/****************************************************
 *
 * Create a browser list object
 *
 * Returns:
 *  A pointer to the view, else pvNil.
 *
 ****************************************************/
PBrowserList BrowserList::PbrwlNew(PResourceCache prca, long kidPar, long kidGlass)
{
    AssertPo(prca, 0);

    PBrowserList pbrwl;
    PKidspaceGraphicObject pgok;
    GraphicsObjectBlock gcb;

    if (!_FBuildGcb(&gcb, kidPar, kidGlass))
        return pvNil;

    if ((pbrwl = NewObj BrowserList(&gcb)) == pvNil)
        return pvNil;

    // Initialize the gok
    if (!pbrwl->_FInitGok(prca, kidGlass))
    {
        ReleasePpo(&pbrwl);
        return pvNil;
    }

    //
    // Stop the studio action button animation while
    // any browser is up.
    //
    pgok = (PKidspaceGraphicObject)vapp.Pkwa()->PgobFromHid(kidActorsActionBrowser);

    if ((pgok != pvNil) && pgok->FIs(kclsKidspaceGraphicObject))
    {
        Assert(pgok->FIs(kclsKidspaceGraphicObject), "Invalid class");
        pgok->FChangeState(kstFreeze);
    }

    return pbrwl;
}

/****************************************************
 *
 * Initialize a browser list object
 *
 * Returns:
 *  A pointer to the view, else pvNil.
 *
 * On Input,
 *	bws is the browser selection type
 *	thumSelect is the thumbnail to be hilited
 *
 ****************************************************/
bool BrowserList::FInit(PCommand pcmd, BrowserSelectionFlags bws, long thumSelect, long sidSelect, ChunkIdentification ckiRoot, ChunkTagOrType ctgContent, PStudio pstdio,
                 PBrowserListContext pbrcnl, bool fWrapScroll, long cthumScroll)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    long ithumDisplay;
    long ccrf = 1;
    long ithumSelect;
    bool fBuildGl;

    _bws = bws;

    _kidFrmFirst = pcmd->rglw[1];
    _cfrm = _CfrmCalc();

    // Initialize the state variables for the browser. This is required for
    // the creation of the tgobs beneath the call to _FCreateBuildThd below.
    // The call must be later followed by a call to BrowserDisplay::InitFromData().
    _InitStateVars(pcmd, pstdio, fWrapScroll, cthumScroll);

    if (pvNil == pbrcnl || pbrcnl->brwdid == 0 || pbrcnl->ckiRoot.cno != ckiRoot.cno)
    {
        fBuildGl = fTrue;

        // Cache the KidspaceGraphicObjectDescriptor's by first creating a
        // chunky resource manager
        Assert(pvNil == _pcrm, "Logic error releasing pcrm");
        _pcrm = ChunkyResourceManager::PcrmNew(ccrf);
        if (pvNil == _pcrm)
            goto LDismiss;

        if (!_FInitNew(pcmd, bws, thumSelect, ckiRoot, ctgContent))
        {
            goto LDismiss;
        }
        _cthumCD = _pglthd->IvMac();
    }
    else
    {
        // Reinitialize based on pbrcnl
        fBuildGl = fFalse;

        _cthumCD = pbrcnl->cthumCD;
        _pglthd = pbrcnl->pglthd;
        Assert(_cthumCD == _pglthd->IvMac(), "Logic error");
        _pglthd->AddRef();

        _pgst = pbrcnl->pgst;
        if (_pgst != pvNil)
            _pgst->AddRef();

        _pcrm = pbrcnl->pcrm;
        _pcrm->AddRef();
        for (long icrf = 0; icrf < _pcrm->Ccrf(); icrf++)
            mm_resource_cache_budget(mm_resource_manager_at(_pcrm->CoreManager(), icrf), kcbMaxCrm);

        // First thumbnail on display page is inherited
        _ithumPageFirst = pbrcnl->ithumPageFirst;

        // This will make sure that we build any TGOBs
        if (!_FCreateBuildThd(ckiRoot, ctgContent, fBuildGl))
            goto LDismiss;
    }

    // Context carryover
    Assert(_pbrcn == pvNil, "Lost BrowserContext");
    _pbrcn = pbrcnl;
    if (pvNil != pbrcnl)
    {
        _pbrcn->AddRef();
        pbrcnl->ckiRoot = ckiRoot;
        if (fBuildGl)
        {
            // Rebuilding the DynamicArray ->
            // Remove old context
            // Save new context later

            /* Release */
            ReleasePpo(&pbrcnl->pglthd);
            ReleasePpo(&pbrcnl->pgst);
            ReleasePpo(&pbrcnl->pcrm);
        }
    }

    // Virtual function - used, eg., by sound browser to include user sounds
    _FUpdateLists();

    ithumSelect = _IthumFromThum(thumSelect, sidSelect);
    if (fBuildGl)
    {
        // Display the selection if one exists
        if (ithumSelect != ivNil)
            ithumDisplay = ithumSelect;
        else
            ithumDisplay = _IthumFromThum(_thumDefault, _sidDefault);
    }
    else
    {
        // Display last page shown
        ithumDisplay = ivNil;
    }

    // Now initialize the display part of the browser.
    _InitFromData(pcmd, ithumSelect, ithumDisplay);

    vapp.DisableAccel();
    _fEnableAccel = fTrue;

    return fTrue;

LDismiss:
    return fFalse;
}

/****************************************************
 *
 * Initialization specific to the first time a list
 * browser is invoked
 *
 ****************************************************/
bool BrowserList::_FInitNew(PCommand pcmd, BrowserSelectionFlags bws, long thumSelect, ChunkIdentification ckiRoot, ChunkTagOrType ctgContent)
{
    AssertThis(0);

    // Selection type
    _bws = bws;

    // Set the display default
    _sidDefault = ((Application *)vpappb)->SidProduct();
    if (!vpappb->FGetProp(kpridBrwsDefaultThum, &_thumDefault))
    {
        Warn("couldn't get property kpridBrwsDefaultThum");
        _thumDefault = 0;
    }

    // Build the Thd
    if (!_FCreateBuildThd(ckiRoot, ctgContent))
    {
        return fFalse;
    }

    return fTrue;
}

/****************************************************
 *
 * Initialization
 * Called each time a browser is either first
 * instantiated or reinvoked.
 *
 * Each browser will have its own cache of gokd's.
 * The cache will vanish when the browser goes
 * away.
 *
 ****************************************************/
bool BrowserList::_FCreateBuildThd(ChunkIdentification ckiRoot, ChunkTagOrType ctgContent, bool fBuildGl)
{
    AssertThis(0);

    _fSinglePar = (ckiRoot.cno != cnoNil);
    _ckiRoot = ckiRoot;
    _ctgContent = ctgContent;

    if (fBuildGl)
    {
        //
        // Create the gl's
        //
        if (pvNil == (_pglthd = DynamicArray::PglNew(size(ThumbnailDescriptor), kglthdGrow)))
            return fFalse;
        _pglthd->SetMinGrow(kglthdGrow);
    }

    if (!_FGetContent(_pcrm, &ckiRoot, ctgContent, fBuildGl))
        goto LFail;

    if (_Cthum() == 0)
    {
        PushErc(ercSocNoThumbnails);
        return fFalse;
    }

    if (fBuildGl)
        _SortThd();

    return fTrue;
LFail:
    return fFalse;
}

/****************************************************
 *
 * BrowserList _FGetContent : Enum files & build the ThumbnailDescriptor
 *
 ****************************************************/
bool BrowserList::_FGetContent(PChunkyResourceManager pcrm, ChunkIdentification *pcki, ChunkTagOrType ctg, bool fBuildGl)
{
    AssertThis(0);

    bool fRet = fFalse;
    PBrowserContentList pbcl = pvNil;

    if (!fBuildGl)
        return fTrue;

    //
    // Enumerate the files & build the ThumbnailDescriptor
    //
    Assert(ctg != cnoNil || pcki->ctg == ctgNil, "Invalid browser call");

    pbcl = BrowserContentList::PbclNew(pcrm, pcki, ctg, _pglthd);
    if (pbcl == pvNil)
        goto LFail;

    /* We passed the pglthd and pgst in, so no need to get them back before
        releasing the BrowserContentListWithStrings */
    Assert(_pglthd->CactRef() > 1, "DynamicArray of THDs will be lost!");

    fRet = fTrue;
LFail:
    ReleasePpo(&pbcl);
    return fRet;
}

/****************************************************
 *
 * Get list selection from the ithum
 * Virtual function
 *
 ****************************************************/
void BrowserList::_GetThumFromIthum(long ithum, LegacyLong *pvthumSelect, long *psid)
{
    AssertThis(0);
    AssertIn(ithum, 0, _Cthum());
    AssertVarMem(psid);

    ThumbnailDescriptor thd{};

    if (_bws == kbwsIndex)
    {
        *psid = thd.tag.sid;
        *pvthumSelect = ithum;
        return;
    }

    _pglthd->Get(ithum, &thd);
    *psid = thd.tag.sid;

    switch (_bws)
    {
    case kbwsChid:
        Assert(thd.chid != chidNil, "Bogus sort order for ThumbnailDescriptor list");
        *pvthumSelect = static_cast<LegacyLong>(thd.chid);
        break;
    case kbwsCnoRoot:
        *pvthumSelect = static_cast<LegacyLong>(thd.tag.cno);
        break;
    default:
        Bug("Unhandled bws case");
    }

    return;
}

/****************************************************
 *
 * BrowserList _CacheContext for reentry into the browser
 *
 ****************************************************/
void BrowserList::_CacheContext(void)
{
    if (_pbrcn != pvNil)
    {
        PBrowserListContext pbrcnl = (PBrowserListContext)_pbrcn;

        Assert(pbrcnl->FIs(kclsBrowserListContext), "Bad context buffer");

        BrowserList_PAR::_CacheContext();

        if (pbrcnl->pglthd == pvNil)
        {
            Assert(pbrcnl->pgst == pvNil, "Inconsistent state");
            Assert(pbrcnl->pcrm == pvNil, "Inconsistent state");

            /* Copy */
            pbrcnl->pglthd = _pglthd;
            pbrcnl->pgst = _pgst;
            pbrcnl->pcrm = _pcrm;

            /* AddRef */
            pbrcnl->pglthd->AddRef();
            if (pbrcnl->pgst != pvNil)
                pbrcnl->pgst->AddRef();
            pbrcnl->pcrm->AddRef();
        }
        else
        {
            Assert(pbrcnl->pglthd == _pglthd, "Inconsistent state");
            Assert(pbrcnl->pgst == _pgst, "Inconsistent state");
            Assert(pbrcnl->pcrm == _pcrm, "Inconsistent state");
        }

        /* Munge */
        /* Should never fail, since we should never be growing */
        AssertDo(pbrcnl->pglthd->FSetIvMac(_cthumCD), "Tried to grow pglthd (bad) and failed (also bad)");
        if (pbrcnl->pgst != pvNil)
        {
            long istn;

            istn = pbrcnl->pgst->IstnMac();
            while (istn > _cthumCD)
                pbrcnl->pgst->Delete(--istn);
        }
        for (long icrf = 0; icrf < _pcrm->Ccrf(); icrf++)
            mm_resource_cache_budget(mm_resource_manager_at(_pcrm->CoreManager(), icrf), kcbMaxCrm);

        pbrcnl->cthumCD = _cthumCD;
    }
}

/****************************************************
 *
 * Sort the Thd gl by _bws
 * Uses bubble sort
 *
 ****************************************************/
void BrowserList::_SortThd(void)
{
    AssertThis(0);

    long ithd;
    long jthd;
    LegacyLong *plwJ, *plwI;
    ThumbnailDescriptor thdi{};
    ThumbnailDescriptor thdj{};
    long sid;
    long jthdMin = 0;
    bool fSortBySid;

    if (_bws == kbwsIndex)
        return;

    switch (_bws)
    {
    case kbwsChid:
        Assert(size(thdj.chidThum) == size(LegacyLong), "Bad pointer cast");
        plwJ = (LegacyLong *)&thdj.chidThum;
        plwI = (LegacyLong *)&thdi.chidThum;
        fSortBySid = fFalse;
        break;
    case kbwsCnoRoot:
        Assert(size(thdj.tag.cno) == size(LegacyLong), "Bad pointer cast");
        plwJ = (LegacyLong *)&thdj.tag.cno;
        plwI = (LegacyLong *)&thdi.tag.cno;
        fSortBySid = fTrue;
        break;
    default:
        Bug("Illegal _bws value");
    }

    if (fSortBySid && _pglthd->IvMac() > 0)
    {
        _pglthd->Get(0, &thdi);
        sid = thdi.tag.sid;
    }
    for (ithd = 1; ithd < _pglthd->IvMac(); ithd++)
    {
        _pglthd->Get(ithd, &thdi);
        if (fSortBySid && thdi.tag.sid != sid)
        {
            sid = thdi.tag.sid;
            jthdMin = ithd;
        }

        for (jthd = jthdMin; jthd < ithd; jthd++)
        {
            _pglthd->Get(jthd, &thdj);
            if (*plwJ < *plwI)
                continue;

            // Allow products to share identical content
            // but only view it once
            if (*plwJ == *plwI)
            {
                long ithdT;
                ThumbnailDescriptor thdT{};
                if (pvNil != _pgst && thdi.ithd < _pgst->IvMac())
                {
                    Assert(thdi.ithd == ithd, "Logic error cleaning pgst");
                    _pgst->Delete(thdi.ithd);
                }

                for (ithdT = ithd + 1; ithdT < _pglthd->IvMac(); ithdT++)
                {
                    _pglthd->Get(ithdT, &thdT);
                    thdT.ithd--;
                    _pglthd->Put(ithdT, &thdT);
                }
#ifdef DEBUG
                // Note: Files for the current product was enumerated first.
                // This determines precedence.
                if (thdj.tag.sid == _sidDefault || thdi.tag.sid == _sidDefault)
                    Assert(thdj.tag.sid == _sidDefault, "Browser deleting the wrong duplicate");
#endif // DEBUG
                _pglthd->Delete(ithd);
                ithd--;
                break;
            }
            // Switch places
            _pglthd->Put(ithd, &thdj);
            _pglthd->Put(jthd, &thdi);
            _pglthd->Get(ithd, &thdi);
        }
    }
}

/****************************************************
 *
 * Get the index to the Thi for the given selection
 * Note: The selection thumSelect is a cno, chid, etc,
 * not an index into either pgl.
 *
 ****************************************************/
long BrowserList::_IthumFromThum(long thumSelect, long sidSelect)
{
    AssertThis(0);

    LegacyLong *plw;
    ThumbnailDescriptor thd{};

    if (thumSelect == ivNil)
        return ivNil;

    switch (_bws)
    {
    case kbwsIndex:
        return thumSelect;

    case kbwsChid:
        Assert(size(thd.chid) == size(LegacyLong), "Bad pointer cast");
        plw = (LegacyLong *)&thd.chid;
        break;

    case kbwsCnoRoot:
        Assert(size(thd.tag.cno) == size(LegacyLong), "Bad pointer cast");
        plw = (LegacyLong *)&thd.tag.cno;
        break;

    default:
        Assert(0, "Invalid _bws");
    }

    for (long ithd = 0; ithd < _pglthd->IvMac(); ithd++)
    {
        _pglthd->Get(ithd, &thd);
        if ((*plw == thumSelect) && (sidSelect == ksidInvalid || thd.tag.sid == sidSelect))
        {
            return ithd;
        }
    }

    Warn("Selection not available");
    return ivNil;
}

/****************************************************
 *
 * Sets the ith Gob as a child of the current frame
 * Advance the gob (thumbnail) index
 *
 ****************************************************/
bool BrowserList::_FSetThumFrame(long ithd, PGraphicsObject pgobPar)
{
    AssertThis(0);
    AssertPo(pgobPar, 0);

    ThumbnailDescriptor thd{};
    PKidspaceGraphicObject pgok;
    RC rcAbs;
    RC rcRel;
    long kidThum;

    // Associate the gob with the current frame
    _pglthd->Get(ithd, &thd);

    kidThum = _KidThumFromIfrm(_cfrmPageCur);
    pgok = vapp.Pkwa()->PgokNew(pgobPar, kidThum, thd.cno, _pcrm);
    if (pvNil == pgok)
        return fFalse;

    ((PGraphicsObject)pgok)->GetPos(&rcAbs, &rcRel);
    rcAbs.Offset(_dxpFrmOffset, _dypFrmOffset);
    ((PGraphicsObject)pgok)->SetPos(&rcAbs, &rcRel);

    return fTrue;
}

/****************************************************
 *
 * Release previous thum from frame ifrm
 * Assumes gob based.
 *
 ****************************************************/
void BrowserList::_ReleaseThumFrame(long ifrm)
{
    AssertThis(0);
    PGraphicsObject pgob;

    // Release previous gob associated with the current frame
    pgob = _PgobFromIfrm(ifrm);
    if (pvNil != pgob)
    {
        ReleasePpo(&pgob);
    }
}

/****************************************************
 *
 * BrowserContentList class routines
 *
 ****************************************************/
PBrowserContentList BrowserContentList::PbclNew(PChunkyResourceManager pcrm, ChunkIdentification *pckiRoot, ChunkTagOrType ctgContent, PDynamicArray pglthd, bool fOnlineOnly)
{
    PBrowserContentList pbcl;

    pbcl = NewObj BrowserContentList;
    if (pbcl == pvNil)
        return pvNil;

    if (!pbcl->_FInit(pcrm, pckiRoot, ctgContent, pglthd))
        ReleasePpo(&pbcl);

    return pbcl;
}

bool BrowserContentListWithStrings::_FInit(PChunkyResourceManager pcrm, ChunkIdentification *pckiRoot, ChunkTagOrType ctgContent, PStringTable_GST pgst, PDynamicArray pglthd)
{
    AssertNilOrPo(pgst, 0);

    if (pgst == pvNil)
    {
        if ((pgst = StringTable_GST::PgstNew()) == pvNil)
            goto LFail;
    }
    else
        pgst->AddRef();
    _pgst = pgst;

    if (!BrowserContentListWithStrings_PAR::_FInit(pcrm, pckiRoot, ctgContent, pglthd))
        goto LFail;

    return fTrue;
LFail:
    return fFalse;
}

bool BrowserContentList::_FInit(PChunkyResourceManager pcrm, ChunkIdentification *pckiRoot, ChunkTagOrType ctgContent, PDynamicArray pglthd)
{
    AssertNilOrPo(pcrm, 0);
    Assert(pckiRoot->ctg != ctgNil, "Bad ChunkIdentification");
    AssertNilOrPo(pglthd, 0);

    if (pglthd == pvNil)
    {
        if ((pglthd = DynamicArray::PglNew(size(ThumbnailDescriptor))) == pvNil)
            goto LFail;
    }
    else
        pglthd->AddRef();
    _pglthd = pglthd;

    _ctgRoot = pckiRoot->ctg;
    _cnoRoot = pckiRoot->cno;
    _ctgContent = ctgContent;
    _fDescend = _cnoRoot != cnoNil;
    Assert(!_fDescend || _ctgContent != ctgNil, "Bad initialization");

    if (!_FBuildThd(pcrm))
        goto LFail;

    return fTrue;
LFail:
    return fFalse;
}

PBrowserContentListWithStrings BrowserContentListWithStrings::PbclsNew(PChunkyResourceManager pcrm, ChunkIdentification *pckiRoot, ChunkTagOrType ctgContent, PDynamicArray pglthd, PStringTable_GST pgst, bool fOnlineOnly)
{
    PBrowserContentListWithStrings pbcls;

    pbcls = NewObj BrowserContentListWithStrings;
    if (pbcls == pvNil)
        goto LFail;

    if (!pbcls->_FInit(pcrm, pckiRoot, ctgContent, pgst, pglthd))
        ReleasePpo(&pbcls);

LFail:
    return pbcls;
}

/****************************************************
 *
 * Enumerate thumbnail files & create the ThumbnailDescriptor
 * (Thumbnail descriptor gl)
 *
 * Note: In the case of actions & views, this is one
 * entry.
 * Input: fBuildGl is false if only the pcrm requires
 * initialization; otherwise the _pglthd is built.
 *
 * Sort based on _bws (browser selection flag)
 *
 ****************************************************/
bool BrowserContentList::_FBuildThd(PChunkyResourceManager pcrm)
{
    AssertThis(0);
    AssertNilOrPo(pcrm, 0);

    long sid;
    ThumbnailFileEnumerator fnet;
    Filename fniThd;
    if (!fnet.FInit())
        return fFalse;

    while (fnet.FNext(&fniThd, &sid))
    {
        if (fniThd.Ftg() != kftgThumbDesc)
            continue;
        auto cache = OpenWorkingResourceCache(&fniThd, false, pcrm ? kcbMaxCrm : 0);
        if (!cache)
            continue;

        const auto chunks = mm_resource_cache_chunks(cache);
        MMU32 first;
        const int status = mm_browser_thumbnail_first(&chunks, _ctgRoot, _cnoRoot, &first);
        bool ok = status == MM_CHUNK_NOT_FOUND;
        if (status == MM_CHUNK_OK &&
            (!pcrm || mm_resource_manager_add_cache(pcrm->CoreManager(), cache, nullptr) == MM_STORAGE_OK))
        {
            struct Source
            {
                BrowserContentList *list;
                MMResourceCache *cache;
                long sid;
            } source = {this, cache, sid};
            ok = mm_browser_thumbnail_visit(&chunks, first, _fDescend ? _ctgContent : 0,
                [](void *context, MMU32 type, MMU32 number, MMU32 slot) -> int {
                    const auto source = static_cast<Source *>(context);
                    const ChildChunkIdentification child = {{type, number}, slot};
                    return source->list->_FAddGokdToThd(source->cache, source->sid, child);
                }, &source) != 0;
        }
        mm_resource_cache_release(cache);
        if (!ok)
            return fFalse;
    }
    return fTrue;
}

bool BrowserContentList::_FAddGokdToThd(MMResourceCache *cache, long sid, const ChildChunkIdentification &child)
{
    AssertThis(0);
    AssertVarMem(cache);
    MMBrowserThumbnail entry;
    if (!mm_browser_thumbnail_read(cache, child.cki.ctg, child.cki.cno, nullptr, &entry))
        return fFalse;

    ThumbnailDescriptor thd{};
    thd.tag.ctg = entry.type;
    if (_fDescend)
        thd.chid = entry.value;
    else
        thd.tag.cno = entry.value;

    Assert(thd.grfontMask == entry.type, "Font style browser broken");
    Assert(thd.grfont == entry.value, "Font style browser broken");

    thd.tag.sid = sid;
    thd.chidThum = child.chid;
    thd.cno = entry.graphic;
    thd.ithd = _pglthd->IvMac();
    return _pglthd->FInsert(thd.ithd, &thd);
}

bool BrowserContentListWithStrings::_FAddGokdToThd(MMResourceCache *cache, long sid,
                                                  const ChildChunkIdentification &child)
{
    AssertThis(0);
    AssertVarMem(cache);
    String stn;
    if (!ReadResourceName(cache, child.cki.ctg, child.cki.cno, &stn) || !_pgst->FAddStn(&stn))
        return fFalse;
    return BrowserContentListWithStrings_PAR::_FAddGokdToThd(cache, sid, child);
}

/****************************************************
 *
 * Enumerate thumbnail files
 *
 * Initialization
 *
 ****************************************************/
bool ThumbnailFileEnumerator::FInit(void)
{
    _archiveIndex = 0;
    _managedIndex = 0;
    _managedSid = 0;
    _legacyDone = false;
    AssertThis(0);

    FileType ftgThd = kftgThumbDesc;

    vapp.GetFniProduct(&_fniDirProduct); // look for ThumbnailDescriptor files in the product FIRST
    _fniDir = _fniDirProduct;
    _fniDirMSK = _fniDirProduct;
    _fInitMSKDir = fTrue;

    if (!_fniDirMSK.FUpDir(pvNil, ffniMoveToDir))
        return fFalse;
    if (!_fne.FInit(&_fniDir, &ftgThd, 1))
        return fFalse;
    _fInited = fTrue;
    return fTrue;
}

/****************************************************
 *
 * Enumerate thumbnail files
 *
 * Return the fni & (optionally) the sid
 * Note: _idir == 0 -> current product
 *
 ****************************************************/
bool ThumbnailFileEnumerator::FNext(Filename *pfni, long *psid)
{
    AssertThis(0);
    AssertPo(pfni, 0);
    AssertNilOrVarMem(psid);

    FileType ftgThd = kftgThumbDesc;
    FileType ftgDir = kftgDir;
    String stnProduct;

    if (!_fInited)
        return fFalse;

    // Return files from currently enumerated directory
    // Note: This returns files from current product before
    // initializing _fneDir
    if (_FNextFni(pfni, psid))
        return fTrue;

    if (_fInitMSKDir)
    {
        if (!_fneDir.FInit(&_fniDirMSK, &ftgDir, 1))
            return fFalse;
        _fInitMSKDir = fFalse;
    }

    while (!_legacyDone && _fneDir.FNextFni(&_fniDir))
    {
        _managedSid = 0;
        if (_fniDir.FSameDir(&_fniDirProduct)) // already enumerated
            continue;
        String name;
        LegacyLong sid;
        if (!_fniDir.FUpDir(&name, ffniNil) || !vptagm->FGetSid(&name, &sid) ||
            vptagm->SourceDirectory(sid) != TagSourceAccess::Legacy)
            continue;

        if (!_fne.FInit(&_fniDir, &ftgThd, 1)) // Initialize the file enumeration
            return fFalse;
        if (_FNextFni(pfni, psid))
            return fTrue;
    }

    _legacyDone = true;
    while (_managedIndex < vptagm->CSourceNames())
    {
        AssertDo(vptagm->FGetSourceSid(_managedIndex++, &_managedSid), "invalid source index");
        if (vptagm->SourceDirectory(_managedSid, &_fniDir) != TagSourceAccess::Available)
            continue;
        _archiveIndex = 0;
        if (vptagm->HasArchiveSource(_managedSid))
        {
            if (_FNextFni(pfni, psid))
                return true;
            continue;
        }
        if (!_fne.FInit(&_fniDir, &ftgThd, 1))
            return fFalse;
        if (_FNextFni(pfni, psid))
            return fTrue;
    }
    return fFalse; // all done
}

/****************************************************
 *
 * Gets the file from the current ThumbnailFileEnumerator enumeration
 * This uses the current fne.
 *
 ****************************************************/
bool ThumbnailFileEnumerator::_FNextFni(Filename *pfni, long *psid)
{
    AssertThis(0);
    String stnProduct;

    if (_managedSid && vptagm->HasArchiveSource(_managedSid))
    {
        if (psid)
            *psid = _managedSid;
        return vptagm->SourceArchive(_managedSid, kftgThumbDesc, _archiveIndex++, pfni);
    }

    Assert(_fniDir.Ftg() == kftgDir, "Logic error");
    if (pvNil != psid)
    {
        if (_managedSid)
        {
            *psid = _managedSid;
            return _fne.FNextFni(pfni);
        }
        if (!_fniDir.FUpDir(&stnProduct, ffniNil))
            return fFalse;
        LegacyLong sid;
        if (!vptagm->FGetSid(&stnProduct, &sid))
            return fFalse;
        *psid = sid;
    }

    return (_fne.FNextFni(pfni));
}

/****************************************************
 *
 * BrowserNamedList Initialization
 * -> BrowserList Initialization plus tgob creation
 *
 ****************************************************/
bool BrowserNamedList::FInit(PCommand pcmd, BrowserSelectionFlags bws, long thumSelect, long sidSelect, ChunkIdentification ckiRoot, ChunkTagOrType ctgContent, PStudio pstdio,
                 PBrowserListContext pbrcnl, bool fWrapScroll, long cthumScroll)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    if (!BrowserNamedList_PAR::FInit(pcmd, bws, thumSelect, sidSelect, ckiRoot, ctgContent, pstdio, pbrcnl, fWrapScroll,
                         cthumScroll))
    {
        return fFalse;
    }

    if (!FCreateAllTgob())
        return fFalse;
    return fTrue;
}

/****************************************************
 *
 * Build the thd
 *
 ****************************************************/
bool BrowserNamedList::_FGetContent(PChunkyResourceManager pcrm, ChunkIdentification *pcki, ChunkTagOrType ctg, bool fBuildGl)
{
    AssertThis(0);

    bool fRet = fFalse;
    PBrowserContentListWithStrings pbcls = pvNil;

    if (!fBuildGl)
    {
        return fTrue;
    }

    if (pvNil == (_pgst = StringTable_GST::PgstNew(0)))
        goto LFail;

    //
    // Enumerate the files & build the ThumbnailDescriptor
    //
    Assert(ctg != cnoNil || pcki->ctg == ctgNil, "Invalid browser call");

    pbcls = BrowserContentListWithStrings::PbclsNew(pcrm, pcki, ctg, _pglthd, _pgst);
    if (pbcls == pvNil)
        goto LFail;

    /* We passed the pglthd and pgst in, so no need to get them back before
        releasing the BrowserContentListWithStrings */
    Assert(_pglthd->CactRef() > 1, "DynamicArray of THDs will be lost!");
    Assert(_pgst->CactRef() > 1, "StringTable_GST will be lost!");

    fRet = fTrue;
LFail:
    ReleasePpo(&pbcls);
    return fRet;
}

/****************************************************
 *
 * Removes the text from the unused tgob
 *
 ****************************************************/
void BrowserNamedList::_ReleaseThumFrame(long ifrm)
{
    AssertThis(0);
    AssertIn(ifrm, 0, _cfrm);

    String stn;
    PGraphicsObject pgob;

    pgob = _PgobFromIfrm(ifrm);
    if (pvNil != pgob)
    {
        stn.SetNil();
        ((PTextGraphicsObject)pgob)->SetText(&stn);
    }

    // The BrowserNamedList class retains the tgob while the browser is up
}

/****************************************************
 *
 * Sets the ith text item in the child of the
 * current frame
 *
 ****************************************************/
bool BrowserNamedList::_FSetThumFrame(long ithd, PGraphicsObject pgobPar)
{
    AssertThis(0);
    AssertIn(ithd, 0, _pglthd->IvMac());
    AssertPo(pgobPar, 0);

    PTextGraphicsObject ptgob;
    String stnLabel;
    ThumbnailDescriptor thd{};

    _pglthd->Get(ithd, &thd);
    _pgst->GetStn(thd.ithd, &stnLabel);
    ptgob = (PTextGraphicsObject)(pgobPar->PgobFirstChild());

    Assert(pvNil != ptgob, "No TextGraphicsObject for the text");
    if (pvNil != ptgob)
        ptgob->SetText(&stnLabel);

    return fTrue;
}

/****************************************************
 *
 * Browser Command Handler : Browser Ok
 * Apply selection & exit
 *
 ****************************************************/
bool BrowserNamedList::FCmdOk(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    if (ivNil == _ithumSelect)
    {
        auto view = static_cast<PMovieView>(_pstdio->Pmvie()->PddgGet(0));
        view->SetTagTool(nullptr);
    }

    if (BrowserDisplay::FCmdOk(pcmd))
    {
        //
        // Stop any playing sounds in a sound browser.  We do
        // not stop playing sounds in non-sound browsers,
        // because the selection sound may be playing.
        //
        vpsndm->StopAll();
        return fTrue;
    }

    return fFalse;
}

/****************************************************
 *
 * Create a BRoWser Music Sound object
 *
 ****************************************************/
PBrowserMusic BrowserMusic::PbrwmNew(PResourceCache prca, long kidGlass, long sty, PStudio pstdio)
{
    AssertPo(prca, 0);
    AssertPo(pstdio, 0);

    PBrowserMusic pbrwm;
    GraphicsObjectBlock gcb;

    if (!_FBuildGcb(&gcb, kidBackground, kidGlass))
        return pvNil;

    if ((pbrwm = NewObj BrowserMusic(&gcb)) == pvNil)
        return pvNil;

    // Initialize the gok
    if (!pbrwm->_FInitGok(prca, kidGlass))
    {
        ReleasePpo(&pbrwm);
        return pvNil;
    }

    pbrwm->_sty = sty;
    pbrwm->_pstdio = pstdio;
    if (!pstdio->Pmvie()->FEnsureAutosave(&pbrwm->_resources))
    {
        ReleasePpo(&pbrwm);
        return pvNil;
    }

    pbrwm->_ptgobPage = TextGraphicsObject::PtgobCreate(kidBrowserPageNum, idsBrwsPageFont, tavCenter);
    return pbrwm;
}

/****************************************************
 *
 * Add all of the sounds of the movie from _resources
 * to the current BrowserList lists:
 *	pglthd, pgst
 *
 * Used at initialization time by both the BrowserImportSound and
 * the BrowserMusic classes.
 *
 * It is assumed that initialization has created
 * (if empty) lists at this point.
 *
 ****************************************************/
bool BrowserMusic::_FUpdateLists(void)
{
    AssertThis(0);

    String stn;
    ThumbnailDescriptor thd{};
    long ithd;
    long ithdOld;
    ChunkIdentification cki;
    TAG tag;
    PMovieSoundMSND pmsnd = pvNil;
    const auto chunks = mm_resource_cache_chunks(_resources);
    MMU32 first;
    const int status = mm_chunk_find(&chunks, kctgMsnd, 0, &first);
    if (status != MM_CHUNK_OK && status != MM_CHUNK_NOT_FOUND)
        return fFalse;

    // Enum through current movie for user sounds
    // For each	one, extend the lists to include the new sound

    for (MMU32 row = first; row < chunks.count; ++row)
    {
        MMChunkEntry entry;
        if (mm_chunk_at(&chunks, row, &entry) != MM_CHUNK_OK)
            return fFalse;
        if (entry.type != kctgMsnd)
            break;
        cki = {kctgMsnd, entry.number};
        tag.sid = ksidUseCrf; // Non-CD-loaded content
        tag.cache = _resources;
        tag.ctg = kctgMsnd;
        tag.cno = cki.cno;

        // Read the msnd chunk and continue if sty's do not match
        pmsnd = EngineSound::Fetch(&tag);
        if (pvNil == pmsnd)
            goto LNext;

        // Don't add user sounds multiple times on mult reinstantiations
        if (_FSndListed(cki.cno, &ithdOld))
        {
            if (EngineSound::Valid(pmsnd))
                goto LNext;
            // Remove invalid snds from the lists
            _pglthd->Delete(ithdOld);
            _pgst->Delete(ithdOld);
            for (ithd = ithdOld; ithd < _pglthd->IvMac(); ithd++)
            {
                _pglthd->Get(ithd, &thd);
                thd.ithd--;
                _pglthd->Put(ithd, &thd);
            }
            goto LNext;
        }

        if (_sty != EngineSound::Style(pmsnd))
            goto LNext;

        if (!EngineSound::Valid(pmsnd))
            goto LNext;

        if (!ReadResourceName(_resources, kctgMsnd, cki.cno, &stn))
            goto LNext;

        if (!_FAddThd(&stn, &cki))
            goto LNext;

    LNext:
        mm_sound_owner_release(pmsnd);
    }
    return fTrue;
}

/****************************************************
 *
 * Test to see if a sound is already in the lists
 *
 ****************************************************/
bool BrowserMusic::_FSndListed(ChunkNumber cno, long *pithd)
{
    AssertBaseThis(0);

    long ithd;
    ThumbnailDescriptor *pthd;

    for (ithd = _cthumCD; ithd < _pglthd->IvMac(); ithd++)
    {
        pthd = (ThumbnailDescriptor *)_pglthd->QvGet(ithd);
        if (pthd->tag.cno == cno)
        {
            if (pvNil != pithd)
                *pithd = ithd;
            return fTrue;
        }
    }
    return fFalse;
}

/****************************************************
 *
 * Extend the BrowserList lists
 *
 ****************************************************/
bool BrowserMusic::_FAddThd(String *pstn, ChunkIdentification *pcki)
{
    AssertBaseThis(0);
    ThumbnailDescriptor thd{};

    if (!_pgst->FAddStn(pstn))
        return fFalse;
    ;

    thd.tag.sid = ksidUseCrf;
    thd.tag.cache = _resources;
    thd.tag.ctg = pcki->ctg;
    thd.tag.cno = pcki->cno;
    thd.cno = cnoNil;       // unused
    thd.chidThum = chidNil; // unused
    thd.ithd = _pglthd->IvMac();
    if (!_pglthd->FAdd(&thd))
        goto LFail1;

    return fTrue;
LFail1:
    _pgst->Delete(_pgst->IstnMac() - 1);
    return fFalse;
}

struct BrowserMusic::SoundBrowserHost : DocumentStorageHost
{
    BrowserMusic &browser;
    Filename *file;
    PMovieView view = nullptr;
    PFileObject soundFile = nullptr;
    const MMStudioSoundBrowserServices services{this, mm_tag_local_cache_services(), Call};

    explicit SoundBrowserHost(BrowserMusic &browser, Filename *file = nullptr)
        : DocumentStorageHost(nullptr), browser(browser), file(file) {}
    ~SoundBrowserHost() { ReleasePpo(&soundFile); }

    static int Call(void *context, MMStudioSoundBrowserEffect effect, MMStudioSoundBrowserRequest *request)
    {
        static_assert(stySfx == (int)MM_SOUND_STYLE_EFFECT && stySpeech == (int)MM_SOUND_STYLE_SPEECH &&
                          styMidi == (int)MM_SOUND_STYLE_MUSIC && ksidUseCrf == 0,
                      "Sound browser styles and local sound source");
        static const long buttons[] = {kidSoundsLooping, kidSoundsAttachToCell, kidSoundsPlayOnce};
        static const long browsers[] = {kidFXGlass, kidSpeechGlass, kidMidiGlass};
        static const long imports[] = {kidBrwsImportFX, kidBrwsImportSpeech, kidBrwsImportMidi};
        auto &host = *static_cast<SoundBrowserHost *>(context);
        auto &browser = host.browser;
        if (effect == MM_STUDIO_SOUND_BROWSER_BUSY && !request->value)
        {
            auto pending = host.exception;
            const int status = host.Guard([] { vpappb->EndLongOp(); return 1; });
            if (pending)
                host.exception = pending;
            return status;
        }
        return host.Guard([&]() -> int {
            switch (effect)
            {
            case MM_STUDIO_SOUND_BROWSER_FIND_VIEW:
                host.view = static_cast<PMovieView>(browser._pstdio->Pmvie()->PddgGet(0));
                return host.view != nullptr;
            case MM_STUDIO_SOUND_BROWSER_ENSURE_CACHE:
                return browser._pstdio->Pmvie()->FEnsureAutosave(&request->resources);
            case MM_STUDIO_SOUND_BROWSER_READ_BUTTON:
            {
                auto button = static_cast<PKidspaceGraphicObject>(vpapp->Pkwa()->PgobFromHid(buttons[request->value]));
                if (!button || !button->FIs(kclsKidspaceGraphicObject))
                    return MM_STUDIO_SOUND_BUTTON_MISSING;
                request->button = button;
                return button->Sno() == kstSelected ? MM_STUDIO_SOUND_BUTTON_SELECTED : MM_STUDIO_SOUND_BUTTON_IDLE;
            }
            case MM_STUDIO_SOUND_BROWSER_QUEUE_PLAY_ONCE:
                vpcex->EnqueueCid(cidClicked, static_cast<PKidspaceGraphicObject>(request->button), pvNil, pvNil);
                break;
            case MM_STUDIO_SOUND_BROWSER_SET_TOOL_TAG:
            {
                TAG tag;
                TagFromCore(&tag, request->tag);
                host.view->SetTagTool(&tag);
                break;
            }
            case MM_STUDIO_SOUND_BROWSER_FETCH:
            {
                TAG tag;
                TagFromCore(&tag, request->tag);
                request->preview.sound = request->resources ? EngineSound::Fetch(request->resources, tag.ctg, tag.cno)
                                                            : EngineSound::Fetch(&tag);
                return request->preview.sound != nullptr;
            }
            case MM_STUDIO_SOUND_BROWSER_PLAY_PREVIEW: mm_kauai_movie_sound_play(vpsndm, &request->preview); break;
            case MM_STUDIO_SOUND_BROWSER_BUSY: vpappb->BeginLongOp(); break;
            case MM_STUDIO_SOUND_BROWSER_COPY:
                return browser._pstdio->Pmvie()->FCopyMsndFromCrf(request->resources, request->tag.number,
                                                                 &request->tag.number);
            case MM_STUDIO_SOUND_BROWSER_HIGHLIGHT_COPY:
                vpcex->EnqueueCid(cidBrowserSelectThum, vpappb->PcmhFromHid(browsers[request->style - MM_SOUND_STYLE_EFFECT]),
                                  pvNil, request->tag.number, request->tag.sid, 1, 1);
                break;
            case MM_STUDIO_SOUND_BROWSER_IMPORT_FILE:
                host.soundFile = FileObject::PfilOpen(host.file);
                return host.soundFile && browser._pstdio->Pmvie()->FCopySndFileToMvie(host.soundFile, request->style,
                                                                                      &request->tag.number);
            case MM_STUDIO_SOUND_BROWSER_ADD_FILE_ENTRY:
            {
                String name;
                ChunkIdentification chunk{request->tag.type, request->tag.number};
                host.file->GetLeaf(&name);
                if (!browser._FAddThd(&name, &chunk))
                    return 0;
                Command command{};
                command.rglw[0] = request->tag.number;
                command.rglw[1] = request->tag.sid;
                command.rglw[2] = 1; // Highlight the entry already added above.
                return browser.FCmdSelectThum(&command);
            }
            case MM_STUDIO_SOUND_BROWSER_OPEN_MOVIE:
                request->resources = OpenWorkingResourceCache(host.file, false);
                return request->resources != nullptr;
            case MM_STUDIO_SOUND_BROWSER_REPORT_OPEN_FAILURE:
                EngineMovieHost::ReportOpenFailure(nullptr, request->value);
                return 0;
            case MM_STUDIO_SOUND_BROWSER_NO_MATCHING_SOUNDS: PushErc(ercSocNoKidSndsInMovie); return 0;
            case MM_STUDIO_SOUND_BROWSER_LAUNCH_IMPORT:
                vpcex->EnqueueCid(cidLaunchImport, pvNil, pvNil, imports[request->style - MM_SOUND_STYLE_EFFECT]);
                break;
            }
            return 1;
        });
    }
};

/****************************************************
 *
 * Process Browser Music Selection
 * Process selection from either main sound browser or
 * Import sound browser
 *
 ****************************************************/
void BrowserMusic::_ProcessSelection(void)
{
    AssertThis(0);
    LegacyLong thumSelect;
    long sid;
    _GetThumFromIthum(_ithumSelect, &thumSelect, &sid);
    SoundBrowserHost host(*this);
    mm_studio_sound_preview(sid, static_cast<ChunkNumber>(thumSelect), _resources, &host.services);
    host.Rethrow();
}

void BrowserMusic::_ApplySelection(long thumSelect, long sid)
{
    AssertThis(0);
    AssertPo(_pstdio->Pmvie(), 0);
    SoundBrowserHost host(*this);
    mm_studio_sound_choose(_sty, sid, static_cast<ChunkNumber>(thumSelect), &_resources, &host.services);
    host.Rethrow();
}

void BrowserImportSound::_ApplySelection(long thumSelect, long sid)
{
    AssertThis(0);
    AssertPo(_pstdio->Pmvie(), 0);
    SoundBrowserHost host(*this);
    mm_studio_sound_copy_choice(_sty, sid, static_cast<ChunkNumber>(thumSelect), _resources, &host.services);
    host.Rethrow();
}

/****************************************************
 *
 * Browser Command Handler : (For importing sounds)
 * This command will be generated following portfolio
 * execution
 *
 ****************************************************/
bool BrowserMusic::FCmdFile(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    Filename file;
    vapp.GetPortfolioDoc(&file);
    const auto type = file.Ftg();
    const auto kind = type == kftgWave ? MM_STUDIO_SOUND_FILE_WAVE :
                      type == kftgMidi ? MM_STUDIO_SOUND_FILE_MIDI : MM_STUDIO_SOUND_FILE_MOVIE;
    SoundBrowserHost host(*this, &file);
    mm_studio_sound_choose_file(_sty, kind, &host.services);
    host.Rethrow();
    return fTrue;
}

/****************************************************
 *
 * Browser Command Handler : (For deleting user snds)
 *
 ****************************************************/
bool BrowserMusic::FCmdDel(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    long sid;
    TAG tag;
    PMovieSoundMSND pmsnd;
    String stnErr;
    String stnSnd;
    PMovieView pmvu;

    if (_ithumSelect < _cthumCD)
        return fTrue; // CD Sounds cannot be deleted

    pmvu = (PMovieView)(_pstdio->Pmvie()->PddgGet(0));
    AssertPo(pmvu, 0);
    _pgst->GetStn(_ithumSelect, &stnSnd);

    // Display the sound name in the help topic.
    AssertDo(vapp.FGetStnApp(idsDeleteSound, &stnErr), "String not present");
    if (vapp.TModal(vapp.PcrmAll(), ktpcQuerySoundDelete, &stnErr, bkYesNo, kstidQuerySoundDelete, &stnSnd) != tYes)
    {
        return fTrue;
    }

    // Delete the midi or wave child chunk from the msnd
    // Invalidate the sound
    tag.sid = ksidUseCrf; // Non-CD-loaded content
    tag.cache = _resources;
    tag.ctg = kctgMsnd;
    LegacyLong thumSelect;
    _GetThumFromIthum(_ithumSelect, &thumSelect, &sid);
    tag.cno = static_cast<ChunkNumber>(thumSelect);

    pmsnd = EngineSound::Fetch(&tag);
    if (pvNil == pmsnd)
        return fTrue;

    if (!EngineSound::Invalidate(pmsnd))
        Warn("Error invalidating sound");
    mm_sound_owner_release(pmsnd);

    if (!_FUpdateLists())
    {
        Release(); // Release browser; labels might be wrong
        return fTrue;
    }

    if (_ithumPageFirst >= _pglthd->IvMac())
        _ithumPageFirst--;
    if (_ithumPageFirst < 0)
        _ithumPageFirst = 0;

    _ithumSelect = ivNil;

    // Clear the selection if deleted
    const auto &toolTag = pmvu->ToolTag();
    if (toolTag.sid == ksidUseCrf && toolTag.number == tag.cno)
    {
        pmvu->SetTagTool(nullptr);
    }
    else if (toolTag.sid != ksidInvalid)
    {
        // Show current cursor selection
        _ithumSelect = _IthumFromThum(toolTag.number, toolTag.sid);
    }

    _SetScrollState(); // Set the state of the scroll arrows
    mm_frame_sound_queue_stop(_pstdio->Pmvie()->SoundQueue());
    FDraw();
    return fTrue;
}

/****************************************************
 *
 * Create a browser text object
 *
 * Returns:
 *	A pointer to the object, else pvNil.
 *
 ****************************************************/
PBrowserText BrowserText::PbrwtNew(PResourceCache prca, long kidPar, long kidGlass)
{
    AssertPo(prca, 0);

    PBrowserText pbrwt;
    GraphicsObjectBlock gcb;

    if (!_FBuildGcb(&gcb, kidPar, kidGlass))
        return pvNil;

    if ((pbrwt = NewObj BrowserText(&gcb)) == pvNil)
        return pvNil;

    // Initialize the gok
    if (!pbrwt->_FInitGok(prca, kidGlass))
    {
        ReleasePpo(&pbrwt);
        return pvNil;
    }

    pbrwt->_pgst = pvNil;

    return pbrwt;
}

/****************************************************
 *
 * Set the Gst for BrowserText text
 *
 ****************************************************/
void BrowserText::SetGst(PStringTable_GST pgst)
{
    AssertThis(0);
    AssertPo(pgst, 0);

    ReleasePpo(&_pgst);

    _pgst = pgst;
    _pgst->AddRef();
}

/****************************************************
 *
 * Initialize BrowserText TextGraphicsObject & text
 *
 ****************************************************/
bool BrowserText::FInit(PCommand pcmd, long thumSelect, long thumDisplay, PStudio pstdio, bool fWrapScroll, long cthumScroll)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    BrowserDisplay::Init(pcmd, thumSelect, thumDisplay, pstdio, fWrapScroll, cthumScroll);

    //
    // Create the tgob's for each frame on the page
    //
    if (!FCreateAllTgob())
        return fFalse;

    vapp.DisableAccel();
    _fEnableAccel = fTrue;

    return fTrue;
}

/****************************************************
 *
 * Sets the ith text item in the child of the
 * current frame
 *
 ****************************************************/
bool BrowserText::_FSetThumFrame(long istn, PGraphicsObject pgobPar)
{
    AssertThis(0);
    AssertIn(istn, 0, _pgst->IvMac());
    AssertPo(pgobPar, 0);

    PTextGraphicsObject ptgob;
    String stnLabel;

    _pgst->GetStn(istn, &stnLabel);
    ptgob = (PTextGraphicsObject)(pgobPar->PgobFirstChild());

    Assert(pvNil != ptgob, "No TextGraphicsObject for the text");
    if (pvNil != ptgob)
    {
        Assert(ptgob->FIs(kclsTextGraphicsObject), "GraphicsObject isn't a TextGraphicsObject");
        if (ptgob->FIs(kclsTextGraphicsObject))
        {
            ptgob->SetText(&stnLabel);
            return fTrue;
        }
    }

    return fFalse;
}

/****************************************************
 *
 * Create a BRoWser ActioN object
 *
 * Returns:
 *  A pointer to the view, else pvNil.
 *
 ****************************************************/
PBrowserAction BrowserAction::PbrwaNew(PResourceCache prca)
{
    AssertPo(prca, 0);

    PBrowserAction pbrwa;
    PKidspaceGraphicObject pgok;
    GraphicsObjectBlock gcb;

    if (!_FBuildGcb(&gcb, kidBackground, kidActionGlass))
        return pvNil;

    if ((pbrwa = NewObj BrowserAction(&gcb)) == pvNil)
        return pvNil;

    // Initialize the gok
    if (!pbrwa->_FInitGok(prca, kidActionGlass))
    {
        ReleasePpo(&pbrwa);
        return pvNil;
    }

    //
    // Stop the action browser animation while the browser is up.
    //
    pgok = (PKidspaceGraphicObject)vapp.Pkwa()->PgobFromHid(kidActorsActionBrowser);

    if ((pgok != pvNil) && pgok->FIs(kclsKidspaceGraphicObject))
    {
        Assert(pgok->FIs(kclsKidspaceGraphicObject), "Invalid class");
        pgok->FChangeState(kstSelected);
    }

    pbrwa->_ptgobPage = TextGraphicsObject::PtgobCreate(kidBrowserPageNum, idsBrwsPageFont, tavCenter);
    return pbrwa;
}

/****************************************************
 *
 * Build the ape
 *
 ****************************************************/
bool BrowserAction::FBuildApe(PActor pactr)
{
    AssertThis(0);
    AssertPo(pactr, 0);

    ScopedBodyCostume cost;
    PKidspaceGraphicObject pgokFrame;
    RC rcRel;
    GraphicsObjectBlock gcb;

    if (!cost.FGet(pactr->Pbody()))
        return fFalse;
    pgokFrame = (PKidspaceGraphicObject)vapp.Pkwa()->PgobFromHid(kidBrwsActionPrev);
    Assert(pgokFrame->FIs(kclsKidspaceGraphicObject), "Invalid class");
    rcRel.Set(krelZero, krelZero, krelOne, krelOne);
    gcb.Set(kidBrwsActionPrev, pgokFrame, fgobNil, kginDefault, pvNil, &rcRel);
    _pape = ActorPreviewEntity::PapeNew(&gcb, pactr->Ptmpl(), &cost, pactr->AnidCur(), fTrue);
    if (pvNil == _pape)
        return fFalse;
    return fTrue;
}

/***************************************************************************
 *
 * Build the string table for actions prior to action initialization
 * Transfer the string table to BrowserAction
 *
 * NOTE:  The string table is built from the template as the code already
 * has action names cached on the hard drive for selected actors. The
 * string table is built for fast scrolling.
 *
 **************************************************************************/
bool BrowserAction::FBuildGst(PScene pscen)
{
    AssertThis(0);

    String stn;
    PTemplate ptmpl;
    long cactn;
    long iactn;
    PStringTable_GST pgst;

    Assert(pvNil != pscen && pvNil != pscen->PactrSelected(), "kidBrwsAction: Invalid actor");

    ptmpl = pscen->PactrSelected()->Ptmpl();
    Assert(pvNil != ptmpl, "Actor has no template");

    if (pvNil == (pgst = StringTable_GST::PgstNew(0)))
        return fFalse;

    cactn = mm_template_owner_state(ptmpl)->action_count;
    for (iactn = 0; iactn < cactn; iactn++)
    {
        const MMStringValue name = {stn.Pst(), sizeof(achar)};
        if (!mm_brender_template_action_name(ptmpl, iactn, &name))
            goto LFail;
        if (!pgst->FAddStn(&stn))
            goto LFail;
    }

    SetGst(pgst);
    ReleasePpo(&pgst);

    if (!FBuildApe(pscen->PactrSelected()))
        goto LFail;

    if (!mm_template_owner_has_flag(ptmpl, MM_TEMPLATE_TEXT))
        _pape->SetCustomView(BR_ANGLE_DEG(0.0), BR_ANGLE_DEG(-30.0), BR_ANGLE_DEG(0.0));

    return fTrue;

LFail:
    ReleasePpo(&pgst);
    return fFalse;
}

namespace
{
struct ActionPreviewHost : DocumentStorageHost
{
    PActorPreviewEntity preview;
    PActor actor;
    const MMStudioActionPreviewServices services{this, Call};

    ActionPreviewHost(PActorPreviewEntity preview, PActor actor = nullptr)
        : DocumentStorageHost(nullptr), preview(preview), actor(actor) {}

    static int Call(void *context, MMStudioActionPreviewEffect effect, long *value)
    {
        auto &host = *static_cast<ActionPreviewHost *>(context);
        return host.Guard([&]() -> int {
            switch (effect)
            {
            case MM_STUDIO_PREVIEW_SET_ACTION: return host.preview->FSetAction(*value);
            case MM_STUDIO_PREVIEW_SET_CYCLING: host.preview->SetCycleCels(*value != 0); break;
            case MM_STUDIO_PREVIEW_DISPLAY_CEL: return host.preview->FDisplayCel(*value);
            case MM_STUDIO_PREVIEW_CEL_COUNT:
            {
                LegacyLong count;
                if (!host.actor || !mm_brender_template_cel_count(host.actor->Ptmpl(), host.preview->Anid(), &count))
                    return 0;
                *value = count;
                break;
            }
            case MM_STUDIO_PREVIEW_IS_CYCLING: return host.preview->FIsCycleCels();
            case MM_STUDIO_PREVIEW_READ_CEL: *value = host.preview->Celn(); break;
            case MM_STUDIO_PREVIEW_UNKNOWN_STEP: Bug("Unimplemented Change Cel kid"); break;
            }
            return 1;
        });
    }
};
}

/****************************************************
 *
 * Process Browser Action Selection
 *
 ****************************************************/
void BrowserAction::_ProcessSelection(void)
{
    AssertThis(0);
    ActionPreviewHost host(_pape);
    mm_studio_preview_action(_ithumSelect, &_celnStart, &host.services);
    host.Rethrow();
}

/****************************************************
 *
 * Browser Command Handler : Change cel (action brws)
 * pcmd->rglw[0] = kid of the forward or back button
 *
 ****************************************************/
bool BrowserAction::FCmdChangeCel(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    static_assert(kidBrowserActionFwdCel == MM_STUDIO_ACTION_CEL_FORWARD &&
                      kidBrowserActionBackCel == MM_STUDIO_ACTION_CEL_BACK,
                  "Action browser cel buttons");
    auto movie = _pstdio->Pmvie();
    auto scene = movie ? movie->Pscen() : nullptr;
    ActionPreviewHost host(_pape, scene ? scene->PactrSelected() : nullptr);
    mm_studio_step_action_cel(pcmd->rglw[0], &_celnStart, &host.services);
    host.Rethrow();
    return fTrue;
}

/****************************************************
 *
 * Create a BRoWser Import object
 * 		(A browser on top of a sound browser)
 * Returns:
 *  A pointer to the view, else pvNil.
 *
 ****************************************************/
PBrowserImportSound BrowserImportSound::PbrwiNew(PResourceCache prca, long kidGlass, long sty)
{
    AssertPo(prca, 0);

    PBrowserImportSound pbrwi;
    GraphicsObjectBlock gcb;

    if (!_FBuildGcb(&gcb, kidBackground, kidGlass))
        return pvNil;

    if ((pbrwi = NewObj BrowserImportSound(&gcb)) == pvNil)
        return pvNil;

    // Initialize the gok
    if (!pbrwi->_FInitGok(prca, kidGlass))
    {
        ReleasePpo(&pbrwi);
        return pvNil;
    }

    pbrwi->_sty = sty;
    pbrwi->_ptgobPage = TextGraphicsObject::PtgobCreate(kidImportPageNum, idsBrwsPageFont, tavCenter);
    return pbrwi;
}

/***************************************************************************
 *
 * Initialize the BrowserImportSound	 (Import Browser)
 *
 **************************************************************************/
bool BrowserImportSound::FInit(PCommand pcmd, ChunkIdentification ckiRoot, PStudio pstdio)
{
    AssertBaseThis(0);

    Filename fni;

    _pstdio = pstdio;
    //
    // Create the gl's
    //
    if (pvNil == (_pglthd = DynamicArray::PglNew(size(ThumbnailDescriptor), kglthdGrow)))
        return fFalse;
    _pglthd->SetMinGrow(kglthdGrow);

    if (pvNil == (_pgst = StringTable_GST::PgstNew(0)))
        return fFalse;

    _ckiRoot = ckiRoot;
    _bws = kbwsCnoRoot;

    // Fill the lists with sounds from the portfolio movie
    vapp.GetPortfolioDoc(&fni);
    _resources = OpenWorkingResourceCache(&fni, false);
    if (pvNil == _resources)
        goto LFail;
    if (!_FUpdateLists()) // to include sounds from the selected movie
        goto LFail;

    BrowserDisplay::Init(pcmd, ivNil, ivNil, pstdio, fTrue);
    if (!FCreateAllTgob())
        goto LFail;

    return fTrue;

LFail:
    return fFalse;
}

/****************************************************
 *
 * Create a BRoWser Prop/Actor object
 *
 * Returns:
 *  A pointer to the view, else pvNil.
 *
 ****************************************************/
PBrowserPropActor BrowserPropActor::PbrwpNew(PResourceCache prca, long kidGlass)
{
    AssertPo(prca, 0);

    PBrowserPropActor pbrwp;
    GraphicsObjectBlock gcb;

    if (!_FBuildGcb(&gcb, kidBackground, kidGlass))
        return pvNil;

    if ((pbrwp = NewObj BrowserPropActor(&gcb)) == pvNil)
        return pvNil;

    // Initialize the gok
    if (!pbrwp->_FInitGok(prca, kidGlass))
    {
        ReleasePpo(&pbrwp);
        return pvNil;
    }

    pbrwp->_ptgobPage = TextGraphicsObject::PtgobCreate(kidBrowserPageNum, idsBrwsPageFont, tavCenter);
    return pbrwp;
}

/****************************************************
 *
 * Create a BRoWser Background object
 *
 * Returns:
 *  A pointer to the view, else pvNil.
 *
 ****************************************************/
PBrowserBackground BrowserBackground::PbrwbNew(PResourceCache prca)
{
    AssertPo(prca, 0);

    PBrowserBackground pbrwb;
    GraphicsObjectBlock gcb;

    if (!_FBuildGcb(&gcb, kidBackground, kidSettingsGlass))
        return pvNil;

    if ((pbrwb = NewObj BrowserBackground(&gcb)) == pvNil)
        return pvNil;

    // Initialize the gok
    if (!pbrwb->_FInitGok(prca, kidSettingsGlass))
    {
        ReleasePpo(&pbrwb);
        return pvNil;
    }

    pbrwb->_ptgobPage = TextGraphicsObject::PtgobCreate(kidBrowserPageNum, idsBrwsPageFont, tavCenter);
    return pbrwb;
}

/****************************************************
 *
 * Background's virtual FCmdCancel
 *
 ****************************************************/
bool BrowserBackground::FCmdCancel(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    AssertVarMem(_pstdio);

    PMovieView pmvu;

    // Update the tool
    pmvu = (PMovieView)(_pstdio->Pmvie()->PddgActive());
    AssertPo(pmvu, 0);
    pmvu->SetTool(toolDefault);

    // Update the UI
    _pstdio->Pmvie()->Pmcc()->ChangeTool(toolDefault);

    if ((vpappb->GrfcustCur() & fcustCmd) && (_pstdio->Pmvie()->Cscen() == 0))
        _pstdio->SetDisplayCast(fTrue);
    else
        _pstdio->SetDisplayCast(fFalse);
    return BrowserBackground_PAR::FCmdCancel(pcmd);
}

/****************************************************
 *
 * Set the size of the pcrm
 *
 ****************************************************/
void BrowserList::_SetCbPcrmMin(void)
{
    AssertThis(0);
    long dwTotalPhys;
    long dwAvailPhys;

    // If short on memory, pull in the cache
    ((Application *)vpappb)->MemStat(&dwTotalPhys, &dwAvailPhys);
    if (dwTotalPhys > kdwTotalPhysLim && dwAvailPhys > kdwAvailPhysLim)
        return;

    if (pvNil != _pcrm)
    {
        for (long icrf = 0; icrf < _pcrm->Ccrf(); icrf++)
        {
            mm_resource_cache_budget(mm_resource_manager_at(_pcrm->CoreManager(), icrf), 0);
        }
    }
}

/****************************************************
 *
 * Create a BRoWser Camera object
 *
 * Returns:
 *  A pointer to the view, else pvNil.
 *
 ****************************************************/
PBrowserCamera BrowserCamera::PbrwcNew(PResourceCache prca)
{
    AssertPo(prca, 0);

    PBrowserCamera pbrwc;
    GraphicsObjectBlock gcb;

    if (!_FBuildGcb(&gcb, kidBackground, kidCameraGlass))
        return pvNil;

    if ((pbrwc = NewObj BrowserCamera(&gcb)) == pvNil)
        return pvNil;

    // Initialize the gok
    if (!pbrwc->_FInitGok(prca, kidCameraGlass))
    {
        ReleasePpo(&pbrwc);
        return pvNil;
    }

    pbrwc->_ptgobPage = TextGraphicsObject::PtgobCreate(kidBrowserPageNum, idsBrwsPageFont, tavCenter);
    return pbrwc;
}

/****************************************************
 *
 * Camera's virtual FCmdCancel
 *
 ****************************************************/
bool BrowserCamera::FCmdCancel(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    AssertVarMem(_pstdio);

    _pstdio->FinishCameraBrowser();

    return BrowserCamera_PAR::FCmdCancel(pcmd);
}

/****************************************************
 *
 * Create a BRoWser Roll Call object
 *
 ****************************************************/
PBrowserRollCall BrowserRollCall::PbrwrNew(PResourceCache prca, long kid)
{
    AssertPo(prca, 0);

    PBrowserRollCall pbrwr;
    GraphicsObjectBlock gcb;

    if (!_FBuildGcb(&gcb, kidBackground, kid))
        return pvNil;

    if ((pbrwr = NewObj BrowserRollCall(&gcb)) == pvNil)
        return pvNil;

    // Initialize the gok
    if (!pbrwr->_FInitGok(prca, kid))
    {
        ReleasePpo(&pbrwr);
        return pvNil;
    }

    return pbrwr;
}

/****************************************************
 *
 * Initialize a BRoWser Roll Call object
 *
 ****************************************************/
bool BrowserRollCall::FInit(PCommand pcmd, ChunkTagOrType ctgTmplThum, long ithumDisplay, PStudio pstdio)
{
    AssertThis(0);

    ThumbnailFileEnumerator fnet;
    Filename fniThd;
    if (!fnet.FInit())
        return fFalse;

    _ctg = ctgTmplThum;
    BrowserDisplay::Init(pcmd, ivNil, ithumDisplay, pstdio, fFalse, 1);

    _pcrm = ChunkyResourceManager::PcrmNew(1);
    if (!_pcrm)
        goto LFail;

    while (fnet.FNext(&fniThd))
    {
        if (fniThd.Ftg() != kftgThumbDesc)
            continue;
        auto cache = OpenWorkingResourceCache(&fniThd, false, kcbMaxCrm);
        if (!cache)
            goto LFail;
        if (mm_resource_manager_add_cache(_pcrm->CoreManager(), cache, nullptr) != MM_STORAGE_OK)
        {
            mm_resource_cache_release(cache);
            goto LFail;
        }

        const auto chunks = mm_resource_cache_chunks(cache);
        MMU32 first;
        const int status = mm_browser_thumbnail_first(&chunks, ctgTmplThum, cnoNil, &first);
        bool ok = status == MM_CHUNK_NOT_FOUND;
        if (status == MM_CHUNK_OK)
        {
            struct Source
            {
                PStudio studio;
                MMResourceCache *cache;
            } source = {pstdio, cache};
            ok = mm_browser_thumbnail_visit(&chunks, first, 0,
                [](void *context, MMU32 type, MMU32 number, MMU32) -> int {
                    const auto source = static_cast<Source *>(context);
                    MMBrowserThumbnail entry;
                    if (!mm_browser_thumbnail_read(source->cache, type, number, nullptr, &entry))
                        return fFalse;
                    if (!entry.has_graphic)
                    {
                        Warn("Actor content missing gokd");
                        return fTrue;
                    }
                    return source->studio->FAddCmg(entry.value, entry.graphic);
                }, &source) != 0;
        }
        mm_resource_cache_release(cache);
        if (!ok)
            goto LFail;
    }

    _fNoRepositionSel = fTrue;
    return fTrue;
LFail:
    Warn("Failed to initialize RollCall");
    return fFalse;
}

/****************************************************
 *
 * Update the RollCall : Select actor arid
 *
 ****************************************************/
bool BrowserRollCall::FUpdate(long arid, PStudio pstdio)
{
    AssertThis(0);
    long ithumDisplay;

    _pstdio = pstdio;
    _ithumSelect = ithumDisplay = _IthumFromArid(arid);

    // Define the index of the first thum on the page
    if (ithumDisplay != ivNil)
    {
        if (!_fNoRepositionSel || ithumDisplay < _ithumPageFirst || ithumDisplay >= _ithumPageFirst + _cfrm)
        {
            _ithumPageFirst = ithumDisplay;
        }
    }

    // Define the number of frames on the previous page and
    // account for wrap-around
    _SetScrollState(); // Set the state of the scroll arrows

    return FDraw();
}

/****************************************************
 *
 * Process Browser Roll Call Selection
 * As the RollCall Browsers do not have OK buttons,
 * the selection is applied now.
 *
 * NOTE: The RollCall scripts cannot generate FCmdOk
 * as that would abort the browser script out from
 * underneath the code.
 *
 ****************************************************/
void BrowserRollCall::_ProcessSelection(void)
{
    AssertThis(0);

    LegacyLong thumSelect;
    long sid;

    // Get Selection from virtual function
    _GetThumFromIthum(_ithumSelect, &thumSelect, &sid);

    // Apply the selection
    _ApplySelection(thumSelect, sid);
}

/****************************************************
 *
 * Browser Roll Call Cthum
 *
 ****************************************************/
long BrowserRollCall::_Cthum(void)
{
    AssertThis(0);
    Assert(_ctg == kctgPrth || _ctg == kctgTmth, "Invalid BrowserRollCall initialization");

    auto movie = _pstdio->Pmvie();
    return mm_movie_rollcall_browser_count(movie ? movie->ActorRollCall() : nullptr, _ctg == kctgPrth);
}

/****************************************************
 *
 * Ithum from AridSelect
 * (eg, find the thumbnail corresponding to the correct
 * copy of Billy)
 *
 ****************************************************/
long BrowserRollCall::_IthumFromArid(long aridSelect)
{
    AssertThis(0);
    auto movie = _pstdio->Pmvie();
    return mm_movie_rollcall_browser_thumbnail(movie ? movie->ActorRollCall() : nullptr, _ctg == kctgPrth, aridSelect);
}

/****************************************************
 *
 * Sets the ith Gob as a child of the current frame
 * Advance the gob (thumbnail) index
 *
 ****************************************************/
bool BrowserRollCall::_FSetThumFrame(long ithum, PGraphicsObject pgobPar)
{
    AssertThis(0);
    AssertIn(ithum, 0, _pstdio->Pmvie()->CmactrMac());
    AssertPo(pgobPar, 0);

    RC rcAbsPar;
    RC rcAbs;
    RC rcRel;
    String stnLabel;
    long stid;
    long cactRef;
    long arid;
    long iarid;
    TAG tag;
    String stn;
    long dxp;
    long dyp;

    // Associate the gob with the current frame
    iarid = mm_movie_rollcall_browser_row(_pstdio->Pmvie()->ActorRollCall(), _ctg == kctgPrth, ithum, nullptr);
    if (!_pstdio->Pmvie()->FGetArid(iarid, &arid, &stn, &cactRef, &tag))
        return fFalse;

    _pstdio->Pmvie()->FGetName(arid, &stnLabel);

    if (!_pstdio->Pmvie()->FIsIaridTdt(iarid))
    {
        PKidspaceGraphicObject pgok;
        ChunkNumber cno = _pstdio->CnoGokdFromCnoTmpl(tag.cno);
        long kidThum = _KidThumFromIfrm(_cfrmPageCur);
        pgok = vapp.Pkwa()->PgokNew(pgobPar, kidThum, cno, _pcrm);
        if (pvNil == pgok)
            return fFalse;

        // Note: The graphic is not the correct size
        ((PGraphicsObject)pgok)->GetPos(&rcAbs, &rcRel);
        pgobPar->GetPos(&rcAbsPar, pvNil);
        dxp = (rcAbs.Dxp() - rcAbsPar.Dxp()) / 2;
        dyp = (rcAbs.Dyp() - rcAbsPar.Dyp()) / 2;
        rcAbs.xpLeft += (_dxpFrmOffset - dxp);
        rcAbs.ypTop += (_dypFrmOffset - dyp);
        rcAbs.xpRight += (dxp - _dxpFrmOffset);
        rcAbs.ypBottom += (dyp - _dypFrmOffset);
        ((PGraphicsObject)pgok)->SetPos(&rcAbs, &rcRel);
    }
    else
    {
        PTextGraphicsObject ptgob;
        String stn = stnLabel;
        long cch = stn.Cch();
        long hidThum;

        // Display the text as the thumbnail
        hidThum = _KidThumFromIfrm(_cfrmPageCur);
        ptgob = TextGraphicsObject::PtgobCreate(_kidFrmFirst + _cfrmPageCur, _idsFont, tavCenter, hidThum);

        if (pvNil != ptgob)
        {
            ptgob->SetText(&stn);
        }
    }

    // Put the name in the global string registry for rollover help
    stid = (_ctg == kctgPrth) ? kstidProp : kstidActor;
    stid += _cfrmPageCur;
    return vapp.Pkwa()->Pstrg()->FPut(stid, &stnLabel);
}

/****************************************************
 *
 * Clear rollover help
 *
 ****************************************************/
bool BrowserRollCall::_FClearHelp(long ifrm)
{
    AssertThis(0);
    AssertIn(ifrm, 0, _cfrm);

    String stn;
    stn.SetNil();
    long stid = (_ctg == kctgPrth) ? kstidProp : kstidActor;
    stid += ifrm;
    return vapp.Pkwa()->Pstrg()->FPut(stid, &stn);
}

/****************************************************
 *
 * Release previous thum from frame ifrm
 * Assumes gob based.
 *
 ****************************************************/
void BrowserRollCall::_ReleaseThumFrame(long ifrm)
{
    AssertThis(0);
    AssertIn(ifrm, 0, _cfrm);
    PGraphicsObject pgob;

    // Release previous gob associated with the current frame
    pgob = _PgobFromIfrm(ifrm);
    if (pvNil != pgob)
    {
        ReleasePpo(&pgob);
    }
}

/****************************************************
 *
 * Browser Destructor
 *
 ****************************************************/
BrowserDisplay::~BrowserDisplay(void)
{
    AssertBaseThis(0);
    ReleasePpo(&_pbrcn);
    vpappb->FSetProp(kpridBrwsOverrideThum, -1);
    vpappb->FSetProp(kpridBrwsOverrideKidThum, -1);
}

/****************************************************
 *
 * Browser List Destructor
 *
 ****************************************************/
BrowserList::~BrowserList(void)
{
    AssertBaseThis(0);
    ReleasePpo(&_pglthd);
    ReleasePpo(&_pcrm);
    ReleasePpo(&_pgst);

    if (_fEnableAccel)
        vapp.EnableAccel();
}

/****************************************************
 *
 * Browser Text Destructor
 *
 ****************************************************/
BrowserText::~BrowserText(void)
{
    AssertBaseThis(0);
    ReleasePpo(&_pgst);

    if (_fEnableAccel)
        vapp.EnableAccel();
}

/****************************************************
 *
 * Browser RollCall Destructor
 *
 ****************************************************/
BrowserRollCall::~BrowserRollCall(void)
{
    AssertBaseThis(0);
    ReleasePpo(&_pcrm);
}

/****************************************************
 *
 * Browser Music Import Destructor
 *
 ****************************************************/
BrowserImportSound::~BrowserImportSound(void)
{
    AssertBaseThis(0);
    if (_resources)
        mm_resource_cache_release(_resources);
}

/****************************************************
 *
 * Browser Context Destructor
 *
 ****************************************************/
BrowserListContext::~BrowserListContext(void)
{
    AssertBaseThis(0);
    ReleasePpo(&pglthd);
    ReleasePpo(&pgst);
    ReleasePpo(&pcrm);
}

#ifdef DEBUG
/****************************************************

    Mark memory used by the BrowserContext

 ****************************************************/
void BrowserContext::MarkMem(void)
{
    AssertThis(0);
    BrowserContext_PAR::MarkMem();
}

/****************************************************

    Mark memory used by the BrowserListContext

 ****************************************************/
void BrowserListContext::MarkMem(void)
{
    AssertThis(0);
    MarkMemObj(pglthd);
    MarkMemObj(pgst);
    MarkMemObj(pcrm);
    BrowserListContext_PAR::MarkMem();
}

/****************************************************

    Mark memory used by the BrowserRollCall

 ****************************************************/
void BrowserRollCall::MarkMem(void)
{
    AssertThis(0);
    MarkMemObj(_pcrm);
    BrowserRollCall_PAR::MarkMem();
}

/****************************************************

    Mark memory used by the BrowserImportSound

 ****************************************************/
void BrowserImportSound::MarkMem(void)
{
    AssertThis(0);
    mm_resource_cache_mark(_resources);
    BrowserImportSound_PAR::MarkMem();
}

/****************************************************

    Mark memory used by the BrowserDisplay

 ****************************************************/
void BrowserDisplay::MarkMem(void)
{
    AssertThis(0);
    BrowserDisplay_PAR::MarkMem();
    MarkMemObj(_pbrcn);
}

/****************************************************

    Mark memory used by the BrowserList

 ****************************************************/
void BrowserList::MarkMem(void)
{
    AssertThis(0);

    BrowserList_PAR::MarkMem();
    MarkMemObj(_pglthd);
    MarkMemObj(_pcrm);
    MarkMemObj(_pgst);
}

/****************************************************

    Mark memory used by the BrowserText

 ****************************************************/
void BrowserText::MarkMem(void)
{
    AssertThis(0);

    MarkMemObj(_pgst);
    BrowserText_PAR::MarkMem();
}

/****************************************************

    Mark memory used by the BrowserAction

 ****************************************************/
void BrowserAction::MarkMem(void)
{
    AssertThis(0);

    MarkMemObj(_pape);
    BrowserAction_PAR::MarkMem();
}

/****************************************************

    BrowserContentList Markmem

 ****************************************************/
void BrowserContentList::MarkMem(void)
{
    BrowserContentList_PAR::MarkMem();
    MarkMemObj(_pglthd);
}

void BrowserContentListWithStrings::MarkMem(void)
{
    BrowserContentListWithStrings_PAR::MarkMem();
    MarkMemObj(_pgst);
}

/****************************************************

    Assert the validity of the BrowserContext

 ****************************************************/
void BrowserContext::AssertValid(LegacyUlong grfobj)
{
    BrowserContext_PAR::AssertValid(fobjAllocated);
}

/****************************************************

    Assert the validity of the BrowserListContext

 ****************************************************/
void BrowserListContext::AssertValid(LegacyUlong grfobj)
{
    BrowserListContext_PAR::AssertValid(fobjAllocated);
}

/****************************************************

    BrowserContentList AssertValid

 ****************************************************/
void BrowserContentListWithStrings::AssertValid(LegacyUlong grf)
{
    BrowserContentListWithStrings_PAR::AssertValid(grf);
    AssertPo(_pgst, 0);
}
void BrowserContentList::AssertValid(LegacyUlong grf)
{
    BrowserContentList_PAR::AssertValid(grf);
    AssertPo(_pglthd, 0);
}

/****************************************************

    Assert the validity of the BrowserDisplay

 ****************************************************/
void BrowserDisplay::AssertValid(LegacyUlong grfobj)
{
    BrowserDisplay_PAR::AssertValid(fobjAllocated);
    AssertNilOrPo(_pbrcn, 0);
}

/****************************************************

    Assert the validity of the BrowserList

 ****************************************************/
void BrowserList::AssertValid(LegacyUlong grfobj)
{

    BrowserList_PAR::AssertValid(fobjAllocated);
    AssertNilOrPo(_pgst, 0);
    AssertNilOrPo(_pglthd, 0);
    AssertNilOrPo(_pcrm, 0);
}

/****************************************************

    Assert the validity of the BrowserRollCall

 ****************************************************/
void BrowserRollCall::AssertValid(LegacyUlong grfobj)
{

    BrowserRollCall_PAR::AssertValid(fobjAllocated);
    AssertNilOrPo(_pcrm, 0);
}

/****************************************************

    Assert the validity of the BrowserImportSound

 ****************************************************/
void BrowserImportSound::AssertValid(LegacyUlong grfobj)
{

    BrowserImportSound_PAR::AssertValid(fobjAllocated);
    AssertNilOrVarMem(_resources);
}

/****************************************************

    Assert the validity of the BrowserText

 ****************************************************/
void BrowserText::AssertValid(LegacyUlong grfobj)
{
    BrowserText_PAR::AssertValid(fobjAllocated);
    AssertNilOrPo(_pgst, 0);
}

/****************************************************

    Assert the validity of the BrowserAction

 ****************************************************/
void BrowserAction::AssertValid(LegacyUlong grfobj)
{
    BrowserAction_PAR::AssertValid(fobjAllocated);
    AssertNilOrPo(_pape, 0);
}
#endif // DEBUG
