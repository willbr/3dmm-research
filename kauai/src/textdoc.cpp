/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************
    Author: ShonK
    Project: Kauai
    Reviewed:
    Copyright (c) Microsoft Corporation

    For editing a text file or text stream as a document.  Unlike the edit
    controls in text.h/text.cpp, all the text need not be in memory (this
    uses a FileByteStream) and there can be multiple views on the same text.

***************************************************************************/
#include "frame.h"
#include "clipboard_view_host.h"
#include "document_storage_host.h"
#include "text_selection_host.h"
#include "text_view_edit_host.h"
#include "mm/text_copy.h"
ASSERTNAME
#include "text_file_host.h"

RTCLASS(TextDocumentByteStream)
RTCLASS(TextDocumentByteStreamDisplay)

/***************************************************************************
    Constructor for a text document.
***************************************************************************/
TextDocumentByteStream::TextDocumentByteStream(PDocumentBase pdocb, ulong grfdoc) : DocumentBase(pdocb, grfdoc)
{
    _pbsf = pvNil;
    _pfil = pvNil;
}

/***************************************************************************
    Destructor for a text document.
***************************************************************************/
TextDocumentByteStream::~TextDocumentByteStream(void)
{
    TextFileDocumentHost host(this, _pbsf, _pfil);
    auto objects = host.Objects();
    mm_text_document_dispose(0, &objects);
}

/***************************************************************************
    Create a new document based on the given text file and or text stream.
***************************************************************************/
PTextDocumentByteStream TextDocumentByteStream::PtxdcNew(PFilename pfni, PFileByteStream pbsf, PDocumentBase pdocb, ulong grfdoc)
{
    AssertNilOrPo(pfni, ffniFile);
    AssertNilOrPo(pbsf, 0);
    AssertNilOrPo(pdocb, 0);
    struct Factory : TextDocumentFactoryHost
    {
        PFilename name;
        PFileByteStream stream;
        PDocumentBase parent;
        ulong flags;
    } host;
    host.name = pfni;
    host.stream = pbsf;
    host.parent = pdocb;
    host.flags = grfdoc;
    const MMTextFactoryServices services = {
        &host,
        [](void *v, void **out) -> int {
            auto &h = *static_cast<Factory *>(v);
            return h.Guard([&] {
                *out = NewObj TextDocumentByteStream(h.parent, h.flags);
                return *out != nullptr;
            });
        },
        [](void *v, void *p) -> int {
            auto &h = *static_cast<Factory *>(v);
            return h.Guard([&] { return static_cast<PTextDocumentByteStream>(p)->_FInit(h.name, h.stream); });
        },
        [](void *, void *p) { static_cast<PTextDocumentByteStream>(p)->Release(); }, nullptr};
    void *object;
    mm_text_document_create(&object, 0, &services);
    host.Rethrow();
    return static_cast<PTextDocumentByteStream>(object);
}

/***************************************************************************
    Initialize the TextDocumentByteStream.
***************************************************************************/
bool TextDocumentByteStream::_FInit(PFilename pfni, PFileByteStream pbsf)
{
    AssertNilOrPo(pfni, ffniFile);
    AssertNilOrPo(pbsf, 0);

    TextFileDocumentHost host(this, _pbsf, _pfil);
    auto services = host.Base();
    int result = mm_text_base_init(MM_TEXT_RAW, nullptr, pfni, pbsf, 0, &services);
    host.Rethrow();
    if (result > 0)
        AssertThis(0);
    return result > 0;
}

/***************************************************************************
    Create a new TextDocumentByteStreamDisplay to display the TextDocumentByteStream.
***************************************************************************/
PDocumentDisplayGraphicsObject TextDocumentByteStream::PddgNew(PGraphicsObjectBlock pgcb)
{
    AssertThis(0);
    return TextDocumentByteStreamDisplay::PtxddNew(this, pgcb, _pbsf, vpappb->OnnDefFixed(), fontNil, vpappb->DypTextDef());
}

/***************************************************************************
    Get the current Filename for the doc.  Return false if the doc is not
    currently based on an Filename (it's a new doc or an internal one).
***************************************************************************/
bool TextDocumentByteStream::FGetFni(Filename *pfni)
{
    AssertThis(0);
    AssertBasePo(pfni, 0);
    TextFileDocumentHost host(this, _pbsf, _pfil);
    auto services = host.File();
    int result = mm_text_document_name(MM_TEXT_RAW, pfni, &services);
    host.Rethrow();
    return result > 0;
}

/***************************************************************************
    Save the document and optionally set this fni as the current one.
    If the doc is currently based on an Filename, pfni may be nil, indicating
    that this is a normal save (not save as).  If pfni is not nil and
    fSetFni is false, this just writes a copy of the doc but doesn't change
    the doc one bit.
***************************************************************************/
bool TextDocumentByteStream::FSaveToFni(Filename *pfni, bool fSetFni)
{
    AssertThis(0);
    AssertNilOrPo(pfni, ffniFile);
    Filename fallback;
    TextFileDocumentHost host(this, _pbsf, _pfil);
    auto services = host.File();
    int result = mm_text_document_save(MM_TEXT_RAW, nullptr, pfni, &fallback, fSetFni, &services);
    host.Rethrow();
    return result > 0;
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of a TextDocumentByteStream.
***************************************************************************/
void TextDocumentByteStream::AssertValid(LegacyUlong grf)
{
    TextDocumentByteStream_PAR::AssertValid(0);
    AssertPo(_pbsf, 0);
    AssertNilOrPo(_pfil, 0);
}

/***************************************************************************
    Mark memory for the TextDocumentByteStream.
***************************************************************************/
void TextDocumentByteStream::MarkMem(void)
{
    AssertValid(0);
    TextDocumentByteStream_PAR::MarkMem();
    MarkMemObj(_pbsf);
}
#endif // DEBUG

/***************************************************************************
    Constructor for a text document display gob.
***************************************************************************/
TextDocumentByteStreamDisplay::TextDocumentByteStreamDisplay(PDocumentBase pdocb, PGraphicsObjectBlock pgcb, PFileByteStream pbsf, long onn, ulong grfont, long dypFont)
    : DocumentDisplayGraphicsObject(pdocb, pgcb), _byteText{}
{
    AssertPo(pbsf, 0);
    Assert(vntl.FValidOnn(onn), "bad onn");
    AssertIn(dypFont, 1, kswMax);

    _pbsf = pbsf;
    TextSelectionGraphicsHost host(this);
    const auto measureSpace = [](void *context, MMI32 id, MMU32 style, MMI32 size, MMI32 *width, MMI32 *height) {
        auto &h = *static_cast<TextSelectionGraphicsHost *>(context);
        return h.Guard([&] {
            GraphicsEnvironment graphics(h.view);
            RC bounds;
            achar space = kchSpace;
            graphics.SetFont(id, style, size);
            graphics.GetRcFromRgch(&bounds, &space, 1);
            *width = bounds.Dxp();
            *height = bounds.Dyp();
            return 1;
        });
    };
    mm_byte_text_font_init(&_font, onn, grfont, dypFont, measureSpace, &host);
    host.Rethrow();
}

/***************************************************************************
    Destructor for TextDocumentByteStreamDisplay.
***************************************************************************/
TextDocumentByteStreamDisplay::~TextDocumentByteStreamDisplay(void)
{
    AssertDo(mm_byte_text_dispose(&_byteText), "freeing locked byte-stream view");
}

/***************************************************************************
    Create a new TextDocumentByteStreamDisplay.
***************************************************************************/
PTextDocumentByteStreamDisplay TextDocumentByteStreamDisplay::PtxddNew(PDocumentBase pdocb, PGraphicsObjectBlock pgcb, PFileByteStream pbsf, long onn, ulong grfont, long dypFont)
{
    auto view = static_cast<PTextDocumentByteStreamDisplay>(
        _PddgFinishCreate(NewObj TextDocumentByteStreamDisplay(pdocb, pgcb, pbsf, onn, grfont, dypFont)));
    if (view)
    {
        AssertPo(view, 0);
    }
    return view;
}

struct TextDocumentByteStreamDisplay::ViewHost : DocumentStorageHost
{
    TextDocumentByteStreamDisplay *view;

    explicit ViewHost(TextDocumentByteStreamDisplay *view) : DocumentStorageHost(nullptr), view(view) {}

    static int Register(void *context)
    {
        auto &host = *static_cast<ViewHost *>(context);
        return host.Guard([&] { return host.view->DocumentDisplayGraphicsObject::_FInit(); });
    }

    static int WarnReformat(void *context)
    {
        auto &host = *static_cast<ViewHost *>(context);
        return host.Guard([&] { Warn("Reformatting failed"); return 1; });
    }

    static int ResizeParent(void *context)
    {
        auto &host = *static_cast<ViewHost *>(context);
        return host.Guard([&] { host.view->DocumentDisplayGraphicsObject::_NewRc(); return 1; });
    }

    static int ActivateParent(void *context, int active)
    {
        auto &host = *static_cast<ViewHost *>(context);
        return host.Guard([&] { host.view->DocumentDisplayGraphicsObject::_Activate(active != 0); return 1; });
    }

    static int HideSelection(void *context, MMI32 damageMode)
    {
        auto &host = *static_cast<ViewHost *>(context);
        return host.Guard([&] { host.view->_SwitchSel(fFalse, damageMode == kginDraw); return 1; });
    }

    static const MMByteTextViewServices services;
};

const MMByteTextViewServices TextDocumentByteStreamDisplay::ViewHost::services{Register, WarnReformat, ResizeParent};

/***************************************************************************
    Initialize the TextDocumentByteStreamDisplay.
***************************************************************************/
bool TextDocumentByteStreamDisplay::_FInit(void)
{
    ViewHost host(this);
    const auto allocator = Group::CollectionAllocator();
    int trash = 0;
#ifdef DEBUG
    trash = 1;
#endif
    const auto result = mm_byte_text_view_init(&_byteText, _pbsf->CorePieces(), &_viewport, &allocator, trash,
                                               &ViewHost::services, &host);
    host.Rethrow();
    if (result > 0)
        AssertThis(0);
    return result > 0;
}

/***************************************************************************
    Resize the byte-text viewport and update the document controls.
***************************************************************************/
void TextDocumentByteStreamDisplay::_NewRc(void)
{
    AssertThis(0);
    RC rc;

    GetRc(&rc, cooLocal);
    ViewHost host(this);
    mm_byte_text_view_resize(&_byteText, _pbsf->CorePieces(), &_viewport, rc.Dyp(), _font.line_height,
                             &ViewHost::services, &host);
    host.Rethrow();
}

/***************************************************************************
    Deactivate the TextDocumentByteStreamDisplay - turn off the selection.
***************************************************************************/
void TextDocumentByteStreamDisplay::_Activate(bool fActive)
{
    AssertThis(0);
    static const MMTextViewActivationServices services{ViewHost::ActivateParent, ViewHost::HideSelection};
    ViewHost host(this);
    mm_text_view_activate(fActive, kginMark, &services, &host);
    host.Rethrow();
}

struct TextDocumentByteStreamDisplay::TextMetrics
{
    static MMByteTextMetrics Services(TextSelectionGraphicsHost &host)
    {
        auto view = static_cast<TextDocumentByteStreamDisplay *>(host.view);
        return {&host, static_cast<MMI32>(kdxpIndentTxdd - view->_scrollPosition.horizontal),
                view->_font.tab_width, sizeof(achar), SetFont, MeasureRun};
    }

    static int SetFont(void *context)
    {
        auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
        if (!host.graphics)
        {
            const auto status = TextSelectionGraphicsHost::Prepare(context);
            if (status <= 0)
                return status;
        }
        return host.Guard([&] {
            const auto &font = static_cast<TextDocumentByteStreamDisplay *>(host.view)->_font;
            host.graphics->SetFont(font.id, font.style, font.size);
            return 1;
        });
    }

    static int MeasureRun(void *context, void *text, MMI32 count, MMI32 *width)
    {
        auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
        return host.Guard([&] {
            RC bounds;
            host.graphics->GetRcFromRgch(&bounds, static_cast<achar *>(text), count);
            *width = bounds.Dxp();
            return 1;
        });
    }

    static int FillBackground(void *context, const MMPixelRect *rect)
    {
        auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
        return host.Guard([&] {
            RC bounds(rect->left, rect->top, rect->right, rect->bottom);
            host.graphics->FillRc(&bounds, kacrWhite);
            return 1;
        });
    }

    static int DrawRun(void *context, void *text, MMI32 count, MMI32 x, MMI32 y)
    {
        auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
        return host.Guard([&] {
            host.graphics->DrawRgch(static_cast<achar *>(text), count, x, y, kacrBlack, kacrWhite);
            return 1;
        });
    }

    static int DrawSelection(void *context)
    {
        auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
        return host.Guard([&] {
            static_cast<TextDocumentByteStreamDisplay *>(host.view)->_InvertSel(host.graphics, fTrue);
            return 1;
        });
    }
};

/***************************************************************************
    Draw the contents of the gob.
***************************************************************************/
void TextDocumentByteStreamDisplay::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    AssertThis(0);
    AssertPo(pgnv, 0);
    AssertVarMem(prcClip);

    static const MMByteTextPaint paint{TextMetrics::FillBackground, TextMetrics::DrawRun, TextMetrics::DrawSelection};
    TextSelectionGraphicsHost host(this, pgnv);
    const auto metrics = TextMetrics::Services(host);
    RC bounds;
    GetRc(&bounds, cooLocal);
    const MMPixelRect view{bounds.xpLeft, bounds.ypTop, bounds.xpRight, bounds.ypBottom};
    const MMPixelRect clip{prcClip->xpLeft, prcClip->ypTop, prcClip->xpRight, prcClip->ypBottom};
    achar text[kcchMaxLine];
    mm_byte_text_draw(&_byteText, _pbsf->CorePieces(), &view, &clip, _font.line_height, text, &metrics, &paint,
                      _selection.visible);
    host.Rethrow();
}

/***************************************************************************
    Fetch the characters for the given line.
***************************************************************************/
void TextDocumentByteStreamDisplay::_FetchLineLn(long ln, achar *prgch, long cchMax, long *pcch, long *pichMin)
{
    AssertThis(0);
    MMI32 first = 0, count = 0;
    const int result = mm_byte_text_read_line(&_byteText, _pbsf->CorePieces(), ln, prgch, cchMax, sizeof(achar),
                                              &first, &count);
    Assert(result == MM_DATA_OK || result == MM_DATA_IO, "invalid line fetch");
    *pcch = count;
    if (pvNil != pichMin)
        *pichMin = first;
}

/***************************************************************************
    Return the maximum scroll value for this view of the doc.
***************************************************************************/
long TextDocumentByteStreamDisplay::_ScvMax(bool fVert)
{
    if (fVert)
        return mm_byte_text_scroll_max(&_byteText, _pbsf->CorePieces(), _viewport.visible);

    return mm_byte_text_horizontal_max(&_font);
}

struct TextDocumentByteStreamDisplay::ScrollHost : DocumentStorageHost
{
    TextDocumentByteStreamDisplay *view;

    explicit ScrollHost(TextDocumentByteStreamDisplay *view) : DocumentStorageHost(nullptr), view(view) {}

    static int Maximum(void *context, int axis, MMI32 *maximum)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] {
            *maximum = host.view->_ScvMax(axis == MM_DOC_SCROLL_VERTICAL);
            return 1;
        });
    }

    static int Layout(void *context, MMByteTextScrollLayout *layout)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] {
            auto view = host.view;
            *layout = {view->_pbsf->CorePieces(), view->_viewport.visible, view->_viewport.whole,
                       view->_font.line_height};
            return 1;
        });
    }

    static int Diagnostic(void *context, MMByteTextScrollDiagnostic kind)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] {
            switch (kind)
            {
            case MM_BYTE_SCROLL_BAD_HORIZONTAL:
                Assert(false, "bad scaHorz");
                break;
            case MM_BYTE_SCROLL_BAD_VERTICAL:
                Bug("bad scaVert");
                break;
            case MM_BYTE_SCROLL_PARTIAL_REFORMAT:
                Warn("Reformatting failed");
                break;
            }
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

    static int CaretX(void *context, MMI32 byte, MMI32 *x)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] { *x = host.view->_XpFromIch(byte); return 1; });
    }

    static int Apply(void *context, MMI32 horizontal, MMI32 vertical, MMI32 x, MMI32 y)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] { host.view->_Scroll(horizontal, vertical, x, y); return 1; });
    }
};

/***************************************************************************
    Perform a scroll according to scaHorz and scaVert.
***************************************************************************/
void TextDocumentByteStreamDisplay::_Scroll(long scaHorz, long scaVert, long scvHorz, long scvVert)
{
    AssertThis(0);
    static const MMByteTextScrollServices services{
        ScrollHost::Maximum, ScrollHost::Layout, ScrollHost::Diagnostic,
        {ScrollHost::UpdateScrollbars, ScrollHost::Redraw}};
    RC rc;
    GetRc(&rc, cooLocal);
    ScrollHost host(this);
    mm_byte_text_view_scroll(&_byteText, &_scrollPosition, rc.Dxp(), scaHorz, scaVert, scvHorz, scvVert,
                             &services, &host);
    host.Rethrow();
}

struct TextDocumentByteStreamDisplay::SelectionHost
{
    static int Invert(void *context, MMI32 mode)
    {
        auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
        return host.Guard([&] {
            static_cast<TextDocumentByteStreamDisplay *>(host.view)->_InvertSel(host.graphics, mode == kginDraw);
            return 1;
        });
    }

    static int InvertRange(void *context, MMI32 from, MMI32 to, MMI32 mode)
    {
        auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
        return host.Guard([&] {
            static_cast<TextDocumentByteStreamDisplay *>(host.view)->_InvertIchRange(host.graphics, from, to,
                                                                                  mode == kginDraw);
            return 1;
        });
    }

    static const MMTextSelectionServices services;
};

const MMTextSelectionServices TextDocumentByteStreamDisplay::SelectionHost::services{
    TextSelectionGraphicsHost::Prepare, Invert, InvertRange, TextSelectionGraphicsHost::Now,
    TextSelectionGraphicsHost::BlinkInterval};

/***************************************************************************
    Do idle processing.  If this handler has the active selection, make sure
    the selection is on or off according to rglw[0] (non-zero means on)
    and set rglw[0] to false.  Always return false.
***************************************************************************/
bool TextDocumentByteStreamDisplay::FCmdSelIdle(PCommand pcmd)
{
    AssertThis(0);
    TextSelectionGraphicsHost host(this);
    host.Idle(pcmd, _selection, kginMark, fFalse, SelectionHost::services);
    return fFalse;
}

/***************************************************************************
    Set the selection.
***************************************************************************/
void TextDocumentByteStreamDisplay::SetSel(long ichAnchor, long ichOther, bool fDraw)
{
    AssertThis(0);
    TextSelectionGraphicsHost host(this);
    mm_text_selection_update(&_selection, ichAnchor, ichOther, _pbsf->IbMac(), fDraw ? kginDraw : kginMark, fFalse,
                             &SelectionHost::services, &host);
    host.Rethrow();
}

/***************************************************************************
    Turn the sel on or off according to fOn.
***************************************************************************/
void TextDocumentByteStreamDisplay::_SwitchSel(bool fOn, bool fDraw)
{
    AssertThis(0);
    TextSelectionGraphicsHost host(this);
    mm_text_selection_visibility(&_selection, fOn, fDraw ? kginDraw : kginMark, fFalse, fFalse,
                                 &SelectionHost::services, &host);
    host.Rethrow();
}

/***************************************************************************
    Invert the current selection.
***************************************************************************/
void TextDocumentByteStreamDisplay::_InvertSel(PGraphicsEnvironment pgnv, bool fDraw)
{
    _PaintSelection(pgnv, _selection.anchor, _selection.focus, true, fDraw);
}

/***************************************************************************
    Invert a range.
***************************************************************************/
void TextDocumentByteStreamDisplay::_InvertIchRange(PGraphicsEnvironment pgnv, long ich1, long ich2, bool fDraw)
{
    _PaintSelection(pgnv, ich1, ich2, false, fDraw);
}

void TextDocumentByteStreamDisplay::_PaintSelection(PGraphicsEnvironment pgnv, long ich1, long ich2, bool drawCaret,
                                                   bool fDraw)
{
    AssertThis(0);
    AssertPo(pgnv, 0);
    AssertIn(ich1, 0, _pbsf->IbMac() + 1);
    AssertIn(ich2, 0, _pbsf->IbMac() + 1);

    static const MMByteTextSelectionLayout services{
        TextSelectionGraphicsHost::Bounds,
        [](void *context, MMI32 line, MMI32 byte, MMI32 *x) {
            auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
            return host.Guard([&] {
                *x = static_cast<TextDocumentByteStreamDisplay *>(host.view)->_XpFromLnIch(host.graphics, line, byte);
                return 1;
            });
        }};
    TextSelectionGraphicsHost host(this, pgnv);
    MMTextSelectionRects rects;
    const auto result = mm_text_selection_byte_rects(&_byteText, ich1, ich2, drawCaret,
                                                     kdxpIndentTxdd - _scrollPosition.horizontal, _viewport.visible,
                                                     _font.line_height,
                                                     &services, &host, &rects);
    host.Rethrow();
    if (result > 0)
        host.Paint(rects, fDraw ? kginDraw : kginMark, fDraw ? kginDraw : kginDefault);
}

/***************************************************************************
    Find the row displaying a byte offset. Return -1 before the first
    displayed byte and the number of visible rows after the last one.
***************************************************************************/
long TextDocumentByteStreamDisplay::_LnFromIch(long ich)
{
    AssertThis(0);
    return mm_byte_text_line_index(&_byteText, ich, _viewport.visible);
}

/***************************************************************************
    Return the first byte of the given row. Negative rows return zero.
***************************************************************************/
long TextDocumentByteStreamDisplay::_IchMinLn(long ln)
{
    AssertThis(0);
    return mm_byte_text_line_at(&_byteText, ln, _pbsf->CorePieces()->length);
}

/***************************************************************************
    Return the xp location of the given ich on the given line.
***************************************************************************/
long TextDocumentByteStreamDisplay::_XpFromLnIch(PGraphicsEnvironment pgnv, long ln, long ich)
{
    AssertThis(0);
    AssertPo(pgnv, 0);
    RC rc;
    long cch, ichT;
    achar rgch[kcchMaxLine];

    if (!FIn(ln, 0, LwMin(_viewport.visible, _byteText.lines.count)))
        return 0;

    ichT = _IchMinLn(ln);
    _FetchLineLn(ln, rgch, LwMin(ich - ichT, kcchMaxLine), &cch);
    return _XpFromRgch(pgnv, rgch, cch);
}

/***************************************************************************
    Return the xp location of the given ich.
***************************************************************************/
long TextDocumentByteStreamDisplay::_XpFromIch(long ich)
{
    AssertThis(0);
    TextSelectionGraphicsHost host(this);
    const auto metrics = TextMetrics::Services(host);
    achar text[kcchMaxLine];
    MMI32 x = 0;
    mm_byte_text_measure_caret(&_byteText, _pbsf->CorePieces(), _viewport.visible, ich, text, &metrics, &x);
    host.Rethrow();
    return x;
}

/***************************************************************************
    Return the xp location of the end of the given (rgch, cch), assuming
    it starts at the beginning of a line.
***************************************************************************/
long TextDocumentByteStreamDisplay::_XpFromRgch(PGraphicsEnvironment pgnv, achar *prgch, long cch)
{
    AssertThis(0);
    AssertPo(pgnv, 0);
    TextSelectionGraphicsHost host(this, pgnv);
    const auto metrics = TextMetrics::Services(host);
    MMI32 x = metrics.origin;
    mm_byte_text_measure(&metrics, prgch, cch, &x);
    host.Rethrow();
    return x;
}

/***************************************************************************
    Find the byte nearest the point in the indexed viewport.
***************************************************************************/
long TextDocumentByteStreamDisplay::_IchFromPoint(long xp, long yp)
{
    AssertThis(0);
    TextSelectionGraphicsHost host(this);
    const auto metrics = TextMetrics::Services(host);
    achar text[kcchMaxLine];
    MMI32 result = 0;
    mm_byte_text_hit_point(&_byteText, _pbsf->CorePieces(), xp, yp, _font.line_height, text, &metrics, &result);
    host.Rethrow();
    return result;
}

/***************************************************************************
    Make sure the selection is visible (or at least _selection.focus is).
***************************************************************************/
void TextDocumentByteStreamDisplay::ShowSel(bool fDraw)
{
    AssertThis(0);
    ScrollHost host(this);
    RC rc;
    GetRc(&rc, cooLocal);
    const MMPixelRect bounds{rc.xpLeft, rc.ypTop, rc.xpRight, rc.ypBottom};
    mm_document_scroll_byte_selection(
        &_byteText, _pbsf->CorePieces(), _viewport.visible, _viewport.whole, &_scrollPosition, _selection.anchor, _selection.focus, &bounds,
        ScrollHost::CaretX, &host, ScrollHost::Apply);
    host.Rethrow();
}

/***************************************************************************
    Handle a mousedown in the TextDocumentByteStreamDisplay.
***************************************************************************/
bool TextDocumentByteStreamDisplay::FCmdTrackMouse(PCMD_MOUSE pcmd)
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
                static_cast<TextDocumentByteStreamDisplay *>(host.view)->_Scroll(horizontal, vertical);
                return 1;
            });
        },
        [](void *context, MMI32 x, MMI32 y, int, MMI32 *position) {
            auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
            return host.Guard([&] {
                *position = static_cast<TextDocumentByteStreamDisplay *>(host.view)->_IchFromPoint(x, y);
                return 1;
            });
        },
        nullptr,
        [](void *context, MMI32 anchor, MMI32 focus) {
            auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
            return host.Guard([&] {
                static_cast<TextDocumentByteStreamDisplay *>(host.view)->SetSel(anchor, focus, fTrue);
                return 1;
            });
        },
        [](void *context) {
            auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
            return host.Guard([&] {
                static_cast<TextDocumentByteStreamDisplay *>(host.view)->_SwitchSel(fTrue, fTrue);
                return 1;
            });
        },
        [](void *context) {
            auto &host = *static_cast<TextSelectionGraphicsHost *>(context);
            return host.Guard([&] {
                static_cast<TextDocumentByteStreamDisplay *>(host.view)->ShowSel(fTrue);
                return 1;
            });
        }};
    TextSelectionGraphicsHost host(this);
    host.TrackPointer(pcmd, _selection, nullptr, nullptr, services);
    return fTrue;
}

struct TextDocumentByteStreamDisplay::KeyHost : TextSelectionGraphicsHost
{
    explicit KeyHost(TextDocumentByteStreamDisplay *view) : TextSelectionGraphicsHost(view) {}

    static int Replace(void *context, void *text, MMI32 count, MMI32 anchor, MMI32 focus)
    {
        auto &host = *static_cast<KeyHost *>(context);
        return host.Guard([&] {
            return static_cast<TextDocumentByteStreamDisplay *>(host.view)->FReplace(static_cast<achar *>(text),
                                                                                    count, anchor, focus, fTrue);
        });
    }

    static int Length(void *context, MMI32 *length)
    {
        auto &host = *static_cast<KeyHost *>(context);
        return host.Guard([&] {
            *length = static_cast<TextDocumentByteStreamDisplay *>(host.view)->_pbsf->IbMac();
            return 1;
        });
    }

    static int Select(void *context, MMI32 anchor, MMI32 focus)
    {
        auto &host = *static_cast<KeyHost *>(context);
        return host.Guard([&] {
            static_cast<TextDocumentByteStreamDisplay *>(host.view)->SetSel(anchor, focus, fTrue);
            return 1;
        });
    }

    static int Reveal(void *context)
    {
        auto &host = *static_cast<KeyHost *>(context);
        return host.Guard([&] { static_cast<TextDocumentByteStreamDisplay *>(host.view)->ShowSel(fTrue); return 1; });
    }

    static int Navigate(void *context, const MMTextKeyEvent *key)
    {
        static const MMTextNavigationEffects effects{Select, Reveal};
        auto &host = *static_cast<KeyHost *>(context);
        return host.Guard([&] {
            auto &view = *static_cast<TextDocumentByteStreamDisplay *>(host.view);
            const auto metrics = TextMetrics::Services(host);
            achar text[kcchMaxLine];
            const MMByteTextNavigationLayout layout{view._viewport.visible, view._viewport.whole,
                                                     view._scrollPosition.horizontal, text, &metrics};
            return mm_byte_text_navigate(&view._byteText, view._pbsf->CorePieces(), &layout, &view._selection,
                                         &view._caretColumn, key->action, FPure(key->modifiers & fcustCmd),
                                         FPure(key->modifiers & fcustShift), &effects, &host);
        });
    }
};

/***************************************************************************
    Handle a key down.
***************************************************************************/
bool TextDocumentByteStreamDisplay::FCmdKey(PCMD_KEY pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    static const MMTextKeyEditServices services{NextTextKey<KeyHost>, KeyHost::Replace, KeyHost::Navigate,
                                              KeyHost::Length, nullptr};
    KeyHost host(this);
    DispatchTextKeys(pcmd, false, _selection, services, host);
    return fTrue;
}

/***************************************************************************
    Invalidate all TextDocumentByteStreamDisplays on this text doc.  Also dirties the document.
    Should be called by any code that edits the document.
***************************************************************************/
void TextDocumentByteStreamDisplay::_InvalAllTxdd(long ich, long cchIns, long cchDel)
{
    AssertThis(0);
    TextViewEditHost host(_pdocb, kclsTextDocumentByteStreamDisplay);
    host.Notify(true, ich, cchIns, cchDel, fdocNil, [](void *context, void *view, MMI32 at, MMI32 added, MMI32 removed) {
        auto &host = *static_cast<TextViewEditHost *>(context);
        return host.Guard([&] {
            auto display = static_cast<PDocumentDisplayGraphicsObject>(view);
            static_cast<PTextDocumentByteStreamDisplay>(display)->_InvalIch(at, added, removed);
            return 1;
        });
    });
}

/***************************************************************************
    Invalidate the display from ich.  If we're the active TextDocumentByteStreamDisplay, also redraw.
***************************************************************************/
void TextDocumentByteStreamDisplay::_InvalIch(long ich, long cchIns, long cchDel)
{
    AssertThis(0);
    Assert(!_selection.visible, "why is the sel on during an invalidation?");
    MMByteTextRowChanges change;
    TextSelectionGraphicsHost host(this);
    const auto status = mm_byte_text_refresh_edit(&_byteText, _pbsf->CorePieces(), _viewport.visible, ich, cchIns, cchDel,
                                                  &_selection, &SelectionHost::services, &host, &change);
    host.Rethrow();
    if (status < 0)
        return;
    if (status == 0)
        Warn("Reformatting failed");

    RC bounds;
    GetRc(&bounds, cooLocal);
    const MMPixelRect view{bounds.xpLeft, bounds.ypTop, bounds.xpRight, bounds.ypBottom};
    MMTextRedraw redraw;
    mm_byte_text_edit_redraw(&change, &view, _viewport.visible, _font.line_height, _fActive, &redraw);
    TextSelectionGraphicsHost::ApplyRedraw(this, redraw, _caretColumn);
}

struct TextDocumentByteStreamDisplay::EditHost : ClipboardViewHost
{
    PTextDocumentByteStreamDisplay view;
    PClipboardObject clipboard = nullptr;
    PDocumentBase *output = nullptr;
    const MMByteTextEditServices edit;

    explicit EditHost(PTextDocumentByteStreamDisplay p)
        : view(p), edit{this, Pieces, Hide, Invalidate, Caret, Show}
    {
    }

    MMTextClipboardServices Services() { return {this, MM_TEXT_CLIPBOARD_STREAM, Call, &edit}; }

    static MMPieceTable *Pieces(void *context, void *document)
    {
        auto &host = *static_cast<EditHost *>(context);
        auto stream = document ? static_cast<PTextDocumentByteStream>(static_cast<PDocumentBase>(document))->Pbsf()
                               : host.view->_pbsf;
        return stream ? stream->CorePieces() : nullptr;
    }
    static int Hide(void *context)
    {
        auto &host = *static_cast<EditHost *>(context);
        return host.Guard([&] { host.view->_SwitchSel(fFalse, fTrue); return 1; });
    }
    static int Invalidate(void *context, MMI32 at, MMI32 inserted, MMI32 deleted)
    {
        auto &host = *static_cast<EditHost *>(context);
        return host.Guard([&] { host.view->_InvalAllTxdd(at, inserted, deleted); return 1; });
    }
    static int Caret(void *context, MMI32 at)
    {
        auto &host = *static_cast<EditHost *>(context);
        return host.Guard([&] { host.view->SetSel(at, at, fTrue); return 1; });
    }
    static int Show(void *context)
    {
        auto &host = *static_cast<EditHost *>(context);
        return host.Guard([&] { host.view->ShowSel(fTrue); return 1; });
    }

    static int Call(void *context, MMTextClipboardOperation operation, MMTextClipboardRequest *q)
    {
        auto &host = *static_cast<EditHost *>(context);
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
                q->document = static_cast<PDocumentBase>(TextDocumentByteStream::PtxdcNew());
                return q->document != nullptr;
            case MM_TEXT_CLIPBOARD_PUBLISH: *host.output = document; break;
            case MM_TEXT_CLIPBOARD_RELEASE: document->Release(); break;
            case MM_TEXT_CLIPBOARD_HAS_FORMAT: return Format(host.clipboard, kclsTextDocumentByteStream, nullptr);
            case MM_TEXT_CLIPBOARD_ACQUIRE: return Format(host.clipboard, kclsTextDocumentByteStream, &q->document);
            default: Bug("Unknown byte-stream clipboard operation"); return 0;
            }
            return 1;
        });
    }
};

/***************************************************************************
    Replaces the characters between ich1 and ich2 with the given ones.
***************************************************************************/
bool TextDocumentByteStreamDisplay::FReplace(achar *prgch, long cch, long ich1, long ich2, bool fDraw)
{
    AssertThis(0);
    EditHost host(this);
    return host.Check(mm_byte_text_edit(prgch, cch, ich1, ich2, &host.edit)) > 0;
}

bool TextDocumentByteStreamDisplay::_FCopySel(PDocumentBase *ppdocb)
{
    AssertThis(0);
    EditHost host(this);
    host.output = ppdocb;
    const auto services = host.Services();
    return host.Check(mm_text_clipboard_copy(ppdocb != nullptr, &services)) > 0;
}

void TextDocumentByteStreamDisplay::_ClearSel()
{
    AssertThis(0);
    EditHost host(this);
    const auto services = host.Services();
    host.Check(mm_text_clipboard_clear(&services));
}

bool TextDocumentByteStreamDisplay::_FPaste(PClipboardObject pclip, bool fDoIt, long cid)
{
    AssertThis(0);
    AssertPo(pclip, 0);
    EditHost host(this);
    host.clipboard = pclip;
    const auto services = host.Services();
    return host.Check(mm_text_clipboard_paste(cid == cidPaste, fDoIt, &services)) > 0;
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of a TextDocumentByteStreamDisplay.
***************************************************************************/
void TextDocumentByteStreamDisplay::AssertValid(LegacyUlong grf)
{
    // REVIEW shonk: fill in more
    TextDocumentByteStreamDisplay_PAR::AssertValid(0);
    AssertPo(_pbsf, 0);
    Assert(_byteText.lines.count > 0, "missing byte-stream line starts");
    AssertPvAlloced(_byteText.storage.buffers[0].data, _byteText.storage.buffers[0].capacity);
}

/***************************************************************************
    Mark memory for the TextDocumentByteStreamDisplay.
***************************************************************************/
void TextDocumentByteStreamDisplay::MarkMem(void)
{
    AssertValid(0);
    TextDocumentByteStreamDisplay_PAR::MarkMem();
    MarkMemObj(_pbsf);
    MarkPv(_byteText.storage.buffers[0].data);
}
#endif // DEBUG
