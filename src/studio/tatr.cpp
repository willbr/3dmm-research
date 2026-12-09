/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

    tatr.cpp: Theater class

    Primary Author: ******
    Review Status: REVIEWED - any changes to this file must be reviewed!

    A Theater (theater) is similar to a Studio, but has no UI and is used for
    playback only.

***************************************************************************/
#include <exception>
#include "studio.h"
#include "document_storage_host.h"
ASSERTNAME

RTCLASS(Theater)

const long kcmhlTheater = 0x10000;

BEGIN_CMD_MAP(Theater, CommandHandler)
ON_CID_GEN(cidTheaterLoad, &Theater::FCmdLoad, pvNil)
ON_CID_GEN(cidTheaterPlay, &Theater::FCmdPlay, pvNil)
ON_CID_GEN(cidTheaterStop, &Theater::FCmdStop, pvNil)
ON_CID_GEN(cidTheaterRewind, &Theater::FCmdRewind, pvNil)
END_CMD_MAP_NIL()

/***************************************************************************
    Create a new Theater
***************************************************************************/
PTheater Theater::PtatrNew(long kidParent)
{
    PTheater ptatr;

    ptatr = NewObj Theater(HidUnique());
    if (pvNil == ptatr)
        return pvNil;
    if (!ptatr->_FInit(kidParent))
    {
        ReleasePpo(&ptatr);
        return pvNil;
    }
    AssertPo(ptatr, 0);
    return ptatr;
}

/***************************************************************************
    Initialize the Theater
***************************************************************************/
bool Theater::_FInit(long kidParent)
{
    AssertBaseThis(0);

    _kidParent = kidParent;

    if (!vpcex->FAddCmh(this, kcmhlTheater))
        return fFalse;

    return fTrue;
}

struct Theater::TheaterHost : DocumentStorageHost
{
    PTheater theater = nullptr;
    PTheater *owner = nullptr;
    PMovieClientCallbacks client = nullptr;
    PMovie pendingMovie = nullptr;
    Filename file;
#ifdef BUG1907
    const MMStudioTheaterServices services{this, 1, Call, WithSceneRuntime};
#else
    const MMStudioTheaterServices services{this, 0, Call, WithSceneRuntime};
#endif

    explicit TheaterHost(PTheater theater) : DocumentStorageHost(nullptr), theater(theater) {}

    static int WithSceneRuntime(void *context, MMSceneRuntimeApply apply, void *request)
    {
        auto &host = *static_cast<TheaterHost *>(context);
        return host.Guard([&] {
            MMSceneRuntimeServices runtime;
            Scene::BindRuntime(host.theater->_pmvie->Pscen(), &runtime);
            return apply(request, &runtime);
        });
    }

    // The view keeps its own movie reference until it leaves the window tree.
    static void DropMovie(PMovie &movie)
    {
        if (movie)
            movie->CloseAllDdg();
        ReleasePpo(&movie);
    }

    static int Call(void *context, MMStudioTheaterEffect effect, MMStudioTheaterRequest *request)
    {
        auto &host = *static_cast<TheaterHost *>(context);
        auto theater = host.theater;
        const auto error = host.exception;
        const int status = host.Guard([&]() -> int {
            switch (effect)
            {
            case MM_STUDIO_THEATER_CREATE:
                *host.owner = PtatrNew(request->value);
                return *host.owner != nullptr;
            case MM_STUDIO_THEATER_DUPLICATE:
                Bug("You forgot to close the last Theater!");
                AssertPo(*host.owner, 0);
                break;
            case MM_STUDIO_THEATER_OPEN_COMPLETED:
                vpcex->EnqueueCid(cidTheaterOpenCompleted, pvNil, pvNil, request->value);
                break;
            case MM_STUDIO_THEATER_NEW_CLIENT:
                host.client = NewObj MovieClientCallbacks(kdxpWorkspace, kdypWorkspace, kcbStudioCache);
                return host.client != nullptr;
            case MM_STUDIO_THEATER_READ_PORTFOLIO:
                vpapp->GetPortfolioDoc(&host.file);
                if (host.file.Ftg() != kftg3mm)
                {
                    Bug("Portfolio's Filename has bad FileType in theater");
                    return 0;
                }
                break;
            case MM_STUDIO_THEATER_BUSY:
                if (request->value)
                    vpappb->BeginLongOp();
                else
                    vpappb->EndLongOp();
                break;
            case MM_STUDIO_THEATER_HAS_MOVIE: return theater->_pmvie != nullptr;
            case MM_STUDIO_THEATER_CLOSE_VIEW:
            {
                auto view = static_cast<PMovieView>(theater->_pmvie->PddgActive());
                return !view || view->FCloseDoc(fFalse);
            }
            case MM_STUDIO_THEATER_RELEASE_MOVIE: DropMovie(theater->_pmvie); break;
            case MM_STUDIO_THEATER_PURGE_FILES: vptagm->ClearCache(sidNil, ftagmFile); break;
            case MM_STUDIO_THEATER_OPEN_MOVIE:
                host.pendingMovie = Movie::PmvieNew(vpapp->FSlowCPU(), host.client, &host.file, cnoNil);
                return host.pendingMovie != nullptr;
            case MM_STUDIO_THEATER_RELEASE_CLIENT: ReleasePpo(&host.client); break;
            case MM_STUDIO_THEATER_NEW_VIEW:
            {
                auto parent = vpapp->Pkwa()->PgobFromHid(theater->_kidParent);
                if (!parent)
                {
                    Bug("Couldn't find gob for Theater's kidParent");
                    return 0;
                }
                GraphicsObjectBlock block;
                block.Set(HidUnique(), parent);
                return host.pendingMovie->PddgNew(&block) != nullptr;
            }
            case MM_STUDIO_THEATER_HAS_SCENES:
                return (request->pending_movie ? host.pendingMovie : theater->_pmvie)->Cscen() > 0;
            case MM_STUDIO_THEATER_SWITCH_SCENE:
                return (request->pending_movie ? host.pendingMovie : theater->_pmvie)->FSwitchScen(request->value);
            case MM_STUDIO_THEATER_PUBLISH_MOVIE:
                theater->_pmvie = host.pendingMovie;
                host.pendingMovie = nullptr;
                break;
            case MM_STUDIO_THEATER_DISCARD_MOVIE: DropMovie(host.pendingMovie); break;
            case MM_STUDIO_THEATER_LOAD_COMPLETED:
                vpcex->EnqueueCid(cidTheaterLoadCompleted, pvNil, pvNil, request->value);
                break;
            case MM_STUDIO_THEATER_SHOW_VIEW:
            {
                auto view = static_cast<PMovieView>(theater->_pmvie->PddgActive());
                if (!view)
                    return 0;
                RC absolute, relative;
                view->GetPos(&absolute, &relative);
                relative.Set(0, 0, krelOne, krelOne);
                view->SetPos(&absolute, &relative);
                break;
            }
            case MM_STUDIO_THEATER_IS_PLAYING: return theater->_pmvie->FPlaying();
            case MM_STUDIO_THEATER_TOGGLE_PLAY: theater->_pmvie->Play(); break;
            case MM_STUDIO_THEATER_STOP_SOUNDS: StopAllMovieSounds(); break;
            }
            return 1;
        });
        if (error)
            host.exception = error;
        return status;
    }
};

void Theater::Open(PTheater *owner, long kidParent)
{
    TheaterHost host(nullptr);
    host.owner = owner;
    mm_studio_theater_open(kidParent, *owner != nullptr, &host.services);
    host.Rethrow();
}

Theater::~Theater(void)
{
    AssertBaseThis(0);
    TheaterHost host(this);
    mm_studio_theater_dispose(&host.services);
    host.Rethrow();
}

bool Theater::FCmdLoad(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    TheaterHost host(this);
    mm_studio_theater_load(&host.services);
    host.Rethrow();
    return fTrue;
}

bool Theater::_FControl(MMStudioTheaterCommand command, PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    TheaterHost host(this);
    mm_studio_theater_control(command, &host.services);
    host.Rethrow();
    return fTrue;
}

bool Theater::FCmdPlay(PCommand pcmd) { return _FControl(MM_STUDIO_THEATER_PLAY, pcmd); }
bool Theater::FCmdStop(PCommand pcmd) { return _FControl(MM_STUDIO_THEATER_STOP, pcmd); }
bool Theater::FCmdRewind(PCommand pcmd) { return _FControl(MM_STUDIO_THEATER_REWIND, pcmd); }

#ifdef DEBUG
/***************************************************************************
    Assert the validity of the Theater.
***************************************************************************/
void Theater::AssertValid(LegacyUlong grf)
{
    Theater_PAR::AssertValid(fobjAllocated);
    AssertNilOrPo(_pmvie, 0);
}

/***************************************************************************
    Mark memory used by the Theater
***************************************************************************/
void Theater::MarkMem(void)
{
    AssertThis(0);
    Theater_PAR::MarkMem();
    MarkMemObj(_pmvie);
}
#endif // DEBUG
