/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************
    Author: ShonK
    Project: Kauai
    Reviewed:
    Copyright (c) Microsoft Corporation

    Kidspace class implementations.

***************************************************************************/
#include <exception>
#include "kidframe.h"
#include "handle_services.h"
#include "mm/kidspace_video.h"
#include "mm/script_kidspace.h"
#include "mm/string_wire.h"
ASSERTNAME

namespace GraphicalObjectRepresentation {

RTCLASS(KidspaceGraphicObject)
RTCLASS(GraphicalObjectRepresentation)
RTCLASS(GraphicalObjectRepresentationFill)
RTCLASS(GraphicalObjectRepresentationBitmap)
RTCLASS(GraphicalObjectRepresentationTiled)
RTCLASS(GraphicalObjectRepresentationVideo)

BEGIN_CMD_MAP(KidspaceGraphicObject, GraphicsObject)
ON_CID_ME(cidClicked, &KidspaceGraphicObject::FCmdClickedCore, pvNil)
ON_CID_ME(cidAlarm, &KidspaceGraphicObject::FCmdAlarm, pvNil)
ON_CID_ME(cidRollOff, &KidspaceGraphicObject::FCmdMouseMoveCore, pvNil)
ON_CID_ALL(cidKey, &KidspaceGraphicObject::FCmdAll, pvNil)
ON_CID_ALL(cidSelIdle, &KidspaceGraphicObject::FCmdAll, pvNil)
END_CMD_MAP(&KidspaceGraphicObject::FCmdAll, pvNil, kgrfcmmAll)

const long kcmhlGok = -10000;

static_assert(MM_KIDSPACE_ANIMATION_NO_SLOT == chidNil && unsigned(fgokReset) == MM_KIDSPACE_REP_FORCE_RESET,
              "Kidspace animation constants must match the engine");

namespace
{
struct KidspacePlacementHost
{
    PKidspaceGraphicObject object;
    std::exception_ptr error;

    template <class Action> int Call(Action action)
    {
        try
        {
            action();
            return 1;
        }
        catch (...)
        {
            error = std::current_exception();
            return 0;
        }
    }

    void Rethrow() const
    {
        if (error)
            std::rethrow_exception(error);
    }

    static const MMKidspacePlacementServices services;
};

const MMKidspacePlacementServices KidspacePlacementHost::services{
    [](void *, void *rep) { static_cast<PGraphicalObjectRepresentation>(rep)->AddRef(); },
    [](void *, void *rep) { static_cast<PGraphicalObjectRepresentation>(rep)->Release(); },
    [](void *context, void *rep, int streaming) {
        return static_cast<KidspacePlacementHost *>(context)->Call(
            [&] { static_cast<PGraphicalObjectRepresentation>(rep)->Stream(streaming != 0); });
    },
    [](void *context, void *rep, MMI32 width, MMI32 height, MMPixelRect *bounds) {
        return static_cast<KidspacePlacementHost *>(context)->Call([&] {
            auto representation = static_cast<PGraphicalObjectRepresentation>(rep);
            RC rect;
            representation->SetDxpDyp(width, height);
            representation->GetRc(&rect);
            *bounds = {rect.xpLeft, rect.ypTop, rect.xpRight, rect.ypBottom};
        });
    },
    [](void *context, MMPixelRect *bounds) {
        auto &host = *static_cast<KidspacePlacementHost *>(context);
        return host.Call([&] {
            RC rect;
            host.object->GetRc(&rect, cooParent);
            *bounds = {rect.xpLeft, rect.ypTop, rect.xpRight, rect.ypBottom};
        });
    },
    [](void *context, const MMPixelRect *bounds) {
        auto &host = *static_cast<KidspacePlacementHost *>(context);
        return host.Call([&] {
            RC rect(bounds->left, bounds->top, bounds->right, bounds->bottom);
            host.object->SetPos(&rect, pvNil);
        });
    },
    [](void *context, void *rep) {
        return static_cast<KidspacePlacementHost *>(context)->Call(
            [&] { static_cast<PGraphicalObjectRepresentation>(rep)->GotoNfr(0); });
    },
    [](void *context, void *rep) {
        return static_cast<KidspacePlacementHost *>(context)->Call(
            [&] { static_cast<PGraphicalObjectRepresentation>(rep)->FPlay(); });
    }};
}

struct KidspaceGraphicObject::AnimationHost
{
    PKidspaceGraphicObject object;
    std::exception_ptr error;
    PWorldOfKidspace world = nullptr;
    long grid = 0;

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

    void Rethrow() const
    {
        if (error)
            std::rethrow_exception(error);
    }

    static const MMKidspaceAnimationServices services;
    static const MMKidspaceAnimationFrameServices frames;
};

const MMKidspaceAnimationServices KidspaceGraphicObject::AnimationHost::services{
    [](void *context, MMU32 type, MMU32 number, PScript *script) {
        auto &host = *static_cast<AnimationHost *>(context);
        return host.Call([&] {
            *script = ScriptInterpreter::FetchScript({host.object->_resourceCache, nullptr}, type, number);
            return *script != nullptr;
        });
    },
    [](void *context, void **interpreter) {
        auto &host = *static_cast<AnimationHost *>(context);
        return host.Call([&] {
            *interpreter = host.object->_pwoks->PscegNew(host.object->_prca, host.object);
            return *interpreter != nullptr;
        });
    },
    [](void *context, void *interpreter, PScript script) {
        return static_cast<AnimationHost *>(context)->Call(
            [&] { return static_cast<PGraphicsObjectInterpreter>(interpreter)->FAttachScript(script); });
    },
    [](void *, void *interpreter) { static_cast<PGraphicsObjectInterpreter>(interpreter)->Release(); },
    [](void *context) {
        auto object = static_cast<AnimationHost *>(context)->object;
        object->_pwoks->PclokAnim()->RemoveCmh(object);
        object->_pwoks->PclokNoSlip()->RemoveCmh(object);
    },
    [](void *) { Warn("Couldn't attach animation script"); },
    [](void *context) {
        auto &host = *static_cast<AnimationHost *>(context);
        return host.Call([&] { return host.object->_FAdvanceFrame(); });
    }};

static bool FindKidspaceChild(MMResourceCache *cache, ChunkTagOrType parentType, ChunkNumber parentNumber,
                              ChildChunkID slot, ChunkTagOrType type, ChildChunkIdentification *out)
{
    const auto chunks = mm_resource_cache_chunks(cache);
    MMU32 number;
    if (mm_chunk_link_number(&chunks, parentType, parentNumber, slot, type, &number) != MM_CHUNK_OK)
        return false;
    *out = {{type, number}, slot};
    return true;
}

bool KidspaceGraphicObject::_FindDescriptorChild(ChildChunkID slot, ChunkTagOrType type, ChildChunkIdentification *out)
{
    const auto binding = mm_kidspace_owner_binding(_pgokd);
    return FindKidspaceChild(_resourceCache, binding->type, binding->number, slot, type, out);
}

static bool FindKidspaceCursor(const MMKidspaceOwner *owner, ulong flags, long state, MMKidspaceCursor *out)
{
    const auto descriptor = mm_kidspace_owner_descriptor(owner);
    if (mm_kidspace_cursor(descriptor, static_cast<MMU32>(flags), static_cast<MMU32>(state), out))
        return true;
    if (descriptor->cursors)
        TrashVar(out);
    return false;
}

/***************************************************************************
    Create a new kidspace gob as described in the KidspaceGraphicObjectDescriptor with given cno
    in the given ResourceCache.
***************************************************************************/
PKidspaceGraphicObject KidspaceGraphicObject::PgokNew(PWorldOfKidspace pwoks, PGraphicsObject pgobPar, long hid,
                                                     MMKidspaceOwner *pgokd, PResourceCache prca)
{
    AssertPo(pgobPar, 0);
    Assert(pgokd, "missing Kidspace descriptor");
    AssertPo(prca, 0);
    GraphicsObjectBlock gcb;
    PKidspaceGraphicObject pgok;

    if (hidNil == hid)
    {
        Bug("nil handler id");
        return pvNil;
    }

    gcb.Set(hid, pgobPar, fgobNil, kginMark);
    if (pvNil == (pgok = NewObj KidspaceGraphicObject(&gcb)))
        return pvNil;

    if (!pgok->_FInit(pwoks, pgokd, prca))
    {
        ReleasePpo(&pgok);
        return pvNil;
    }
    if (!pgok->_FEnterState(ksnoInit))
    {
        Warn("KidspaceGraphicObject immediately destroyed!");
        return pvNil;
    }

    AssertPo(pgok, 0);
    return pgok;
}

/***************************************************************************
    Static method to find the GraphicsObject that should be before a new KidspaceGraphicObject with
    this zp.
***************************************************************************/
PGraphicsObject KidspaceGraphicObject::_PgobBefore(PGraphicsObject pgobPar, long zp)
{
    AssertPo(pgobPar, 0);
    PGraphicsObject pgobBefore, pgobT;

    // find the place in the GraphicsObject tree to put the KidspaceGraphicObject.
    for (pgobBefore = pvNil, pgobT = pgobPar->PgobFirstChild(); pgobT != pvNil; pgobT = pgobT->PgobNextSib())
    {
        if (pgobT->FIs(kclsKidspaceGraphicObject))
        {
            if (((PKidspaceGraphicObject)pgobT)->_zp <= zp)
                break;
            pgobBefore = pgobT;
        }
    }
    return pgobBefore;
}

/***************************************************************************
    Constructor for the Kidspace graphic object.
***************************************************************************/
KidspaceGraphicObject::KidspaceGraphicObject(GraphicsObjectBlock *pgcb) : GraphicsObject(pgcb)
{
    _siiSound = siiNil;
    _siiMouse = siiNil;
    _hidToolTipSrc = Hid();
    _gmsCur = gmsNil;
}

/***************************************************************************
    Destructor for a KidspaceGraphicObject.
***************************************************************************/
KidspaceGraphicObject::~KidspaceGraphicObject(void)
{
    if (vpsndm != pvNil)
    {
        if (siiNil != _siiSound)
            vpsndm->Stop(_siiSound);
        if (siiNil != _siiMouse)
            vpsndm->Stop(_siiMouse);
    }

    if (_placement.streaming && _pgokd)
        mm_kidspace_owner_priority(_pgokd, crepToss);
    mm_kidspace_owner_release(_pgokd);
    if (_resourceCache)
        mm_resource_cache_release(_resourceCache);
    ReleasePpo(&_prca);
    mm_kidspace_animation_release(&_animation, &AnimationHost::services, nullptr);
    mm_kidspace_placement_release(&_placement, &KidspacePlacementHost::services, nullptr);
    ReleasePpo(&_pglcmflt);
}

/***************************************************************************
    Initialize this KidspaceGraphicObject given the cno for the gokd.
***************************************************************************/
bool KidspaceGraphicObject::_FInit(PWorldOfKidspace pwoks, ChunkNumber cno, PResourceCache prca)
{
    AssertBaseThis(0);
    AssertPo(pwoks, 0);
    AssertPo(prca, 0);
    MMKidspaceOwner *pgokd;
    bool fRet;

    if (pvNil == (pgokd = pwoks->PgokdFetch(kctgGokd, cno, prca)))
        return fFalse;

    fRet = _FInit(pwoks, pgokd, prca);
    mm_kidspace_owner_release(pgokd);

    return fRet;
}

/***************************************************************************
    Initialize this KidspaceGraphicObject.
***************************************************************************/
bool KidspaceGraphicObject::_FInit(PWorldOfKidspace pwoks, MMKidspaceOwner *pgokd, PResourceCache prca)
{
    AssertBaseThis(0);
    AssertPo(pwoks, 0);
    Assert(pgokd, "missing Kidspace descriptor");
    AssertPo(prca, 0);
    const auto cache = mm_kidspace_owner_binding(pgokd)->cache;
    if (!cache)
        return fFalse;
    MMKidspaceLocation lop;
    const auto descriptor = mm_kidspace_owner_descriptor(pgokd);
    const auto parent = PgobPar()->Hid();
    const auto parent32 = static_cast<MMI32>(parent);

    _pwoks = pwoks;
    _pgokd = pgokd;
    mm_kidspace_owner_retain(_pgokd);
    mm_kidspace_location(descriptor, parent32 == parent ? parent32 : 0, &lop);
    _placement.registration_x = lop.xp;
    _placement.registration_y = lop.yp;
    _zp = klwMax;
    _fRect = FPure(descriptor->kind & gokkRectangle);
    _fNoHit = FPure(descriptor->kind & gokkNoHitThis);
    _fNoHitKids = FPure(descriptor->kind & gokkNoHitKids);
    _animation.no_slip = FPure(descriptor->kind & gokkNoSlip);

    _prca = prca;
    _prca->AddRef();
    _resourceCache = cache;
    mm_resource_cache_retain(cache);
    AssertThis(0);
    SetZPlane(lop.zp);

    return fTrue;
}

/***************************************************************************
    This is a table of what relative chid value to use for the
    representation in the given mouse tracking state. relative means that
    the actual chid is gotten by putting the current gob state number in
    the high word.
***************************************************************************/
const ChildChunkID _mpgmschidRep[] = {
    chidNil,

    kchidEnterState, kchidUpOff,    kchidUpOffOn, kchidUpOnOff,   kchidUpOn,      kchidDownUpOff,

    kchidUpDownOn,   kchidDownUpOn, kchidDownOn,  kchidDownOnOff, kchidDownOffOn, kchidDownOff,   chidNil,
};

/***************************************************************************
    Return the chid value for the current mouse tracking state.
***************************************************************************/
ChildChunkID KidspaceGraphicObject::_ChidMouse(void)
{
    AssertThisMem();
    ChildChunkID chid;

    chid = _mpgmschidRep[_gmsCur];
    if (chidNil != chid)
        chid = ChidFromSnoDchid(_sno, chid);
    return chid;
}

/***************************************************************************
    These are the actions that can occur at transitions between mouse
    tracking states.
***************************************************************************/
enum
{
    factNil = 0x0,
    factEnqueueClick = 0x1,
};

/***************************************************************************
    The following are the transition tables between the mouse tracking
    states when given various input.
***************************************************************************/
struct GMSE
{
    Debug(long gms;) long gmsDst;
    ulong grfact;
};

#ifdef DEBUG
#define _Gmse(gms, gmsDst, grfact)                                                                                     \
    {                                                                                                                  \
        gms, gmsDst, grfact                                                                                            \
    }
#else //! DEBUG
#define _Gmse(gms, gmsDst, grfact)                                                                                     \
    {                                                                                                                  \
        gmsDst, grfact                                                                                                 \
    }
#endif //! DEBUG

/***************************************************************************
    what to do when an animation ends
***************************************************************************/
GMSE _mpgmsgmseEnd[] = {
    _Gmse(gmsNil, kgmsEnterState, factNil),

    _Gmse(kgmsEnterState, kgmsIdle, factNil), _Gmse(kgmsIdle, kgmsIdle, factNil),
    _Gmse(kgmsRollOn, kgmsOn, factNil),       _Gmse(kgmsRollOff, kgmsIdle, factNil),
    _Gmse(kgmsOn, kgmsOn, factNil),           _Gmse(kgmsReleaseOff, kgmsIdle, factNil),

    _Gmse(kgmsPressOn, kgmsDownOn, factNil),  _Gmse(kgmsReleaseOn, kgmsWait, factEnqueueClick),
    _Gmse(kgmsDownOn, kgmsDownOn, factNil),   _Gmse(kgmsDragOff, kgmsDownOff, factNil),
    _Gmse(kgmsDragOn, kgmsDownOn, factNil),   _Gmse(kgmsDownOff, kgmsDownOff, factNil),
    _Gmse(kgmsWait, kgmsWait, factNil),
};

/***************************************************************************
    what to do when we get a cidMouseMove
***************************************************************************/
GMSE _mpgmsgmseMove[] = {
    _Gmse(gmsNil, gmsNil, factNil),

    _Gmse(kgmsEnterState, kgmsIdle, factNil),
    _Gmse(kgmsIdle, kgmsRollOn, factNil),
    _Gmse(kgmsRollOn, kgmsRollOn, factNil),
    _Gmse(kgmsRollOff, kgmsIdle, factNil),
    _Gmse(kgmsOn, kgmsOn, factNil),
    _Gmse(kgmsReleaseOff, kgmsIdle, factNil),

    // shouldn't get a cidMouseMove when tracking the mouse,
    // so all of these cause asserts
    _Gmse(kgmsPressOn, gmsNil, factNil),
    _Gmse(kgmsReleaseOn, gmsNil, factNil),
    _Gmse(kgmsDownOn, gmsNil, factNil),
    _Gmse(kgmsDragOff, gmsNil, factNil),
    _Gmse(kgmsDragOn, gmsNil, factNil),
    _Gmse(kgmsDownOff, gmsNil, factNil),
    _Gmse(kgmsWait, gmsNil, factNil),
};

/***************************************************************************
    what to do when we get a cidRollOff
***************************************************************************/
GMSE _mpgmsgmseRollOff[] = {
    _Gmse(gmsNil, gmsNil, factNil),

    _Gmse(kgmsEnterState, kgmsEnterState, factNil),
    _Gmse(kgmsIdle, kgmsIdle, factNil),
    _Gmse(kgmsRollOn, kgmsOn, factNil),
    _Gmse(kgmsRollOff, kgmsRollOff, factNil),
    _Gmse(kgmsOn, kgmsRollOff, factNil),
    _Gmse(kgmsReleaseOff, kgmsReleaseOff, factNil),

    // shouldn't get a cidRollOff when tracking the mouse,
    // so all of these cause asserts
    _Gmse(kgmsPressOn, gmsNil, factNil),
    _Gmse(kgmsReleaseOn, gmsNil, factNil),
    _Gmse(kgmsDownOn, gmsNil, factNil),
    _Gmse(kgmsDragOff, gmsNil, factNil),
    _Gmse(kgmsDragOn, gmsNil, factNil),
    _Gmse(kgmsDownOff, gmsNil, factNil),

    // This one can happen if a modal comes up in response to our click
    _Gmse(kgmsWait, kgmsOn, factNil),
};

/***************************************************************************
    what to do when we get a cidMouseDown
***************************************************************************/
GMSE _mpgmsgmseMouseDown[] = {
    _Gmse(gmsNil, gmsNil, factNil),

    _Gmse(kgmsEnterState, kgmsIdle, factNil),
    _Gmse(kgmsIdle, kgmsRollOn, factNil),
    _Gmse(kgmsRollOn, kgmsOn, factNil),
    _Gmse(kgmsRollOff, kgmsIdle, factNil),
    _Gmse(kgmsOn, kgmsPressOn, factNil),
    _Gmse(kgmsReleaseOff, kgmsIdle, factNil),

    // shouldn't get a cidMouseDown when tracking the mouse,
    // so all of these cause asserts
    _Gmse(kgmsPressOn, gmsNil, factNil),
    _Gmse(kgmsReleaseOn, gmsNil, factNil),
    _Gmse(kgmsDownOn, gmsNil, factNil),
    _Gmse(kgmsDragOff, gmsNil, factNil),
    _Gmse(kgmsDragOn, gmsNil, factNil),
    _Gmse(kgmsDownOff, gmsNil, factNil),
    _Gmse(kgmsWait, gmsNil, factNil),
};

/***************************************************************************
    what to do when we get a cidTrackMouse with button down and mouse on
***************************************************************************/
GMSE _mpgmsgmseDownOn[] = {
    _Gmse(gmsNil, gmsNil, factNil),

    // shouldn't get a cidTrackMouse when not tracking the mouse,
    // so all of these cause asserts
    _Gmse(kgmsEnterState, gmsNil, factNil),
    _Gmse(kgmsIdle, gmsNil, factNil),
    _Gmse(kgmsRollOn, gmsNil, factNil),
    _Gmse(kgmsRollOff, gmsNil, factNil),
    _Gmse(kgmsOn, gmsNil, factNil),
    _Gmse(kgmsReleaseOff, gmsNil, factNil),

    _Gmse(kgmsPressOn, kgmsPressOn, factNil),
    _Gmse(kgmsReleaseOn, kgmsReleaseOn, factNil),
    _Gmse(kgmsDownOn, kgmsDownOn, factNil),
    _Gmse(kgmsDragOff, kgmsDownOff, factNil),
    _Gmse(kgmsDragOn, kgmsDragOn, factNil),
    _Gmse(kgmsDownOff, kgmsDragOn, factNil),
    _Gmse(kgmsWait, kgmsOn, factNil),
};

/***************************************************************************
    what to do when we get a cidTrackMouse with button down and mouse off
***************************************************************************/
GMSE _mpgmsgmseDownOff[] = {
    _Gmse(gmsNil, gmsNil, factNil),

    // shouldn't get a cidTrackMouse when not tracking the mouse,
    // so all of these cause asserts
    _Gmse(kgmsEnterState, gmsNil, factNil),
    _Gmse(kgmsIdle, gmsNil, factNil),
    _Gmse(kgmsRollOn, gmsNil, factNil),
    _Gmse(kgmsRollOff, gmsNil, factNil),
    _Gmse(kgmsOn, gmsNil, factNil),
    _Gmse(kgmsReleaseOff, gmsNil, factNil),

    _Gmse(kgmsPressOn, kgmsDownOn, factNil),
    _Gmse(kgmsReleaseOn, kgmsReleaseOn, factNil),
    _Gmse(kgmsDownOn, kgmsDragOff, factNil),
    _Gmse(kgmsDragOff, kgmsDragOff, factNil),
    _Gmse(kgmsDragOn, kgmsDownOn, factNil),
    _Gmse(kgmsDownOff, kgmsDownOff, factNil),
    _Gmse(kgmsWait, kgmsOn, factNil),
};

/***************************************************************************
    what to do when we get a cidTrackMouse with button up and mouse on
***************************************************************************/
GMSE _mpgmsgmseUpOn[] = {
    _Gmse(gmsNil, gmsNil, factNil),

    // shouldn't get a cidTrackMouse when not tracking the mouse,
    // so all of these cause asserts
    _Gmse(kgmsEnterState, gmsNil, factNil),
    _Gmse(kgmsIdle, gmsNil, factNil),
    _Gmse(kgmsRollOn, gmsNil, factNil),
    _Gmse(kgmsRollOff, gmsNil, factNil),
    _Gmse(kgmsOn, gmsNil, factNil),
    _Gmse(kgmsReleaseOff, gmsNil, factNil),

    _Gmse(kgmsPressOn, kgmsDownOn, factNil),
    _Gmse(kgmsReleaseOn, kgmsReleaseOn, factNil),
    _Gmse(kgmsDownOn, kgmsReleaseOn, factNil),
    _Gmse(kgmsDragOff, kgmsDownOff, factNil),
    _Gmse(kgmsDragOn, kgmsDownOn, factNil),
    _Gmse(kgmsDownOff, kgmsReleaseOff, factNil),
    _Gmse(kgmsWait, kgmsOn, factNil),
};

/***************************************************************************
    what to do when we get a cidTrackMouse with button up and mouse off
***************************************************************************/
GMSE _mpgmsgmseUpOff[] = {
    _Gmse(gmsNil, gmsNil, factNil),

    // shouldn't get a cidTrackMouse when not tracking the mouse,
    // so all of these cause asserts
    _Gmse(kgmsEnterState, gmsNil, factNil),
    _Gmse(kgmsIdle, gmsNil, factNil),
    _Gmse(kgmsRollOn, gmsNil, factNil),
    _Gmse(kgmsRollOff, gmsNil, factNil),
    _Gmse(kgmsOn, gmsNil, factNil),
    _Gmse(kgmsReleaseOff, gmsNil, factNil),

    _Gmse(kgmsPressOn, kgmsDownOn, factNil),
    _Gmse(kgmsReleaseOn, kgmsReleaseOn, factNil),
    _Gmse(kgmsDownOn, kgmsDragOff, factNil),
    _Gmse(kgmsDragOff, kgmsDownOff, factNil),
    _Gmse(kgmsDragOn, kgmsDownOn, factNil),
    _Gmse(kgmsDownOff, kgmsReleaseOff, factNil),
    _Gmse(kgmsWait, kgmsOn, factNil),
};

/***************************************************************************
    We got some input, make sure the mouse tracking state is correct,
    according to the given transition table.

    CAUTION: this KidspaceGraphicObject may not exist on return. Returns false iff the KidspaceGraphicObject
    doesn't exist on return.
***************************************************************************/
bool KidspaceGraphicObject::_FAdjustGms(GMSE *pmpgmsgmse)
{
    AssertThis(0);
    GMSE gmse;
    bool fStable = fTrue;
    Debug(bool fFirst = fTrue;)

        _DeferGorp(fTrue);
    for (;; Debug(fFirst = fFalse))
    {
        gmse = pmpgmsgmse[_gmsCur];
        Assert(gmse.gms == _gmsCur, "bad gmse table");

        if (gmsNil == gmse.gmsDst || _gmsCur == gmse.gmsDst)
        {
#ifdef DEBUG
            if (fFirst && gmsNil == gmse.gmsDst)
            {
                // Identify which transition table we got handed so future
                // diagnostics aren't a guessing game. The address compare is
                // O(N) but only runs on the failure path.
                const char *pszTable = "<unknown>";
                if (pmpgmsgmse == _mpgmsgmseEnd) pszTable = "End";
                else if (pmpgmsgmse == _mpgmsgmseMove) pszTable = "Move";
                else if (pmpgmsgmse == _mpgmsgmseRollOff) pszTable = "RollOff";
                else if (pmpgmsgmse == _mpgmsgmseMouseDown) pszTable = "MouseDown";
                else if (pmpgmsgmse == _mpgmsgmseDownOn) pszTable = "DownOn";
                else if (pmpgmsgmse == _mpgmsgmseDownOff) pszTable = "DownOff";
                else if (pmpgmsgmse == _mpgmsgmseUpOn) pszTable = "UpOn";
                else if (pmpgmsgmse == _mpgmsgmseUpOff) pszTable = "UpOff";
                String stnDiag;
                stnDiag.FFormatSz(PszLit("invalid gms change: cur=%d (kgmsCur), table=%s, gob hid=0x%x"),
                                  _gmsCur, pszTable, Hid());
                SZS szs;
                stnDiag.GetSzs(szs);
                Bug(szs);
            }
#endif // DEBUG
            Assert(!fFirst || gmsNil != gmse.gmsDst, "invalid change in gms");

            if (fStable)
                break;

            // use the done table from here on out
            Assert(pmpgmsgmse != _mpgmsgmseEnd, "bug in _mpgmsgmseEnd");
            pmpgmsgmse = _mpgmsgmseEnd;
            continue;
        }

        if (!_FSetGmsCore(gmse.gmsDst, gmse.grfact, &fStable))
            return fFalse;

        if (fStable && _mpgmsgmseEnd == pmpgmsgmse)
            break;

        AssertThis(0);
    }
    _DeferGorp(fFalse);

    return fTrue;
}

/***************************************************************************
    Set the graphical mouse state. Note that the _gmsCur may end up different
    than gms. This is similar to _FAdjustGms(_mpgmsgmseEnd), except that
    the current representation is set before trying to advance.

    CAUTION: this KidspaceGraphicObject may not exist on return. Returns false iff the KidspaceGraphicObject
    doesn't exist on return.
***************************************************************************/
bool KidspaceGraphicObject::_FSetGms(long gms, ulong grfact)
{
    AssertThis(0);
    AssertIn(gms, gmsNil, kgmsLim);
    GMSE gmse;
    bool fStable;

    _DeferGorp(fTrue);
    for (;;)
    {
        if (!_FSetGmsCore(gms, grfact, &fStable))
            return fFalse;

        if (fStable)
            break;

        Assert(_gmsCur == gms, "bad _gmsCur");

        // Nothing was set so advance
        gmse = _mpgmsgmseEnd[gms];
        Assert(gmse.gms == gms, "bad gmse table");
        Assert(gmse.gmsDst != gms, "bad gmse table");

        // continue to the next state
        gms = gmse.gmsDst;
        grfact = gmse.grfact;
    }
    _DeferGorp(fFalse);
    return fTrue;
}

/***************************************************************************
    Set the graphical mouse state. Note that _gmsCur may end up different
    than gms. *pfStable is set to false iff the gms is an auto-advance gms
    and the representation wasn't set (didn't exist or failed).

    CAUTION: this KidspaceGraphicObject may not exist on return. Returns false iff the KidspaceGraphicObject
    doesn't exist on return.
***************************************************************************/
bool KidspaceGraphicObject::_FSetGmsCore(long gms, ulong grfact, bool *pfStable)
{
    AssertThis(0);
    AssertIn(gms, gmsNil, kgmsLim);
    AssertVarMem(pfStable);
    ChildChunkID chid;
    ChunkTagOrType ctg;

    // set the gms
    _gmsCur = gms;

    // do the actions
    if (FIn(gms, kgmsMinTrack, kgmsLimTrack))
    {
        if (pvNil == vpcex->PgobTracking())
            vpcex->TrackMouse(this);
    }
    else
    {
        if (this == vpcex->PgobTracking())
            vpcex->EndMouseTracking();
    }
    if (grfact & factEnqueueClick)
    {
        CMD_MOUSE cmd;

        ClearPb(&cmd, size(cmd));
        cmd.cid = cidClicked;
        cmd.pcmh = this;
        cmd.grfcust = _grfcust;
        cmd.cact = _cactMouse;
        vpcex->EnqueueCmd((PCommand)&cmd);
    }

    // change the representation
    ctg = (_mpgmsgmseEnd[gms].gmsDst == gms) ? ctgNil : kctgAnimation;
    chid = _ChidMouse();
    if (chidNil != chid)
    {
        if (!_FSetRep(chid, fgokMouseSound | fgokKillAnim, ctg, 0, 0, pfStable))
        {
            return fFalse;
        }
        // we're stable if we didn't require an animation or the rep was set
        if (ctgNil == ctg)
            *pfStable = fTrue;
    }
    else
        *pfStable = (ctgNil == ctg);

    return fTrue;
}

/***************************************************************************
    Make the current graphical representation that indicated by the given
    chid value (if not nil).

    If ctg is not nil, only uses ctg representations. Moves the KidspaceGraphicObject by
    (dxp, dyp). Fills *pfSet with whether the representation was
    successfully set.

    CAUTION: this KidspaceGraphicObject may not exist on return. Returns false iff the KidspaceGraphicObject
    doesn't exist on return.
***************************************************************************/
bool KidspaceGraphicObject::_FSetRep(ChildChunkID chid, ulong grfgok, ChunkTagOrType ctg, long dxp, long dyp, bool *pfSet)
{
    AssertThis(0);
    bool fSet = fFalse;
    bool fKillAnim = FPure(grfgok & fgokKillAnim);

    if (chidNil == chid)
        goto LAdjust;

    {
        AnimationHost host{this, {}};
        const auto binding = mm_kidspace_owner_binding(_pgokd);
        const auto status = mm_kidspace_animation_select(&_animation, _resourceCache, binding->type, binding->number,
                                                         chid, ctg, static_cast<MMU32>(grfgok), &host.services, &host);
        host.Rethrow();
        if (status == MM_KIDSPACE_ANIMATION_OBJECT_GONE)
            return fFalse;
        if (status == MM_KIDSPACE_ANIMATION_SELECTED)
        {
            fSet = fTrue;
            fKillAnim = fFalse;
            goto LAdjust;
        }
    }

    {
        struct RepresentationHost
        {
            PKidspaceGraphicObject object;
            std::exception_ptr error;
        } host{this, {}};
        static const MMKidspaceSelectionServices services{
            [](void *context, MMU32 *type, MMU32 *number) -> int {
                auto object = static_cast<RepresentationHost *>(context)->object;
                if (!object->_PgorpCurrent())
                    return 0;
                *type = object->_ckiGorp.ctg;
                *number = object->_ckiGorp.cno;
                return 1;
            },
            [](void *context, MMU32 type, MMU32 number, void **out) -> int {
                auto &host = *static_cast<RepresentationHost *>(context);
                try
                {
                    *out = host.object->_PgorpNew(host.object->_resourceCache, type, number);
                    return *out != nullptr;
                }
                catch (...)
                {
                    host.error = std::current_exception();
                    return -1;
                }
            }};
        const auto chunks = mm_resource_cache_chunks(_resourceCache);
        const auto binding = mm_kidspace_owner_binding(_pgokd);
        MMKidspaceRepresentationChoice choice;
        const auto status = mm_kidspace_rep_select(&chunks, binding->type, binding->number, chid, ctg,
                                                   (grfgok & fgokReset) != 0, &services, &host, &choice);
        if (host.error)
            std::rethrow_exception(host.error);
        if (status == MM_KIDSPACE_SELECT_LOADED)
        {
            auto representation = static_cast<PGraphicalObjectRepresentation>(choice.representation);
            try
            {
                _SetGorp(representation, dxp, dyp);
            }
            catch (...)
            {
                representation->Release();
                throw;
            }
            representation->Release();
            _ckiGorp = {choice.type, choice.number};
            dxp = dyp = 0;
        }
        fSet = status == MM_KIDSPACE_SELECT_LOADED || status == MM_KIDSPACE_SELECT_REUSED;
    }

LAdjust:
    // reposition the KidspaceGraphicObject
    if (dxp != 0 || dyp != 0)
    {
        RC rc;

        GetRc(&rc, cooParent);
        rc.Offset(dxp, dyp);
        SetPos(&rc);
    }

    if (fKillAnim && fSet)
    {
        AnimationHost host{this, {}};
        mm_kidspace_animation_end(&_animation, 1, &host.services, &host);
    }

    if (grfgok & fgokMouseSound)
        _PlayMouseSound(chid);

    if (pvNil != pfSet)
        *pfSet = fSet;

    return fTrue;
}

const MMKidspaceAnimationFrameServices KidspaceGraphicObject::AnimationHost::frames{
    [](void *, void *interpreter) { static_cast<PGraphicsObjectInterpreter>(interpreter)->AddRef(); },
    [](void *context, int defer) {
        auto &host = *static_cast<AnimationHost *>(context);
        return host.Call([&] {
            host.object->_DeferGorp(defer != 0);
            return 1;
        });
    },
    [](void *context, void *interpreter) {
        auto &host = *static_cast<AnimationHost *>(context);
        return host.Call([&] {
            bool paused;
            return static_cast<PGraphicsObjectInterpreter>(interpreter)->FResume(pvNil, &paused) && paused;
        });
    },
    [](void *context) -> int {
        auto &host = *static_cast<AnimationHost *>(context);
        if (host.object != host.world->PgobFromGrid(host.grid))
            return 0;
        AssertPo(host.object, 0);
        return 1;
    },
    [](void *context) {
        auto &host = *static_cast<AnimationHost *>(context);
        return host.Call([&] { return host.object->_FAdjustGms(_mpgmsgmseEnd); });
    },
    [](void *context) -> MMU32 {
        return static_cast<AnimationHost *>(context)->world->PclokNoSlip()->DtimAlarm();
    },
    [](void *context, int noSlip, MMI32 delay) {
        auto &host = *static_cast<AnimationHost *>(context);
        return host.Call([&] {
            auto clock = noSlip ? host.world->PclokNoSlip() : host.world->PclokAnim();
            clock->FSetAlarm(delay, host.object);
            return 1;
        });
    }};

/***************************************************************************
    Run the next section of the animation script.
***************************************************************************/
bool KidspaceGraphicObject::_FAdvanceFrame(void)
{
    AssertThis(0);

    auto interpreter = _PscegAnimation();
    if (!interpreter)
    {
        Bug("no animation");
        return fTrue;
    }
    AssertPo(interpreter, 0);

    AnimationHost host{this, {}, _pwoks, Grid()};
    const auto result = mm_kidspace_animation_advance(&_animation, &host.services, &host.frames, &host);
    host.Rethrow();
    return result != 0;
}

/***************************************************************************
    Put the kidspace graphic object in the indicated state.

    CAUTION: this KidspaceGraphicObject may not exist on return. Returns false iff the KidspaceGraphicObject
    doesn't exist on return.
***************************************************************************/
bool KidspaceGraphicObject::_FEnterState(long sno)
{
    AssertThis(0);
    AssertIn(sno, 0, kswMax);

    struct GMMPE
    {
        Debug(long gms;) long gmsPar;
    };

#ifdef DEBUG
#define _Gmmpe(gms, gmsPar)                                                                                            \
    {                                                                                                                  \
        gms, gmsPar                                                                                                    \
    }
#else //! DEBUG
#define _Gmmpe(gms, gmsPar)                                                                                            \
    {                                                                                                                  \
        gmsPar                                                                                                         \
    }
#endif //! DEBUG

    // this maps a gms to its parent in the natural traversal tree
    static GMMPE _mpgmsgmmpe[] = {
        _Gmmpe(gmsNil, gmsNil),

        _Gmmpe(kgmsEnterState, gmsNil),
        _Gmmpe(kgmsIdle, kgmsEnterState),
        _Gmmpe(kgmsRollOn, kgmsIdle),
        _Gmmpe(kgmsRollOff, kgmsOn),
        _Gmmpe(kgmsOn, kgmsRollOn),
        // Note: this is the only strange one - we can't go through kgmsDownOff
        // because that would require tracking the mouse. If some other button
        // is currently tracking, we couldn't start tracking and things might
        // break. Thus, we just go through kgmsIdle.
        _Gmmpe(kgmsReleaseOff, kgmsIdle),

        _Gmmpe(kgmsPressOn, kgmsOn),
        _Gmmpe(kgmsReleaseOn, kgmsDownOn),
        _Gmmpe(kgmsDownOn, kgmsPressOn),
        _Gmmpe(kgmsDragOff, kgmsDownOn),
        _Gmmpe(kgmsDragOn, kgmsDownOff),
        _Gmmpe(kgmsDownOff, kgmsDragOff),
        _Gmmpe(kgmsWait, kgmsReleaseOn),
    };

    long rggms[kgmsLim];
    long igms;
    long gms, gmsPrev;
    bool fStable;

    for (gms = _gmsCur, igms = 0; gmsNil != gms;)
    {
        rggms[igms++] = gms;
        Assert(gms == _mpgmsgmmpe[gms].gms, "bad _mpgmsgmmpe");
        gms = _mpgmsgmmpe[gms].gmsPar;
    }

    // defer rep changes
    _DeferGorp(fTrue);

    // change the state number
    _sno = (short)sno;

    // put it in gmsNil
    if (!_FSetGmsCore(gmsNil, factNil, &fStable))
        return fFalse;

    for (gmsPrev = gmsNil; igms-- > 0; gmsPrev = gms)
    {
        gms = rggms[igms];
        if (gmsPrev != _gmsCur)
            continue;

        if (!_FSetGmsCore(gms, factNil, &fStable))
            return fFalse;

        AssertThis(0);
    }

    if (!fStable && !_FAdjustGms(_mpgmsgmseEnd))
        return fFalse;

    _DeferGorp(fFalse);

    return fTrue;
}

/***************************************************************************
    See if the given point is in this KidspaceGraphicObject.
***************************************************************************/
bool KidspaceGraphicObject::FPtIn(long xp, long yp)
{
    AssertThis(0);
    RC rc;

    if (pvNil == _PgorpCurrent() || _fNoHit || khidToolTip == Hid())
        return fFalse;

    GetRc(&rc, cooLocal);
    if (!rc.FPtIn(xp, yp))
        return fFalse;

    if (_fRect)
        return fTrue;

    return _PgorpCurrent()->FPtIn(xp, yp);
}

/***************************************************************************
    See if the given point is in the rectangular bounds of this KidspaceGraphicObject (ie,
    whether there's any chance the point is in a child of this KidspaceGraphicObject).
***************************************************************************/
bool KidspaceGraphicObject::FPtInBounds(long xp, long yp)
{
    AssertThis(0);
    RC rc;

    if (_fNoHitKids || khidToolTip == Hid())
        return fFalse;

    GetRc(&rc, cooLocal);
    return rc.FPtIn(xp, yp);
}

/***************************************************************************
    Draw the kidspace object.
***************************************************************************/
void KidspaceGraphicObject::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    AssertThis(0);
    AssertPo(pgnv, 0);
    AssertVarMem(prcClip);
    RC rc;

    if (pvNil != _PgorpCurrent())
    {
        GetRc(&rc, cooLocal);
        if (rc.FIntersect(prcClip))
            _PgorpCurrent()->Draw(pgnv, prcClip);
    }
}

/***************************************************************************
    Respond to an alarm. If the clock is the animation clock or noslip clock
    we advance the animation. Otherwise we run an associated script.
    CAUTION: this KidspaceGraphicObject may not exist on return.
***************************************************************************/
bool KidspaceGraphicObject::FCmdAlarm(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    ChildChunkID chid;
    long hid = pcmd->rglw[0];

    if (_pwoks->PclokAnim()->Hid() == hid || _pwoks->PclokNoSlip()->Hid() == hid)
    {
        if (_PscegAnimation())
            _FAdvanceFrame();
        else
            Bug("Alarm sounding without an animation");
    }
    else
    {
        chid = pcmd->rglw[2];
        if (chidNil == chid || 0 == chid)
            chid = ChidFromSnoDchid(_sno, kchidAlarm);
        FRunScript(chid, &pcmd->rglw[0], 3);
    }

    return fTrue;
}

/***************************************************************************
    For command filtering.
    CAUTION: this KidspaceGraphicObject may not exist on return.
***************************************************************************/
bool KidspaceGraphicObject::FCmdAll(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    CMFLT cmflt;
    bool fFiltered;

    if (pvNil == _pglcmflt)
        return fFalse;

    if (pvNil != pcmd->pcmh)
    {
        if (_FFindCmflt(pcmd->cid, pcmd->pcmh->Hid(), &cmflt) && _FFilterCmd(pcmd, cmflt.chidScript, &fFiltered))
        {
            return fFiltered;
        }

        if (_FFindCmflt(cidNil, pcmd->pcmh->Hid(), &cmflt) && _FFilterCmd(pcmd, cmflt.chidScript, &fFiltered))
        {
            return fFiltered;
        }
    }

    if (_FFindCmflt(pcmd->cid, hidNil, &cmflt) && _FFilterCmd(pcmd, cmflt.chidScript, &fFiltered))
    {
        return fFiltered;
    }

    return fFalse;
}

/***************************************************************************
    Determine if the command should be filtered out by calling the indicated
    script and checking its return value. This returns true iff the command
    is filtered out or the KidspaceGraphicObject goes away, in which case *pfFilter is set
    to whether the command was filtered.
***************************************************************************/
bool KidspaceGraphicObject::_FFilterCmd(PCommand pcmd, ChildChunkID chidScript, bool *pfFilter)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    AssertVarMem(pfFilter);
    LegacyLong rglw[6];
    LegacyLong lw;
    bool fGokExists;
    tribool tRet;

    rglw[0] = (pvNil == pcmd->pcmh) ? hidNil : pcmd->pcmh->Hid();
    rglw[1] = pcmd->cid;
    rglw[2] = pcmd->rglw[0];
    rglw[3] = pcmd->rglw[1];
    rglw[4] = pcmd->rglw[2];
    rglw[5] = pcmd->rglw[3];
    fGokExists = FRunScript(chidScript, rglw, 6, &lw, &tRet);
    *pfFilter = FPure(lw) && tRet == tYes;

    return !fGokExists || *pfFilter;
}

/***************************************************************************
    Filter on a command id and/or a handler id. Either cid or hid may be
    nil. To turn off filtering for a (cid, hid), use chidNil for chidScript.
    If both cid and hid are nil, chidScript should be nil. If the cid, hid
    and chidScript are all nil, we turn off all filtering.
***************************************************************************/
bool KidspaceGraphicObject::FFilterCidHid(long cid, long hid, ChildChunkID chidScript)
{
    AssertThis(0);
    CMFLT cmflt;
    long icmflt;
    ChildChunkIdentification kid;

    if (chidNil == chidScript ||
        !_FindDescriptorChild(chidScript, kctgScript, &kid))
    {
        // turn off filtering
        if (chidNil != chidScript)
            Warn("script doesn't exist (for filtering)");

        if (cidNil != cid || hidNil != hid)
        {
            if (!_FFindCmflt(cid, hid, pvNil, &icmflt))
                return fTrue;
            _pglcmflt->Delete(icmflt);
            if (0 < _pglcmflt->IvMac())
                return fTrue;
        }

        // release the filters and remove ourself from the command handler list
        ReleasePpo(&_pglcmflt);
        vpcex->RemoveCmh(this, kcmhlGok);
        return fTrue;
    }

    if (cidNil == cid && hidNil == hid)
    {
        Bug("can't filter on (cidNil, hidNil)!");
        return fFalse;
    }

    if (_FFindCmflt(cid, hid, &cmflt, &icmflt))
    {
        cmflt.chidScript = chidScript;
        _pglcmflt->Put(icmflt, &cmflt);
        return fTrue;
    }

    if (pvNil == _pglcmflt && pvNil == (_pglcmflt = DynamicArray::PglNew(size(CMFLT))))
        return fFalse;

    cmflt.cid = cid;
    cmflt.hid = hid;
    cmflt.chidScript = chidScript;
    if (!_pglcmflt->FInsert(icmflt, &cmflt))
        return fFalse;

    vpcex->RemoveCmh(this, kcmhlGok);
    return vpcex->FAddCmh(this, kcmhlGok, kgrfcmmAll);
}

/***************************************************************************
    Look for the given (cid, hid) pair in the filtering map.
***************************************************************************/
bool KidspaceGraphicObject::_FFindCmflt(long cid, long hid, CMFLT *pcmflt, long *picmflt)
{
    AssertThis(0);
    Assert(cid != cidNil || hid != hidNil, "cid and hid are both nil!");
    AssertNilOrVarMem(pcmflt);
    AssertNilOrVarMem(picmflt);
    long ivMin, ivLim, iv;
    CMFLT cmflt;

    ivMin = 0;
    if (pvNil != _pglcmflt)
    {
        for (ivLim = _pglcmflt->IvMac(); ivMin < ivLim;)
        {
            iv = (ivMin + ivLim) / 2;
            _pglcmflt->Get(iv, &cmflt);
            if (cmflt.cid < cid)
                ivMin = iv + 1;
            else if (cmflt.cid > cid)
                ivLim = iv;
            else if (cmflt.hid < hid)
                ivMin = iv + 1;
            else if (cmflt.hid > hid)
                ivLim = iv;
            else
            {
                if (pvNil != pcmflt)
                    *pcmflt = cmflt;
                if (pvNil != picmflt)
                    *picmflt = iv;
                return fTrue;
            }
        }
    }

    TrashVar(pcmflt);
    if (pvNil != picmflt)
        *picmflt = ivMin;
    return fFalse;
}

/***************************************************************************
    This handles cidMouseMove and cidRollOff.
***************************************************************************/
bool KidspaceGraphicObject::FCmdMouseMove(PCMD_MOUSE pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    pcmd->grfcust = _pwoks->GrfcustAdjust(pcmd->grfcust);
    if (pcmd->cid == cidRollOff)
        _FAdjustGms(_mpgmsgmseRollOff);
    else
    {
        Assert(cidMouseMove == pcmd->cid, "unknown command");
        MMKidspaceCursor cume;
        bool fCanClick = FindKidspaceCursor(_pgokd, pcmd->grfcust, _sno, &cume);

        if (!_FAdjustGms(fCanClick ? _mpgmsgmseMove : _mpgmsgmseRollOff))
            return fTrue;
        SetCursor(pcmd->grfcust);
    }

    return fTrue;
}

/***************************************************************************
    Set the cursor for this KidspaceGraphicObject and the given cursor state.
***************************************************************************/
void KidspaceGraphicObject::SetCursor(ulong grfcust)
{
    AssertThis(0);
    PKidspaceGraphicObject pgok;
    PGraphicsObject pgob;
    MMKidspaceCursor cume;

    for (pgok = this; !FindKidspaceCursor(pgok->_pgokd, grfcust, _sno, &cume) || cume.cnoCurs == cnoNil;
         grfcust |= fcustChildGok)
    {
        for (pgob = pgok;;)
        {
            pgob = pgob->PgobPar();
            if (pvNil == pgob)
            {
                vpappb->SetCurs(pvNil);
                return;
            }
            if (pgob->FIs(kclsKidspaceGraphicObject))
            {
                pgok = (PKidspaceGraphicObject)pgob;
                break;
            }
        }
    }
    vpappb->SetCursCno(pgok->_prca, cume.cnoCurs);
}

/***************************************************************************
    Do mouse tracking.
***************************************************************************/
bool KidspaceGraphicObject::FCmdTrackMouse(PCMD_MOUSE pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    pcmd->grfcust = _pwoks->GrfcustAdjust(pcmd->grfcust);
    if (pcmd->cid == cidMouseDown)
    {
        // first response to mouse down
        MMKidspaceCursor cume;

        if (!FindKidspaceCursor(_pgokd, pcmd->grfcust, _sno, &cume))
            return fTrue;

        _grfcust = pcmd->grfcust;
        _cactMouse = (short)pcmd->cact;
        if (!_FAdjustGms(_mpgmsgmseMouseDown))
            return fTrue;
        SetCursor(pcmd->grfcust);
    }
    else
    {
        Assert(pcmd->cid == cidTrackMouse, 0);
        bool fIn;
        GMSE *pmpgmsgmse;

        fIn = FPtIn(pcmd->xp, pcmd->yp);
        if (pcmd->grfcust & fcustMouse)
        {
            // mouse is down
            pmpgmsgmse = fIn ? _mpgmsgmseDownOn : _mpgmsgmseDownOff;
        }
        else
        {
            // mouse is up
            pmpgmsgmse = fIn ? _mpgmsgmseUpOn : _mpgmsgmseUpOff;
        }
        if (!_FAdjustGms(pmpgmsgmse))
            return fTrue;
    }

    return fTrue;
}

/***************************************************************************
    Put up a tool tip if this KidspaceGraphicObject has one. Return true if tool tips are
    still active.
***************************************************************************/
bool KidspaceGraphicObject::FEnsureToolTip(PGraphicsObject *ppgobCurTip, long xpMouse, long ypMouse)
{
    AssertThis(0);
    AssertVarMem(ppgobCurTip);
    AssertNilOrPo(*ppgobCurTip, 0);
    ChunkNumber cno;
    Topic htop;
    PKidspaceGraphicObject pgokSrc;

    ReleasePpo(ppgobCurTip);
    if (_hidToolTipSrc == Hid())
        pgokSrc = this;
    else
    {
        if (pvNil == (pgokSrc = (PKidspaceGraphicObject)_pwoks->PgobFromHid(_hidToolTipSrc)) || !pgokSrc->FIs(kclsKidspaceGraphicObject))
        {
            // abort tool tip mode
            return fFalse;
        }
    }

    if (cnoNil == (cno = pgokSrc->_CnoToolTip()))
    {
        // abort tool tip mode
        return fFalse;
    }

    if (kcnoToolTipNoAffect == cno)
    {
        // return true to stay in tool tip mode, but don't put up a tool tip
        return fTrue;
    }

    // put up the tool tip
    htop.cnoBalloon = cnoNil;
    htop.hidThis = khidToolTip;
    htop.hidTarget = Hid();
    htop.cnoScript = cnoNil;
    htop.dxp = 0;
    htop.dyp = 0;
    htop.ckiSnd.ctg = ctgNil;
    htop.ckiSnd.cno = cnoNil;

    *ppgobCurTip = _pwoks->PhbalNew(pvNil, _prca, cno, &htop);

    return fTrue;
}

/***************************************************************************
    Get the cno for the our tool tip (given the current modifier state).
***************************************************************************/
ChunkNumber KidspaceGraphicObject::_CnoToolTip(void)
{
    AssertThis(0);
    MMKidspaceCursor cume;

    if (!FindKidspaceCursor(_pgokd, _pwoks->GrfcustCur(), _sno, &cume))
        return cnoNil;

    return cume.cnoTopic;
}

/***************************************************************************
    Makes the KidspaceGraphicObject get its tool tip from the KidspaceGraphicObject having the given hid.
***************************************************************************/
void KidspaceGraphicObject::SetHidToolTip(long hidSrc)
{
    AssertThis(0);

    _hidToolTipSrc = hidSrc;
}

/***************************************************************************
    Get the state information for the KidspaceGraphicObject (for testing). High 16 bits are
    the state number; next 14 bits are _gmsCur; low 2 bits are set.
***************************************************************************/
long KidspaceGraphicObject::LwState(void)
{
    AssertThis(0);

    return (_sno << 16) | (_gmsCur << 2) & 0x0000FFFF | 0x03;
}

/***************************************************************************
    Get the registration point of the given KidspaceGraphicObject in its parent's coordinates.
***************************************************************************/
void KidspaceGraphicObject::GetPtReg(PT *ppt, long coo)
{
    AssertThis(0);
    AssertVarMem(ppt);
    RC rc;

    if (coo == cooLocal)
        rc.Zero();
    else
        GetRc(&rc, coo);
    MMI32 x, y;
    mm_kidspace_placement_registration(&_placement, rc.xpLeft, rc.ypTop, &x, &y);
    ppt->xp = x;
    ppt->yp = y;
}

/***************************************************************************
    Get the "content" rectangle of this KidspaceGraphicObject. This is primarily for GOKs
    that have a content area, such as help balloons and easels.
***************************************************************************/
void KidspaceGraphicObject::GetRcContent(RC *prc)
{
    AssertThis(0);
    AssertVarMem(prc);

    if (pvNil != _PgorpCurrent())
        _PgorpCurrent()->GetRcContent(prc);
    else
        GetRc(prc, cooLocal);
}

/***************************************************************************
    Set the KidspaceGraphicObject's z plane.
***************************************************************************/
void KidspaceGraphicObject::SetZPlane(long zp)
{
    AssertThis(0);
    PGraphicsObject pgobBefore;

    if (_zp == zp)
        return;

    pgobBefore = _PgobBefore(PgobPar(), zp);
    if (pgobBefore == this || pgobBefore == PgobPrevSib())
    {
        _zp = zp;
        return;
    }
    SendBehind(pgobBefore);
    InvalRc(pvNil);
    _zp = zp;
}

/***************************************************************************
    Set the slipping behavior of the KidspaceGraphicObject.
***************************************************************************/
void KidspaceGraphicObject::SetNoSlip(bool fNoSlip)
{
    AssertThis(0);

    _animation.no_slip = fNoSlip;
}

/***************************************************************************
    If there is an attached script with the given chid value, run it.
    Returns false iff the KidspaceGraphicObject no longer exists on return. *ptSuccess is
    filled with tNo if the script doesn't exist, tMaybe if the script exists
    but there was a failure, tYes if the script exists and running it
    succeeded.
    CAUTION: this KidspaceGraphicObject may not exist on return.
***************************************************************************/
bool KidspaceGraphicObject::FRunScript(ChildChunkID chid, LegacyLong *prglw, long clw, LegacyLong *plwReturn, tribool *ptSuccess)
{
    AssertThis(0);
    AssertNilOrVarMem(plwReturn);
    ChildChunkIdentification kid;

    if (!_FindDescriptorChild(chid, kctgScript, &kid))
    {
        if (pvNil != ptSuccess)
            *ptSuccess = tNo;
        return fTrue;
    }

    return FRunScriptCno(kid.cki.cno, prglw, clw, plwReturn, ptSuccess);
}

/***************************************************************************
    If there is a script with the given cno, run it. Returns false iff
    the KidspaceGraphicObject no longer exists on return. *ptSuccess is filled with tNo
    if the script doesn't exist, tMaybe if the script exists but there
    was a failure, tYes if the script exists and running it succeeded.
    CAUTION: this KidspaceGraphicObject may not exist on return.
***************************************************************************/
bool KidspaceGraphicObject::FRunScriptCno(ChunkNumber cno, LegacyLong *prglw, long clw, LegacyLong *plwReturn, tribool *ptSuccess)
{
    AssertThis(0);
    AssertNilOrVarMem(plwReturn);
    PScript pscpt;
    int fError;
    bool fExists;
    tribool tRet;

    fExists = fTrue;
    pscpt = ScriptInterpreter::FetchScript({_resourceCache, nullptr}, kctgScript, cno, &fError);
    if (pvNil != pscpt)
    {
        Assert(pscpt, "nil script");
        long grid = Grid();
        PWorldOfKidspace pwoks = _pwoks;
        PGraphicsObjectInterpreter psceg = _pwoks->PscegNew(_prca, this);

        // be careful not to use KidspaceGraphicObject variables here in case the KidspaceGraphicObject is
        // freed while the script is running.
        if (pvNil != psceg && psceg->FRunScript(pscpt, prglw, clw, plwReturn))
            tRet = tYes;
        else
            tRet = tMaybe;
        ReleasePpo(&psceg);
        ScriptInterpreter::ReleaseScript(&pscpt);

        // see if this KidspaceGraphicObject still exists
        fExists = (this == pwoks->PgobFromGrid(grid));
    }
    else
        tRet = fError ? tMaybe : tNo;

    if (pvNil != ptSuccess)
        *ptSuccess = tRet;
    return fExists;
}

/***************************************************************************
    Change the current state of the KidspaceGraphicObject to the given state number.
    CAUTION: this KidspaceGraphicObject may not exist on return.
***************************************************************************/
bool KidspaceGraphicObject::FChangeState(long sno)
{
    AssertThis(0);
    AssertIn(sno, 0, kswMax);
    return _FEnterState(sno);
}

/***************************************************************************
    Set the representation to the given chid (if it's not nil).

    Moves the KidspaceGraphicObject by dxp, dyp and sets its wait time for animation script
    wake up to dtim (unless it's zero).
    CAUTION: this KidspaceGraphicObject may not exist on return. Returns false iff the KidspaceGraphicObject
    doesn't exist on return.
***************************************************************************/
bool KidspaceGraphicObject::FSetRep(ChildChunkID chid, ulong grfgok, ChunkTagOrType ctg, long dxp, long dyp, ulong dtim)
{
    AssertThis(0);

    mm_kidspace_animation_delay(&_animation, static_cast<MMU32>(dtim));
    if (grfgok & fgokKillAnim)
    {
        if (!_FAdjustGms(_mpgmsgmseEnd))
            return fTrue;
    }
    return _FSetRep(chid, grfgok, ctg, dxp, dyp);
}

/***************************************************************************
    The KidspaceGraphicObject has been hit with the mouse, do the associated action.
    CAUTION: this KidspaceGraphicObject may not exist on return.
***************************************************************************/
bool KidspaceGraphicObject::FCmdClicked(PCMD_MOUSE pcmd)
{
    AssertThis(0);
    PKidspaceGraphicObject pgok;
    PGraphicsObject pgob;
    LegacyLong rglw[3];
    LegacyLong lw;
    tribool tRet;
    MMKidspaceCursor cume;
    long hid = Hid();
    long grid = Grid();

    _DeferSnd(fTrue);
    if (kgmsWait == _gmsCur)
    {
        if (!_FSetGms(kgmsOn, factNil))
            return fTrue;
    }

    for (pgok = this;;)
    {
        if (FindKidspaceCursor(pgok->_pgokd, pcmd->grfcust, _sno, &cume))
            break;
        pgob = pgok->PgobPar();
        if (pvNil == pgob || !pgob->FIs(kclsKidspaceGraphicObject))
        {
            _DeferSnd(fFalse);
            return fTrue;
        }
        pgok = (PKidspaceGraphicObject)pgob;
    }

    // do the action associated with a mouse click
    rglw[0] = pcmd->grfcust;
    rglw[1] = hid;
    rglw[2] = pcmd->cact;

    if (!pgok->FRunScript(cume.chidScript, rglw, 3, &lw, &tRet))
        return fTrue;
    if (cidNil != cume.cidDefault && (tYes != tRet || lw != 0))
    {
        // do the default action
        vpcex->EnqueueCid(cume.cidDefault, pvNil, pvNil, pgok->Hid(), hid);
    }

    // undefer sound - be careful because this KidspaceGraphicObject may have gone away
    if (this == pgok || (this == pgok->_pwoks->PgobFromGrid(grid)))
        _DeferSnd(fFalse);

    return fTrue;
}

/***************************************************************************
    Make the current graphical representation that indicated by the given
    chid value. If we're already in that representation, don't do anything,
    ie, don't restart an animation.
    CAUTION: this KidspaceGraphicObject may not exist on return. Returns false iff the KidspaceGraphicObject
    doesn't exist on return.
***************************************************************************/
PGraphicalObjectRepresentation KidspaceGraphicObject::_PgorpNew(MMResourceCache *cache, ChunkTagOrType ctg,
                                                                ChunkNumber cno)
{
    AssertThis(0);
    switch (ctg)
    {
    case kctgMbmp:
    case kctgMask:
        return GraphicalObjectRepresentationBitmap::PgorbNew(this, cache, ctg, cno);
    case kctgFill:
        return GraphicalObjectRepresentationFill::PgorfNew(this, cache, ctg, cno);
    case kctgTile:
        return GraphicalObjectRepresentationTiled::PgortNew(this, cache, ctg, cno);
    case kctgVideo:
        return GraphicalObjectRepresentationVideo::PgorvNew(this, cache, ctg, cno);
    default:
        return pvNil;
    }
}

/***************************************************************************
    Set the current graphical representation to this one.
***************************************************************************/
void KidspaceGraphicObject::_SetGorp(PGraphicalObjectRepresentation pgorp, long dxp, long dyp)
{
    AssertThis(0);
    AssertNilOrPo(pgorp, 0);

    KidspacePlacementHost host{this, {}};
    mm_kidspace_placement_set(&_placement, pgorp, static_cast<MMI32>(dxp), static_cast<MMI32>(dyp), &host.services, &host);
    host.Rethrow();
}

/***************************************************************************
    Defer or finish defering marking and positioning the gorp.
***************************************************************************/
void KidspaceGraphicObject::_DeferGorp(bool fDefer)
{
    AssertThis(0);

    const auto update = mm_kidspace_placement_defer(&_placement, fDefer);
    if (update == MM_KIDSPACE_PLACEMENT_REFRESH)
        _SetGorp(_PgorpCurrent(), 0, 0);
    else if (update == MM_KIDSPACE_PLACEMENT_UNBALANCED)
        Bug("_DeferGorp called without an active deferral");

    _DeferSnd(fDefer);
}

/***************************************************************************
    Start playing the current representation.
***************************************************************************/
bool KidspaceGraphicObject::FPlay(void)
{
    AssertThis(0);

    return pvNil != _PgorpCurrent() && _PgorpCurrent()->FPlay();
}

/***************************************************************************
    Return whether the current representation is being played.
***************************************************************************/
bool KidspaceGraphicObject::FPlaying(void)
{
    AssertThis(0);

    return pvNil != _PgorpCurrent() && _PgorpCurrent()->FPlaying();
}

/***************************************************************************
    Stop playing the current representation.
***************************************************************************/
void KidspaceGraphicObject::Stop(void)
{
    AssertThis(0);

    if (pvNil != _PgorpCurrent())
        _PgorpCurrent()->Stop();
}

/***************************************************************************
    Goto the given frame of the current representation.
***************************************************************************/
void KidspaceGraphicObject::GotoNfr(long nfr)
{
    AssertThis(0);

    if (pvNil != _PgorpCurrent())
    {
        long nfrOld = _PgorpCurrent()->NfrCur();
        _PgorpCurrent()->GotoNfr(nfr);
        if (nfrOld != _PgorpCurrent()->NfrCur())
            InvalRc(pvNil, kginMark);
    }
}

/***************************************************************************
    Return the number of frames in the current representation.
***************************************************************************/
long KidspaceGraphicObject::NfrMac(void)
{
    AssertThis(0);

    return pvNil == _PgorpCurrent() ? 0 : _PgorpCurrent()->NfrMac();
}

/***************************************************************************
    Return the current frame number of the current representation.
***************************************************************************/
long KidspaceGraphicObject::NfrCur(void)
{
    AssertThis(0);

    return pvNil == _PgorpCurrent() ? 0 : _PgorpCurrent()->NfrCur();
}

/***************************************************************************
    Play a sound and attach the sound to this KidspaceGraphicObject so that when the KidspaceGraphicObject
    goes away, the sound will be killed.
***************************************************************************/
long KidspaceGraphicObject::SiiPlaySound(ChunkTagOrType ctg, ChunkNumber cno, long sqn, long vlm, long cactPlay, ulong dtsStart, long spr, long scl)
{
    AssertThis(0);

    if (pvNil == vpsndm)
        return siiNil;

    if (siiNil != _siiSound)
        vpsndm->Stop(_siiSound);

    if (cnoNil != cno)
    {
        return siiNil; // hack to disable tooltips
        _siiSound = vpsndm->SiiPlay(_prca->Resources(), ctg, cno, sqn, vlm, cactPlay, dtsStart, spr, scl);
    }
    else
        _siiSound = siiNil;

    return _siiSound;
}

/***************************************************************************
    Defer or stop defering mouse sounds.
***************************************************************************/
void KidspaceGraphicObject::_DeferSnd(bool fDefer)
{
    AssertThis(0);

    if (fDefer)
        _cactDeferSnd++;
    else if (_cactDeferSnd > 0)
    {
        --_cactDeferSnd;
        if (_cactDeferSnd == 0 && _fMouseSndDirty)
            SiiPlayMouseSound(_ckiMouseSnd.ctg, _ckiMouseSnd.cno);
    }
    else
        Bug("_cactDeferSnd is bad");
}

/***************************************************************************
    Play a sound and attach the sound to this KidspaceGraphicObject as the mouse tracking
    sound, so that when the KidspaceGraphicObject goes away and the mouse state changes,
    the sound will be killed.
***************************************************************************/
long KidspaceGraphicObject::SiiPlayMouseSound(ChunkTagOrType ctg, ChunkNumber cno)
{
    AssertThis(0);

    _fMouseSndDirty = fFalse;
    if (pvNil == vpsndm)
        return siiNil;

    if (siiNil != _siiMouse)
        vpsndm->Stop(_siiMouse);

    if (cnoNil != cno) {
        return siiNil; // hack to disable mouse sounds
        _siiMouse = vpsndm->SiiPlay(_prca->Resources(), ctg, cno);
    } else
        _siiMouse = siiNil;

    return _siiMouse;
}

/***************************************************************************
    Play a sound with the given chid as the current mouse tracking sound.
***************************************************************************/
void KidspaceGraphicObject::_PlayMouseSound(ChildChunkID chid)
{
    AssertThis(0);
    ChildChunkIdentification kid;

    if (pvNil == vpsndm)
        return;

    if (!_FindDescriptorChild(chid, kctgWave, &kid) && !_FindDescriptorChild(chid, kctgMidi, &kid))
    {
        return;
    }

    if (_cactDeferSnd > 0)
    {
        _ckiMouseSnd = kid.cki;
        _fMouseSndDirty = fTrue;
    }
    else
        SiiPlayMouseSound(kid.cki.ctg, kid.cki.cno);
}

/***************************************************************************
    Our kidworld is being suspended. Make sure no AVIs or other things
    are running.
***************************************************************************/
void KidspaceGraphicObject::Suspend(void)
{
    AssertThis(0);

    if (pvNil != _PgorpCurrent())
        _PgorpCurrent()->Suspend();
}

/***************************************************************************
    Our kidworld is being resumed. Undo anything we did in Suspend.
***************************************************************************/
void KidspaceGraphicObject::Resume(void)
{
    AssertThis(0);

    if (pvNil != _PgorpCurrent())
        _PgorpCurrent()->Resume();
}

/***************************************************************************
    The streaming property is being set or reset. If streaming is set, the
    rep should get flushed when we're done with it.
***************************************************************************/
void KidspaceGraphicObject::Stream(bool fStream)
{
    AssertThis(0);

    KidspacePlacementHost host{this, {}};
    mm_kidspace_placement_stream(&_placement, fStream, &host.services, &host);
    host.Rethrow();
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of a KidspaceGraphicObject.
***************************************************************************/
void KidspaceGraphicObject::AssertValid(LegacyUlong grf)
{
    KidspaceGraphicObject_PAR::AssertValid(0);
    AssertPo(_pwoks, 0);
    AssertNilOrPo(_PscegAnimation(), 0);
    AssertVarMem(_resourceCache);
    AssertPo(_prca, 0);
    AssertNilOrPo(_PgorpCurrent(), 0);
    AssertNilOrPo(_pglcmflt, 0);
    AssertIn(_gmsCur, gmsNil, kgmsLim);
    if (FIn(_gmsCur, kgmsMinTrack, kgmsLimTrack))
    {
        Assert(vpcex->PgobTracking() == this || vpappb->CactModal() > 0, "should be tracking the mouse");
    }
    else
    {
        Assert(vpcex->PgobTracking() != this, "shouldn't be tracking the mouse");
    }
}

/***************************************************************************
    Mark memory for the KidspaceGraphicObject.
***************************************************************************/
void KidspaceGraphicObject::MarkMem(void)
{
    AssertValid(0);
    KidspaceGraphicObject_PAR::MarkMem();
    MarkMemObj(_PscegAnimation());
    MarkMemObj(_prca);
    MarkKidspaceDescriptor(_pgokd);
    mm_resource_cache_mark(_resourceCache);
    MarkMemObj(_PgorpCurrent());
    MarkMemObj(_pglcmflt);
}
#endif // DEBUG

/***************************************************************************
    Stub method for non-frame based representations.
***************************************************************************/
long GraphicalObjectRepresentation::NfrMac(void)
{
    AssertThis(0);
    return 0;
}

/***************************************************************************
    Stub method for non-frame based representations.
***************************************************************************/
long GraphicalObjectRepresentation::NfrCur(void)
{
    AssertThis(0);
    return 0;
}

/***************************************************************************
    Stub method for non-frame based representations.
***************************************************************************/
void GraphicalObjectRepresentation::GotoNfr(long nfr)
{
    AssertThis(0);
}

/***************************************************************************
    Stub method for non-frame based representations.
***************************************************************************/
bool GraphicalObjectRepresentation::FPlaying(void)
{
    AssertThis(0);
    return fFalse;
}

/***************************************************************************
    Stub method for non-frame based representations.
***************************************************************************/
bool GraphicalObjectRepresentation::FPlay(void)
{
    AssertThis(0);
    return fFalse;
}

/***************************************************************************
    Stub method for non-frame based representations.
***************************************************************************/
void GraphicalObjectRepresentation::Stop(void)
{
    AssertThis(0);
}

/***************************************************************************
    Stub method for non-frame based representations.
***************************************************************************/
void GraphicalObjectRepresentation::Suspend(void)
{
    AssertThis(0);
}

/***************************************************************************
    Stub method for non-frame based representations.
***************************************************************************/
void GraphicalObjectRepresentation::Resume(void)
{
    AssertThis(0);
}

/***************************************************************************
    The streaming property is being set or reset. If streaming is set, we
    should flush our stuff from the ResourceCache cache when we're done with it.
***************************************************************************/
void GraphicalObjectRepresentation::Stream(bool fStream)
{
    AssertThis(0);
}

/***************************************************************************
    Static method to create a new fill representation.
***************************************************************************/
PGraphicalObjectRepresentationFill GraphicalObjectRepresentationFill::PgorfNew(PKidspaceGraphicObject pgok, MMResourceCache *cache, ChunkTagOrType ctg, ChunkNumber cno)
{
    AssertPo(pgok, 0);
    AssertVarMem(cache);

    MMKidspaceFill fill;
    PGraphicalObjectRepresentationFill pgorf;

    const auto status = mm_kidspace_fill_load(cache, ctg, cno, &fill);
    if (status == MM_KIDSPACE_REP_UNAVAILABLE)
    {
        Warn("couldn't load indicated fill");
        return pvNil;
    }
    if (status != MM_KIDSPACE_REP_READY)
    {
        Warn("Bad FILL chunk");
        return pvNil;
    }

    if (pvNil == (pgorf = NewObj GraphicalObjectRepresentationFill))
        return pvNil;

    pgorf->_acrFore.SetFromLw(fill.foreground);
    pgorf->_acrBack.SetFromLw(fill.background);
    CopyPb(fill.pattern, pgorf->_apt.rgb, size(fill.pattern));
    pgorf->_rc.Set(fill.rect.left, fill.rect.top, fill.rect.right, fill.rect.bottom);
    pgorf->_dxp = pgorf->_rc.Dxp();
    pgorf->_dyp = pgorf->_rc.Dyp();

    AssertPo(pgorf, 0);
    return pgorf;
}

/***************************************************************************
    Fill the rectangle.
***************************************************************************/
void GraphicalObjectRepresentationFill::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    AssertThis(0);
    AssertPo(pgnv, 0);
    RC rc(0, 0, _dxp, _dyp);

    if (rc.FIntersect(prcClip) && (_acrFore != kacrClear || _acrBack != kacrClear))
    {
        pgnv->FillRcApt(&rc, &_apt, _acrFore, _acrBack);
    }
}

/***************************************************************************
    Return whether the point is in the representation.
***************************************************************************/
bool GraphicalObjectRepresentationFill::FPtIn(long xp, long yp)
{
    AssertThis(0);
    return FIn(xp, 0, _dxp) && FIn(yp, 0, _dyp);
}

/***************************************************************************
    Set the internal state of the GraphicalObjectRepresentationFill to accomodate the given preferred
    size of the content area.
***************************************************************************/
void GraphicalObjectRepresentationFill::SetDxpDyp(long dxpPref, long dypPref)
{
    AssertThis(0);
    AssertIn(dxpPref, 0, kcbMax);
    AssertIn(dypPref, 0, kcbMax);

    if ((_dxp = dxpPref) == 0)
        _dxp = _rc.Dxp();
    if ((_dyp = dypPref) == 0)
        _dyp = _rc.Dyp();
}

/***************************************************************************
    Get the natural rectangle.
***************************************************************************/
void GraphicalObjectRepresentationFill::GetRc(RC *prc)
{
    AssertThis(0);
    AssertVarMem(prc);

    prc->Set(0, 0, _dxp, _dyp);
    prc->CenterOnRc(&_rc);
}

/***************************************************************************
    Get the interior content rectangle.
***************************************************************************/
void GraphicalObjectRepresentationFill::GetRcContent(RC *prc)
{
    AssertThis(0);
    AssertVarMem(prc);

    GetRc(prc);
    prc->OffsetToOrigin();
}

/***************************************************************************
    Create a new masked bitmap representation of a graphical object.
***************************************************************************/
PGraphicalObjectRepresentationBitmap GraphicalObjectRepresentationBitmap::PgorbNew(PKidspaceGraphicObject pgok, MMResourceCache *cache, ChunkTagOrType ctg, ChunkNumber cno)
{
    AssertPo(pgok, 0);
    AssertVarMem(cache);
    PGraphicalObjectRepresentationBitmap pgorb;

    if (pvNil == (pgorb = NewObj GraphicalObjectRepresentationBitmap))
        return pvNil;

    pgorb->_resourceCache = cache;
    mm_resource_cache_retain(cache);
    pgorb->_ctg = ctg;
    pgorb->_cno = cno;
    AssertPo(pgorb, 0);
    return pgorb;
}

/***************************************************************************
    Destructor for a GraphicalObjectRepresentationBitmap.
***************************************************************************/
GraphicalObjectRepresentationBitmap::~GraphicalObjectRepresentationBitmap(void)
{
    if (_fStream && pvNil != _resourceCache && ctgNil != _ctg)
        mm_resource_cache_priority(_resourceCache, crepToss, _ctg, _cno, ReadCachedMaskedBitmap, rscNil);
    if (_resourceCache)
        mm_resource_cache_release(_resourceCache);
}

/***************************************************************************
    Draw the bitmap.
***************************************************************************/
void GraphicalObjectRepresentationBitmap::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    AssertThis(0);
    AssertPo(pgnv, 0);
    AssertVarMem(prcClip);
    PMaskedBitmapMBMP pmbmp;
    RC rc;

    if (kctgMbmp != _ctg)
        return;

    if (pvNil != (pmbmp = FetchMaskedBitmap(_resourceCache, _ctg, _cno)))
    {
        AssertMaskedBitmap(pmbmp);
        GetMaskedBitmapBounds(pmbmp, &rc);
        rc.OffsetToOrigin();
        pgnv->DrawMbmp(pmbmp, &rc);
        ReleaseMaskedBitmap(&pmbmp);
    }
    else
        Warn("Couldn't load kidspace bitmap");
}

/***************************************************************************
    Return whether the point is in the bitmap.
***************************************************************************/
bool GraphicalObjectRepresentationBitmap::FPtIn(long xp, long yp)
{
    AssertThis(0);
    PMaskedBitmapMBMP pmbmp;
    RC rc;
    bool fRet;

    if (pvNil == (pmbmp = FetchMaskedBitmap(_resourceCache, _ctg, _cno)))
    {
        Warn("Couldn't load kidspace bitmap");
        return fTrue;
    }

    AssertMaskedBitmap(pmbmp);
    GetMaskedBitmapBounds(pmbmp, &rc);
    fRet = MaskedBitmapContains(pmbmp, xp + rc.xpLeft, yp + rc.ypTop);
    ReleaseMaskedBitmap(&pmbmp);
    return fRet;
}

/***************************************************************************
    Set the internal state of the GraphicalObjectRepresentationBitmap to accomodate the given preferred
    size of the content area.
***************************************************************************/
void GraphicalObjectRepresentationBitmap::SetDxpDyp(long dxpPref, long dypPref)
{
    AssertThis(0);
    AssertIn(dxpPref, 0, kcbMax);
    AssertIn(dypPref, 0, kcbMax);

    // GraphicalObjectRepresentationBitmap's are not resizeable, so we do nothing
}

/***************************************************************************
    Get the natural rectangle.
***************************************************************************/
void GraphicalObjectRepresentationBitmap::GetRc(RC *prc)
{
    AssertThis(0);
    AssertVarMem(prc);

    PMaskedBitmapMBMP pmbmp;

    if (pvNil != (pmbmp = FetchMaskedBitmap(_resourceCache, _ctg, _cno)))
    {
        AssertMaskedBitmap(pmbmp);
        GetMaskedBitmapBounds(pmbmp, prc);
        ReleaseMaskedBitmap(&pmbmp);
    }
    else
    {
        Warn("Couldn't load kidspace bitmap");
        prc->Zero();
    }
}

/***************************************************************************
    Get the interior content rectangle.
***************************************************************************/
void GraphicalObjectRepresentationBitmap::GetRcContent(RC *prc)
{
    AssertThis(0);
    AssertVarMem(prc);

    GetRc(prc);
    prc->OffsetToOrigin();
}

/***************************************************************************
    The streaming property is being set or reset. If streaming is set, we
    should flush our stuff from the ResourceCache cache when we're done with it.
***************************************************************************/
void GraphicalObjectRepresentationBitmap::Stream(bool fStream)
{
    AssertThis(0);
    _fStream = FPure(fStream);
}

/***************************************************************************
    Create a new tile representation.
***************************************************************************/
PGraphicalObjectRepresentationTiled GraphicalObjectRepresentationTiled::PgortNew(PKidspaceGraphicObject pgok, MMResourceCache *cache, ChunkTagOrType ctg, ChunkNumber cno)
{
    AssertPo(pgok, 0);
    AssertVarMem(cache);

    MMKidspaceTile tile;
    PGraphicalObjectRepresentationTiled pgort;

    const auto status = mm_kidspace_tile_load(cache, ctg, cno, &tile);
    if (status == MM_KIDSPACE_REP_UNAVAILABLE)
    {
        Warn("couldn't load indicated tile chunk");
        return pvNil;
    }

    if (status == MM_KIDSPACE_REP_MISSING_BITMAP)
    {
        Warn("no child MaskedBitmapMBMP of TILE chunk");
        return pvNil;
    }
    if (status != MM_KIDSPACE_REP_READY)
    {
        Warn("Bad TILE chunk");
        return pvNil;
    }

    if (pvNil == (pgort = NewObj GraphicalObjectRepresentationTiled))
        return pvNil;

    mm_kidspace_tile_init(&pgort->_layout, &tile);
    pgort->_resourceCache = cache;
    mm_resource_cache_retain(cache);
    pgort->_ctg = kctgMbmp;
    pgort->_cno = tile.bitmap;

    AssertPo(pgort, 0);
    return pgort;
}

/***************************************************************************
    Destructor for a GraphicalObjectRepresentationTiled.
***************************************************************************/
GraphicalObjectRepresentationTiled::~GraphicalObjectRepresentationTiled(void)
{
    if (_fStream && pvNil != _resourceCache && ctgNil != _ctg)
        mm_resource_cache_priority(_resourceCache, crepToss, _ctg, _cno, ReadCachedMaskedBitmap, rscNil);
    if (_resourceCache)
        mm_resource_cache_release(_resourceCache);
}

/***************************************************************************
    Draw the GraphicalObjectRepresentationTiled.
***************************************************************************/
void GraphicalObjectRepresentationTiled::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    AssertThis(0);
    AssertPo(pgnv, 0);
    AssertVarMem(prcClip);

    auto pmbmp = FetchMaskedBitmap(_resourceCache, _ctg, _cno);
    if (!pmbmp)
    {
        Warn("Couldn't load kidspace bitmap");
        return;
    }

    AssertMaskedBitmap(pmbmp);
    RC rc;
    GetMaskedBitmapBounds(pmbmp, &rc);
    const MMPixelRect bitmap{rc.xpLeft, rc.ypTop, rc.xpRight, rc.ypBottom};
    const MMPixelRect clip{prcClip->xpLeft, prcClip->ypTop, prcClip->xpRight, prcClip->ypBottom};
    struct TileDrawHost
    {
        PGraphicsEnvironment environment;
        PMaskedBitmapMBMP bitmap;
        std::exception_ptr error;
    } host{pgnv, pmbmp, {}};

    mm_kidspace_tile_draw(
        &_layout, &bitmap, &clip,
        [](void *context, const MMPixelRect *cell, const MMPixelRect *destination) -> int {
            auto &host = *static_cast<TileDrawHost *>(context);
            RC clip, target;
            clip.Set(cell->left, cell->top, cell->right, cell->bottom);
            target.Set(destination->left, destination->top, destination->right, destination->bottom);
            try
            {
                host.environment->ClipRc(&clip);
                host.environment->DrawMbmp(host.bitmap, &target);
                return 1;
            }
            catch (...)
            {
                host.error = std::current_exception();
                return 0;
            }
        },
        &host);
    ReleaseMaskedBitmap(&pmbmp);
    if (host.error)
        std::rethrow_exception(host.error);
}

/***************************************************************************
    Do hit testing on a tiled bitmap.
***************************************************************************/
bool GraphicalObjectRepresentationTiled::FPtIn(long xp, long yp)
{
    AssertThis(0);
    PMaskedBitmapMBMP pmbmp;
    RC rc;
    MMI32 sourceX, sourceY;
    const auto x = static_cast<MMI32>(xp), y = static_cast<MMI32>(yp);

    if (xp != x || yp != y || !mm_kidspace_tile_sample(&_layout, x, y, &sourceX, &sourceY))
        return fFalse;

    if (pvNil == (pmbmp = FetchMaskedBitmap(_resourceCache, _ctg, _cno)))
    {
        Warn("Couldn't load kidspace bitmap");
        return fTrue;
    }
    AssertMaskedBitmap(pmbmp);

    GetMaskedBitmapBounds(pmbmp, &rc);
    const bool inside = MaskedBitmapContains(pmbmp, sourceX + rc.xpLeft, sourceY + rc.ypTop);
    ReleaseMaskedBitmap(&pmbmp);
    return inside;
}

/***************************************************************************
    Set the internal state of the GraphicalObjectRepresentationTiled to accomodate the given preferred
    size of the content area.
***************************************************************************/
void GraphicalObjectRepresentationTiled::SetDxpDyp(long dxpPref, long dypPref)
{
    AssertThis(0);
    AssertIn(dxpPref, 0, kcbMax);
    AssertIn(dypPref, 0, kcbMax);

    mm_kidspace_tile_resize(&_layout, static_cast<MMI32>(dxpPref), static_cast<MMI32>(dypPref));
}

/***************************************************************************
    Get the bounding rectangle for the tiled bitmap.
***************************************************************************/
void GraphicalObjectRepresentationTiled::GetRc(RC *prc)
{
    AssertThis(0);
    AssertVarMem(prc);
    MMPixelRect bounds;
    auto pmbmp = FetchMaskedBitmap(_resourceCache, _ctg, _cno);
    if (!pmbmp)
    {
        mm_kidspace_tile_bounds(&_layout, nullptr, &bounds);
        prc->Set(bounds.left, bounds.top, bounds.right, bounds.bottom);
        Warn("Couldn't load kidspace bitmap");
        return;
    }
    AssertMaskedBitmap(pmbmp);
    RC rc;
    GetMaskedBitmapBounds(pmbmp, &rc);
    ReleaseMaskedBitmap(&pmbmp);
    const MMPixelRect bitmap{rc.xpLeft, rc.ypTop, rc.xpRight, rc.ypBottom};
    mm_kidspace_tile_bounds(&_layout, &bitmap, &bounds);
    prc->Set(bounds.left, bounds.top, bounds.right, bounds.bottom);
}

/***************************************************************************
    Get the interior content rectangle.
***************************************************************************/
void GraphicalObjectRepresentationTiled::GetRcContent(RC *prc)
{
    AssertThis(0);
    AssertVarMem(prc);

    MMPixelRect content;
    mm_kidspace_tile_content_bounds(&_layout, &content);
    prc->Set(content.left, content.top, content.right, content.bottom);
}

/***************************************************************************
    The streaming property is being set or reset. If streaming is set, we
    should flush our stuff from the ResourceCache cache when we're done with it.
***************************************************************************/
void GraphicalObjectRepresentationTiled::Stream(bool fStream)
{
    AssertThis(0);
    _fStream = FPure(fStream);
}

/***************************************************************************
    Static method to create a new video representation.
***************************************************************************/
PGraphicalObjectRepresentationVideo GraphicalObjectRepresentationVideo::PgorvNew(PKidspaceGraphicObject pgok, MMResourceCache *cache, ChunkTagOrType ctg, ChunkNumber cno)
{
    AssertPo(pgok, 0);
    AssertVarMem(cache);
    PGraphicalObjectRepresentationVideo pgorv;

    if (pvNil == (pgorv = NewObj GraphicalObjectRepresentationVideo))
        return pvNil;

    if (!pgorv->_FInit(pgok, cache, ctg, cno))
    {
        ReleasePpo(&pgorv);
        return pvNil;
    }

    AssertPo(pgorv, 0);
    return pgorv;
}

namespace
{
struct KidspaceVideoHost
{
    PKidspaceGraphicObject gob;
    String name;
    Filename path;
    std::exception_ptr error;

    explicit KidspaceVideoHost(PKidspaceGraphicObject gob) : gob(gob) {}

    template <class Action> auto Guard(Action action) -> decltype(action())
    {
        try
        {
            return action();
        }
        catch (...)
        {
            error = std::current_exception();
            return {};
        }
    }
};
}

/***************************************************************************
    Initialize the GraphicalObjectRepresentationVideo - load the movie indicated by (cache, ctg, cno).
***************************************************************************/
bool GraphicalObjectRepresentationVideo::_FInit(PKidspaceGraphicObject pgok, MMResourceCache *cache, ChunkTagOrType ctg, ChunkNumber cno)
{
    AssertPo(pgok, 0);
    AssertBaseThis(0);

    KidspaceVideoHost host(pgok);
    const auto filename = host.name.CoreWire();
    const MMKidspaceVideoServices services{
        &host,
        [](void *context) -> int {
            auto &host = *static_cast<KidspaceVideoHost *>(context);
            return host.Guard([&] { return host.gob->Pwoks()->FFindFile(&host.name, &host.path); });
        },
        [](void *context, int windowed) -> void * {
            auto &host = *static_cast<KidspaceVideoHost *>(context);
            return host.Guard([&] { return Video::PgvidNew(&host.path, host.gob, windowed != 0); });
        },
        [](void *context, void *player, MMI32 *width, MMI32 *height) {
            auto &host = *static_cast<KidspaceVideoHost *>(context);
            return host.Guard([&] {
                RC rc;
                static_cast<PVideo>(player)->GetRc(&rc);
                *width = rc.Dxp();
                *height = rc.Dyp();
                return 1;
            });
        },
        [](void *, void *player) {
            auto video = static_cast<PVideo>(player);
            ReleasePpo(&video);
        }};
    MMKidspaceVideo video;
    const auto status = mm_kidspace_video_load(cache, ctg, cno, &filename, &services, &video);
    if (host.error)
        std::rethrow_exception(host.error);
    if (status != MM_KIDSPACE_VIDEO_READY)
    {
        if (status == MM_KIDSPACE_VIDEO_BAD_NAME)
        {
            PushErc(ercStnRead);
            Warn("bad String data");
        }
        Warn("couldn't load indicated video");
        return fFalse;
    }
    _pgvid = static_cast<PVideo>(video.player);
    _dxp = video.width;
    _dyp = video.height;
    _fHwndBased = video.windowed != 0;
    return fTrue;
}

/***************************************************************************
    Destructor for a video representation.
***************************************************************************/
GraphicalObjectRepresentationVideo::~GraphicalObjectRepresentationVideo(void)
{
    ReleasePpo(&_pgvid);
}

/***************************************************************************
    Draw the frame.
***************************************************************************/
void GraphicalObjectRepresentationVideo::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    AssertThis(0);
    AssertPo(pgnv, 0);
    RC rc(0, 0, _dxp, _dyp);

    _pgvid->Draw(pgnv, &rc);
}

/***************************************************************************
    Return whether the point is in the representation.
***************************************************************************/
bool GraphicalObjectRepresentationVideo::FPtIn(long xp, long yp)
{
    AssertThis(0);
    return FIn(xp, 0, _dxp) && FIn(yp, 0, _dyp);
}

/***************************************************************************
    Set the internal state of the GraphicalObjectRepresentationFill to accomodate the given preferred
    size of the content area.
***************************************************************************/
void GraphicalObjectRepresentationVideo::SetDxpDyp(long dxpPref, long dypPref)
{
    AssertThis(0);
    AssertIn(dxpPref, 0, kcbMax);
    AssertIn(dypPref, 0, kcbMax);
    RC rc;

    _pgvid->GetRc(&rc);
    if ((_dxp = dxpPref) == 0)
        _dxp = rc.Dxp();
    if ((_dyp = dypPref) == 0)
        _dyp = rc.Dyp();
}

/***************************************************************************
    Get the natural rectangle.
***************************************************************************/
void GraphicalObjectRepresentationVideo::GetRc(RC *prc)
{
    AssertThis(0);
    AssertVarMem(prc);

    prc->Set(0, 0, _dxp, _dyp);
}

/***************************************************************************
    Get the interior content rectangle.
***************************************************************************/
void GraphicalObjectRepresentationVideo::GetRcContent(RC *prc)
{
    AssertThis(0);
    AssertVarMem(prc);

    prc->Set(0, 0, _dxp, _dyp);
}

/***************************************************************************
    Return the length of the video.
***************************************************************************/
long GraphicalObjectRepresentationVideo::NfrMac(void)
{
    AssertThis(0);
    return _pgvid->NfrMac();
}

/***************************************************************************
    Return the current frame of the video.
***************************************************************************/
long GraphicalObjectRepresentationVideo::NfrCur(void)
{
    AssertThis(0);
    return _pgvid->NfrCur();
}

/***************************************************************************
    Goto a particular frame.
***************************************************************************/
void GraphicalObjectRepresentationVideo::GotoNfr(long nfr)
{
    AssertThis(0);
    _pgvid->GotoNfr(nfr);
}

/***************************************************************************
    Return whether the video is playing.
***************************************************************************/
bool GraphicalObjectRepresentationVideo::FPlaying(void)
{
    AssertThis(0);
    return (_cactSuspend > 0 && _fPlayOnResume) || _pgvid->FPlaying();
}

/***************************************************************************
    Play from the current frame to the end.
***************************************************************************/
bool GraphicalObjectRepresentationVideo::FPlay(void)
{
    AssertThis(0);
    RC rc(0, 0, _dxp, _dyp);

    if (_cactSuspend > 0 && _fHwndBased)
        rc.Zero();
    return _pgvid->FPlay(&rc);
}

/***************************************************************************
    Stop playing.
***************************************************************************/
void GraphicalObjectRepresentationVideo::Stop(void)
{
    AssertThis(0);
    _pgvid->Stop();
}

/***************************************************************************
    Suspend the video.
***************************************************************************/
void GraphicalObjectRepresentationVideo::Suspend(void)
{
    AssertThis(0);

    if (0 == _cactSuspend++)
    {
        _fPlayOnResume = FPure(_pgvid->FPlaying());
        _pgvid->Stop();
        if (_fHwndBased)
        {
            RC rc(0, 0, 0, 0);
            _pgvid->SetRcPlay(&rc);
        }
    }
}

/***************************************************************************
    Resume the video.
***************************************************************************/
void GraphicalObjectRepresentationVideo::Resume(void)
{
    AssertThis(0);

    if (0 == --_cactSuspend && _fPlayOnResume)
    {
        FPlay();
        _fPlayOnResume = fFalse;
    }
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of a GraphicalObjectRepresentationVideo.
***************************************************************************/
void GraphicalObjectRepresentationVideo::AssertValid(LegacyUlong grf)
{
    GraphicalObjectRepresentationVideo_PAR::AssertValid(0);
    AssertPo(_pgvid, 0);
}

/***************************************************************************
    Mark memory for the GraphicalObjectRepresentationVideo.
***************************************************************************/
void GraphicalObjectRepresentationVideo::MarkMem(void)
{
    AssertValid(0);
    GraphicalObjectRepresentationVideo_PAR::MarkMem();
    MarkMemObj(_pgvid);
}
#endif // DEBUG

} // end of namespace GraphicalObjectRepresentation
