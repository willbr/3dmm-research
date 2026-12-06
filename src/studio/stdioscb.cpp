/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */
/*****************************************************************************\
 *	stdioscb.cpp
 *
 *	Author: ******
 *	Date: March, 1995
 *
 *	This file contains the studio scrollbars class StudioScrollbars.  These are the frame
 *	and scene scrollbar master controls.
 *
\*****************************************************************************/

#include "soc.h"
#include "studio.h"
#include "document_storage_host.h"
ASSERTNAME

using GraphicalObjectRepresentation::fgokNoAnim;

/*****************************************************************************\
 *
 *	The studio scrollbars class.
 *
\*****************************************************************************/

RTCLASS(StudioScrollbars)

struct StudioScrollbars::ScrollCommandHost : DocumentStorageHost
{
    StudioScrollbars &scrollbars;
    PScene frameScene = nullptr;
    const MMStudioScrollServices services{this, Call};

    explicit ScrollCommandHost(StudioScrollbars &scrollbars) : DocumentStorageHost(nullptr), scrollbars(scrollbars) {}

    static int Call(void *context, MMStudioScrollEffect effect, MMStudioScrollRequest *request)
    {
        auto &host = *static_cast<ScrollCommandHost *>(context);
        auto &scrollbars = host.scrollbars;
        auto movie = scrollbars._pmvie;
        return host.Guard([&]() -> int {
            switch (effect)
            {
            case MM_STUDIO_SCROLL_FLUSH_FRAME: vpcex->FlushCid(cidFrameScrollbar); break;
            case MM_STUDIO_SCROLL_READ_RANGE:
                if (!movie)
                    return 0;
                if (request->scene)
                {
                    request->first = 0;
                    request->last = movie->Cscen() - 1;
                    request->current = movie->Iscen();
                }
                else
                {
                    host.frameScene = movie->Pscen();
                    if (!host.frameScene)
                        return 0;
                    request->first = host.frameScene->NfrmFirst();
                    request->last = host.frameScene->NfrmLast();
                    request->current = host.frameScene->Nfrm();
                }
                break;
            case MM_STUDIO_SCROLL_AUTOADJUST:
                if (request->value)
                    scrollbars.EndNoAutoadjust();
                else
                    scrollbars.StartNoAutoadjust();
                break;
            case MM_STUDIO_SCROLL_READ_TRAVEL:
                request->value = request->scene ? scrollbars._CxScrollbar(kidSceneScrollbar, kidSceneThumb) :
                                                  scrollbars._CxScrollbar(kidFrameScrollbar, kidFrameThumb);
                break;
            case MM_STUDIO_SCROLL_IS_PLAYING: return movie->FPlaying();
            case MM_STUDIO_SCROLL_SHOW_COUNTER:
            {
                String number;
                number.FFormatSz(PszLit("%4d"), static_cast<LegacyLong>(request->value));
                (request->scene ? scrollbars._ptgobScene : scrollbars._ptgobFrame)->SetText(&number);
                break;
            }
            case MM_STUDIO_SCROLL_PLAY_TOOL_SOUND: movie->Pmcc()->PlayUISound(request->value); break;
            case MM_STUDIO_SCROLL_SEEK:
                return request->scene ? movie->FSwitchScen(request->value) : host.frameScene->FGotoFrm(request->value);
            case MM_STUDIO_SCROLL_SOUNDS_ENABLED: return movie->FSoundsEnabled();
            case MM_STUDIO_SCROLL_DRAIN_SOUNDS:
                if (request->value)
                    mm_frame_sound_queue_play(movie->SoundQueue());
                else
                    mm_frame_sound_queue_clear(movie->SoundQueue());
                break;
            case MM_STUDIO_SCROLL_UPDATE: scrollbars.Update(); break;
            }
            return 1;
        });
    }
};

/*****************************************************************************\
 *
 *	Constructor for the studio scrollbars.  This function is private; use
 *	PsscbNew() for public construction.
 *
\*****************************************************************************/
StudioScrollbars::StudioScrollbars(PMovie pmvie)
{
    _pmvie = pmvie;
#ifdef SHOW_FPS
    _itsNext = 1;
    for (long its = 0; its < kctsFps; its++)
        _rgfdsc[its].ts = 0;
#endif // SHOW_FPS
}

/*****************************************************************************\
 *
 *	Public constructor for the studio scrollbars.
 *
 *	Parameters:
 *		pmvie	-- the owner movie
 *
 *	Returns:
 *		A pointer to the scrollbars object, pvNil if failed.
 *
\*****************************************************************************/
PStudioScrollbars StudioScrollbars::PsscbNew(PMovie pmvie)
{
    AssertNilOrPo(pmvie, 0);

    PStudioScrollbars psscb;
    PGraphicsObject pgob;
    String stn;
    GraphicsObjectBlock gcb;
    RC rcRel, rcAbs;
    long hid;

    //
    // Create the view
    //
    if (pvNil == (psscb = NewObj StudioScrollbars(pmvie)))
        return pvNil;

    rcRel.xpLeft = rcRel.ypTop = 0;
    rcRel.xpRight = rcRel.ypBottom = krelOne;

    rcAbs.Set(0, 0, 0, 0);

    pgob = ((Application *)vpappb)->Pkwa()->PgobFromHid(kidFrameText);

    if (pgob == pvNil)
    {
        ReleasePpo(&psscb);
        return (pvNil);
    }

    hid = GraphicsObject::HidUnique();
    gcb.Set(hid, pgob, fgobNil, kginDefault, &rcAbs, &rcRel);

    if (pvNil == (psscb->_ptgobFrame = NewObj TextGraphicsObject(&gcb)))
    {
        ReleasePpo(&psscb);
        return (pvNil);
    }

    pgob = ((Application *)vpappb)->Pkwa()->PgobFromHid(kidSceneText);

    if (pgob == pvNil)
    {
        ReleasePpo(&psscb);
        return (pvNil);
    }

    hid = GraphicsObject::HidUnique();
    gcb.Set(hid, pgob, fgobNil, kginDefault, &rcAbs, &rcRel);

    if (pvNil == (psscb->_ptgobScene = NewObj TextGraphicsObject(&gcb)))
    {
        ReleasePpo(&psscb);
        return (pvNil);
    }

#ifdef SHOW_FPS
    pgob = ((Application *)vpappb)->Pkwa()->PgobFromHid(kidFps);

    if (pgob == pvNil)
    {
        ReleasePpo(&psscb);
        return (pvNil);
    }

    hid = GraphicsObject::HidUnique();
    gcb.Set(hid, pgob, fgobNil, kginDefault, &rcAbs, &rcRel);

    if (pvNil == (psscb->_ptgobFps = NewObj TextGraphicsObject(&gcb)))
    {
        ReleasePpo(&psscb);
        return (pvNil);
    }
#endif // SHOW_FPS

    AssertPo(psscb, 0);
    return psscb;
}

/****************************************************
 *
 * Destructor for studio scroll bars.
 *
 ****************************************************/
StudioScrollbars::~StudioScrollbars(void)
{
    AssertBaseThis(0);

    // Don't need to Release these tgobs, since they get destroyed with
    // the gob tree.
    _ptgobFrame = pvNil;
    _ptgobScene = pvNil;
#ifdef SHOW_FPS
    _ptgobFps = pvNil;
#endif // SHOW_FPS
}

/*****************************************************************************\
 *
 *	FCmdScroll
 *		Handles scrollbar commands.  Cids to the StudioScrollbars are enqueued
 *		in the following format:
 *
 *		EnqueueCid(cid, khidSscb, chtt, param1, param2, param3);
 *
 *		where: cid  = cidFrameScrollbar or cidSceneScrollbar
 *		       chtt = the tool type
 *
 *	Parameters:
 *		pcmd -- pointer to command info
 *
 *	Returns:
 *		fTrue if the command was handled
 *
\*****************************************************************************/
bool StudioScrollbars::FCmdScroll(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    static_assert(cidFrameScrollbar == MM_STUDIO_SCROLL_FRAME && cidSceneScrollbar == MM_STUDIO_SCROLL_SCENE &&
                      cidStartScroll == MM_STUDIO_SCROLL_START && cidFrameThumb == MM_STUDIO_SCROLL_FRAME_THUMB &&
                      cidSceneThumb == MM_STUDIO_SCROLL_SCENE_THUMB && fcustCmd == MM_STUDIO_MOD_COMMAND,
                  "Studio scroll commands");
    static_assert(chttFButtonFW == MM_STUDIO_SCROLL_NEXT_FRAME && chttFButtonRW == MM_STUDIO_SCROLL_PREVIOUS_FRAME &&
                      chttSButtonFW == MM_STUDIO_SCROLL_NEXT_SCENE && chttSButtonRW == MM_STUDIO_SCROLL_PREVIOUS_SCENE &&
                      chttButtonFWEnd == MM_STUDIO_SCROLL_LAST && chttButtonRWEnd == MM_STUDIO_SCROLL_FIRST &&
                      chttScrollbar == MM_STUDIO_SCROLL_TRACK && chttThumb == MM_STUDIO_SCROLL_THUMB,
                  "Studio scroll operations");

    ScrollCommandHost host(*this);
    int handled = mm_studio_scroll_command(pcmd->cid, pcmd->rglw[0], pcmd->rglw[1], pcmd->rglw[2] != 0,
                                          &_btnAddsFrames, &host.services);
    host.Rethrow();
    return handled > 0;
}

/*****************************************************************************\
 *
 *	_CxScrollbar
 *		Calculates the slidable length of a scrollbar based on a non-zero
 *		width thumb tab which has its position associated with its leftmost
 *		pixel.
 *
 *	Parameters:
 *		kidScrollbar	- id for the scrollbar gob
 *		kidThumb		- id for the thumb tab gob
 *
 *	Returns:
 *		Length of the slidable region of the scrollbar
 *
\*****************************************************************************/
long StudioScrollbars::_CxScrollbar(long kidScrollbar, long kidThumb)
{
    AssertThis(0);

    long cxThumb, cxScrollbar;
    PGraphicsObject pgob;
    RC rc;

    // rightmost pos we can slide the thumb tab is the pos where it has
    // its right edge at the max pos of the scrollbar, or in other words, it
    // is its own width away from the max pos of the scrollbar

    // calculate the thumb tab width
    if (pvNil == (pgob = ((Application *)vpappb)->Pkwa()->PgobFromHid(kidThumb)))
        return 0;
    pgob->GetRc(&rc, cooLocal);
    cxThumb = rc.xpRight - rc.xpLeft + 1;
    // calculate the scrollbar width
    if (pvNil == (pgob = ((Application *)vpappb)->Pkwa()->PgobFromHid(kidScrollbar)))
        return 0;
    pgob->GetRc(&rc, cooLocal);
    cxScrollbar = rc.xpRight - rc.xpLeft + 1 - cxThumb;

    return cxScrollbar;
}

/*****************************************************************************\
 *
 *	Update
 *		Update the studio scrollbars.
 *
 *	Parameters:
 *		None.
 *
 *	Returns:
 *		Nothing.
 *
\*****************************************************************************/
void StudioScrollbars::Update(void)
{
    AssertThis(0);

    PScene pscen;
    String stn;
    PGraphicsObject pgob;
    RC rc;
    long xp, dxp;
    long cxScrollbar;

    // need a valid movie ptr, also a ptr to the current scene
    if ((pvNil == _pmvie) || (pvNil == (pscen = _pmvie->Pscen())))
        return;

    // update the frame scrollbar
    if (pvNil != (pgob = ((Application *)vpappb)->Pkwa()->PgobFromHid(kidFrameScrollbar)))
    {
        // source range: [first_frame, ..., last_frame]
        long cfrm = pscen->NfrmLast() - pscen->NfrmFirst() + 1;
        // source value: index of the current frame
        long ifrm = pscen->Nfrm() - pscen->NfrmFirst();

        pgob->GetRc(&rc, cooParent);
        if (cfrm < 2)
        {
            // special case to avoid divide by zero in scaling
            // we use cfrm - 1 as the size of the destination range so
            // the highest value will get mapped to the right endpoint
            xp = 0;
        }
        else
        {
            // source value should be in source range
            AssertIn(ifrm, 0, cfrm);

            // calculate destination range: mouse positions on scrollbar
            cxScrollbar = _CxScrollbar(kidFrameScrollbar, kidFrameThumb);

            // map the source value from the source range to the destination range
            xp = LwMulDiv(ifrm, cxScrollbar, cfrm - 1);
        }

        // move the frame thumb tab to the appropriate position
        if (pvNil != (pgob = ((Application *)vpappb)->Pkwa()->PgobFromHid(kidFrameThumb)))
        {
            pgob->GetPos(&rc, pvNil);
            dxp = xp - rc.xpLeft;
            ((PKidspaceGraphicObject)pgob)->FSetRep(chidNil, fgokNoAnim, ctgNil, dxp, 0, 0);
        }
    }

    // update the scene scrollbar
    if (pvNil != (pgob = ((Application *)vpappb)->Pkwa()->PgobFromHid(kidSceneScrollbar)))
    {
        // source range: [0, ..., num_scenes - 1]
        long cscen = _pmvie->Cscen();
        // source value: index of current scene
        long iscen = _pmvie->Iscen();

        pgob->GetRc(&rc, cooParent);
        if (cscen < 2)
        {
            // special case to avoid divide by zero in scaling
            // we use cscen - 1 as the size of the destination range so
            // the highest value will get mapped to the right endpoint
            xp = 0;
        }
        else
        {
            // source value should be in source range
            AssertIn(iscen, 0, cscen);

            // calculate destination range: mouse positions on scrollbar
            cxScrollbar = _CxScrollbar(kidSceneScrollbar, kidSceneThumb);

            // map the source value from the source range to the destination range
            xp = LwMulDiv(iscen, cxScrollbar, cscen - 1);
        }

        // move the scene thumb tab to the appropriate position
        if (pvNil != (pgob = ((Application *)vpappb)->Pkwa()->PgobFromHid(kidSceneThumb)))
        {
            pgob->GetPos(&rc, pvNil);
            dxp = xp - rc.xpLeft;
            ((PKidspaceGraphicObject)pgob)->FSetRep(chidNil, fgokNoAnim, ctgNil, dxp, 0, 0);
        }
    }

    // update the other stuff, frame and scene counters, fps

    // update frame counter
    if (_fNoAutoadjust)
    {
        stn.FFormatSz(PszLit("%4d"), static_cast<LegacyLong>(pscen->Nfrm() - _nfrmFirstOld + 1));
    }
    else
    {
        stn.FFormatSz(PszLit("%4d"), static_cast<LegacyLong>(pscen->Nfrm() - pscen->NfrmFirst() + 1));
    }
    _ptgobFrame->SetText(&stn);

    // update scene counter
    stn.FFormatSz(PszLit("%4d"), static_cast<LegacyLong>(_pmvie->Iscen() + 1));
    _ptgobScene->SetText(&stn);

#ifdef SHOW_FPS
    {
        long cfrmTail, cfrmCur;
        ulong tsTail, tsCur;
        float fps;

        /* Get current info */
        tsCur = TsCurrent();
        cfrmCur = _pmvie->Cnfrm();

        /* Get least recent frame registered */
        tsTail = _rgfdsc[_itsNext].ts;
        cfrmTail = _rgfdsc[_itsNext].cfrm;

        /* Register current frame */
        _rgfdsc[_itsNext].ts = tsCur;
        _rgfdsc[_itsNext++].cfrm = cfrmCur;

        if (tsTail < _pmvie->TsStart())
        {
            tsTail = _pmvie->TsStart();
            cfrmTail = 0;
        }

        Assert(_itsNext <= kctsFps, "Bogus fps next state");
        if (_itsNext == kctsFps)
            _itsNext = 0;

        fps = ((float)((cfrmCur - cfrmTail) * kdtsSecond)) / ((float)(tsCur - tsTail));

        stn.FFormatSz(PszLit("%2d.%02d fps"), static_cast<LegacyLong>(fps), static_cast<LegacyLong>((fps - (int)fps) * 100));
        _ptgobFps->SetText(&stn);
    }
#endif // SHOW_FPS
}

/*****************************************************************************\
 *
 *	Change the owner movie for these scroll bars
 *
 *	Parameters:
 *		pmvie - new movie
 *
 *	Returns:
 *		Nothing.
 *
\*****************************************************************************/
void StudioScrollbars::SetMvie(PMovie pmvie)
{
    _pmvie = pmvie;
    Update();
}

/*****************************************************************************\
 *
 *	Start a period of no autoadjusting on the scroll bars
 *
 *	Parameters:
 *		Nothing.
 *
 *	Returns:
 *		Nothing.
 *
\*****************************************************************************/
void StudioScrollbars::StartNoAutoadjust(void)
{
    AssertThis(0);

    _fNoAutoadjust = fTrue;

    Assert(_pmvie->Pscen() != pvNil, "Bad scene");
    _nfrmFirstOld = _pmvie->Pscen()->NfrmFirst();
    Update();
}

void StudioScrollbars::SetSndFrame(bool fSoundInFrame)
{
    long snoNew = fSoundInFrame ? kst2 : kst1;
    PKidspaceGraphicObject pgokThumb = (PKidspaceGraphicObject)vapp.Pkwa()->PgobFromHid(kidFrameThumb);

    if (pgokThumb != pvNil && pgokThumb->FIs(kclsKidspaceGraphicObject))
    {
        if (pgokThumb->Sno() != snoNew)
            pgokThumb->FChangeState(snoNew);
    }
    else
        Bug("Missing or invalid thumb GraphicsObject");
}

#ifdef DEBUG

/*****************************************************************************\
 *
 *	Mark memory used by the StudioScrollbars
 *
 *	Parameters:
 *		None.
 *
 *	Returns:
 *		Nothing.
 *
\*****************************************************************************/
void StudioScrollbars::MarkMem(void)
{
    AssertThis(0);

    StudioScrollbars_PAR::MarkMem();
}

/*****************************************************************************\
 *
 *	Assert the validity of the StudioScrollbars
 *
 *	Parameters:
 *		grf - bit array of options.
 *
 *	Returns:
 *		Nothing.
 *
\*****************************************************************************/
void StudioScrollbars::AssertValid(LegacyUlong grf)
{
    StudioScrollbars_PAR::AssertValid(fobjAllocated);
}

#endif // DEBUG
