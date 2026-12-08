#ifndef TEXT_REPLACE_HOST_H
#define TEXT_REPLACE_HOST_H
#include "mm/text_replace.h"
struct TextDocumentBase::ReplaceHost : DocumentHost
{
    explicit ReplaceHost(TextDocumentBase *p) : DocumentHost(p)
    {
    }
    static int Invalidate(void *v, MMI32 at, MMI32 ins, MMI32 del)
    {
        auto &h = *static_cast<ReplaceHost *>(v);
        return h.Guard([&] {
            h.doc->_InvalCache(at, ins, del);
            return 1;
        });
    }
    static MMI32 Characters(void *v)
    {
        return static_cast<ReplaceHost *>(v)->doc->CpMac();
    }
    MMTextReplaceBaseServices Services()
    {
        MMTextReplaceBaseServices s = {};
        s.context = this;
        s.translate = [](void *v, MMTextLocation *p, int system) -> int {
            return static_cast<ReplaceHost *>(v)->Translate(p, system);
        };
        s.destination = [](void *v) {
            return static_cast<ReplaceHost *>(v)->doc->_pbsf->CorePieces();
        };
        s.pieces = Pieces;
        s.files = KauaiWorkingFileServices();
        s.invalidate = Invalidate;
        s.validate = [](void *v) { AssertPo(static_cast<ReplaceHost *>(v)->doc, fobjAssertFull); };
        s.notify = [](void *v, MMI32 at, MMI32 ins, MMI32 del, MMU32 flags) -> int {
            auto &h = *static_cast<ReplaceHost *>(v);
            return h.Guard([&] {
                h.doc->InvalAllDdg(at, ins, del, flags);
                return 1;
            });
        };
        return s;
    }
    static MMTextLocation Location(const FileLocation &location)
    {
        return {FileObject::CoreFileRegistration(location.pfil), static_cast<MMU32>(location.fp), location.cb};
    }
    bool ApplyLocation(const MMTextReplaceRequest &q)
    {
        AssertPo(doc, fobjAssertFull);
        AssertIn(q.at, 0, doc->CpMac());
        AssertIn(q.deleted, 0, doc->CpMac() - q.at);
        const auto services = Services();
        const int result = mm_text_replace_base(sizeof(achar), &q, &services);
        Rethrow();
        return result > 0;
    }
    static MMTextReplaceRequest Request(int kind, void *data, MMI32 ins, MMI32 at, MMI32 del, MMU32 flags)
    {
        MMTextReplaceRequest q = {};
        q.kind = kind;
        q.data = data;
        q.inserted = ins;
        q.at = at;
        q.deleted = del;
        q.flags = flags;
        return q;
    }
};
struct RichTextDocument::ReplaceHost : FormatHost
{
    TextDocumentBase::ReplaceHost base;
    explicit ReplaceHost(RichTextDocument *p) : FormatHost(p), base(p)
    {
    }
    void Rethrow()
    {
        base.Rethrow();
        FormatHost::Rethrow();
    }
    static MMTextReplaceRequest Request(int kind, void *data, MMI32 ins, MMI32 at, MMI32 del, MMU32 flags)
    {
        return TextDocumentBase::ReplaceHost::Request(kind, data, ins, at, del, flags);
    }
    int Call(const MMTextReplaceRequest &q, bool qualified)
    {
        return Guard([&] {
            if (q.kind == MM_TEXT_REPLACE_LOCATION)
            {
                if (qualified)
                    return base.ApplyLocation(q);
                const auto file = KauaiFileObjectForBlock(KauaiWorkingFileServices(), q.location.file);
                FileLocation location = {file, static_cast<FilePosition>(q.location.offset), q.location.bytes};
                return file && rich->FReplaceFlo(&location, q.copy != 0, q.at, q.deleted,
                                                 static_cast<short>(q.system), q.flags);
            }
            if (q.kind == MM_TEXT_REPLACE_STREAM)
            {
                auto stream = static_cast<PFileByteStream>(q.stream);
                return qualified
                           ? rich->TextDocumentBase::FReplaceBsf(stream, q.source, q.inserted, q.at, q.deleted, q.flags)
                           : rich->FReplaceBsf(stream, q.source, q.inserted, q.at, q.deleted, q.flags);
            }
            return qualified ? rich->TextDocumentBase::FReplaceRgch(const_cast<void *>(q.data), q.inserted, q.at,
                                                                    q.deleted, q.flags)
                             : rich->FReplaceRgch(const_cast<void *>(q.data), q.inserted, q.at, q.deleted, q.flags);
        });
    }
    MMTextReplaceRichServices Services()
    {
        MMTextReplaceRichServices s = {};
        s.context = this;
        s.base = base.Services();
        s.edit = Edit();
        s.has_character = chp != nullptr;
        s.has_paragraph = pap != nullptr;
        s.characters = [](void *v) -> MMI32 { return static_cast<ReplaceHost *>(v)->rich->CpMac(); };
        s.replace_base = [](void *v, const MMTextReplaceRequest *q) -> int {
            return static_cast<ReplaceHost *>(v)->Call(*q, true);
        };
        s.replace_virtual = [](void *v, const MMTextReplaceRequest *q) -> int {
            return static_cast<ReplaceHost *>(v)->Call(*q, false);
        };
        s.adjust = [](void *v, MMI32 at, MMI32 ins, MMI32 del) -> int {
            auto &h = *static_cast<ReplaceHost *>(v);
            return h.Guard([&] {
                h.rich->_AdjustMpe(at, ins, del);
                return 1;
            });
        };
        s.too_much = [](void *) { PushErc(ercRtxdTooMuchText); };
        s.validate_apply = [](void *v, MMI32 at, MMI32 span) {
            auto doc = static_cast<ReplaceHost *>(v)->rich;
            AssertIn(at, 0, doc->CpMac());
            AssertIn(span, 1, doc->CpMac() + 1 - at);
        };
        s.diagnostic = [](void *, int kind) {
            if (kind == MM_TEXT_REPLACE_BAD_LOCATION)
            {
                Assert(false, "bad flo");
            }
            else if (kind == MM_TEXT_REPLACE_BAD_SOURCE)
            {
                Assert(false, "bad cpSrc");
            }
            else if (kind == MM_TEXT_REPLACE_PARA_BEFORE)
            {
                Assert(false, "new para before old one");
            }
            else
            {
                Assert(false, "new para after old one");
            }
        };
        s.notify = [](void *v, MMI32 at, MMI32 ins, MMI32 del, MMU32 flags) -> int {
            auto &h = *static_cast<ReplaceHost *>(v);
            return h.Guard([&] {
                h.rich->InvalAllDdg(at, ins, del, flags);
                return 1;
            });
        };
        return s;
    }
};
#endif
