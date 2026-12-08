/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************
    Author: ShonK
    Project: Kauai
    Reviewed:
    Copyright (c) Microsoft Corporation

    Rich text document and associated DocumentDisplayGraphicsObject, continued

***************************************************************************/
#include "rich_text_layout.h"
#include "frame.h"
#include "clipboard_view_host.h"
#include "document_storage_host.h"
#include "text_selection_host.h"
#include "text_format_values.h"
#include "mm/rich_text_view.h"
#include "mm/text_copy.h"
ASSERTNAME

RTCLASS(TextRuler)

// The native UI and Marcus share the same formatter through different hosts.
struct TextDocumentGraphicsObject::LayoutHost
{
    using Character = achar;
    using CharacterProperties = CHP;
    using ParagraphProperties = PAP;
    using Rectangle = RC;
    PTextDocumentBase document;
    PGraphicsEnvironment graphics;
    TextDocumentGraphicsObject *view;

    explicit LayoutHost(TextDocumentGraphicsObject *view)
        : document(view->_ptxtb), graphics(view->_pgnv), view(view) {}

    void FetchChp(long cp, CHP *chp, long *limit)
    {
        view->_FetchChp(cp, chp, pvNil, limit);
    }
    void FetchPap(long cp, PAP *pap, long *limit)
    {
        view->_FetchPap(cp, pap, pvNil, limit);
    }
    long CpMac()
    {
        return document->CpMac();
    }
    bool FMinPara(long cp)
    {
        return document->FMinPara(cp);
    }
    void FetchRgch(long cp, long count, achar *text)
    {
        document->FetchRgch(cp, count, text);
    }
    unsigned long Flags(achar ch)
    {
        return GrfchFromCh(ch);
    }
    long Offset(const CHP &chp)
    {
        return chp.dypOffset;
    }
    void SetFont(const CHP &chp)
    {
        graphics->SetFont(chp.onn, chp.grfont, chp.dypFont, tahLeft, tavBaseline);
    }
    void WarmFont()
    {
#ifndef SOC_BUG_1500
        achar ch = kchSpace;
        graphics->DrawRgch(&ch, 1, 0, 0);
#endif
    }
    void GetRcFromRgch(RC *rc, achar *text, long count)
    {
        graphics->GetRcFromRgch(rc, text, count);
    }
    bool FGetObjectRc(long cp, CHP *chp, RC *rc)
    {
        return document->FGetObjectRc(cp, graphics, chp, rc);
    }
};

/***************************************************************************
    Constructor for the text document display GraphicsObject.
***************************************************************************/
TextDocumentGraphicsObject::TextDocumentGraphicsObject(PTextDocumentBase ptxtb, PGraphicsObjectBlock pgcb)
    : TextDocumentGraphicsObject_PAR(ptxtb, pgcb)
{
    AssertBaseThis(0);
    _ptxtb = ptxtb;
    _fMark = (kginMark == pgcb->_gin || kginDefault == pgcb->_gin && kginMark == GraphicsObject::GinDefault());
    _pgnv = pvNil;
}

struct TextDocumentGraphicsObject::LifecycleHost : DocumentStorageHost
{
    TextDocumentGraphicsObject *view;

    explicit LifecycleHost(TextDocumentGraphicsObject *view) : DocumentStorageHost(nullptr), view(view) {}

    MMRichTextViewServices Services() { return {this, Call}; }

    static int ActivateParent(void *context, int active)
    {
        auto &host = *static_cast<LifecycleHost *>(context);
        return host.Guard([&] { host.view->TextDocumentGraphicsObject_PAR::_Activate(active != 0); return 1; });
    }

    static int HideSelection(void *context, MMI32 damageMode)
    {
        auto &host = *static_cast<LifecycleHost *>(context);
        return host.Guard([&] { host.view->_SwitchSel(fFalse, damageMode); return 1; });
    }

    static int Call(void *context, MMRichTextViewOperation operation, MMRichTextViewRequest *request)
    {
        auto &host = *static_cast<LifecycleHost *>(context);
        auto view = host.view;
        auto &q = *request;
        return host.Guard([&] {
            switch (operation)
            {
            case MM_RICH_VIEW_REGISTER:
                return int(view->TextDocumentGraphicsObject_PAR::_FInit());
            case MM_RICH_VIEW_NEW_PORT:
            {
                RC bounds(q.bounds.left, q.bounds.top, q.bounds.right, q.bounds.bottom);
                q.port = GraphicsPort::PgptNewOffscreen(&bounds, q.value);
                break;
            }
            case MM_RICH_VIEW_RETAIN_PORT:
            {
                auto port = view->Pgpt();
                port->AddRef();
                q.port = port;
                break;
            }
            case MM_RICH_VIEW_NEW_FORMATTER:
                view->_pgnv = NewObj GraphicsEnvironment(view, static_cast<PGraphicsPort>(q.port));
                break;
            case MM_RICH_VIEW_RELEASE_PORT:
                static_cast<PGraphicsPort>(q.port)->Release();
                break;
            case MM_RICH_VIEW_HAS_FORMATTER:
                return int(view->_pgnv != pvNil);
            case MM_RICH_VIEW_WIDTH:
                q.value = view->_DxpDoc();
                break;
            case MM_RICH_VIEW_LENGTH:
                q.value = view->_ptxtb->CpMac();
                break;
            case MM_RICH_VIEW_REFLOW:
                view->_Reformat(0, q.value, q.value);
                break;
            case MM_RICH_VIEW_CACHE_DIAGNOSTIC:
                Assert(false, "freeing locked rich-text line cache");
                break;
            case MM_RICH_VIEW_RELEASE_FORMATTER:
                ReleasePpo(&view->_pgnv);
                break;
            }
            return 1;
        });
    }
};

/***************************************************************************
    Destructor for TextDocumentGraphicsObject.
***************************************************************************/
TextDocumentGraphicsObject::~TextDocumentGraphicsObject(void)
{
    AssertBaseThis(0);
    LifecycleHost host(this);
    const auto services = host.Services();
    mm_rich_text_view_dispose(&_lineCache, &services);
    host.Rethrow();
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of a TextDocumentGraphicsObject.
***************************************************************************/
void TextDocumentGraphicsObject::AssertValid(LegacyUlong grf)
{
    TextDocumentGraphicsObject_PAR::AssertValid(0);
    Assert(_lineCache.rows.storage == &_lineCache.storage, "missing rich-text line cache");
    AssertIn(_lineCache.valid, 0, _lineCache.rows.count + 1);
    const auto &buffer = _lineCache.storage.buffers[0];
    if (buffer.data)
        AssertPvAlloced(buffer.data, buffer.capacity);
    AssertPo(_pgnv, 0);
    AssertNilOrPo(_ptrul, 0);
    // REVIEW shonk: TextDocumentGraphicsObject::AssertValid: fill out.
}

/***************************************************************************
    Mark memory for the TextDocumentGraphicsObject.
***************************************************************************/
void TextDocumentGraphicsObject::MarkMem(void)
{
    AssertValid(0);
    TextDocumentGraphicsObject_PAR::MarkMem();
    if (_lineCache.storage.buffers[0].data)
        MarkPv(_lineCache.storage.buffers[0].data);
    MarkMemObj(_pgnv);
}
#endif // DEBUG

/***************************************************************************
    Initialize the text document display gob.
***************************************************************************/
bool TextDocumentGraphicsObject::_FInit(void)
{
    AssertBaseThis(0);
    const auto allocator = Group::CollectionAllocator();
    int trash = 0;
#ifdef DEBUG
    trash = 1;
#endif
    LifecycleHost host(this);
    const auto services = host.Services();
    const auto result = mm_rich_text_view_init(&_lineCache, &allocator, trash, _fMark, &services);
    host.Rethrow();
    if (result > 0)
    {
        AssertThis(0);
    }
    return result > 0;
}

/***************************************************************************
    Deactivate the TextDocumentGraphicsObject - turn off the selection.
***************************************************************************/
void TextDocumentGraphicsObject::_Activate(bool fActive)
{
    AssertThis(0);
    static const MMTextViewActivationServices services{LifecycleHost::ActivateParent, LifecycleHost::HideSelection};
    LifecycleHost host(this);
    mm_text_view_activate(fActive, kginSysInval, &services, &host);
    host.Rethrow();
}

struct TextDocumentGraphicsObject::CacheHost : DocumentStorageHost
{
    TextDocumentGraphicsObject *view;

    explicit CacheHost(TextDocumentGraphicsObject *view) : DocumentStorageHost(&view->_lineCache.storage), view(view) {}

    static int Length(void *context, MMI32 *length)
    {
        auto &host = *static_cast<CacheHost *>(context);
        return host.Guard([&] { *length = host.view->_ptxtb->CpMac(); return 0; });
    }

    static int Format(void *context, MMI32 cp, MMI32 top, MMRichTextLine *line)
    {
        auto &host = *static_cast<CacheHost *>(context);
        if (host.status < 0)
            return host.status;
        return host.Guard([&] { host.view->_CalcLine(cp, top, line); return 0; });
    }

    static int InvalidOffsets(void *context)
    {
        auto &host = *static_cast<CacheHost *>(context);
        return host.Guard([] { Bug("Invalid LINs"); return 0; });
    }

    static int ParagraphStart(void *context, MMI32 cp, int *start)
    {
        auto &host = *static_cast<CacheHost *>(context);
        return host.Guard([&] { *start = host.view->_ptxtb->FMinPara(cp); return 0; });
    }

    static int AllocationStatus(void *context)
    {
        const auto &host = *static_cast<CacheHost *>(context);
        return host.status < 0 ? host.status : 0;
    }

    MMRichTextCacheServices Services() { return {this, Length, Format, InvalidOffsets}; }

    void Check(int result)
    {
        Rethrow();
        if (result < 0)
            throw std::runtime_error("invalid rich-text line cache or formatter");
    }

    void Lookup(int mode, long key, bool calculate, LIN *line, long *index)
    {
        const auto services = Services();
        MMI32 actual = 0;
        Check(mm_rich_text_cache_lookup(&view->_lineCache, mode, key, calculate, &services,
                                       line, index ? &actual : nullptr));
        if (index)
            *index = actual;
    }
};

/***************************************************************************
    Get a line by index, calculating through the requested row when necessary.
***************************************************************************/
void TextDocumentGraphicsObject::_FetchLin(long ilin, LIN *plin, long *pilinActual)
{
    AssertThis(0);
    AssertIn(ilin, 0, kcbMax);
    AssertVarMem(plin);
    AssertNilOrVarMem(pilinActual);

    CacheHost host(this);
    host.Lookup(MM_RICH_CACHE_BY_INDEX, ilin, true, plin, pilinActual);
}

/***************************************************************************
    Find the line containing the character. With calculation disabled, the
    result may be the last cached row before the character.
***************************************************************************/
void TextDocumentGraphicsObject::_FindCp(long cpFind, LIN *plin, long *pilin, bool fCalcLines)
{
    AssertThis(0);
    AssertIn(cpFind, 0, _ptxtb->CpMac());
    AssertNilOrVarMem(pilin);
    AssertNilOrVarMem(plin);

    CacheHost host(this);
    host.Lookup(MM_RICH_CACHE_BY_CHARACTER, cpFind, fCalcLines, plin, pilin);
}

/***************************************************************************
    Find the line at a height measured from the top of the document.
***************************************************************************/
void TextDocumentGraphicsObject::_FindDyp(long dypFind, LIN *plin, long *pilin, bool fCalcLines)
{
    AssertThis(0);
    AssertIn(dypFind, 0, kcbMax);
    AssertNilOrVarMem(pilin);
    AssertNilOrVarMem(plin);

    CacheHost host(this);
    host.Lookup(MM_RICH_CACHE_BY_HEIGHT, dypFind, fCalcLines, plin, pilin);
}
/***************************************************************************
    Reformat cached lines and locate the damage relative to the viewport.
***************************************************************************/
MMRichTextReflow TextDocumentGraphicsObject::_Reformat(long cp, long ccpIns, long ccpDel)
{
    AssertThis(0);
    AssertIn(cp, 0, _ptxtb->CpMac());
    AssertIn(ccpIns, 0, _ptxtb->CpMac() - cp + 1);
    AssertIn(ccpDel, 0, kcbMax);

    const bool clearBackground = _ptxtb->AcrBack() == kacrClear;
    CacheHost host(this);
    const MMRichTextReflowServices services{host.Services(), CacheHost::ParagraphStart, CacheHost::AllocationStatus};
    MMRichTextReflow damage;
    host.Check(mm_rich_text_view_reflow(&_lineCache, &_viewport, cp, ccpIns, ccpDel,
                                       clearBackground, &_fClear, &_caretColumn, &services, &damage));
    return damage;
}
/***************************************************************************
    Calculate the end of the line, the left position of the line, the height
    of the line and the ascent of the line.
***************************************************************************/
void TextDocumentGraphicsObject::_CalcLine(long cpMin, long dypBase, LIN *plin)
{
    LayoutHost host(this);
    KauaiTextLayout::Line line;
    KauaiTextLayout::CalculateLine(host, _DxpDoc(), cpMin, dypBase, &line);
    plin->cpMin = line.cpMin;
    plin->dypTot = line.dypTot;
    plin->ccp = line.ccp;
    plin->xpLeft = line.xpLeft;
    plin->dyp = line.dyp;
    plin->dypAscent = line.dypAscent;
}

struct TextDocumentGraphicsObject::HitHost : DocumentStorageHost
{
    TextDocumentGraphicsObject *view;
    LayoutHost native;
    KauaiTextLayout::LineBinding<LayoutHost> binding;

    explicit HitHost(TextDocumentGraphicsObject *view) : DocumentStorageHost(nullptr), view(view), native(view)
    {
        binding.host = &native;
    }

    MMRichTextHitServices Services()
    {
        return {this,
                [](void *context, MMI32 y, MMRichTextLine *result) {
                    auto &host = *static_cast<HitHost *>(context);
                    return host.Guard([&] {
                        LIN line;
                        host.view->_FindDyp(y, &line);
                        *result = line;
                        return 0;
                    });
                },
                [](void *context, MMI32 *width) {
                    auto &host = *static_cast<HitHost *>(context);
                    return host.Guard([&] { *width = host.view->_DxpDoc(); return 0; });
                },
                [](void *context, MMI32 cp, MMI32 *previous) {
                    auto &host = *static_cast<HitHost *>(context);
                    return host.Guard([&] { *previous = host.view->_ptxtb->CpPrev(cp); return 0; });
                }};
    }

    bool Result(int status, MMI32 character, long *out)
    {
        Rethrow();
        binding.Check(status);
        if (character >= 0)
            *out = character;
        return status > 0;
    }
};

/***************************************************************************
    Get the cp that the point is in.  If fClosest is true, this finds the
    cp boundary that the point is closest to (for traditional selection).
    If fClosest is false, it finds the character that the point is over.
***************************************************************************/
bool TextDocumentGraphicsObject::_FGetCpFromPt(long xp, long yp, long *pcp, bool fClosest)
{
    AssertThis(0);
    AssertVarMem(pcp);

    RC bounds;
    GetRc(&bounds, cooLocal);
    HitHost host(this);
    const auto services = host.Services();
    const auto provider = host.binding.Provider();
    MMI32 character = -1;
    const auto status = mm_rich_text_hit_point(&provider, &services, xp, yp, bounds.ypBottom, _viewport.top,
                                               kdxpIndentTxtg, _scrollPosition.horizontal, fClosest, &character);
    return host.Result(status, character, pcp);
}

struct TextDocumentGraphicsObject::CaretHost : DocumentStorageHost
{
    TextDocumentGraphicsObject *view;

    explicit CaretHost(TextDocumentGraphicsObject *view) : DocumentStorageHost(nullptr), view(view) {}

    static int LineAt(void *context, MMI32 character, MMRichTextLine *line)
    {
        auto &host = *static_cast<CaretHost *>(context);
        return host.Guard([&] { host.view->_FindCp(character, line); return 0; });
    }

    static int Measure(void *context, MMI32 first, MMI32 character, MMI32 *offset)
    {
        auto &host = *static_cast<CaretHost *>(context);
        return host.Guard([&] { *offset = host.view->_DxpFromCp(first, character); return 0; });
    }
};

/***************************************************************************
    Get the vertical bounds of the line containing cp and the horizontal
    position of the cp on the line.  If fView is true, the values are in
    view coordinates. If fView is false, the values are in logical values
    (independent of the current scrolling of the view).
***************************************************************************/
void TextDocumentGraphicsObject::_GetXpYpFromCp(long cp, LegacyLong *pypMin, LegacyLong *pypLim, LegacyLong *pxp, LegacyLong *pypBaseLine, bool fView)
{
    AssertThis(0);
    AssertIn(cp, 0, _ptxtb->CpMac());
    AssertNilOrVarMem(pypMin);
    AssertNilOrVarMem(pypLim);
    AssertNilOrVarMem(pxp);
    AssertNilOrVarMem(pypBaseLine);

    static const MMRichTextCaretServices services{CaretHost::LineAt, CaretHost::Measure};
    CaretHost host(this);
    MMRichTextCaretPosition position;
    const int status = mm_rich_text_view_caret(cp, fView ? &_viewport : nullptr,
                                              fView ? &_scrollPosition : nullptr,
                                              pxp != pvNil, &services, &host, &position);
    if (position.line_found)
    {
        if (pvNil != pypMin)
            *pypMin = position.top;
        if (pvNil != pypLim)
            *pypLim = position.bottom;
    }
    host.Rethrow();
    if (status < 0)
        return;
    if (pvNil != pxp)
        *pxp = position.x;
    if (pvNil != pypBaseLine)
        *pypBaseLine = position.baseline;
}

/***************************************************************************
    Find the xp location of the given cp. Assumes that cpLine is the start
    of the line containing cp. This includes a buffer on the left of
    kdxpIndentTxtg, but doesn't include centering or right justification
    correction.
***************************************************************************/
long TextDocumentGraphicsObject::_DxpFromCp(long cpLine, long cp)
{
    AssertThis(0);
    AssertIn(cpLine, 0, _ptxtb->CpMac());
    AssertIn(cp, cpLine, _ptxtb->CpMac());

    LayoutHost host(this);
    KauaiTextLayout::LineBinding<LayoutHost> binding;
    binding.host = &host;
    const auto provider = binding.Provider();
    MMI32 offset;
    binding.Check(mm_rich_text_measure_caret(&provider, cpLine, cp, kdxpIndentTxtg, &offset));
    return offset;
}

struct TextDocumentGraphicsObject::ReplaceViewHost : DocumentStorageHost
{
    TextDocumentGraphicsObject *view;
    explicit ReplaceViewHost(TextDocumentGraphicsObject *view) : DocumentStorageHost(nullptr), view(view) {}

    PRichTextDocumentGraphicsObject RichView() const { return static_cast<PRichTextDocumentGraphicsObject>(view); }

    static int ParagraphStart(void *context, MMI32 character, int *start)
    {
        auto &host = *static_cast<ReplaceViewHost *>(context);
        return host.Guard([&] { *start = host.view->_ptxtb->FMinPara(character); return 1; });
    }

    static int Step(void *context, MMI32 character, int forward, MMI32 *next)
    {
        auto &host = *static_cast<ReplaceViewHost *>(context);
        return host.Guard([&] {
            auto document = host.view->_ptxtb;
            *next = forward ? document->CpNext(character) : document->CpPrev(character);
            return 1;
        });
    }

    static int Length(void *context, MMI32 *length)
    {
        auto &host = *static_cast<ReplaceViewHost *>(context);
        return host.Guard([&] { *length = host.view->_ptxtb->CpMac(); return 1; });
    }

    static int ReadStyle(void *context, MMI32 character, void *style)
    {
        auto &host = *static_cast<ReplaceViewHost *>(context);
        return host.Guard([&] {
            // Fetch document properties because a derived view can alter display properties.
            static_cast<PRichTextDocument>(host.view->_ptxtb)->FetchChp(character, static_cast<PCHP>(style));
            return 1;
        });
    }

    static int Hide(void *context)
    {
        auto &host = *static_cast<ReplaceViewHost *>(context);
        return host.Guard([&] { host.view->HideSel(); return 1; });
    }

    static int CachedStyle(void *context, void *style)
    {
        auto &host = *static_cast<ReplaceViewHost *>(context);
        auto rich = host.RichView();
        const auto status = mm_text_view_ensure_style(&rich->_selection, &rich->_fValidChp, &rich->_chpIns,
                                                     &insertionStyle, context);
        if (status > 0)
            *static_cast<PCHP>(style) = rich->_chpIns;
        return status;
    }

    static int RangeStyle(void *context, MMI32 first, MMI32 end, void *style)
    {
        return mm_text_view_fetch_style(first, end, style, &insertionStyle, context);
    }

    static int Replace(void *context, void *characters, MMI32 inserted, MMI32 at, MMI32 deleted, void *style)
    {
        auto &host = *static_cast<ReplaceViewHost *>(context);
        return host.Guard([&] {
            auto document = host.view->_ptxtb;
            if (style)
                return static_cast<PRichTextDocument>(document)->FReplaceRgch(characters, inserted, at, deleted,
                                                                            static_cast<PCHP>(style));
            return document->FReplaceRgch(characters, inserted, at, deleted);
        });
    }

    static int Caret(void *context, MMI32 at)
    {
        auto &host = *static_cast<ReplaceViewHost *>(context);
        return host.Guard([&] { host.view->SetSel(at, at); return 1; });
    }

    static int Reveal(void *context)
    {
        auto &host = *static_cast<ReplaceViewHost *>(context);
        return host.Guard([&] { host.view->ShowSel(); return 1; });
    }

    static int RememberStyle(void *context, const void *style)
    {
        auto rich = static_cast<ReplaceViewHost *>(context)->RichView();
        rich->_chpIns = *static_cast<const CHP *>(style);
        rich->_fValidChp = true;
        return 1;
    }

    static const MMTextInsertionStyleServices insertionStyle;
    static const MMTextViewReplaceServices replacement;
};

const MMTextInsertionStyleServices TextDocumentGraphicsObject::ReplaceViewHost::insertionStyle{
    ParagraphStart, Step, Length, ReadStyle};
const MMTextViewReplaceServices TextDocumentGraphicsObject::ReplaceViewHost::replacement{
    Hide, CachedStyle, RangeStyle, Replace, Caret, Reveal, RememberStyle};

/***************************************************************************
    Replaces the characters between cp1 and cp2 with the given ones.
***************************************************************************/
bool TextDocumentGraphicsObject::FReplace(achar *prgch, long cch, long cp1, long cp2)
{
    AssertThis(0);
    AssertIn(cch, 0, kcbMax);
    AssertPvCb(prgch, cch);
    AssertIn(cp1, 0, _ptxtb->CpMac());
    AssertIn(cp2, 0, _ptxtb->CpMac());
    ReplaceViewHost host(this);
    const auto status = mm_text_view_replace(prgch, cch, cp1, cp2, &_selection, nullptr, &host.replacement, &host);
    host.Rethrow();
    return status > 0;
}

struct TextDocumentGraphicsObject::EditViewHost : TextSelectionGraphicsHost
{
    explicit EditViewHost(TextDocumentGraphicsObject *view) : TextSelectionGraphicsHost(view) {}

    TextDocumentGraphicsObject &RichView() const { return *static_cast<TextDocumentGraphicsObject *>(view); }

    static int Select(void *context, MMI32 anchor, MMI32 focus)
    {
        auto &host = *static_cast<EditViewHost *>(context);
        return host.Guard([&] { host.RichView().SetSel(anchor, focus, ginNil); return 1; });
    }

    static int ApplySelection(void *context, MMI32 anchor, MMI32 focus, MMI32 mode)
    {
        auto &host = *static_cast<EditViewHost *>(context);
        return host.Guard([&] {
            host.RichView().TextDocumentGraphicsObject::SetSel(anchor, focus, mode);
            return 1;
        });
    }

    static int Reformat(void *context, MMI32 at, MMI32 inserted, MMI32 deleted, MMRichTextReflow *damage)
    {
        auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
        return host.Guard([&] {
            *damage = static_cast<TextDocumentGraphicsObject *>(host.view)->_Reformat(at, inserted, deleted);
            return 1;
        });
    }

    static int DrawLayout(void *context, MMRichTextEditLayout *layout)
    {
        auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
        return host.Guard([&] {
            auto &view = *static_cast<TextDocumentGraphicsObject *>(host.view);
            RC bounds;
            view.GetRc(&bounds, cooLocal);
            *layout = {{bounds.xpLeft, bounds.ypTop, bounds.xpRight, bounds.ypBottom},
                       view._fActive, view._fClear, view._fMark};
            return 1;
        });
    }

    static int Reflow(void *context, MMI32 at, MMI32 inserted, MMI32 deleted)
    {
        static const MMRichTextEditDamageServices services{Reformat, DrawLayout, &TextSelectionGraphicsHost::RedrawServices()};
        auto &host = *static_cast<EditViewHost *>(context);
        auto *graphics = static_cast<TextSelectionGraphicsHost *>(&host);
        return mm_rich_text_view_reflow_and_redraw(at, inserted, deleted, &host.RichView()._caretColumn,
                                                   &services, graphics);
    }

    static int HasRuler(void *context)
    {
        return static_cast<EditViewHost *>(context)->RichView()._ptrul != nullptr;
    }

    static int SetTab(void *context, MMI32 character)
    {
        auto &host = *static_cast<EditViewHost *>(context);
        return host.Guard([&] {
            auto &view = host.RichView();
            PAP pap;
            view._FetchPap(character, &pap);
            view._ptrul->SetDxpTab(pap.dxpTab);
            return 1;
        });
    }

    static int SetWidth(void *context)
    {
        auto &host = *static_cast<EditViewHost *>(context);
        return host.Guard([&] {
            auto &view = host.RichView();
            view._ptrul->SetDxpDoc(view._DxpDoc());
            return 1;
        });
    }

    static const MMTextRulerServices ruler;
};

const MMTextRulerServices TextDocumentGraphicsObject::EditViewHost::ruler{HasRuler, SetTab, SetWidth};

/***************************************************************************
    Invalidate the display from cp.  If we're the active TextDocumentGraphicsObject, also redraw.
***************************************************************************/
void TextDocumentGraphicsObject::InvalCp(long cp, long ccpIns, long ccpDel)
{
    AssertThis(0);
    AssertIn(cp, 0, _ptxtb->CpMac() + 1);
    AssertIn(ccpIns, 0, _ptxtb->CpMac() + 1 - cp);
    AssertIn(ccpDel, 0, kcbMax);
    Assert(!_selection.visible, "selection is on in InvalCp!");
    static const MMRichTextViewEditServices services{EditViewHost::Select, EditViewHost::Reflow, EditViewHost::ruler};
    EditViewHost host(this);
    mm_rich_text_view_after_edit(&_selection, cp, ccpIns, ccpDel, &services, &host);
    host.Rethrow();
}

struct TextDocumentGraphicsObject::ScrollHost : DocumentStorageHost
{
    TextDocumentGraphicsObject *view;

    explicit ScrollHost(TextDocumentGraphicsObject *view) : DocumentStorageHost(nullptr), view(view) {}

    static int Bounds(void *context, MMPixelRect *result)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] {
            RC bounds;
            host.view->GetRc(&bounds, cooLocal);
            *result = {bounds.xpLeft, bounds.ypTop, bounds.xpRight, bounds.ypBottom};
            return 1;
        });
    }

    static int Height(void *context, MMI32 *height)
    {
        MMPixelRect bounds;
        const auto status = Bounds(context, &bounds);
        if (status > 0)
            *height = bounds.bottom - bounds.top;
        return status;
    }

    static int Find(void *context, int lookup, MMI32 key, MMRichTextScrollLine *result)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] {
            LIN line;
            long index;
            if (lookup == MM_RICH_SCROLL_BY_CHARACTER)
                host.view->_FindCp(key, &line, &index);
            else if (lookup == MM_RICH_SCROLL_BY_HEIGHT)
                host.view->_FindDyp(key, &line, &index);
            else
                host.view->_FetchLin(key, &line, &index);
            *result = {static_cast<MMI32>(index), static_cast<MMI32>(line.cpMin), static_cast<MMI32>(line.dypTot),
                       line.dyp, line.xpLeft, line.ccp};
            return 1;
        });
    }

    static int CaretOffset(void *context, MMI32 lineStart, MMI32 character, MMI32 *offset)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] {
            *offset = host.view->_DxpFromCp(lineStart, character);
            return 1;
        });
    }

    static int Apply(void *context, MMI32 horizontal, MMI32 vertical, MMI32 x, MMI32 y)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] { host.view->_Scroll(horizontal, vertical, x, y); return 1; });
    }

    static int Length(void *context, MMI32 *length)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] { *length = host.view->_ptxtb->CpMac(); return 1; });
    }

    static int DocumentWidth(void *context, MMI32 *width)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] { *width = host.view->_DxpDoc(); return 1; });
    }

    static int Maximum(void *context, int axis, MMI32 *maximum)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] {
            *maximum = host.view->_ScvMax(axis == MM_DOC_SCROLL_VERTICAL);
            return 1;
        });
    }

    static int RulerOrigin(void *context, MMI32 x)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] {
            if (host.view->_ptrul)
                host.view->_ptrul->SetXpLeft(x);
            return 1;
        });
    }

    static int UpdateScrollbars(void *context)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] { host.view->_SetScrollValues(); return 1; });
    }

    static int Redraw(void *context, MMI32 dx, MMI32 dy)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] { host.view->_ScrollDxpDyp(dx, dy); return 1; });
    }

    static int Step(void *context, MMI32 character, int forward, int word, MMI32 *next)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] {
            auto document = host.view->_ptxtb;
            *next = forward ? document->CpNext(character, word != 0) : document->CpPrev(character, word != 0);
            return 1;
        });
    }

    static int Hit(void *context, const MMRichTextScrollLine *row, MMI32 x, MMI32 *character)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] {
            const MMRichTextLine line{row->character, row->top, row->characters, row->left, row->height, 0};
            HitHost hit(host.view);
            const auto services = hit.Services();
            const auto provider = hit.binding.Provider();
            const auto status = mm_rich_text_hit_line(&provider, &services, &line, x, kdxpIndentTxtg,
                                                      host.view->_scrollPosition.horizontal, true, character);
            hit.Rethrow();
            hit.binding.Check(status);
            return status;
        });
    }

    static int Replace(void *context, void *text, MMI32 count, MMI32 anchor, MMI32 focus)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] { return host.view->FReplace(static_cast<achar *>(text), count, anchor, focus); });
    }

    static int Select(void *context, MMI32 anchor, MMI32 focus)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] { host.view->SetSel(anchor, focus); return 1; });
    }

    static int Reveal(void *context)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] { host.view->ShowSel(); return 1; });
    }

    static int Navigate(void *context, const MMTextKeyEvent *key)
    {
        static const MMRichTextNavigationServices services{{Height, Find}, Length, Step, CaretOffset, Hit};
        static const MMTextNavigationEffects effects{Select, Reveal};
        auto &host = *static_cast<ScrollHost *>(context);
        auto &view = *host.view;
        return mm_text_selection_rich_navigate(&view._selection, &view._caretColumn, key->action,
                                               FPure(key->modifiers & fcustCmd), FPure(key->modifiers & fcustShift),
                                               view._scrollPosition.horizontal, &services, &effects, &host);
    }

    MMRichTextScrollLine First() const
    {
        return {view->_viewport.index, view->_viewport.character, view->_viewport.top, 0, 0, 0};
    }
};

/***************************************************************************
    Perform a scroll according to scaHorz and scaVert.
***************************************************************************/
void TextDocumentGraphicsObject::_Scroll(long scaHorz, long scaVert, long scvHorz, long scvVert)
{
    static const MMRichTextViewScrollServices services{
        ScrollHost::Bounds, ScrollHost::Maximum, ScrollHost::RulerOrigin, ScrollHost::Length,
        {ScrollHost::Height, ScrollHost::Find}, {ScrollHost::UpdateScrollbars, ScrollHost::Redraw}};
    ScrollHost host(this);
    mm_rich_text_view_scroll(&_viewport, &_scrollPosition, scaHorz, scaVert, scvHorz, scvVert, kdxpIndentTxtg,
                             &services, &host);
    host.Rethrow();
}

/***************************************************************************
    Move the bits in the window.
***************************************************************************/
void TextDocumentGraphicsObject::_ScrollDxpDyp(long dxp, long dyp)
{
    AssertThis(0);
    RC rcLoc, rcBad1, rcBad2;

    // determine the dirty rectangles and update them
    GetRc(&rcLoc, cooLocal);
    if (_fClear)
    {
        InvalRc(&rcLoc, kginMark);
        vpappb->UpdateMarked();
        return;
    }

    Scroll(&rcLoc, -dxp, -dyp, _fMark ? kginMark : kginDraw);
    if (_fMark)
        vpappb->UpdateMarked();
}

/***************************************************************************
    Update the display of the document.
***************************************************************************/
void TextDocumentGraphicsObject::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    AssertPo(pgnv, 0);
    AssertVarMem(prcClip);

    DrawLines(pgnv, prcClip, kdxpIndentTxtg - _scrollPosition.horizontal, 0, _viewport.index);
    if (_selection.visible)
        _InvertSel(pgnv);
    _SetScrollValues();
}

struct TextDocumentGraphicsObject::DrawHost : DocumentStorageHost
{
    TextDocumentGraphicsObject *view;
    PGraphicsEnvironment graphics;
    RC *clip;
    long x;
    ulong flags;
    LayoutHost native;
    KauaiTextLayout::LineBinding<LayoutHost> binding;
    LIN line;

    DrawHost(TextDocumentGraphicsObject *view, PGraphicsEnvironment graphics, RC *clip, long x, ulong flags)
        : DocumentStorageHost(nullptr), view(view), graphics(graphics), clip(clip), x(x), flags(flags), native(view)
    {
        binding.host = &native;
    }

    MMRichTextDrawServices Services()
    {
        return {this,
                [](void *context, MMI32 index, MMRichTextLine *result) {
                    auto &host = *static_cast<DrawHost *>(context);
                    return host.Guard([&] {
                        host.view->_FetchLin(index, &host.line);
                        *result = host.line;
                        return 0;
                    });
                },
                [](void *context) {
                    auto &host = *static_cast<DrawHost *>(context);
                    return host.Guard([&] {
                        host.graphics->FillRc(host.clip, host.view->_ptxtb->AcrBack());
                        return 0;
                    });
                },
                [](void *context, void *characters, MMI32 count, MMI32 x, MMI32 baseline) {
                    auto &host = *static_cast<DrawHost *>(context);
                    return host.Guard([&] {
                        const auto &chp = host.binding.fetched;
                        host.graphics->SetFont(chp.onn, chp.grfont, chp.dypFont, tahLeft, tavBaseline);
                        host.graphics->DrawRgch(static_cast<achar *>(characters), count, x, baseline + chp.dypOffset,
                                                chp.acrFore, chp.acrBack);
                        return 0;
                    });
                },
                [](void *context, MMI32 character, MMI32 x, MMI32 baseline) {
                    auto &host = *static_cast<DrawHost *>(context);
                    return host.Guard([&] {
                        long left = x;
                        auto &chp = host.binding.fetched;
                        host.view->_ptxtb->FDrawObject(character, host.graphics, &left, baseline + chp.dypOffset,
                                                       &chp, host.clip);
                        return 0;
                    });
                },
                [](void *context, MMRichTextLine *result, MMI32 y) {
                    auto &host = *static_cast<DrawHost *>(context);
                    return host.Guard([&] {
                        host.view->_DrawLinExtra(host.graphics, host.clip, &host.line, host.x, y, host.flags);
                        *result = host.line;
                        return 0;
                    });
                }};
    }
};

/***************************************************************************
    Draws some lines of the document.
***************************************************************************/
void TextDocumentGraphicsObject::DrawLines(PGraphicsEnvironment pgnv, RC *prcClip, long dxp, long dyp, long ilinMin, long ilinLim, ulong grftxtg)
{
    AssertPo(pgnv, 0);
    AssertVarMem(prcClip);

    const MMRichTextDrawRange range = {static_cast<MMI32>(ilinMin), static_cast<MMI32>(ilinLim),
                                      static_cast<MMI32>(_ptxtb->CpMac()), static_cast<MMI32>(_DxpDoc()),
                                      static_cast<MMI32>(dxp), static_cast<MMI32>(dyp),
                                      static_cast<MMI32>(prcClip->ypTop), static_cast<MMI32>(prcClip->ypBottom)};
    DrawHost host(this, pgnv, prcClip, dxp, grftxtg);
    const auto services = host.Services();
    const auto provider = host.binding.Provider();
    const auto status = mm_rich_text_draw_lines(&provider, &range, &services);
    host.Rethrow();
    host.binding.Check(status);
}

/***************************************************************************
    Gives a subclass an opportunity to draw extra stuff associated with
    the line. Default does nothing.
***************************************************************************/
void TextDocumentGraphicsObject::_DrawLinExtra(PGraphicsEnvironment pgnv, PRC prcClip, LIN *plin, long dxp, long yp, ulong grftxtg)
{
}

/***************************************************************************
    Handle a mousedown in the TextDocumentGraphicsObject.
***************************************************************************/
bool TextDocumentGraphicsObject::FCmdTrackMouse(PCMD_MOUSE pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    Assert(pcmd->cid == cidMouseDown || pcmd->cid == cidTrackMouse, 0);
    Assert(vpcex->PgobTracking() == (pcmd->cid == cidMouseDown ? pvNil : this), "Unexpected mouse capture");
    static const MMTextPointerServices services{
        TextSelectionGraphicsHost::Capture, TextSelectionGraphicsHost::Bounds,
        [](void *context, int horizontal, int vertical) {
            auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
            return host.Guard([&] {
                static_cast<TextDocumentGraphicsObject *>(host.view)->_Scroll(horizontal, vertical);
                return 1;
            });
        },
        [](void *context, MMI32 x, MMI32 y, int closest, MMI32 *position) {
            auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
            return host.Guard([&] {
                long character;
                if (!static_cast<TextDocumentGraphicsObject *>(host.view)->_FGetCpFromPt(x, y, &character, closest != 0))
                    return 0;
                *position = character;
                return 1;
            });
        },
        [](void *context, MMI32 character, int forward, MMI32 *word) {
            auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
            return host.Guard([&] {
                auto document = static_cast<TextDocumentGraphicsObject *>(host.view)->_ptxtb;
                *word = forward ? document->CpNext(character, fTrue) : document->CpPrev(character, fTrue);
                return 1;
            });
        },
        [](void *context, MMI32 anchor, MMI32 focus) {
            auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
            return host.Guard([&] {
                static_cast<TextDocumentGraphicsObject *>(host.view)->SetSel(anchor, focus);
                return 1;
            });
        },
        [](void *context) {
            auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
            return host.Guard([&] { static_cast<TextDocumentGraphicsObject *>(host.view)->_SwitchSel(fTrue); return 1; });
        },
        nullptr};
    TextSelectionGraphicsHost host(this);
    host.TrackPointer(pcmd, _selection, &_selectByWord, &_caretColumn, services);
    return fTrue;
}

struct TextDocumentGraphicsObject::SelectionHost
{
    static int Invert(void *context, MMI32 mode)
    {
        auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
        return host.Guard([&] {
            static_cast<TextDocumentGraphicsObject *>(host.view)->_InvertSel(host.graphics, mode);
            return 1;
        });
    }

    static int InvertRange(void *context, MMI32 from, MMI32 to, MMI32 mode)
    {
        auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
        return host.Guard([&] {
            static_cast<TextDocumentGraphicsObject *>(host.view)->_InvertCpRange(host.graphics, from, to, mode);
            return 1;
        });
    }

    static const MMTextSelectionServices services;
};

const MMTextSelectionServices TextDocumentGraphicsObject::SelectionHost::services{
    TextSelectionGraphicsHost::Prepare, Invert, InvertRange, TextSelectionGraphicsHost::Now,
    TextSelectionGraphicsHost::BlinkInterval};

/***************************************************************************
    Do idle processing.  If this handler has the active selection, make sure
    the selection is on or off according to rglw[0] (non-zero means on)
    and set rglw[0] to false.  Always return false.
***************************************************************************/
bool TextDocumentGraphicsObject::FCmdSelIdle(PCommand pcmd)
{
    AssertThis(0);
    TextSelectionGraphicsHost host(this, _pgnv);
    host.Idle(pcmd, _selection, kginDefault, _fMark || _fClear, SelectionHost::services);
    return fFalse;
}

/***************************************************************************
    Get the current selection.
***************************************************************************/
void TextDocumentGraphicsObject::GetSel(long *pcpAnchor, long *pcpOther)
{
    AssertThis(0);
    AssertVarMem(pcpAnchor);
    AssertVarMem(pcpOther);

    *pcpAnchor = _selection.anchor;
    *pcpOther = _selection.focus;
}

/***************************************************************************
    Set the selection.
***************************************************************************/
void TextDocumentGraphicsObject::SetSel(long cpAnchor, long cpOther, long gin)
{
    AssertThis(0);
    TextSelectionGraphicsHost host(this, _pgnv);
    mm_text_selection_update(&_selection, cpAnchor, cpOther, _ptxtb->CpMac() - 1, gin, _fMark || _fClear,
                             &SelectionHost::services, &host);
    host.Rethrow();
}

/***************************************************************************
    Make sure the selection is visible (at least the _selection.focus end of it).
***************************************************************************/
void TextDocumentGraphicsObject::ShowSel(void)
{
    AssertThis(0);
    static const MMRichTextSelectionScrollServices services{ScrollHost::Find, ScrollHost::Bounds,
                                                           ScrollHost::CaretOffset};
    ScrollHost host(this);
    const auto first = host.First();
    mm_document_scroll_rich_selection(&first, _scrollPosition.horizontal, _selection.anchor, _selection.focus,
                                      &services, &host, ScrollHost::Apply);
    host.Rethrow();
}

/***************************************************************************
    Turn the selection off.
***************************************************************************/
void TextDocumentGraphicsObject::HideSel(void)
{
    AssertThis(0);
    TextSelectionGraphicsHost host(this, _pgnv);
    mm_text_selection_visibility(&_selection, fFalse, kginDraw, _fMark || _fClear, fTrue,
                                 &SelectionHost::services, &host);
    host.Rethrow();
}

/***************************************************************************
    Turn the sel on or off according to fOn.
***************************************************************************/
void TextDocumentGraphicsObject::_SwitchSel(bool fOn, long gin)
{
    AssertThis(0);
    TextSelectionGraphicsHost host(this, _pgnv);
    mm_text_selection_visibility(&_selection, fOn, gin, _fMark || _fClear, fFalse,
                                 &SelectionHost::services, &host);
    host.Rethrow();
}

/***************************************************************************
    Invert the current selection.
***************************************************************************/
void TextDocumentGraphicsObject::_InvertSel(PGraphicsEnvironment pgnv, long gin)
{
    _PaintSelection(pgnv, _selection.anchor, _selection.focus, true, gin);
}

/***************************************************************************
    Invert a range.
***************************************************************************/
void TextDocumentGraphicsObject::_InvertCpRange(PGraphicsEnvironment pgnv, long cp1, long cp2, long gin)
{
    _PaintSelection(pgnv, cp1, cp2, false, gin);
}

void TextDocumentGraphicsObject::_PaintSelection(PGraphicsEnvironment pgnv, long cp1, long cp2, bool drawCaret, long gin)
{
    AssertThis(0);
    AssertPo(pgnv, 0);
    AssertIn(cp1, 0, _ptxtb->CpMac());
    AssertIn(cp2, 0, _ptxtb->CpMac());

    static const MMRichTextSelectionLayout services{
        TextSelectionGraphicsHost::Bounds,
        [](void *context, MMI32 character, MMTextSelectionEdge *edge) {
            auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
            return host.Guard([&] {
                auto view = static_cast<TextDocumentGraphicsObject *>(host.view);
                LegacyLong top, bottom, x;
                view->_GetXpYpFromCp(character, &top, &bottom, &x);
                *edge = {static_cast<MMI32>(x), static_cast<MMI32>(top), static_cast<MMI32>(bottom)};
                return 1;
            });
        },
        [](void *context, MMI32 *width) {
            auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
            return host.Guard([&] {
                *width = static_cast<TextDocumentGraphicsObject *>(host.view)->_DxpDoc();
                return 1;
            });
        }};
    TextSelectionGraphicsHost host(this, pgnv);
    MMTextSelectionRects rects;
    const auto result = mm_text_selection_rich_rects(cp1, cp2, drawCaret, kdxpIndentTxtg - _scrollPosition.horizontal,
                                                     &services, &host, &rects);
    host.Rethrow();
    if (result > 0)
        host.Paint(rects, gin, gin);
}

/***************************************************************************
    Handle a key down.
***************************************************************************/
bool TextDocumentGraphicsObject::FCmdKey(PCMD_KEY pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    static const MMTextKeyEditServices services{NextTextKey<ScrollHost>, ScrollHost::Replace, ScrollHost::Navigate,
                                              ScrollHost::Length, ScrollHost::Step};
    ScrollHost host(this);
    DispatchTextKeys(pcmd, true, _selection, services, host);
    return fTrue;
}

/***************************************************************************
    Return the maximum scroll value for this view of the doc.
***************************************************************************/
long TextDocumentGraphicsObject::_ScvMax(bool fVert)
{
    static const MMRichTextViewLimitServices services{ScrollHost::DocumentWidth, ScrollHost::Bounds, ScrollHost::Length};
    ScrollHost host(this);
    MMI32 maximum = 0;
    const int axis = fVert ? MM_DOC_SCROLL_VERTICAL : MM_DOC_SCROLL_HORIZONTAL;
    mm_rich_text_view_scroll_limit(axis, kdxpIndentTxtg, &services, &host, &maximum);
    host.Rethrow();
    return maximum;
}

/***************************************************************************
    Return the logical width of the text "page".
***************************************************************************/
long TextDocumentGraphicsObject::_DxpDoc(void)
{
    return _ptxtb->DxpDef();
}

/***************************************************************************
    Set the tab width.  Default does nothing.
***************************************************************************/
void TextDocumentGraphicsObject::SetDxpTab(long dxp)
{
    AssertThis(0);
}

/***************************************************************************
    Set the document width.  Default calls SetDxpDef on the TextDocumentBase.
***************************************************************************/
void TextDocumentGraphicsObject::SetDxpDoc(long dxp)
{
    AssertThis(0);
    dxp = LwBound(dxp, 1, kcbMax);
    _ptxtb->SetDxpDef(dxp);
}

/***************************************************************************
    Show or hide the ruler.
***************************************************************************/
void TextDocumentGraphicsObject::ShowRuler(bool fShow)
{
    AssertThis(0);
    RC rcAbs, rcRel;
    long dyp;

    if (FPure(fShow) == (_ptrul != pvNil))
        return;

    dyp = _DypTrul();
    if (fShow)
    {
        PGraphicsObject pgob;
        GraphicsObjectBlock gcb;

        pgob = PgobPar();
        if (pvNil == pgob || !pgob->FIs(kclsDocumentScrollGraphicsObject))
            return;

        GetPos(&rcAbs, &rcRel);
        rcAbs.ypTop += dyp;
        SetPos(&rcAbs, &rcRel);

        rcRel.ypBottom = rcRel.ypTop;
        rcAbs.ypBottom = rcAbs.ypTop;
        rcAbs.ypTop -= dyp;
        gcb.Set(HidUnique(), pgob, fgobNil, kginDefault, &rcAbs, &rcRel);

        if (pvNil == (_ptrul = _PtrulNew(&gcb)))
            goto LFail;
    }
    else
    {
        ReleasePpo(&_ptrul);
    LFail:
        GetPos(&rcAbs, &rcRel);
        rcAbs.ypTop -= dyp;
        SetPos(&rcAbs, &rcRel);
    }
}

/***************************************************************************
    Return the height of the ruler.
***************************************************************************/
long TextDocumentGraphicsObject::_DypTrul(void)
{
    AssertThis(0);
    return 0;
}

/***************************************************************************
    Create the ruler.
***************************************************************************/
PTextRuler TextDocumentGraphicsObject::_PtrulNew(PGraphicsObjectBlock pgcb)
{
    AssertThis(0);
    return pvNil;
}

/***************************************************************************
    Get the natural width and height of the view on the document.
***************************************************************************/
void TextDocumentGraphicsObject::GetNaturalSize(long *pdxp, long *pdyp)
{
    AssertThis(0);
    AssertNilOrVarMem(pdxp);
    AssertNilOrVarMem(pdyp);

    if (pvNil != pdxp)
        *pdxp = mm_rich_text_view_natural_width(_DxpDoc(), kdxpIndentTxtg);
    if (pvNil == pdyp)
        return;

    static_assert(kcbMax == MM_STORAGE_LIMIT, "natural height must use the legacy text bound");
    CacheHost host(this);
    const auto services = host.Services();
    MMI32 height;
    host.Check(mm_rich_text_view_natural_height(&_lineCache, &services, &height));
    *pdyp = height;
}

/***************************************************************************
    Constructor for the plain line text document display gob.
***************************************************************************/
LineTextGraphicsDocument::LineTextGraphicsDocument(PTextDocumentBase ptxtb, PGraphicsObjectBlock pgcb, long onn, ulong grfont, long dypFont, long cchTab) : LineTextGraphicsDocument_PAR(ptxtb, pgcb)
{
    static_assert(fontNil == 0, "plain line-text metrics use an unstyled font");
    TextSelectionGraphicsHost host(this);
    mm_line_text_format_init(&_format, onn, grfont, dypFont, cchTab, TextSelectionGraphicsHost::MeasureSpace, &host);
    host.Rethrow();
}

/***************************************************************************
    Static method to create a new plain line text doc display gob.
***************************************************************************/
PLineTextGraphicsDocument LineTextGraphicsDocument::PtxlgNew(PTextDocumentBase ptxtb, PGraphicsObjectBlock pgcb, long onn, ulong grfont, long dypFont, long cchTab)
{
    return static_cast<PLineTextGraphicsDocument>(
        _PddgFinishCreate(NewObj LineTextGraphicsDocument(ptxtb, pgcb, onn, grfont, dypFont, cchTab)));
}

/***************************************************************************
    Get the width of the logical "page".  For a LineTextGraphicsDocument, this is some big
    value, so we do no word wrap.
***************************************************************************/
long LineTextGraphicsDocument::_DxpDoc(void)
{
    static_assert(kswMax == MM_LINE_TEXT_PAGE_WIDTH, "plain line-text page width must match Kauai");
    return MM_LINE_TEXT_PAGE_WIDTH;
}

/***************************************************************************
    Set the tab width.
***************************************************************************/
void LineTextGraphicsDocument::SetDxpTab(long dxp)
{
    AssertThis(0);
    static const MMLineTextTabServices services{ScrollHost::Length, [](void *context, MMI32 at, MMI32 inserted, MMI32 deleted) {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] { host.view->InvalCp(at, inserted, deleted); return 1; });
    }};
    ScrollHost host(this);
    mm_line_text_set_tab_width(&_format, dxp, &services, &host);
    host.Rethrow();
}

/***************************************************************************
    Set the document width.  Does nothing.
***************************************************************************/
void LineTextGraphicsDocument::SetDxpDoc(long dxp)
{
    AssertThis(0);
}

/***************************************************************************
    Get the character properties for display.  These are the same for all
    characters in the LineTextGraphicsDocument.
***************************************************************************/
void LineTextGraphicsDocument::_FetchChp(long cp, PCHP pchp, long *pcpMin, long *pcpLim)
{
    AssertIn(cp, 0, _ptxtb->CpMac());
    AssertVarMem(pchp);
    AssertNilOrVarMem(pcpMin);
    AssertNilOrVarMem(pcpLim);

    MMTextCharacterCache character;
    mm_line_text_fetch_character(&_format, pcpLim ? _ptxtb->CpMac() : 0, &character);
    *pchp = KauaiTextFormat::UnpackCharacter(character.value);
    if (pvNil != pcpMin)
        *pcpMin = character.first;
    if (pvNil != pcpLim)
        *pcpLim = character.end;
}

/***************************************************************************
    Get the paragraph properties for display.  These are constant for all
    characters in the LineTextGraphicsDocument.
***************************************************************************/
void LineTextGraphicsDocument::_FetchPap(long cp, PPAP ppap, long *pcpMin, long *pcpLim)
{
    AssertIn(cp, 0, _ptxtb->CpMac());
    AssertVarMem(ppap);
    AssertNilOrVarMem(pcpMin);
    AssertNilOrVarMem(pcpLim);

    MMTextParagraphCache paragraph;
    mm_line_text_fetch_paragraph(&_format, pcpLim ? _ptxtb->CpMac() : 0, &paragraph);
    *ppap = KauaiTextFormat::UnpackParagraph(paragraph.value);
    if (pvNil != pcpMin)
        *pcpMin = paragraph.first;
    if (pvNil != pcpLim)
        *pcpLim = paragraph.end;
}

struct TextDocumentGraphicsObject::ClipboardHost : ClipboardViewHost
{
    PTextDocumentGraphicsObject view;
    PRichTextDocumentGraphicsObject rich;
    PClipboardObject clipboard = nullptr;
    PDocumentBase *output = nullptr;

    explicit ClipboardHost(PTextDocumentGraphicsObject view)
        : view(view), rich(view->FIs(kclsRichTextDocumentGraphicsObject)
                               ? static_cast<PRichTextDocumentGraphicsObject>(view) : nullptr)
    {
    }

    MMTextClipboardServices Services()
    {
        return {this, rich ? MM_TEXT_CLIPBOARD_RICH : MM_TEXT_CLIPBOARD_PLAIN, Call, nullptr};
    }

    static int Call(void *context, MMTextClipboardOperation operation, MMTextClipboardRequest *q)
    {
        auto &host = *static_cast<ClipboardHost *>(context);
        auto view = host.view;
        auto document = static_cast<PDocumentBase>(q->document);
        return host.Guard([&]() -> int {
            switch (operation)
            {
            case MM_TEXT_CLIPBOARD_SELECTION:
                q->anchor = view->_selection.anchor;
                q->focus = view->_selection.focus;
                break;
            case MM_TEXT_CLIPBOARD_ALLOCATE:
                q->document = static_cast<PDocumentBase>(
                    NewObj TextClipboard(host.rich ? TextClipboard::Kind::Rich : TextClipboard::Kind::Plain));
                return q->document != nullptr;
            case MM_TEXT_CLIPBOARD_COPY:
                return static_cast<TextClipboard *>(document)->FCapture(view->_ptxtb, q->first, q->inserted);
            case MM_TEXT_CLIPBOARD_PUBLISH: *host.output = document; break;
            case MM_TEXT_CLIPBOARD_RELEASE: document->Release(); break;
            case MM_TEXT_CLIPBOARD_CLEAR: view->FReplace(pvNil, 0, q->anchor, q->focus); break;
            case MM_TEXT_CLIPBOARD_HAS_FORMAT: return Format(host.clipboard, kclsTextDocumentBase, nullptr);
            case MM_TEXT_CLIPBOARD_ACQUIRE:
                if (q->format == MM_TEXT_CLIPBOARD_SPAN)
                {
                    if (!Format(host.clipboard, kclsTextClipboard, &q->document))
                        return 0;
                    auto span = static_cast<TextClipboard *>(static_cast<PDocumentBase>(q->document));
                    q->snapshot = &span->Snapshot();
                    q->snapshot_rich = span->FRichPaste();
                    return 1;
                }
                return Format(host.clipboard, q->format == MM_TEXT_CLIPBOARD_RICH ? kclsRichTextDocument
                                                                                 : kclsTextDocumentBase,
                              &q->document);
            case MM_TEXT_CLIPBOARD_SIZE: q->inserted = static_cast<PTextDocumentBase>(document)->CpMac(); break;
            case MM_TEXT_CLIPBOARD_HIDE: view->HideSel(); break;
            case MM_TEXT_CLIPBOARD_SHOW: view->ShowSel(); break;
            case MM_TEXT_CLIPBOARD_BUMP_UNDO: view->_ptxtb->BumpCombineUndo(); break;
            case MM_TEXT_CLIPBOARD_IS_RICH: return document->FIs(kclsRichTextDocument);
            case MM_TEXT_CLIPBOARD_PLAIN_STYLE: host.rich->_EnsureChpIns(); break;
            case MM_TEXT_CLIPBOARD_PASTE_PLAIN:
                if (q->snapshot)
                {
                    auto bytes = q->snapshot->bytes.buffers[0].data;
                    if (host.rich)
                        return static_cast<PRichTextDocument>(view->_ptxtb)->FReplaceRgch(
                            bytes, q->inserted, q->first, q->deleted, &host.rich->_chpIns);
                    return view->_ptxtb->FReplaceRgch(bytes, q->inserted, q->first, q->deleted);
                }
                if (host.rich)
                    return static_cast<PRichTextDocument>(view->_ptxtb)->FReplaceTxtb(
                        static_cast<PTextDocumentBase>(document), 0, q->inserted, q->first, q->deleted, &host.rich->_chpIns);
                return view->_ptxtb->FReplaceTxtb(static_cast<PTextDocumentBase>(document),
                                                 0, q->inserted, q->first, q->deleted);
            case MM_TEXT_CLIPBOARD_PASTE_RICH:
                if (q->snapshot)
                    return static_cast<PRichTextDocument>(view->_ptxtb)->FReplaceSpan(*q->snapshot, q->first, q->deleted);
                return static_cast<PRichTextDocument>(view->_ptxtb)->FReplaceTxrd(
                    static_cast<PRichTextDocument>(document), 0, q->inserted, q->first, q->deleted);
            case MM_TEXT_CLIPBOARD_CARET: view->SetSel(q->first, q->first); break;
            default: Bug("Unknown text clipboard operation"); return 0;
            }
            return 1;
        });
    }
};

bool TextDocumentGraphicsObject::_FCopySel(PDocumentBase *ppdocb)
{
    AssertThis(0);
    AssertNilOrVarMem(ppdocb);
    ClipboardHost host(this);
    host.output = ppdocb;
    const auto services = host.Services();
    return host.Check(mm_text_clipboard_copy(ppdocb != nullptr, &services)) > 0;
}

void TextDocumentGraphicsObject::_ClearSel()
{
    AssertThis(0);
    ClipboardHost host(this);
    const auto services = host.Services();
    host.Check(mm_text_clipboard_clear(&services));
}

bool TextDocumentGraphicsObject::_FPaste(PClipboardObject pclip, bool fDoIt, long cid)
{
    AssertThis(0);
    AssertPo(pclip, 0);
    ClipboardHost host(this);
    host.clipboard = pclip;
    const auto services = host.Services();
    return host.Check(mm_text_clipboard_paste(cid == cidPaste, fDoIt, &services)) > 0;
}

/***************************************************************************
    Constructor for a rich text document display gob.
***************************************************************************/
RichTextDocumentGraphicsObject::RichTextDocumentGraphicsObject(PRichTextDocument ptxrd, PGraphicsObjectBlock pgcb) : RichTextDocumentGraphicsObject_PAR(ptxrd, pgcb)
{
}

/***************************************************************************
    Create a new rich text document display GraphicsObject.
***************************************************************************/
PRichTextDocumentGraphicsObject RichTextDocumentGraphicsObject::PtxrgNew(PRichTextDocument ptxrd, PGraphicsObjectBlock pgcb)
{
    return static_cast<PRichTextDocumentGraphicsObject>(
        _PddgFinishCreate(NewObj RichTextDocumentGraphicsObject(ptxrd, pgcb)));
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of a RichTextDocumentGraphicsObject.
***************************************************************************/
void RichTextDocumentGraphicsObject::AssertValid(LegacyUlong grf)
{
    RichTextDocumentGraphicsObject_PAR::AssertValid(0);
    AssertNilOrPo(_ptrul, 0);
}
#endif // DEBUG

/***************************************************************************
    Get the character properties for displaying the given cp.
***************************************************************************/
void RichTextDocumentGraphicsObject::_FetchChp(long cp, PCHP pchp, long *pcpMin, long *pcpLim)
{
    ((PRichTextDocument)_ptxtb)->FetchChp(cp, pchp, pcpMin, pcpLim);
}

/***************************************************************************
    Get the paragraph properties for displaying the given cp.
***************************************************************************/
void RichTextDocumentGraphicsObject::_FetchPap(long cp, PPAP ppap, long *pcpMin, long *pcpLim)
{
    ((PRichTextDocument)_ptxtb)->FetchPap(cp, ppap, pcpMin, pcpLim);
}

/***************************************************************************
    Set the selection for the RichTextDocumentGraphicsObject.  Invalidates _chpIns if the selection
    changes.
***************************************************************************/
void RichTextDocumentGraphicsObject::SetSel(long cpAnchor, long cpOther, long gin)
{
    AssertThis(0);
    static const MMRichTextSelectionUpdateServices services{EditViewHost::ApplySelection, EditViewHost::ruler};
    EditViewHost host(this);
    mm_rich_text_selection_update(&_selection, &_fValidChp, cpAnchor, cpOther, _ptxtb->CpMac() - 1, gin,
                                  &services, &host);
    host.Rethrow();
}

/***************************************************************************
    Make sure the _chpIns is valid.
***************************************************************************/
void RichTextDocumentGraphicsObject::_EnsureChpIns(void)
{
    AssertThis(0);
    ReplaceViewHost host(this);
    mm_text_view_ensure_style(&_selection, &_fValidChp, &_chpIns, &host.insertionStyle, &host);
    host.Rethrow();
}

/***************************************************************************
    Replaces the characters between cp1 and cp2 with the given ones.
***************************************************************************/
bool RichTextDocumentGraphicsObject::FReplace(achar *prgch, long cch, long cp1, long cp2)
{
    AssertIn(cch, 0, kcbMax);
    AssertPvCb(prgch, cch);
    AssertIn(cp1, 0, _ptxtb->CpMac());
    AssertIn(cp2, 0, _ptxtb->CpMac());
    CHP chp;
    ReplaceViewHost host(this);
    const auto status = mm_text_view_replace(prgch, cch, cp1, cp2, &_selection, &chp, &host.replacement, &host);
    host.Rethrow();
    return status > 0;
}

struct RichTextDocumentGraphicsObject::FormatViewHost : DocumentStorageHost
{
    RichTextDocumentGraphicsObject *view;
    void *value, *difference;

    FormatViewHost(RichTextDocumentGraphicsObject *view, void *value, void *difference)
        : DocumentStorageHost(nullptr), view(view), value(value), difference(difference) {}

    static int ReadTyping(void *context, MMTextCharacter *typing)
    {
        auto &host = *static_cast<FormatViewHost *>(context);
        return host.Guard([&] {
            host.view->_EnsureChpIns();
            *typing = KauaiTextFormat::PackCharacter(host.view->_chpIns);
            return 1;
        });
    }

    static int ReadEdit(void *context, MMTextCharacter *value, MMTextCharacter *difference)
    {
        auto &host = *static_cast<FormatViewHost *>(context);
        return host.Guard([&] {
            *value = KauaiTextFormat::PackCharacter(*static_cast<PCHP>(host.value));
            if (difference)
                *difference = KauaiTextFormat::PackCharacter(*static_cast<PCHP>(host.difference));
            return 1;
        });
    }

    static int WriteTyping(void *context, const MMTextCharacter *typing)
    {
        auto &host = *static_cast<FormatViewHost *>(context);
        return host.Guard([&] { host.view->_chpIns = KauaiTextFormat::UnpackCharacter(*typing); return 1; });
    }

    static int Visibility(void *context, int visible, MMI32 mode)
    {
        auto &host = *static_cast<FormatViewHost *>(context);
        return host.Guard([&] { host.view->_SwitchSel(visible != 0, mode); return 1; });
    }

    static int Apply(void *context, MMI32 first, MMI32 count, int paragraph, int expand)
    {
        auto &host = *static_cast<FormatViewHost *>(context);
        return host.Guard([&] {
            auto document = static_cast<PRichTextDocument>(host.view->_ptxtb);
            if (paragraph)
                return document->FApplyPap(first, count, static_cast<PPAP>(host.value), static_cast<PPAP>(host.difference),
                                           nullptr, nullptr, expand != 0);
            return document->FApplyChp(first, count, static_cast<PCHP>(host.value), static_cast<PCHP>(host.difference));
        });
    }

    static int ApplyTab(void *context, MMI32 first, MMI32 count, int, int expand)
    {
        auto &host = *static_cast<FormatViewHost *>(context);
        return host.Guard([&] {
            auto document = static_cast<PRichTextDocument>(host.view->_ptxtb);
            long firstOut = first, endOut = first + count;
            return document->FApplyPap(first, count, static_cast<PPAP>(host.value), static_cast<PPAP>(host.difference),
                                       &firstOut, &endOut, expand != 0);
        });
    }

    static int Select(void *context, MMI32 anchor, MMI32 focus)
    {
        auto &host = *static_cast<FormatViewHost *>(context);
        return host.Guard([&] { host.view->SetSel(anchor, focus); return 1; });
    }

    static int Reveal(void *context)
    {
        auto &host = *static_cast<FormatViewHost *>(context);
        return host.Guard([&] { host.view->ShowSel(); return 1; });
    }

    bool Format(bool paragraph, bool expand)
    {
        static const MMTextViewFormatServices services{ReadTyping, ReadEdit, WriteTyping, Visibility, Apply, Select, Reveal};
        const auto status = mm_text_view_apply_format(&view->_selection, paragraph, expand, difference != nullptr,
                                                      &view->_fValidChp, &services, this);
        Rethrow();
        return status > 0;
    }

    void FormatTabs()
    {
        static const MMTextViewFormatServices services{nullptr, nullptr, nullptr, Visibility, ApplyTab, Select, Reveal};
        mm_text_view_apply_tabs(&view->_selection, &services, this);
        Rethrow();
    }
};

/***************************************************************************
    Apply the given character properties to the current selection.
***************************************************************************/
bool RichTextDocumentGraphicsObject::FApplyChp(PCHP pchp, PCHP pchpDiff)
{
    AssertThis(0);
    AssertVarMem(pchp);
    AssertNilOrVarMem(pchpDiff);
    return FormatViewHost(this, pchp, pchpDiff).Format(false, false);
}

/***************************************************************************
    Apply the given paragraph properties to the current selection.
***************************************************************************/
bool RichTextDocumentGraphicsObject::FApplyPap(PPAP ppap, PPAP ppapDiff, bool fExpand)
{
    AssertThis(0);
    AssertVarMem(ppap);
    AssertNilOrVarMem(ppapDiff);
    return FormatViewHost(this, ppap, ppapDiff).Format(true, fExpand);
}

/***************************************************************************
    Set the tab width for the currently selected paragraph(s).
***************************************************************************/
void RichTextDocumentGraphicsObject::SetDxpTab(long dxp)
{
    AssertThis(0);
    static_assert(MM_TEXT_POINTS_PER_INCH == kdzpInch, "ruler units must agree");
    PAP old{}, value{};
    value.dxpTab = static_cast<short>(mm_text_view_tab_width(dxp));
    FormatViewHost(this, &value, &old).FormatTabs();
}

static_assert(cidChooseFont == MM_TEXT_PROP_FONT && cidJustifyLeft == MM_TEXT_PROP_LEFT &&
                  cidJustifyCenter == MM_TEXT_PROP_CENTER && cidJustifyRight == MM_TEXT_PROP_RIGHT &&
                  cidIndentNone == MM_TEXT_PROP_INDENT_NONE && cidIndentFirst == MM_TEXT_PROP_INDENT_FIRST &&
                  cidIndentRest == MM_TEXT_PROP_INDENT_REST && cidIndentAll == MM_TEXT_PROP_INDENT_ALL &&
                  cidBold == MM_TEXT_PROP_BOLD && cidItalic == MM_TEXT_PROP_ITALIC &&
                  cidUnderline == MM_TEXT_PROP_UNDERLINE && cidChooseFontSize == MM_TEXT_PROP_SIZE &&
                  cidPlain == MM_TEXT_PROP_PLAIN && cidChooseSubSuper == MM_TEXT_PROP_OFFSET,
              "rich-text command IDs must agree");
static_assert(fontNil == 0 && fontBold == 1 && fontItalic == 2 && fontUnderline == 4 &&
                  jcLeft == 0 && jcRight == 1 && jcCenter == 2 && jcLim == 3 &&
                  ndNone == 0 && ndFirst == 1 && ndRest == 2 && ndAll == 3 && ndLim == 4,
              "rich-text format values must agree");

struct RichTextDocumentGraphicsObject::PropertyCommandHost : DocumentStorageHost
{
    RichTextDocumentGraphicsObject *view;
    PCommand command;

    PropertyCommandHost(RichTextDocumentGraphicsObject *view, PCommand command)
        : DocumentStorageHost(nullptr), view(view), command(command) {}

    static int ReadTyping(void *context, MMTextCharacter *typing)
    {
        auto &host = *static_cast<PropertyCommandHost *>(context);
        return host.Guard([&] {
            host.view->_EnsureChpIns();
            *typing = KauaiTextFormat::PackCharacter(host.view->_chpIns);
            return 1;
        });
    }

    static int ReadParagraph(void *context, MMI32 character, MMTextParagraph *paragraph)
    {
        auto &host = *static_cast<PropertyCommandHost *>(context);
        return host.Guard([&] {
            PAP value;
            static_cast<PRichTextDocument>(host.view->_ptxtb)->FetchPap(character, &value);
            *paragraph = KauaiTextFormat::PackParagraph(value);
            return 1;
        });
    }

    static int LookupFont(void *context, MMI32 *font)
    {
        auto &host = *static_cast<PropertyCommandHost *>(context);
        return host.Guard([&] {
            auto group = host.command->pgg;
            String requested;
            long found;
            if (!group || group->IvMac() != 1 || !requested.FSetData(group->QvGet(0), group->Cb(0)) ||
                !vntl.FGetOnn(&requested, &found))
                return 0;
            *font = found;
            return 1;
        });
    }

    static int CheckFont(void *context, MMI32 font, int *checked)
    {
        auto &host = *static_cast<PropertyCommandHost *>(context);
        return host.Guard([&] {
            auto group = host.command->pgg;
            if (!group || group->IvMac() != 1)
                return 0;
            String requested, current;
            const auto bytes = group->Cb(0);
            auto data = group->PvLock(0);
            const auto status = host.Guard([&] { return requested.FSetData(data, bytes); });
            group->Unlock();
            if (status <= 0)
                return status;
            vntl.GetStn(font, &current);
            *checked = current.FEqual(&requested);
            return 1;
        });
    }

    static int Prompt(void *context, int offset, MMI32 *value)
    {
        auto &host = *static_cast<PropertyCommandHost *>(context);
        return host.Guard([&] {
            long chosen = *value;
            if (!(offset ? host.view->_FGetOtherSubSuper(&chosen) : host.view->_FGetOtherSize(&chosen)))
                return 0;
            *value = chosen;
            return 1;
        });
    }

    static void PublishArgument(void *context, MMI32 value)
    {
        static_cast<PropertyCommandHost *>(context)->command->rglw[0] = value;
    }

    static int ApplyCharacter(void *context, const MMTextCharacter *value, const MMTextCharacter *difference)
    {
        auto &host = *static_cast<PropertyCommandHost *>(context);
        return host.Guard([&] {
            auto native = KauaiTextFormat::UnpackCharacter(*value);
            auto old = KauaiTextFormat::UnpackCharacter(*difference);
            return host.view->FApplyChp(&native, &old);
        });
    }

    static int ApplyParagraph(void *context, const MMTextParagraph *value, const MMTextParagraph *difference)
    {
        auto &host = *static_cast<PropertyCommandHost *>(context);
        return host.Guard([&] {
            auto native = KauaiTextFormat::UnpackParagraph(*value);
            auto old = KauaiTextFormat::UnpackParagraph(*difference);
            return host.view->FApplyPap(&native, &old);
        });
    }

    static const MMTextFormatCommandServices services;
};

const MMTextFormatCommandServices RichTextDocumentGraphicsObject::PropertyCommandHost::services{
    ReadTyping, ReadParagraph, LookupFont, CheckFont, Prompt, PublishArgument, ApplyCharacter, ApplyParagraph};

/***************************************************************************
    Apply a character or paragraph property
***************************************************************************/
bool RichTextDocumentGraphicsObject::FCmdApplyProperty(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    PropertyCommandHost host(this, pcmd);
    const auto status = mm_text_format_command(pcmd->cid, pcmd->rglw[0], &host.services, &host);
    host.Rethrow();
    return status > 0;
}

/***************************************************************************
    Get a font size from the user.
***************************************************************************/
bool RichTextDocumentGraphicsObject::_FGetOtherSize(long *pdypFont)
{
    AssertThis(0);
    AssertVarMem(pdypFont);

    TrashVar(pdypFont);
    return fFalse;
}

/***************************************************************************
    Get the amount to sub/superscript from the user.
***************************************************************************/
bool RichTextDocumentGraphicsObject::_FGetOtherSubSuper(long *pdypOffset)
{
    AssertThis(0);
    AssertVarMem(pdypOffset);

    TrashVar(pdypOffset);
    return fFalse;
}

/***************************************************************************
    Apply a character or paragraph property
***************************************************************************/
bool RichTextDocumentGraphicsObject::FSetColor(AbstractColor *pacrFore, AbstractColor *pacrBack)
{
    AssertThis(0);
    AssertNilOrPo(pacrFore, 0);
    AssertNilOrPo(pacrBack, 0);
    CHP chp, chpDiff;

    chp.Clear();
    chpDiff.Clear();

    if (pvNil != pacrFore)
    {
        chp.acrFore = *pacrFore;
        chpDiff.acrFore.SetToInvert();
        if (chpDiff.acrFore == chp.acrFore)
            chpDiff.acrFore.SetToClear();
    }
    if (pvNil != pacrBack)
    {
        chp.acrBack = *pacrBack;
        chpDiff.acrBack.SetToInvert();
        if (chpDiff.acrBack == chp.acrBack)
            chpDiff.acrBack.SetToClear();
    }

    return FApplyChp(&chp, &chpDiff);
}

/***************************************************************************
    Enable, check/uncheck property commands.
***************************************************************************/
bool RichTextDocumentGraphicsObject::FEnablePropCmd(PCommand pcmd, ulong *pgrfeds)
{
    int checked = 0;
    PropertyCommandHost host(this, pcmd);
    const auto status = mm_text_format_command_checked(pcmd->cid, pcmd->rglw[0], &_selection, &checked,
                                                       &host.services, &host);
    host.Rethrow();
    *pgrfeds = fedsEnable | (checked ? fedsCheck : fedsUncheck);
    return status > 0;
}
