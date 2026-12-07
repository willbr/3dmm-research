/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "sdl_host.h"
#include <SDL3/SDL.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>
#include <windows.h>
#include "frame.h"
#undef size
ASSERTNAME
void FrameMain(void)
{
}
#define CHECK(v)                                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(v))                                                                                                      \
        {                                                                                                              \
            std::fprintf(stderr, "Window geometry failed at %d: %s\n", __LINE__, #v);                                  \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)

class RedirectedHit : public GraphicsObject
{
  public:
    explicit RedirectedHit(GraphicsObjectBlock *block) : GraphicsObject(block) {}

    PGraphicsObject PgobFromPt(long xp, long yp, PT *local) override
    {
        if (xp != 5 || yp != 7)
            return nullptr;
        if (local)
            *local = PT(8, 9);
        return PgobPar();
    }
};

class WindowActivationProbe : public GraphicsObject
{
    std::string &_events;
    char _activated, _deactivated;

  protected:
    void _ActivateHwnd(bool active) override { _events += active ? _activated : _deactivated; }

  public:
    WindowActivationProbe(GraphicsObjectBlock *block, std::string &events, char activated, char deactivated)
        : GraphicsObject(block), _events(events), _activated(activated), _deactivated(deactivated) {}
};

class SplitPaneProbe : public DocumentScrollGraphicsObject
{
  public:
    explicit SplitPaneProbe(GraphicsObjectBlock *block) : DocumentScrollGraphicsObject(block) {}
    void GetMinMax(RC *limits) override { limits->Set(5, 5, 1000, 1000); }
};

class SplitDocumentProbe : public DocumentBase
{
  public:
    SplitDocumentProbe() = default;

    PDocumentScrollGraphicsObject PdsgNew(PDocumentMainWindow window, PDocumentScrollGraphicsObject split,
                                          ulong flags, long relative) override
    {
        GraphicsObjectBlock block(CommandHandler::HidUnique(), window);
        auto pane = NewObj SplitPaneProbe(&block);
        if (pane && !window->FAddDsg(pane, split, flags, relative))
            ReleasePpo(&pane);
        return pane;
    }
};

#ifdef WIN
class PaneFactoryDocument : public DocumentBase
{
  public:
    bool refuse = false;
    bool sawControls = false;

    PDocumentDisplayGraphicsObject PddgNew(PGraphicsObjectBlock block) override
    {
        unsigned scrollbars = 0, splitters = 0, movers = 0;
        for (auto child = block->_pgob->PgobFirstChild(); child; child = child->PgobNextSib())
        {
            scrollbars += child->FIs(kclsScrollBar);
            splitters += child->FIs(kclsDocumentScrollWindowSplitter);
            movers += child->FIs(kclsDocumentScrollSplitMover);
        }
        sawControls = scrollbars == 2 && splitters == 2 && movers == 1;
        return refuse ? nullptr : DocumentBase::PddgNew(block);
    }
};

static int CheckPaneFactory(PGraphicsObject root)
{
    vwig.hinst = GetModuleHandle(nullptr);
    vpcex = GuiCommandExecutionManager::PgcexNew(20, 20);
    CHECK(vpcex && root->Hwnd());
    auto document = NewObj PaneFactoryDocument;
    CHECK(document);
    const auto references = document->CactRef();
    RC bounds(1, 1, 61, 45);
    GraphicsObjectBlock block(7129, root, fgobNil, kginMark, &bounds);

    document->refuse = true;
    CHECK(!document->PdmwNew(&block) && document->sawControls);
    CHECK(!root->PgobChildFromHid(7129) && !document->PddgGet(0) && document->CactRef() == references);

    document->refuse = false;
    document->sawControls = false;
    auto window = document->PdmwNew(&block);
    CHECK(window && document->sawControls && window->Cdsg() == 1);
    auto first = static_cast<PDocumentScrollGraphicsObject>(window->PgobChildFromCls(kclsDocumentScrollGraphicsObject));
    auto display = document->PddgActive();
    CHECK(first && display && display->PgobPar() == first && document->CactRef() == references + 1);

    CHECK(!document->PdsgNew(window, first, fdsgHorz | fdsgAfter, krelOne));
    CHECK(window->Cdsg() == 1 && window->PgobFirstChild() == first && !first->PgobNextSib());
    CHECK(document->PddgGet(0) == display && !document->PddgGet(1) && document->CactRef() == references + 1);

    window->AddRef();
    window->Release();
    CHECK(window->Cdsg() == 1 && window->CactRef() == 1);
    window->Release();
    CHECK(!root->PgobChildFromHid(7129) && !document->PddgGet(0) && document->CactRef() == references);
    document->Release();
    ReleasePpo(&vpcex);
    return 0;
}

class MdiFactoryDocument : public PaneFactoryDocument
{
  public:
    HWND lastWindow = nullptr;
    bool sawSizeBox = false;
    bool sawPlacement = false;
    bool allowClose = false;

    PDocumentMainWindow PdmwNew(PGraphicsObjectBlock block) override
    {
        lastWindow = block->_pgob->Hwnd();
        sawSizeBox = block->_pgob->PgobChildFromCls(kclsWindowSizeBox) != nullptr;
        RC absolute(0, 0, 1, 1), relative(0, 0, krelOne, krelOne);
        sawPlacement = block->_rcAbs == absolute && block->_rcRel == relative;
        GraphicsObject::ActivateHwnd(lastWindow, true);
        return DocumentBase::PdmwNew(block);
    }

    bool FQueryCloseDmd(PDocumentMDIWindow) override { return allowClose; }
};

static LRESULT CALLBACK MdiFixtureProc(HWND window, UINT message, WPARAM word, LPARAM data)
{
    if (message == WM_MDIACTIVATE)
        GraphicsObject::ActivateHwnd(window, reinterpret_cast<HWND>(data) == window);
    return DefMDIChildProc(window, message, word, data);
}

static int CheckClipboardMdi()
{
    auto source = RichTextDocument::PtxrdNew();
    achar text[] = {'c', 'l', 'i', 'p'};
    CHECK(source && source->FReplaceRgch(text, 4, 0, 0));
    for (auto kind : {TextClipboard::Kind::Plain, TextClipboard::Kind::Rich})
    {
        auto payload = NewObj TextClipboard(kind);
        CHECK(payload && payload->FCapture(source, 0, 4));
        vpclip->Set(payload, fFalse);
        vpclip->Show();

        PDocumentBase document = nullptr;
        const auto format = kind == TextClipboard::Kind::Rich ? kclsRichTextDocument : kclsPlainTextDocument;
        CHECK(!vpclip->FDocIsClip(payload) && vpclip->FGetFormat(format, &document) && vpclip->FDocIsClip(document));
        auto display = document->PddgActive();
        CHECK(display && display->Pdmd() == DocumentMDIWindow::PdmdTop());
        auto view = display->Pdmd();
        CHECK(view && IsWindow(view->Hwnd()) && document->Cddg() == 1);
        auto editable = static_cast<PTextDocumentBase>(document);
        achar restored[5];
        CHECK(editable->CpMac() == 5);
        editable->FetchRgch(0, 5, restored);
        for (int i = 0; i < 4; ++i)
            CHECK(restored[i] == text[i]);
        CHECK(restored[4] == kchReturn);

        vpclip->Show();
        CHECK(DocumentMDIWindow::PdmdTop() == view && document->Cddg() == 1 && vpclip->FDocIsClip(document));
        view->Release();
        CHECK(document->Cddg() == 0);
        vpclip->Set(nullptr, fFalse);
        ReleasePpo(&document);
        ReleasePpo(&payload);
    }
    ReleasePpo(&source);
    return 0;
}

static int CheckMdiFactory(PGraphicsObject root)
{
    WNDCLASS nativeClass{};
    nativeClass.lpfnWndProc = MdiFixtureProc;
    nativeClass.hInstance = GetModuleHandle(nullptr);
    nativeClass.lpszClassName = PszLit("MDI");
    vwig.hinst = nativeClass.hInstance;
    CHECK(RegisterClass(&nativeClass));
    vpcex = GuiCommandExecutionManager::PgcexNew(20, 20);
    CHECK(vpcex);

    auto document = NewObj MdiFactoryDocument;
    CHECK(document);
    const auto references = document->CactRef();
    document->refuse = true;
    CHECK(!document->PdmdNew());
    CHECK(document->lastWindow && !IsWindow(document->lastWindow));
    CHECK(document->sawSizeBox && document->sawControls && document->sawPlacement);
    CHECK(!root->PgobChildFromCls(kclsDocumentMDIWindow) && !document->PddgGet(0));
    CHECK(document->CactRef() == references && !DocumentMDIWindow::PdmdTop());

    document->refuse = false;
    auto window = document->PdmdNew();
    CHECK(window && window == DocumentMDIWindow::PdmdTop());
    auto hwnd = window->Hwnd();
    CHECK(hwnd == document->lastWindow && IsWindow(hwnd));
    String title;
    TCHAR nativeTitle[256];
    document->GetName(&title);
    CHECK(GetWindowText(hwnd, nativeTitle, ARRAYSIZE(nativeTitle)) > 0 && lstrcmp(nativeTitle, title.Psz()) == 0);
    auto display = document->PddgActive();
    CHECK(display && display->Pdmd() == window && document->CactRef() == references + 1);
    GraphicsObject::ActivateHwnd(hwnd, false);
    CHECK(!display->FActive());
    GraphicsObject::ActivateHwnd(hwnd, true);
    CHECK(document->PddgActive() == display);

    Command close = {window, cidCloseWnd};
    CHECK(window->FCmdCloseWnd(&close) && close.cid == cidNil && IsWindow(hwnd));
    document->allowClose = true;
    close.cid = cidCloseWnd;
    CHECK(window->FCmdCloseWnd(&close) && !IsWindow(hwnd));
    CHECK(!document->PddgGet(0) && document->CactRef() == references && !DocumentMDIWindow::PdmdTop());
    CHECK(!root->PgobChildFromCls(kclsDocumentMDIWindow));

    CHECK(CheckClipboardMdi() == 0);
    CHECK(vwig.hwndClient && DestroyWindow(vwig.hwndClient));
    vwig.hwndClient = nullptr;
    CHECK(UnregisterClass(nativeClass.lpszClassName, nativeClass.hInstance));
    document->Release();
    ReleasePpo(&vpcex);
    return 0;
}
#endif

static SDL_Event dragMotion;
static int dragPresents;
static bool dragEventsQueued = true;

static void advanceDrag()
{
    ++dragPresents;
    if (dragPresents == 1)
        dragEventsQueued = SDL_PushEvent(&dragMotion);
    if (dragPresents == 2)
        dragEventsQueued = KauaiSDL::Main().PushPointer(20, 20, false) && dragEventsQueued;
}

static void CALLBACK releaseDragOnTimeout(HWND window, UINT, UINT_PTR timer, DWORD)
{
    KillTimer(window, timer);
    KauaiSDL::Main().PushPointer(20, 20, false);
}

int main()
{
    auto &host = KauaiSDL::Main();
    CHECK(host.Create("Window geometry", 64, 48, true));
    auto nativeWindow = static_cast<HWND>(host.NativeWindow());
    CHECK(nativeWindow);
#ifdef WIN
    vwig.hwndApp = nativeWindow;
#endif
    _putenv_s("KAUAI_FONT_PROVIDER", "freetype");
    auto app = NewObj ApplicationBase;
    CHECK(app && vntl.FInit() && GraphicsObject::FInitScreen(0, kginMark));
    auto root = GraphicsObject::PgobScreen();
    CHECK(root);
    // Keep this small test window away from other applications' centered
    // topmost dialogs. Native global hit testing correctly respects occlusion.
    RECT workArea;
    CHECK(SystemParametersInfo(SPI_GETWORKAREA, 0, &workArea, 0));
    CHECK(SetWindowPos(nativeWindow, HWND_TOPMOST, workArea.right - 128, workArea.bottom - 128, 0, 0,
                       SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW));
    RC parentBounds(10, 7, 40, 35), childBounds(3, 4, 18, 19);
    GraphicsObjectBlock parentBlock(7123, root, fgobNil, kginMark, &parentBounds);
    auto parent = NewObj GraphicsObject(&parentBlock);
    CHECK(parent);
    GraphicsObjectBlock childBlock(7124, parent, fgobNil, kginMark, &childBounds);
    auto child = NewObj GraphicsObject(&childBlock);
    CHECK(child);
    const auto childGrid = child->Grid();
    CHECK(GraphicsObject::PgobFromHwnd(static_cast<CoreNative::WindowHandle>(host.WindowToken())) == root);
    CHECK(GraphicsObject::PgobFromHidScr(child->Hid()) == child);
    CHECK(!root->PgobChildFromHid(child->Hid()) && parent->PgobChildFromHid(child->Hid()) == child);
    CHECK(child->PgobParFromHid(parent->Hid()) == parent);
    CHECK(root->PgobFromCls(kclsGraphicsObject) == root && root->PgobChildFromCls(kclsGraphicsObject) == parent);
    CHECK(child->PgobParFromCls(kclsCommandHandler) == parent);
    CHECK(root->PgobFromGrid(childGrid) == child && !child->PgobFromGrid(parent->Grid()));
    String name = PszLit("Caf\xE9 window");
    root->SetHwndName(&name);
    std::string title;
    CHECK(host.Title(title) && title == "Caf\xC3\xA9 window");
    for (auto dimensions : {std::pair<int, int>{64, 48}, {173, 115}, {197, 163}, {101, 73}})
    {
        CHECK(host.SetWindowSize(dimensions.first, dimensions.second));
        root->SetRcFromHwnd();
        RC rc;
        root->GetRc(&rc, cooLocal);
        RC canvas(0, 0, 64, 48);
        CHECK(rc == canvas);
        for (long source : {cooLocal, cooParent, cooGpt, cooHwnd})
            for (long target : {cooLocal, cooParent, cooGpt, cooHwnd})
                for (PT point : {PT(-2, 3), PT(0, 0), PT(1, 1), PT(14, 14)})
                {
                    PT expected = point;
                    child->MapPt(&expected, source, target);
                    PT global = point;
                    child->MapPt(&global, source, cooGlobal);
                    PT actual = global;
                    child->MapPt(&actual, cooGlobal, target);
                    if (!(actual == expected))
                        std::fprintf(stderr,
                                     "%dx%d map %ld->%ld point %ld,%ld global %ld,%ld expected %ld,%ld got %ld,%ld\n",
                                     dimensions.first, dimensions.second, source, target, point.xp, point.yp, global.xp,
                                     global.yp, expected.xp, expected.yp, actual.xp, actual.yp);
                    CHECK(actual == expected);
                    PT logical = point;
                    child->MapPt(&logical, source, cooHwnd);
                    float x, y;
                    CHECK(host.CanvasToDesktop(logical.xp, logical.yp, x, y));
                    CHECK(global.xp == std::ceil(x) && global.yp == std::ceil(y));
                }
        RC area(0, 0, 15, 15), global = area;
        child->MapRc(&global, cooLocal, cooGlobal);
        child->MapRc(&global, cooGlobal, cooLocal);
        CHECK(global == area);
        RC overflow(0, 0, INT32_MAX, INT32_MAX), retained = overflow;
        child->MapRc(&overflow, cooLocal, cooGlobal);
        CHECK(overflow == retained);
        PT hit(2, 3);
        child->MapPt(&hit, cooLocal, cooGlobal);
        PT local, expectedHit(2, 3);
        const auto found = GraphicsObject::PgobFromPtGlobal(hit.xp, hit.yp, &local);
        if (found != child || !(local == expectedHit))
        {
            POINT nativePoint = {hit.xp, hit.yp};
            POINT origin = {};
            ClientToScreen(nativeWindow, &origin);
            char windowClass[128] = {};
            GetClassNameA(WindowFromPoint(nativePoint), windowClass, 128);
            std::fprintf(stderr, "Occluder %s, desktop %dx%d\n", windowClass, GetSystemMetrics(SM_CXSCREEN),
                         GetSystemMetrics(SM_CYSCREEN));
            std::fprintf(stderr,
                         "Hit %dx%d global %ld,%ld local %ld,%ld client origin %ld,%ld window %p actual %p visible %d "
                         "iconic %d\n",
                         dimensions.first, dimensions.second, hit.xp, hit.yp, local.xp, local.yp, origin.x, origin.y,
                         static_cast<void *>(nativeWindow), static_cast<void *>(WindowFromPoint(nativePoint)),
                         IsWindowVisible(nativeWindow), IsIconic(nativeWindow));
        }
        CHECK(found == child && local == expectedHit);
        PT border(-1, 0);
        root->MapPt(&border, cooLocal, cooGlobal);
        CHECK(!GraphicsObject::PgobFromPtGlobal(border.xp, border.yp, &local) && local == border);
    }
    GraphicsObjectBlock redirectBlock(7125, parent, fgobNil, kginMark, &childBounds);
    auto redirect = NewObj RedirectedHit(&redirectBlock);
    CHECK(redirect);
    PT local, redirectHit(8, 9), childHit(2, 3);
    CHECK(root->PgobFromPt(15, 14, &local) == parent && local == redirectHit);
    CHECK(root->PgobFromPt(15, 14) == parent);
    redirect->SendBehind(child);
    CHECK(root->PgobFromPt(15, 14, &local) == child && local == childHit);

    root->ValidRc(nullptr, kginDraw);
    RC area(2, 2, 12, 12), marked(3, 4, 5, 8), shifted(5, 7, 7, 11), dirty;
    RC first, second, expectedFirst(2, 2, 4, 12), expectedSecond(4, 2, 12, 5);
    child->InvalRc(&marked, kginMark);
    child->Scroll(&area, 2, 3, ginNil, &first, &second);
    CHECK(first == expectedFirst && second == expectedSecond);
    CHECK(child->FGetRcInval(&dirty, kginMark) && dirty == shifted);

    redirect->BringToFront();
    child->Scroll(&area, 2, 3, kginMark, &first, &second);
    CHECK(first == area && second.FEmpty());
    CHECK(child->FGetRcInval(&dirty, kginMark) && dirty == area);

    redirect->Release();
    const auto window = root->Hwnd();
    CHECK(window && child->Pgpt() == root->Pgpt());
    CHECK(root->FAttachHwnd(nullptr) && !root->Hwnd() && !child->Pgpt());
    CHECK(!GraphicsObject::PgobFromHwnd(window));
    CHECK(root->FAttachHwnd(window) && root->Pgpt() && child->Pgpt() == root->Pgpt());
    CHECK(GraphicsObject::PgobFromHwnd(window) == root);

    std::string events;
    GraphicsObjectBlock backBlock(7126, root, fgobNil, kginMark, &parentBounds);
    GraphicsObjectBlock frontBlock(7127, root, fgobNil, kginMark, &parentBounds);
    auto back = NewObj WindowActivationProbe(&backBlock, events, 'A', 'a');
    auto front = NewObj WindowActivationProbe(&frontBlock, events, 'B', 'b');
    CHECK(back && front);
    GraphicsObject::ActivateHwnd(window, true);
    GraphicsObject::ActivateHwnd(window, false);
    CHECK(events == "ABab");
    front->Release();
    back->Release();

    CHECK(host.SetWindowSize(64, 48) && host.Raise());
    SDL_Event pending;
    while (SDL_PollEvent(&pending))
    {
    }
    float desktopX, desktopY;
    CHECK(host.CanvasToDesktop(20, 20, desktopX, desktopY));
    POINT endpoint{static_cast<LONG>(std::ceil(desktopX)), static_cast<LONG>(std::ceil(desktopY))};
    CHECK(ScreenToClient(nativeWindow, &endpoint));
    dragMotion.type = SDL_EVENT_MOUSE_MOTION;
    dragMotion.motion.windowID = host.WindowID();
    dragMotion.motion.state = SDL_BUTTON_LMASK;
    dragMotion.motion.x = static_cast<float>(endpoint.x);
    dragMotion.motion.y = static_cast<float>(endpoint.y);
    std::vector<std::uint32_t> beforeDrag, afterDrag;
    int width, height;
    CHECK(host.CopyPixels(beforeDrag, width, height));
    CHECK(host.PushPointer(12, 20, true));
    const auto timer = SetTimer(nativeWindow, 1038, 500, releaseDragOnTimeout);
    CHECK(timer);
    host.ObservePresentations(advanceDrag);
    RC bar(11, 12, 14, 28), expectedBar(19, 12, 22, 28);
    const auto position = root->ZpDragRc(&bar, false, 12, 4, 32, 8, 16);
    host.ObservePresentations(nullptr);
    KillTimer(nativeWindow, timer);
    if (position != 20 || !(bar == expectedBar) || dragPresents != 3)
        std::fprintf(stderr, "Drag ended at %ld with rectangle %ld,%ld,%ld,%ld after %d presentations\n", position,
                     static_cast<long>(bar.xpLeft), static_cast<long>(bar.ypTop), static_cast<long>(bar.xpRight),
                     static_cast<long>(bar.ypBottom), dragPresents);
    CHECK(position == 20 && bar == expectedBar && dragPresents == 3 && dragEventsQueued);
    CHECK(!host.Pointer().captureRequested);
    CHECK(host.CopyPixels(afterDrag, width, height) && beforeDrag == afterDrag);

    auto document = NewObj SplitDocumentProbe;
    RC windowBounds(1, 1, 61, 45);
    GraphicsObjectBlock documentBlock(7128, root, fgobNil, kginMark, &windowBounds);
    auto windowWithPanes = DocumentMainWindow::PdmwNew(document, &documentBlock);
    CHECK(windowWithPanes && windowWithPanes->Cdsg() == 1);
    auto firstPane = static_cast<PDocumentScrollGraphicsObject>(windowWithPanes->PgobChildFromCls(kclsDocumentScrollGraphicsObject));
    CHECK(firstPane);
    const auto firstGrid = firstPane->Grid();
    auto secondPane = document->PdsgNew(windowWithPanes, firstPane, fdsgHorz | fdsgAfter, krelOne / 2);
    CHECK(secondPane && windowWithPanes->Cdsg() == 2);
    RC paneBounds, splitBounds, divider, expectedPane(0, 0, 30, 44), expectedFull(0, 0, 60, 44);
    firstPane->GetRc(&paneBounds, cooParent);
    windowWithPanes->GetRcSplit(firstPane, &splitBounds, &divider);
    CHECK(paneBounds == expectedPane && splitBounds == expectedFull && divider.xpRight == 30);
    CHECK(divider.Dxp() == ScrollBar::DxpNormal());
    windowWithPanes->MoveSplit(firstPane, 0);
    CHECK(windowWithPanes->Cdsg() == 1 && !windowWithPanes->PgobFromGrid(firstGrid));
    secondPane->GetRc(&paneBounds, cooParent);
    CHECK(paneBounds == expectedFull);

    auto thirdPane = document->PdsgNew(windowWithPanes, secondPane, fdsgVert, krelOne / 2);
    CHECK(thirdPane && windowWithPanes->Cdsg() == 2);
    const auto thirdGrid = thirdPane->Grid();
    thirdPane->Release();
    CHECK(windowWithPanes->Cdsg() == 1 && !windowWithPanes->PgobFromGrid(thirdGrid));
    secondPane->GetRc(&paneBounds, cooParent);
    CHECK(paneBounds == expectedFull);
    CHECK(!document->PdsgNew(windowWithPanes, secondPane, fdsgHorz | fdsgAfter, krelOne));
    CHECK(windowWithPanes->Cdsg() == 1 && !secondPane->PgobNextSib() && windowWithPanes->PgobFirstChild() == secondPane);
    windowWithPanes->Release();
#ifndef WIN
    const auto firstRootChild = root->PgobFirstChild();
    CHECK(!document->PdmdNew() && root->PgobFirstChild() == firstRootChild && !DocumentMDIWindow::PdmdTop());
#endif
    document->Release();
#ifdef WIN
    CHECK(CheckPaneFactory(root) == 0);
    CHECK(CheckMdiFactory(root) == 0);
#endif

    child->Release();
    CHECK(!root->PgobFromGrid(childGrid));
    parent->Release();
    GraphicsObject::ShutDown();
    ReleasePpo(&app);
    host.Close();
#ifdef WIN
    vwig.hwndApp = nullptr;
#endif
    std::puts("SDL gob geometry: nested local/parent/port/window/global mapping, scaled rectangles, fixed canvas "
              "bounds, object lookup, hit testing, scroll damage, attachment, activation, drag and pane layout passed.");
}
