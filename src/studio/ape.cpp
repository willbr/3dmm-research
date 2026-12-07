/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

    ape.cpp: Actor preview entity class

    Primary Author: ******
    Review Status: REVIEWED - any changes to this file must be reviewed!

    The ActorPreviewEntity is used to preview a single actor.  The ActorPreviewEntity doesn't actually
    contain a movie actor. It owns a template, renderer body and preview world.
    If fCycleCels is set to fTrue in PapeNew(),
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
#include "preview_actor_renderer.h"

ASSERTNAME

RTCLASS(ActorPreviewEntity)

BEGIN_CMD_MAP(ActorPreviewEntity, GraphicsObject)
ON_CID_GEN(cidAlarm, &ActorPreviewEntity::FCmdNextCel, pvNil)
END_CMD_MAP_NIL()

struct ActorPreviewEntity::PreviewHost : DocumentStorageHost
{
    ActorPreviewEntity &preview;
    PTemplate source;
    PBodyCostume costume;
    const MMStudioActorPreviewServices services = {
        this, IsAccessory, AccessorySet, CostumeCount, Cycle, Scale, Redraw};
    const MMStudioPreviewSceneServices scene = {this, Effect, BodySetCount, Orient, Pose};

    explicit PreviewHost(ActorPreviewEntity &preview, PTemplate source = nullptr, PBodyCostume costume = nullptr)
        : DocumentStorageHost(nullptr), preview(preview), source(source), costume(costume) {}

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
    static MMI32 BodySetCount(void *context)
    {
        auto &host = *static_cast<PreviewHost *>(context);
        return host.Guard([&] { return mm_body_owner_state(host.preview._pbody)->shape.set_count; });
    }

    static int Orient(void *context, unsigned axes, const unsigned short angles[3])
    {
        auto &host = *static_cast<PreviewHost *>(context);
        return host.Guard([&] {
            auto &preview = host.preview;
            mm_brender_template_preview_pose(preview._ptmpl, preview._pbody, axes, angles,
                                             &mm_kauai_body_renderer()->edit.runtime);
            return 1;
        });
    }

    static int Pose(void *context, MMI32 action, MMI32 cel)
    {
        auto &host = *static_cast<PreviewHost *>(context);
        return host.Guard([&] {
            return mm_brender_template_set_cel(host.preview._ptmpl, host.preview._pbody, action, cel, nullptr);
        });
    }

    static int Effect(void *context, MMStudioPreviewEffect effect, MMI32 value)
    {
        auto &host = *static_cast<PreviewHost *>(context);
        const auto firstException = host.exception;
        const int status = host.Guard([&] { return host.Apply(effect, value); });
        if (firstException)
            host.exception = firstException;
        return status;
    }

    int Apply(MMStudioPreviewEffect effect, MMI32 value)
    {
        switch (effect)
        {
        case MM_STUDIO_PREVIEW_RETAIN_TEMPLATE:
            mm_template_owner_retain(source);
            preview._ptmpl = source;
            return 1;
        case MM_STUDIO_PREVIEW_CREATE_BODY:
            preview._pbody = mm_brender_template_body(preview._ptmpl);
            return preview._pbody != nullptr;
        case MM_STUDIO_PREVIEW_COPY_COSTUME:
            costume->Set(preview._pbody);
            return 1;
        case MM_STUDIO_PREVIEW_CREATE_WORLD:
        {
            RC bounds;
            preview.GetRc(&bounds, cooLocal);
            preview._pbwld = World::PbwldNew(bounds.Dxp(), bounds.Dyp());
            return preview._pbwld != nullptr;
        }
        case MM_STUDIO_PREVIEW_ADD_LIGHT:
            mm_brender_studio_preview_light(&preview._bact, &preview._blit);
            preview._pbwld->AddActor(&preview._bact);
            BrLightEnable(&preview._bact);
            return 1;
        case MM_STUDIO_PREVIEW_SHOW_BODY:
            preview._pbwld->BindBody(preview._pbody);
            mm_body_show(preview._pbody, &mm_kauai_body_renderer()->edit.runtime);
            return 1;
        case MM_STUDIO_PREVIEW_SCALE:
            preview._SetScale();
            return 1;
        case MM_STUDIO_PREVIEW_REDRAW:
            preview._UpdateView();
            return 1;
        case MM_STUDIO_PREVIEW_START_CLOCK:
            preview._clok.Start(0);
            return 1;
        case MM_STUDIO_PREVIEW_ARM_ALARM:
            return preview._clok.FSetAlarm(value, &preview);
        case MM_STUDIO_PREVIEW_STOP_CLOCK:
            preview._clok.Stop();
            return 1;
        case MM_STUDIO_PREVIEW_REMOVE_LIGHT:
            BrLightDisable(&preview._bact);
            BrActorRemove(&preview._bact);
            return 1;
        case MM_STUDIO_PREVIEW_RELEASE_TEMPLATE:
            mm_template_owner_release(preview._ptmpl);
            preview._ptmpl = nullptr;
            return 1;
        case MM_STUDIO_PREVIEW_RELEASE_BODY:
            mm_body_owner_release(preview._pbody);
            preview._pbody = nullptr;
            return 1;
        case MM_STUDIO_PREVIEW_RELEASE_WORLD:
            ReleasePpo(&preview._pbwld);
            return 1;
        }
        return 0;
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
    try
    {
        if (pape->_FInit(ptmpl, pcost, anid, fCycleCels, prca))
            return pape;
    }
    catch (...)
    {
        ReleasePpo(&pape);
        throw;
    }
    ReleasePpo(&pape);
    return pvNil;
}

bool ActorPreviewEntity::_FInit(PTemplate ptmpl, PBodyCostume pcost, long anid, bool fCycleCels, PResourceCache prca)
{
    AssertBaseThis(0);
    Assert(ptmpl, "missing template");

    _prca = prca;
    PreviewHost host(*this, ptmpl, pcost);
    DocumentStorageHost storage(&_preview.costumes);
    const int status = mm_studio_actor_preview_setup(&_preview, anid, fCycleCels, pcost != nullptr,
                                                     &host.services, &host.scene);
    host.Rethrow();
    storage.Rethrow();
    return status > 0;
}

ActorPreviewEntity::~ActorPreviewEntity()
{
    AssertBaseThis(0);

    PreviewHost host(*this);
    DocumentStorageHost storage(&_preview.costumes);
    mm_studio_actor_preview_release(&_preview, &host.scene);
    host.Rethrow();
    storage.Rethrow();
}

bool ActorPreviewEntity::FSetAction(long anid)
{
    AssertThis(0);

    PreviewHost host(*this);
    const int status = mm_studio_actor_preview_action(&_preview, anid, &host.scene);
    host.Rethrow();
    return status > 0;
}

bool ActorPreviewEntity::FCmdNextCel(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    PreviewHost host(*this);
    mm_studio_actor_preview_tick(&_preview, &host.scene);
    host.Rethrow();
    return fTrue;
}

bool ActorPreviewEntity::FDisplayCel(long celn)
{
    AssertThis(0);

    PreviewHost host(*this);
    mm_studio_actor_preview_display(&_preview, celn, &host.scene);
    host.Rethrow();
    return fTrue;
}

void ActorPreviewEntity::SetCycleCels(bool fOn)
{
    AssertThis(0);
    _preview.cycling = fOn;
}

void ActorPreviewEntity::_SetView(MMStudioPreviewView view, const unsigned short *custom)
{
    PreviewHost host(*this);
    mm_studio_actor_preview_set_view(&_preview, view, custom, &host.scene);
    host.Rethrow();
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

void ActorPreviewEntity::_SetScale(void)
{
    AssertThis(0);

    RC view;
    MMBodyBounds bounds;
    MMStudioPreviewCamera camera;
    BMAT34 matrix;
    mm_brender_body_bounds(mm_kauai_body_renderer(), _pbody, 1, &bounds);
    GetRc(&view, cooLocal);
    mm_studio_actor_preview_camera(&bounds, view.Dxp(), view.Dyp(), &camera);
    BrMatrix34Translate(&matrix, camera.position.dxr, camera.position.dyr, camera.position.dzr);
    _pbwld->SetCamera(&matrix, camera.near_plane, camera.far_plane, camera.fov);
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
                                      ptagTdf ? &font : nullptr, _preview.action, _preview.cel))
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
