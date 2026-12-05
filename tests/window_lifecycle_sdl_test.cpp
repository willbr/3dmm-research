/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "sdl_host.h"
#include "font_host.h"
#define NOMINMAX
#include <windows.h>
#ifdef WIN
#include <commctrl.h>
#endif
#include <SDL3/SDL_video.h>
#include <cstring>
#include <cstdio>
#include <windows.h>
#include "frame.h"
#undef size
ASSERTNAME
void FrameMain(void)
{
}
class WindowApp : public ApplicationBase
{
  public:
    bool Open()
    {
        return _FInitSDLWindow("SDL lifecycle", 64, 48);
    }
    void Close()
    {
        _CloseSDLWindow();
    }
#ifdef WIN
    void Scroll(HWND window, HWND control, WORD code, WORD thumb)
    {
        LRESULT result;
        _FCommonWndProc(window, WM_HSCROLL, MAKEWPARAM(code, thumb), reinterpret_cast<LPARAM>(control), &result);
    }
#endif
};
#define CHECK(value)                                                                                                   \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(value))                                                                                                  \
        {                                                                                                              \
            std::fprintf(stderr, "SDL window lifecycle failed at %d\n", __LINE__);                                     \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)

#ifdef WIN
class ScrollReceiver : public GraphicsObject
{
  public:
    std::vector<Command> received;

    explicit ScrollReceiver(PGraphicsObjectBlock block) : GraphicsObject(block) {}

    bool FDoCmd(PCommand command) override
    {
        received.push_back(*command);
        return true;
    }
};

static bool ControlHasBounds(HWND control, HWND window, const RC &expected)
{
    RECT rect;
    if (!GetWindowRect(control, &rect))
        return false;
    POINT start{rect.left, rect.top}, end{rect.right, rect.bottom};
    return ScreenToClient(window, &start) && ScreenToClient(window, &end) &&
        expected.xpLeft == start.x && expected.ypTop == start.y && expected.xpRight == end.x &&
        expected.ypBottom == end.y;
}

struct ControlTeardownProbe
{
    int destroyed = 0;
    bool unregistered = false;
};

static LRESULT CALLBACK ObserveControlTeardown(HWND window, UINT message, WPARAM word, LPARAM data,
                                                UINT_PTR, DWORD_PTR context)
{
    if (message == WM_DESTROY)
    {
        auto &probe = *reinterpret_cast<ControlTeardownProbe *>(context);
        ++probe.destroyed;
        probe.unregistered = Control::PctlFromHctl(window) == nullptr;
    }
    return DefSubclassProc(window, message, word, data);
}

static int TestNativeScrollbar(WindowApp *app, HWND window)
{
    vwig.hinst = GetModuleHandle(nullptr);
    vpcex = GuiCommandExecutionManager::PgcexNew(10, 10);
    CHECK(vpcex && vntl.FInit() && GraphicsObject::FInitScreen(0, kginMark));
    auto root = GraphicsObject::PgobScreen();
    CHECK(root && root->Hwnd() == window);

    RC bounds(4, 3, 60, 43);
    GraphicsObjectBlock parentBlock(7101, root, fgobNil, kginMark, &bounds);
    auto receiver = NewObj ScrollReceiver(&parentBlock);
    CHECK(receiver);
    GraphicsObjectBlock scrollBlock(khidHScroll, receiver, fgobNil, kginMark);
    auto bar = ScrollBar::PscbNew(&scrollBlock, fscbHorz | fscbStandardRc | fscbShowRight | fscbShowBottom, 0, -7, 13);
    const auto control = FindWindowExW(window, nullptr, L"ScrollBar", nullptr);
    CHECK(bar && control && Control::PctlFromHctl(control) == bar);
    const auto width = ScrollBar::DxpNormal(), height = ScrollBar::DypNormal();
    CHECK(ControlHasBounds(control, window, RC(3, 43 - height, 61 - width, 43)));
    RC absolute, relative;
    RC expectedAbsolute(0, 0, -width, -height), expectedRelative(0, 0, krelOne, krelOne);
    ScrollBar::GetClientRc(fscbVert | fscbHorz | fscbShowRight | fscbShowBottom, &absolute, &relative);
    CHECK(absolute == expectedAbsolute && relative == expectedRelative);

    auto sizeBox = WindowSizeBox::PwsbNew(root, fgobNil);
    auto sizeControl = FindWindowExW(window, nullptr, L"ScrollBar", nullptr);
    if (sizeControl == control)
        sizeControl = FindWindowExW(window, control, L"ScrollBar", nullptr);
    RC screen;
    root->GetRc(&screen, cooLocal);
    CHECK(sizeBox && sizeControl && Control::PctlFromHctl(sizeControl) == sizeBox);
    CHECK(ControlHasBounds(sizeControl, window, RC(screen.xpRight + 1 - width, screen.ypBottom + 1 - height,
                                                    screen.xpRight + 1, screen.ypBottom + 1)));
    CHECK(GetScrollPos(control, SB_CTL) == 7000);
    bar->SetVal(-1, false);
    CHECK(bar->Val() == -1 && GetScrollPos(control, SB_CTL) == 6000);

    RC shifted(9, 5, 63, 46);
    CHECK(ValidateRect(control, nullptr));
    receiver->SetPos(&shifted, nullptr);
    CHECK(ControlHasBounds(control, window, RC(8, 46 - height, 64 - width, 46)));
    CHECK(GetUpdateRect(control, nullptr, FALSE));
    CHECK(ValidateRect(control, nullptr) && !GetUpdateRect(control, nullptr, FALSE));
    receiver->SetPos(&shifted, nullptr);
    CHECK(GetUpdateRect(control, nullptr, FALSE));

    app->Scroll(window, control, SB_THUMBTRACK, 9999);
    CHECK(receiver->received.size() == 1);
    auto command = receiver->received[0];
    CHECK(command.cid == cidDoScroll && command.pcmh == receiver && !command.pgg);
    CHECK(command.rglw[0] == khidHScroll && command.rglw[1] == scaToVal && command.rglw[2] == 2);
    app->Scroll(window, control, SB_THUMBPOSITION, 15000);
    app->Scroll(window, control, SB_ENDSCROLL, 0);
    CHECK(receiver->received.size() == 1 && vpcex->FDispatchNextCmd() && !vpcex->FDispatchNextCmd());
    CHECK(receiver->received.size() == 2);
    command = receiver->received[1];
    CHECK(command.cid == cidEndScroll && command.rglw[0] == khidHScroll && command.rglw[1] == 8);

    app->Scroll(window, control, SB_PAGEDOWN, 0);
    CHECK(receiver->received.size() == 3 && receiver->received[2].rglw[1] == scaPageDown);
    app->Scroll(window, control, SB_ENDSCROLL, 0);
    CHECK(vpcex->FDispatchNextCmd() && !vpcex->FDispatchNextCmd());
    CHECK(receiver->received.size() == 4 && receiver->received[3].rglw[1] == -1);
    bar->SetValMinMax(0, 4, -4);
    CHECK(bar->Val() == 4 && bar->ValMin() == 4 && bar->ValMax() == 4);
    CHECK(GetScrollPos(control, SB_CTL) == 0);

    static ControlTeardownProbe barTeardown, sizeBoxTeardown;
    CHECK(SetWindowSubclass(control, ObserveControlTeardown, 1, reinterpret_cast<DWORD_PTR>(&barTeardown)));
    CHECK(SetWindowSubclass(sizeControl, ObserveControlTeardown, 1, reinterpret_cast<DWORD_PTR>(&sizeBoxTeardown)));
    bar->Release();
    CHECK(barTeardown.destroyed == 1 && barTeardown.unregistered && !IsWindow(control));
    GraphicsObject::ShutDown();
    CHECK(sizeBoxTeardown.destroyed == 1 && sizeBoxTeardown.unregistered && !IsWindow(sizeControl));
    ReleasePpo(&vpcex);
    return 0;
}
#endif

int main()
{
    auto app = NewObj WindowApp;
    CHECK(app);
    auto &host = KauaiSDL::Main();
    for (int cycle = 0; cycle < 4; ++cycle)
    {
        _putenv_s("KAUAI_FONT_PROVIDER", cycle < 2 ? "freetype" : "gdi");
        const bool nativeFonts = std::strcmp(KauaiFonts::StudioFontProvider(), "freetype") != 0;
        CHECK(app->Open());
        const auto window = static_cast<HWND>(host.NativeWindow());
#ifdef WIN
        CHECK(window && vwig.hwndApp == window && bool(vwig.hdcApp) == nativeFonts);
        if (cycle == 0)
            CHECK(TestNativeScrollbar(app, window) == 0);
#else
        CHECK(window && !nativeFonts);
#endif
        // Kauai must not replace SDL's native window procedure.
        // SDL registers a Unicode class; use W accessors to compare actual
        // procedures rather than distinct ANSI compatibility thunks.
        CHECK(GetWindowLongPtrW(window, GWLP_WNDPROC) == GetClassLongPtrW(window, GCLP_WNDPROC));
        auto sdlWindow = SDL_GetWindowFromID(host.WindowID());
        KauaiSDL::WindowStatus state;
        long property = -1;
        CHECK(sdlWindow && host.WindowState(state) && state.shown && !state.minimized);
        CHECK(app->FSetProp(kpridMaximized, fTrue) && SDL_SyncWindow(sdlWindow));
        CHECK(host.WindowState(state) && state.maximized && IsZoomed(window));
        CHECK(app->FGetProp(kpridMaximized, &property) && property == 1);
        CHECK(host.EnsureInteractive() && SDL_SyncWindow(sdlWindow));
        CHECK(host.WindowState(state) && state.maximized && IsZoomed(window));
        // Simulate the user minimizing through the desktop. Query the actual
        // state, then restore through SDL without relying on a WM_SIZE hook.
        ShowWindow(window, SW_MINIMIZE);
        CHECK(host.WindowState(state) && state.minimized && IsIconic(window));
        CHECK(host.EnsureInteractive() && SDL_SyncWindow(sdlWindow));
        CHECK(host.WindowState(state) && !state.minimized && !IsIconic(window) && state.shown);
        CHECK(app->FSetProp(kpridMaximized, fFalse) && SDL_SyncWindow(sdlWindow));
        CHECK(app->FGetProp(kpridMaximized, &property) && property == 0 && !IsZoomed(window));
        CHECK(app->FSetProp(kpridFullScreen, fTrue) && SDL_SyncWindow(sdlWindow));
        CHECK(app->FGetProp(kpridFullScreen, &property) && property == 1);
        CHECK(host.WindowState(state) && state.fullscreen);
        // Host-driven changes must also be reflected by the application API.
        CHECK(host.SetFullscreen(false) && SDL_SyncWindow(sdlWindow));
        CHECK(app->FGetProp(kpridFullScreen, &property) && property == 0);
        KauaiSDL::Event event;
        for (int i = 0; i < 30; ++i)
            if (!host.Poll(event, 1))
                break;
        std::vector<KauaiPixels::DamageRect> damage;
        host.TakeDamage(damage);
        RECT rectangle = {0, 0, 20, 20};
        CHECK(InvalidateRect(window, &rectangle, FALSE));
        SendMessage(window, WM_PAINT, 0, 0);
        bool exposed = false;
        for (int i = 0; i < 30 && !exposed; ++i)
            if (host.Poll(event, 10) && event.kind == KauaiSDL::EventKind::exposed)
                exposed = true;
        CHECK(exposed && host.TakeDamage(damage) && !damage.empty());
        // SDL turns the OS close request into an event. The application still
        // owns the save/discard decision and the window remains alive meanwhile.
        SendMessage(window, WM_CLOSE, 0, 0);
        bool quit = false;
        for (int i = 0; i < 30 && !quit; ++i)
            if (host.Poll(event, 10) && event.kind == KauaiSDL::EventKind::quit)
                quit = true;
        CHECK(quit && IsWindow(window));
        app->Close();
        CHECK(!host.Active() && !IsWindow(window));
#ifdef WIN
        CHECK(!vwig.hwndApp && !vwig.hdcApp);
#endif
        app->Close(); // Partial/duplicate cleanup is safe.
        CHECK(!app->FSetProp(kpridMaximized, fTrue) && !app->FSetProp(kpridFullScreen, fTrue));
    }
    ReleasePpo(&app);
    std::puts("SDL lifecycle: unmodified SDL window procedure, native exposure/close translated into SDL events, "
              "SDL maximize/fullscreen properties, minimized restore, provider-dependent screen DC and repeated "
              "shutdown passed.");
}
