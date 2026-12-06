/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

    splot.cpp: Splot machine class

    Primary Author: ******
    Review Status: Reviewed

***************************************************************************/
#include "studio.h"
ASSERTNAME

RTCLASS(SplotMachine)

BEGIN_CMD_MAP(SplotMachine, KidspaceGraphicObject)
ON_CID_GEN(cidSplotInit, &SplotMachine::FCmdInit, pvNil)
ON_CID_GEN(cidSplotDo, &SplotMachine::FCmdSplot, pvNil)
ON_CID_GEN(cidSplotUpdate, &SplotMachine::FCmdUpdate, pvNil)
ON_CID_GEN(cidSplotOk, &SplotMachine::FCmdDismiss, pvNil)
ON_CID_GEN(cidSplotCancel, &SplotMachine::FCmdDismiss, pvNil)
END_CMD_MAP_NIL()

/******************************************************************************
    PsplotNew
        Creates a new SplotMachine instance.

    Returns: pvNil on failure, pointer to SplotMachine on success

************************************************************ PETED ***********/
PSplotMachine SplotMachine::PsplotNew(long hidPar, long hid, PResourceCache prca)
{
    PSplotMachine psplot = pvNil;
    PDynamicArray pglclr = pvNil;
    PGraphicsObject pgobPar;
    RC rcRel;
    GraphicsObjectBlock gcb;
    Clock clok(CommandHandler::HidUnique());

    if ((pgobPar = vapp.Pkwa()->PgobFromHid(hidPar)) == pvNil)
    {
        Bug("Couldn't find background GraphicsObject");
        goto LFail;
    }

    pglclr = GraphicsPort::PglclrGetPalette();
    if (pglclr == pvNil)
        goto LFail;

    rcRel.Set(krelZero, krelZero, krelOne, krelOne);
    gcb.Set(hid, pgobPar, fgobNil, kginDefault, pvNil, &rcRel);

    if ((psplot = NewObj SplotMachine(&gcb)) == pvNil)
        goto LFail;

    if (!psplot->_FInit(vpapp->Pkwa(), hid, prca))
    {
        ReleasePpo(&psplot);
        goto LFail;
    }
    if (!psplot->_FEnterState(ksnoInit))
    {
        Warn("KidspaceGraphicObject immediately destroyed!");
        goto LFail;
    }

    /* Copy random number generator and palette */
    psplot->_pglclrSav = pglclr;
    psplot->_pglclrSav->AddRef();

LFail:
    ReleasePpo(&pglclr);
    return psplot;
}

/******************************************************************************
    FCmdInit
        Initializes the splot machine; right now, just sets up the movie
        and MovieView for the splot machine, inside the given KidspaceGraphicObject parent.  In the
        future, perhaps the content data structures can be inited here, and
        only updated if we fail loading something (which would indicate that
        the user removed a CD or something during the splot machine).

    Arguments:
        PCommand pcmd
            rglw[0]  --  the kid of the parent frame to show the movie in

    Returns:  fTrue, always handles the cid

************************************************************ PETED ***********/
bool SplotMachine::FCmdInit(PCommand pcmd)
{
    AssertThis(0);
    Assert(_pmvie == pvNil, "Already Inited the Splot Machine");

    PMovieClientCallbacks pmcc = pvNil;
    PGraphicsObject pgobParent;
    RC rcRel;
    GraphicsObjectBlock gcb;

    if ((pgobParent = vpapp->Pkwa()->PgobFromHid(pcmd->rglw[0])) == pvNil)
    {
        Bug("Parent GraphicsObject for view doesn't exist");
        goto LFail;
    }

    pmcc = NewObj MovieClientCallbacks(kdxpWorkspace, kdypWorkspace, kcbStudioCache);
    if (pmcc == pvNil)
        goto LFail;

    if ((_pmvie = Movie::PmvieNew(vpapp->FSlowCPU(), pmcc)) == pvNil)
        goto LFail;

    _pmvie->SetFSoundsEnabled(fTrue);
    rcRel.Set(krelZero, krelZero, krelOne, krelOne);
    gcb.Set(khidDdg, pgobParent, fgobNil, kginDefault, pvNil, &rcRel);
    if (_pmvie->PddgNew(&gcb) == pvNil)
    {
        ReleasePpo(&_pmvie);
        goto LFail;
    }
    _pmvie->InvalViews();

LFail:
    ReleasePpo(&pmcc);
    return fTrue;
}

/******************************************************************************
    FCmdSplot
        Actually generates some random content for the splot machine.  Grab
        content here, since sometimes we'll have to retrieve content here
        anyway, so it's cleaner to just always do it here.

    Arguments:
        PCommand pcmd
            rglw[0]  --  1 if the background should be randomized
            rglw[1]  --  1 if the camera should be
            rglw[2]  --  1 if the actors/props should be
            rglw[3]  --  1 if the music should be

    Returns: fTrue, always handles the cid

************************************************************ PETED ***********/
bool SplotMachine::FCmdSplot(PCommand pcmd)
{
    AssertThis(0);

    bool fDirty = fFalse;
    ChunkIdentification cki;
    ThumbnailDescriptor thd{};

    vapp.BeginLongOp();

    /* On failure, pretend that we didn't change anything */
    _fDirty = fFalse;

    /* Background.  New background implies new camera view */
    if (_pbclBkgd == pvNil)
    {
        cki.ctg = kctgBkth;
        cki.cno = cnoNil;
        _pbclBkgd = BrowserContentList::PbclNew(pvNil, &cki, ctgNil, pvNil, fTrue);
        if (_pbclBkgd == pvNil || _pbclBkgd->IthdMac() == 0)
        {
            ReleasePpo(&_pbclBkgd);
            goto LFail;
        }
        pcmd->rglw[0] = 1;
    }
    if (pcmd->rglw[0] != 0)
    {
        long ithdBkgd;

        ithdBkgd = _sflBkgd.LwNext(_pbclBkgd->IthdMac());
        if (ithdBkgd != _ithdBkgd)
            ReleasePpo(&_pbclCam);
        _ithdBkgd = ithdBkgd;
        pcmd->rglw[1] = 1;
        fDirty = fTrue;
    }

    /* Camera */
    if (_pbclCam == pvNil)
    {
        _pbclBkgd->GetThd(_ithdBkgd, &thd);
        cki.ctg = kctgBkth;
        cki.cno = thd.tag.number;
        _pbclCam = BrowserContentList::PbclNew(pvNil, &cki, kctgCath, pvNil, fTrue);
        if (_pbclCam == pvNil || _pbclCam->IthdMac() == 0)
        {
            ReleasePpo(&_pbclCam);
            goto LFail;
        }

        pcmd->rglw[1] = 1;
    }
    if (pcmd->rglw[1] != 0)
    {
        _ithdCam = _sflCam.LwNext(_pbclCam->IthdMac());
        fDirty = fTrue;
    }

    /* Actor & Props */
    if (_pbclActr == pvNil)
    {
        cki.ctg = kctgTmth;
        cki.cno = cnoNil;
        _pbclActr = BrowserContentList::PbclNew(pvNil, &cki, ctgNil, pvNil, fTrue);
        if (_pbclActr == pvNil || _pbclActr->IthdMac() == 0)
        {
            ReleasePpo(&_pbclActr);
            goto LFail;
        }
        pcmd->rglw[2] = 1;
    }
    if (_pbclProp == pvNil)
    {
        cki.ctg = kctgPrth;
        cki.cno = cnoNil;
        _pbclProp = BrowserContentList::PbclNew(pvNil, &cki, ctgNil, pvNil, fTrue);
        if (_pbclProp == pvNil || _pbclProp->IthdMac() == 0)
        {
            ReleasePpo(&_pbclProp);
            goto LFail;
        }
        pcmd->rglw[2] = 1;
    }
    if (pcmd->rglw[2] != 0)
    {
        _ithdActr = _sflActr.LwNext(_pbclActr->IthdMac());
        _ithdProp = _sflProp.LwNext(_pbclProp->IthdMac());
        fDirty = fTrue;
    }

    /* Background music */
    if (_pbclSound == pvNil)
    {
        cki.ctg = kctgSmth;
        cki.cno = cnoNil;
        _pbclSound = BrowserContentList::PbclNew(pvNil, &cki, ctgNil, pvNil, fTrue);
        if (_pbclSound == pvNil || _pbclSound->IthdMac() == 0)
        {
            ReleasePpo(&_pbclSound);
            goto LFail;
        }
        pcmd->rglw[3] = 1;
    }
    if (pcmd->rglw[3] != 0)
    {
        _ithdSound = _sflSound.LwNext(_pbclSound->IthdMac());
        fDirty = fTrue;
    }

    Assert(fDirty, "Why bother calling this with no random elements?");
    _fDirty = fDirty;
LFail:
    vapp.EndLongOp();
    return fTrue;
}

/******************************************************************************
    FCmdUpdate
        Show the new movie on the screen.

    Arguments:
        PCommand pcmd  --  no additional parameters

    Returns: fTrue, always handles the cid

************************************************************ PETED ***********/
bool SplotMachine::FCmdUpdate(PCommand pcmd)
{
    AssertThis(0);

    if (_fDirty)
    {
        ThumbnailDescriptor thd{};
        TAG tagCam, tagBkgd, tagAsset;

        vapp.BeginLongOp();

        if (_pmvie->Cscen() > 0 && !_pmvie->FRemScen(0))
            goto LFail;

        _pmvie->SoundQueue()->duration = MM_FRAME_SOUND_OFF;

#ifdef BUG1907
        // We will run out of disk space eventually if the HD cache is not
        // periodically cleared.  We don't want to do it on every pull of the
        // lever, because there's a significant time hit (especially if you're
        // only pulling a "small lever", which only has to cache one new thing
        // unless you clear the cache).  Ideally, this algorithm would only
        // purge the cache if disk space is getting low on the volume that
        // tagman is caching to, but there's currently no way to do that, so
        // just purge every five pulls.
        static long _cactPullTilClearCache = 5;

        mm_frame_sound_queue_stop(_pmvie->SoundQueue()); // Make sure no sounds are streaming from HD cache
        if (--_cactPullTilClearCache == 0)
        {
            vpappb->BeginLongOp();
            vptagm->ClearCache(sidNil, ftagmFile); // Clear content out of HD cache
            vpappb->EndLongOp();
            _cactPullTilClearCache = 5;
        }
#endif // BUG1907

        /* No tags need to be opened, because all are from installed content */
        /* Still need to ensure on HD though */
        _pbclBkgd->GetThd(_ithdBkgd, &thd);
        Assert(thd.tag.sid != ksidUseCrf, "Need to open tag before using it");
        if (!vptagm->FCacheBackground(thd.tag))
            goto LFail;
        TagFromCore(&tagBkgd, thd.tag);
        if (!_pmvie->FAddScen(&tagBkgd))
            goto LFail;
        AssertPo(_pmvie->Pscen(), 0);

        _pmvie->SoundQueue()->duration = MM_FRAME_SOUND_LONG;

        _pbclCam->GetThd(_ithdCam, &thd);
        if (!vptagm->FBuildChildTag(&tagBkgd, thd.tag.number, kctgCam, &tagCam))
            goto LFail;
        if (!vptagm->FCacheTagToHD(&tagCam))
            goto LFail;
        if (!_pmvie->Pscen()->FChangeCam(thd.tag.number))
            goto LFail;

        _pbclActr->GetThd(_ithdActr, &thd);
        Assert(thd.tag.sid != ksidUseCrf, "Need to open tag before using it");
        TagFromCore(&tagAsset, thd.tag);
        if (!vptagm->FCacheTagToHD(&tagAsset))
            goto LFail;
        if (!_pmvie->FInsActr(&tagAsset))
            goto LFail;

        _pbclProp->GetThd(_ithdProp, &thd);
        Assert(thd.tag.sid != ksidUseCrf, "Need to open tag before using it");
        TagFromCore(&tagAsset, thd.tag);
        if (!vptagm->FCacheTagToHD(&tagAsset))
            goto LFail;
        if (!_pmvie->FInsActr(&tagAsset))
            goto LFail;

        _pmvie->Pscen()->SelectActr(pvNil);
        _pmvie->PmvuCur()->SetTool(toolDefault);

        _pbclSound->GetThd(_ithdSound, &thd);
        Assert(thd.tag.sid != ksidUseCrf, "Need to open tag before using it");
        TagFromCore(&tagAsset, thd.tag);
        if (!vptagm->FCacheTagToHD(&tagAsset))
            goto LFail;
        if (!_pmvie->FAddBkgdSnd(&tagAsset, tribool::tYes, tribool::tNo))
            goto LFail;

        mm_frame_sound_queue_play(_pmvie->SoundQueue());

        vapp.EndLongOp();
    }

LFail:
    return fTrue;
}

/******************************************************************************
    FCmdDismiss
        Okays or Cancels the Splot Machine.

    Arguments:
        PCommand pcmd  --  no additional parameters

    Returns: fTrue, always handles the cid

************************************************************ PETED ***********/
bool SplotMachine::FCmdDismiss(PCommand pcmd)
{
    AssertThis(0);

    if (pcmd->cid == cidSplotOk)
    {
        /* Attempt to release the current scene so that we'll force a palette
            update when we come back into the studio. Don't sweat a failure */
        _pmvie->FSwitchScen(ivNil);
        _pmvie->ClearUndo();
        vapp.HandoffMovie(_pmvie);
    }
#ifdef BUG1907
    else
    {
        mm_frame_sound_queue_stop(_pmvie->SoundQueue());             // Make sure no sounds are streaming from HD cache
        vpappb->BeginLongOp();
        vptagm->ClearCache(sidNil, ftagmFile); // Clear content out of HD cache
        vpappb->EndLongOp();
        // Note: could clear out the RAM cache too, but I'm keeping this change
        // as small as possible.
    }
#endif // BUG1907

    Release();

    return fTrue;
}

SplotMachine::~SplotMachine(void)
{
    if (_pmvie != pvNil)
    {
        /* This should be freed when its parent, the Splot Machine View gob, is
            freed */
        Assert(_pmvie->PddgGet(0) == pvNil, "MovieView wasn't freed");

        mm_frame_sound_queue_stop(_pmvie->SoundQueue());
        _pmvie->SoundQueue()->duration = MM_FRAME_SOUND_SHORT;
    }

    if (_pglclrSav != pvNil)
    {
        vapp.UpdateMarked();
        GraphicsPort::SetActiveColors(_pglclrSav, fpalIdentity);
        ReleasePpo(&_pglclrSav);
    }

    ReleasePpo(&_pmvie);
    ReleasePpo(&_pbclBkgd);
    ReleasePpo(&_pbclCam);
    ReleasePpo(&_pbclActr);
    ReleasePpo(&_pbclProp);
    ReleasePpo(&_pbclSound);
}

#ifdef DEBUG
void SplotMachine::AssertValid(LegacyUlong grf)
{
    SplotMachine_PAR::AssertValid(grf);
    AssertPo(_pglclrSav, 0);

    AssertNilOrPo(_pmvie, 0);
    AssertNilOrPo(_pbclBkgd, 0);
    AssertNilOrPo(_pbclCam, 0);
    AssertNilOrPo(_pbclActr, 0);
    AssertNilOrPo(_pbclProp, 0);
    AssertNilOrPo(_pbclSound, 0);
}

void SplotMachine::MarkMem(void)
{
    SplotMachine_PAR::MarkMem();
    MarkMemObj(_pglclrSav);
    MarkMemObj(_pmvie);
    MarkMemObj(_pbclBkgd);
    MarkMemObj(_pbclCam);
    MarkMemObj(_pbclActr);
    MarkMemObj(_pbclProp);
    MarkMemObj(_pbclSound);
    _sflBkgd.MarkMem();
    _sflCam.MarkMem();
    _sflActr.MarkMem();
    _sflProp.MarkMem();
    _sflSound.MarkMem();
}
#endif // DEBUG
