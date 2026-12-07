/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************
    Author: ShonK
    Project: Kauai
    Reviewed:
    Copyright (c) Microsoft Corporation

    Common base application class methods.

***************************************************************************/
#include <exception>
#ifdef KAUAI_SDL3
#include <cstdlib>
#include <cstring>
#include "sdl_host.h"
#include "sdl_sound.h"
#include "midi_sdl.h"
#endif
#include "frame.h"
#include "clipboard_view_host.h"
#include "cmd_hooks.h"
#include "document_storage_host.h"
#include "mm/audioman.h"
#ifdef KAUAI_SDL3
#include "sdl_studio.h"
#endif
ASSERTNAME

PApplicationBase vpappb;
PSoundManager vpsndm;

// basic commands common to most apps
BEGIN_CMD_MAP(ApplicationBase, CommandHandler)
ON_CID_GEN(cidQuit, &ApplicationBase::FCmdQuit, pvNil)
ON_CID_GEN(cidShowClipboard, &ApplicationBase::FCmdShowClipboard, &ApplicationBase::FEnableAppCmd)
ON_CID_GEN(cidChooseWnd, &ApplicationBase::FCmdChooseWnd, &ApplicationBase::FEnableAppCmd)
#ifdef MAC
ON_CID_GEN(cidOpenDA, &ApplicationBase::FCmdOpenDA, pvNil)
#endif // MAC
ON_CID_GEN(cidIdle, &ApplicationBase::FCmdIdle, pvNil)
ON_CID_GEN(cidEndModal, &ApplicationBase::FCmdEndModal, pvNil)
END_CMD_MAP_NIL()

RTCLASS(ApplicationBase)

struct ApplicationBase::ModalHost
{
    PApplicationBase app;
    std::exception_ptr error;
    PCommandHandler buried = nullptr;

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

    static const MMAppModalServices services;
};

const MMAppModalServices ApplicationBase::ModalHost::services{
    [](void *, MMAppModalFrame *frame) {
        *frame = {vpcex, vpusac, vpusac->LuScale(), 0};
    },
    [](void *context, void *requested, void **commands) {
        return static_cast<ModalHost *>(context)->Call([&] {
            auto manager = static_cast<PCommandExecutionManager>(requested);
            if (manager)
                manager->AddRef();
            else
                manager = GuiCommandExecutionManager::PgcexNew(20, 20);
            *commands = manager;
            return manager != nullptr;
        });
    },
    [](void *context, void **clock) {
        return static_cast<ModalHost *>(context)->Call([&] {
            *clock = NewObj UniversalScalableApplicationClock;
            return *clock != nullptr;
        });
    },
    [](void *context, void *commands) {
        return static_cast<ModalHost *>(context)->Call(
            [&] { return static_cast<PCommandExecutionManager>(commands)->FAddCmh(vpappb, kcmhlAppb); });
    },
    [](void *context, void *commands) {
        return static_cast<ModalHost *>(context)->Call([&] {
            static_cast<PCommandExecutionManager>(commands)->RemoveCmh(vpappb, kcmhlAppb);
            return 1;
        });
    },
    [](void *context, void *commands, int suspend) {
        return static_cast<ModalHost *>(context)->Call([&] {
            static_cast<PCommandExecutionManager>(commands)->Suspend(suspend != 0);
            return 1;
        });
    },
    [](void *context, void *clock, MMU32 scale) {
        return static_cast<ModalHost *>(context)->Call([&] {
            static_cast<PUniversalScalableApplicationClock>(clock)->Scale(scale);
            return 1;
        });
    },
    [](void *, void *commands) { vpcex = static_cast<PCommandExecutionManager>(commands); },
    [](void *, void *clock) { vpusac = static_cast<PUniversalScalableApplicationClock>(clock); },
    [](void *context, void *commands) {
        return static_cast<ModalHost *>(context)->Call([&] {
            static_cast<PCommandExecutionManager>(commands)->Release();
            return 1;
        });
    },
    [](void *context, void *clock) {
        return static_cast<ModalHost *>(context)->Call([&] {
            static_cast<PUniversalScalableApplicationClock>(clock)->Release();
            return 1;
        });
    }};

/***************************************************************************
    Constructor for the app class.  Assumes that the block is initially
    zeroed.  This implies that the block has to either be allocated
    (using NewObj) or a global.
***************************************************************************/
ApplicationBase::ApplicationBase(void) : CommandHandler(khidApp)
{
    AssertBaseThis(0);

    const auto allocator = Group::CollectionAllocator();
    AssertDo(mm_app_modal_init(&_modal, &allocator, Debug(1 +) 0), "invalid modal context allocator");
    vpappb = this;
    Debug(_fCheckForLostMem = fTrue;) _onnDefFixed = _onnDefVariable = onnNil;

    AssertThis(0);
}

/***************************************************************************
    Release saved modal contexts during app destruction.
***************************************************************************/
ApplicationBase::~ApplicationBase(void)
{
    ModalHost host{this, {}};
    mm_app_modal_dispose(&_modal, &host.services, &host);
    vpappb = pvNil;
}

/***************************************************************************
    Calls _FInit and if successful, calls _Loop then _CleanUp.
***************************************************************************/
void ApplicationBase::Run(ulong grfapp, ulong grfgob, long ginDef)
{
    AssertThis(0);

    if (_FInit(grfapp, grfgob, ginDef))
        _Loop();

    _CleanUp();
}

/***************************************************************************
    Quit routine.  May or may not initiate the quit sequence (depending
    on user input).
***************************************************************************/
void ApplicationBase::Quit(bool fForce)
{
    AssertThis(0);

    if (_fQuit || DocumentBase::FQueryCloseAll(fForce ? fdocForceClose : fdocNil) || fForce)
    {
        _fQuit = fTrue;
    }
}

/***************************************************************************
    Return a default app name.
***************************************************************************/
void ApplicationBase::GetStnAppName(PString pstn)
{
    AssertThis(0);
    AssertPo(pstn, 0);

    *pstn = PszLit("Generic");
}

/***************************************************************************
    Sets the cursor. Increments the reference count on the cursor. If
    fLongOp is true, the cursor will get used as the wait cursor, but
    won't necessarily be displayed immediately.
***************************************************************************/
void ApplicationBase::SetCurs(PCursor pcurs, bool fLongOp)
{
    AssertThis(0);
    AssertNilOrPo(pcurs, 0);

    PCursor *ppcurs = fLongOp ? &_pcursWait : &_pcurs;

    if (*ppcurs == pcurs)
        return;

    SwapVars(ppcurs, &pcurs);
    if (pvNil != *ppcurs)
        (*ppcurs)->AddRef();

    // set the new one before we release the old one.
    RefreshCurs();
    ReleasePpo(&pcurs);
}

/***************************************************************************
    Set the indicated cursor as the current one.
***************************************************************************/
void ApplicationBase::SetCursCno(PResourceCache prca, ChunkNumber cno, bool fLongOp)
{
    AssertThis(0);
    AssertPo(prca, 0);

    PCursor pcurs;

    if (pvNil == (pcurs = (PCursor)prca->PbacoFetch(kctgCursor, cno, Cursor::FReadCurs)))
    {
        Warn("cursor not found");
        return;
    }
    SetCurs(pcurs, fLongOp);
    ReleasePpo(&pcurs);
}

/***************************************************************************
    Make sure the current cursor is being used by the system.
***************************************************************************/
void ApplicationBase::RefreshCurs(void)
{
    AssertThis(0);

    const auto cursor = mm_app_modal_cursor(&_modal, _pcurs, _pcursWait);

    if (pvNil != cursor.custom)
        static_cast<PCursor>(cursor.custom)->Set();
    else
    {
#ifdef KAUAI_SDL3
        KauaiSDL::Main().SetSystemCursor(cursor.wait != 0);
#elif defined(WIN)
        SetCursor(LoadCursor(hNil, cursor.wait ? IDC_WAIT : IDC_ARROW));
#endif // WIN
#if defined(MAC) && !defined(KAUAI_SDL3)
        HCURS hcurs;

        if (cursor.wait && hNil != (hcurs = GetCursor(watchCursor)))
            SetCursor(*hcurs);
        else
            SetCursor(&qd.arrow);
#endif // MAC
    }
}

/***************************************************************************
    Starting a long operation, put up the wait cursor.
***************************************************************************/
void ApplicationBase::BeginLongOp(void)
{
    AssertThis(0);

    if (mm_app_modal_begin_long_operation(&_modal))
        RefreshCurs();
}

/***************************************************************************
    Done with a long operation. Decrement the long op count and if it
    becomes zero, use the normal cursor. If fAll is true, set the
    long op count to 0.
***************************************************************************/
void ApplicationBase::EndLongOp(bool fAll)
{
    AssertThis(0);

    if (mm_app_modal_end_long_operation(&_modal, fAll))
        RefreshCurs();
}

/***************************************************************************
    Get the current cursor/modifier state.  If fAsync is set, the key state
    returned is the actual current values at the hardware level, ie, not
    synchronized with the command stream.
***************************************************************************/
ulong ApplicationBase::GrfcustCur(bool fAsync)
{
    AssertThis(0);

#ifdef KAUAI_SDL3
    if (KauaiSDL::Main().Active())
    {
        const auto mods = KauaiSDL::Main().Modifiers();
        float x, y; bool down;
        KauaiSDL::Main().Mouse(x, y, down);
        _grfcust &= ~kgrfcustUser;
        if (mods & KauaiSDL::shift) _grfcust |= fcustShift;
        if (mods & KauaiSDL::control) _grfcust |= fcustCmd;
        if (mods & KauaiSDL::alt) _grfcust |= fcustOption;
        if (down) _grfcust |= fcustMouse;
        return _grfcust;
    }
#endif
#ifdef WIN

    auto pfnT = fAsync ? GetAsyncKeyState : GetKeyState;
    _grfcust &= ~kgrfcustUser;
    if (pfnT(VK_CONTROL) < 0)
        _grfcust |= fcustCmd;
    if (pfnT(VK_SHIFT) < 0)
        _grfcust |= fcustShift;
    if (pfnT(VK_MENU) < 0)
        _grfcust |= fcustOption;
    if (pfnT(VK_LBUTTON) < 0)
        _grfcust |= fcustMouse;
#endif // WIN
#ifdef MAC
    Assert(!fAsync, "Unimplemented code"); // REVIEW shonk: Mac: implement
#endif                                     // MAC

    return _grfcust;
}

/***************************************************************************
    Modify the current cursor/modifier state.  Doesn't affect the key
    states or mouse state.
***************************************************************************/
void ApplicationBase::ModifyGrfcust(ulong grfcustOr, ulong grfcustXor)
{
    AssertThis(0);

    grfcustOr &= ~kgrfcustUser;
    grfcustXor &= ~kgrfcustUser;

    _grfcust |= grfcustOr;
    _grfcust ^= grfcustXor;
}

/***************************************************************************
    Hide the cursor
***************************************************************************/
void ApplicationBase::HideCurs(void)
{
    AssertThis(0);

#ifdef KAUAI_SDL3
    if (++_cactSDLHide == 1)
        KauaiSDL::Main().SetCursorVisible(false);
#else
    MacWin(HideCursor(), ShowCursor(fFalse));
#endif
}

/***************************************************************************
    Show the cursor
***************************************************************************/
void ApplicationBase::ShowCurs(void)
{
    AssertThis(0);

#ifdef KAUAI_SDL3
    if (_cactSDLHide > 0 && --_cactSDLHide == 0)
        KauaiSDL::Main().SetCursorVisible(true);
#else
    MacWin(ShowCursor(), ShowCursor(fTrue));
#endif
}

/***************************************************************************
    Warp the cursor to (xpScreen, ypScreen)
***************************************************************************/
void ApplicationBase::PositionCurs(long xpScreen, long ypScreen)
{
    AssertThis(0);

    // REVIEW shonk: implement on Mac
#ifdef KAUAI_SDL3
    KauaiSDL::Main().WarpPointerGlobal(static_cast<float>(xpScreen), static_cast<float>(ypScreen));
#else
    MacWin(RawRtn(), SetCursorPos(xpScreen, ypScreen));
#endif
}

void ApplicationBase::PositionCurs(PGraphicsObject gob, long x, long y)
{
    AssertPo(gob, 0);
    PT point(x, y);
#ifdef KAUAI_SDL3
    if (KauaiSDL::Main().Active())
    {
        gob->MapPt(&point, cooLocal, cooHwnd);
        KauaiSDL::Main().WarpPointer(point.xp, point.yp);
        return;
    }
#endif
    gob->MapPt(&point, cooLocal, cooGlobal);
    PositionCurs(point.xp, point.yp);
}

void ApplicationBase::ConfineCurs(PGraphicsObject gob)
{
#ifdef KAUAI_SDL3
    if (KauaiSDL::Main().Active())
    {
        KauaiSDL::Main().ConfinePointer(gob != nullptr);
        return;
    }
#endif
#ifdef WIN
    RECT rectangle;
    if (gob)
    {
        if (GetWindowRect(gob->HwndContainer(), &rectangle))
            ClipCursor(&rectangle);
    }
    else
        ClipCursor(nullptr);
#endif
}
#ifdef KAUAI_SDL3
void ApplicationBase::SetSlowKeyRepeat(bool slow)
{
    KauaiSDL::Main().SetSlowKeyRepeat(slow);
}
#endif

/***************************************************************************
    Return the default variable pitch font.
***************************************************************************/
long ApplicationBase::OnnDefVariable(void)
{
    AssertThis(0);

    if (_onnDefVariable == onnNil)
    {
        String stn;

        stn = MacWin(PszLit("New York"), PszLit("Times New Roman"));
        if (!vntl.FGetOnn(&stn, &_onnDefVariable))
            _onnDefVariable = vntl.OnnSystem();
    }
    return _onnDefVariable;
}

/***************************************************************************
    Return the default fixed pitch font.
***************************************************************************/
long ApplicationBase::OnnDefFixed(void)
{
    AssertThis(0);

    if (_onnDefFixed == onnNil)
    {
        String stn;

        stn = MacWin(PszLit("Courier"), PszLit("Courier New"));
        if (!vntl.FGetOnn(&stn, &_onnDefFixed))
        {
            // just use the first fixed pitch font
            for (_onnDefFixed = 0;; _onnDefFixed++)
            {
                if (_onnDefFixed >= vntl.OnnMac())
                {
                    _onnDefFixed = vntl.OnnSystem();
                    break;
                }
                if (vntl.FFixedPitch(_onnDefFixed))
                    break;
            }
        }
    }

    return _onnDefFixed;
}

/***************************************************************************
    Static method to return the default text size.
    REVIEW shonk: DypTextDef: what's the right way to do this?
***************************************************************************/
long ApplicationBase::DypTextDef(void)
{
    AssertThis(0);

    return 12;
}

/***************************************************************************
    Quit the app (don't force it).
***************************************************************************/
bool ApplicationBase::FCmdQuit(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    Quit(fFalse);
    return fTrue;
}

/***************************************************************************
    Open a window onto the clipboard, if it exists.
***************************************************************************/
bool ApplicationBase::FCmdShowClipboard(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    vpclip->Show();
    return fTrue;
}

/***************************************************************************
    Handles an idle command.
***************************************************************************/
bool ApplicationBase::FCmdIdle(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    static long _cactIdle = 0;
    PGraphicsObject pgob;

    if (_fQuit)
        return fFalse;

    ++_cactIdle;

#ifdef DEBUG
    if ((_cactIdle & 0x00FF) == 0 && _fCheckForLostMem && _modal.loop_depth <= 0)
    {
        UnmarkAllMem();
        UnmarkAllObjs();
        MarkMem();     // marks all frame-work memory
        MarkUtilMem(); // marks all util memory
        AssertUnmarkedObjs();
        AssertUnmarkedMem();
    }
#endif // DEBUG

    if ((_cactIdle & 0x0F) == 1 && pvNil != (pgob = GraphicsObject::PgobScreen()))
    {
        // check to see if the mouse moved
        PT pt;
        bool fDown;
        ulong grfcust;
        CMD_MOUSE cmd;

        pgob->GetPtMouse(&pt, &fDown);
        if (fDown)
            return fTrue;

#ifdef KAUAI_SDL3
        pgob = KauaiSDL::Main().PointerInside() ? pgob->PgobFromPt(pt.xp, pt.yp, &pt) : nullptr;
#else
        pgob->MapPt(&pt, cooLocal, cooGlobal);
        pgob = GraphicsObject::PgobFromPtGlobal(pt.xp, pt.yp, &pt);
#endif
        grfcust = GrfcustCur();
        if (pgob != _pgobMouse || pt.xp != _xpMouse || pt.yp != _ypMouse || _grfcustMouse != grfcust)
        {
            if (_pgobMouse != pgob)
            {
                _tsMouse = 0;
                _cactMouse = 0;
                if (pvNil != _pgobMouse)
                {
                    AssertPo(_pgobMouse, 0);
                    vpcex->EnqueueCid(cidRollOff, _pgobMouse);
                    _TakeDownToolTip();
                }
                _tsMouseEnter = TsCurrent();
                _pgobMouse = pgob;
            }
            _xpMouse = pt.xp;
            _ypMouse = pt.yp;
            _grfcustMouse = grfcust;

            ClearPb(&cmd, size(cmd));
            cmd.cid = cidMouseMove;
            cmd.pcmh = pgob;
            cmd.xp = pt.xp;
            cmd.yp = pt.yp;
            cmd.grfcust = grfcust;
            vpcex->EnqueueCmd((PCommand)&cmd);
        }

        // adjust tool tips
        if (pvNil != _pgobMouse && (_fToolTip || TsCurrent() - _tsMouseEnter > _dtsToolTip))
        {
            _EnsureToolTip();
        }
    }

    // Flush the sound manager occasionally to free up idle memory
    if (pvNil != vpsndm && (_cactIdle & 0x003F) == 3)
        vpsndm->Flush();

    return fTrue;
}

/***************************************************************************
    Make sure no tool tip is up.
***************************************************************************/
void ApplicationBase::_TakeDownToolTip(void)
{
    AssertThis(0);
    PGraphicsObject pgob;

    if (pvNil != (pgob = GraphicsObject::PgobFromHidScr(khidToolTip)))
    {
        if (pgob == _pgobMouse)
        {
            Bug("how did a tooltip become _pgobMouse???");
            _pgobMouse = pvNil;
        }
        ReleasePpo(&pgob);
        _pgobToolTipTarget = pvNil;
    }
}

/***************************************************************************
    Make sure a tool tip is up, if the current gob wants one.
***************************************************************************/
void ApplicationBase::_EnsureToolTip(void)
{
    AssertThis(0);
    PGraphicsObject pgob;

    if (pvNil == _pgobMouse)
        return;

    if (_pgobToolTipTarget == _pgobMouse)
        return;

    pgob = GraphicsObject::PgobFromHidScr(khidToolTip);
    _fToolTip = FPure(_pgobMouse->FEnsureToolTip(&pgob, _xpMouse, _ypMouse));
    if (!_fToolTip)
    {
        ReleasePpo(&pgob);
        _pgobToolTipTarget = pvNil;
    }
    else
        _pgobToolTipTarget = _pgobMouse;
}

/***************************************************************************
    Take down any existing tool tip and resest tool tip timing.
***************************************************************************/
void ApplicationBase::ResetToolTip(void)
{
    AssertThis(0);

    _TakeDownToolTip();
    _fToolTip = fFalse;
    _tsMouseEnter = TsCurrent();
}

/***************************************************************************
    Enable app level commands
***************************************************************************/
bool ApplicationBase::FEnableAppCmd(PCommand pcmd, ulong *pgrfeds)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    AssertVarMem(pgrfeds);

    *pgrfeds = fedsEnable;
    switch (pcmd->cid)
    {
    case cidShowClipboard:
        if (vpclip->FDocIsClip(pvNil))
            goto LDisable;
        break;

    case cidChooseWnd:
        if ((CoreNative::WindowHandle)pcmd->rglw[0] == GraphicsObject::HwndMdiActive())
            *pgrfeds |= fedsCheck;
        else
            *pgrfeds |= fedsUncheck;
        break;

    default:
        BugVar("unhandled cid in FEnableAppCmd", &pcmd->cid);
    LDisable:
        *pgrfeds = fedsDisable;
        break;
    }

    return fTrue;
}

/***************************************************************************
    Respond to a cidChooseWnd command.
***************************************************************************/
bool ApplicationBase::FCmdChooseWnd(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    GraphicsObject::MakeHwndActive((CoreNative::WindowHandle)pcmd->rglw[0]);
    return fTrue;
}

/***************************************************************************
    Application initialization.
***************************************************************************/
/* Free-function adapters for the cmd_hooks seam (see cmd_hooks.h). C++03
   means we can't pass a non-capturing lambda directly as a function-pointer
   in all toolchain configs we still support, so go via free functions. */
static PCommandHandler _AppPcmhFromHidHook(LegacyLong hid)
{
    return (vpappb != pvNil) ? vpappb->PcmhFromHid(hid) : pvNil;
}
static void _AppBuryCmhHook(PCommandHandler pcmh)
{
    if (vpappb != pvNil)
        vpappb->BuryCmh(pcmh);
}

bool ApplicationBase::_FInit(ulong grfapp, ulong grfgob, long ginDef)
{
    AssertThis(0);

    _fOffscreen = FPure(grfapp & fappOffscreen);

#ifdef DEBUG
    if (!_FInitDebug())
        return fFalse;
#endif

    /* Wire the cmd-core seam so cmd.cpp's PcmhFromHid_Hook / BuryCmh_Hook
       resolve to the real ApplicationBase methods. Done before PcexNew so
       any HidUnique calls during CEM init see the real registry. */
    SetCmdHooks(&_AppPcmhFromHidHook, &_AppBuryCmhHook);

    /* Initialize the command dispatcher. Use the gui CEM subclass so
       _FGetKeyFromOs / _TGetTrackingMouseCmd / _BadModalCmd dispatch
       to the vpappb-coupled bodies in cmd_gui.cpp. */
    if (pvNil == (vpcex = GuiCommandExecutionManager::PgcexNew(20, 20)))
        return fFalse;

    // add the app as a handler (so it can catch menu commands)
    if (!vpcex->FAddCmh(vpappb, kcmhlAppb))
        return fFalse;

    // do OS specific initialization
    if (!_FInitOS())
        return fFalse;

    // Initialize the graphics stuff.
    if (!FInitGfx())
        return fFalse;

    // set up the menus
    if (!_FInitMenu())
        return fFalse;

    // initialize the screen gob
    if (!GraphicsObject::FInitScreen(grfgob, ginDef))
        return fFalse;

    // initialize sound functionality
    if (!_FInitSound(MM_AUDIOMAN_22M16))
        return fFalse;

    // import any external clipboard
    vpclip->Import();

    return fTrue;
}

/***************************************************************************
    Initialize the sound manager.  Default is to return true whether or not
    we could create the sound manager.
***************************************************************************/
bool ApplicationBase::_FInitSound(long wav)
{
    AssertBaseThis(0);
    PSoundDevice psndv;

    if (pvNil != vpsndm)
        return fTrue;

    // create the Sound manager
    if (pvNil == (vpsndm = SoundManager::PsndmNew()))
        return fTrue;

#ifdef KAUAI_SDL3
    if (pvNil != (psndv = KauaiAudio::NewWaveDevice()))
#else
    if (pvNil != (psndv = AudioManSoundDevice::PsdamNew(wav)))
#endif
    {
        vpsndm->FAddDevice(kctgWave, psndv);
        ReleasePpo(&psndv);
    }

    // create the midi playback device - use the stream one
#ifdef KAUAI_SDL3
    KauaiMidi::HostFactory midiFactory = KauaiMidi::CreateSDLStreamHost;
#ifdef WIN
    const auto midiProvider = std::getenv("KAUAI_MIDI_PROVIDER");
    if (midiProvider && !std::strcmp(midiProvider, "winmm"))
        midiFactory = KauaiMidi::CreateStreamHost;
#endif
    if (pvNil != (psndv = MidiStreamPlayer::PmdpsNew(midiFactory)))
#else
    if (pvNil != (psndv = MidiStreamPlayer::PmdpsNew()))
#endif
    {
        vpsndm->FAddDevice(kctgMidi, psndv);
        ReleasePpo(&psndv);
    }

    return fTrue;
}

/***************************************************************************
    Standard menu initialization.  Just loads menu number 128.
***************************************************************************/
bool ApplicationBase::_FInitMenu(void)
{
    AssertThis(0);

#if defined(KAUAI_SDL3) && !defined(WIN)
    // Native menu resources are not available on this host. Studio overrides
    // this method and builds its menus from the shared Kidspace resources.
    return fFalse;
#else
    return MenuBar::PmubNew(128) != pvNil;
#endif
}

/***************************************************************************
    Main program loop.
***************************************************************************/
void ApplicationBase::_Loop(void)
{
    AssertThis(0);

    EVT evt;
    Assert(chNil == 0 && vkNil == 0, "nil key events wrong");

    while (!_fQuit && (!_modal.ending || _modal.loop_depth <= 0))
    {
        // do top of the loop stuff
        TopOfLoop();

        // internal commands have priority
        if (vpcex->FDispatchNextCmd())
            continue;

        // handle system events
        if (_FGetNextEvt(&evt))
            _DispatchEvt(&evt);
        else
        {
            // nothing to do, so enqueue some idle commands
            vpcex->EnqueueCid(cidSelIdle, pvNil, pvNil, _fForeground);
            vpcex->EnqueueCid(cidIdle);
        }
    }
}

#if defined(WIN) && !defined(KAUAI_SDL3)
STDAPI_(int) DetectLeaks(BOOL fDebugOut, BOOL fMessageBox);
#endif // WIN

/***************************************************************************
    Clean up routine for the app base class.
***************************************************************************/
void ApplicationBase::_CleanUp(void)
{
    AssertThis(0);

    PSoundManager psndm;

    if (pvNil != vpsndm)
    {
        // do this so if we pop into the debugger, or whatever while releasing
        // vpsndm, we don't deactivate the sound manager.
        psndm = vpsndm;
        vpsndm = pvNil;
        // deactivate the sndm to release all devices
        psndm->Activate(fFalse);
        ReleasePpo(&psndm);
    }

#if defined(WIN) && !defined(KAUAI_SDL3)
#ifdef DEBUG
    // check for Audioman memory leaks
    DetectLeaks(fTrue, fFalse);
#endif // DEBUG
#endif // WIN

    GraphicsObject::ShutDown();
#ifdef KAUAI_SDL3
    _CloseSDLWindow();
#endif
    FileObject::ShutDown();
#ifdef WIN
    _ShutDownViewer();
#endif // WIN
}

/***************************************************************************
    Activate or deactivate the application.
***************************************************************************/
void ApplicationBase::_Activate(bool fActive)
{
    AssertThis(0);

    if (pvNil != vpsndm)
        vpsndm->Activate(fActive || _fBackgroundPlayback);
    _fForeground = FPure(fActive);
}

void ApplicationBase::SetBackgroundPlayback(bool enabled)
{
    _fBackgroundPlayback = enabled;
    if (vpsndm)
        vpsndm->Activate(FForeground() || enabled);
}

/***************************************************************************
    This gets called every time through the main app loop.
***************************************************************************/
void ApplicationBase::TopOfLoop(void)
{
    AssertThis(0);

#ifdef DEBUG
    if (_fRefresh)
    {
        // need to redraw all our windows - we ignored some paint
        // events while in an assert
        _fRefresh = fFalse;
        GraphicsObjectTreeEnumerator gte;
        PGraphicsObject pgob;
        ulong grfgte;

        gte.Init(GraphicsObject::PgobScreen(), fgteNil);
        while (gte.FNextGob(&pgob, &grfgte, fgteNil))
        {
            if ((grfgte & fgtePre) && pgob->Hwnd() != hNil)
                pgob->InvalRc(pvNil);
        }
    }
#endif // DEBUG

    // update any marked stuff
    UpdateMarked();
#ifdef KAUAI_SDL3
    KauaiSDLBridge::Present();
#endif

    // take down the wait cursor
    EndLongOp(fTrue);
}

/***************************************************************************
    Update the given window.  *prc is the bounding rectangle of the update
    region.
***************************************************************************/
void ApplicationBase::UpdateHwnd(CoreNative::WindowHandle hwnd, RC *prc, ulong grfapp)
{
    AssertThis(0);
    Assert(hNil != hwnd, "nil hwnd in UpdateHwnd");
    AssertVarMem(prc);

    PGraphicsObject pgob;
    PGraphicsPort pgpt = pvNil;

    if (pvNil == (pgob = GraphicsObject::PgobFromHwnd(hwnd)))
        return;

#ifdef DEBUG
    if (_fInAssert)
    {
        // don't do the update, just set _fRefresh so we'll invalidate
        // everything the next time thru the main loop.
        _fRefresh = fTrue;
        return;
    }
#endif // DEBUG

    if ((grfapp & fappOffscreen) || (_fOffscreen && !(grfapp & fappOnscreen)))
    {
        // do offscreen drawing
        pgpt = _PgptEnsure(prc);
    }

    // NOTE: technically we should map from hwnd to local coordinates
    // but they are the same for an hwnd based gob.
    pgob->DrawTree(pgpt, pvNil, prc, fgobUseVis);

    if (pvNil != pgpt)
    {
        // put the image on the screen
        GraphicsEnvironment gnv(pgob);
        GraphicsEnvironment gnvSrc(pgpt);

        gnv.CopyPixels(&gnvSrc, prc, prc);
    }
}

/***************************************************************************
    Map a handler id to a handler.
***************************************************************************/
PCommandHandler ApplicationBase::PcmhFromHid(long hid)
{
    AssertThis(0);
    PCommandHandler pcmh;

    switch (hid)
    {
    case hidNil:
        return pvNil;

    case khidApp:
        return this;
    }

    if (pvNil != (pcmh = Clock::PclokFromHid(hid)))
        return pcmh;
    return GraphicsObject::PgobFromHidScr(hid);
}

/***************************************************************************
    The command handler is dying - take it out of any lists it's in.
***************************************************************************/
void ApplicationBase::BuryCmh(PCommandHandler pcmh)
{
    AssertThis(0);

    // NOTE: don't do an AssertPo(pcmh, 0)!
    Assert(pvNil != pcmh, 0);

    if (pvNil != vpcex)
        vpcex->BuryCmh(pcmh);

    ModalHost host{this, {}, pcmh};
    mm_app_modal_visit(&_modal, [](void *context, const MMAppModalFrame *frame) {
        auto &host = *static_cast<ModalHost *>(context);
        return host.Call([&] {
            auto commands = static_cast<PCommandExecutionManager>(frame->commands);
            AssertPo(commands, 0);
            commands->BuryCmh(host.buried);
            return 1;
        });
    }, &host);
    host.Rethrow();

    Clock::BuryCmh(pcmh);
    if (pcmh == _pgobMouse)
    {
        _pgobMouse = pvNil;
        _TakeDownToolTip();
    }
}

/***************************************************************************
    Mark the rectangle for a fast update.  The rectangle is given in
    pgobCoo coordinates.  If prc is nil, the entire rectangle for pgobCoo
    is used.
***************************************************************************/
void ApplicationBase::MarkRc(RC *prc, PGraphicsObject pgobCoo)
{
    AssertThis(0);
    AssertNilOrVarMem(prc);
    AssertPo(pgobCoo, 0);

    _MarkRegnRc(pvNil, prc, pgobCoo);
}

/***************************************************************************
    Mark a region dirty.
***************************************************************************/
void ApplicationBase::MarkRegn(PRegion pregn, PGraphicsObject pgobCoo)
{
    AssertThis(0);
    AssertNilOrPo(pregn, 0);
    AssertPo(pgobCoo, 0);

    MarkRegion(pregn ? pregn->Geometry() : nullptr, pgobCoo);
}

void ApplicationBase::MarkRegion(const MMRegion *region, PGraphicsObject pgobCoo)
{
    _MarkRegnRc(region, nullptr, pgobCoo);
}

/***************************************************************************
    Mark the rectangle for a fast update.  The rectangle is given in
    pgobCoo coordinates.  If prc is nil, the entire rectangle for pgobCoo
    is used.
***************************************************************************/
void ApplicationBase::_MarkRegnRc(const MMRegion *region, RC *prc, PGraphicsObject pgobCoo)
{
    AssertThis(0);
    AssertNilOrVarMem(prc);
    AssertPo(pgobCoo, 0);

    MKRGN mkrgn;
    MMRegion translated;
    long imkrgn;
    RC rc;
    PT pt;
    CoreNative::WindowHandle hwnd;

    // get the offset
    pgobCoo->GetRc(&rc, cooHwnd);
    pt = rc.PtTopLeft();

    if (pvNil == prc)
    {
        if (!region)
        {
            // use the full rectangle for the GraphicsObject
            if (rc.FEmpty())
                return;
            prc = &rc;
        }
        else if (mm_region_empty(region))
            return;
    }
    else
    {
        // offset *prc to hwnd coordinates
        rc.OffsetCopy(prc, pt.xp, pt.yp);
        if (rc.FEmpty() && (!region || mm_region_empty(region)))
            return;
        prc = &rc;
    }

    // Translate a borrowed view to window coordinates for this union.
    if (region)
    {
        translated = *region;
        mm_region_offset(&translated, pt.xp, pt.yp);
    }
    hwnd = pgobCoo->HwndContainer();

    if (pvNil == _pglmkrgn)
    {
        if (pvNil == (_pglmkrgn = DynamicArray::PglNew(size(MKRGN))))
            goto LFail;
    }
    else
    {
        for (imkrgn = _pglmkrgn->IvMac(); imkrgn-- > 0;)
        {
            _pglmkrgn->Get(imkrgn, &mkrgn);
            if (mkrgn.hwnd == hwnd)
            {
                // already something marked dirty, union in the new stuff
                if (pvNil != prc && !mkrgn.pregn->FUnionRc(prc))
                    goto LFail;
                if (region && !mkrgn.pregn->FUnionGeometry(&translated))
                    goto LFail;
                return;
            }
        }
    }

    // create a new entry
    mkrgn.hwnd = hwnd;
    if (pvNil == (mkrgn.pregn = Region::PregnNew(prc)) || region && !mkrgn.pregn->FUnionGeometry(&translated) ||
        !_pglmkrgn->FPush(&mkrgn))
    {
        ReleasePpo(&mkrgn.pregn);
    LFail:
        Warn("marking failed");
        pgobCoo->InvalRc(pvNil, kginSysInval);
    }
}

/***************************************************************************
    Unmark the rectangle for a fast update.  The rectangle is given in
    pgobCoo coordinates.  If prc is nil, the entire rectangle for pgobCoo
    is used.
***************************************************************************/
void ApplicationBase::UnmarkRc(RC *prc, PGraphicsObject pgobCoo)
{
    AssertThis(0);
    AssertNilOrVarMem(prc);
    AssertPo(pgobCoo, 0);

    _UnmarkRegnRc(pvNil, prc, pgobCoo);
}

/***************************************************************************
    Mark a region clean.
***************************************************************************/
void ApplicationBase::UnmarkRegn(PRegion pregn, PGraphicsObject pgobCoo)
{
    AssertThis(0);
    AssertNilOrPo(pregn, 0);
    AssertPo(pgobCoo, 0);

    _UnmarkRegnRc(pregn, pvNil, pgobCoo);
}

/***************************************************************************
    Unmark the rectangle for a fast update.  The rectangle is given in
    pgobCoo coordinates.  If prc is nil, the entire rectangle for pgobCoo
    is used.
***************************************************************************/
void ApplicationBase::_UnmarkRegnRc(PRegion pregn, RC *prc, PGraphicsObject pgobCoo)
{
    AssertNilOrPo(pregn, 0);
    AssertNilOrVarMem(prc);
    AssertPo(pgobCoo, 0);

    MKRGN mkrgn;
    long imkrgn;
    RC rc;
    PT pt;
    CoreNative::WindowHandle hwnd;

    if (pvNil == _pglmkrgn || _pglmkrgn->IvMac() == 0)
        return;

    // get the mkrgn and imkrgn
    hwnd = pgobCoo->HwndContainer();
    for (imkrgn = _pglmkrgn->IvMac();;)
    {
        if (imkrgn-- <= 0)
            return;
        _pglmkrgn->Get(imkrgn, &mkrgn);
        if (mkrgn.hwnd == hwnd)
            break;
    }

    // get the offset
    pgobCoo->GetRc(&rc, cooHwnd);
    pt = rc.PtTopLeft();

    if (pvNil == prc)
    {
        if (pvNil == pregn)
        {
            // use the full rectangle for the GraphicsObject
            if (rc.FEmpty())
                return;
            prc = &rc;
        }
        else if (pregn->FEmpty())
            return;
    }
    else
    {
        // offset *prc to hwnd coordinates
        rc.OffsetCopy(prc, pt.xp, pt.yp);
        if (rc.FEmpty() && (pvNil == pregn || pregn->FEmpty()))
            return;
        prc = &rc;
    }

    if (pvNil != pregn)
    {
        pregn->Offset(pt.xp, pt.yp);
        mkrgn.pregn->FDiff(pregn);
        pregn->Offset(-pt.xp, -pt.yp);
    }
    if (pvNil != prc)
        mkrgn.pregn->FDiffRc(prc);

    if (mkrgn.pregn->FEmpty())
    {
        ReleasePpo(&mkrgn.pregn);
        _pglmkrgn->Delete(imkrgn);
    }
}

/***************************************************************************
    Get the bounding rectangle of any marked portion of the given hwnd.
***************************************************************************/
bool ApplicationBase::FGetMarkedRc(CoreNative::WindowHandle hwnd, RC *prc)
{
    AssertThis(0);
    Assert(hNil != hwnd, "bad hwnd");
    AssertVarMem(prc);

    MKRGN mkrgn;
    long imkrgn;

    if (pvNil != _pglmkrgn)
    {
        // get the mkrgn and imkrgn
        for (imkrgn = _pglmkrgn->IvMac(); imkrgn-- > 0;)
        {
            _pglmkrgn->Get(imkrgn, &mkrgn);
            if (mkrgn.hwnd == hwnd)
                return !mkrgn.pregn->FEmpty(prc);
        }
    }

    prc->Zero();
    return fFalse;
}

/***************************************************************************
    If there is a marked region for this CoreNative::WindowHandle, remove it from the list
    and invalidate it.  This is called when we get a system paint/update
    event.
***************************************************************************/
void ApplicationBase::InvalMarked(CoreNative::WindowHandle hwnd)
{
    AssertThis(0);
    Assert(hNil != hwnd, "bad hwnd");

    long imkrgn;
    MKRGN mkrgn;
    RC rc;
    SystemRectangle rcs;

    if (pvNil == _pglmkrgn)
        return;

    for (imkrgn = _pglmkrgn->IvMac(); imkrgn-- > 0;)
    {
        _pglmkrgn->Get(imkrgn, &mkrgn);
        if (mkrgn.hwnd == hwnd)
        {
            if (!mkrgn.pregn->FEmpty(&rc))
            {
                rcs = SystemRectangle(rc);
                InvalHwndRcs(hwnd, &rcs);
            }
            ReleasePpo(&mkrgn.pregn);
            _pglmkrgn->Delete(imkrgn);
        }
    }
}

/***************************************************************************
    Update all marked regions.
***************************************************************************/
void ApplicationBase::UpdateMarked(void)
{
    AssertThis(0);

    MKRGN mkrgn;
    PGraphicsObject pgob;

    if (pvNil == _pglmkrgn)
        return;

    while (_pglmkrgn->FPop(&mkrgn))
    {
        if (pvNil != (pgob = GraphicsObject::PgobFromHwnd(mkrgn.hwnd)))
            _FastUpdate(pgob, mkrgn.pregn);
        ReleasePpo(&mkrgn.pregn);
    }
}

/***************************************************************************
    Do a fast update of the gob and its descendents into the given gpt.
***************************************************************************/
void ApplicationBase::_FastUpdate(PGraphicsObject pgob, PRegion pregnClip, ulong grfapp, PGraphicsPort pgpt)
{
    AssertThis(0);
    AssertPo(pgob, 0);
    AssertPo(pregnClip, 0);
    AssertNilOrPo(pgpt, 0);

    RC rc, rcT;
    bool fOffscreen;

    if (pregnClip->FEmpty(&rc))
        return;

    pgob->GetRc(&rcT, cooLocal);
    if (!rc.FIntersect(&rcT))
        return;

    fOffscreen = (FPure(grfapp & fappOffscreen) || (_fOffscreen && !(grfapp & fappOnscreen))) && pvNil == pgpt &&
                 hNil != pgob->Hwnd() && pvNil != (pgpt = _PgptEnsure(&rc));

    pgob->DrawTreeRgn(pgpt, pvNil, pregnClip, fgobUseVis);

    if (fOffscreen)
    {
        // copy the stuff to the screen
        GraphicsEnvironment gnvOff(pgpt);
        GraphicsEnvironment gnv(pgob);
        PGraphicsPort pgptDst = pgob->Pgpt();

        pgptDst->ClipToRegn(&pregnClip);
        _CopyPixels(&gnvOff, &rc, &gnv, &rc);
        pgptDst->ClipToRegn(&pregnClip);
        GraphicsPort::Flush();
    }
}

/***************************************************************************
    Apply the palette requested by an offscreen transition. Animated effects
    are currently disabled, so the palette change happens immediately.
    gft is the transition type.  The meaning of lwGft depends on the
    transition.  dts is how long each phase of the transition should take.
    pglclr is the new palette (may be nil).  acr is an intermediary color
    to transition to.  If acr is clear, no intermediary transition is done.

    A nil pglclr leaves the active palette unchanged.
***************************************************************************/
void ApplicationBase::SetGft(long gft, long lwGft, ulong dts, PDynamicArray pglclr, AbstractColor acr)
{
    AssertThis(0);
    AssertNilOrPo(pglclr, 0);
    AssertPo(&acr, 0);

    // Transitions are disabled, but room scripts also use this call to
    // install their palette. Keep that change even without the effect;
    // otherwise their artwork uses unused entries in the startup palette.
    if (pvNil != pglclr)
        GraphicsPort::SetActiveColors(pglclr, fpalIdentity);
}

/***************************************************************************
    Copy pixels from an offscreen buffer (pgnvSrc, prcSrc) to the screen
    (pgnvDst, prcDst).  This gives the app a chance to do any transition
    affects they want.
***************************************************************************/
void ApplicationBase::_CopyPixels(PGraphicsEnvironment pgnvSrc, RC *prcSrc, PGraphicsEnvironment pgnvDst, RC *prcDst)
{
    AssertThis(0);
    AssertPo(pgnvSrc, 0);
    AssertVarMem(prcSrc);
    AssertPo(pgnvDst, 0);
    AssertVarMem(prcDst);

    switch (_gft)
    {
    default:
        pgnvDst->CopyPixels(pgnvSrc, prcSrc, prcDst);
        break;

    case kgftWipe:
        pgnvDst->Wipe(_lwGft, _acr, pgnvSrc, prcSrc, prcDst, _dtsGft, _pglclr);
        break;

    case kgftSlide:
        pgnvDst->Slide(_lwGft, _acr, pgnvSrc, prcSrc, prcDst, _dtsGft, _pglclr);
        break;

    case kgftDissolve:
        // high word of _lwGft is number for columns, low word is number of rows
        // of the dissolve grid.  If one or both is zero, the dissolve is done
        // at the pixel level offscreen.
        pgnvDst->Dissolve(SwHigh(_lwGft), SwLow(_lwGft), _acr, pgnvSrc, prcSrc, prcDst, _dtsGft, _pglclr);
        break;

    case kgftFade:
        pgnvDst->Fade(_lwGft, _acr, pgnvSrc, prcSrc, prcDst, _dtsGft, _pglclr);
        break;

    case kgftIris:
        // top 15 bits are the xp value, next 15 bits are the (signed) yp value,
        // bottom 2 bits are the gfd.
        pgnvDst->Iris(_lwGft & 0x03, _lwGft >> 17, (_lwGft << 15) >> 17, _acr, pgnvSrc, prcSrc, prcDst, _dtsGft,
                      _pglclr);
        break;
    }

    _gft = gftNil;
    ReleasePpo(&_pglclr);
}

/***************************************************************************
    Get an offscreen GraphicsPort big enough to enclose the given rectangle.
    Should minimize reallocations.  Doesn't increment a ref count.
    ApplicationBase maintains ownership of the GraphicsPort.
***************************************************************************/
#ifdef KAUAI_SDL3
void ApplicationBase::RequestTrueColorOffscreen(bool acquire)
{
    if (acquire)
        ++_cactTrueColorOffscreen;
    else
    {
        Assert(_cactTrueColorOffscreen > 0, "Unbalanced true-color drawing request");
        if (_cactTrueColorOffscreen > 0)
            --_cactTrueColorOffscreen;
    }
}
#endif
PGraphicsPort ApplicationBase::_PgptEnsure(RC *prc)
{
    AssertThis(0);
    AssertVarMem(prc);

    RC rc;
    long depth = 8;
#ifdef KAUAI_SDL3
    if (_cactTrueColorOffscreen > 0)
        depth = 32;
#endif

    if (prc->Dxp() > _dxpOff || prc->Dyp() > _dypOff || (_pgptOff && _pgptOff->CbitPixel() != depth))
    {
        ReleasePpo(&_pgptOff);
        rc.Set(0, 0, LwMax(prc->Dxp(), _dxpOff), LwMax(prc->Dyp(), _dypOff));
        _pgptOff = GraphicsPort::PgptNewOffscreen(&rc, depth);
        if (pvNil != _pgptOff)
        {
            _dxpOff = rc.Dxp();
            _dypOff = rc.Dyp();
        }
        else
            _dxpOff = _dypOff = 0;
    }
    if (pvNil != _pgptOff)
    {
        PT pt = prc->PtTopLeft();
        _pgptOff->SetPtBase(&pt);
    }
    return _pgptOff;
}

/***************************************************************************
    See if the given property is in the property list.
***************************************************************************/
bool ApplicationBase::_FFindProp(long prid, PROP *pprop, long *piprop)
{
    AssertThis(0);
    AssertNilOrVarMem(pprop);
    AssertNilOrVarMem(piprop);
    long ivMin, ivLim, iv;
    PROP prop;

    if (pvNil == _pglprop)
    {
        if (pvNil != piprop)
            *piprop = 0;
        TrashVar(pprop);
        return fFalse;
    }

    for (ivMin = 0, ivLim = _pglprop->IvMac(); ivMin < ivLim;)
    {
        iv = (ivMin + ivLim) / 2;
        _pglprop->Get(iv, &prop);
        if (prop.prid < prid)
            ivMin = iv + 1;
        else if (prop.prid > prid)
            ivLim = iv;
        else
        {
            if (pvNil != piprop)
                *piprop = iv;
            if (pvNil != pprop)
                *pprop = prop;
            return fTrue;
        }
    }

    if (pvNil != piprop)
        *piprop = ivMin;
    TrashVar(pprop);
    return fFalse;
}

/***************************************************************************
    Set the given property in the property list.
***************************************************************************/
bool ApplicationBase::_FSetProp(long prid, long lw)
{
    AssertThis(0);
    PROP prop;
    long iprop;

    if (_FFindProp(prid, &prop, &iprop))
    {
        Assert(prop.prid == prid, 0);
        prop.lw = lw;
        _pglprop->Put(iprop, &prop);
        return fTrue;
    }

    if (pvNil == _pglprop)
    {
        Assert(iprop == 0, 0);
        if (pvNil == (_pglprop = DynamicArray::PglNew(size(PROP))))
            return fFalse;
    }

    prop.prid = prid;
    prop.lw = lw;
    return _pglprop->FInsert(iprop, &prop);
}

/***************************************************************************
    Set the indicated property, using the given parameter.
***************************************************************************/
bool ApplicationBase::FSetProp(long prid, long lw)
{
    AssertThis(0);

    switch (prid)
    {
    case kpridFullScreen:
#ifdef KAUAI_SDL3
        if (!KauaiSDL::Main().SetFullscreen(FPure(lw)))
            return fFalse;
        _fFullScreen = FPure(lw);
        break;
#else
        if (FPure(_fFullScreen) == FPure(lw))
            break;
#ifdef WIN
        long lwT;

        // if we're already maximized, we have to restore and maximize
        // to force the system to use our new MINMAXINFO.
        // REVIEW shonk: full screen: is there a better way to do this?
        if (!FGetProp(kpridMaximized, &lwT))
            return fFalse;
        if (lwT)
        {
            if (!FSetProp(kpridMaximized, fFalse))
                return fFalse;
            _fFullScreen = FPure(lw);
            if (!FSetProp(kpridMaximized, fTrue))
            {
                _fFullScreen = !lw;
                return fFalse;
            }
        }
#else  //! WIN
       // REVIEW shonk: Mac: implement
#endif //! WIN
        _fFullScreen = FPure(lw);
        break;
#endif

    case kpridMaximized:
#ifdef KAUAI_SDL3
        return KauaiSDL::Main().SetMaximized(FPure(lw));
#elif defined(WIN)
        if (FPure(IsZoomed(vwig.hwndApp)) == FPure(lw))
            break;
        return FPure(ShowWindow(vwig.hwndApp, lw ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL));
#else  //! WIN
       // REVIEW shonk: Mac: implement
        return FPure(lw);
#endif //! WIN

    case kpridToolTipDelay:
        lw = LwBound(lw, 0, LwMulDiv(klwMax, kdtimSecond, kdtsSecond));
        _dtsToolTip = LwMulDiv(lw, kdtsSecond, kdtimSecond);
        ResetToolTip();
        break;

    default:
        return _FSetProp(prid, lw);
    }

    return fTrue;
}

/***************************************************************************
    Return the current value of the given property.
***************************************************************************/
bool ApplicationBase::FGetProp(long prid, long *plw)
{
    AssertThis(0);
    AssertVarMem(plw);
    PROP prop;

    TrashVar(plw);
    switch (prid)
    {
    case kpridFullScreen: {
#ifdef KAUAI_SDL3
        KauaiSDL::WindowStatus state;
        if (!KauaiSDL::Main().WindowState(state))
            return fFalse;
        *plw = state.fullscreen;
#else
        *plw = _fFullScreen;
#endif
        break;
    }
    case kpridMaximized: {
#ifdef KAUAI_SDL3
        KauaiSDL::WindowStatus state;
        if (!KauaiSDL::Main().WindowState(state))
            return fFalse;
        *plw = state.maximized;
#elif defined(WIN)
        *plw = FPure(IsZoomed(vwig.hwndApp));
#else  //! WIN
       // REVIEW shonk: Mac: implement
        *plw = fTrue;
#endif //! WIN
        break;
    }

    case kpridToolTipDelay:
        *plw = LwMulDivAway(_dtsToolTip, kdtimSecond, kdtsSecond);
        break;

    default:
        if (!_FFindProp(prid, &prop))
            return fFalse;
        *plw = prop.lw;
        break;
    }

    return fTrue;
}

/***************************************************************************
    Import some data in the given clip format to a docb.  If pv is nil
    (or cb is 0), just return whether we can import the format. Otherwise,
    actually create a document and set *ppdocb to point to it. To delay
    import, we create an empty document and set *pfDelay to true. If
    pfDelay is nil, importing cannot be delayed.  If *ppdocb is not nil,
    import into *ppdocb if we can.
***************************************************************************/
bool ApplicationBase::FImportClip(long clfm, void *pv, long cb, PDocumentBase *ppdocb, bool *pfDelay)
{
    AssertThis(0);
    AssertPvCb(pv, cb);
    AssertNilOrVarMem(ppdocb);
    AssertNilOrVarMem(pfDelay);
    struct ImportHost : ClipboardViewHost
    {
        PDocumentBase *document;
        bool *delay;
        static ImportHost &Get(void *p) { return *static_cast<ImportHost *>(p); }
        static PTextDocumentBase Text(void *p) { return static_cast<PTextDocumentBase>(static_cast<PDocumentBase>(p)); }
    } host;
    host.document = ppdocb;
    host.delay = pfDelay;

    MMClipboardTextImport services = {};
    services.context = &host;
    services.format = kclfmText;
    services.unit = sizeof(achar);
    if (ppdocb)
        services.get = [](void *p) -> void * {
            auto document = *ImportHost::Get(p).document;
            AssertNilOrPo(document, 0);
            return document;
        };
    services.publish = [](void *p, void *document) {
        *ImportHost::Get(p).document = static_cast<PDocumentBase>(document);
    };
    if (pfDelay)
        services.delay = [](void *p, int delay) { *ImportHost::Get(p).delay = delay != 0; };
    services.classify = [](void *p, void *document) {
        return ImportHost::Get(p).Guard([&]() -> int {
            auto doc = static_cast<PDocumentBase>(document);
            if (doc->FIs(kclsTextClipboard))
                return static_cast<TextClipboard *>(doc)->FImported() ? MM_CLIPBOARD_TEXT_PAYLOAD
                                                                     : MM_CLIPBOARD_TEXT_UNSUPPORTED;
            return doc->FIs(kclsTextDocumentBase) ? MM_CLIPBOARD_TEXT_DOCUMENT : MM_CLIPBOARD_TEXT_UNSUPPORTED;
        });
    };
    services.release = [](void *p, void *document) {
        return ImportHost::Get(p).Guard([&] { static_cast<PDocumentBase>(document)->Release(); return 1; });
    };
    services.create_payload = [](void *p, void **owned) {
        return ImportHost::Get(p).Guard([&] {
            *owned = static_cast<PDocumentBase>(NewObj TextClipboard(TextClipboard::Kind::Imported));
            return *owned != nullptr;
        });
    };
    services.store_payload = [](void *p, void *document, void *data, MMI32 count) {
        return ImportHost::Get(p).Guard([&] {
            return static_cast<TextClipboard *>(static_cast<PDocumentBase>(document))->FImport(data, count);
        });
    };
    services.suspend_undo = [](void *p, void *document) {
        return ImportHost::Get(p).Guard([&] {
            ImportHost::Text(document)->SuspendUndo();
            return 1;
        });
    };
    services.characters = [](void *p, void *document, MMI32 *count) {
        return ImportHost::Get(p).Guard([&] {
            *count = ImportHost::Text(document)->CpMac();
            return 1;
        });
    };
    services.replace_document = [](void *p, void *document, void *data, MMI32 at, MMI32 inserted, MMI32 deleted) {
        return ImportHost::Get(p).Guard([&] {
            return ImportHost::Text(document)->FReplaceRgch(data, inserted, at, deleted);
        });
    };
    services.resume_undo = [](void *p, void *document) {
        return ImportHost::Get(p).Guard([&] {
            ImportHost::Text(document)->ResumeUndo();
            return 1;
        });
    };
    return host.Check(mm_clipboard_import_text(clfm, pv, cb, &services)) > 0;
}

/***************************************************************************
    Push the current modal context and create a new one. This should be
    balanced with a call to PopModal (if successful).
***************************************************************************/
bool ApplicationBase::FPushModal(PCommandExecutionManager pcex)
{
    AssertThis(0);
    ModalHost host{this, {}};
    DocumentStorageHost storage(&_modal.storage);
    const auto status = mm_app_modal_push(&_modal, pcex, &host.services, &host);
    storage.Rethrow();
    host.Rethrow();
    return status > 0;
}

/***************************************************************************
    Go into a modal loop and don't return until _fQuit is set or a
    cidEndModal comes to the app. Normally should be bracketed by an
    FPushModal/PopModal pair. Returns false iff the modal terminated
    abnormally (eg, we're quitting).
***************************************************************************/
bool ApplicationBase::FModalLoop(long *plwRet)
{
    AssertThis(0);
    AssertVarMem(plwRet);
    ModalHost host{this, {}};
    const auto status = mm_app_modal_loop(
        &_modal,
        [](void *context) {
            auto &host = *static_cast<ModalHost *>(context);
            return host.Call([&] {
                host.app->_Loop();
                return 1;
            });
        },
        &host, plwRet);
    host.Rethrow();

    AssertThis(0);
    return status > 0;
}

/***************************************************************************
    Cause the topmost modal loop to terminate (next time through) with the
    given return value.
***************************************************************************/
void ApplicationBase::EndModal(long lwRet)
{
    AssertThis(0);

    mm_app_modal_end(&_modal, lwRet);
}

/***************************************************************************
    Pop the topmost modal context.
***************************************************************************/
void ApplicationBase::PopModal(void)
{
    AssertThis(0);
    ModalHost host{this, {}};
    const auto status = mm_app_modal_pop(&_modal, &host.services, &host);
    host.Rethrow();
    if (status == 0)
        Bug("Unbalanced call to PopModal");
}

/***************************************************************************
    End the topmost modal loop.
***************************************************************************/
bool ApplicationBase::FCmdEndModal(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    if (_modal.loop_depth <= 0)
        return fFalse;

    EndModal(pcmd->rglw[0]);
    return fTrue;
}

/***************************************************************************
    Handle any bad modal commands. Default is to put the command in the
    next modal context's CommandExecutionManager.
***************************************************************************/
void ApplicationBase::BadModalCmd(PCommand pcmd)
{
    AssertThis(0);
    AssertPo(pcmd, 0);
    MMAppModalFrame saved;

    if (!mm_app_modal_top(&_modal, &saved))
    {
        Bug("Don't know what to do with the modal command");
        return;
    }

    if (pvNil != pcmd->pgg)
        pcmd->pgg->AddRef();
    static_cast<PCommandExecutionManager>(saved.commands)->EnqueueCmd(pcmd);
}

/***************************************************************************
    Ask the user if they want to save changes to the given doc.
***************************************************************************/
tribool ApplicationBase::TQuerySaveDoc(PDocumentBase pdocb, bool fForce)
{
    AssertThis(0);
    String stn;
    String stnName;

    pdocb->GetName(&stnName);
    stn.FFormatSz(PszLit("Save changes to \"%s\" before closing?"), &stnName);
    return vpappb->TGiveAlertSz(stn.Psz(), fForce ? bkYesNo : bkYesNoCancel, cokQuestion);
}

/***************************************************************************
    Return whether we should allow a screen saver to come up. Defaults
    to returning true.
***************************************************************************/
bool ApplicationBase::FAllowScreenSaver(void)
{
    AssertThis(0);

    return fTrue;
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of a ApplicationBase.
***************************************************************************/
void ApplicationBase::AssertValid(LegacyUlong grf)
{
    ApplicationBase_PAR::AssertValid(0);

    AssertNilOrPo(_pgptOff, 0);
    AssertNilOrPo(_pcurs, 0);
    AssertNilOrPo(_pcursWait, 0);
    AssertNilOrPo(_pglclr, 0);
    AssertNilOrPo(_pglprop, 0);
    AssertNilOrPo(_pglmkrgn, 0);
    Assert(_modal.frames.storage == &_modal.storage, "invalid modal context storage");
}

/***************************************************************************
    Registers memory for frame specific memory (command dispatcher, menu
    bar, screen gobs, etc).
***************************************************************************/
void ApplicationBase::MarkMem(void)
{
    AssertThis(0);
    PGraphicsObject pgob;

    ApplicationBase_PAR::MarkMem();
    MarkMemObj(vpcex);
    MarkMemObj(vpmubCur);
    MarkMemObj(&vntl);
    MarkMemObj(vpclip);
    MarkMemObj(vpsndm);

    MarkMemObj(_pgptOff);
    MarkMemObj(_pcurs);
    MarkMemObj(_pcursWait);
    MarkMemObj(_pglclr);
    MarkMemObj(_pglprop);

    if (pvNil != _pglmkrgn)
    {
        long imkrgn;
        MKRGN mkrgn;

        MarkMemObj(_pglmkrgn);
        for (imkrgn = _pglmkrgn->IvMac(); imkrgn-- > 0;)
        {
            _pglmkrgn->Get(imkrgn, &mkrgn);
            MarkMemObj(mkrgn.pregn);
        }
    }

    MarkPv(_modal.storage.buffers[0].data);
    mm_app_modal_visit(&_modal, [](void *, const MMAppModalFrame *frame) {
        MarkMemObj(static_cast<PCommandExecutionManager>(frame->commands));
        MarkMemObj(static_cast<PUniversalScalableApplicationClock>(frame->clock));
        return 1;
    }, nullptr);

    GraphicsPort::MarkStaticMem();
    Clock::MarkAllCloks();
    if ((pgob = GraphicsObject::PgobScreen()) != pvNil)
        pgob->MarkGobTree();
}

/***************************************************************************
    Assert proc - just calls the app's AssertProc.
***************************************************************************/
bool FAssertProc(PSZS pszsFile, LegacyLong lwLine, PSZS pszsMsg, void *pv, LegacyLong cb)
{
    if (vpappb == pvNil)
        return fTrue;
    return vpappb->FAssertProcApp(pszsFile, lwLine, pszsMsg, pv, cb);
}

/***************************************************************************
    Warning reporting proc.
***************************************************************************/
void WarnProc(PSZS pszsFile, LegacyLong lwLine, PSZS pszsMsg)
{
    if (vpappb == pvNil)
        Debugger();
    else
        vpappb->WarnProcApp(pszsFile, lwLine, pszsMsg);
}

static Mutex _mutxWarn;

/***************************************************************************
    Default framework warning proc.
***************************************************************************/
void ApplicationBase::WarnProcApp(PSZS pszsFile, long lwLine, PSZS pszsMsg)
{
    static PFileObject _pfilWarn;
    static bool _fInWarn;
    static FilePosition _fpCur;
    String stn;
    String stnFile;
    String stnMsg;

    if (_fInWarn)
        return;

    _mutxWarn.Enter();

    _fInWarn = fTrue;
    if (pvNil == _pfilWarn)
    {
        Filename fni;
        FileType ftg;

        // Put the warning log in the temp directory. The original code walked
        // FUpDir until it hit the drive root (C:\) -- a 1990s convention that
        // non-admin Vista+ processes can't write to. Errors from this debug-
        // only Warn channel must NOT propagate to the user-visible erc stack;
        // see the vpers->FPop below.
        if (!fni.FGetTemp() || !fni.FSetLeaf(pvNil, kftgDir))
            goto LDone;

        stn = PszLit("_Frame_W");
        if (!fni.FSetLeaf(&stn, kftgText))
            goto LDone;

        ftg = FileObject::vftgCreator;
        FileObject::vftgCreator = 'ttxt';
        _pfilWarn = FileObject::PfilCreate(&fni);
        FileObject::vftgCreator = ftg;
        if (pvNil == _pfilWarn)
        {
            // PfilCreate pushed ercFileCreate. Pop it -- failure to open the
            // debug warn log isn't actionable by the user; surfacing it as an
            // "Internal error: 103" dialog is noise. We keep silently falling
            // through to LDone so subsequent Warn() calls also no-op.
            LegacyLong ercT;
            vpers->FPop(&ercT);
            goto LDone;
        }
    }
    stnFile.SetSzs(pszsFile);
    stnMsg.SetSzs(pszsMsg);

    stn.FFormatSz(PszLit("%s(%d): %s\xD") Win(PszLit("\xA")), &stnFile, lwLine, &stnMsg);
    Win(OutputDebugString(stn.Psz());) _pfilWarn->FWriteRgbSeq(stn.Prgch(), stn.Cch(), &_fpCur);

LDone:
    _fInWarn = fFalse;
    _mutxWarn.Leave();
}
#endif // DEBUG
