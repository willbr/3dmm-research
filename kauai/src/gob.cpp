/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************
    Author: ShonK
    Project: Kauai
    Reviewed:
    Copyright (c) Microsoft Corporation

    Graphics object code.

***************************************************************************/
#include <exception>
#include <new>
#ifdef KAUAI_SDL3
#include "sdl_host.h"
#include "sdl_studio.h"
#include <cmath>
#endif
#include "frame.h"
#include "document_storage_host.h"
#include "handle_services.h"
ASSERTNAME

BEGIN_CMD_MAP(GraphicsObject, CommandHandler)
ON_CID_GEN(cidKey, &GraphicsObject::FCmdKeyCore, pvNil)
ON_CID_GEN(cidSelIdle, &GraphicsObject::FCmdSelIdle, pvNil)
ON_CID_ME(cidActivateSel, &GraphicsObject::FCmdActivateSel, pvNil)
ON_CID_ME(cidBadKey, &GraphicsObject::FCmdBadKeyCore, pvNil)
ON_CID_ME(cidCloseWnd, &GraphicsObject::FCmdCloseWnd, pvNil)
ON_CID_ME(cidMouseDown, &GraphicsObject::FCmdTrackMouseCore, pvNil)
ON_CID_ME(cidTrackMouse, &GraphicsObject::FCmdTrackMouseCore, pvNil)
ON_CID_ME(cidMouseMove, &GraphicsObject::FCmdMouseMoveCore, pvNil)
END_CMD_MAP_NIL()

RTCLASS(GraphicsObject)
RTCLASS(GraphicsObjectTreeEnumerator)

MMGraphicsTree GraphicsObject::_graphicsTree{};
long GraphicsObject::_ginDefGob = kginSysInval;

static MMPixelRect CoreGraphicsRect(const RC &rect)
{
    return {rect.xpLeft, rect.ypTop, rect.xpRight, rect.ypBottom};
}

static RC NativeGraphicsRect(const MMPixelRect &rect)
{
    return RC(rect.left, rect.top, rect.right, rect.bottom);
}

const MMGraphicsWindowServices GraphicsObject::_windowServices{
    [](void *context, void *window, void **port) {
        return static_cast<DocumentStorageHost *>(context)->Guard([&] {
#ifdef MAC
            *port = GraphicsPort::PgptNew(&static_cast<HWND>(window)->port);
#else
            *port = GraphicsPort::PgptNewHwnd(static_cast<CoreNative::WindowHandle>(window));
#endif
            return *port ? 1 : 0;
        });
    },
    [](void *port) { static_cast<PGraphicsPort>(port)->Release(); },
#ifdef MAC
    _BindNativeWindow,
    [](void *window) { static_cast<HWND>(window)->refCon = 0; },
#else
    nullptr,
    nullptr,
#endif
    [](void *context, void *owner) {
        return static_cast<DocumentStorageHost *>(context)->Guard([&] {
            static_cast<PGraphicsObject>(owner)->SetRcFromHwnd();
            return 1;
        });
    }};

/***************************************************************************
    Fill in the elements of the GraphicsObjectBlock.
***************************************************************************/
void GraphicsObjectBlock::Set(long hid, PGraphicsObject pgob, ulong grfgob, long gin, RC *prcAbs, RC *prcRel)
{
    Assert(hidNil != hid, "bad hid");
    AssertNilOrPo(pgob, 0);
    _hid = hid;
    _pgob = pgob;
    _grfgob = grfgob;
    _gin = gin;
    if (pvNil == prcAbs)
        _rcAbs.Zero();
    else
        _rcAbs = *prcAbs;
    if (pvNil == prcRel)
        _rcRel.Zero();
    else
        _rcRel = *prcRel;
}

struct GraphicsObject::LifecycleHost
{
    static const MMGraphicsReleaseServices release;
    static const MMGraphicsCleanupServices cleanup;
};

const MMGraphicsReleaseServices GraphicsObject::LifecycleHost::release{
    [](void *context, void *owner) {
        return static_cast<DocumentStorageHost *>(context)->Guard([&] {
            static_cast<PGraphicsObject>(owner)->InvalRc(pvNil);
            return 1;
        });
    },
    [](void *context, void *owner) {
        return static_cast<DocumentStorageHost *>(context)->Guard([&] {
            static_cast<PGraphicsObject>(owner)->Release();
            return 1;
        });
    },
    [](void *, void *owner) {
        delete static_cast<PGraphicsObject>(owner);
        return 1;
    },
    [](void *, void *owner) { mm_graphics_window_forget(&static_cast<PGraphicsObject>(owner)->_treeNode, &_windowServices); }};

const MMGraphicsCleanupServices GraphicsObject::LifecycleHost::cleanup{
    [](void *, int issue) {
        if (issue == MM_GRAPHICS_CLEANUP_CHILDREN)
        {
            Bug("gob still has children");
        }
        else
        {
            Bug("corrupt gob tree");
        }
    },
    [](void *owner) { mm_graphics_window_drop_port(&static_cast<PGraphicsObject>(owner)->_treeNode, &_windowServices); },
    [](void *owner) { _DestroyHwnd(static_cast<PGraphicsObject>(owner)->Hwnd()); },
    [](void *owner) { mm_script_variables_dispose(&static_cast<PGraphicsObject>(owner)->_scriptVariables); },
    [](void *owner) { ReleasePpo(&static_cast<PGraphicsObject>(owner)->_pcurs); }};

/***************************************************************************
    Static method to shut down all GOBs.
***************************************************************************/
void GraphicsObject::ShutDown(void)
{
    DocumentStorageHost host(nullptr);
    mm_graphics_tree_shutdown(&_graphicsTree, &LifecycleHost::release, &host);
    host.Rethrow();
}

bool GraphicsObject::FInitScreen(ulong grfgob, long ginDef)
{
    static const MMGraphicsScreenServices services{
        [](void *context, MMGraphicsTreeNode **node) {
            return static_cast<DocumentStorageHost *>(context)->Guard([&] {
#ifdef MAC
                const auto screen = NewObj GraphicsObject(khidScreen);
#else
                GraphicsObjectBlock block(khidScreen, nullptr);
                const auto screen = NewObj GraphicsObject(&block);
#endif
                if (!screen)
                    return 0;
                Assert(screen == PgobScreen(), 0);
                *node = &screen->_treeNode;
                return 1;
            });
        },
        [](void *context, void *owner) {
            auto &host = *static_cast<DocumentStorageHost *>(context);
            const auto original = host.exception;
            host.Guard([&] {
                static_cast<PGraphicsObject>(owner)->Release();
                return 1;
            });
            if (original)
                host.exception = original;
        }};
    DocumentStorageHost host(nullptr);
#ifdef MAC
    const auto ok = mm_graphics_window_open_screen(nullptr, 0, ginDef, &_ginDefGob, &_windowServices, &services, &host);
    if (ok > 0 && (grfgob & fgobEnsureHwnd))
    {
        RawRtn(); // Preserve the classic Mac screen diagnostic.
    }
#else
    const auto ok = mm_graphics_window_open_screen(_HwndApp(), (grfgob & fgobEnsureHwnd) != 0, ginDef, &_ginDefGob,
                                                  &_windowServices, &services, &host);
#endif
    host.Rethrow();
    return ok > 0;
}

bool GraphicsObject::FAttachHwnd(CoreNative::WindowHandle hwnd)
{
    DocumentStorageHost host(nullptr);
    const auto result = mm_graphics_window_attach(&_treeNode, hwnd, &_windowServices, &host);
    host.Rethrow();
    return result > 0;
}

/***************************************************************************
    Constructor for a graphics object.  pgob is either the parent of the new
    gob or a sibling, according to (grfgob & fgobSibling).
***************************************************************************/
GraphicsObject::GraphicsObject(PGraphicsObjectBlock pgcb) : CommandHandler(pgcb->_hid)
{
    _Init(pgcb);
}

/***************************************************************************
    Initialize the gob.
***************************************************************************/
void GraphicsObject::_Init(PGraphicsObjectBlock pgcb)
{
    AssertVarMem(pgcb);
    AssertNilOrPo(pgcb->_pgob, 0);

    AssertDo(mm_script_variables_init(&_scriptVariables, KauaiCopyAllocator()) == MM_STORAGE_OK, 0);
    _ginDefault = pgcb->_gin;
    _fCreating = fTrue;

    Assert(pgcb->_pgob || !PgobScreen(), "screen gob already created");
    mm_graphics_tree_link(&_graphicsTree, &_treeNode, this, pgcb->_pgob ? &pgcb->_pgob->_treeNode : nullptr,
                          (pgcb->_grfgob & fgobSibling) != 0);

    SetPos(&pgcb->_rcAbs, &pgcb->_rcRel);
    AssertThis(0);

    _fCreating = fFalse;
}

/***************************************************************************
    Constructor for GraphicsObject.
***************************************************************************/
GraphicsObject::GraphicsObject(long hid) : CommandHandler(hid)
{
    GraphicsObjectBlock gcb(hid, GraphicsObject::PgobScreen());
    _Init(&gcb);
}

/***************************************************************************
    On final release, invalidate the gob and release its children before
    destroying it.
***************************************************************************/
void GraphicsObject::Release(void)
{
    AssertThis(0);
    DocumentStorageHost host(nullptr);
    mm_graphics_tree_release(&_treeNode, &_references, &LifecycleHost::release, &host);
    host.Rethrow();
}

/***************************************************************************
    Destructor for the graphics object class.
***************************************************************************/
GraphicsObject::~GraphicsObject(void)
{
    AssertThis(0);
    mm_graphics_tree_finish(&_graphicsTree, &_treeNode, &LifecycleHost::cleanup);
}

/***************************************************************************
    Called by OS specific code when an hwnd is activated or deactivated.
    We inform the entire gob subtree for the hwnd so individual elements
    can do whatever is necessary.  This is a static member function.
***************************************************************************/
void GraphicsObject::ActivateHwnd(CoreNative::WindowHandle hwnd, bool fActive)
{
    static const MMGraphicsActivationServices services{
        [](void *) { Bug("corrupt gob tree"); },
        [](void *context, void *owner, int active) {
            return static_cast<DocumentStorageHost *>(context)->Guard([&] {
                static_cast<PGraphicsObject>(owner)->_ActivateHwnd(active != 0);
                return 1;
            });
        }};
    const auto object = PgobFromHwnd(hwnd);
    DocumentStorageHost host(nullptr);
    mm_graphics_window_activate(&_graphicsTree, object ? &object->_treeNode : nullptr, fActive, &services, &host);
    host.Rethrow();
}

/***************************************************************************
    Make this the first child of its parent.  Doesn't invalidate anything.
***************************************************************************/
void GraphicsObject::BringToFront(void)
{
    AssertThis(0);
    SendBehind(pvNil);
}

/***************************************************************************
    Put this GraphicsObject behind the given sibling.  If pgobBehind is nil, does
    the equivalent of a BringToFront.  Asserts that pgobBehind and this
    gob have the same parent.  Does no invalidation.
***************************************************************************/
void GraphicsObject::SendBehind(PGraphicsObject pgobBehind)
{
    AssertThis(0);
    AssertNilOrPo(pgobBehind, 0);
    const auto result = mm_graphics_tree_move(&_graphicsTree, &_treeNode,
                                              pgobBehind ? &pgobBehind->_treeNode : nullptr);
    if (result == MM_GRAPHICS_TREE_WRONG_PARENT)
    {
        Bug("don't have the same parent");
    }
    else if (result == MM_GRAPHICS_TREE_MISSING_NODE)
    {
        Bug("corrupt gob tree");
    }
    else if (result == MM_GRAPHICS_TREE_MOVED)
    {
        AssertNilOrPo(pgobBehind, 0);
        AssertThis(0);
    }
}

const MMGraphicsDamageServices GraphicsObject::_damageServices{
    &_coordinateServices,
    [](void *owner) -> long { return static_cast<PGraphicsObject>(owner)->_ginDefault; },
    [](void *owner, int layer, MMPixelRect *out) {
        const auto hwnd = static_cast<PGraphicsObject>(owner)->Hwnd();
        if (layer == MM_GRAPHICS_DAMAGE_MARK)
        {
            RC marked;
            vpappb->FGetMarkedRc(hwnd, &marked);
            *out = CoreGraphicsRect(marked);
            return;
        }
        SystemRectangle native{};
#ifdef KAUAI_SDL3
        if (KauaiSDLBridge::DamageBounds(hwnd, &native))
        {
            *out = CoreGraphicsRect(RC(native));
            return;
        }
#endif
#ifdef WIN
        GetUpdateRect(hwnd, &native, fFalse);
#endif
#ifdef MAC
        PPRT previous;
        const auto macWindow = reinterpret_cast<HWND>(hwnd);
        native = (*macWindow->updateRgn)->rgnBBox;
        GetPort(&previous);
        SetPort(&macWindow->port);
        GlobalToLocal((SystemPoint *)&native);
        GlobalToLocal((SystemPoint *)&native + 1);
        SetPort(previous);
#endif
        *out = CoreGraphicsRect(RC(native));
    },
    [](void *owner, int action, const MMPixelRect *rect) {
        const auto object = static_cast<PGraphicsObject>(owner);
        const auto hwnd = object->Hwnd();
        auto area = rect ? NativeGraphicsRect(*rect) : RC(0, 0, 0, 0);
        switch (action)
        {
        case MM_GRAPHICS_REDRAW:
            vpappb->UpdateHwnd(hwnd, &area);
            break;
        case MM_GRAPHICS_MARK:
            vpappb->MarkRc(&area, object);
            break;
        case MM_GRAPHICS_UNMARK:
            vpappb->UnmarkRc(&area, object);
            break;
        case MM_GRAPHICS_INVALIDATE:
        case MM_GRAPHICS_VALIDATE:
        {
            SystemRectangle native(area);
            if (action == MM_GRAPHICS_INVALIDATE)
                InvalHwndRcs(hwnd, &native);
            else
                ValidHwndRcs(hwnd, &native);
            break;
        }
        case MM_GRAPHICS_FLUSH_MARKS:
            vpappb->UpdateMarked();
            break;
        case MM_GRAPHICS_PRESENT_SDL:
#ifdef KAUAI_SDL3
            KauaiSDLBridge::Update(hwnd);
#endif
            break;
        case MM_GRAPHICS_PRESENT_WIN:
#ifdef WIN
            UpdateWindow(hwnd);
#endif
            break;
        }
    },
    [](void *owner) -> int {
#ifdef KAUAI_SDL3
        if (KauaiSDL::Main().IsWindow(static_cast<PGraphicsObject>(owner)->Hwnd()))
            return MM_GRAPHICS_SCROLL_SDL;
#else
        (void)owner;
#endif
#ifdef WIN
        return MM_GRAPHICS_SCROLL_WIN;
#elif defined(MAC)
        return MM_GRAPHICS_SCROLL_MAC;
#else
        return MM_GRAPHICS_SCROLL_NONE;
#endif
    },
#ifdef MAC
    [](void *owner, MMPixelRect *rect) -> int {
        const auto hwnd = reinterpret_cast<HWND>(static_cast<PGraphicsObject>(owner)->Hwnd());
        auto area = NativeGraphicsRect(*rect);
        HRGN region = hNil;
        const bool visible = FCreateRgn(&region, &area) && FIntersectRgn(region, hwnd->port.visRgn, region) &&
                             FRectRgn(region, &area);
        FreePhrgn(&region);
        *rect = CoreGraphicsRect(area);
        return visible;
    },
#else
    nullptr,
#endif
    [](void *owner, int backend, const MMPixelRect *rect, MMPixelPoint delta) -> int {
        const auto object = static_cast<PGraphicsObject>(owner);
        const auto hwnd = object->Hwnd();
        auto area = NativeGraphicsRect(*rect);
#ifdef KAUAI_SDL3
        if (backend == MM_GRAPHICS_SCROLL_SDL)
        {
            GraphicsEnvironment environment(object);
            const bool moved = environment.FScrollRcPixels(&area, delta.x, delta.y);
            SystemRectangle native(area);
            KauaiSDLBridge::ScrollDamage(hwnd, &native, delta.x, delta.y);
            return moved;
        }
#else
        (void)backend;
#endif
#ifdef WIN
        SystemRectangle native(area);
        ScrollWindowEx(hwnd, delta.x, delta.y, pvNil, &native, hNil, pvNil, SW_INVALIDATE);
        return 1;
#elif defined(MAC)
        GraphicsEnvironment environment(object);
        return environment.FScrollRcPixels(&area, delta.x, delta.y);
#else
        return 0;
#endif
    }};

/***************************************************************************
    Invalidate or validate an object-local rectangle, or the whole visible object.
***************************************************************************/
void GraphicsObject::InvalRc(RC *prc, long gin)
{
    AssertThis(0);
    AssertNilOrVarMem(prc);
    const auto clip = prc ? CoreGraphicsRect(*prc) : MMPixelRect{};
    if (!mm_graphics_damage_invalidate(&_treeNode, prc ? &clip : nullptr, gin, _ginDefGob, &_damageServices))
        Bug("bad gin value");
}

void GraphicsObject::ValidRc(RC *prc, long gin)
{
    AssertThis(0);
    AssertNilOrVarMem(prc);
    const auto clip = prc ? CoreGraphicsRect(*prc) : MMPixelRect{};
    mm_graphics_damage_validate(&_treeNode, prc ? &clip : nullptr, gin, _ginDefGob, &_damageServices);
}

/***************************************************************************
    Get the dirty bounds in object-local coordinates.
***************************************************************************/
bool GraphicsObject::FGetRcInval(RC *prc, long gin)
{
    AssertThis(0);
    AssertVarMem(prc);
    MMPixelRect dirty;
    const bool found = mm_graphics_damage_bounds(&_treeNode, &dirty, gin, _ginDefGob, &_damageServices) != 0;
    *prc = NativeGraphicsRect(dirty);
    return found;
}

/***************************************************************************
    Scroll an object-local rectangle and report the exposed rectangles.
***************************************************************************/
void GraphicsObject::Scroll(RC *prc, long dxp, long dyp, long gin, RC *prcBad1, RC *prcBad2)
{
    AssertThis(0);
    AssertNilOrVarMem(prc);
    AssertNilOrVarMem(prcBad1);
    AssertNilOrVarMem(prcBad2);
    if (prcBad1)
        prcBad1->Zero();
    if (prcBad2)
        prcBad2->Zero();
    const auto clip = prc ? CoreGraphicsRect(*prc) : MMPixelRect{};
    const MMPixelPoint delta{static_cast<MMI32>(dxp), static_cast<MMI32>(dyp)};
    MMPixelRect first, second;
    const bool ok = mm_graphics_damage_scroll(&_treeNode, prc ? &clip : nullptr, delta, gin, _ginDefGob,
                                               prcBad1 ? &first : nullptr, prcBad2 ? &second : nullptr,
                                               &_damageServices) != 0;
    if (prcBad1)
        *prcBad1 = NativeGraphicsRect(first);
    if (prcBad2)
        *prcBad2 = NativeGraphicsRect(second);
    if (!ok)
        Bug("bad gin");
}

namespace
{
struct ScopedPortClip
{
    PGraphicsPort port;
    PRegion previous;
    bool installed;

    ScopedPortClip(PGraphicsPort port, PRegion region) : port(port), previous(region), installed(region != nullptr)
    {
        if (installed)
            port->ClipToRegn(&previous);
    }

    ~ScopedPortClip()
    {
        if (installed)
            port->ClipToRegn(&previous);
    }
};

struct DrawTreeHost
{
    PGraphicsPort port;
    PRegion region;
    DocumentStorageHost errors{nullptr};
    alignas(GraphicsEnvironment) unsigned char storage[sizeof(GraphicsEnvironment)];
    PGraphicsEnvironment environment = nullptr;

    DrawTreeHost(PGraphicsPort port, PRegion region) : port(port), region(region) {}
    ~DrawTreeHost()
    {
        if (environment)
            environment->~GraphicsEnvironment();
    }

    static const MMGraphicsDrawServices services;
};

const MMGraphicsDrawServices DrawTreeHost::services{
    [](void *owner) -> const void * { return static_cast<PGraphicsObject>(owner)->Pgpt(); },
    [](void *context, void *owner, const MMGraphicsDrawFrame *frame, MMU32 flags) {
        auto &host = *static_cast<DrawTreeHost *>(context);
        return host.errors.Guard([&] {
            if (!host.environment)
                host.environment = ::new (host.storage) GraphicsEnvironment(host.port);
            auto &environment = *host.environment;
            auto source = NativeGraphicsRect(frame->source);
            auto destination = NativeGraphicsRect(frame->destination);
            auto clip = NativeGraphicsRect(frame->clip);
            environment.SetRcSrc(&source);
            environment.SetRcDst(&destination);
            if (frame->use_visible)
            {
                auto visible = NativeGraphicsRect(frame->visible);
                environment.SetRcVis(&visible);
            }
            // Install the original region so the port can reuse its native clip.
            const ScopedPortClip portClip(host.port, host.region);
            auto object = static_cast<PGraphicsObject>(owner);
#ifdef KAUAI_SDL3
            if (object->FDrawSubtree(&environment, &clip, flags))
                return 1;
#else
            (void)flags;
#endif
            object->Draw(&environment, &clip);
            return 0;
        });
    }};
} // namespace

/***************************************************************************
    Draw into the given port, or the GraphicsObject's natural port.
    The optional clip is in this object's local coordinates.
***************************************************************************/
void GraphicsObject::DrawTree(PGraphicsPort pgpt, RC *prc, RC *prcClip, ulong grfgob)
{
    AssertThis(0);
    AssertNilOrPo(pgpt, 0);
    AssertNilOrVarMem(prc);
    AssertNilOrVarMem(prcClip);
    _DrawTree(pgpt, prc, prcClip, nullptr, grfgob);
}

void GraphicsObject::DrawTreeRgn(PGraphicsPort pgpt, RC *prc, Region *pregn, ulong grfgob)
{
    AssertThis(0);
    AssertNilOrPo(pgpt, 0);
    AssertNilOrVarMem(prc);
    AssertPo(pregn, 0);
    _DrawTree(pgpt, prc, nullptr, pregn, grfgob);
}

void GraphicsObject::_DrawTree(PGraphicsPort port, RC *destination, RC *clip, PRegion region, ulong flags)
{
    if (!port && !(port = Pgpt()))
    {
        Bug("no port to draw to");
        return;
    }
    int result;
    {
        DrawTreeHost host{port, region};
        const auto destRect = destination ? CoreGraphicsRect(*destination) : MMPixelRect{};
        const auto clipRect = clip ? CoreGraphicsRect(*clip) : MMPixelRect{};
        result = mm_graphics_draw_tree(&_treeNode, destination ? &destRect : nullptr, clip ? &clipRect : nullptr,
                                       region ? region->Geometry() : nullptr, &host.errors.provider,
                                       static_cast<MMU32>(flags), &host.services, &host);
        host.errors.Rethrow();
    }
    if (result == MM_GRAPHICS_DRAW_REGION_FAILED)
    {
        RC bounds;
        region->FEmpty(&bounds);
        DrawTree(port, destination, &bounds, flags);
    }
}

/***************************************************************************
    Draw the GraphicsObject into the given graphics environment.  On entry, the source
    rectangle of the GraphicsEnvironment is set to (0, 0, dxp, dyp), where dxp and dyp are
    the width and height of the gob.  The gob is free to change the source
    rectangle, but should not touch the destination rectangle.
***************************************************************************/
void GraphicsObject::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    AssertThis(0);
}

/***************************************************************************
    Make this gob fill up its parent's interior.
***************************************************************************/
void GraphicsObject::Maximize(void)
{
    AssertThis(0);
    mm_graphics_bounds_maximize(&_treeNode.bounds);
    _SetRcCur();
}

/***************************************************************************
    Set the gob's position.  Invalidates both the old and new position.
***************************************************************************/
void GraphicsObject::SetPos(RC *prcAbs, RC *prcRel)
{
    AssertThis(0);
    AssertNilOrVarMem(prcAbs);
    AssertNilOrVarMem(prcRel);
    const auto absolute = prcAbs ? CoreGraphicsRect(*prcAbs) : MMPixelRect{};
    const auto relative = prcRel ? CoreGraphicsRect(*prcRel) : MMPixelRect{};
    mm_graphics_bounds_set(&_treeNode.bounds, &absolute, &relative);
    _SetRcCur();
}

/***************************************************************************
    Get the gob's position.
***************************************************************************/
void GraphicsObject::GetPos(RC *prcAbs, RC *prcRel)
{
    AssertThis(0);
    AssertNilOrVarMem(prcAbs);
    AssertNilOrVarMem(prcRel);
    if (pvNil != prcAbs)
        *prcAbs = NativeGraphicsRect(_treeNode.bounds.absolute);
    if (pvNil != prcRel)
        *prcRel = NativeGraphicsRect(_treeNode.bounds.relative);
}

/***************************************************************************
    Set the gob's rectangle from its hwnd.
***************************************************************************/
void GraphicsObject::SetRcFromHwnd(void)
{
    AssertThis(0);
    Assert(Hwnd() != hNil, "no hwnd");
    _SetRcCur();
}

const MMGraphicsCoordinateServices GraphicsObject::_coordinateServices{
    [](void *owner) -> const void * { return static_cast<PGraphicsObject>(owner)->Pgpt(); },
    [](void *owner) -> int { return static_cast<PGraphicsObject>(owner)->Hwnd() != hNil; },
    [](void *owner, MMPixelPoint *offset) {
        SystemPoint point = SystemPoint(PT(offset->x, offset->y));
#if defined(WIN) || defined(MAC)
        const auto hwnd = static_cast<PGraphicsObject>(owner)->Hwnd();
#endif
#ifdef WIN
        ClientToScreen(hwnd, &point);
#endif
#ifdef MAC
        PPRT pprt;
        GetPort(&pprt);
        SetPort(&reinterpret_cast<HWND>(hwnd)->port);
        LocalToGlobal(&point);
        SetPort(pprt);
#endif
        const PT mapped(point);
        offset->x = mapped.xp;
        offset->y = mapped.yp;
    },
#ifdef KAUAI_SDL3
    [](void *owner) -> int { return KauaiSDL::Main().IsWindow(static_cast<PGraphicsObject>(owner)->Hwnd()); },
    [](void *, int toDesktop, float *x, float *y) -> int {
        auto &host = KauaiSDL::Main();
        return toDesktop ? host.CanvasToDesktop(*x, *y, *x, *y) : host.DesktopToCanvas(*x, *y, *x, *y);
    }};
#else
    nullptr, nullptr};
#endif

/***************************************************************************
    Get the bounding rectangle of the gob in the given coordinates.
***************************************************************************/
void GraphicsObject::GetRc(RC *prc, long coo)
{
    AssertThis(0);
    AssertVarMem(prc);
    Assert(coo >= cooLocal && coo < cooLim, "bad coo");
    MMPixelRect bounds;
    mm_graphics_coordinates_bounds(&_treeNode, 0, coo, &_coordinateServices, &bounds);
    *prc = NativeGraphicsRect(bounds);
}

/***************************************************************************
    Get the visible rectangle of the gob in the given coordinates.
***************************************************************************/
void GraphicsObject::GetRcVis(RC *prc, long coo)
{
    AssertThis(0);
    AssertVarMem(prc);
    Assert(coo >= cooLocal && coo < cooLim, "bad coo");
    MMPixelRect bounds;
    mm_graphics_coordinates_bounds(&_treeNode, 1, coo, &_coordinateServices, &bounds);
    *prc = NativeGraphicsRect(bounds);
}

/***************************************************************************
    Get the rectangle for the gob in cooHwnd coordinates and return the
    enclosing hwnd (if there is one).  This is a protected API.
***************************************************************************/
CoreNative::WindowHandle GraphicsObject::_HwndGetRc(RC *prc)
{
    MMPixelRect bounds;
    const auto window = static_cast<PGraphicsObject>(
        mm_graphics_coordinates_bounds(&_treeNode, 0, cooHwnd, &_coordinateServices, &bounds));
    *prc = NativeGraphicsRect(bounds);
    return window ? window->Hwnd() : hNil;
}

/***************************************************************************
    Return the window owner and optionally the local to window offset.
***************************************************************************/
PGraphicsObject GraphicsObject::_WindowAtOffset(PT *offset) const
{
    MMPixelPoint point;
    const auto window = mm_graphics_coordinates_window(&_treeNode, &_coordinateServices, offset ? &point : nullptr);
    if (offset)
        *offset = PT(point.x, point.y);
    return static_cast<PGraphicsObject>(window);
}

/***************************************************************************
    Return the hwnd that contains this GraphicsObject.
***************************************************************************/
CoreNative::WindowHandle GraphicsObject::HwndContainer(void)
{
    AssertThis(0);
    const auto window = _WindowAtOffset();
    return window ? window->Hwnd() : hNil;
}

/***************************************************************************
    Map a point from cooSrc coordinates to cooDst coordinates (relative
    to the gob).
***************************************************************************/
void GraphicsObject::MapPt(PT *ppt, long cooSrc, long cooDst)
{
    AssertThis(0);
    AssertVarMem(ppt);
    Assert(cooSrc >= cooLocal && cooSrc < cooLim && cooDst >= cooLocal && cooDst < cooLim, "bad coo");
    MMPixelPoint point{ppt->xp, ppt->yp};
    if (mm_graphics_coordinates_point(&_treeNode, cooSrc, cooDst, &_coordinateServices, &point))
        *ppt = PT(point.x, point.y);
}

/***************************************************************************
    Map an rc from cooSrc coordinates to cooDst coordinates (relative to
    the gob).
***************************************************************************/
void GraphicsObject::MapRc(RC *prc, long cooSrc, long cooDst)
{
    AssertThis(0);
    AssertVarMem(prc);
    Assert(cooSrc >= cooLocal && cooSrc < cooLim && cooDst >= cooLocal && cooDst < cooLim, "bad coo");
    auto bounds = CoreGraphicsRect(*prc);
    if (mm_graphics_coordinates_rect(&_treeNode, cooSrc, cooDst, &_coordinateServices, &bounds))
        *prc = NativeGraphicsRect(bounds);
}

/***************************************************************************
    Get the minimum and maximum size for a gob.
***************************************************************************/
void GraphicsObject::GetMinMax(RC *prcMinMax)
{
    prcMinMax->xpLeft = prcMinMax->ypTop = 0;
    // yes kswMax for safety
    prcMinMax->xpRight = prcMinMax->ypBottom = kswMax;
}

/***************************************************************************
    Static method to find the gob containing the given point (in global
    coordinates).  If the mouse isn't over a GraphicsObject, this returns pvNil and
    sets *pptLocal to the passed in (xp, yp).
***************************************************************************/
PGraphicsObject GraphicsObject::PgobFromPtGlobal(long xp, long yp, PT *pptLocal)
{
    AssertNilOrVarMem(pptLocal);
    CoreNative::WindowHandle hwnd;
    SystemPoint pts;
    PGraphicsObject pgob;

#ifdef MAC
    PPRT pprt;

    pts.h = (short)xp;
    pts.v = (short)yp;
    if (inContent != FindWindow(pts, (WindowPtr *)&hwnd) || hNil == hwnd || pvNil == (pgob = PgobFromHwnd(hwnd)))
    {
        if (pvNil != pptLocal)
        {
            pptLocal->xp = xp;
            pptLocal->yp = yp;
        }
        return pvNil;
    }
    GetPort(&pprt);
    SetPort(&hwnd->port);
    GlobalToLocal(&pts);
    SetPort(pprt);
    return pgob->PgobFromPt(pts.h, pts.v, pptLocal);
#endif // MAC
#ifdef WIN
    pts.x = xp;
    pts.y = yp;
    if (hNil == (hwnd = WindowFromPoint(pts)) || pvNil == (pgob = PgobFromHwnd(hwnd)))
    {
        if (pvNil != pptLocal)
        {
            pptLocal->xp = xp;
            pptLocal->yp = yp;
        }
        return pvNil;
    }
#ifdef KAUAI_SDL3
    if (KauaiSDL::Main().IsWindow(hwnd))
    {
        float x, y;
        if (KauaiSDL::Main().DesktopToCanvas(static_cast<float>(xp), static_cast<float>(yp), x, y) && x >= 0 &&
            y >= 0 && x < KauaiSDL::Main().Width() && y < KauaiSDL::Main().Height())
            return pgob->PgobFromPt(static_cast<long>(std::floor(x)), static_cast<long>(std::floor(y)), pptLocal);
        if (pptLocal)
            *pptLocal = PT(xp, yp);
        return pvNil;
    }
#endif
    ScreenToClient(hwnd, &pts);
    return pgob->PgobFromPt(pts.x, pts.y, pptLocal);
#endif // WIN
#if defined(KAUAI_SDL3) && !defined(WIN)
    pgob = PgobFromHwnd(static_cast<CoreNative::WindowHandle>(KauaiSDL::Main().WindowToken()));
    float x, y;
    if (pgob && KauaiSDL::Main().DesktopToCanvas(static_cast<float>(xp), static_cast<float>(yp), x, y) &&
        x >= 0 && y >= 0 && x < KauaiSDL::Main().Width() && y < KauaiSDL::Main().Height())
        return pgob->PgobFromPt(static_cast<long>(std::floor(x)), static_cast<long>(std::floor(y)), pptLocal);
    if (pptLocal)
        *pptLocal = PT(xp, yp);
    return pvNil;
#endif
}

/***************************************************************************
    Determine which gob in the tree starting with this GraphicsObject the given point
    is in.  This may return pvNil if no gob claims to contain the given
    point.  xp, yp is assumed to be in this gob's parent's coordinates.
    Child GraphicsObjects can supply their own hit testing method.
***************************************************************************/
PGraphicsObject GraphicsObject::PgobFromPt(long xp, long yp, PT *pptLocal)
{
    AssertThis(0);
    static const MMGraphicsHitServices services{
        [](void *owner, MMPixelPoint local) -> int {
            return static_cast<PGraphicsObject>(owner)->FPtInBounds(local.x, local.y);
        },
        [](void *owner, MMPixelPoint local) -> int {
            return static_cast<PGraphicsObject>(owner)->FPtIn(local.x, local.y);
        },
        [](void *owner, MMPixelPoint parent, MMPixelPoint *local) -> void * {
            PT point;
            auto hit = static_cast<PGraphicsObject>(owner)->PgobFromPt(parent.x, parent.y, local ? &point : nullptr);
            if (hit && local)
                *local = MMPixelPoint{point.xp, point.yp};
            return hit;
        }};
    MMPixelPoint local;
    auto hit = mm_graphics_hit_test(&_treeNode, {static_cast<MMI32>(xp), static_cast<MMI32>(yp)}, &services,
                                    pptLocal ? &local : nullptr);
    if (hit && pptLocal)
        *pptLocal = PT(local.x, local.y);
    return static_cast<PGraphicsObject>(hit);
}

/***************************************************************************
    Determine whether the given point (in this gob's local coordinates)
    is in this gob. This will be subclassed by all non-rectangular gobs
    (including ones that don't want to respond to the mouse at all).
    We handle tool tips here to avoid bugs of omission and for convenience.
***************************************************************************/
bool GraphicsObject::FPtIn(long xp, long yp)
{
    AssertThis(0);
    RC rc;

    // tool tips and their children are "invisible".
    if (khidToolTip == Hid())
        return fFalse;

    GetRc(&rc, cooLocal);
    return rc.FPtIn(xp, yp);
}

/***************************************************************************
    Determine whether the given point (in this gob's local coordinates)
    is in this gob's bounding rectangle.  This indicates whether it's OK to
    ask the GraphicsObject's children whether the point is in them.  This will be
    subclassed by all GOBs that don't want to respond to the mouse.  We
    handle tool tips here to avoid bugs of omission and for convenience.
    If this returns false, PgobFromPt will still call FPtIn.
***************************************************************************/
bool GraphicsObject::FPtInBounds(long xp, long yp)
{
    AssertThis(0);
    RC rc;

    // tool tips and their children are "invisible".
    if (khidToolTip == Hid())
        return fFalse;

    GetRc(&rc, cooLocal);
    return rc.FPtIn(xp, yp);
}

/***************************************************************************
    Default mouse down handler just enqueues a cidActivateSel, cidSelIdle and
    a cidTrackMouse command.
***************************************************************************/
void GraphicsObject::MouseDown(long xp, long yp, long cact, ulong grfcust)
{
    AssertThis(0);
    Assert(grfcust & fcustMouse, "grfcust wrong");
    CMD_MOUSE cmd;

    vpcex->EnqueueCid(cidActivateSel, this);
    vpcex->EnqueueCid(cidSelIdle, pvNil, pvNil, fTrue, Hid());
    cmd.cid = cidMouseDown;
    cmd.pcmh = this;
    cmd.pgg = pvNil;
    cmd.xp = xp;
    cmd.yp = yp;
    cmd.grfcust = grfcust;
    cmd.cact = cact;
    vpcex->EnqueueCmd((PCommand)&cmd);
}

/***************************************************************************
    Resolve this object's bounds and those of its descendants.
***************************************************************************/
void GraphicsObject::_SetRcCur(void)
{
    static const MMGraphicsBoundsServices services{
        LifecycleHost::release.invalidate,
        [](void *context, void *owner, MMPixelRect *window) {
            return static_cast<DocumentStorageHost *>(context)->Guard([&] {
                const auto hwnd = static_cast<PGraphicsObject>(owner)->Hwnd();
                if (hwnd == hNil)
                    return MM_GRAPHICS_NO_WINDOW;
                SystemRectangle rcs{};
                bool measured = false;
#ifdef KAUAI_SDL3
                if (KauaiSDL::Main().IsWindow(hwnd))
                {
                    rcs.right = KauaiSDL::Main().Width();
                    rcs.bottom = KauaiSDL::Main().Height();
                    measured = true;
                }
#endif
#ifdef WIN
                if (!measured)
                    measured = GetClientRect(hwnd, &rcs) != 0;
#endif
                if (!measured)
                {
                    Bug("Cannot measure graphics object's window");
                    return MM_GRAPHICS_WINDOW_UNAVAILABLE;
                }
                *window = CoreGraphicsRect(RC(rcs));
                return MM_GRAPHICS_WINDOW_BOUNDS;
            });
        },
        [](void *context, void *owner) {
            return static_cast<DocumentStorageHost *>(context)->Guard([&] {
                static_cast<PGraphicsObject>(owner)->_NewRc();
                return 1;
            });
        }};
    DocumentStorageHost host(nullptr);
    mm_graphics_tree_update_bounds(&_treeNode, &services, &host);
    host.Rethrow();
}

/***************************************************************************
    Return the previous sibling for the gob.
***************************************************************************/
PGraphicsObject GraphicsObject::PgobPrevSib(void)
{
    MMGraphicsTreeNode *previous;
    if (!mm_graphics_tree_previous(&_graphicsTree, &_treeNode, &previous))
    {
        Bug("corrupt gob tree");
        return pvNil;
    }
    return _ObjectForNode(previous);
}

/***************************************************************************
    Return the last child of the gob.
***************************************************************************/
PGraphicsObject GraphicsObject::PgobLastChild(void)
{
    return _ObjectForNode(mm_graphics_tree_last_child(&_treeNode));
}

/***************************************************************************
    Create a new MDI window and attach it to the gob.
***************************************************************************/
bool GraphicsObject::FCreateAndAttachMdi(PString pstnTitle)
{
    AssertThis(0);
    AssertPo(pstnTitle, 0);
    static const MMGraphicsMdiServices services{
        [](void *context, void *title, void **window) {
            return static_cast<DocumentStorageHost *>(context)->Guard([&] {
                *window = _HwndNewMdi(static_cast<PString>(title));
                return *window ? 1 : 0;
            });
        },
        [](void *window) { _DestroyHwnd(static_cast<CoreNative::WindowHandle>(window)); }};
    DocumentStorageHost host(nullptr);
    const auto result = mm_graphics_window_open_mdi(&_treeNode, pstnTitle, &_windowServices, &services, &host);
    host.Rethrow();
    if (result > 0)
        AssertThis(0);
    return result > 0;
}

/***************************************************************************
    Static method: find the currently active MDI gob.
***************************************************************************/
PGraphicsObject GraphicsObject::PgobMdiActive(void)
{
    CoreNative::WindowHandle hwnd;

    if (hNil == (hwnd = HwndMdiActive()))
        return pvNil;
    return PgobFromHwnd(hwnd);
}

/***************************************************************************
    Static method: find the first gob of the given class in the screen's gob
    tree.
***************************************************************************/
PGraphicsObject GraphicsObject::PgobFromClsScr(long cls)
{
    const auto screen = PgobScreen();
    return screen ? screen->PgobFromCls(cls) : pvNil;
}

PGraphicsObject GraphicsObject::_FindByClass(long cls, MMGraphicsSearchScope scope)
{
    AssertThis(0);
    const auto matches = [](const MMGraphicsTreeNode *node, void *key) -> int {
        return _ObjectForNode(node)->FIs(*static_cast<const long *>(key));
    };
    return _ObjectForNode(mm_graphics_tree_find(&_treeNode, scope, matches, &cls));
}

/***************************************************************************
    Find a gob in this gob's subtree that is of the given class.
***************************************************************************/
PGraphicsObject GraphicsObject::PgobFromCls(long cls)
{
    return _FindByClass(cls, MM_GRAPHICS_SEARCH_SUBTREE);
}

/***************************************************************************
    Find a direct child of this gob of the given class.
***************************************************************************/
PGraphicsObject GraphicsObject::PgobChildFromCls(long cls)
{
    return _FindByClass(cls, MM_GRAPHICS_SEARCH_CHILDREN);
}

/***************************************************************************
    Find a gob of the given class in the parent chain of this gob.
***************************************************************************/
PGraphicsObject GraphicsObject::PgobParFromCls(long cls)
{
    return _FindByClass(cls, MM_GRAPHICS_SEARCH_PARENTS);
}

/***************************************************************************
    Static method: find the first gob with the given hid in the screen's gob
    tree.
***************************************************************************/
PGraphicsObject GraphicsObject::PgobFromHidScr(long hid)
{
    Assert(hid != hidNil, "nil hid");
    const auto screen = PgobScreen();
    return screen ? screen->PgobFromHid(hid) : pvNil;
}

PGraphicsObject GraphicsObject::_FindByHid(long hid, MMGraphicsSearchScope scope)
{
    AssertThis(0);
    const auto matches = [](const MMGraphicsTreeNode *node, void *key) -> int {
        return _ObjectForNode(node)->Hid() == *static_cast<const long *>(key);
    };
    return _ObjectForNode(mm_graphics_tree_find(&_treeNode, scope, matches, &hid));
}

/***************************************************************************
    Find a gob in this gobs subtree having the given hid.
***************************************************************************/
PGraphicsObject GraphicsObject::PgobFromHid(long hid)
{
    return _FindByHid(hid, MM_GRAPHICS_SEARCH_SUBTREE);
}

/***************************************************************************
    Find a direct child of this gob having the given hid.
***************************************************************************/
PGraphicsObject GraphicsObject::PgobChildFromHid(long hid)
{
    return _FindByHid(hid, MM_GRAPHICS_SEARCH_CHILDREN);
}

/***************************************************************************
    Find a gob with the given hid in the parent chain of this gob.
***************************************************************************/
PGraphicsObject GraphicsObject::PgobParFromHid(long hid)
{
    return _FindByHid(hid, MM_GRAPHICS_SEARCH_PARENTS);
}

/***************************************************************************
    Find a gob in this gobs subtree having the given gob run-time id.
***************************************************************************/
PGraphicsObject GraphicsObject::PgobFromGrid(long grid)
{
    AssertThis(0);
    return _ObjectForNode(mm_graphics_tree_find_grid(&_treeNode, grid));
}

/***************************************************************************
    Handles a close command.
***************************************************************************/
bool GraphicsObject::FCmdCloseWnd(PCommand pcmd)
{
    AssertThis(0);
    Release();
    return fTrue;
}

/***************************************************************************
    Handles a mouse track command.
***************************************************************************/
bool GraphicsObject::FCmdTrackMouse(PCMD_MOUSE pcmd)
{
    AssertThis(0);
    return fTrue;
}

/***************************************************************************
    Command function to handle a key stroke.
***************************************************************************/
bool GraphicsObject::FCmdKey(PCMD_KEY pcmd)
{
    return fFalse;
}

/***************************************************************************
    Command function to handle a bad key command (sent by a child to
    its parent).
***************************************************************************/
bool GraphicsObject::FCmdBadKey(PCMD_BADKEY pcmd)
{
    return fFalse;
}

/***************************************************************************
    Do selection idle processing.  Make sure the selection is on or off
    according to rglw[0] (non-zero means on) and set rglw[0] to false.
    Always return false.
***************************************************************************/
bool GraphicsObject::FCmdSelIdle(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    return fFalse;
}

/***************************************************************************
    Activate the selection.  Default does nothing.
***************************************************************************/
bool GraphicsObject::FCmdActivateSel(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    return fFalse;
}

/***************************************************************************
    The mouse moved in this GraphicsObject, set the cursor.
***************************************************************************/
bool GraphicsObject::FCmdMouseMove(PCMD_MOUSE pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    vpappb->SetCurs(_pcurs);
    return fTrue;
}

/***************************************************************************
    Drag the rectangle, restricting to [zpMin, zpLim).  While zp is in
    [zpMinActive, zpLimActive), the bar is filled with solid invert, otherwise
    with patterned (50%) invert.
***************************************************************************/
long GraphicsObject::ZpDragRc(RC *prc, bool fVert, long zp, long zpMin, long zpLim, long zpMinActive, long zpLimActive)
{
    RC rcBound, rcActive;
    PT pt, dpt;
    bool fActive, fActiveNew, fDown;
    GraphicsEnvironment gnv(this);

    if (fVert)
    {
        pt.xp = 0;
        pt.yp = zp;
        rcBound.Set(0, zpMin, 1, zpLim);
        rcActive.Set(0, zpMinActive, 1, zpLimActive);
    }
    else
    {
        pt.xp = zp;
        pt.yp = 0;
        rcBound.Set(zpMin, 0, zpLim, 1);
        rcActive.Set(zpMinActive, 0, zpLimActive, 1);
    }

    // draw the initial bar
    fActive = rcActive.FPtIn(pt.xp, pt.yp);
    if (fActive)
        gnv.FillRc(prc, kacrInvert);
    else
        gnv.FillRcApt(prc, &vaptGray, kacrInvert, kacrClear);

    for (;;)
    {
        GetPtMouse(&dpt, &fDown);
        if (!fDown)
            break;

        // pin the pt to rcBound
        rcBound.PinPt(&dpt);
        Assert(dpt.xp == 0 || dpt.yp == 0, "bad pinned point");
        if (pt == dpt)
            continue;

        // move the bar
        fActiveNew = rcActive.FPtIn(dpt.xp, dpt.yp);
        dpt -= pt;
        if (FPure(fActive) == FPure(fActiveNew))
        {
            // invert the two pieces of the difference between
            // the new and old rectangles
            RC rc1, rc2;
            long dzp;

            rc1 = *prc;
            if (fVert)
                rc1.Transform(fptTranspose);
            rc2 = rc1;
            Assert(dpt.xp == 0 || dpt.yp == 0, "bad pinned point");
            dzp = dpt.xp + dpt.yp;
            rc1.Offset(dzp, 0);
            if (dzp < 0)
                SortLw(&rc1.xpRight, &rc2.xpLeft);
            else
                SortLw(&rc2.xpRight, &rc1.xpLeft);
            if (fVert)
            {
                rc1.Transform(fptTranspose);
                rc2.Transform(fptTranspose);
            }
            if (fActive)
            {
                gnv.FillRc(&rc1, kacrInvert);
                gnv.FillRc(&rc2, kacrInvert);
            }
            else
            {
                gnv.FillRcApt(&rc1, &vaptGray, kacrInvert, kacrClear);
                gnv.FillRcApt(&rc2, &vaptGray, kacrInvert, kacrClear);
            }
            *prc += dpt;
        }
        else if (fActive)
        {
            // just draw the two
            gnv.FillRc(prc, kacrInvert);
            *prc += dpt;
            gnv.FillRcApt(prc, &vaptGray, kacrInvert, kacrClear);
        }
        else
        {
            // just draw the two
            gnv.FillRcApt(prc, &vaptGray, kacrInvert, kacrClear);
            *prc += dpt;
            gnv.FillRc(prc, kacrInvert);
        }
        fActive = fActiveNew;
        pt += dpt;
    }

    // erase the current bar
    if (fActive)
        gnv.FillRc(prc, kacrInvert);
    else
        gnv.FillRcApt(prc, &vaptGray, kacrInvert, kacrClear);
    return fVert ? pt.yp : pt.xp;
}

/***************************************************************************
    Set the cursor for this GraphicsObject to pcurs.
***************************************************************************/
void GraphicsObject::SetCurs(PCursor pcurs)
{
    AssertThis(0);
    AssertNilOrPo(pcurs, 0);

    SwapVars(&pcurs, &_pcurs);
    if (pvNil != _pcurs)
        _pcurs->AddRef();
    ReleasePpo(&pcurs);
}

/***************************************************************************
    Set the cursor for this GraphicsObject as indicated.
***************************************************************************/
void GraphicsObject::SetCursCno(PResourceCache prca, ChunkNumber cno)
{
    AssertPo(prca, 0);
    PCursor pcurs;

    if (pvNil == (pcurs = (PCursor)prca->PbacoFetch(kctgCursor, cno, Cursor::FReadCurs)))
    {
        Warn("cursor not found");
        return;
    }
    SetCurs(pcurs);
    ReleasePpo(&pcurs);
}

/***************************************************************************
    Return the address of the variable list belonging to this gob.  When the
    gob is freed, the pointer is no longer valid.
***************************************************************************/
MMScriptVariables *GraphicsObject::ScriptVariables(void)
{
    AssertThis(0);
    return &_scriptVariables;
}

/***************************************************************************
    Put up a tool tip if this GraphicsObject has one.
***************************************************************************/
bool GraphicsObject::FEnsureToolTip(PGraphicsObject *ppgobCurTip, long xpMouse, long ypMouse)
{
    AssertThis(0);
    AssertVarMem(ppgobCurTip);
    AssertNilOrPo(*ppgobCurTip, 0);

    return fFalse;
}

/***************************************************************************
    Return the state of the GraphicsObject. Must be non-zero.
***************************************************************************/
long GraphicsObject::LwState(void)
{
    AssertThis(0);
    return 1;
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of the GraphicsObject.
***************************************************************************/
void GraphicsObject::AssertValid(LegacyUlong grf)
{
    GraphicsObject_PAR::AssertValid(0);
    if (hNil != Hwnd())
    {
        Assert(0 == _CurrentBounds().left && 0 == _CurrentBounds().top, "window-based gob starts away from (0, 0)");
    }
    if (pvNil != Pgpt())
    {
        AssertPo(Pgpt(), 0);
    }
}

/***************************************************************************
    Mark memory referenced by the gob.
***************************************************************************/
void GraphicsObject::MarkMem(void)
{
    AssertValid(0);
    GraphicsObject_PAR::MarkMem();
    MarkMemObj(Pgpt());
    MarkPv(_scriptVariables.storage.buffers[0].data);
}

/***************************************************************************
    Mark memory for this gob and all descendent gobs.
***************************************************************************/
void GraphicsObject::MarkGobTree(void)
{
    GraphicsObjectTreeEnumerator gte;
    PGraphicsObject pgob;
    ulong grfgte;

    gte.Init(this, fgteNil);
    while (gte.FNextGob(&pgob, &grfgte, fgteNil))
    {
        if (grfgte & fgtePre)
            pgob->MarkMem();
    }
}
#endif // DEBUG

/***************************************************************************
    Constructor for a GraphicsObject tree enumerator.
***************************************************************************/
GraphicsObjectTreeEnumerator::GraphicsObjectTreeEnumerator(void)
{
    mm_tree_walk_init(&_tree, nullptr, 0);
}

/***************************************************************************
    Initialize a GraphicsObject tree enumerator.
***************************************************************************/
void GraphicsObjectTreeEnumerator::Init(PGraphicsObject pgob, ulong grfgte)
{
    mm_tree_walk_init(&_tree, pgob, (grfgte & fgteBackToFront) != 0);
}

/***************************************************************************
    Goes to the next node in the sub tree being enumerated.  Returns false
    iff the enumeration is done.
***************************************************************************/
bool GraphicsObjectTreeEnumerator::FNextGob(PGraphicsObject *ppgob, ulong *pgrfgteOut, ulong grfgte)
{
    static const MMTreeWalkLinks links{
        [](void *node, int backwards) -> void * {
            const auto gob = static_cast<PGraphicsObject>(node);
            return backwards ? gob->PgobLastChild() : gob->PgobFirstChild();
        },
        [](void *node, int backwards) -> void * {
            const auto gob = static_cast<PGraphicsObject>(node);
            return backwards ? gob->PgobPrevSib() : gob->PgobNextSib();
        },
        [](void *node) -> void * { return static_cast<PGraphicsObject>(node)->PgobPar(); }};
    static_assert((MM_TREE_WALK_PRE << 3) == fgtePre && (MM_TREE_WALK_POST << 3) == fgtePost &&
                      (MM_TREE_WALK_ROOT << 3) == fgteRoot,
                  "Graphics tree visit flags");
    void *node;
    MMU32 flags;
    const auto found = mm_tree_walk_next(&_tree, &links, &node, &flags,
                                         (grfgte & fgteSkipToSib) ? MM_TREE_WALK_SKIP : 0);
    *pgrfgteOut = flags << 3;
    if (found)
        *ppgob = static_cast<PGraphicsObject>(node);
    return found != 0;
}
