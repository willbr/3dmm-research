/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************
    Author: ShonK
    Project: Kauai
    Reviewed:
    Copyright (c) Microsoft Corporation

    Clipboard object implementation.

***************************************************************************/
#ifdef KAUAI_SDL3
#include "sdl_host.h"
#include "mm/native_text.h"
#include <memory>
#endif
#include "frame.h"
ASSERTNAME
#include "clipboard_view_host.h"
#ifdef WIN
static_assert(kclfmUniText == CF_UNICODETEXT && kclfmSbText == CF_TEXT, "clipboard format ABI changed");
#endif

RTCLASS(ClipboardObject)

PClipboardObject vpclip;
ClipboardObject _clip;

struct ClipboardObject::Host : ClipboardViewHost
{
    ClipboardObject *clip;
    PDocumentBase *output = nullptr;
#ifdef KAUAI_SDL3
    std::unique_ptr<void, decltype(&mm_clipboard_text_free)> text{nullptr, mm_clipboard_text_free};
#endif

    explicit Host(ClipboardObject *clip) : clip(clip) {}

    int Check(int result)
    {
        return result < 0 ? ClipboardViewHost::Check(result) : result;
    }

    MMClipboardServices Services()
    {
        MMClipboardServices s = {};
        s.context = this;
#if defined(KAUAI_SDL3)
        s.transport = MM_CLIPBOARD_TEXT;
#elif defined(WIN)
        s.transport = MM_CLIPBOARD_FORMATS;
#else
        s.transport = MM_CLIPBOARD_UNAVAILABLE;
#endif
#ifdef WIN
        s.byte_format = kclfmSbText;
        s.wide_format = kclfmUniText;
#endif
        s.text_format = kclfmText;
        s.payload_format = kclsTextClipboard;
        s.text_unit = sizeof(achar);
        s.max_bytes = kcbMax;
        s.call = Call;
        return s;
    }

#ifdef KAUAI_SDL3
    bool ReadText(MMClipboardRequest *q)
    {
        if (KauaiSDL::Main().OwnsClipboard())
            return false;
        try
        {
            std::string utf8;
            MMClipboardTextBuffer decoded{};
            if (!KauaiSDL::Main().GetClipboardText(utf8) ||
                !mm_clipboard_decode_utf8(mm_native_text_host(), utf8.data(), (utf8.size)(), sizeof(achar), &decoded))
                return false;
            text.reset(decoded.data);
            q->buffer = text.get();
            q->bytes = decoded.bytes;
            return true;
        }
        catch (const std::bad_alloc &)
        {
            return false;
        }
    }

    static bool PublishText(const MMClipboardRequest &request)
    {
        try
        {
            const std::unique_ptr<char, decltype(&mm_clipboard_text_free)> utf8(
                mm_clipboard_encode_utf8(mm_native_text_host(), request.buffer, request.bytes, sizeof(achar)),
                mm_clipboard_text_free);
            return utf8 && KauaiSDL::Main().SetClipboardText(utf8.get());
        }
        catch (const std::bad_alloc &)
        {
            return false;
        }
    }
#endif

    static int Call(void *context, MMClipboardOperation operation, MMClipboardRequest *q)
    {
        auto &host = *static_cast<Host *>(context);
        auto clip = host.clip;
        auto document = static_cast<PDocumentBase>(q->document);
        return host.Guard([&]() -> int {
            switch (operation)
            {
            case MM_CLIPBOARD_HAS_VIEWS: return document->Cddg() > 0;
            case MM_CLIPBOARD_RENAME: document->UpdateName(); break;
            case MM_CLIPBOARD_RETAIN: document->AddRef(); break;
            case MM_CLIPBOARD_RELEASE: document->Release(); break;
            case MM_CLIPBOARD_ACTIVATE: document->ActivateDmd(); break;
            case MM_CLIPBOARD_OPEN_VIEW: return document->PdmdNew() != nullptr;
            case MM_CLIPBOARD_COPY_FOR_VIEW:
                q->editable = static_cast<TextClipboard *>(document)->PdocbCopy();
                return q->editable != nullptr;
            case MM_CLIPBOARD_EXPORT_DOCUMENT: document->ExportFormats(clip); break;
            case MM_CLIPBOARD_IS_FORMAT: return document->FIs(q->format);
            case MM_CLIPBOARD_DOCUMENT_FORMAT: return document->FGetFormat(q->format, host.output);
            case MM_CLIPBOARD_PUBLISH_DOCUMENT: *host.output = document; break;
            case MM_CLIPBOARD_DIAGNOSTIC:
                switch (q->diagnostic)
                {
                case MM_CLIPBOARD_BUSY_SET: Bug("can't change the clipboard while exporting or importing"); break;
                case MM_CLIPBOARD_BUSY_READ: Bug("can't import the clipboard while exporting or importing"); break;
                case MM_CLIPBOARD_BUSY_WRITE: Bug("Already exporting or importing"); break;
                default: Bug("not exporting"); break;
                }
                break;
            case MM_CLIPBOARD_IMPORT_DOCUMENT:
            {
                AssertPvCb(q->buffer, q->bytes);
                Assert(clip->_clipboard.current, 0);
                bool delay = q->delay != 0;
                const bool imported = vpappb->FImportClip(q->format, q->buffer, q->bytes,
                                                         q->output ? &document : nullptr,
                                                         q->allow_delay ? &delay : nullptr);
                q->document = document;
                q->delay = delay;
                return imported;
            }

#if defined(KAUAI_SDL3)
            case MM_CLIPBOARD_READ_TEXT: return host.ReadText(q);
            case MM_CLIPBOARD_OPEN_WRITE: break;
            case MM_CLIPBOARD_ALLOCATE_EXPORT:
            {
                HQ handle;
                if (!FAllocHq(&handle, q->bytes, fmemClear, mprNormal))
                    return 0;
                q->handle = handle;
                break;
            }
            case MM_CLIPBOARD_LOCK_DATA:
                q->buffer = PvLockHq(static_cast<HQ>(q->handle));
                q->bytes = CbOfHq(static_cast<HQ>(q->handle));
                break;
            case MM_CLIPBOARD_UNLOCK_DATA: UnlockHq(static_cast<HQ>(q->handle)); break;
            case MM_CLIPBOARD_PUBLISH_EXPORT: return PublishText(*q);
            case MM_CLIPBOARD_FREE_EXPORT:
            {
                auto handle = static_cast<HQ>(q->handle);
                FreePhq(&handle);
                break;
            }
            case MM_CLIPBOARD_CLOSE: break;
#elif defined(WIN)
            case MM_CLIPBOARD_OPEN_READ:
                return GetClipboardOwner() != vwig.hwndApp && OpenClipboard(vwig.hwndApp);
            case MM_CLIPBOARD_NEXT_FORMAT:
                q->format = static_cast<MMI32>(EnumClipboardFormats(q->format));
                return q->format != 0;
            case MM_CLIPBOARD_GET_DATA:
                q->handle = GetClipboardData(q->format);
                return q->handle != hNil;
            case MM_CLIPBOARD_LOCK_DATA:
                q->buffer = GlobalLock(q->handle);
                q->bytes = static_cast<MMI32>(GlobalSize(q->handle));
                break;
            case MM_CLIPBOARD_UNLOCK_DATA: GlobalUnlock(q->handle); break;
            case MM_CLIPBOARD_CLOSE: CloseClipboard(); break;
            case MM_CLIPBOARD_OPEN_WRITE:
                if (!OpenClipboard(vwig.hwndApp))
                    return 0;
                if (!EmptyClipboard())
                {
                    CloseClipboard();
                    return 0;
                }
                break;
            case MM_CLIPBOARD_ALLOCATE_EXPORT:
                q->handle = GlobalAlloc(GMEM_DDESHARE | GMEM_MOVEABLE | GMEM_ZEROINIT, q->bytes);
                return q->handle != nullptr;
            case MM_CLIPBOARD_PUBLISH_EXPORT: return SetClipboardData(q->format, q->handle) != nullptr;
            case MM_CLIPBOARD_FREE_EXPORT: return GlobalFree(q->handle) == nullptr;
#endif

            default: Bug("unsupported clipboard transport operation"); return 0;
            }
            return 1;
        });
    }
};

ClipboardObject::ClipboardObject()
{
    vpclip = this;
    AssertThis(0);
}

bool ClipboardObject::FDocIsClip(PDocumentBase pdocb)
{
    AssertThis(0);
    AssertNilOrPo(pdocb, 0);
    Host host(this);
    const auto services = host.Services();
    return host.Check(mm_clipboard_is_document(&_clipboard, pdocb, &services)) > 0;
}

void ClipboardObject::Show()
{
    AssertThis(0);
    Host host(this);
    const auto services = host.Services();
    host.Check(mm_clipboard_show(&_clipboard, &services));
}

void ClipboardObject::Set(PDocumentBase pdocb, bool fExport)
{
    AssertThis(0);
    AssertNilOrPo(pdocb, 0);
    Host host(this);
    const auto services = host.Services();
    host.Check(mm_clipboard_set(&_clipboard, pdocb, fExport, &services));
}

bool ClipboardObject::FGetFormat(long cls, PDocumentBase *ppdocb)
{
    AssertThis(0);
    AssertNilOrVarMem(ppdocb);
    Host host(this);
    host.output = ppdocb;
    const auto services = host.Services();
    return host.Check(mm_clipboard_get(&_clipboard, cls, ppdocb != nullptr, &services)) > 0;
}

void ClipboardObject::Import()
{
    AssertThis(0);
    Host host(this);
    const auto services = host.Services();
    host.Check(mm_clipboard_invalidate(&_clipboard, &services));
}

bool ClipboardObject::FInitExport()
{
    AssertThis(0);
    Host host(this);
    const auto services = host.Services();
    return host.Check(mm_clipboard_begin_export(&_clipboard, &services)) > 0;
}

void *ClipboardObject::PvExport(long cb, long clfm)
{
    AssertThis(0);
    AssertIn(cb, 1, kcbMax);
    Host host(this);
    const auto services = host.Services();
    void *buffer;
    host.Check(mm_clipboard_export_buffer(&_clipboard, cb, clfm, &buffer, &services));
    return buffer;
}

void ClipboardObject::EndExport()
{
    AssertThis(0);
    Host host(this);
    const auto services = host.Services();
    host.Check(mm_clipboard_end_export(&_clipboard, &services));
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of a ClipboardObject.
***************************************************************************/
void ClipboardObject::AssertValid(LegacyUlong grf)
{
    ClipboardObject_PAR::AssertValid(0);
    AssertNilOrPo(static_cast<PDocumentBase>(_clipboard.document), 0);
    Assert(!_clipboard.exporting || !_clipboard.importing, "both importing and exporting!");
}

/***************************************************************************
    Mark memory for the ClipboardObject.
***************************************************************************/
void ClipboardObject::MarkMem(void)
{
    AssertValid(0);
    ClipboardObject_PAR::MarkMem();
    MarkMemObj(static_cast<PDocumentBase>(_clipboard.document));
#ifdef KAUAI_SDL3
    MarkHq(static_cast<HQ>(_clipboard.export_handle));
#endif
}
#endif // DEBUG
