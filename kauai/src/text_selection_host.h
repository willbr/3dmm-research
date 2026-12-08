#ifndef TEXT_SELECTION_HOST_H
#define TEXT_SELECTION_HOST_H

#include <new>
#include "document_storage_host.h"
#include "mm/text_replace.h"

inline int TextKeyAction(long key)
{
    switch (key)
    {
    case kvkHome: return MM_TEXT_KEY_HOME;
    case kvkEnd: return MM_TEXT_KEY_END;
    case kvkLeft: return MM_TEXT_KEY_LEFT;
    case kvkRight: return MM_TEXT_KEY_RIGHT;
    case kvkUp: return MM_TEXT_KEY_UP;
    case kvkDown: return MM_TEXT_KEY_DOWN;
    case kvkPageUp: return MM_TEXT_KEY_PAGE_UP;
    case kvkPageDown: return MM_TEXT_KEY_PAGE_DOWN;
    case kvkBack: return MM_TEXT_KEY_BACKSPACE;
    case kvkDelete: return MM_TEXT_KEY_DELETE;
    default: return MM_TEXT_KEY_NONE;
    }
}

inline MMTextKeyEvent DecodeTextKey(LegacyLong key, LegacyLong character, LegacyLong modifiers, LegacyLong repeat)
{
    return {TextKeyAction(key), static_cast<MMU32>(character), static_cast<MMU32>(modifiers), static_cast<MMI32>(repeat)};
}

template<class Host> int NextTextKey(void *context, MMTextKeyEvent *key)
{
    auto &host = *static_cast<Host *>(context);
    return host.Guard([&] {
        Command next;
        if (!vpcex->FGetNextKey(&next))
            return 0;
        *key = DecodeTextKey(next.rglw[1], next.rglw[0], next.rglw[2], next.rglw[3]);
        return 1;
    });
}

template<class Host>
void DispatchTextKeys(PCMD_KEY key, bool rich, const MMTextSelection &selection,
                      const MMTextKeyEditServices &services, Host &host)
{
#ifdef WIN
    constexpr int crlf = 1;
#else
    constexpr int crlf = 0;
#endif
    const auto first = DecodeTextKey(key->vk, key->ch, key->grfcust, key->cact);
    achar text[MM_TEXT_KEY_BATCH_CAPACITY];
    mm_text_edit_keys(&first, sizeof(achar), crlf, rich, text, &selection, &services, &host);
    host.Rethrow();
}

struct TextSelectionGraphicsHost : DocumentStorageHost
{
    PGraphicsObject view;
    PGraphicsEnvironment graphics;
    bool owns_graphics = false;
    alignas(GraphicsEnvironment) unsigned char storage[sizeof(GraphicsEnvironment)];

    explicit TextSelectionGraphicsHost(PGraphicsObject view, PGraphicsEnvironment graphics = nullptr)
        : DocumentStorageHost(nullptr), view(view), graphics(graphics) {}

    TextSelectionGraphicsHost(const TextSelectionGraphicsHost &) = delete;
    TextSelectionGraphicsHost &operator=(const TextSelectionGraphicsHost &) = delete;

    ~TextSelectionGraphicsHost()
    {
        if (owns_graphics)
            graphics->~GraphicsEnvironment();
    }

    static int Prepare(void *context)
    {
        auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
        return host.Guard([&] {
            if (host.graphics)
                host.graphics->SetGobRc(host.view);
            else
            {
                host.graphics = ::new (host.storage) GraphicsEnvironment(host.view);
                host.owns_graphics = true;
            }
            return 1;
        });
    }

    static int MeasureSpace(void *context, MMI32 id, MMU32 style, MMI32 size, MMI32 *width, MMI32 *height)
    {
        auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
        return host.Guard([&] {
            GraphicsEnvironment graphics(host.view);
            RC bounds;
            achar space = kchSpace;
            graphics.SetFont(id, style, size);
            graphics.GetRcFromRgch(&bounds, &space, 1);
            *width = bounds.Dxp();
            if (height)
                *height = bounds.Dyp();
            return 1;
        });
    }

    static int Now(void *context, MMU32 *time)
    {
        auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
        return host.Guard([&] { *time = TsCurrent(); return 1; });
    }

    static int BlinkInterval(void *context, MMU32 *interval)
    {
        auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
        return host.Guard([&] { *interval = DtsCaret(); return 1; });
    }

    static int Bounds(void *context, MMPixelRect *out)
    {
        auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
        return host.Guard([&] {
            RC bounds;
            host.view->GetRc(&bounds, cooLocal);
            *out = {bounds.xpLeft, bounds.ypTop, bounds.xpRight, bounds.ypBottom};
            return 1;
        });
    }

    static int Capture(void *context, int begin)
    {
        auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
        return host.Guard([&] {
            if (begin)
                vpcex->TrackMouse(host.view);
            else
                vpcex->EndMouseTracking();
            return 1;
        });
    }

    void Idle(PCommand command, MMTextSelection &selection, MMI32 inactiveMode, bool deferDraw,
              const MMTextSelectionServices &services)
    {
        MMI32 active = command->rglw[0];
        mm_text_selection_idle_command(&selection, &active, command->rglw[1], view->Hid(),
                                       inactiveMode, deferDraw, &services, this);
        Rethrow();
        command->rglw[0] = active;
    }

    void TrackPointer(PCMD_MOUSE command, const MMTextSelection &selection, int *wordMode,
                      MMTextCaretColumn *column, const MMTextPointerServices &services)
    {
        const MMTextPointerEvent event{command->xp, command->yp, command->cact, command->cid == cidMouseDown,
                                       FPure(command->grfcust & fcustShift), FPure(command->grfcust & fcustMouse)};
        mm_text_selection_pointer(&event, &selection, wordMode, column, &services, this);
        Rethrow();
    }

    static int ScrollRedraw(void *context, const MMPixelRect *area, MMI32 delta, int mode)
    {
        auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
        return host.Guard([&] {
            RC scroll(area->left, area->top, area->right, area->bottom);
            host.view->Scroll(&scroll, 0, delta, mode);
            return 1;
        });
    }

    static int InvalidateRedraw(void *context, const MMPixelRect *area, int mode)
    {
        auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
        return host.Guard([&] {
            RC dirty(area->left, area->top, area->right, area->bottom);
            host.view->InvalRc(&dirty, mode);
            return 1;
        });
    }

    static const MMTextRedrawServices &RedrawServices()
    {
        static const MMTextRedrawServices services{ScrollRedraw, InvalidateRedraw};
        return services;
    }

    static int InvertCaret(void *context, const MMPixelRect *area)
    {
        auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
        return host.Guard([&] {
            RC rect(area->left, area->top, area->right, area->bottom);
            host.graphics->FillRc(&rect, kacrInvert);
            return 1;
        });
    }

    static int HighlightRange(void *context, const MMPixelRect *area)
    {
        auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
        return host.Guard([&] {
            RC rect(area->left, area->top, area->right, area->bottom);
            host.graphics->HiliteRc(&rect, kacrWhite);
            return 1;
        });
    }

    static const MMTextSelectionPaintServices &PaintServices()
    {
        static const MMTextSelectionPaintServices services{InvertCaret, HighlightRange, InvalidateRedraw};
        return services;
    }
};

#endif
