#ifndef TEXT_SELECTION_HOST_H
#define TEXT_SELECTION_HOST_H

#include <new>
#include "document_storage_host.h"
#include "mm/text_selection.h"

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
