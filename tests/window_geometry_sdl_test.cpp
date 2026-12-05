/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "sdl_host.h"
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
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
    CHECK(SetWindowPos(nativeWindow, HWND_TOPMOST, workArea.left + 32, workArea.top + 32, 0, 0,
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
              "bounds, object lookup, virtual hit testing, scroll damage, attachment and activation passed.");
}
