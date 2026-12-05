#ifndef TEXT_SELECTION_HOST_H
#define TEXT_SELECTION_HOST_H

#include <new>
#include "document_storage_host.h"
#include "mm/text_selection.h"

inline int TextNavigationKey(long key)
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
    default: return MM_TEXT_KEY_NONE;
    }
}

struct TextKeyInput
{
    static constexpr long limit = 64;
    achar characters[limit + 1];
    long count, key;
    ulong modifiers;
    int navigation;
};

inline TextKeyInput CollectTextKeys(PCMD_KEY key)
{
    Command next;
    TextKeyInput input{};
    do
    {
        input.key = key->vk;
        input.modifiers = key->grfcust;
        input.navigation = TextNavigationKey(input.key);
        if (input.navigation != MM_TEXT_KEY_NONE || input.key == kvkDelete || input.key == kvkBack)
            break;
        if (key->ch != chNil)
        {
            for (long repeat = 0; repeat < key->cact && input.count < TextKeyInput::limit; ++repeat)
            {
                input.characters[input.count++] = static_cast<achar>(key->ch);
#ifdef WIN
                if (static_cast<achar>(key->ch) == kchReturn)
                    input.characters[input.count++] = kchLineFeed;
#endif
            }
        }
        key = reinterpret_cast<PCMD_KEY>(&next);
    } while (input.count < TextKeyInput::limit && vpcex->FGetNextKey(&next));
    return input;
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

    void Paint(const MMTextSelectionRects &selection, long caret_mode, long range_mode) const
    {
        const auto mode = selection.caret ? caret_mode : range_mode;
        for (unsigned i = 0; i < selection.count; ++i)
        {
            const auto &bounds = selection.rect[i];
            RC rect(bounds.left, bounds.top, bounds.right, bounds.bottom);
            if (mode != kginDraw)
                view->InvalRc(&rect, mode);
            else if (selection.caret)
                graphics->FillRc(&rect, kacrInvert);
            else
                graphics->HiliteRc(&rect, kacrWhite);
        }
    }
};

#endif
