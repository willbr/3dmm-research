/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************
    Author: ShonK
    Project: Kauai
    Copyright (c) Microsoft Corporation

    This is a class that knows how to create GOKs, Help Balloons and
    Kidspace script interpreters. It exists so an app can customize
    default behavior.

***************************************************************************/
#include <exception>
#include "kidframe.h"
#include "mm/command_dispatch.h"
#include "mm/kidspace_modal.h"
#include "mm/kidspace_world.h"
ASSERTNAME

using GraphicalObjectRepresentation::PKidspaceGraphicObject;

RTCLASS(WorldOfKidspace)

/***************************************************************************
    Constructor for a World of Kidspace GraphicsObject.
***************************************************************************/
WorldOfKidspace::WorldOfKidspace(GraphicsObjectBlock *pgcb, PStringRegistry pstrg)
    : WorldOfKidspace_PAR(pgcb), _clokAnim(CommandHandler::HidUnique()), _clokNoSlip(CommandHandler::HidUnique(), fclokNoSlip),
      _clokGen(CommandHandler::HidUnique()), _clokReset(CommandHandler::HidUnique(), fclokReset)
{
    AssertThis(0);
    AssertNilOrPo(pstrg, 0);

    if (pvNil == pstrg)
        pstrg = &_strg;
    _pstrg = pstrg;
    _pstrg->AddRef();

    _clokAnim.Start(0);
    _clokNoSlip.Start(0);
    _clokGen.Start(0);
    _clokReset.Start(0);
}

/***************************************************************************
    Destructor for a kidspace world.
***************************************************************************/
WorldOfKidspace::~WorldOfKidspace(void)
{
    ReleasePpo(&_pstrg);
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of a WorldOfKidspace.
***************************************************************************/
void WorldOfKidspace::AssertValid(LegacyUlong grf)
{
    WorldOfKidspace_PAR::AssertValid(0);
    AssertPo(&_strg, 0);
}

/***************************************************************************
    Mark memory for the WorldOfKidspace.
***************************************************************************/
void WorldOfKidspace::MarkMem(void)
{
    AssertValid(0);
    WorldOfKidspace_PAR::MarkMem();
    MarkMemObj(&_strg);
}
#endif // DEBUG

/***************************************************************************
    Return whether the GraphicsObject is in this kidspace world.
***************************************************************************/
bool WorldOfKidspace::FGobIn(PGraphicsObject pgob)
{
    AssertThis(0);
    AssertPo(pgob, 0);

    return pgob && mm_command_modal_allows(static_cast<PGraphicsObject>(this), pgob, [](void *object) -> void * {
        return static_cast<PGraphicsObject>(object)->PgobPar();
    });
}

/***************************************************************************
    Get a KidspaceGraphicObjectDescriptor from the given chunk.
***************************************************************************/
MMKidspaceOwner *WorldOfKidspace::PgokdFetch(ChunkTagOrType ctg, ChunkNumber cno, PResourceCache prca)
{
    AssertThis(0);
    AssertPo(prca, 0);

    return FetchKidspaceDescriptor(prca->Resources(), ctg, cno);
}

namespace
{
struct KidspaceCreationHost
{
    PWorldOfKidspace world;
    PResourceCache resources;
    std::exception_ptr error;

    template <class Action> int Call(Action action)
    {
        try
        {
            return action();
        }
        catch (...)
        {
            if (!error)
                error = std::current_exception();
            return MM_KIDSPACE_WORLD_HOST_ERROR;
        }
    }

    void Rethrow() const
    {
        if (error)
            std::rethrow_exception(error);
    }

    static const MMKidspaceWorldServices services;
};

const MMKidspaceWorldServices KidspaceCreationHost::services{
    [](void *context, void *object) {
        auto &host = *static_cast<KidspaceCreationHost *>(context);
        return host.Call([&] { return host.world->FGobIn(static_cast<PGraphicsObject>(object)); });
    },
    [](void *context, long *id) {
        return static_cast<KidspaceCreationHost *>(context)->Call([&] {
            *id = CommandHandler::HidUnique();
            return 1;
        });
    },
    [](void *context, long id) {
        auto &host = *static_cast<KidspaceCreationHost *>(context);
        return host.Call([&] { return host.world->PcmhFromHid(id) != nullptr; });
    },
    [](void *context, MMU32 number, MMKidspaceOwner **descriptor) {
        auto &host = *static_cast<KidspaceCreationHost *>(context);
        return host.Call([&] {
            *descriptor = host.world->PgokdFetch(kctgGokd, number, host.resources);
            return *descriptor != nullptr;
        });
    },
    [](void *context, void *parent, long id, MMKidspaceOwner *descriptor, void **object) {
        auto &host = *static_cast<KidspaceCreationHost *>(context);
        return host.Call([&] {
            *object = KidspaceGraphicObject::PgokNew(host.world, static_cast<PGraphicsObject>(parent), id, descriptor,
                                                     host.resources);
            return *object != nullptr;
        });
    },
    [](void *context, MMKidspaceOwner *descriptor) {
        return static_cast<KidspaceCreationHost *>(context)->Call([&] {
            mm_kidspace_owner_release(descriptor);
            return 1;
        });
    }};
}

/***************************************************************************
    Create a new gob in this kidspace world.
***************************************************************************/
PKidspaceGraphicObject WorldOfKidspace::PgokNew(PGraphicsObject pgobPar, long hid, ChunkNumber cnoGokd, PResourceCache prca)
{
    AssertThis(0);
    AssertNilOrPo(pgobPar, 0);
    static_assert(hidNil == 0, "Kidspace world handler sentinel");
    KidspaceCreationHost host{this, prca, {}};
    void *object = nullptr;
    const auto status = mm_kidspace_world_create(static_cast<PGraphicsObject>(this), pgobPar, hid, cnoGokd,
                                                 &host.services, &host, &object);
    host.Rethrow();
    if (status == MM_KIDSPACE_WORLD_BAD_PARENT)
    {
        Bug("Parent is not in this kidspace world");
    }
    else if (status == MM_KIDSPACE_WORLD_DUPLICATE_ID)
    {
        BugVar("command handler with this ID already exists", &hid);
    }
    return static_cast<PKidspaceGraphicObject>(object);
}

/***************************************************************************
    Create a new script interpreter for this kidspace world.
***************************************************************************/
PGraphicsObjectInterpreter WorldOfKidspace::PscegNew(PResourceCache prca, PGraphicsObject pgob)
{
    AssertThis(0);
    AssertPo(prca, 0);
    AssertPo(pgob, 0);

    return NewObj GraphicsObjectInterpreter(this, prca, pgob);
}

/***************************************************************************
    Create a new help balloon.
***************************************************************************/
PBalloon WorldOfKidspace::PhbalNew(PGraphicsObject pgobPar, PResourceCache prca, ChunkNumber cnoTopic, PTopic phtop)
{
    AssertThis(0);
    AssertNilOrPo(pgobPar, 0);
    AssertPo(prca, 0);
    AssertNilOrVarMem(phtop);

    KidspaceCreationHost host{this, prca, {}};
    void *parent;
    const auto status = mm_kidspace_world_parent(static_cast<PGraphicsObject>(this), pgobPar, host.services.contains,
                                                 &host, &parent);
    host.Rethrow();
    if (status <= 0)
    {
        Bug("Parent is not in this kidspace world");
        return pvNil;
    }

    return Balloon::PhbalCreate(this, static_cast<PGraphicsObject>(parent), prca, cnoTopic, phtop);
}

/***************************************************************************
    Get the command handler for this hid.
***************************************************************************/
PCommandHandler WorldOfKidspace::PcmhFromHid(long hid)
{
    AssertThis(0);
    PCommandHandler pcmh;

    switch (hid)
    {
    case hidNil:
        return pvNil;

    case khidApp:
        return vpappb;
    }

    if (pvNil != (pcmh = PclokFromHid(hid)))
        return pcmh;
    return PgobFromHid(hid);
}

/***************************************************************************
    Get the clock having the given hid.
***************************************************************************/
PClock WorldOfKidspace::PclokFromHid(long hid)
{
    AssertThis(0);

    if (khidClokGokGen == hid)
        return &_clokGen;
    if (khidClokGokReset == hid)
        return &_clokReset;

    return Clock::PclokFromHid(hid);
}

/***************************************************************************
    Get the parent gob of the given gob. This is here so a kidspace world
    can limit what scripts can get to.
***************************************************************************/
PGraphicsObject WorldOfKidspace::PgobParGob(PGraphicsObject pgob)
{
    AssertThis(0);
    AssertPo(pgob, 0);

    pgob = pgob->PgobPar();
    if (pvNil == pgob || !FGobIn(pgob))
        return pvNil;
    return pgob;
}

/***************************************************************************
    Find a file given a string.
***************************************************************************/
bool WorldOfKidspace::FFindFile(PString pstnSrc, PFilename pfni)
{
    AssertThis(0);
    AssertPo(pstnSrc, 0);
    AssertPo(pfni, 0);

    return pfni->FBuildFromPath(pstnSrc);
}

/***************************************************************************
    Put up an alert (and don't return until it is dismissed).
***************************************************************************/
tribool WorldOfKidspace::TGiveAlert(PString pstn, long bk, long cok)
{
    AssertThis(0);

    return vpappb->TGiveAlertSz(pstn->Psz(), bk, cok);
}

/***************************************************************************
    Put up an alert (and don't return until it is dismissed).
***************************************************************************/
void WorldOfKidspace::Print(PString pstn)
{
    AssertThis(0);
    AssertPo(pstn, 0);

    // REVIEW shonk: implement WorldOfKidspace::Print better
#ifdef WIN
    OutputDebugString(pstn->Psz());
    OutputDebugString(PszLit("\n"));
#endif // WIN
}

/***************************************************************************
    Return the current cursor state. This takes the frame cursor state from
    vpappb and the rest from this kidspace world.
***************************************************************************/
ulong WorldOfKidspace::GrfcustCur(bool fAsynch)
{
    AssertThis(0);

    return GrfcustAdjust(vpappb->GrfcustCur(fAsynch));
}

/***************************************************************************
    Modify the current cursor state. This sets the frame values in vpappb
    and the rest in this kidspace world.
***************************************************************************/
void WorldOfKidspace::ModifyGrfcust(ulong grfcustOr, ulong grfcustXor)
{
    AssertThis(0);

    // write all the bits to the app. Also adjust our internal _grfcust
    vpappb->ModifyGrfcust(grfcustOr, grfcustXor);

    _grfcust |= grfcustOr;
    _grfcust ^= grfcustXor;
}

/***************************************************************************
    Adjust the given grfcust (take the Frame bits from it and combine with
    our other bits).
***************************************************************************/
ulong WorldOfKidspace::GrfcustAdjust(ulong grfcust)
{
    AssertThis(0);

    grfcust &= kgrfcustFrame;
    grfcust |= _grfcust & (kgrfcustKid | kgrfcustApp);
    return grfcust;
}

namespace
{
struct KidspaceModalHost
{
    PWorldOfKidspace world;
    PResourceCache resources;
    long *result;
    std::exception_ptr error;

    template <class Action> int Call(Action action)
    {
        try
        {
            return action();
        }
        catch (...)
        {
            if (!error)
                error = std::current_exception();
            return -1;
        }
    }

    static const MMKidspaceModalServices services;
};

const MMKidspaceModalServices KidspaceModalHost::services{
    [](void *context, int suspend) {
        auto &host = *static_cast<KidspaceModalHost *>(context);
        return host.Call([&] {
            GraphicsObjectTreeEnumerator tree;
            PGraphicsObject object;
            ulong flags;
            int result = 1;
            tree.Init(host.world, fgteNil);
            while (tree.FNextGob(&object, &flags, fgteNil))
            {
                if (!(flags & fgtePre) || !object->FIs(kclsKidspaceGraphicObject))
                    continue;
                const int status = host.Call([&] {
                    const auto gob = static_cast<PKidspaceGraphicObject>(object);
                    if (suspend)
                        gob->Suspend();
                    else
                        gob->Resume();
                    return 1;
                });
                if (status < 0)
                    result = status;
            }
            return result;
        });
    },
    [](void *context) {
        return static_cast<KidspaceModalHost *>(context)->Call([] { return vpappb->FPushModal(); });
    },
    [](void *context, void **world) {
        auto &host = *static_cast<KidspaceModalHost *>(context);
        return host.Call([&] {
            GraphicsObjectBlock gcb;
            gcb.Set(CommandHandler::HidUnique(), host.world, fgobNil, kginMark);
            gcb._rcRel.Set(0, 0, krelOne, krelOne);
            *world = NewObj WorldOfKidspace(&gcb, host.world->Pstrg());
            return *world != nullptr;
        });
    },
    [](void *context, int pause) {
        return static_cast<KidspaceModalHost *>(context)->Call([&] {
            if (pause)
                vpsndm->PauseAll();
            else
                vpsndm->ResumeAll();
            return 1;
        });
    },
    [](void *context, void *world) {
        return static_cast<KidspaceModalHost *>(context)->Call([&] {
            vpcex->SetModalGob(static_cast<PWorldOfKidspace>(world));
            return 1;
        });
    },
    [](void *context, void *world, MMU32 topic) {
        auto &host = *static_cast<KidspaceModalHost *>(context);
        return host.Call([&] {
            const auto modal = static_cast<PWorldOfKidspace>(world);
            return modal->PhbalNew(modal, host.resources, topic) != nullptr;
        });
    },
    [](void *context) {
        auto &host = *static_cast<KidspaceModalHost *>(context);
        return host.Call([&] { return vpappb->FModalLoop(host.result); });
    },
    [](void *context, void *world) {
        return static_cast<KidspaceModalHost *>(context)->Call([&] {
            static_cast<PWorldOfKidspace>(world)->Release();
            return 1;
        });
    },
    [](void *context) {
        return static_cast<KidspaceModalHost *>(context)->Call([] {
            vpappb->PopModal();
            return 1;
        });
    }};
}

/***************************************************************************
    Do a modal help topic.
***************************************************************************/
bool WorldOfKidspace::FModalTopic(PResourceCache prca, ChunkNumber cnoTopic, long *plwRet)
{
    AssertThis(0);
    AssertPo(prca, 0);
    AssertVarMem(plwRet);

    KidspaceModalHost host{this, prca, plwRet, {}};
    const auto status = mm_kidspace_modal_topic(cnoTopic, &host.services, &host);
    if (host.error)
        std::rethrow_exception(host.error);
    return status > 0;
}
