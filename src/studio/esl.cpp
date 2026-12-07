/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

    esl.cpp: Easel classes

    Primary Author: ******
    Listener Easel: *****
    Review Status: REVIEWED - any changes to this file must be reviewed!

    Easel is the base class for all easels.  It handles cidEaselOk and
    cidEaselCancel commands, and calls the virtual _FAcceptChanges()
    function for cidEaselOk.

    Custom easels have their own command maps to handle specific messages,
    and implement _FAcceptChanges() to do the right thing.

***************************************************************************/
#include "studio.h"
#include <exception>
#include "document_storage_host.h"
#include "movie_sound.h"
ASSERTNAME

const long kcchMaxTdt = 50; // max length of a spletter

RTCLASS(Easel)
RTCLASS(EaselText)
RTCLASS(EaselActor)
RTCLASS(SpletterNameEditor)
RTCLASS(EaselListen)
RTCLASS(EaselRecord)

/***************************************************************************
    Function to build a GraphicsObjectBlock for creating a child GraphicsObject
***************************************************************************/
bool FBuildGcb(PGraphicsObjectBlock pgcb, long kidParent, long kidChild)
{
    AssertVarMem(pgcb);

    PKidspaceGraphicObject pgokPar;
    RC rcRel;

    pgokPar = (PKidspaceGraphicObject)vpapp->Pkwa()->PgobFromHid(kidParent);
    if (pvNil == pgokPar)
    {
        TrashVar(pgcb);
        return fFalse;
    }

    rcRel.Set(krelZero, krelZero, krelOne, krelOne);
    pgcb->Set(kidChild, pgokPar, fgobNil, kginDefault, pvNil, &rcRel);
    return fTrue;
}

/***************************************************************************
    Sets the given gok to the given state
***************************************************************************/
void SetGokState(long kid, long st)
{
    PKidspaceGraphicObject pgok;

    pgok = (PKidspaceGraphicObject)vpapp->Pkwa()->PgobFromHid(kid);
    if (pvNil != pgok && pgok->FIs(kclsKidspaceGraphicObject) && pgok->Sno() != st)
        pgok->FChangeState(st); // ignore failure
}

//
//
//
//  Easel (generic easel) stuff begins here
//
//
//

BEGIN_CMD_MAP(Easel, KidspaceGraphicObject)
ON_CID_GEN(cidEaselOk, &Easel::FCmdDismiss, pvNil)
ON_CID_GEN(cidEaselCancel, &Easel::FCmdDismiss, pvNil)
END_CMD_MAP_NIL()

/***************************************************************************
    Create a new easel
***************************************************************************/
PEasel Easel::PeslNew(PResourceCache prca, long kidParent, long kidEasel)
{
    AssertPo(prca, 0);

    GraphicsObjectBlock gcb;
    PEasel pesl;

    if (!FBuildGcb(&gcb, kidParent, kidEasel))
        return pvNil;
    pesl = NewObj Easel(&gcb);
    if (pvNil == pesl)
        return pvNil;
    if (!pesl->_FInit(prca, kidEasel))
    {
        ReleasePpo(&pesl);
        return pvNil;
    }
    AssertPo(pesl, 0);
    vpcex->EnqueueCid(cidEaselVisible);
    return pesl;
}

/***************************************************************************
    Initialize the easel and make it visible
***************************************************************************/
bool Easel::_FInit(PResourceCache prca, long kidEasel)
{
    AssertBaseThis(0);
    AssertPo(prca, 0);

    if (!Easel_PAR::_FInit(vpapp->Pkwa(), kidEasel, prca))
        return fFalse;
    if (!_FEnterState(ksnoInit))
        return fFalse;

    vpapp->DisableAccel();

    Studio::PauseActionButton();

    return fTrue;
}

/***************************************************************************
    Clean up and delete this easel
***************************************************************************/
Easel::~Easel(void)
{
    AssertBaseThis(0);

    vpapp->EnableAccel();
    Studio::ResumeActionButton();
}

/***************************************************************************
    Dismiss and delete this easel
***************************************************************************/
bool Easel::FCmdDismiss(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    if (pcmd->cid == cidEaselOk)
    {
        bool fDismissEasel = fTrue;

        // Could return fTrue here if _FAcceptChanges fails to abort
        // dismissal of easel, but instead we release anyway to be
        // consistent with browsers.
        _FAcceptChanges(&fDismissEasel);

        // If we did not accept the changes, (but nothing failed),
        // then we will not dismiss the easel.
        if (!fDismissEasel)
            return fTrue;
    }
    Release(); // destroys entire gob tree
    return fTrue;
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of the Easel.
***************************************************************************/
void Easel::AssertValid(LegacyUlong grf)
{
    Easel_PAR::AssertValid(fobjAllocated);
}

/***************************************************************************
    Mark memory used by the Easel
***************************************************************************/
void Easel::MarkMem(void)
{
    AssertThis(0);
    Easel_PAR::MarkMem();
}
#endif // DEBUG

//
//
//
//  EaselText (text easel) stuff begins here
//
//
//

BEGIN_CMD_MAP(EaselText, Easel)
ON_CID_GEN(cidEaselRotate, &EaselText::FCmdRotate, pvNil)
ON_CID_GEN(cidEaselTransmogrify, &EaselText::FCmdTransmogrify, pvNil)
ON_CID_GEN(cidEaselFont, &EaselText::FCmdStartPopup, pvNil)
ON_CID_GEN(cidEaselShape, &EaselText::FCmdStartPopup, pvNil)
ON_CID_GEN(cidEaselTexture, &EaselText::FCmdStartPopup, pvNil)
ON_CID_GEN(cidEaselSetFont, &EaselText::FCmdSetFont, pvNil)
ON_CID_GEN(cidEaselSetShape, &EaselText::FCmdSetShape, pvNil)
ON_CID_GEN(cidEaselSetColor, &EaselText::FCmdSetColor, pvNil)
END_CMD_MAP_NIL()

/***************************************************************************
    Create a new text easel.  If pactr is pvNil, this is for a new ThreeDText
    and pstnNew, tdtsNew, and ptagTdfNew will be used as initial values.
***************************************************************************/
PEaselText EaselText::PesltNew(PResourceCache prca, PMovie pmvie, PActor pactr, PString pstnNew, long tdtsNew, PTAG ptagTdfNew)
{
    AssertPo(prca, 0);
    AssertPo(pmvie, 0);
    AssertNilOrPo(pactr, 0);
    AssertNilOrPo(pstnNew, 0);
    if (tdtsNew != tdtsNil)
        AssertIn(tdtsNew, 0, tdtsLim);
    AssertNilOrVarMem(ptagTdfNew);

    PEaselText peslt;
    GraphicsObjectBlock gcb;

    if (!FBuildGcb(&gcb, kidBackground, kidSpltGlass))
        return pvNil;

    peslt = NewObj EaselText(&gcb);
    if (pvNil == peslt)
        return pvNil;
    if (!peslt->_FInit(prca, kidSpltGlass, pmvie, pactr, pstnNew, tdtsNew, ptagTdfNew))
    {
        ReleasePpo(&peslt);
        return pvNil;
    }
    AssertPo(peslt, 0);
    vpcex->EnqueueCid(cidEaselVisible);

    return peslt;
}

/***************************************************************************
    Set up this easel
***************************************************************************/
bool EaselText::_FInit(PResourceCache prca, long kidEasel, PMovie pmvie, PActor pactr, PString pstnNew, long tdtsNew, PTAG ptagTdfNew)
{
    AssertBaseThis(0);
    AssertPo(prca, 0);
    AssertPo(pmvie, 0);
    AssertNilOrPo(pactr, 0);
    Assert(pvNil == pactr || mm_template_owner_has_flag(pactr->Ptmpl(), MM_TEMPLATE_TEXT), "only use EaselText for ThreeDTexts");
    AssertNilOrPo(pstnNew, 0);
    if (tdtsNew != tdtsNil)
        AssertIn(tdtsNew, 0, tdtsLim);
    AssertNilOrVarMem(ptagTdfNew);

    GraphicsObjectBlock gcb;
    ScopedBodyCostume cost;
    String stn;
    bool fNewTdt = (pactr == pvNil);
    PThreeDText ptdt;

    _prca = prca;
    _pactr = pactr;
    _pmvie = pmvie;

    if (!EaselText_PAR::_FInit(prca, kidEasel))
        return fFalse;
    if (!FBuildGcb(&gcb, kidSpltPreviewFrame, CommandHandler::HidUnique()))
        return fFalse;

    _psflTdts = NewObj Shuffler;
    if (pvNil == _psflTdts)
        return fFalse;

    _psflTdf = NewObj Shuffler;
    if (pvNil == _psflTdf)
        return fFalse;

    _psflMtrl = NewObj Shuffler;
    if (pvNil == _psflMtrl)
        return fFalse;

    if (fNewTdt)
    {
        AssertPo(pstnNew, 0);
        AssertIn(tdtsNew, 0, tdtsLim);
        AssertVarMem(ptagTdfNew);

        const MMStringValue name = {pstnNew->Pst(), sizeof(achar)};
        const MMTag font = TextFontTag(*ptagTdfNew);
        ptdt = mm_brender_text_create(&name, tdtsNew, &font, &TagManager::TextFontProvider());
        if (pvNil == ptdt)
            return fFalse;
        _pape = ActorPreviewEntity::PapeNew(&gcb, ptdt, pvNil, 0, fFalse, _prca);
        mm_template_owner_release(ptdt);
        if (pvNil == _pape)
            return fFalse;
        stn = *pstnNew;
    }
    else
    {
        // We have to make a duplicate ThreeDText rather than use the existing one
        // because the user may experimentally change the ThreeDText, then hit Cancel.
        if (!cost.FGet(pactr->Pbody()))
            return fFalse;
        ptdt = mm_brender_text_duplicate(pactr->Ptmpl());
        if (pvNil == ptdt)
            return fFalse;
        _pape = ActorPreviewEntity::PapeNew(&gcb, ptdt, &cost, 0, fFalse, _prca);
        mm_template_owner_release(ptdt);
        if (pvNil == _pape)
            return fFalse;
        stn.SetSt(static_cast<PPascalString>(mm_template_owner_name(pactr->Ptmpl()).buffer));
    }

    // Set up the edit box
    if (!FBuildGcb(&gcb, kidSpltEditBox, CommandHandler::HidUnique()))
        return fFalse;
    EditParameter edpar(gcb._hid, gcb._pgob, gcb._grfgob, gcb._gin, &gcb._rcAbs, &gcb._rcRel, vpappb->OnnDefVariable(), 0,
                vpappb->DypTextDef(), tahLeft, tavCenter);
    _psne = SpletterNameEditor::PsneNew(&edpar, this, &stn);
    if (pvNil == _psne)
        return fFalse;
    _psne->Activate(fTrue);
    _psne->SetSel(0, _psne->IchMac(), fFalse); // select all of the text
    _psne->SetCursCno(_prca, kcrsIBeam);

    return fTrue;
}

/***************************************************************************
    Clean up and delete this easel.  Note that I don't need to delete
    _psne or _pape because they're GOBs and are automatically destroyed
    with the gob tree.
***************************************************************************/
EaselText::~EaselText(void)
{
    AssertBaseThis(0);
    ReleasePpo(&_psflTdts);
    ReleasePpo(&_psflTdf);
    ReleasePpo(&_psflMtrl);
    ReleasePpo(&_pbclTdf);
    ReleasePpo(&_pbclMtrl);
}

/***************************************************************************
    Handle a rotate command
***************************************************************************/
bool EaselText::FCmdRotate(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    _pape->ChangeView();

    return fTrue;
}

/***************************************************************************
    Handle a transmogrify command (pick a random shape, font, and material)
***************************************************************************/
bool EaselText::FCmdTransmogrify(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    LegacyLong tdts;
    ChunkIdentification cki;
    long ithd;
    ThumbnailDescriptor thd{};
    TAG tagTdf;
    TAG tagMtrl;

    vpappb->BeginLongOp();

    // Pick a random shape
    tdts = _psflTdts->LwNext(tdtsLim);

    // Pick a random font
    if (pvNil == _pbclTdf)
    {
        cki.ctg = kctgTfth;
        cki.cno = cnoNil;
        _pbclTdf = BrowserContentList::PbclNew(pvNil, &cki, ctgNil, pvNil, fTrue);
    }
    if (_pbclTdf != pvNil && _pbclTdf->IthdMac() != 0)
    {
        ithd = _psflTdf->LwNext(_pbclTdf->IthdMac());
        _pbclTdf->GetThd(ithd, &thd);
        TagFromCore(&tagTdf, thd.tag);
        if (vptagm->FCacheTagToHD(&tagTdf))
        {
            // Failure here is harmless
            _pape->FChangeTdt(pvNil, tdts, &tagTdf);
        }
    }

    // Pick a random material
    if (pvNil == _pbclMtrl)
    {
        cki.ctg = kctgMtth;
        cki.cno = cnoNil;
        _pbclMtrl = BrowserContentList::PbclNew(pvNil, &cki, ctgNil, pvNil, fTrue);
    }
    if (_pbclMtrl != pvNil && _pbclMtrl->IthdMac() != 0)
    {
        ithd = _psflMtrl->LwNext(_pbclMtrl->IthdMac());
        _pbclMtrl->GetThd(ithd, &thd);
        TagFromCore(&tagMtrl, thd.tag);
        if (vptagm->FCacheTagToHD(&tagMtrl))
        {
            // Failure here is harmless
            _pape->FSetTdtMtrl(&tagMtrl);
        }
    }

    vpappb->EndLongOp();

    return fTrue;
}

/***************************************************************************
    Start a popup
***************************************************************************/
bool EaselText::FCmdStartPopup(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    ChunkIdentification ckiGPar;
    long kid;
    long ithumSelect = ivNil;
    long sidSelect = vpapp->SidProduct();
    long cidSelect;
    TAG tagTdf;
    LegacyLong tdts;
    ChunkNumber cnoSelect;

    ckiGPar.cno = cnoNil;

    switch (pcmd->cid)
    {
    case cidEaselFont:
        ckiGPar.ctg = kctgTfth;
        kid = kidSpltsFont;
        _pape->GetTdtInfo(pvNil, pvNil, &tagTdf);
        ithumSelect = tagTdf.cno;
        sidSelect = tagTdf.sid;
        cidSelect = cidEaselSetFont;
        break;

    case cidEaselShape:
        ckiGPar.ctg = kctgTsth;
        kid = kidSpltsShape;
        _pape->GetTdtInfo(pvNil, &tdts, pvNil);
        ithumSelect = tdts;
        cidSelect = cidEaselSetShape;
        break;

    case cidEaselTexture:
        ckiGPar.ctg = kctgMtth;
        if (_pape->FGetTdtMtrlCno(&cnoSelect))
            ithumSelect = cnoSelect;
        else
            ithumSelect = ivNil;
        kid = kidSpltsColor;
        cidSelect = cidEaselSetColor;
        break;

    default:
        Bug("Invalid cid for EaselText::FCmdStartPopup");
        break;
    }

    MenuPopup::PmpNew(kidSpltBackground, kid, _prca, pcmd, kbwsCnoRoot, ithumSelect, sidSelect, ckiGPar, ctgNil, this,
               cidSelect, fTrue);

    return fTrue;
}

/***************************************************************************
    Handle a command to change the font
***************************************************************************/
bool EaselText::FCmdSetFont(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    TAG tagTdfOld;
    TAG tagTdfNew;

    tagTdfNew.sid = pcmd->rglw[1];
    tagTdfNew.cache = pvNil;
    tagTdfNew.ctg = kctgTdf;
    tagTdfNew.cno = pcmd->rglw[0];

    _pape->GetTdtInfo(pvNil, pvNil, &tagTdfOld);
    if (fcmpEq == vptagm->FcmpCompareTags(&tagTdfOld, &tagTdfNew))
        return fTrue; // nothing to do

    // If FChangeTdt fails, someone will report the error
    if (vptagm->FCacheTagToHD(&tagTdfNew))
        _pape->FChangeTdt(pvNil, tdtsNil, &tagTdfNew);

    return fTrue;
}

/***************************************************************************
    Handle a command to change the shape
***************************************************************************/
bool EaselText::FCmdSetShape(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    LegacyLong tdtsOld;
    LegacyLong tdtsNew = pcmd->rglw[0];

    _pape->GetTdtInfo(pvNil, &tdtsOld, pvNil);
    // If FChangeTdt fails, someone will report the error
    if (tdtsOld != tdtsNew)
        _pape->FChangeTdt(pvNil, tdtsNew, pvNil);

    return fTrue;
}

/***************************************************************************
    Handle a command to change the color
***************************************************************************/
bool EaselText::FCmdSetColor(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    TAG tagTdfNew;

    tagTdfNew.sid = pcmd->rglw[1];
    tagTdfNew.cache = pvNil;
    tagTdfNew.ctg = kctgMtrl;
    tagTdfNew.cno = pcmd->rglw[0];

    // If FSetTdtMtrl fails, someone will report the error
    if (vptagm->FCacheTagToHD(&tagTdfNew))
        _pape->FSetTdtMtrl(&tagTdfNew);

    return fTrue;
}

/***************************************************************************
    Update the ActorPreviewEntity when the text of the SpletterNameEditor changed
***************************************************************************/
bool EaselText::FTextChanged(PString pstnNew)
{
    AssertBaseThis(0); // we may still be setting up the EaselText
    AssertPo(pstnNew, 0);

    return _pape->FChangeTdt(pstnNew, tdtsNil, pvNil);
}

static MMActorCostumeBatch PreviewCostumes(ActorPreviewEntity *preview)
{
    return {preview, MMI32(preview->Cbset()), [](void *p, MMI32 set, MMActorCostumeChange *change) -> int {
        tribool material;
        long costume;
        TAG tag;
        if (!static_cast<ActorPreviewEntity *>(p)->FGetMaterial(set, &material, &costume, &tag))
            return 0;
        *change = {TagToCore(tag), set, MMI32(costume), !material};
        return 1;
    }};
}

/***************************************************************************
    Make the changes to pactr
***************************************************************************/
bool EaselText::_FAcceptChanges(bool *pfDismissEasel)
{
    AssertThis(0);
    AssertVarMem(pfDismissEasel);

    long ich;
    bool fNonSpaceFound = fFalse;
    PThreeDText ptdtOld;
    String stnOld;
    LegacyLong tdtsOld;
    TAG tagTdfOld;
    String stnNew;
    LegacyLong tdtsNew;
    TAG tagTdfNew;
    long cbset;
    long ibset;
    tribool fMtrl;
    long cmid;
    TAG tagMtrl;

    if (pvNil == _pactr) // new ThreeDText
    {
        _pape->GetTdtInfo(&stnNew, &tdtsNew, &tagTdfNew);
        for (ich = 0; ich < stnNew.Cch(); ich++)
        {
            if (stnNew.Psz()[ich] != ChLit(' '))
            {
                fNonSpaceFound = fTrue;
                break;
            }
        }
        if (!fNonSpaceFound)
        {
            // user deleted all text, so treat like a cancel
            vpcex->EnqueueCid(cidEaselClosing, pvNil, pvNil, fFalse);
            return fTrue;
        }
        if (!_pmvie->FInsTdt(&stnNew, tdtsNew, &tagTdfNew))
            goto LFail;
        _pactr = _pmvie->Pscen()->PactrSelected();

        cbset = _pape->Cbset();
        // Now apply costume changes
        for (ibset = 0; ibset < cbset; ibset++)
        {
            if (_pape->FGetMaterial(ibset, &fMtrl, &cmid, &tagMtrl))
            {
                if (!_pactr->FSetCostumeCore(ibset, &tagMtrl, cmid, (tribool)!fMtrl))
                    goto LFail;
            }
        }
        _pmvie->PmvuCur()->StartPlaceActor();
    }
    else
    {
        ptdtOld = (PThreeDText)_pactr->Ptmpl();

        stnOld.SetSt(static_cast<PPascalString>(mm_template_owner_name(ptdtOld).buffer));
        const auto descriptor = mm_template_owner_descriptor(ptdtOld);
        tdtsOld = descriptor->shape;
        TagFromCore(&tagTdfOld, descriptor->font);
        _pape->GetTdtInfo(&stnNew, &tdtsNew, &tagTdfNew);
        if (stnOld.FEqual(&stnNew) && tdtsOld == tdtsNew && fcmpEq == TagManager::FcmpCompareTags(&tagTdfOld, &tagTdfNew))
        {
            if (!_pactr->FSetCostumes(PreviewCostumes(_pape), nullptr, nullptr))
                goto LFail;
        }
        else
        {
            const auto costumes = PreviewCostumes(_pape);
            if (!_pmvie->FChangeActrTdt(_pactr, &stnNew, tdtsNew, &tagTdfNew, &costumes))
                goto LFail;
        }
    }
    vpcex->EnqueueCid(cidEaselClosing, pvNil, pvNil, fTrue);
    if (_pmvie->Pscen()->PactrFromArid(_pactr->Arid()) == _pactr)
        _pmvie->Pscen()->SelectActr(_pactr);
    return fTrue;
LFail:
    if (_pactr != pvNil)
        PushErc(ercSoc3DWordChange);
    else
        PushErc(ercSoc3DWordCreate);
    return fFalse;
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of the EaselText.
***************************************************************************/
void EaselText::AssertValid(LegacyUlong grf)
{
    EaselText_PAR::AssertValid(fobjAllocated);
    AssertPo(_pmvie, 0);
    AssertNilOrPo(_pactr, 0);
    AssertPo(_pape, 0);
    AssertPo(_psne, 0);
    AssertPo(_prca, 0);
    AssertPo(_psflTdts, 0);
    AssertPo(_psflTdf, 0);
    AssertPo(_psflMtrl, 0);
    AssertNilOrPo(_pbclTdf, 0);
    AssertNilOrPo(_pbclMtrl, 0);
}

/***************************************************************************
    Mark memory used by the EaselText.  The _pape and _psne are marked
    automatically with the GraphicsObject tree.
***************************************************************************/
void EaselText::MarkMem(void)
{
    AssertThis(0);
    EaselText_PAR::MarkMem();
    MarkMemObj(_psflTdts);
    MarkMemObj(_psflTdf);
    MarkMemObj(_psflMtrl);
    MarkMemObj(_pbclTdf);
    MarkMemObj(_pbclMtrl);
}
#endif // DEBUG

//
//
//
//  SpletterNameEditor (spletter name editor) stuff begins here
//
//
//

/***************************************************************************
    Create a new spletter name editor with initial string pstnInit.  Text
    change notifications will be sent to peslt.
***************************************************************************/
PSpletterNameEditor SpletterNameEditor::PsneNew(PEditParameter pedpar, PEaselText peslt, PString pstnInit)
{
    AssertVarMem(pedpar);
    AssertBasePo(peslt, 0);
    AssertPo(pstnInit, 0);

    PSpletterNameEditor psne;

    psne = NewObj SpletterNameEditor(pedpar);
    if (pvNil == psne)
        return pvNil;

    if (!psne->_FInit())
    {
        ReleasePpo(&psne);
        return pvNil;
    }

    psne->_peslt = peslt;
    psne->SetStn(pstnInit, fFalse);
    return psne;
}

/***************************************************************************
    Trap the default FReplace to prevent illegal strings and to notify the
    EaselText that the text has changed.
***************************************************************************/
bool SpletterNameEditor::FReplace(achar *prgch, long cchIns, long ich1, long ich2, long gin)
{
    AssertThis(0);

    String stnOld;
    String stnNew;

    GetStn(&stnOld);

    // Note that gin is forced to ginNil here so there's no flicker if
    // the resulting text is illegal
    if (!SpletterNameEditor_PAR::FReplace(prgch, cchIns, ich1, ich2, ginNil))
        return fFalse;

    // Look for illegal strings:
    GetStn(&stnNew);
    if (stnNew.Cch() > kcchMaxTdt)
    {
        SetStn(&stnOld, fFalse);
        GetStn(&stnNew);
    }
#ifdef DEBUG
    else if (stnNew.Cch() == 5 && stnNew.Psz()[0] == ChLit(')') && stnNew.Psz()[4] == ChLit('('))
    {
        // Hack for testing: ")xxx(" changes the ThreeDText to
        // all ASCII values from xxx to xxx + kcchMaxTdt (or up to chNil).
        String stnT;
        achar rgch[kcchMaxTdt];
        LegacyLong ichStart;
        long ich;
        long cch = 0;

        stnT.SetRgch(&stnNew.Psz()[1], 3);
        if (stnT.FGetLw(&ichStart, 10))
        {
            for (ich = 0; ich < kcchMaxTdt; ich++)
            {
                rgch[ich] = (achar)ichStart + (achar)ich;
                if (rgch[ich] == chNil)
                    break;
                cch++;
            }
            SpletterNameEditor_PAR::FReplace(rgch, cch, 0, IchMac(), fFalse);
            GetStn(&stnNew);
        }
    }
#endif // DEBUG

    // Notify the easel so the ThreeDText can be updated
    if (!_peslt->FTextChanged(&stnNew))
        SetStn(&stnOld, fFalse);

    // Now do the actual update
    _UpdateLn(0, 1, 1, _dypLine, gin);

    return fTrue;
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of the SpletterNameEditor.
***************************************************************************/
void SpletterNameEditor::AssertValid(LegacyUlong grf)
{
    SpletterNameEditor_PAR::AssertValid(fobjAllocated);
    AssertBasePo(_peslt, 0);
}

/***************************************************************************
    Mark memory used by the SpletterNameEditor
***************************************************************************/
void SpletterNameEditor::MarkMem(void)
{
    AssertThis(0);
    SpletterNameEditor_PAR::MarkMem();
}
#endif // DEBUG

//
//
//
//  EaselActor (actor easel) stuff begins here
//
//
//

BEGIN_CMD_MAP(EaselActor, Easel)
ON_CID_GEN(cidEaselRotate, &EaselActor::FCmdRotate, pvNil)
ON_CID_GEN(cidEaselCostumes, &EaselActor::FCmdTool, pvNil)
ON_CID_GEN(cidEaselAccessories, &EaselActor::FCmdTool, pvNil)
END_CMD_MAP_NIL()

/***************************************************************************
    Create a new actor easel
***************************************************************************/
PEaselActor EaselActor::PeslaNew(PResourceCache prca, PMovie pmvie, PActor pactr)
{
    AssertPo(prca, 0);
    AssertPo(pmvie, 0);
    AssertPo(pactr, 0);

    PEaselActor pesla;
    GraphicsObjectBlock gcb;

    if (!FBuildGcb(&gcb, kidBackground, kidCostGlass))
        return pvNil;

    pesla = NewObj EaselActor(&gcb);
    if (pvNil == pesla)
        return pvNil;
    if (!pesla->_FInit(prca, kidCostGlass, pmvie, pactr))
    {
        ReleasePpo(&pesla);
        return pvNil;
    }
    AssertPo(pesla, 0);
    vpcex->EnqueueCid(cidEaselVisible);

    return pesla;
}

/***************************************************************************
    Set up this easel
***************************************************************************/
bool EaselActor::_FInit(PResourceCache prca, long kidEasel, PMovie pmvie, PActor pactr)
{
    AssertBaseThis(0);
    AssertPo(prca, 0);
    AssertPo(pmvie, 0);
    AssertPo(pactr, 0);

    GraphicsObjectBlock gcb;
    ScopedBodyCostume cost;
    String stn;
    EditParameter edpar;

    if (!EaselActor_PAR::_FInit(prca, kidEasel))
        return fFalse;
    if (!cost.FGet(pactr->Pbody()))
        return fFalse;
    if (!FBuildGcb(&gcb, kidCostPreviewFrame, CommandHandler::HidUnique()))
        return fFalse;
    _pape = ActorPreviewEntity::PapeNew(&gcb, pactr->Ptmpl(), &cost, pactr->AnidCur(), fFalse, prca);
    if (pvNil == _pape)
        return fFalse;
    _pape->SetToolIncCmtl();

    if (!FBuildGcb(&gcb, kidCostEditBox, CommandHandler::HidUnique()))
        return fFalse;
    edpar.Set(gcb._hid, gcb._pgob, gcb._grfgob, gcb._gin, &gcb._rcAbs, &gcb._rcRel, vpappb->OnnDefVariable(), 0,
              vpappb->DypTextDef(), tahLeft, tavCenter);
    _pmvie = pmvie;
    _pactr = pactr;
    _pactr->GetName(&stn);
    _pedsl = EditControlSingleLine::PedslNew(&edpar);
    if (pvNil == _pedsl)
        return fFalse;
    _pedsl->SetStn(&stn);
    _pedsl->SetSel(0, _pedsl->IchMac()); // select all of the text
    _pedsl->Activate(fTrue);
    _pedsl->SetCursCno(prca, kcrsIBeam);

    return fTrue;
}

/***************************************************************************
    Clean up and delete this easel.  Note that I don't need to delete
    _pedsl or _pape because they're GOBs and are automatically destroyed
    with the gob tree.
***************************************************************************/
EaselActor::~EaselActor(void)
{
    AssertBaseThis(0);
}

/***************************************************************************
    Handle a rotate command
***************************************************************************/
bool EaselActor::FCmdRotate(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    _pape->ChangeView();

    return fTrue;
}

/***************************************************************************
    Handle a tool change command
***************************************************************************/
bool EaselActor::FCmdTool(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    switch (pcmd->cid)
    {
    case cidEaselAccessories:
        _pape->SetToolIncAccessory();
        break;

    case cidEaselCostumes:
        _pape->SetToolIncCmtl();
        break;

    default:
        Bug("unexpected cid");
        break;
    }

    return fTrue;
}

/***************************************************************************
    Make the changes to _pactr
***************************************************************************/
bool EaselActor::_FAcceptChanges(bool *pfDismissEasel)
{
    AssertThis(0);
    AssertVarMem(pfDismissEasel);

    String stnOld;
    String stnNew;
    _pactr->GetName(&stnOld);
    _pedsl->GetStn(&stnNew);
    String *name = nullptr;
    if (!stnOld.FEqual(&stnNew))
    {
        for (long ich = 0; ich < stnNew.Cch(); ich++)
        {
            if (stnNew.Psz()[ich] != ChLit(' '))
            {
                name = &stnNew;
                break;
            }
        }
    }
    return _pactr->FSetCostumes(PreviewCostumes(_pape), &stnOld, name);
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of the EaselActor.
***************************************************************************/
void EaselActor::AssertValid(LegacyUlong grf)
{
    EaselActor_PAR::AssertValid(fobjAllocated);
    AssertPo(_pmvie, 0);
    AssertPo(_pactr, 0);
    AssertPo(_pape, 0);
    AssertPo(_pedsl, 0);
}

/***************************************************************************
    Mark memory used by the EaselActor.  The _pape and _pedsl are marked
    automatically with the GraphicsObject tree.
***************************************************************************/
void EaselActor::MarkMem(void)
{
    AssertThis(0);
    EaselActor_PAR::MarkMem();
}
#endif // DEBUG

//
//
//  EaselListen (EaSeL Listener)
//	The Listener displays either all background sounds or the
//  actor Sound Effects and the actor Speech sounds of highest precedence.
//  Note:  A sounder speech sound takes precedence over a motion match
//  speech sound
//

BEGIN_CMD_MAP(EaselListen, Easel)
ON_CID_GEN(cidEaselVol, &EaselListen::FCmdVlm, pvNil)
ON_CID_GEN(cidEaselPlay, &EaselListen::FCmdPlay, pvNil)
END_CMD_MAP_NIL()

/***************************************************************************
    Create a new listener easel
***************************************************************************/
PEaselListen EaselListen::PesllNew(PResourceCache prca, PMovie pmvie, PActor pactr)
{
    AssertPo(prca, 0);
    AssertPo(pmvie, 0);
    AssertNilOrPo(pactr, 0);

    PEaselListen pesll;
    GraphicsObjectBlock gcb;
    long kidGlass;

    if (pvNil == pactr)
        kidGlass = kidListenGlassBkgd;
    else
        kidGlass = kidListenGlassActor;

    if (!FBuildGcb(&gcb, kidBackground, kidGlass))
        return pvNil;

    pesll = NewObj EaselListen(&gcb);
    if (pvNil == pesll)
        return pvNil;
    if (!pesll->_FInit(prca, kidGlass, pmvie, pactr))
    {
        ReleasePpo(&pesll);
        return pvNil;
    }
    AssertPo(pesll, 0);
    vpcex->EnqueueCid(cidEaselVisible);

    return pesll;
}

namespace
{
struct ListenerControls
{
    long volume, icon, name;
};

constexpr ListenerControls listenerControls[MM_STUDIO_LISTENER_SLOTS] = {
    {kidListenVolSpeech, kidListenSpeechIcon, kidListenEditBoxSpeech},
    {kidListenVolFX, kidListenFXIcon, kidListenEditBoxFX},
    {kidListenVolSpeechMM, kidListenSpeechMMIcon, kidListenEditBoxSpeechMM},
    {kidListenVolFXMM, kidListenFXMMIcon, kidListenEditBoxFXMM},
    {kidListenVolMidi, kidListenMidiIcon, kidListenEditBoxMidi}
};

MMI32 ListenerSlotForControl(long kid, long ListenerControls::*control)
{
    for (MMI32 slot = 0; slot < MM_STUDIO_LISTENER_SLOTS; ++slot)
        if (listenerControls[slot].*control == kid)
            return slot;
    return MM_STUDIO_LISTENER_SLOTS;
}
} // namespace

struct EaselListen::ListenerHost : DocumentStorageHost
{
    EaselListen &easel;
    const MMStudioListenerServices services = {
        this, Query, ReleaseTags, Fetch, SetName, ShowControls, Stop, Play, Apply};

    explicit ListenerHost(EaselListen &easel) : DocumentStorageHost(nullptr), easel(easel) {}

    static int Query(void *context, MMI32 style, int motionMatch, MMStudioListenerRow *row)
    {
        auto &host = *static_cast<ListenerHost *>(context);
        PDynamicArray list = nullptr;
        long volume = 0;
        bool loop = false;
        const int status = host.Guard([&] {
            auto &easel = host.easel;
            const bool ok = easel._pactr ? easel._pactr->FQuerySnd(style, motionMatch != 0, &list, &volume, &loop)
                                       : easel._pscen->FQuerySnd(style, &list, &volume, &loop);
            if (ok && list)
                row->count = static_cast<MMU32>(list->IvMac());
            return int(ok);
        });
        row->tags = list;
        row->initial_volume = volume;
        row->loop = loop;
        return status;
    }

    static int ReleaseTags(void *context, void *tags)
    {
        auto &host = *static_cast<ListenerHost *>(context);
        const auto firstException = host.exception;
        const int status = host.Guard([&] {
            static_cast<PDynamicArray>(tags)->Release();
            return 1;
        });
        if (firstException)
            host.exception = firstException;
        return status;
    }

    static int Fetch(void *context, void *tags, MMU32 index, MMSoundOwner **sound)
    {
        return static_cast<ListenerHost *>(context)->Guard([&] {
            TAG tag;
            static_cast<PDynamicArray>(tags)->Get(index, &tag);
            *sound = EngineSound::Fetch(&tag);
            return int(*sound != nullptr);
        });
    }

    static int SetName(void *context, MMStudioListenerSlot slot, MMSoundOwner *sound)
    {
        return static_cast<ListenerHost *>(context)->Guard([&] {
            const auto text = TextGraphicsObject::PtgobCreate(listenerControls[slot].name, idsListenFont, tavCenter);
            if (!text)
            {
                Warn("missing edit box");
                return 0;
            }
            String name;
            EngineSound::GetName(sound, &name);
            text->SetText(&name);
            return 1;
        });
    }

    static int ShowControls(void *context, MMStudioListenerSlot slot, MMI32 volume, MMStudioListenerIcon icon)
    {
        return static_cast<ListenerHost *>(context)->Guard([&] {
            constexpr long states[] = {kstListenSounder, kstListenLooper, kstListenSounderChain, kstListenMatcher};
            const auto &controls = listenerControls[slot];
            const auto kwa = vpapp->Pkwa();
            vpcex->EnqueueCid(cidListenVolSet, kwa->PgobFromHid(controls.volume), pvNil, volume);
            const auto gob = kwa->PgobFromHid(controls.icon);
            if (gob && gob->FIs(kclsKidspaceGraphicObject))
                static_cast<PKidspaceGraphicObject>(gob)->FChangeState(states[icon]);
            return 1;
        });
    }

    static int Stop(void *context)
    {
        return static_cast<ListenerHost *>(context)->Guard([] {
            StopAllMovieSounds();
            return 1;
        });
    }

    static int Play(void *context, const MMFrameSoundRequest *request)
    {
        return static_cast<ListenerHost *>(context)->Guard([&] {
            mm_kauai_movie_sound_play(vpsndm, request);
            return 1;
        });
    }

    static int Apply(void *context, const MMSoundLevelEdit *edits, MMU32 count)
    {
        auto &host = *static_cast<ListenerHost *>(context);
        return host.Guard([&] {
            auto &easel = host.easel;
            return int(easel._pmvie->FApplyListenerEdits(easel._pscen, easel._pactr, edits, count));
        });
    }
};

bool EaselListen::_FInit(PResourceCache prca, long kidEasel, PMovie pmvie, PActor pactr)
{
    AssertBaseThis(0);
    AssertPo(prca, 0);
    AssertPo(pmvie, 0);
    AssertNilOrPo(pactr, 0);

    if (!EaselListen_PAR::_FInit(prca, kidEasel))
        return fFalse;
    _pmvie = pmvie;
    _pscen = pmvie->Pscen();
    _pactr = pactr;

    ListenerHost host(*this);
    const int status = mm_studio_listener_init(&_listener, pactr != nullptr, pactr ? pactr->Arid() : 0, &host.services);
    host.Rethrow();
    return status > 0;
}

EaselListen::~EaselListen(void)
{
    AssertBaseThis(0);
    ListenerHost host(*this);
    mm_studio_listener_dispose(&_listener, &host.services);
    host.Rethrow();
}

bool EaselListen::FCmdVlm(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    const auto slot = ListenerSlotForControl(pcmd->rglw[0], &ListenerControls::volume);
    if (!mm_studio_listener_volume(&_listener, slot, pcmd->rglw[1]))
        Bug("Invalid kid");
    return fTrue;
}

bool EaselListen::FCmdPlay(PCommand pcmd)
{
    AssertVarMem(pcmd);
    AssertNilOrPo(_pactr, 0);

    const auto slot = ListenerSlotForControl(pcmd->rglw[0], &ListenerControls::name);
    ListenerHost host(*this);
    const int status = mm_studio_listener_preview(&_listener, slot, FPure(pcmd->rglw[1]), &host.services);
    host.Rethrow();
    if (!status)
        Bug("Invalid Vlm type");
    return fTrue;
}

bool EaselListen::_FAcceptChanges(bool *pfDismissEasel)
{
    AssertThis(0);
    AssertVarMem(pfDismissEasel);

    ListenerHost host(*this);
    const int status = mm_studio_listener_accept(&_listener, &host.services);
    host.Rethrow();
    return status > 0;
}

#ifdef DEBUG
void EaselListen::AssertValid(LegacyUlong grf)
{
    EaselListen_PAR::AssertValid(fobjAllocated);
    for (const auto &row : _listener.rows)
        AssertNilOrPo(static_cast<PDynamicArray>(row.tags), 0);
}

void EaselListen::MarkMem(void)
{
    AssertThis(0);
    EaselListen_PAR::MarkMem();
    for (const auto &row : _listener.rows)
        MarkMemObj(static_cast<PDynamicArray>(row.tags));
}
#endif // DEBUG

//
//
//  EaselRecord (Sound recording easel) stuff begins here
//
//

BEGIN_CMD_MAP(EaselRecord, Easel)
ON_CID_GEN(cidEaselRecord, &EaselRecord::FCmdRecord, pvNil)
ON_CID_GEN(cidEaselPlay, &EaselRecord::FCmdPlay, pvNil)
ON_CID_GEN(cidAlarm, &EaselRecord::FCmdUpdateMeter, pvNil)
END_CMD_MAP_NIL()

/***************************************************************************
    Create a new sound recording easel
***************************************************************************/
PEaselRecord EaselRecord::PeslrNew(PResourceCache prca, PMovie pmvie, bool fSpeech, PString pstnNew)
{
    AssertPo(prca, 0);
    AssertPo(pmvie, 0);
    AssertPo(pstnNew, 0);

    PEaselRecord peslr;
    GraphicsObjectBlock gcb;

    if (!FBuildGcb(&gcb, kidBackground, kidRecordGlass))
        return pvNil;

    peslr = NewObj EaselRecord(&gcb);
    if (pvNil == peslr)
        return pvNil;
    if (!peslr->_FInit(prca, kidRecordGlass, pmvie, fSpeech, pstnNew))
    {
        ReleasePpo(&peslr);
        return pvNil;
    }
    AssertPo(peslr, 0);
    vpcex->EnqueueCid(cidEaselVisible);

    return peslr;
}

struct EaselRecord::RecorderHost : DocumentStorageHost
{
    EaselRecord &easel;
    const MMStudioRecorderServices services = {this, Open, Device, Time, Effect};

    explicit RecorderHost(EaselRecord &easel) : DocumentStorageHost(nullptr), easel(easel) {}

    static int Open(void *context, MMI32 rate, MMI32 channels, MMI32 bytesPerSample, MMU32 duration)
    {
        auto &host = *static_cast<RecorderHost *>(context);
        return host.Guard([&] {
            host.easel._psrec = SoundRecorder::PsrecNew(rate, channels, bytesPerSample, duration);
            return int(host.easel._psrec != nullptr);
        });
    }

    static int Device(void *context, MMStudioRecorderDevice command)
    {
        auto &host = *static_cast<RecorderHost *>(context);
        return host.Guard([&] {
            auto recorder = host.easel._psrec;
            switch (command)
            {
            case MM_STUDIO_RECORDER_START: return int(recorder->FStart());
            case MM_STUDIO_RECORDER_STOP: return int(recorder->FStop());
            case MM_STUDIO_RECORDER_PLAY: return int(recorder->FPlay());
            case MM_STUDIO_RECORDER_RECORDING: return int(recorder->FRecording());
            case MM_STUDIO_RECORDER_PLAYING: return int(recorder->FPlaying());
            case MM_STUDIO_RECORDER_HAVE_SOUND: return int(recorder->FHaveSound());
            }
            return 0;
        });
    }

    static int Time(void *, MMU32 *milliseconds)
    {
        *milliseconds = TsCurrent();
        return 1;
    }

    static int Effect(void *context, MMStudioRecorderEffect effect, MMI32 value)
    {
        auto &host = *static_cast<RecorderHost *>(context);
        return host.Guard([&] {
            auto &easel = host.easel;
            switch (effect)
            {
            case MM_STUDIO_RECORDER_START_CLOCK: easel._clok.Start(0); break;
            case MM_STUDIO_RECORDER_ALARM: return int(easel._clok.FSetAlarm(value, &easel));
            case MM_STUDIO_RECORDER_METER:
            {
                const auto gob = vpapp->Pkwa()->PgobFromHid(kidRecordSoundLength);
                if (gob)
                    vpcex->EnqueueCid(cidRecordSetLength, gob, 0, value, 0, 0, 0);
                else if (easel._recorder.recording)
                {
                    Bug("where's the sound length gok?");
                }
                break;
            }
            case MM_STUDIO_RECORDER_RECORD_BUTTON:
                SetGokState(kidRecordRecord, value ? kstSelected : kstDefault);
                break;
            case MM_STUDIO_RECORDER_PLAY_BUTTON: SetGokState(kidRecordPlay, kstDefault); break;
            case MM_STUDIO_RECORDER_BUSY: PushErc(ercSndamWaveDeviceBusy); break;
            case MM_STUDIO_RECORDER_MISSING_NAME: PushErc(ercSocNoSoundName); break;
            }
            return 1;
        });
    }
};

struct EaselRecord::RecordingFileHost
{
    RecorderHost &host;
    Filename temporary;
    String name;
    PFileObject file = nullptr;
    const MMStudioRecordingFileServices services = {this, Effect};

    explicit RecordingFileHost(RecorderHost &host) : host(host) {}

    static int Effect(void *context, MMStudioRecordingFileEffect effect, MMI32 style, MMU32 *chunk)
    {
        auto &output = *static_cast<RecordingFileHost *>(context);
        auto &host = output.host;
        const auto firstException = host.exception;
        const int status = host.Guard([&] { return output.Run(effect, style, chunk); });
        if (firstException)
            host.exception = firstException;
        return status;
    }

    int Run(MMStudioRecordingFileEffect effect, MMI32 style, MMU32 *chunk)
    {
        auto &easel = host.easel;
        switch (effect)
        {
        case MM_STUDIO_RECORDING_READ_NAME:
            easel._pedsl->GetStn(&name);
            return name.Cch() > 0;
        case MM_STUDIO_RECORDING_TEMP_PATH: return temporary.FGetTemp();
        case MM_STUDIO_RECORDING_WRITE_WAVE: return easel._psrec->FSave(&temporary);
        case MM_STUDIO_RECORDING_OPEN_WAVE:
            file = FileObject::PfilOpen(&temporary, ffilNil);
            return file != nullptr;
        case MM_STUDIO_RECORDING_IMPORT_WAVE:
        {
            ChunkNumber cno;
            if (!easel._pmvie->FCopySndFileToMvie(file, style, &cno, &name))
                return 0;
            *chunk = cno;
            return 1;
        }
        case MM_STUDIO_RECORDING_SELECT_SOUND:
        {
            const long kid = style == MM_SOUND_STYLE_SPEECH ? kidSpeechGlass : kidFXGlass;
            vpcex->EnqueueCid(cidBrowserSelectThum, vpappb->PcmhFromHid(kid), pvNil, *chunk, ksidUseCrf, 1, 1);
            return 1;
        }
        case MM_STUDIO_RECORDING_CLOSE_WAVE:
            ReleasePpo(&file);
            return 1;
        case MM_STUDIO_RECORDING_DELETE_WAVE:
            if (temporary.TExists() == tYes && !temporary.FDelete())
            {
                Warn("Couldn't delete temp sound file");
            }
            return 1;
        }
        return 0;
    }
};

bool EaselRecord::_FInit(PResourceCache prca, long kidEasel, PMovie pmvie, bool fSpeech, PString pstnNew)
{
    AssertBaseThis(0);
    AssertPo(prca, 0);
    AssertPo(pmvie, 0);
    AssertPo(pstnNew, 0);

    GraphicsObjectBlock gcb;
    EditParameter edpar;
    _pmvie = pmvie;

    if (!EaselRecord_PAR::_FInit(prca, kidEasel))
        return fFalse;
    if (!FBuildGcb(&gcb, kidRecordSoundName, CommandHandler::HidUnique()))
        return fFalse;
    edpar.Set(gcb._hid, gcb._pgob, gcb._grfgob, gcb._gin, &gcb._rcAbs, &gcb._rcRel, vpappb->OnnDefVariable(), 0,
              vpappb->DypTextDef(), tahLeft, tavCenter);
    _pedsl = EditControlSingleLine::PedslNew(&edpar);
    if (!_pedsl)
        return fFalse;
    _pedsl->SetStn(pstnNew, fFalse);
    _pedsl->SetSel(0, _pedsl->IchMac(), fFalse);
    _pedsl->Activate(fTrue);
    _pedsl->SetCursCno(prca, kcrsIBeam);

    RecorderHost host(*this);
    const int status = mm_studio_recorder_init(&_recorder, fSpeech, &host.services);
    host.Rethrow();
    return status > 0;
}

EaselRecord::~EaselRecord(void)
{
    AssertBaseThis(0);
    ReleasePpo(&_psrec);
}

bool EaselRecord::FCmdRecord(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    RecorderHost host(*this);
    const int status = mm_studio_recorder_record(&_recorder, &host.services);
    host.Rethrow();
    return status > 0;
}

bool EaselRecord::FCmdUpdateMeter(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    RecorderHost host(*this);
    const int status = mm_studio_recorder_alarm(&_recorder, &host.services);
    host.Rethrow();
    return status > 0;
}

bool EaselRecord::FCmdPlay(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    RecorderHost host(*this);
    const int status = mm_studio_recorder_preview(&_recorder, &host.services);
    host.Rethrow();
    return status > 0;
}

bool EaselRecord::_FAcceptChanges(bool *pfDismissEasel)
{
    AssertThis(0);
    AssertVarMem(pfDismissEasel);

    RecorderHost host(*this);
    RecordingFileHost file(host);
    int dismiss = *pfDismissEasel;
    const int status = mm_studio_recorder_accept(&_recorder, &dismiss, &host.services, &file.services);
    host.Rethrow();
    *pfDismissEasel = dismiss != 0;
    return status > 0;
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of the EaselRecord.
***************************************************************************/
void EaselRecord::AssertValid(LegacyUlong grf)
{
    EaselRecord_PAR::AssertValid(fobjAllocated);
    AssertPo(_psrec, 0);
}

/***************************************************************************
    Mark memory used by the EaselRecord
***************************************************************************/
void EaselRecord::MarkMem(void)
{
    AssertThis(0);
    EaselRecord_PAR::MarkMem();
    MarkMemObj(_psrec);
}
#endif // DEBUG
