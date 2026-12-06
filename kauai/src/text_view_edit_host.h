#ifndef TEXT_VIEW_EDIT_HOST_H
#define TEXT_VIEW_EDIT_HOST_H

#include "document_storage_host.h"
#include "mm/text_document.h"

struct TextViewEditHost : DocumentStorageHost
{
    PDocumentBase document;
    LegacyLong view_class;

    TextViewEditHost(PDocumentBase document, LegacyLong view_class)
        : DocumentStorageHost(nullptr), document(document), view_class(view_class) {}

    static int MarkDirty(void *context)
    {
        auto &host = *static_cast<TextViewEditHost *>(context);
        return host.Guard([&] { host.document->SetDirty(); return 1; });
    }

    static int Lookup(void *context, MMI32 index, void **view)
    {
        auto &host = *static_cast<TextViewEditHost *>(context);
        return host.Guard([&] { *view = host.document->PddgGet(index); return *view ? 1 : 0; });
    }

    static int Matches(void *context, void *view)
    {
        auto &host = *static_cast<TextViewEditHost *>(context);
        return host.Guard([&] { return static_cast<PDocumentDisplayGraphicsObject>(view)->FIs(host.view_class); });
    }

    static int Invalidate(void *context, void *view)
    {
        auto &host = *static_cast<TextViewEditHost *>(context);
        return host.Guard([&] { static_cast<PDocumentDisplayGraphicsObject>(view)->InvalRc(nullptr); return 1; });
    }

    void Notify(bool raw, MMI32 at, MMI32 inserted, MMI32 deleted, MMU32 flags, MMTextViewReformat reformat)
    {
        const MMTextDocumentViewServices services{this, MarkDirty, Lookup, Matches, reformat, Invalidate};
        mm_text_document_notify_edit(raw, at, inserted, deleted, flags, &services);
        Rethrow();
    }
};

#endif
