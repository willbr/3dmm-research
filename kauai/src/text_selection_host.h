#ifndef TEXT_SELECTION_HOST_H
#define TEXT_SELECTION_HOST_H

#include <new>
#include "document_storage_host.h"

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
};

#endif
