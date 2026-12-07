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

template <class T, class Allocate, class Initialize>
T *Easel::_Open(long kidParent, long kidEasel, Allocate allocate, Initialize initialize)
{
    struct OpenHost
    {
        long parent, child;
        Allocate allocate;
        Initialize initialize;
        GraphicsObjectBlock block;
        T *easel = nullptr;
        DocumentStorageHost guard{nullptr};

        static int Effect(void *context, MMStudioEaselEffect effect)
        {
            auto &host = *static_cast<OpenHost *>(context);
            return host.guard.Guard([&]() -> int {
                switch (effect)
                {
                case MM_STUDIO_EASEL_PREPARE_GRAPHICS:
                    return FBuildGcb(&host.block, host.parent, host.child);
                case MM_STUDIO_EASEL_ALLOCATE:
                    host.easel = host.allocate(&host.block);
                    return host.easel != nullptr;
                case MM_STUDIO_EASEL_INITIALIZE:
                    return host.initialize(host.easel);
                case MM_STUDIO_EASEL_VISIBLE:
                    AssertPo(host.easel, 0);
                    vpcex->EnqueueCid(cidEaselVisible);
                    return 1;
                case MM_STUDIO_EASEL_RELEASE:
                    ReleasePpo(&host.easel);
                    return 1;
                default:
                    return 0;
                }
            });
        }
    };
    OpenHost host{kidParent, kidEasel, allocate, initialize, {}};
    const MMStudioEaselServices services{&host, OpenHost::Effect};
    const int status = mm_studio_easel_open(&services);
    host.guard.Rethrow();
    return status > 0 ? host.easel : nullptr;
}

struct Easel::Host : DocumentStorageHost
{
    Easel &easel;
    PResourceCache cache;
    long child;
    const MMStudioEaselServices services{this, Effect};

    explicit Host(Easel &easel, PResourceCache cache = nullptr, long child = 0)
        : DocumentStorageHost(nullptr), easel(easel), cache(cache), child(child) {}

    static int Effect(void *context, MMStudioEaselEffect effect)
    {
        auto &host = *static_cast<Host *>(context);
        return host.Guard([&]() -> int {
            switch (effect)
            {
            case MM_STUDIO_EASEL_BIND_GRAPHICS:
                return host.easel.Easel_PAR::_FInit(vpapp->Pkwa(), host.child, host.cache);
            case MM_STUDIO_EASEL_ENTER_INITIAL_STATE:
                return host.easel._FEnterState(ksnoInit);
            case MM_STUDIO_EASEL_DISABLE_ACCELERATORS:
                vpapp->DisableAccel();
                return 1;
            case MM_STUDIO_EASEL_PAUSE_ACTION:
                Studio::PauseActionButton();
                return 1;
            case MM_STUDIO_EASEL_ENABLE_ACCELERATORS:
                vpapp->EnableAccel();
                return 1;
            case MM_STUDIO_EASEL_RESUME_ACTION:
                Studio::ResumeActionButton();
                return 1;
            case MM_STUDIO_EASEL_ACCEPT: {
                bool dismiss = fTrue;
                host.easel._FAcceptChanges(&dismiss);
                return dismiss;
            }
            case MM_STUDIO_EASEL_RELEASE:
                host.easel.Release();
                return 1;
            default:
                return 0;
            }
        });
    }
};

/***************************************************************************
    Create a new easel
***************************************************************************/
PEasel Easel::PeslNew(PResourceCache prca, long kidParent, long kidEasel)
{
    AssertPo(prca, 0);

    return _Open<Easel>(kidParent, kidEasel,
                        [](PGraphicsObjectBlock block) { return NewObj Easel(block); },
                        [&](PEasel easel) { return easel->_FInit(prca, kidEasel); });
}

/***************************************************************************
    Initialize the easel and make it visible
***************************************************************************/
bool Easel::_FInit(PResourceCache prca, long kidEasel)
{
    AssertBaseThis(0);
    AssertPo(prca, 0);

    Host host(*this, prca, kidEasel);
    const int status = mm_studio_easel_initialize(&_activation, &host.services);
    host.Rethrow();
    return status > 0;
}

/***************************************************************************
    Clean up and delete this easel
***************************************************************************/
Easel::~Easel(void)
{
    AssertBaseThis(0);

    Host host(*this);
    mm_studio_easel_dispose(&_activation, &host.services);
    host.Rethrow();
}

/***************************************************************************
    Dismiss and delete this easel
***************************************************************************/
bool Easel::FCmdDismiss(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    Host host(*this);
    const int status = mm_studio_easel_dismiss(pcmd->cid == cidEaselOk, &host.services);
    host.Rethrow();
    return status > 0;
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
ON_CID_GEN(cidEaselSetFont, &EaselText::FCmdSetStyle, pvNil)
ON_CID_GEN(cidEaselSetShape, &EaselText::FCmdSetStyle, pvNil)
ON_CID_GEN(cidEaselSetColor, &EaselText::FCmdSetStyle, pvNil)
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

    return _Open<EaselText>(kidBackground, kidSpltGlass,
                            [](PGraphicsObjectBlock block) { return NewObj EaselText(block); },
                            [&](PEaselText easel) {
                                return easel->_FInit(prca, kidSpltGlass, pmvie, pactr, pstnNew, tdtsNew, ptagTdfNew);
                            });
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

namespace
{
struct StudioTextPicker
{
    long open, apply, control;
};

constexpr StudioTextPicker textPickers[] = {
    {cidEaselFont, cidEaselSetFont, kidSpltsFont},
    {cidEaselShape, cidEaselSetShape, kidSpltsShape},
    {cidEaselTexture, cidEaselSetColor, kidSpltsColor},
};

MMStudioTextChoice TextChoice(long command)
{
    for (unsigned slot = 0; slot < sizeof(textPickers) / sizeof(textPickers[0]); ++slot)
        if (textPickers[slot].open == command || textPickers[slot].apply == command)
            return static_cast<MMStudioTextChoice>(slot);
    Bug("Invalid 3D text choice");
    return MM_STUDIO_TEXT_PICK_NO_CHOICE;
}
} // namespace

struct EaselText::TextHost : DocumentStorageHost
{
    EaselText &easel;
    PCommand command;
    const MMStudioTextPreviewServices preview = {
        this, &TagManager::CoreServices(), Read, MaterialNumber, Popup, Cache, Change, Material,
        Busy, Catalog, Draw, Asset};
    const MMStudioTextEditServices edit = {this, &TagManager::CoreServices(), Edit};

    explicit TextHost(EaselText &easel, PCommand command = nullptr)
        : DocumentStorageHost(nullptr), easel(easel), command(command) {}

    static int Read(void *context, MMStudioTextStyle *output)
    {
        auto &host = *static_cast<TextHost *>(context);
        return host.Guard([&] { *output = host.easel._pape->TextStyle(); return 1; });
    }

    static int MaterialNumber(void *context, MMU32 *number)
    {
        auto &host = *static_cast<TextHost *>(context);
        return host.Guard([&] {
            ChunkNumber material;
            if (!host.easel._pape->FGetTdtMtrlCno(&material))
                return 0;
            *number = material;
            return 1;
        });
    }

    static int Popup(void *context, MMStudioTextChoice choice, MMU32 thumbnailType, MMI32 source, MMI32 selection)
    {
        auto &host = *static_cast<TextHost *>(context);
        return host.Guard([&] {
            const auto &picker = textPickers[choice];
            const ChunkIdentification catalog{thumbnailType, cnoNil};
            MenuPopup::PmpNew(kidSpltBackground, picker.control, host.easel._prca, host.command, kbwsCnoRoot,
                              selection, source, catalog, ctgNil, &host.easel, picker.apply, fTrue);
            return 1;
        });
    }

    static int Cache(void *context, const MMTag *asset)
    {
        return static_cast<TextHost *>(context)->Guard([&] {
            TAG tag;
            TagFromCore(&tag, *asset);
            return int(vptagm->FCacheTagToHD(&tag));
        });
    }

    static int Change(void *context, const MMStringValue *text, MMI32 shape, const MMTag *font)
    {
        auto &host = *static_cast<TextHost *>(context);
        return host.Guard([&] {
            String name;
            TAG tag;
            if (text)
                name.SetSt(static_cast<PPascalString>(text->buffer));
            if (font)
                TagFromCore(&tag, *font);
            return int(host.easel._pape->FChangeTdt(text ? &name : nullptr, shape, font ? &tag : nullptr));
        });
    }

    static int Material(void *context, const MMTag *asset)
    {
        auto &host = *static_cast<TextHost *>(context);
        return host.Guard([&] {
            TAG tag;
            TagFromCore(&tag, *asset);
            return int(host.easel._pape->FSetTdtMtrl(&tag));
        });
    }

    static int Busy(void *context, int busy)
    {
        auto &host = *static_cast<TextHost *>(context);
        const auto firstException = host.exception;
        const int status = host.Guard([&] {
            if (busy)
                vpappb->BeginLongOp();
            else
                vpappb->EndLongOp();
            return 1;
        });
        if (firstException)
            host.exception = firstException;
        return status;
    }

    static int Catalog(void *context, MMStudioTextChoice choice, MMU32 thumbnailType, MMI32 *count)
    {
        auto &host = *static_cast<TextHost *>(context);
        return host.Guard([&] {
            auto &catalog = choice == MM_STUDIO_TEXT_PICK_FONT ? host.easel._pbclTdf : host.easel._pbclMtrl;
            if (!catalog)
            {
                ChunkIdentification cki{thumbnailType, cnoNil};
                catalog = BrowserContentList::PbclNew(pvNil, &cki, ctgNil, pvNil, fTrue);
            }
            *count = catalog ? catalog->IthdMac() : 0;
            return 1;
        });
    }

    static int Draw(void *context, MMStudioTextChoice choice, MMI32 count, MMI32 *index)
    {
        auto &host = *static_cast<TextHost *>(context);
        return host.Guard([&] {
            const auto &easel = host.easel;
            PShuffler decks[] = {easel._psflTdf, easel._psflTdts, easel._psflMtrl};
            *index = decks[choice]->LwNext(count);
            return 1;
        });
    }

    static int Asset(void *context, MMStudioTextChoice choice, MMI32 index, MMTag *tag)
    {
        auto &host = *static_cast<TextHost *>(context);
        return host.Guard([&] {
            const auto &easel = host.easel;
            ThumbnailDescriptor thumbnail{};
            (choice == MM_STUDIO_TEXT_PICK_FONT ? easel._pbclTdf : easel._pbclMtrl)->GetThd(index, &thumbnail);
            *tag = thumbnail.tag;
            return 1;
        });
    }

    static int Edit(void *context, MMStudioTextEditEffect effect, MMStudioTextEditRequest *request)
    {
        auto &host = *static_cast<TextHost *>(context);
        return host.Guard([&] { return host.Apply(effect, *request); });
    }

    int Apply(MMStudioTextEditEffect effect, MMStudioTextEditRequest &request)
    {
        auto actor = static_cast<PActor>(request.actor);
        switch (effect)
        {
        case MM_STUDIO_TEXT_READ_ACTOR:
        {
            const auto text = actor->Ptmpl();
            const auto descriptor = mm_template_owner_descriptor(text);
            request.original = {mm_template_owner_name(text), descriptor->font, descriptor->shape};
            return 1;
        }
        case MM_STUDIO_TEXT_READ_PREVIEW:
            request.draft = easel._pape->TextStyle();
            return 1;
        case MM_STUDIO_TEXT_INSERT:
        case MM_STUDIO_TEXT_REPLACE:
        {
            String name;
            TAG font;
            name.SetSt(static_cast<PPascalString>(request.draft.name.buffer));
            TagFromCore(&font, request.draft.font);
            if (effect == MM_STUDIO_TEXT_REPLACE)
            {
                const auto costumes = easel._pape->Costumes();
                return easel._pmvie->FChangeActrTdt(actor, &name, request.draft.shape, &font, &costumes);
            }
            if (!easel._pmvie->FInsTdt(&name, request.draft.shape, &font))
                return 0;
            request.actor = easel._pactr = easel._pmvie->Pscen()->PactrSelected();
            return request.actor != nullptr;
        }
        case MM_STUDIO_TEXT_COUNT_COSTUMES:
            request.costumes = easel._pape->Costumes().count;
            return 1;
        case MM_STUDIO_TEXT_SET_COSTUME:
        {
            const auto costumes = easel._pape->Costumes();
            MMActorCostumeChange change;
            if (!costumes.read(costumes.context, request.body_set, &change))
                return 1;
            TAG tag;
            TagFromCore(&tag, change.tag);
            return actor->FSetCostumeCore(change.body_set, &tag, change.costume, (tribool)change.custom);
        }
        case MM_STUDIO_TEXT_PLACE:
            easel._pmvie->PmvuCur()->StartPlaceActor();
            return 1;
        case MM_STUDIO_TEXT_COSTUMES_ONLY:
            return actor->FSetCostumes(easel._pape->Costumes(), nullptr, nullptr);
        case MM_STUDIO_TEXT_CLOSING:
            vpcex->EnqueueCid(cidEaselClosing, pvNil, pvNil, request.accepted);
            return 1;
        case MM_STUDIO_TEXT_SELECT:
        {
            const auto scene = easel._pmvie->Pscen();
            if (scene->PactrFromArid(actor->Arid()) == actor)
                scene->SelectActr(actor);
            return 1;
        }
        case MM_STUDIO_TEXT_EDIT_ERROR:
            PushErc(actor ? ercSoc3DWordChange : ercSoc3DWordCreate);
            return 1;
        }
        return 0;
    }
};

bool EaselText::FCmdTransmogrify(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    TextHost host(*this);
    mm_studio_text_shuffle(&host.preview);
    host.Rethrow();
    return fTrue;
}

bool EaselText::FCmdStartPopup(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    TextHost host(*this, pcmd);
    mm_studio_text_popup(TextChoice(pcmd->cid), vpapp->SidProduct(), &host.preview);
    host.Rethrow();
    return fTrue;
}

bool EaselText::FCmdSetStyle(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    TextHost host(*this);
    mm_studio_text_choose(TextChoice(pcmd->cid), static_cast<MMU32>(pcmd->rglw[0]), pcmd->rglw[1], &host.preview);
    host.Rethrow();
    return fTrue;
}

bool EaselText::FTextChanged(PString pstnNew)
{
    AssertBaseThis(0);
    AssertPo(pstnNew, 0);
    TextHost host(*this);
    const MMStringValue name = {pstnNew->Pst(), sizeof(achar)};
    const int status = mm_studio_text_rename(&name, &host.preview);
    host.Rethrow();
    return status > 0;
}

bool EaselText::_FAcceptChanges(bool *pfDismissEasel)
{
    AssertThis(0);
    AssertVarMem(pfDismissEasel);
    TextHost host(*this);
    const int status = mm_studio_text_accept(_pactr, &host.edit);
    host.Rethrow();
    return status > 0;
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

    return _Open<EaselActor>(kidBackground, kidCostGlass,
                             [](PGraphicsObjectBlock block) { return NewObj EaselActor(block); },
                             [&](PEaselActor easel) { return easel->_FInit(prca, kidCostGlass, pmvie, pactr); });
}

struct EaselActor::ActorEaselHost : DocumentStorageHost
{
    EaselActor &easel;
    PResourceCache cache;
    ScopedBodyCostume costume;

    ActorEaselHost(EaselActor &easel, PResourceCache cache)
        : DocumentStorageHost(nullptr), easel(easel), cache(cache) {}

    static int Effect(void *context, MMStudioActorEaselInitEffect effect)
    {
        auto &host = *static_cast<ActorEaselHost *>(context);
        return host.Guard([&] { return host.Apply(effect); });
    }

    int Apply(MMStudioActorEaselInitEffect effect)
    {
        const auto actor = easel._pactr;
        switch (effect)
        {
        case MM_STUDIO_ACTOR_EASEL_CAPTURE:
            return costume.FGet(actor->Pbody());
        case MM_STUDIO_ACTOR_EASEL_PREVIEW:
        {
            GraphicsObjectBlock block;
            if (!FBuildGcb(&block, kidCostPreviewFrame, CommandHandler::HidUnique()))
                return 0;
            easel._pape = ActorPreviewEntity::PapeNew(&block, actor->Ptmpl(), &costume, actor->AnidCur(), fFalse, cache);
            return easel._pape != nullptr;
        }
        case MM_STUDIO_ACTOR_EASEL_COSTUME_TOOL:
            easel._pape->SetTool(MM_STUDIO_PREVIEW_COSTUME);
            return 1;
        case MM_STUDIO_ACTOR_EASEL_NAME:
        {
            GraphicsObjectBlock block;
            if (!FBuildGcb(&block, kidCostEditBox, CommandHandler::HidUnique()))
                return 0;
            EditParameter params(block._hid, block._pgob, block._grfgob, block._gin, &block._rcAbs, &block._rcRel,
                                 vpappb->OnnDefVariable(), 0, vpappb->DypTextDef(), tahLeft, tavCenter);
            String name;
            actor->GetName(&name);
            easel._pedsl = EditControlSingleLine::PedslNew(&params);
            if (!easel._pedsl)
                return 0;
            easel._pedsl->SetStn(&name);
            easel._pedsl->SetSel(0, easel._pedsl->IchMac());
            easel._pedsl->Activate(fTrue);
            easel._pedsl->SetCursCno(cache, kcrsIBeam);
            return 1;
        }
        }
        return 0;
    }
};

bool EaselActor::_FInit(PResourceCache prca, long kidEasel, PMovie pmvie, PActor pactr)
{
    AssertBaseThis(0);
    AssertPo(prca, 0);
    AssertPo(pmvie, 0);
    AssertPo(pactr, 0);

    if (!EaselActor_PAR::_FInit(prca, kidEasel))
        return fFalse;
    _pactr = pactr;
    ActorEaselHost host(*this, prca);
    const int status = mm_studio_actor_easel_prepare(&host, ActorEaselHost::Effect);
    host.Rethrow();
    return status > 0;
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
        _pape->SetTool(MM_STUDIO_PREVIEW_ACCESSORY);
        break;

    case cidEaselCostumes:
        _pape->SetTool(MM_STUDIO_PREVIEW_COSTUME);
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
    const MMStringValue before = {stnOld.Pst(), sizeof(achar)}, after = {stnNew.Pst(), sizeof(achar)};
    return _pactr->FSetCostumes(_pape->Costumes(), &stnOld,
                               mm_studio_actor_easel_has_rename(&before, &after) ? &stnNew : nullptr);
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of the EaselActor.
***************************************************************************/
void EaselActor::AssertValid(LegacyUlong grf)
{
    EaselActor_PAR::AssertValid(fobjAllocated);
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

    const long kidGlass = pactr ? kidListenGlassActor : kidListenGlassBkgd;
    return _Open<EaselListen>(kidBackground, kidGlass,
                              [](PGraphicsObjectBlock block) { return NewObj EaselListen(block); },
                              [&](PEaselListen easel) { return easel->_FInit(prca, kidGlass, pmvie, pactr); });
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

    return _Open<EaselRecord>(kidBackground, kidRecordGlass,
                              [](PGraphicsObjectBlock block) { return NewObj EaselRecord(block); },
                              [&](PEaselRecord easel) { return easel->_FInit(prca, kidRecordGlass, pmvie, fSpeech, pstnNew); });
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
