/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

  stdiobrw.cpp

  Author: ******

  Date: April, 1995

    Review Status: Reviewed

    This file contains the code which invokes browsers
    and applies browser selections.

    Studio Independent Browsers:
    BASE --> CommandHandler --> KidspaceGraphicObject	-->	BrowserDisplay  (Browser display class)
    BrowserDisplay --> BrowserList  (Browser list class; chunky based)
    BrowserDisplay --> BrowserText  (Browser text class)
    BrowserDisplay --> BrowserList --> BrowserNamedList  (Browser named list class)

    Studio Dependent Browsers:
    BrowserDisplay --> BrowserText --> BrowserAction  (Browser action class)
    BrowserDisplay --> BrowserList --> BrowserPropActor	(Browser prop/actor class)
    BrowserDisplay --> BrowserList --> BrowserBackground	(Browser background class)
    BrowserDisplay --> BrowserList --> BrowserCamera	(Browser camera class)
    BrowserDisplay --> BrowserList --> BrowserNamedList --> BrowserMusic (Browser music class)
    BrowserDisplay --> BrowserList --> BrowserNamedList --> BrowserMusic --> BrowserImportSound (Browser import sound class)

NOTE:  In this implementation, browsers are considered to be studio related.
If for any reason one wanted to decouple them from the studio, then	it would
be easy for browser.cpp to enqueue cids for
    1) SetTagTool and
    2) ApplySelection (which would take a browser identifying argument).
The studio (or anyone else) could then apply all browser based selections.

The chunky based browsers come in two categories:
    1) Content spanning potentially multiple products (eg, bkgds, actors)
    2) Content which is a child of an existing selection.
Browsers of type 1) are cno based.  They sort on the basis of the cno of the
thumbnail chunk. The contents of the thumbnail chunk then point to the cno
of the CD content.
Browsers of type 2) are chid based. They sort on the basis of the chid of the
thumbnail chunk.  The contents of the thumbnail chunk then point to the chid
of the CD content.

***************************************************************************/

#include "soc.h"
#include "studio.h"

ASSERTNAME

/***************************************************************************
 *
 * Handle Browser Ready command
 * A Browser Ready command signals the invocation of an empty browser
 *
 * Parameters:
 *	pcmd - Pointer to the command to process.
 *	pcmd[0] = kid of Browser (type)
 *  pcmd[1] = kid first frame.  Thumb kid is this + kidBrowserThumbOffset
 *  pcmd[2] = kid of first control
 *  pcmd[3] = x,y offsets
 *
 * Returns:
 * 	fTrue if it handled the command, else fFalse.
 *
 **************************************************************************/
const long kglpbrcnGrow = 5;

bool Studio::FCmdBrowserReady(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    bool fSuccess = fFalse;
    PBrowserContext pbrcn = pvNil; // Browser context carryover
    PBrowserDisplay pbrwd = pvNil;
    ChunkIdentification ckiRoot;
    TAG tag;
    PMovieView pmvu;
    long thumSelect;
    long sid = ((Application *)vpappb)->SidProduct();
    long brwdid = pcmd->rglw[0];

    vapp.BeginLongOp();

    if (pvNil == _pmvie)
        goto LFail;

    AssertPo(_pmvie, 0);

    // Optionally Save/Retrieve Browser Context
    if (_pglpbrcn == pvNil)
    {
        if (pvNil == (_pglpbrcn = DynamicArray::PglNew(size(PBrowserContext), kglpbrcnGrow)))
            goto LFail;
    }

    // Include optional argument pbrcn if you want context carryover
    pbrcn = _PbrcnFromBrwdid(brwdid);
    AssertNilOrPo(pbrcn, 0);

    switch (brwdid)
    {
    case kidBrwsBackground:
        // Search for background thumbs of any cno
        ckiRoot.cno = cnoNil;
        ckiRoot.ctg = kctgBkth;

        if (pvNil == _pmvie->Pscen())
        {
            thumSelect = (long)cnoNil;
            TrashVar(&sid);
        }
        else
        {
            Assert(pvNil != _pmvie->Pscen()->Pbkgd(), "Pbkgd() Nil");
            thumSelect = mm_background_owner_binding(_pmvie->Pscen()->Pbkgd())->number;
            AssertDo(_pmvie->Pscen()->FGetTagBkgd(&tag), "Missing background event");
            sid = tag.sid;
        }

        pbrwd = (PBrowserDisplay)(BrowserBackground::PbrwbNew(_pcrm));
        if (pvNil == pbrwd)
            goto LFail;

        // Create BrowserListContext for context carryover (optional choice)
        if (pbrcn == pvNil)
            pbrcn = NewObj BrowserListContext;

        // Selection is cno based
        if (!((PBrowserBackground)pbrwd)->FInit(pcmd, kbwsCnoRoot, thumSelect, sid, ckiRoot, ctgNil, this, (PBrowserListContext)pbrcn))
        {
            goto LFail;
        }
        break;

    case kidBrwsCamera:
        if (pvNil == _pmvie->Pscen())
            goto LFail;
        AssertPo(_pmvie->Pscen(), 0);
        Assert(pvNil != _pmvie->Pscen()->Pbkgd(), "Pbkgd() Nil");

        // Search for camera views, children of the current bkgd
        ckiRoot.ctg = kctgBkth;
        ckiRoot.cno = mm_background_owner_binding(_pmvie->Pscen()->Pbkgd())->number;

        thumSelect = mm_background_owner_camera(_pmvie->Pscen()->Pbkgd())->current;
        pbrwd = (PBrowserDisplay)(BrowserCamera::PbrwcNew(_pcrm));
        if (pvNil == pbrwd)
            goto LFail;

        // Create BrowserListContext for context carryover (optional choice)
        if (pbrcn == pvNil)
            pbrcn = NewObj BrowserListContext;
        AssertDo(_pmvie->Pscen()->FGetTagBkgd(&tag), "Missing background event");
        if (!((PBrowserCamera)pbrwd)->FInit(pcmd, kbwsChid, thumSelect, tag.sid, ckiRoot, kctgCath, this, (PBrowserListContext)pbrcn))
        {
            goto LFail;
        }
        break;

    case kidBrwsProp:
        ckiRoot.ctg = kctgPrth;
        pbrwd = (PBrowserDisplay)(BrowserPropActor::PbrwpNew(_pcrm, kidPropGlass));
        goto LActor;
    case kidBrwsActor:
        ckiRoot.ctg = kctgTmth;
        pbrwd = (PBrowserDisplay)(BrowserPropActor::PbrwpNew(_pcrm, kidActorGlass));
    LActor:
        ckiRoot.cno = cnoNil;
        Assert(pvNil != _pmvie->Pscen(), "Actor browser requires scene");
        thumSelect = ivNil;
        if (pvNil == pbrwd)
            goto LFail;

        // Create BrowserListContext for context carryover (optional choice)
        if (pbrcn == pvNil)
            pbrcn = NewObj BrowserListContext;
        if (!((PBrowserPropActor)pbrwd)->FInit(pcmd, kbwsCnoRoot, thumSelect, 0, ckiRoot, ctgNil, this, (PBrowserListContext)pbrcn))
        {
            goto LFail;
        }
        break;

    case kidBrwsAction:
        if ((pvNil == _pmvie->Pscen()) || (pvNil == _pmvie->Pscen()->PactrSelected()))
        {
            Bug("No actor selected in action browser");
            goto LFail;
        }
        thumSelect = _pmvie->Pscen()->PactrSelected()->AnidCur();
        pbrwd = (PBrowserDisplay)BrowserAction::PbrwaNew(_pcrm);

        if (pvNil == pbrwd)
            goto LFail;

        // Build the string table before initializing
        if (!((PBrowserAction)pbrwd)->FBuildGst(_pmvie->Pscen()))
            goto LFail;
        if (!((PBrowserText)pbrwd)->FInit(pcmd, thumSelect, thumSelect, this))
            goto LFail;
        break;

    case kidSSorterBackground:
        if (SceneSorter::PscrtNew(brwdid, _pmvie, this, _pcrm) == pvNil)
            PushErc(ercSocCantInitSceneSort);
        vapp.EndLongOp();
        return fTrue;

    case kidBrwsFX:
        ckiRoot.ctg = kctgSfth;
        pbrwd = (PBrowserDisplay)(BrowserMusic::PbrwmNew(_pcrm, kidFXGlass, stySfx, this));
        goto LMusic;
    case kidBrwsSpeech:
        ckiRoot.ctg = kctgSvth;
        pbrwd = (PBrowserDisplay)(BrowserMusic::PbrwmNew(_pcrm, kidSpeechGlass, stySpeech, this));
        goto LMusic;
    case kidBrwsMidi:
        ckiRoot.ctg = kctgSmth;
        pbrwd = (PBrowserDisplay)(BrowserMusic::PbrwmNew(_pcrm, kidMidiGlass, styMidi, this));
    LMusic:
        if (pvNil == pbrwd)
            goto LFail;

        // Search for background thumbs of any cno
        ckiRoot.cno = cnoNil;
        thumSelect = (long)cnoNil;

        // Create BrowserListContext for context carryover (optional choice)
        if (pbrcn == pvNil)
            pbrcn = NewObj BrowserListContext;

        pmvu = (PMovieView)(Pmvie()->PddgGet(0));
        {
            const auto &toolTag = pmvu->ToolTag();
            if (toolTag.sid != ksidInvalid)
            {
                thumSelect = toolTag.number;
                sid = toolTag.sid;
            }
        }
        // Selection is cno based
        if (!((PBrowserMusic)pbrwd)->FInit(pcmd, kbwsCnoRoot, thumSelect, sid, ckiRoot, ctgNil, this, (PBrowserListContext)pbrcn))
        {
            goto LFail;
        }
        break;

    //
    // The import browser is set up on top of the normal sound browser
    // rglw[1] = pfniMovie of movie to be scanned.
    //
    case kidBrwsImportFX:
        ckiRoot.ctg = kctgSfth;
        pbrwd = (PBrowserDisplay)(BrowserImportSound::PbrwiNew(_pcrm, kidSoundsImportGlass, stySfx));
        goto LImport;
    case kidBrwsImportSpeech:
        ckiRoot.ctg = kctgSvth;
        pbrwd = (PBrowserDisplay)(BrowserImportSound::PbrwiNew(_pcrm, kidSoundsImportGlass, stySpeech));
        goto LImport;
    case kidBrwsImportMidi:
        ckiRoot.ctg = kctgSmth;
        pbrwd = (PBrowserDisplay)(BrowserImportSound::PbrwiNew(_pcrm, kidSoundsImportGlass, styMidi));
    LImport:
        if (pvNil == pbrwd)
            goto LFail;
        // Build the string table before initializing the BrowserDisplay
        if (!((PBrowserImportSound)pbrwd)->FInit(pcmd, ckiRoot, this))
        {
            goto LFail;
        }
        break;

    case kidRollCallProp:
        Assert(pvNil == _pbrwrProp, "Roll Call browser already up");
        _pbrwrProp = BrowserRollCall::PbrwrNew(_pcrm, kidRollCallProp);
        pbrwd = (PBrowserDisplay)_pbrwrProp;
        if (pvNil == pbrwd)
            goto LFail;

        // Create the cno map from tmpl-->gokd
        if (_pglcmg == pvNil)
        {
            if (pvNil == (_pglcmg = DynamicArray::PglNew(size(GokdCnoMap), kglcmgGrow)))
                goto LFail;
            _pglcmg->SetMinGrow(kglcmgGrow);
        }

        if (!_pbrwrProp->FInit(pcmd, kctgPrth, ivNil, this))
            goto LFail;
        break;

    case kidRollCallActor:
        Assert(pvNil == _pbrwrActr, "Roll Call browser already up");
        _pbrwrActr = BrowserRollCall::PbrwrNew(_pcrm, kidRollCallActor);
        pbrwd = (PBrowserDisplay)_pbrwrActr;
        if (pvNil == pbrwd)
            goto LFail;

        // Create the cno map from tmpl-->gokd
        if (_pglcmg == pvNil)
        {
            if (pvNil == (_pglcmg = DynamicArray::PglNew(size(GokdCnoMap), kglcmgGrow)))
                goto LFail;
            _pglcmg->SetMinGrow(kglcmgGrow);
        }

        if (!_pbrwrActr->FInit(pcmd, kctgTmth, ivNil, this))
            goto LFail;
        break;

    default:
        RawRtn();
        break;
    }

    Assert(pvNil != pbrwd, "Logic error");
    pbrwd->FDraw(); // Ignore failure : reported elsewhere

    //
    // Optionally Add new browser to the gl for context
    // carryover between browser instantiations
    //
    if (pvNil != pbrcn && pvNil == _PbrcnFromBrwdid(brwdid))
    {
        if (!_pglpbrcn->FAdd(&pbrcn))
        {
            goto LFail;
        }
    }

    fSuccess = fTrue;
LFail:
    if (!fSuccess)
    {
        ReleasePpo(&pbrcn);
        ReleasePpo(&pbrwd);
    }
    vpcex->EnqueueCid(cidBrowserVisible, pvNil, pvNil, fSuccess ? 1 : 0); // For projects
    vapp.EndLongOp();
    return fTrue;
}

/***************************************************************************
 *
 * Destroy browser context (when Studio destructs)
 *
 **************************************************************************/
void Studio::ReleaseBrcn(void)
{
    long ipbrcn;
    PBrowserContext pbrcn;

    if (pvNil == _pglpbrcn)
        return;

    for (ipbrcn = 0; ipbrcn < _pglpbrcn->IvMac(); ipbrcn++)
    {
        _pglpbrcn->Get(ipbrcn, &pbrcn);
        ReleasePpo(&pbrcn);
    }
    ReleasePpo(&_pglpbrcn);
}

/***************************************************************************
 *
 * Locate a browser pbrwd
 *
 **************************************************************************/
PBrowserContext Studio::_PbrcnFromBrwdid(long brwdid)
{
    AssertThis(0);
    long ipbrcn;
    PBrowserContext pbrcn;

    for (ipbrcn = 0; ipbrcn < _pglpbrcn->IvMac(); ipbrcn++)
    {
        _pglpbrcn->Get(ipbrcn, &pbrcn);
        if (pbrcn->brwdid == brwdid)
        {
            return pbrcn;
        }
    }
    return pvNil;
}

/***************************************************************************
 *
 * Apply a Camera Selection.	(Browser callback)
 * thumSelect is an index and a chid
 *
 **************************************************************************/
void BrowserCamera::_ApplySelection(long thumSelect, long sid)
{
    AssertThis(0);

    PMovieView pmvu;

    _pstdio->Pmvie()->Pscen()->FChangeCam(thumSelect);

    // Update the tool
    pmvu = (PMovieView)(_pstdio->Pmvie()->PddgActive());
    AssertPo(pmvu, 0);
    pmvu->SetTool(toolDefault);

    // Update the UI
    _pstdio->Pmvie()->Pmcc()->ChangeTool(toolDefault);
}

/***************************************************************************
 *
 * Apply a Background Selection.	(Browser callback)
 * thumSelect is a cno
 *
 **************************************************************************/
void BrowserBackground::_ApplySelection(long thumSelect, long sid)
{
    AssertThis(0);

    Command cmd;
    PMovieView pmvu;

    ClearPb(&cmd, size(cmd));
    cmd.cid = cidNewScene;
    cmd.pcmh = _pstdio;
    // Pack the 16-byte on-disk TAG form into rglw rather than the runtime
    // TAG. On x64, sizeof(TAG)=24 (pcrf is an 8-byte pointer plus 4 bytes of
    // alignment padding) which overflows rglw[4]=16 bytes -- the original
    // *((PTAG)&cmd.rglw) = tag write was clobbering the next stack local
    // (pmvu). pcrf is always nil on this path, so transmit only sid/ctg/cno
    // via TAGOnFile; FCmdNewScene reconstructs the runtime TAG with
    // pcrf=pvNil on receipt.
    static_assert(sizeof(TAGOnFile) <= sizeof(cmd.rglw), "TAGOnFile must fit in cmd.rglw");
    TAGOnFile tof;
    tof.sid = (int32_t)sid;
    tof._pcrfPad = 0;
    tof.ctg = (uint32_t)kctgBkgd;
    tof.cno = (uint32_t)thumSelect;
    *((TAGOnFile *)&cmd.rglw) = tof;

    vpcex->EnqueueCmd(&cmd);

    // Update the tool
    pmvu = (PMovieView)(_pstdio->Pmvie()->PddgActive());
    AssertPo(pmvu, 0);
    pmvu->SetTool(toolDefault);

    // Update the UI
    _pstdio->Pmvie()->Pmcc()->ChangeTool(toolDefault);

    return;
}

/***************************************************************************
 *
 * Apply an Actor Selection.
 *
 * thumSelect is a cno
 *
 *
 **************************************************************************/
void BrowserPropActor::_ApplySelection(long thumSelect, long sid)
{
    AssertThis(0);

    TAG tag;
    PMovieView pmvu;

    pmvu = (PMovieView)(_pstdio->Pmvie()->PddgGet(0));
    if (pmvu == pvNil)
    {
        Warn("No pmvu");
        return;
    }

    AssertPo(pmvu, 0);
    tag.sid = sid;
    tag.cache = pvNil;
    tag.ctg = kctgTmpl;
    tag.cno = (ChunkNumber)thumSelect;

    if (!_pstdio->Pmvie()->FInsActr(&tag))
        goto LFail;

    pmvu->StartPlaceActor(fTrue);

LFail:
    return;
}

/***************************************************************************
 *
 * Apply an Action Selection.
 *
 * thumSelect is a chid
 *
 **************************************************************************/
void BrowserAction::_ApplySelection(long thumSelect, long sid)
{
    AssertThis(0);
    AssertPo(_pstdio->Pmvie(), 0);

    PActor pactr;
    PMovieView pmvu;
    PKidspaceGraphicObject pgok;

    // Apply the action to the actor
    pactr = _pstdio->Pmvie()->Pscen()->PactrSelected();
    if (!pactr->FSetAction(thumSelect, _celnStart, fFalse))
        return; // Error reported earlier

    // Update the tool
    pmvu = (PMovieView)(_pstdio->Pmvie()->PddgActive());
    AssertPo(pmvu, 0);
    pmvu->SetTool(toolRecordSameAction);

    // Update the UI
    _pstdio->Pmvie()->Pmcc()->ChangeTool(toolRecordSameAction);

    // Reset the studio action button state	(record will be depressed)
    pgok = (PKidspaceGraphicObject)vapp.Pkwa()->PgobFromHid(kidActorsActionBrowser);

    if ((pgok != pvNil) && pgok->FIs(kclsKidspaceGraphicObject))
    {
        Assert(pgok->FIs(kclsKidspaceGraphicObject), "Invalid class");
        pgok->FChangeState(kstDefault);
    }

    return;
}

/***************************************************************************
 *
 * Apply a Music Selection.
 *
 * thumSelect is a cnoContent
 *
 **************************************************************************/
void BrowserMusic::_ApplySelection(long thumSelect, long sid)
{
    AssertThis(0);
    AssertPo(_pstdio->Pmvie(), 0);

    PKidspaceGraphicObject pgok;
    PMovieView pmvu;
    TAG tag;
    bool fClick = fTrue;

    pmvu = (PMovieView)(_pstdio->Pmvie()->PddgGet(0));
    AssertPo(pmvu, 0);

    tag.ctg = kctgMsnd;
    tag.cno = (ChunkNumber)thumSelect;
    tag.sid = sid;
    if (ksidUseCrf != sid)
        tag.cache = pvNil;
    else
    {
        if (!_pstdio->Pmvie()->FEnsureAutosave(&_resources))
            return;
        AssertDo(vptagm->FOpenTag(&tag, _resources), "Should never fail when not copying the tag");
    }

    // Set the tool to "play once", if necessary
    pgok = (PKidspaceGraphicObject)vpapp->Pkwa()->PgobFromHid(kidSoundsLooping);
    if (pgok != pvNil && pgok->FIs(kclsKidspaceGraphicObject) && (pgok->Sno() == kstSelected))
    {
        fClick = fFalse;
    }

    pgok = (PKidspaceGraphicObject)vpapp->Pkwa()->PgobFromHid(kidSoundsAttachToCell);
    if (pgok != pvNil && pgok->FIs(kclsKidspaceGraphicObject) && (pgok->Sno() == kstSelected) && (_sty != styMidi))
    {
        fClick = fFalse;
    }

    if (fClick)
    {
        pgok = (PKidspaceGraphicObject)vpapp->Pkwa()->PgobFromHid(kidSoundsPlayOnce);
        if (pgok != pvNil && pgok->FIs(kclsKidspaceGraphicObject) && (pgok->Sno() != kstSelected))
        {
            AssertPo(pgok, 0);
            vpcex->EnqueueCid(cidClicked, pgok, pvNil, pvNil);
        }
    }

    pmvu->SetTagTool(&tag);
    TagManager::CloseTag(&tag);
    return;
}

/***************************************************************************
 *
 * Apply an Import Music Selection.
 * Copy the msnd chunk from the open BrowserImportSound movie to the current movie
 * Then notify the underlying sound browser to update
 *
 * thumSelect is a cnoContent
 *
 **************************************************************************/
void BrowserImportSound::_ApplySelection(long thumSelect, long sid)
{
    AssertThis(0);
    AssertPo(_pstdio->Pmvie(), 0);
    ChunkNumber cnoDest;
    long kidBrws;

    switch (_sty)
    {
    case styMidi:
        kidBrws = kidMidiGlass;
        break;
    case stySfx:
        kidBrws = kidFXGlass;
        break;
    case stySpeech:
        kidBrws = kidSpeechGlass;
        break;
    default:
        Bug("Invalid _sty");
        break;
    }

    if (pvNil == _resources)
        return;

    // Copy sound from the source cache to the current movie.
    vpappb->BeginLongOp();
    if (!_pstdio->Pmvie()->FCopyMsndFromCrf(_resources, (ChunkNumber)thumSelect, &cnoDest))
    {
        vpappb->EndLongOp();
        return;
    }
    vpappb->EndLongOp();

    // Select the item, extend lists and hilite it
    vpcex->EnqueueCid(cidBrowserSelectThum, vpappb->PcmhFromHid(kidBrws), pvNil, cnoDest, sid, 1, 1);

    return;
}

/***************************************************************************
 *
 * Apply a Roll Call Selection.
 * thumSelect equals ithum
 *
 **************************************************************************/
void BrowserRollCall::_ApplySelection(long thumSelect, long sid)
{
    AssertThis(0);

    PMovieView pmvu;
    PMovie pmvie = _pstdio->Pmvie();
    long arid;
    String stn;
    long cactRef;

    long iarid = _IaridFromIthum(thumSelect);
    if (!pmvie->FGetArid(iarid, &arid, &stn, &cactRef))
        return;

    _fApplyingSel = fTrue;
    pmvu = (PMovieView)pmvie->PddgActive();
    pmvie->FChooseArid(arid);
    if (!pmvu->FActrMode())
    {
        pmvu->SetTool(toolCompose);
        _pstdio->ChangeTool(toolCompose);
    }
    _fApplyingSel = fFalse;
}
