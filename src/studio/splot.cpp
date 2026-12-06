/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

    splot.cpp: Splot machine class

    Primary Author: ******
    Review Status: Reviewed

***************************************************************************/
#include <exception>
#include "studio.h"
#include "document_storage_host.h"
#include "handle_services.h"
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
        psplot = nullptr;
        Warn("KidspaceGraphicObject immediately destroyed!");
        goto LFail;
    }

    /* Keep the room palette for dismissal. */
    psplot->_pglclrSav = pglclr;
    psplot->_pglclrSav->AddRef();

LFail:
    ReleasePpo(&pglclr);
    return psplot;
}

struct SplotMachine::SplotHost : DocumentStorageHost
{
    SplotMachine &machine;
    PGraphicsObject parent = nullptr;
    PMovieClientCallbacks client = nullptr;
#ifdef BUG1907
    const MMStudioSplotServices services{this, 1, Call};
#else
    const MMStudioSplotServices services{this, 0, Call};
#endif

    explicit SplotHost(SplotMachine &machine) : DocumentStorageHost(nullptr), machine(machine) {}

    static int Call(void *context, MMStudioSplotEffect effect, MMStudioSplotRequest *request)
    {
        auto &host = *static_cast<SplotHost *>(context);
        auto &machine = host.machine;
        const auto pending = host.exception;
        const int status = host.Guard([&]() -> int {
            switch (effect)
            {
            case MM_STUDIO_SPLOT_FIND_PARENT:
                host.parent = vpapp->Pkwa()->PgobFromHid(request->value);
                if (!host.parent)
                    Bug("Parent GraphicsObject for view doesn't exist");
                return host.parent != nullptr;
            case MM_STUDIO_SPLOT_NEW_CLIENT:
                host.client = NewObj MovieClientCallbacks(kdxpWorkspace, kdypWorkspace, kcbStudioCache);
                return host.client != nullptr;
            case MM_STUDIO_SPLOT_NEW_MOVIE:
                machine._pmvie = Movie::PmvieNew(vpapp->FSlowCPU(), host.client);
                return machine._pmvie != nullptr;
            case MM_STUDIO_SPLOT_ENABLE_SOUND: machine._pmvie->SetFSoundsEnabled(fTrue); break;
            case MM_STUDIO_SPLOT_NEW_VIEW:
            {
                RC bounds(0, 0, krelOne, krelOne);
                GraphicsObjectBlock block;
                block.Set(khidDdg, host.parent, fgobNil, kginDefault, pvNil, &bounds);
                return machine._pmvie->PddgNew(&block) != nullptr;
            }
            case MM_STUDIO_SPLOT_INVALIDATE: machine._pmvie->InvalViews(); break;
            case MM_STUDIO_SPLOT_RELEASE_CLIENT: ReleasePpo(&host.client); break;
            case MM_STUDIO_SPLOT_BUSY:
                if (request->value)
                    vapp.BeginLongOp();
                else
                    vapp.EndLongOp();
                break;
            case MM_STUDIO_SPLOT_CATALOG_COUNT:
            {
                auto catalog = machine._catalogs[request->asset];
                if (!catalog)
                    return 0;
                request->count = catalog->IthdMac();
                break;
            }
            case MM_STUDIO_SPLOT_OPEN_CATALOG:
            {
                auto &catalog = machine._catalogs[request->asset];
                ChunkIdentification root{request->root_type, request->root_number};
                catalog = BrowserContentList::PbclNew(pvNil, &root, request->child_type, pvNil, fTrue);
                if (!catalog)
                    return 0;
                request->count = catalog->IthdMac();
                break;
            }
            case MM_STUDIO_SPLOT_CLOSE_CATALOG: ReleasePpo(&machine._catalogs[request->asset]); break;
            case MM_STUDIO_SPLOT_READ_TAG:
            {
                auto catalog = machine._catalogs[request->asset];
                if (!catalog || request->index < 0 || request->index >= catalog->IthdMac())
                    return 0;
                ThumbnailDescriptor row{};
                catalog->GetThd(request->index, &row);
                request->tag = row.tag;
                break;
            }
            case MM_STUDIO_SPLOT_SCENE_COUNT: request->count = machine._pmvie->Cscen(); break;
            case MM_STUDIO_SPLOT_REMOVE_SCENE: return machine._pmvie->FRemScen(0);
            case MM_STUDIO_SPLOT_SOUND_DURATION: machine._pmvie->SoundQueue()->duration = request->value; break;
            case MM_STUDIO_SPLOT_STOP_SOUND: mm_frame_sound_queue_stop(machine._pmvie->SoundQueue()); break;
            case MM_STUDIO_SPLOT_PURGE_FILES: vptagm->ClearCache(sidNil, ftagmFile); break;
            case MM_STUDIO_SPLOT_CACHE_BACKGROUND:
                Assert(request->tag.sid != ksidUseCrf, "Need to open tag before using it");
                return vptagm->FCacheBackground(request->tag);
            case MM_STUDIO_SPLOT_ADD_SCENE:
            {
                TAG tag;
                TagFromCore(&tag, request->tag);
                return machine._pmvie->FAddScen(&tag);
            }
            case MM_STUDIO_SPLOT_BUILD_CAMERA_TAG:
            {
                TAG background, child;
                TagFromCore(&background, request->tag);
                if (!vptagm->FBuildChildTag(&background, request->camera, request->child_type, &child))
                    return 0;
                request->tag = TagToCore(child);
                break;
            }
            case MM_STUDIO_SPLOT_CACHE_TAG:
            {
                Assert(request->tag.sid != ksidUseCrf, "Need to open tag before using it");
                TAG tag;
                TagFromCore(&tag, request->tag);
                return vptagm->FCacheTagToHD(&tag);
            }
            case MM_STUDIO_SPLOT_CHANGE_CAMERA: return machine._pmvie->Pscen()->FChangeCam(request->camera);
            case MM_STUDIO_SPLOT_INSERT_ACTOR:
            {
                TAG tag;
                TagFromCore(&tag, request->tag);
                return machine._pmvie->FInsActr(&tag);
            }
            case MM_STUDIO_SPLOT_RESET_TOOL:
                machine._pmvie->Pscen()->SelectActr(pvNil);
                machine._pmvie->PmvuCur()->SetTool(toolDefault);
                break;
            case MM_STUDIO_SPLOT_ADD_MUSIC:
            {
                TAG tag;
                TagFromCore(&tag, request->tag);
                return machine._pmvie->FAddBkgdSnd(&tag, tribool::tYes, tribool::tNo);
            }
            case MM_STUDIO_SPLOT_PLAY_SOUND: mm_frame_sound_queue_play(machine._pmvie->SoundQueue()); break;
            case MM_STUDIO_SPLOT_CLOSE_SCENE: machine._pmvie->FSwitchScen(ivNil); break;
            case MM_STUDIO_SPLOT_CLEAR_UNDO: machine._pmvie->ClearUndo(); break;
            case MM_STUDIO_SPLOT_HANDOFF: vapp.HandoffMovie(machine._pmvie); break;
            case MM_STUDIO_SPLOT_RELEASE_GRAPHICS: machine.Release(); break;
            case MM_STUDIO_SPLOT_RESTORE_PALETTE:
                if (machine._pglclrSav)
                {
                    vapp.UpdateMarked();
                    GraphicsPort::SetActiveColors(machine._pglclrSav, fpalIdentity);
                    ReleasePpo(&machine._pglclrSav);
                }
                break;
            case MM_STUDIO_SPLOT_RELEASE_MOVIE: ReleasePpo(&machine._pmvie); break;
            }
            return 1;
        });
        if (pending)
            host.exception = pending;
        return status;
    }
};

SplotMachine::SplotMachine(PGraphicsObjectBlock pgcb) : SplotMachine_PAR(pgcb)
{
    AssertDo(mm_studio_splot_init(&_splot, KauaiCopyAllocator(), [](void *) -> MMU32 {
        return TsCurrentSystem();
    }, nullptr), "Cannot initialize Splot shufflers");
}

bool SplotMachine::FCmdInit(PCommand pcmd)
{
    AssertThis(0);
    Assert(!_pmvie, "Already Inited the Splot Machine");
    SplotHost host(*this);
    mm_studio_splot_prepare_view(pcmd->rglw[0], &host.services);
    host.Rethrow();
    return fTrue;
}

bool SplotMachine::FCmdSplot(PCommand pcmd)
{
    AssertThis(0);
    SplotHost host(*this);
    MMI32 flags[MM_STUDIO_SPLOT_ROLL_COUNT];
    for (int i = 0; i < MM_STUDIO_SPLOT_ROLL_COUNT; ++i)
        flags[i] = pcmd->rglw[i];
    mm_studio_splot_roll(&_splot, flags, &host.services);
    for (int i = 0; i < MM_STUDIO_SPLOT_ROLL_COUNT; ++i)
        pcmd->rglw[i] = flags[i];
    host.Rethrow();
    return fTrue;
}

bool SplotMachine::FCmdUpdate(PCommand pcmd)
{
    AssertThis(0);
    if (_pmvie)
    {
        SplotHost host(*this);
        mm_studio_splot_update(&_splot, &host.services);
        host.Rethrow();
    }
    return fTrue;
}

bool SplotMachine::FCmdDismiss(PCommand pcmd)
{
    AssertThis(0);
    SplotHost host(*this);
    mm_studio_splot_dismiss(pcmd->cid == cidSplotOk, _pmvie != nullptr, &host.services);
    host.Rethrow();
    return fTrue;
}

SplotMachine::~SplotMachine(void)
{
    Assert(!_pmvie || !_pmvie->PddgGet(0), "MovieView wasn't freed");
    SplotHost host(*this);
    mm_studio_splot_dispose(&_splot, _pmvie != nullptr, &host.services);
    host.Rethrow();
}

#ifdef DEBUG
void SplotMachine::AssertValid(LegacyUlong grf)
{
    SplotMachine_PAR::AssertValid(grf);
    AssertPo(_pglclrSav, 0);
    AssertNilOrPo(_pmvie, 0);
    for (auto catalog : _catalogs)
        AssertNilOrPo(catalog, 0);
    for (int i = 0; i < _splot.deck_count; ++i)
    {
        const auto &deck = _splot.deck[i];
        Assert(deck.storage.buffers[0].capacity == deck.count * sizeof(MMI32), "Wrong deck size");
        Assert(deck.next <= deck.count, "Bad deck cursor");
    }
}

void SplotMachine::MarkMem(void)
{
    SplotMachine_PAR::MarkMem();
    MarkMemObj(_pglclrSav);
    MarkMemObj(_pmvie);
    for (auto catalog : _catalogs)
        MarkMemObj(catalog);
    for (int i = 0; i < _splot.deck_count; ++i)
        MarkPv(_splot.deck[i].storage.buffers[0].data);
}
#endif // DEBUG
