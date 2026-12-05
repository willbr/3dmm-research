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
#include <memory>
#include "kidframe.h"
#include "document_storage_host.h"
#include "handle_services.h"
#include "mm/kidspace_object.h"
#include "mm/kidspace_routing.h"
#include "mm/pixel_paint.h"
#include "mm/script_kidspace.h"
#include "mm/sound_resource.h"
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
static_assert(unsigned(fgokMouseSound) == MM_KIDSPACE_REP_MOUSE_SOUND &&
                  unsigned(fgokKillAnim) == MM_KIDSPACE_REP_KILL_ANIMATION,
              "Kidspace representation flags must match the engine");
static_assert(MM_KIDSPACE_ALARM_SCRIPT_SLOT == kchidAlarm, "Kidspace alarm slot must match the engine");
static_assert(MM_KIDSPACE_MODIFIER_CHILD == fcustChildGok && cnoNil == 0xffffffffUL && cidNil == 0,
              "Kidspace routing constants must match the engine");
static_assert(MM_KIDSPACE_TOOLTIP_HID == khidToolTip && MM_KIDSPACE_TOOLTIP_SUPPRESS == kcnoToolTipNoAffect,
              "Kidspace tooltip constants must match the engine");
static_assert(MM_PIXEL_LOGICAL_CLEAR == kluAcrClear, "Kidspace transparent fill ink must match the engine");
static_assert(MM_KIDSPACE_TAG_BITMAP == kctgMbmp && ctgNil == 0 && rscNil == 0 &&
                  int(crepToss) == MM_RESOURCE_TOSS_PRIORITY,
              "Kidspace bitmap cache constants must match the engine");
static_assert(MM_KIDSPACE_FILTER_NO_SCRIPT == chidNil && cidNil == 0 && hidNil == 0,
              "Kidspace command filter constants must match the engine");
static_assert(MM_SOUND_WAVE == kctgWave && MM_SOUND_MIDI == kctgMidi &&
                  MM_KIDSPACE_SOUND_NO_CHUNK == cnoNil && siiNil == 0,
              "Kidspace sound constants must match the engine");
static_assert(MM_KIDSPACE_OBJECT_RECTANGLE == gokkRectangle && MM_KIDSPACE_OBJECT_NO_HIT == gokkNoHitThis &&
                  MM_KIDSPACE_OBJECT_NO_CHILD_HIT == gokkNoHitKids && MM_KIDSPACE_OBJECT_NO_SLIP == gokkNoSlip &&
                  MM_KIDSPACE_OBJECT_INITIAL_STATE == ksnoInit,
              "Kidspace object startup constants must match the engine");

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

struct KidspaceGraphicObject::SoundHost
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
            return -1;
        }
    }

    void Rethrow() const
    {
        if (error)
            std::rethrow_exception(error);
    }

    static const MMKidspaceObjectSoundServices services;
};

const MMKidspaceObjectSoundServices KidspaceGraphicObject::SoundHost::services{
    [](void *) -> int { return vpsndm != pvNil; },
    [](void *context, MMI32 instance) {
        return static_cast<SoundHost *>(context)->Call([&] { vpsndm->Stop(instance); });
    },
    [](void *context, MMU32 type, MMU32 number) {
        auto &host = *static_cast<SoundHost *>(context);
        return host.Call([&] { host.object->SiiPlayMouseSound(type, number); });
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

struct KidspaceGraphicObject::StartupHost
{
    PWorldOfKidspace world;
    PResourceCache resources;
    std::exception_ptr error;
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
            return MM_KIDSPACE_OBJECT_HOST_ERROR;
        }
    }

    static const MMKidspaceObjectStartupServices services;
};

const MMKidspaceObjectStartupServices KidspaceGraphicObject::StartupHost::services{
    [](void *context, void *parent, long id, void **out) {
        auto &host = *static_cast<StartupHost *>(context);
        return host.Call([&] {
            GraphicsObjectBlock block(id, static_cast<PGraphicsObject>(parent), fgobNil, kginMark);
            auto object = NewObj KidspaceGraphicObject(&block);
            if (!object)
                return 0;
            host.grid = object->Grid();
            *out = object;
            return 1;
        });
    },
    [](void *context, void *object, MMKidspaceOwner *descriptor) {
        auto &host = *static_cast<StartupHost *>(context);
        return host.Call([&] {
            return static_cast<PKidspaceGraphicObject>(object)->_FInit(host.world, descriptor, host.resources);
        });
    },
    [](void *context, void *object, short state) {
        return static_cast<StartupHost *>(context)->Call(
            [&] { return static_cast<PKidspaceGraphicObject>(object)->_FEnterState(state); });
    },
    [](void *context, void *) {
        auto &host = *static_cast<StartupHost *>(context);
        return host.Call([&] {
            // Startup scripts may remove the object or its parent before throwing.
            for (auto root = GraphicsObject::PgobScreen(); root; root = root->PgobNextSib())
                if (auto object = root->PgobFromGrid(host.grid))
                {
                    object->Release();
                    break;
                }
            return 1;
        });
    }};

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
    StartupHost host{pwoks, prca, {}};
    void *object = nullptr;
    const auto status = mm_kidspace_object_create(pgobPar, hid, pgokd, &host.services, &host, &object);
    if (host.error)
        std::rethrow_exception(host.error);
    if (status == MM_KIDSPACE_OBJECT_BAD_ID)
    {
        Bug("nil handler id");
    }
    else if (status == MM_KIDSPACE_OBJECT_REMOVED)
    {
        Warn("KidspaceGraphicObject immediately destroyed!");
    }
    auto pgok = static_cast<PKidspaceGraphicObject>(object);
    AssertNilOrPo(pgok, 0);
    return pgok;
}

/***************************************************************************
    Constructor for the Kidspace graphic object.
***************************************************************************/
KidspaceGraphicObject::KidspaceGraphicObject(GraphicsObjectBlock *pgcb) : GraphicsObject(pgcb)
{
    const auto allocator = Group::CollectionAllocator();
    AssertDo(mm_kidspace_filters_init(&_commandFilters, &allocator, Debug(1 +) 0), "invalid filter allocator");
    _hidToolTipSrc = Hid();
}

/***************************************************************************
    Destructor for a KidspaceGraphicObject.
***************************************************************************/
KidspaceGraphicObject::~KidspaceGraphicObject(void)
{
    SoundHost host{this, {}};
    mm_kidspace_sound_dispose(&_sounds, &host.services, &host);
    host.Rethrow();

    if (_placement.streaming && _pgokd)
        mm_kidspace_owner_priority(_pgokd, crepToss);
    mm_kidspace_owner_release(_pgokd);
    if (_resourceCache)
        mm_resource_cache_release(_resourceCache);
    ReleasePpo(&_prca);
    mm_kidspace_animation_release(&_animation, &AnimationHost::services, nullptr);
    mm_kidspace_placement_release(&_placement, &KidspacePlacementHost::services, nullptr);
    mm_kidspace_filters_dispose(&_commandFilters);
}

/***************************************************************************
    Initialize this KidspaceGraphicObject given the cno for the gokd.
***************************************************************************/
bool KidspaceGraphicObject::_FInit(PWorldOfKidspace pwoks, ChunkNumber cno, PResourceCache prca)
{
    AssertBaseThis(0);
    AssertPo(pwoks, 0);
    AssertPo(prca, 0);
    const std::unique_ptr<MMKidspaceOwner, decltype(&mm_kidspace_owner_release)> descriptor(
        pwoks->PgokdFetch(kctgGokd, cno, prca), mm_kidspace_owner_release);
    return descriptor && _FInit(pwoks, descriptor.get(), prca);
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
    MMKidspaceObjectBinding binding;
    if (!mm_kidspace_object_bind(pgokd, PgobPar()->Hid(), &binding))
        return fFalse;

    _pwoks = pwoks;
    _pgokd = binding.owner;
    _resourceCache = binding.cache;
    _placement.registration_x = binding.location.xp;
    _placement.registration_y = binding.location.yp;
    _zp = klwMax;
    _fRect = binding.rectangular != 0;
    _fNoHit = binding.no_hit != 0;
    _fNoHitKids = binding.no_child_hit != 0;
    _animation.no_slip = binding.no_slip;

    _prca = prca;
    _prca->AddRef();
    AssertThis(0);
    SetZPlane(binding.location.zp);

    return fTrue;
}

struct KidspaceGraphicObject::MouseHost
{
    PKidspaceGraphicObject object;
    std::exception_ptr error;
    long grid = 0;
    PGraphicsObject *tooltip = nullptr;

    template <class Action> int Call(Action action)
    {
        try
        {
            return action();
        }
        catch (...)
        {
            error = std::current_exception();
            return -1;
        }
    }

    void Rethrow() const
    {
        if (error)
            std::rethrow_exception(error);
    }

    bool Survived(int result) const
    {
        Rethrow();
        return result > 0;
    }

    static PKidspaceGraphicObject Object(void *pointer)
    {
        return static_cast<PKidspaceGraphicObject>(static_cast<PGraphicsObject>(pointer));
    }

    static const MMKidspaceMouseServices services;
    static const MMKidspaceHierarchy hierarchy;
    static const MMKidspaceClickServices clicks;
    static const MMKidspaceTooltipServices tooltips;
};

const MMKidspaceMouseServices KidspaceGraphicObject::MouseHost::services{
    [](void *context, int defer) {
        auto &host = *static_cast<MouseHost *>(context);
        return host.Call([&] {
            host.object->_DeferGorp(defer != 0);
            return 1;
        });
    },
    [](void *context) {
        auto owner = vpcex->PgobTracking();
        if (!owner)
            return MM_KIDSPACE_MOUSE_CAPTURE_FREE;
        return owner == static_cast<MouseHost *>(context)->object ? MM_KIDSPACE_MOUSE_CAPTURE_SELF
                                                                  : MM_KIDSPACE_MOUSE_CAPTURE_OTHER;
    },
    [](void *context, int track) {
        auto &host = *static_cast<MouseHost *>(context);
        return host.Call([&] {
            if (track)
                vpcex->TrackMouse(host.object);
            else
                vpcex->EndMouseTracking();
            return 1;
        });
    },
    [](void *context) {
        auto &host = *static_cast<MouseHost *>(context);
        return host.Call([&] {
            CMD_MOUSE cmd{};
            cmd.cid = cidClicked;
            cmd.pcmh = host.object;
            cmd.grfcust = host.object->_grfcust;
            cmd.cact = host.object->_cactMouse;
            vpcex->EnqueueCmd((PCommand)&cmd);
            return 1;
        });
    },
    [](void *context, MMU32 child, MMU32 type, int *selected) {
        auto &host = *static_cast<MouseHost *>(context);
        return host.Call([&] {
            bool set;
            if (!host.object->_FSetRep(child, fgokMouseSound | fgokKillAnim, type, 0, 0, &set))
                return 0;
            *selected = set;
            return 1;
        });
    },
#ifdef DEBUG
    [](void *context, MMKidspaceMouseEvent event, MMKidspaceMousePhase phase) {
        static const char *const labels[] = {"End", "Move", "RollOff", "MouseDown", "DownOn", "DownOff", "UpOn", "UpOff"};
        static_assert(sizeof(labels) / sizeof(labels[0]) == MM_KIDSPACE_MOUSE_EVENTS, "Kidspace event labels");
        String diagnostic;
        diagnostic.FFormatSz(PszLit("invalid gms change: cur=%d (kgmsCur), table=%s, gob hid=0x%x"),
                             int(phase), labels[event], static_cast<MouseHost *>(context)->object->Hid());
        SZS text;
        diagnostic.GetSzs(text);
        Bug(text);
    }
#else
    nullptr
#endif
};

const MMKidspaceHierarchy KidspaceGraphicObject::MouseHost::hierarchy{
    [](void *, void *object) -> void * { return static_cast<PGraphicsObject>(object)->PgobPar(); },
    [](void *, void *object) -> int { return static_cast<PGraphicsObject>(object)->FIs(kclsKidspaceGraphicObject); },
    [](void *, void *object) { return mm_kidspace_owner_descriptor(Object(object)->_pgokd); }};

const MMKidspaceClickServices KidspaceGraphicObject::MouseHost::clicks{
    [](void *context, int defer) {
        auto &host = *static_cast<MouseHost *>(context);
        return host.Call([&] {
            host.object->_DeferSnd(defer != 0);
            return 1;
        });
    },
    [](void *context) {
        auto &host = *static_cast<MouseHost *>(context);
        return host.Call([&] { return host.object->_FSetGms(MM_KIDSPACE_MOUSE_ON); });
    },
    [](void *context, void *owner, MMU32 script, const MMI32 *arguments, int *succeeded, MMI32 *result) {
        auto &host = *static_cast<MouseHost *>(context);
        return host.Call([&] {
            LegacyLong inputs[3]{arguments[0], arguments[1], arguments[2]}, value;
            tribool status;
            if (!Object(owner)->FRunScript(script, inputs, 3, &value, &status))
                return 0;
            *succeeded = status == tYes;
            if (*succeeded)
                *result = value;
            return 1;
        });
    },
    [](void *context, void *owner, MMI32 command, MMI32 source) {
        auto &host = *static_cast<MouseHost *>(context);
        return host.Call([&] {
            vpcex->EnqueueCid(command, pvNil, pvNil, Object(owner)->Hid(), source);
            return 1;
        });
    },
    [](void *context, void *owner) -> int {
        auto &host = *static_cast<MouseHost *>(context);
        return host.object == Object(owner)->_pwoks->PgobFromGrid(host.grid);
    }};

const MMKidspaceTooltipServices KidspaceGraphicObject::MouseHost::tooltips{
    [](void *context) { ReleasePpo(static_cast<MouseHost *>(context)->tooltip); },
    [](void *, void *origin, MMI32 *target, MMI32 *source) {
        auto object = Object(origin);
        *target = static_cast<MMI32>(object->Hid());
        *source = static_cast<MMI32>(object->_hidToolTipSrc);
    },
    [](void *, void *origin, MMI32 id) -> void * { return Object(origin)->_pwoks->PgobFromHid(id); },
    [](void *, void *source, MMU32 *modifiers, MMU32 *state) {
        auto object = Object(source);
        *modifiers = static_cast<MMU32>(object->_pwoks->GrfcustCur());
        *state = static_cast<MMU32>(object->_mouse.number);
    },
    [](void *context, void *origin, MMU32 number, const MMHelpTopic *overrides) {
        auto &host = *static_cast<MouseHost *>(context);
        return host.Call([&] {
            auto object = Object(origin);
            auto topic = Help::BalloonTopicNative(*overrides);
            *host.tooltip = object->_pwoks->PhbalNew(pvNil, object->_prca, number, &topic);
            return *host.tooltip != nullptr;
        });
    }};

/***************************************************************************
    Adjust the mouse phase in response to input or a completed animation.
***************************************************************************/
bool KidspaceGraphicObject::_FAdjustGms(MMKidspaceMouseEvent event)
{
    AssertThis(0);
    MouseHost host{this, {}};
    return host.Survived(mm_kidspace_mouse_dispatch(&_mouse, event, &host.services, &host));
}

/***************************************************************************
    Set a mouse phase and follow automatic transitions as needed.
***************************************************************************/
bool KidspaceGraphicObject::_FSetGms(MMKidspaceMousePhase phase)
{
    AssertThis(0);
    AssertIn(phase, MM_KIDSPACE_MOUSE_NONE, MM_KIDSPACE_MOUSE_PHASES);
    MouseHost host{this, {}};
    return host.Survived(mm_kidspace_mouse_set(&_mouse, phase, &host.services, &host));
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
    static const MMKidspaceRepresentationServices representations{
        {[](void *context, MMU32 *type, MMU32 *number) -> int {
             const auto &placement = static_cast<AnimationHost *>(context)->object->_placement;
             if (!placement.representation)
                 return 0;
             *type = placement.resource_type;
             *number = placement.resource_number;
             return 1;
         },
         [](void *context, MMU32 type, MMU32 number, void **out) {
             auto &host = *static_cast<AnimationHost *>(context);
             return host.Call([&] {
                 *out = host.object->_PgorpNew(host.object->_resourceCache, type, number);
                 return *out != nullptr;
             });
         }},
        [](void *context, void *representation, MMI32 dx, MMI32 dy) {
            auto &host = *static_cast<AnimationHost *>(context);
            return host.Call([&] {
                host.object->_SetGorp(static_cast<PGraphicalObjectRepresentation>(representation), dx, dy);
                return 1;
            });
        },
        KidspacePlacementHost::services.release,
        [](void *context, MMPixelRect *bounds) {
            auto &host = *static_cast<AnimationHost *>(context);
            return host.Call([&] {
                RC rect;
                host.object->GetRc(&rect, cooParent);
                *bounds = {rect.xpLeft, rect.ypTop, rect.xpRight, rect.ypBottom};
                return 1;
            });
        },
        [](void *context, const MMPixelRect *bounds) {
            auto &host = *static_cast<AnimationHost *>(context);
            return host.Call([&] {
                RC rect(bounds->left, bounds->top, bounds->right, bounds->bottom);
                host.object->SetPos(&rect);
                return 1;
            });
        },
        [](void *context, MMU32 slot) {
            auto &host = *static_cast<AnimationHost *>(context);
            return host.Call([&] {
                host.object->_PlayMouseSound(slot);
                return 1;
            });
        }};
    const MMKidspaceRepresentationRequest request{chid, ctg, static_cast<MMU32>(grfgok),
                                                   static_cast<MMI32>(dxp), static_cast<MMI32>(dyp)};
    const auto binding = _pgokd ? mm_kidspace_owner_binding(_pgokd) : nullptr;
    AnimationHost host{this, {}};
    int selected;
    const auto status = mm_kidspace_rep_change(&_placement, &_animation, _resourceCache, binding, &request,
                                               &host.services, &representations, &host, &selected);
    host.Rethrow();
    if (status > 0 && pfSet)
        *pfSet = selected != 0;
    return status > 0;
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
        return host.Call([&] { return host.object->_FAdjustGms(MM_KIDSPACE_MOUSE_FINISH); });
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

    MouseHost host{this, {}};
    return host.Survived(mm_kidspace_mouse_enter(&_mouse, static_cast<short>(sno), &host.services, &host));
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
    static const MMKidspaceAlarmServices alarms{
        AnimationHost::services.advance,
        [](void *context, MMU32 child, const MMI32 *words) {
            auto &host = *static_cast<AnimationHost *>(context);
            return host.Call([&] {
                LegacyLong arguments[MM_KIDSPACE_ALARM_ARGUMENTS];
                for (int i = 0; i < MM_KIDSPACE_ALARM_ARGUMENTS; ++i)
                    arguments[i] = words[i];
                return host.object->FRunScript(child, arguments, MM_KIDSPACE_ALARM_ARGUMENTS);
            });
        }};
    MMI32 arguments[MM_KIDSPACE_ALARM_ARGUMENTS];
    for (int i = 0; i < MM_KIDSPACE_ALARM_ARGUMENTS; ++i)
        arguments[i] = pcmd->rglw[i];

    AnimationHost host{this, {}};
    const auto result = mm_kidspace_animation_alarm(&_animation, _pwoks->PclokAnim()->Hid(),
                                                    _pwoks->PclokNoSlip()->Hid(), _mouse.number, arguments,
                                                    &alarms, &host);
    host.Rethrow();
    if (result == MM_KIDSPACE_ALARM_NO_ANIMATION)
        Bug("Alarm sounding without an animation");

    return fTrue;
}

struct KidspaceGraphicObject::FilterHost
{
    PKidspaceGraphicObject object;
    PCommand command;
    std::exception_ptr error;

    template <class Action> int Call(Action action)
    {
        try
        {
            return action();
        }
        catch (...)
        {
            error = std::current_exception();
            return -1;
        }
    }

    void Rethrow() const
    {
        if (error)
            std::rethrow_exception(error);
    }

    static const MMKidspaceFilterUpdateServices updates;
    static const MMKidspaceFilterDispatchServices dispatch;
};

const MMKidspaceFilterUpdateServices KidspaceGraphicObject::FilterHost::updates{
    [](void *context, MMU32 script) {
        auto &host = *static_cast<FilterHost *>(context);
        return host.Call([&] {
            ChildChunkIdentification child;
            return host.object->_FindDescriptorChild(script, kctgScript, &child);
        });
    },
    [](void *, MMKidspaceFilterNotice notice) {
        if (notice == MM_KIDSPACE_FILTER_MISSING_SCRIPT)
        {
            Warn("script doesn't exist (for filtering)");
        }
        else
        {
            Bug("can't filter on (cidNil, hidNil)!");
        }
    },
    [](void *context, int active) {
        auto &host = *static_cast<FilterHost *>(context);
        return host.Call([&] {
            vpcex->RemoveCmh(host.object, kcmhlGok);
            return !active || vpcex->FAddCmh(host.object, kcmhlGok, kgrfcmmAll);
        });
    }};

const MMKidspaceFilterDispatchServices KidspaceGraphicObject::FilterHost::dispatch{
    [](void *context, MMKidspaceFilterCommand *out) {
        const auto command = static_cast<FilterHost *>(context)->command;
        out->command = command->cid;
        out->has_handler = command->pcmh != pvNil;
        out->handler = out->has_handler ? command->pcmh->Hid() : hidNil;
        for (int i = 0; i < kclwCmd; ++i)
            out->arguments[i] = command->rglw[i];
    },
    [](void *context, MMU32 script, const MMI32 *words, int *succeeded, MMI32 *result) {
        auto &host = *static_cast<FilterHost *>(context);
        return host.Call([&] {
            LegacyLong arguments[2 + kclwCmd], value;
            for (int i = 0; i < 2 + kclwCmd; ++i)
                arguments[i] = words[i];
            tribool status;
            const bool exists = host.object->FRunScript(script, arguments, 2 + kclwCmd, &value, &status);
            *succeeded = status == tYes;
            if (*succeeded)
                *result = value;
            return exists;
        });
    }};

/***************************************************************************
    Filter a command. The object may disappear while its script runs.
***************************************************************************/
bool KidspaceGraphicObject::FCmdAll(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    FilterHost host{this, pcmd, {}};
    const auto filtered = mm_kidspace_filters_dispatch(&_commandFilters, &host.dispatch, &host);
    host.Rethrow();
    return filtered > 0;
}

/***************************************************************************
    Add, update or remove the filter for a command and handler pair.
***************************************************************************/
bool KidspaceGraphicObject::FFilterCidHid(long cid, long hid, ChildChunkID chidScript)
{
    AssertThis(0);

    FilterHost host{this, nullptr, {}};
    DocumentStorageHost storage(&_commandFilters.storage);
    const auto updated = mm_kidspace_filters_set(&_commandFilters, static_cast<MMI32>(cid), static_cast<MMI32>(hid),
                                                 chidScript, &host.updates, &host);
    storage.Rethrow();
    host.Rethrow();
    return updated > 0;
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
        _FAdjustGms(MM_KIDSPACE_MOUSE_LEAVE);
    else
    {
        Assert(cidMouseMove == pcmd->cid, "unknown command");
        MMKidspaceCursor cume;
        bool fCanClick = FindKidspaceCursor(_pgokd, pcmd->grfcust, _mouse.number, &cume);

        if (!_FAdjustGms(fCanClick ? MM_KIDSPACE_MOUSE_MOVE : MM_KIDSPACE_MOUSE_LEAVE))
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
    MMU32 cursor;
    auto owner = mm_kidspace_route_cursor(&_mouse, static_cast<PGraphicsObject>(this), static_cast<MMU32>(grfcust),
                                          &MouseHost::hierarchy, nullptr, &cursor);
    if (owner)
        vpappb->SetCursCno(MouseHost::Object(owner)->_prca, cursor);
    else
        vpappb->SetCurs(pvNil);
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

        if (!FindKidspaceCursor(_pgokd, pcmd->grfcust, _mouse.number, &cume))
            return fTrue;

        _grfcust = pcmd->grfcust;
        _cactMouse = (short)pcmd->cact;
        if (!_FAdjustGms(MM_KIDSPACE_MOUSE_PRESS))
            return fTrue;
        SetCursor(pcmd->grfcust);
    }
    else
    {
        Assert(pcmd->cid == cidTrackMouse, 0);
        const bool inside = FPtIn(pcmd->xp, pcmd->yp);
        MMKidspaceMouseEvent event;
        if (pcmd->grfcust & fcustMouse)
        {
            // mouse is down
            event = inside ? MM_KIDSPACE_MOUSE_HELD_INSIDE : MM_KIDSPACE_MOUSE_HELD_OUTSIDE;
        }
        else
        {
            // mouse is up
            event = inside ? MM_KIDSPACE_MOUSE_UP_INSIDE : MM_KIDSPACE_MOUSE_UP_OUTSIDE;
        }
        if (!_FAdjustGms(event))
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
    MouseHost host{this, {}};
    host.tooltip = ppgobCurTip;
    return host.Survived(mm_kidspace_route_tooltip(static_cast<PGraphicsObject>(this), &host.hierarchy,
                                                  &host.tooltips, &host));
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
    the state number; the next 14 bits are the mouse phase; the low 2 bits are set.
***************************************************************************/
long KidspaceGraphicObject::LwState(void)
{
    AssertThis(0);

    return LwHighLow(_mouse.number, static_cast<short>((_mouse.phase << 2) | 0x03));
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

    DocumentStorageHost host(nullptr);
    static const MMKidspaceZPlaneServices services{
        [](void *context, void *object, void **sibling) {
            return static_cast<DocumentStorageHost *>(context)->Guard([&] {
                const auto parent = static_cast<PGraphicsObject>(object)->PgobPar();
                AssertPo(parent, 0);
                *sibling = parent->PgobFirstChild();
                return 1;
            });
        },
        [](void *, void *sibling) -> void * { return static_cast<PGraphicsObject>(sibling)->PgobNextSib(); },
        [](void *context, void *sibling, long *plane) {
            return static_cast<DocumentStorageHost *>(context)->Guard([&] {
                const auto gob = static_cast<PGraphicsObject>(sibling);
                if (!gob->FIs(kclsKidspaceGraphicObject))
                    return 0;
                *plane = static_cast<PKidspaceGraphicObject>(gob)->ZPlane();
                return 1;
            });
        },
        [](void *context, void *object, void **sibling) {
            return static_cast<DocumentStorageHost *>(context)->Guard([&] {
                *sibling = static_cast<PGraphicsObject>(object)->PgobPrevSib();
                return 1;
            });
        },
        [](void *context, void *object, void *after) {
            return static_cast<DocumentStorageHost *>(context)->Guard([&] {
                static_cast<PGraphicsObject>(object)->SendBehind(static_cast<PGraphicsObject>(after));
                return 1;
            });
        },
        [](void *context, void *object) {
            return static_cast<DocumentStorageHost *>(context)->Guard([&] {
                static_cast<PGraphicsObject>(object)->InvalRc(pvNil);
                return 1;
            });
        }};
    mm_kidspace_object_set_z_plane(&_zp, zp, static_cast<PGraphicsObject>(this), &services, &host);
    host.Rethrow();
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
        if (!_FAdjustGms(MM_KIDSPACE_MOUSE_FINISH))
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
    AssertVarMem(pcmd);

    const auto id = Hid();
    MouseHost host{this, {}, Grid()};
    mm_kidspace_route_click(&_mouse, static_cast<PGraphicsObject>(this), static_cast<MMU32>(pcmd->grfcust),
                            static_cast<MMI32>(id), static_cast<MMI32>(pcmd->cact), &host.hierarchy, &host.clicks, &host);
    host.Rethrow();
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
    Handle a request for sound attached to this KidspaceGraphicObject.
***************************************************************************/
long KidspaceGraphicObject::SiiPlaySound(ChunkTagOrType, ChunkNumber cno, long, long, long, ulong, long, long)
{
    AssertThis(0);

    SoundHost host{this, {}};
    mm_kidspace_sound_request(&_sounds, 0, cno, &host.services, &host);
    host.Rethrow();
    return siiNil;
}

/***************************************************************************
    Defer or stop deferring mouse sounds.
***************************************************************************/
void KidspaceGraphicObject::_DeferSnd(bool fDefer)
{
    AssertThis(0);

    SoundHost host{this, {}};
    const auto status = mm_kidspace_sound_defer(&_sounds, fDefer, &host.services, &host);
    host.Rethrow();
    if (status == 0)
        Bug("_cactDeferSnd is bad");
}

/***************************************************************************
    Handle a direct request for this object's mouse tracking sound.
***************************************************************************/
long KidspaceGraphicObject::SiiPlayMouseSound(ChunkTagOrType, ChunkNumber cno)
{
    AssertThis(0);

    SoundHost host{this, {}};
    mm_kidspace_sound_request(&_sounds, 1, cno, &host.services, &host);
    host.Rethrow();
    return siiNil;
}

/***************************************************************************
    Resolve the slot for this object's mouse tracking sound.
***************************************************************************/
void KidspaceGraphicObject::_PlayMouseSound(ChildChunkID chid)
{
    AssertThis(0);

    const auto binding = _pgokd ? mm_kidspace_owner_binding(_pgokd) : nullptr;
    SoundHost host{this, {}};
    mm_kidspace_sound_slot(&_sounds, _resourceCache, binding, chid, &host.services, &host);
    host.Rethrow();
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
    AssertIn(_mouse.phase, MM_KIDSPACE_MOUSE_NONE, MM_KIDSPACE_MOUSE_PHASES);
    if (mm_kidspace_mouse_tracks(_mouse.phase))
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
    MarkPv(_commandFilters.storage.buffers[0].data);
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
    mm_kidspace_fill_init(&pgorf->_fill, &fill);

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
    AssertVarMem(prcClip);
    const MMPixelRect clip{prcClip->xpLeft, prcClip->ypTop, prcClip->xpRight, prcClip->ypBottom};
    MMPixelRect bounds;

    if (mm_kidspace_fill_draw_rect(&_fill, &clip, &bounds))
    {
        RC rc(bounds.left, bounds.top, bounds.right, bounds.bottom);
        pgnv->FillRcApt(&rc, &_apt, _acrFore, _acrBack);
    }
}

/***************************************************************************
    Return whether the point is in the representation.
***************************************************************************/
bool GraphicalObjectRepresentationFill::FPtIn(long xp, long yp)
{
    AssertThis(0);
    return mm_kidspace_fill_contains(&_fill, static_cast<MMI32>(xp), static_cast<MMI32>(yp)) != 0;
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

    mm_kidspace_fill_resize(&_fill, static_cast<MMI32>(dxpPref), static_cast<MMI32>(dypPref));
}

/***************************************************************************
    Get the natural rectangle.
***************************************************************************/
void GraphicalObjectRepresentationFill::GetRc(RC *prc)
{
    AssertThis(0);
    AssertVarMem(prc);

    MMPixelRect bounds;
    mm_kidspace_fill_bounds(&_fill, &bounds);
    prc->Set(bounds.left, bounds.top, bounds.right, bounds.bottom);
}

/***************************************************************************
    Get the interior content rectangle.
***************************************************************************/
void GraphicalObjectRepresentationFill::GetRcContent(RC *prc)
{
    AssertThis(0);
    AssertVarMem(prc);

    AssertThis(0);
    AssertVarMem(prc);
    MMPixelRect bounds;
    mm_kidspace_fill_content_bounds(&_fill, &bounds);
    prc->Set(bounds.left, bounds.top, bounds.right, bounds.bottom);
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

    mm_kidspace_bitmap_init(&pgorb->_bitmap, cache, ctg, cno, ReadCachedMaskedBitmap);
    AssertPo(pgorb, 0);
    return pgorb;
}

/***************************************************************************
    Destructor for a GraphicalObjectRepresentationBitmap.
***************************************************************************/
GraphicalObjectRepresentationBitmap::~GraphicalObjectRepresentationBitmap(void)
{
    mm_kidspace_bitmap_dispose(&_bitmap);
}

/***************************************************************************
    Draw the bitmap.
***************************************************************************/
void GraphicalObjectRepresentationBitmap::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    AssertThis(0);
    AssertPo(pgnv, 0);
    AssertVarMem(prcClip);

    struct DrawHost
    {
        PGraphicsEnvironment graphics;
        std::exception_ptr error;
    } host{pgnv, {}};
    const auto status = mm_kidspace_bitmap_draw(
        &_bitmap,
        [](void *context, MMMaskedOwner *bitmap, const MMPixelRect *destination) {
            auto &host = *static_cast<DrawHost *>(context);
            try
            {
                RC rect(destination->left, destination->top, destination->right, destination->bottom);
                host.graphics->DrawMbmp(bitmap, &rect);
            }
            catch (...)
            {
                host.error = std::current_exception();
            }
        },
        &host);
    if (host.error)
        std::rethrow_exception(host.error);
    if (status == MM_KIDSPACE_BITMAP_MISSING)
        Warn("Couldn't load kidspace bitmap");
}

/***************************************************************************
    Return whether the point is in the bitmap.
***************************************************************************/
bool GraphicalObjectRepresentationBitmap::FPtIn(long xp, long yp)
{
    AssertThis(0);
    const auto hit = mm_kidspace_bitmap_hit(&_bitmap, static_cast<MMI32>(xp), static_cast<MMI32>(yp));
    if (hit == MM_KIDSPACE_BITMAP_MISSING)
        Warn("Couldn't load kidspace bitmap");
    return hit != 0;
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

static void GetKidspaceBitmapBounds(const MMKidspaceBitmap &bitmap, bool content, RC *rect)
{
    MMPixelRect bounds;
    if (mm_kidspace_bitmap_bounds(&bitmap, content, &bounds) == MM_KIDSPACE_BITMAP_MISSING)
        Warn("Couldn't load kidspace bitmap");
    rect->Set(bounds.left, bounds.top, bounds.right, bounds.bottom);
}

/***************************************************************************
    Get the natural rectangle.
***************************************************************************/
void GraphicalObjectRepresentationBitmap::GetRc(RC *prc)
{
    AssertThis(0);
    AssertVarMem(prc);
    GetKidspaceBitmapBounds(_bitmap, false, prc);
}

/***************************************************************************
    Get the interior content rectangle.
***************************************************************************/
void GraphicalObjectRepresentationBitmap::GetRcContent(RC *prc)
{
    AssertThis(0);
    AssertVarMem(prc);

    GetKidspaceBitmapBounds(_bitmap, true, prc);
}

/***************************************************************************
    The streaming property is being set or reset. If streaming is set, we
    should flush our stuff from the ResourceCache cache when we're done with it.
***************************************************************************/
void GraphicalObjectRepresentationBitmap::Stream(bool fStream)
{
    AssertThis(0);
    _bitmap.streaming = fStream;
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

    mm_kidspace_tiled_bitmap_init(&pgort->_tile, &tile, cache, ReadCachedMaskedBitmap);

    AssertPo(pgort, 0);
    return pgort;
}

/***************************************************************************
    Destructor for a GraphicalObjectRepresentationTiled.
***************************************************************************/
GraphicalObjectRepresentationTiled::~GraphicalObjectRepresentationTiled(void)
{
    mm_kidspace_bitmap_dispose(&_tile.bitmap);
}

/***************************************************************************
    Draw the GraphicalObjectRepresentationTiled.
***************************************************************************/
void GraphicalObjectRepresentationTiled::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    AssertThis(0);
    AssertPo(pgnv, 0);
    AssertVarMem(prcClip);

    const MMPixelRect clip{prcClip->xpLeft, prcClip->ypTop, prcClip->xpRight, prcClip->ypBottom};
    struct TileDrawHost
    {
        PGraphicsEnvironment environment;
        std::exception_ptr error;
    } host{pgnv, {}};

    const auto status = mm_kidspace_tiled_bitmap_draw(
        &_tile, &clip,
        [](void *context, MMMaskedOwner *bitmap, const MMPixelRect *cell, const MMPixelRect *destination) -> int {
            auto &host = *static_cast<TileDrawHost *>(context);
            RC clip, target;
            clip.Set(cell->left, cell->top, cell->right, cell->bottom);
            target.Set(destination->left, destination->top, destination->right, destination->bottom);
            try
            {
                host.environment->ClipRc(&clip);
                host.environment->DrawMbmp(bitmap, &target);
                return 1;
            }
            catch (...)
            {
                host.error = std::current_exception();
                return 0;
            }
        },
        &host);
    if (host.error)
        std::rethrow_exception(host.error);
    if (status == MM_KIDSPACE_BITMAP_MISSING)
        Warn("Couldn't load kidspace bitmap");
}

/***************************************************************************
    Do hit testing on a tiled bitmap.
***************************************************************************/
bool GraphicalObjectRepresentationTiled::FPtIn(long xp, long yp)
{
    AssertThis(0);
    const auto x = static_cast<MMI32>(xp), y = static_cast<MMI32>(yp);
    if (xp != x || yp != y)
        return fFalse;

    const auto hit = mm_kidspace_tiled_bitmap_hit(&_tile, x, y);
    if (hit == MM_KIDSPACE_BITMAP_MISSING)
        Warn("Couldn't load kidspace bitmap");
    return hit != 0;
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

    mm_kidspace_tile_resize(&_tile.layout, static_cast<MMI32>(dxpPref), static_cast<MMI32>(dypPref));
}

/***************************************************************************
    Get the bounding rectangle for the tiled bitmap.
***************************************************************************/
void GraphicalObjectRepresentationTiled::GetRc(RC *prc)
{
    AssertThis(0);
    AssertVarMem(prc);
    MMPixelRect bounds;
    const auto status = mm_kidspace_tiled_bitmap_bounds(&_tile, &bounds);
    prc->Set(bounds.left, bounds.top, bounds.right, bounds.bottom);
    if (status == MM_KIDSPACE_BITMAP_MISSING)
        Warn("Couldn't load kidspace bitmap");
}

/***************************************************************************
    Get the interior content rectangle.
***************************************************************************/
void GraphicalObjectRepresentationTiled::GetRcContent(RC *prc)
{
    AssertThis(0);
    AssertVarMem(prc);

    MMPixelRect content;
    mm_kidspace_tile_content_bounds(&_tile.layout, &content);
    prc->Set(content.left, content.top, content.right, content.bottom);
}

/***************************************************************************
    The streaming property is being set or reset. If streaming is set, we
    should flush our stuff from the ResourceCache cache when we're done with it.
***************************************************************************/
void GraphicalObjectRepresentationTiled::Stream(bool fStream)
{
    AssertThis(0);
    _tile.bitmap.streaming = fStream;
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
struct KidspaceVideoCall
{
    std::exception_ptr error;

    template <class Action, class Result> Result Guard(Action action, Result failure)
    {
        try
        {
            return action();
        }
        catch (...)
        {
            error = std::current_exception();
            return failure;
        }
    }

    void Rethrow() const
    {
        if (error)
            std::rethrow_exception(error);
    }

    static int Size(void *context, void *player, MMI32 *width, MMI32 *height)
    {
        return static_cast<KidspaceVideoCall *>(context)->Guard([&] {
            RC rect;
            static_cast<PVideo>(player)->GetRc(&rect);
            *width = rect.Dxp();
            *height = rect.Dyp();
            return 1;
        }, -1);
    }

    static void ReleasePlayer(void *, void *player) { static_cast<PVideo>(player)->Release(); }
    static const MMKidspaceVideoPlaybackServices playback;
};

const MMKidspaceVideoPlaybackServices KidspaceVideoCall::playback{
    Size,
    [](void *context, void *player) {
        return static_cast<KidspaceVideoCall *>(context)->Guard([&] { return static_cast<PVideo>(player)->FPlaying(); }, -1);
    },
    [](void *context, void *player, const MMPixelRect *bounds) {
        return static_cast<KidspaceVideoCall *>(context)->Guard([&] {
            RC rect(bounds->left, bounds->top, bounds->right, bounds->bottom);
            return static_cast<PVideo>(player)->FPlay(&rect);
        }, -1);
    },
    [](void *context, void *player) {
        return static_cast<KidspaceVideoCall *>(context)->Guard([&] {
            static_cast<PVideo>(player)->Stop();
            return 1;
        }, -1);
    },
    [](void *context, void *player, const MMPixelRect *bounds) {
        return static_cast<KidspaceVideoCall *>(context)->Guard([&] {
            RC rect(bounds->left, bounds->top, bounds->right, bounds->bottom);
            static_cast<PVideo>(player)->SetRcPlay(&rect);
            return 1;
        }, -1);
    },
    ReleasePlayer};

struct KidspaceVideoHost
{
    PKidspaceGraphicObject gob;
    String name;
    Filename path;
    KidspaceVideoCall calls;

    explicit KidspaceVideoHost(PKidspaceGraphicObject gob) : gob(gob) {}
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
            return host.calls.Guard([&] { return host.gob->Pwoks()->FFindFile(&host.name, &host.path); }, 0);
        },
        [](void *context, int windowed) -> void * {
            auto &host = *static_cast<KidspaceVideoHost *>(context);
            return host.calls.Guard([&] { return Video::PgvidNew(&host.path, host.gob, windowed != 0); }, PVideo{});
        },
        [](void *context, void *player, MMI32 *width, MMI32 *height) {
            auto &host = *static_cast<KidspaceVideoHost *>(context);
            return KidspaceVideoCall::Size(&host.calls, player, width, height);
        },
        KidspaceVideoCall::ReleasePlayer};
    const auto status = mm_kidspace_video_load(cache, ctg, cno, &filename, &services, &_video);
    host.calls.Rethrow();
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
    return fTrue;
}

/***************************************************************************
    Destructor for a video representation.
***************************************************************************/
GraphicalObjectRepresentationVideo::~GraphicalObjectRepresentationVideo(void)
{
    mm_kidspace_video_dispose(&_video, &KidspaceVideoCall::playback, nullptr);
}

/***************************************************************************
    Draw the frame.
***************************************************************************/
void GraphicalObjectRepresentationVideo::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    AssertThis(0);
    AssertPo(pgnv, 0);
    RC rc;
    GraphicalObjectRepresentationVideo::GetRc(&rc);
    _Player()->Draw(pgnv, &rc);
}

/***************************************************************************
    Return whether the point is in the representation.
***************************************************************************/
bool GraphicalObjectRepresentationVideo::FPtIn(long xp, long yp)
{
    AssertThis(0);
    return mm_kidspace_video_hit(&_video, static_cast<MMI32>(xp), static_cast<MMI32>(yp)) != 0;
}

/***************************************************************************
    Set the internal state of the video representation to accommodate the given preferred
    size of the content area.
***************************************************************************/
void GraphicalObjectRepresentationVideo::SetDxpDyp(long dxpPref, long dypPref)
{
    AssertThis(0);
    AssertIn(dxpPref, 0, kcbMax);
    AssertIn(dypPref, 0, kcbMax);
    KidspaceVideoCall call;
    mm_kidspace_video_resize(&_video, static_cast<MMI32>(dxpPref), static_cast<MMI32>(dypPref), &call.playback, &call);
    call.Rethrow();
}

/***************************************************************************
    Get the natural rectangle.
***************************************************************************/
void GraphicalObjectRepresentationVideo::GetRc(RC *prc)
{
    AssertThis(0);
    AssertVarMem(prc);

    MMPixelRect bounds;
    mm_kidspace_video_bounds(&_video, &bounds);
    prc->Set(bounds.left, bounds.top, bounds.right, bounds.bottom);
}

/***************************************************************************
    Get the interior content rectangle.
***************************************************************************/
void GraphicalObjectRepresentationVideo::GetRcContent(RC *prc)
{
    GraphicalObjectRepresentationVideo::GetRc(prc);
}

/***************************************************************************
    Return the length of the video.
***************************************************************************/
long GraphicalObjectRepresentationVideo::NfrMac(void)
{
    AssertThis(0);
    return _Player()->NfrMac();
}

/***************************************************************************
    Return the current frame of the video.
***************************************************************************/
long GraphicalObjectRepresentationVideo::NfrCur(void)
{
    AssertThis(0);
    return _Player()->NfrCur();
}

/***************************************************************************
    Goto a particular frame.
***************************************************************************/
void GraphicalObjectRepresentationVideo::GotoNfr(long nfr)
{
    AssertThis(0);
    _Player()->GotoNfr(nfr);
}

/***************************************************************************
    Return whether the video is playing.
***************************************************************************/
bool GraphicalObjectRepresentationVideo::FPlaying(void)
{
    AssertThis(0);
    KidspaceVideoCall call;
    const auto result = mm_kidspace_video_playing(&_video, &call.playback, &call);
    call.Rethrow();
    return result > 0;
}

/***************************************************************************
    Play from the current frame to the end.
***************************************************************************/
bool GraphicalObjectRepresentationVideo::FPlay(void)
{
    AssertThis(0);
    KidspaceVideoCall call;
    const auto result = mm_kidspace_video_play(&_video, &call.playback, &call);
    call.Rethrow();
    return result > 0;
}

/***************************************************************************
    Stop playing.
***************************************************************************/
void GraphicalObjectRepresentationVideo::Stop(void)
{
    AssertThis(0);
    _Player()->Stop();
}

/***************************************************************************
    Suspend the video.
***************************************************************************/
void GraphicalObjectRepresentationVideo::Suspend(void)
{
    AssertThis(0);

    KidspaceVideoCall call;
    mm_kidspace_video_suspend(&_video, &call.playback, &call);
    call.Rethrow();
}

/***************************************************************************
    Resume the video.
***************************************************************************/
void GraphicalObjectRepresentationVideo::Resume(void)
{
    AssertThis(0);

    KidspaceVideoCall call;
    mm_kidspace_video_resume(&_video, &call.playback, &call);
    call.Rethrow();
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of a GraphicalObjectRepresentationVideo.
***************************************************************************/
void GraphicalObjectRepresentationVideo::AssertValid(LegacyUlong grf)
{
    GraphicalObjectRepresentationVideo_PAR::AssertValid(0);
    AssertPo(_Player(), 0);
}

/***************************************************************************
    Mark memory for the GraphicalObjectRepresentationVideo.
***************************************************************************/
void GraphicalObjectRepresentationVideo::MarkMem(void)
{
    AssertValid(0);
    GraphicalObjectRepresentationVideo_PAR::MarkMem();
    MarkMemObj(_Player());
}
#endif // DEBUG

} // end of namespace GraphicalObjectRepresentation
