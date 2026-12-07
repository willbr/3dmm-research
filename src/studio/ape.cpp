/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

    ape.cpp: Actor preview entity class

    Primary Author: ******
    Review Status: REVIEWED - any changes to this file must be reviewed!

    The ActorPreviewEntity is used to preview a single actor.  The ActorPreviewEntity doesn't actually
    contain an Actor...more of an "Actor Jr.": a _ptmpl, _pbody, _anid, and
    a _pbwld to display in.  If fCycleCels is set to fTrue in PapeNew(),
    the ActorPreviewEntity will cycle through the cels of the current action.

    ActorPreviewEntity supports some simple editing operations, such as changing
    materials and ThreeDText properties.  The client must query these changes
    before destroying the ActorPreviewEntity to make changes to the real actor.

    The ActorPreviewEntity is currently used by the action browser, ThreeDText easel, and
    costume changer easel.

***************************************************************************/
#include "studio.h"
#include <exception>
#include "document_storage_host.h"

ASSERTNAME

#define kdtimFrame (kdtimSecond / kfps) // clock ticks per frame

const BRA kaFov = BR_ANGLE_DEG(60.0); // camera field of view

RTCLASS(ActorPreviewEntity)

BEGIN_CMD_MAP(ActorPreviewEntity, GraphicsObject)
ON_CID_GEN(cidAlarm, &ActorPreviewEntity::FCmdNextCel, pvNil)
END_CMD_MAP_NIL()

struct ActorPreviewEntity::PreviewHost : DocumentStorageHost
{
    ActorPreviewEntity &preview;
    const MMStudioActorPreviewServices services = {
        this, IsAccessory, AccessorySet, CostumeCount, Cycle, Scale, Redraw};

    explicit PreviewHost(ActorPreviewEntity &preview) : DocumentStorageHost(nullptr), preview(preview) {}

    static int IsAccessory(void *context, MMI32 set)
    {
        auto &host = *static_cast<PreviewHost *>(context);
        return host.Guard([&] { return mm_brender_template_is_accessory(host.preview._ptmpl, set); });
    }

    static int AccessorySet(void *context, MMI32 from, MMI32 *set)
    {
        auto &host = *static_cast<PreviewHost *>(context);
        return host.Guard([&] { return mm_brender_template_accessory_set(host.preview._ptmpl, from, set); });
    }

    static int CostumeCount(void *context, MMI32 set)
    {
        auto &host = *static_cast<PreviewHost *>(context);
        return host.Guard([&] { return mm_brender_template_costume_count(host.preview._ptmpl, set); });
    }

    static int Cycle(void *context, MMI32 set, int known, MMI32 before, int accessory, MMI32 *after)
    {
        auto &host = *static_cast<PreviewHost *>(context);
        return host.Guard([&] {
            const auto &preview = host.preview;
            return mm_brender_template_cycle_costume(preview._ptmpl, preview._pbody, set, known, before, accessory,
                                                      after);
        });
    }

    static int Scale(void *context)
    {
        auto &host = *static_cast<PreviewHost *>(context);
        return host.Guard([&] { host.preview._SetScale(); return 1; });
    }

    static int Redraw(void *context)
    {
        auto &host = *static_cast<PreviewHost *>(context);
        return host.Guard([&] { host.preview._UpdateView(); return 1; });
    }
};

/***************************************************************************
    Create a new ActorPreviewEntity
***************************************************************************/
ActorPreviewEntity::ActorPreviewEntity(PGraphicsObjectBlock pgcb)
    : GraphicsObject(pgcb), _clok(CommandHandler::HidUnique())
{
    TAG unusedTag{};
    LegacyLong unusedCostume = 0;
    TrashVar(&unusedTag);
    TrashVar(&unusedCostume);
    const auto tag = TagToCore(unusedTag);
    const auto allocator = Group::CollectionAllocator();
    AssertDo(mm_studio_actor_preview_init(&_preview, &allocator, &tag, unusedCostume),
             "invalid preview costume storage");
}

PActorPreviewEntity ActorPreviewEntity::PapeNew(PGraphicsObjectBlock pgcb, PTemplate ptmpl, PBodyCostume pcost, long anid, bool fCycleCels, PResourceCache prca)
{
    AssertVarMem(pgcb);
    Assert(ptmpl, "missing template");
    AssertNilOrPo(prca, 0);

    PActorPreviewEntity pape;

    pape = NewObj ActorPreviewEntity(pgcb);
    if (pvNil == pape)
        return pvNil;
    if (!pape->_FInit(ptmpl, pcost, anid, fCycleCels, prca))
    {
        ReleasePpo(&pape);
        return pvNil;
    }
    return pape;
}

/***************************************************************************
    Set up the ActorPreviewEntity
***************************************************************************/
bool ActorPreviewEntity::_FInit(PTemplate ptmpl, PBodyCostume pcost, long anid, bool fCycleCels, PResourceCache prca)
{
    AssertBaseThis(0);
    Assert(ptmpl, "missing template");

    RC rc;

    _fCycleCels = fCycleCels;
    _prca = prca;
    _ptmpl = ptmpl;
    mm_template_owner_retain(_ptmpl);
    _pbody = mm_brender_template_body(_ptmpl); // note: also sets default costume
    if (pvNil == _pbody)
        return fFalse;
    if (pvNil != pcost)
        pcost->Set(_pbody);
    {
        PreviewHost host(*this);
        DocumentStorageHost storage(&_preview.costumes);
        const auto count = mm_body_owner_state(_pbody)->shape.set_count;
        const int status = mm_studio_actor_preview_prepare(&_preview, count, &host.services);
        host.Rethrow();
        storage.Rethrow();
        if (status <= 0)
            return fFalse;
    }

    GetRc(&rc, cooLocal);
    _pbwld = World::PbwldNew(rc.Dxp(), rc.Dyp());
    if (pvNil == _pbwld)
        return fFalse;

    // Add a light source to the World
    _blit.type = BR_LIGHT_DIRECT;
    _blit.colour = BR_COLOUR_RGB(0xff, 0xff, 0xff);
    _blit.attenuation_c = rOne;
    _bact.type = BR_ACTOR_LIGHT;
    _bact.type_data = &_blit;
    _bact.t.type = BR_TRANSFORM_MATRIX34;
    BrMatrix34Identity(&_bact.t.t.mat);
    BrMatrix34PostRotateX(&_bact.t.t.mat, BR_ANGLE_DEG(-40.0));
    BrMatrix34PostRotateY(&_bact.t.t.mat, BR_ANGLE_DEG(-40.0));
    _pbwld->AddActor(&_bact);
    BrLightEnable(&_bact);
    _pbwld->BindBody(_pbody);
    mm_body_show(_pbody, &mm_kauai_body_renderer()->edit.runtime);

    _SetView(MM_STUDIO_PREVIEW_VIEW_DEFAULT);
    if (!FSetAction(anid))
        return fFalse;
    if (fCycleCels)
    {
        _clok.Start(0);
        if (!_clok.FSetAlarm(0, this))
            return fFalse;
    }
    return fTrue;
}

/***************************************************************************
    Destroy the ActorPreviewEntity
***************************************************************************/
ActorPreviewEntity::~ActorPreviewEntity()
{
    AssertBaseThis(0);

    // If _blit is initialized, then it was added to _pbwld and should
    // be removed and disabled.  We check whether _blit is initialized by
    // seeing if _blit.type has been changed from the initial 0.
    Assert(BR_LIGHT_DIRECT != 0, "need a new test for whether _blit was added");
    if (_blit.type == BR_LIGHT_DIRECT)
    {
        BrLightDisable(&_bact);
        BrActorRemove(&_bact);
    }
    mm_template_owner_release(_ptmpl);
    mm_body_owner_release(_pbody);
    ReleasePpo(&_pbwld);
    DocumentStorageHost storage(&_preview.costumes);
    mm_studio_actor_preview_dispose(&_preview);
    storage.Rethrow();
}

/***************************************************************************
    Change the actor's action to anid
***************************************************************************/
bool ActorPreviewEntity::FSetAction(long anid)
{
    AssertThis(0);

    if (!mm_brender_template_set_cel(_ptmpl, _pbody, anid, 0, nullptr))
        return fFalse;
    _anid = anid;
    _celn = 0;
    _SetScale();
    _UpdateView();
    return fTrue;
}

/***************************************************************************
    Time to move to the next cel of the action.  Resets alarm
***************************************************************************/
bool ActorPreviewEntity::FCmdNextCel(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    if (_fCycleCels)
    {
        FDisplayCel(_celn + 1);
    }

    _clok.FSetAlarm(kdtimFrame, this);
    return fTrue;
}

/***************************************************************************
    Time to move to the next cel of the action.
***************************************************************************/
bool ActorPreviewEntity::FDisplayCel(long celn)
{
    AssertThis(0);

    // Someone else will push an error if this fails
    if (mm_brender_template_set_cel(_ptmpl, _pbody, _anid, celn, nullptr))
    {
        _celn = celn;
        _UpdateView();
    }

    return fTrue;
}

/***************************************************************************
    Enable or disable cel cycling.
***************************************************************************/
void ActorPreviewEntity::SetCycleCels(bool fOn)
{
    AssertThis(0);
    _fCycleCels = fOn;
}

void ActorPreviewEntity::_SetView(MMStudioPreviewView view, const unsigned short *custom)
{
    unsigned short angles[3];
    const unsigned axes = mm_studio_actor_preview_view(&_preview, view, custom, angles);
    mm_brender_template_preview_pose(_ptmpl, _pbody, axes, angles, &mm_kauai_body_renderer()->edit.runtime);
    _SetScale();
    _UpdateView();
}

void ActorPreviewEntity::SetCustomView(BRA xa, BRA ya, BRA za)
{
    AssertThis(0);
    const unsigned short angles[3] = {xa, ya, za};
    _SetView(MM_STUDIO_PREVIEW_VIEW_CUSTOM, angles);
}

void ActorPreviewEntity::ChangeView(void)
{
    AssertThis(0);
    _SetView(MM_STUDIO_PREVIEW_VIEW_NEXT);
}

/***************************************************************************
    Position the camera so the actor is centered and properly sized
***************************************************************************/
void ActorPreviewEntity::_SetScale(void)
{
    AssertThis(0);

    RC rcView;
    MMBodyBounds bounds;
    BRS dxrBody, dyrBody;
    BRS rDydxBody;
    BRS xrCam, yrCam, zrCam;
    BRS zrHither, zrYon;
    BMAT34 bmat34Camera;
    BRS dxrView, dyrView;
    BRS rDydxView;
    BRA aFov;
    BRS rAtan;

    mm_brender_body_bounds(mm_kauai_body_renderer(), _pbody, 1, &bounds);
    dxrBody = bounds.max[0] - bounds.min[0];
    dyrBody = bounds.max[1] - bounds.min[1];

    rDydxBody = BrsDiv(dyrBody, dxrBody);

    // The x and y camera distances are functions of the body only
    xrCam = BrsHalf(bounds.max[0] + bounds.min[0]);
    yrCam = BrsHalf(bounds.max[1] + bounds.min[1]);

    GetRc(&rcView, cooLocal);
    dxrView = BrIntToScalar(rcView.Dxp());
    dyrView = BrIntToScalar(rcView.Dyp());
    rDydxView = BrsDiv(dyrView, dxrView);

    aFov = BrScalarToAngle(BrsHalf(BrAngleToScalar(kaFov)));
    rAtan = BrsDiv(BR_COS(aFov), BR_SIN(aFov));

    if (rDydxBody > rDydxView)
    {
        // Tall actor : Compute z based on y
        zrCam = BrsMul(BrsHalf(dyrBody), rAtan);
    }
    else
    {
        // Wide actor : Compute z based on x
        // Fit the actor width into a narrow rc
        dxrBody = BrsMul(dxrBody, rDydxView);
        zrCam = BrsMul(BrsHalf(dxrBody), rAtan);
    }

    // Adjust for body depth
    zrCam += bounds.max[2];

    // Set hither and yon.  Note: there's probably a good algorithm to
    //    compute the optimal values for zrHither and zrYon, but I
    //    don't have time to figure it out right now. :-) The goal is
    //    to make zrHither as large as possible and zrYon as small as
    //    possible without intersecting the actor.  -*****
    if (zrCam < BR_SCALAR(10.0))
        zrHither = BR_SCALAR(0.1);
    else
        zrHither = rOne;
    zrYon = BR_SCALAR(1000.0);

    BrMatrix34Translate(&bmat34Camera, xrCam, yrCam, zrCam);
    _pbwld->SetCamera(&bmat34Camera, zrHither, zrYon, kaFov);
}

/***************************************************************************
    Render and force redraw of the ActorPreviewEntity
***************************************************************************/
void ActorPreviewEntity::_UpdateView(void)
{
    AssertThis(0);

    _pbwld->Render();
    _pbwld->MarkRenderedRegn(this, 0, 0);
}

/***************************************************************************
    Draw the contents of the ActorPreviewEntity's bwld
***************************************************************************/
void ActorPreviewEntity::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    AssertThis(0);
    AssertPo(pgnv, 0);
    AssertVarMem(prcClip);

    _pbwld->Draw(pgnv, prcClip, 0, 0);
}

MMI32 ActorPreviewEntity::_HitSet(long x, long y)
{
    PBACT hit;
    if (!_pbwld->FClickedActor(x, y, &hit))
        return -1;
    MMI32 set;
    const auto body = mm_body_from_actor(hit, &set, &mm_kauai_body_renderer()->geometry);
    Assert(body == _pbody, "what Body is this?");
    return body == _pbody ? set : -1;
}

bool ActorPreviewEntity::FCmdMouseMove(PCMD_MOUSE pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    if (_prca)
    {
        SetCursCno(_prca, kcrsDefault);
        PreviewHost host(*this);
        const int cursor = mm_studio_actor_preview_cursor(&_preview, _HitSet(pcmd->xp, pcmd->yp), &host.services);
        host.Rethrow();
        if (cursor == MM_STUDIO_PREVIEW_CURSOR_COSTUME)
            SetCursCno(_prca, kcrsCostume);
        else if (cursor == MM_STUDIO_PREVIEW_CURSOR_HAND)
            SetCursCno(_prca, kcrsHand);
    }
    return ActorPreviewEntity_PAR::FCmdMouseMove(pcmd);
}

bool ActorPreviewEntity::FCmdTrackMouse(PCMD_MOUSE pcmd)
{
    AssertThis(0);
    if (pcmd->cid != cidMouseDown)
    {
        Bug("Should only get a mousedown here!");
        return fTrue;
    }
    PreviewHost host(*this);
    mm_studio_actor_preview_click(&_preview, _HitSet(pcmd->xp, pcmd->yp), &host.services);
    host.Rethrow();
    return fTrue;
}

/***************************************************************************
    Change this ActorPreviewEntity's ThreeDText properties
***************************************************************************/
bool ActorPreviewEntity::FChangeTdt(PString pstn, long tdts, PTAG ptagTdf)
{
    AssertThis(0);
    Assert(mm_template_owner_has_flag(_ptmpl, MM_TEMPLATE_TEXT), "FChangeTdt is only for ThreeDTexts");
    AssertNilOrPo(pstn, 0);
    AssertNilOrVarMem(ptagTdf);

    const MMStringValue name = {pstn ? pstn->Pst() : nullptr, sizeof(achar)};
    const MMTag font = ptagTdf ? TextFontTag(*ptagTdf) : MMTag{};
    if (!mm_brender_text_edit_preview(&_ptmpl, _pbody, pstn ? &name : nullptr, tdts,
                                      ptagTdf ? &font : nullptr, _anid, _celn))
        return fFalse;

    _SetScale();
    _UpdateView();
    return fTrue;
}

/***************************************************************************
    Set material of this ThreeDText to ptagMtrl
***************************************************************************/
bool ActorPreviewEntity::FSetTdtMtrl(PTAG ptagMtrl)
{
    AssertThis(0);
    Assert(mm_template_owner_has_flag(_ptmpl, MM_TEMPLATE_TEXT), "FSetTdtMtrl is only for ThreeDTexts");
    Assert(mm_body_owner_state(_pbody)->shape.set_count == 1, "ThreeDTexts should only have one body part set");
    AssertVarMem(ptagMtrl);

    PMaterial_MTRL pmtrl;

    pmtrl = static_cast<PMaterial_MTRL>(vptagm->FetchResource(ptagMtrl, mm_brender_material_read, mm_material_owner_services()));
    if (pvNil == pmtrl)
        return fFalse;
    mm_body_set_generic(_pbody, 0, pmtrl, &mm_kauai_body_renderer()->edit.runtime);
    mm_material_owner_release(pmtrl);

    const auto tag = TagToCore(*ptagMtrl);
    mm_studio_actor_preview_material(&_preview, 0, &tag);

    _UpdateView();
    return fTrue;
}

/***************************************************************************
    Get the ChunkNumber of the Material_MTRL attached to this ThreeDText.  Returns fFalse if there
    is no Material_MTRL attached or the Material_MTRL didn't come from a chunk.
***************************************************************************/
bool ActorPreviewEntity::FGetTdtMtrlCno(ChunkNumber *pcno)
{
    AssertThis(0);
    Assert(mm_template_owner_has_flag(_ptmpl, MM_TEMPLATE_TEXT), "FGetTdtMtrlCno is only for ThreeDTexts");
    AssertVarMem(pcno);

    int custom;
    const auto material = mm_brender_body_material(mm_kauai_body_renderer(), _pbody, 0, &custom);
    if (custom || !material)
        return fFalse;
    const auto binding = mm_material_owner_binding(material);
    if (!binding->cache)
        return fFalse;
    *pcno = binding->number;
    return fTrue;
}

/***************************************************************************
    Return info about the ThreeDText
***************************************************************************/
MMStudioTextStyle ActorPreviewEntity::TextStyle()
{
    AssertThis(0);
    Assert(mm_template_owner_has_flag(_ptmpl, MM_TEMPLATE_TEXT), "TextStyle is only for ThreeDTexts");
    const auto descriptor = mm_template_owner_descriptor(_ptmpl);
    return {mm_template_owner_name(_ptmpl), descriptor->font, descriptor->shape};
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of the ActorPreviewEntity.
***************************************************************************/
void ActorPreviewEntity::AssertValid(LegacyUlong grf)
{
    ActorPreviewEntity_PAR::AssertValid(fobjAllocated);
    AssertPo(_pbwld, 0);
    mm_kauai_template_validate(_ptmpl);
    mm_kauai_body_validate(_pbody, 0);
    Assert(_preview.count == mm_body_owner_state(_pbody)->shape.set_count, "preview costume count");
    AssertNilOrPo(_prca, 0);
}

/***************************************************************************
    Mark memory used by the ActorPreviewEntity
***************************************************************************/
void ActorPreviewEntity::MarkMem(void)
{
    AssertThis(0);
    ActorPreviewEntity_PAR::MarkMem();
    MarkMemObj(_pbwld);
    mm_kauai_template_mark(_ptmpl);
    mm_kauai_body_mark(_pbody);
    MarkPv(_preview.costumes.buffers[0].data);
    MarkMemObj(_prca);
}
#endif // DEBUG
