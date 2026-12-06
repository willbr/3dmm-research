/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/******************************************************************************
    Author: ******
    Project: Socrates
    Review Status: Reviewed

    Main module for the scene sorter class.

************************************************************ PETED ***********/

#include <exception>
#include "studio.h"
#include "document_storage_host.h"

ASSERTNAME

BEGIN_CMD_MAP(SceneSorter, KidspaceGraphicObject)
ON_CID_ME(cidSceneSortInit, &SceneSorter::FCmdInit, pvNil)
ON_CID_ME(cidSceneSortSelect, &SceneSorter::FCmdSelect, pvNil)
ON_CID_ME(cidSceneSortInsert, &SceneSorter::FCmdInsert, pvNil)
ON_CID_ME(cidSceneSortScroll, &SceneSorter::FCmdScroll, pvNil)
ON_CID_ME(cidSceneSortNuke, &SceneSorter::FCmdNuke, pvNil)
ON_CID_ME(cidSceneSortOk, &SceneSorter::FCmdDismiss, pvNil)
ON_CID_ME(cidSceneSortCancel, &SceneSorter::FCmdDismiss, pvNil)
ON_CID_ME(cidSceneSortPortfolio, &SceneSorter::FCmdPortfolio, pvNil)
ON_CID_ME(cidSceneSortTransition, &SceneSorter::FCmdTransition, pvNil)
END_CMD_MAP_NIL()

RTCLASS(SceneSorter)

#ifdef DEBUG
void SceneSorter::AssertValid(LegacyUlong grf)
{
    SceneSorter_PAR::AssertValid(0);
    if (_sort.count > 0)
        AssertIn(_sort.current, 0, _sort.count);
    else
        Assert(_sort.current == 0, "Non-zero _sort.current for empty movie");
    AssertIn(_sort.top, 0, _sort.count + 1);

    /* The CompositeMovie has loose rules about the format of its data structures, but
        it's important to the SceneSorter that we keep things in the right order. */
    for (MMU32 index = 0; index < _cmvi.scene_count; ++index)
    {
        MMComposeScene scene;
        AssertDo(mm_composite_scene(&_cmvi, index, &scene), "Missing scene descriptor");
        Assert(index < static_cast<MMU32>(_sort.count) ? !scene.deleted : scene.deleted,
               "Removed scenes must follow live scenes");
        Assert(static_cast<MMU32>(scene.movie) < _cmvi.movie_count, "Invalid movie reference");
    }
}

void SceneSorter::MarkMem(void)
{
    AssertThis(0);

    SceneSorter_PAR::MarkMem();
    MarkMemObj(_pmvie);
    _cmvi.MarkMem();
}
#endif /* DEBUG */

namespace {

PKidspaceGraphicObject Frame(long id)
{
    auto gob = vpapp->Pkwa()->PgobFromHid(id);
    Assert(!gob || gob->FIs(kclsKidspaceGraphicObject), "Scene sorter control is not a KidspaceGraphicObject");
    return static_cast<PKidspaceGraphicObject>(gob);
}

bool DrawTransition(PKidspaceGraphicObject frame, int button)
{
#ifdef DEBUG
    if (button < 0)
    {
        Bug("Invalid trans");
        button = 0;
    }
#endif
    auto child = frame->PgobFirstChild();
    Assert(child && child->FIs(kclsKidspaceGraphicObject), "Scene sorter thumbnail control is missing");
    auto control = child ? child->PgobNextSib() : nullptr;
    bool changed = false;
    for (int index = MM_STUDIO_SORT_TRANSITION_COUNT - 1; index >= 0; --index)
    {
        Assert(control && control->FIs(kclsKidspaceGraphicObject), "Scene sorter transition control is missing");
        if (!control)
            break;
        auto transition = static_cast<PKidspaceGraphicObject>(control);
        const long state = index == button ? kstSelected : kstDefault;
        if (transition->Sno() != state)
        {
            changed = true;
            transition->FChangeState(state);
        }
        control = control->PgobNextSib();
    }
    return changed;
}

void SetArrow(long id, bool enabled)
{
    auto arrow = Frame(id);
    if (!arrow)
    {
        Bug("Scene sorter scroll button is missing");
        return;
    }
    const long state = enabled ? kstBrowserEnabled : kstBrowserDisabled;
    if (arrow->Sno() != state)
        arrow->FChangeState(state);
}

} // namespace

struct SceneSorter::SortHost : DocumentStorageHost
{
    SceneSorter *sorter;
    PMovie source = nullptr, imported = nullptr;
    PStudio studio = nullptr;
    PResourceCache resources = nullptr;
    long id = 0;
    Filename importPath;
    MovieClientCallbacks importClient{2, 2, 0};
    PKidspaceGraphicObject transitionFrame = nullptr;
    const MMStudioSceneSortServices services{this, Call};

    explicit SortHost(SceneSorter *sorter) : DocumentStorageHost(nullptr), sorter(sorter) {}

    static int MakeSlot(const MMStudioSceneSortRequest &request)
    {
        auto frame = Frame(request.frame);
        if (!frame)
            return 0;
        auto parent = frame->PgobFirstChild();
        Assert(parent, "Frame has no children");
        return parent && MaskedBitmapGraphicsObject::PgompNew(parent, request.thumbnail_id) ?
                   1 : MM_STUDIO_SORT_SLOT_FAILED;
    }

    static bool DrawSlot(const MMStudioSceneSortRequest &request)
    {
        static const long states[] = {
            kstBrowserDisabled, kstBrowserEnabled, kstBrowserSelected, kstBrowserScrollingSel
        };
        auto frame = Frame(request.frame);
        auto thumbnail = MaskedBitmapGraphicsObject::PgompFromHidScr(request.thumbnail_id);
        if (!frame || !thumbnail)
        {
            Bug("Couldn't find thumbnail or its frame");
            return false;
        }
        const auto bitmap = static_cast<PMaskedBitmapMBMP>(request.thumbnail);
        if (request.preview)
        {
            DrawTransition(frame, request.button);
            thumbnail->FSetMbmp(bitmap);
            return true;
        }

        const long state = states[request.frame_state];
        if (frame->Sno() != state && !frame->FChangeState(state))
            return false;
        const bool transitionChanged =
            request.frame_state != MM_STUDIO_SORT_DISABLED && DrawTransition(frame, request.button);
        if (thumbnail->FSetMbmp(bitmap) || transitionChanged)
            frame->InvalRc(nullptr);
        return true;
    }

    static int Call(void *context, MMStudioSceneSortEffect effect, MMStudioSceneSortRequest *request)
    {
        auto &host = *static_cast<SortHost *>(context);
        auto sorter = host.sorter;
        const auto pending = host.exception;
        const int status = host.Guard([&]() -> int {
            switch (effect)
            {
            case MM_STUDIO_SORT_PREPARE_GRAPHICS:
                return sorter->_FInit(vpapp->Pkwa(), host.id, host.resources);
            case MM_STUDIO_SORT_ENTER_GRAPHICS:
                if (sorter->_FEnterState(ksnoInit))
                    return 1;
                host.sorter = nullptr;
                Warn("KidspaceGraphicObject immediately destroyed!");
                return 0;
            case MM_STUDIO_SORT_ADD_ORIGINAL:
                return host.source->FAddToCmvi(&sorter->_cmvi, &request->count);
            case MM_STUDIO_SORT_BIND_MOVIE:
                sorter->_pmvie = host.source;
                sorter->_pmvie->AddRef();
                sorter->_pstdio = host.studio;
                request->current = sorter->_pmvie->Iscen();
                request->count = sorter->_pmvie->Cscen();
                break;
            case MM_STUDIO_SORT_ACCELERATORS:
                if (request->enabled)
                    vpapp->EnableAccel();
                else
                    vpapp->DisableAccel();
                break;
            case MM_STUDIO_SORT_MAKE_SLOT: return MakeSlot(*request);
            case MM_STUDIO_SORT_DRAW_SLOT: return DrawSlot(*request);
            case MM_STUDIO_SORT_SHOW_SELECTION:
            {
                auto frame = Frame(request->frame);
                if (!frame)
                {
                    Bug("Where's my frame to select?");
                    break;
                }
                const long state = request->frame_state == MM_STUDIO_SORT_ENABLED ? kstBrowserEnabled :
                    request->frame_state == MM_STUDIO_SORT_DRAGGING ? kstBrowserScrollingSel : kstBrowserSelected;
                if (frame->Sno() != state)
                    frame->FChangeState(state);
                break;
            }
            case MM_STUDIO_SORT_ARROWS:
                SetArrow(request->frame, request->back != 0);
                SetArrow(request->frame + 1, request->forward != 0);
                break;
            case MM_STUDIO_SORT_FIND_TRANSITION_FRAME:
                host.transitionFrame = Frame(request->frame);
                if (!host.transitionFrame)
                    Bug("kid doesn't exist");
                return host.transitionFrame != nullptr;
            case MM_STUDIO_SORT_DRAW_TRANSITION:
                if (DrawTransition(host.transitionFrame, request->button))
                    host.transitionFrame->InvalRc(nullptr);
                break;
            case MM_STUDIO_SORT_QUEUE_CANCEL: vpcex->EnqueueCid(cidSceneSortCancel, sorter); break;
            case MM_STUDIO_SORT_PICK_IMPORT: return sorter->_pstdio->FGetFniMovieOpen(&host.importPath);
            case MM_STUDIO_SORT_OPEN_IMPORT:
                host.imported = Movie::PmvieNew(vpapp->FSlowCPU(), &host.importClient, &host.importPath, cnoNil);
                return host.imported != nullptr;
            case MM_STUDIO_SORT_ADD_IMPORT:
                return host.imported->FAddToCmvi(&sorter->_cmvi, &request->count);
            case MM_STUDIO_SORT_RELEASE_IMPORT: ReleasePpo(&host.imported); break;
            case MM_STUDIO_SORT_BUSY:
                if (request->enabled)
                    vapp.BeginLongOp();
                else
                    vapp.EndLongOp();
                break;
            case MM_STUDIO_SORT_APPLY:
                if (!sorter->_pmvie->FSetCmvi(&sorter->_cmvi))
                    return 0;
                request->count = sorter->_pmvie->Cscen();
                request->current = sorter->_pmvie->Iscen();
                break;
            case MM_STUDIO_SORT_SWITCH_SCENE: sorter->_pmvie->FSwitchScen(request->current); break;
            case MM_STUDIO_SORT_CLEAR_UNDO: sorter->_pmvie->ClearUndo(); break;
            case MM_STUDIO_SORT_SCENE_TOOL:
                if (sorter->_pmvie)
                {
                    auto view = static_cast<PMovieView>(sorter->_pmvie->PddgActive());
                    AssertPo(view, 0);
                    view->SetTool(toolDefault);
                    sorter->_pstdio->ChangeTool(toolDefault);
                }
                break;
            case MM_STUDIO_SORT_EMPTY_COMPOSITION: sorter->_cmvi.Empty(); break;
            case MM_STUDIO_SORT_RELEASE_MOVIE: ReleasePpo(&sorter->_pmvie); break;
            case MM_STUDIO_SORT_RELEASE_GRAPHICS: ReleasePpo(&host.sorter); break;
            case MM_STUDIO_SORT_RELEASE_GLASS:
            {
                auto glass = vpapp->Pkwa()->PgobFromHid(kidGenericDisableGlass);
                ReleasePpo(&glass);
                break;
            }
            case MM_STUDIO_SORT_REPORT_ERROR: PushErc(ercSocSceneSortError); break;
            }
            return 1;
        });
        if (pending)
            host.exception = pending;
        return status;
    }
};

SceneSorter::SceneSorter(PGraphicsObjectBlock pgcb) : SceneSorter_PAR(pgcb)
{
    Assert(!_pmvie && !_pstdio, "SceneSorter block not cleared");
}

SceneSorter::~SceneSorter(void)
{
    SortHost host(this);
    mm_studio_scene_sorter_dispose(&_sort, &host.services);
    host.Rethrow();
}

PSceneSorter SceneSorter::PscrtNew(long hid, PMovie pmvie, PStudio pstdio, PResourceCache prca)
{
    AssertPo(pmvie, 0);
    AssertPo(pstdio, 0);
    auto parent = vapp.Pkwa()->PgobFromHid(kidBackground);
    if (!parent)
    {
        Bug("Couldn't find background GraphicsObject");
        return nullptr;
    }

    RC bounds(0, 0, krelOne, krelOne);
    GraphicsObjectBlock block;
    block.Set(hid, parent, fgobNil, kginDefault, pvNil, &bounds);
    auto sorter = NewObj SceneSorter(&block);
    if (!sorter)
        return nullptr;
    SortHost host(sorter);
    host.source = pmvie;
    host.studio = pstdio;
    host.resources = prca;
    host.id = hid;
    const int status = mm_studio_scene_sorter_open(&sorter->_sort, &host.services);
    host.Rethrow();
    return status > 0 ? host.sorter : nullptr;
}

bool SceneSorter::_FCommand(MMStudioSceneSortCommand command, PCommand pcmd)
{
    AssertThis(0);
    SortHost host(this);
    const int status = mm_studio_scene_sorter_command(&_sort, &_cmvi, command, pcmd->rglw[0], pcmd->rglw[1],
                                                      pcmd->rglw[2], &host.services);
    host.Rethrow();
    return status > 0;
}

bool SceneSorter::FCmdInit(PCommand pcmd) { return _FCommand(MM_STUDIO_SORT_INIT, pcmd); }
bool SceneSorter::FCmdSelect(PCommand pcmd) { return _FCommand(MM_STUDIO_SORT_SELECT, pcmd); }
bool SceneSorter::FCmdInsert(PCommand pcmd) { return _FCommand(MM_STUDIO_SORT_INSERT, pcmd); }
bool SceneSorter::FCmdScroll(PCommand pcmd) { return _FCommand(MM_STUDIO_SORT_SCROLL, pcmd); }
bool SceneSorter::FCmdNuke(PCommand pcmd) { return _FCommand(MM_STUDIO_SORT_REMOVE, pcmd); }
bool SceneSorter::FCmdPortfolio(PCommand pcmd) { return _FCommand(MM_STUDIO_SORT_IMPORT, pcmd); }
bool SceneSorter::FCmdTransition(PCommand pcmd) { return _FCommand(MM_STUDIO_SORT_TRANSITION, pcmd); }
bool SceneSorter::FCmdDismiss(PCommand pcmd)
{
    return _FCommand(pcmd->cid == cidSceneSortOk ? MM_STUDIO_SORT_OK : MM_STUDIO_SORT_CANCEL, pcmd);
}

RTCLASS(MaskedBitmapGraphicsObject)

#ifdef DEBUG
void MaskedBitmapGraphicsObject::AssertValid(LegacyUlong grf)
{
    MaskedBitmapGraphicsObject_PAR::AssertValid(0);
    AssertMaskedBitmap(_pmbmp, true);
}

void MaskedBitmapGraphicsObject::MarkMem(void)
{
    AssertThis(0);

    MaskedBitmapGraphicsObject_PAR::MarkMem();
    MarkMaskedBitmap(_pmbmp);
}
#endif /* DEBUG */

/******************************************************************************
    MaskedBitmapGraphicsObject
        Constructor for the MaskedBitmapGraphicsObject class.

    Arguments:
        PGraphicsObjectBlock pgcb    -- Gob Creation Block to be passed to the parent class
        PMaskedBitmapMBMP pmbmp  -- the MaskedBitmapMBMP to use when drawing this MaskedBitmapGraphicsObject

************************************************************ PETED ***********/
MaskedBitmapGraphicsObject::MaskedBitmapGraphicsObject(PGraphicsObjectBlock pgcb) : GraphicsObject(pgcb)
{
    _pmbmp = pvNil;
    AssertThis(0);
}

/******************************************************************************
    PgompNew
        Creates a MaskedBitmapGraphicsObject as a child of the given parent.  The new MaskedBitmapGraphicsObject will
        be exactly the same size as the parent, and will have the given hid.

    Arguments:
        PMaskedBitmapMBMP pmbmp  -- the MaskedBitmapMBMP to draw as this MaskedBitmapGraphicsObject
        PGraphicsObject pgobPar -- the parent of this MaskedBitmapGraphicsObject
        long hid     -- the hid (kid) of this MaskedBitmapGraphicsObject

    Returns: pointer to the MaskedBitmapGraphicsObject if it succeeds, pvNil otherwise

************************************************************ PETED ***********/
PMaskedBitmapGraphicsObject MaskedBitmapGraphicsObject::PgompNew(PGraphicsObject pgobPar, long hid)
{
    AssertPo(pgobPar, 0);

    PMaskedBitmapGraphicsObject pgomp = pvNil;
    GraphicsObjectBlock gcb;
    RC rcRel(0, 0, krelOne, krelOne);

    gcb.Set(hid, pgobPar, fgobNil, kginDefault, pvNil, &rcRel);

    pgomp = NewObj MaskedBitmapGraphicsObject(&gcb);

    if (pgomp != pvNil && pgobPar->FIs(kclsKidspaceGraphicObject))
    {
        PT pt;
        RC rcAbs;

        ((KidspaceGraphicObject *)pgobPar)->GetPtReg(&pt);
        pgomp->GetPos(&rcAbs, &rcRel);
        rcAbs.Offset(-pt.xp, -pt.yp);
        pgomp->SetPos(&rcAbs, &rcRel);
    }

    return pgomp;
}

/******************************************************************************
    Draw
        Draws the given MaskedBitmapGraphicsObject

    Arguments:
        PGraphicsEnvironment pgnv    -- the graphics environment in which to draw
        RC *prcClip  -- the clipping rect; this is ignored

************************************************************ PETED ***********/
void MaskedBitmapGraphicsObject::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    AssertThis(0);
    AssertPo(pgnv, 0);
    AssertVarMem(prcClip);

    RC rc;

    if (_pmbmp == pvNil)
        return;

    GetMaskedBitmapBounds(_pmbmp, &rc);
    rc.OffsetToOrigin();
    pgnv->DrawMbmp(_pmbmp, &rc);
}

/******************************************************************************
    FSetMbmp
        Replaces the MaskedBitmapMBMP for this MaskedBitmapGraphicsObject with the given MaskedBitmapMBMP.

    Arguments:
        PMaskedBitmapMBMP pmbmp -- pointer to the MaskedBitmapMBMP

    Returns: fTrue if the new MaskedBitmapMBMP is different from the old one

************************************************************ PETED ***********/
bool MaskedBitmapGraphicsObject::FSetMbmp(PMaskedBitmapMBMP pmbmp)
{
    AssertMaskedBitmap(pmbmp, true);

    bool fRedraw = (_pmbmp != pmbmp);

    ReleaseMaskedBitmap(&_pmbmp);
    if (pmbmp != pvNil)
        mm_masked_owner_retain(pmbmp);
    _pmbmp = pmbmp;

    return fRedraw;
}

/******************************************************************************
    PgompFromHidScr
        Given an HID, return the MaskedBitmapGraphicsObject with that hid

    Arguments:
        long hid -- the hid of the MaskedBitmapGraphicsObject to find

    Returns: pointer to the MaskedBitmapGraphicsObject

************************************************************ PETED ***********/
PMaskedBitmapGraphicsObject MaskedBitmapGraphicsObject::PgompFromHidScr(long hid)
{
    PMaskedBitmapGraphicsObject pgomp;

    pgomp = (PMaskedBitmapGraphicsObject)vapp.Pkwa()->PgobFromHid(hid);
    if (pgomp != pvNil)
        Assert(pgomp->FIs(kclsMaskedBitmapGraphicsObject), "GraphicsObject isn't a MaskedBitmapGraphicsObject");
    return pgomp;
}
