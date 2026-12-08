/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "sdl_host.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>
#include "frame.h"
#undef size
bool SendExternalClipboardEvent();
ASSERTNAME
void FrameMain(void)
{
}
#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            std::fprintf(stderr, "Clipboard check failed at %d\n", __LINE__);                                          \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)
static void Pump()
{
    for (int i = 0; i < 20; ++i)
        vpappb->PumpHostEvent();
}

class ClipboardMdiWindow : public DocumentMDIWindow
{
  public:
    ClipboardMdiWindow(PDocumentBase document, PGraphicsObjectBlock block) : DocumentMDIWindow(document, block) {}
};

class RefusedDocumentView : public DocumentDisplayGraphicsObject
{
    RefusedDocumentView(PDocumentBase document, PGraphicsObjectBlock block) : DocumentDisplayGraphicsObject(document, block) {}

    bool _FInit() override
    {
        DocumentDisplayGraphicsObject::_FInit();
        return false;
    }

  public:
    static PDocumentDisplayGraphicsObject Create(PDocumentBase document, PGraphicsObjectBlock block)
    {
        return _PddgFinishCreate(NewObj RefusedDocumentView(document, block));
    }
};

static int CheckDocumentViewLifetime(PGraphicsObject root)
{
    auto document = RichTextDocument::PtxrdNew();
    CHECK(document);
    const auto initialReferences = document->CactRef();
    RC bounds(0, 0, 64, 64);
    GraphicsObjectBlock windowBlock(12400, root, fgobNil, kginDraw, &bounds);
    auto window = NewObj ClipboardMdiWindow(document, &windowBlock);
    CHECK(window);
    GraphicsObjectBlock firstBlock(12401, window, fgobNil, kginDraw, &bounds);
    auto first = DocumentDisplayGraphicsObject::PddgNew(document, &firstBlock);
    CHECK(first && first->Pdmd() == window && document->PddgActive() == first);
    CHECK(document->CactRef() == initialReferences + 1);

    GraphicsObjectBlock refusedBlock(12402, window, fgobNil, kginDraw, &bounds);
    CHECK(!RefusedDocumentView::Create(document, &refusedBlock));
    CHECK(document->PddgActive() == first && document->PddgGet(1) == nullptr && window->PgobFirstChild() == first);
    CHECK(document->CactRef() == initialReferences + 1);

    GraphicsObjectBlock secondBlock(12403, window, fgobNil, kginDraw, &bounds);
    auto second = document->PddgNew(&secondBlock);
    CHECK(second);
    CHECK(second->Pdmd() == window && document->PddgActive() == second && !first->FActive());
    CHECK(document->CactRef() == initialReferences + 2);
    ReleasePpo(&second);
    CHECK(document->PddgActive() == first && document->PddgGet(1) == nullptr);
    CHECK(document->CactRef() == initialReferences + 1);

    ReleasePpo(&window);
    CHECK(document->PddgGet(0) == nullptr && document->CactRef() == initialReferences);
    ReleasePpo(&document);
    return 0;
}

static bool External(const std::string &text)
{
    auto &host = KauaiSDL::Main();
    if (!host.SetClipboardText(text))
        return false;
    Pump();
    // SDL's dummy backend owns an isolated clipboard. Deliver the same event
    // SDL sends when another application replaces the system clipboard.
    if (!SendExternalClipboardEvent())
        return false;
    Pump();
    return !host.OwnsClipboard();
}
static bool Contents(const std::string &expected)
{
    PDocumentBase document = nullptr;
    if (!vpclip->FGetFormat(kclsTextDocumentBase, &document))
        return false;
    auto text = static_cast<PTextDocumentBase>(document);
    std::vector<achar> buffer(text->CpMac());
    text->FetchRgch(0, text->CpMac(), buffer.data());
    bool matches = buffer.size() == expected.size();
    for (std::size_t i = 0; matches && i < buffer.size(); ++i)
        matches = static_cast<unsigned char>(buffer[i]) == static_cast<unsigned char>(expected[i]);
    if (!matches)
    {
        std::fprintf(stderr, "Clipboard contents: expected %zu units, got %zu:", expected.size(), buffer.size());
        for (auto unit : buffer)
            std::fprintf(stderr, " %02x", static_cast<unsigned>(static_cast<unsigned char>(unit)));
        std::fprintf(stderr, "\n");
    }
    ReleasePpo(&document);
    return matches;
}
template<class Actual, class Expected>
static bool PaintPixels(PGraphicsPort port, Actual actual, Expected expected, std::uint32_t initial = 0xffffffffU)
{
    constexpr int pixels = 64 * 64;
    auto buffer = reinterpret_cast<std::uint32_t *>(port->PrgbLockPixels());
    if (!buffer || port->CbRow() != 64 * sizeof(*buffer))
    {
        if (buffer)
            port->Unlock();
        return false;
    }
    const std::vector<std::uint32_t> original(buffer, buffer + pixels);
    std::fill_n(buffer, pixels, initial);
    actual();
    const std::vector<std::uint32_t> observed(buffer, buffer + pixels);
    std::fill_n(buffer, pixels, initial);
    expected();
    const bool matches = std::equal(observed.begin(), observed.end(), buffer) &&
                         std::any_of(observed.begin(), observed.end(), [initial](std::uint32_t pixel) {
                             return pixel != initial;
                         });
    std::copy(original.begin(), original.end(), buffer);
    port->Unlock();
    return matches;
}

class RecordingRuler : public TextRuler
{
  public:
    explicit RecordingRuler(PGraphicsObjectBlock block) : TextRuler(block) {}

    void SetDxpTab(long width) override { _tab = width; _refreshes += 't'; }
    void SetDxpDoc(long width) override { _width = width; _refreshes += 'w'; }
    void SetXpLeft(long x) override { _left = x; ++_origins; }
    long Tab() const { return _tab; }
    long Width() const { return _width; }
    long Left() const { return _left; }
    int Origins() const { return _origins; }
    const std::string &Refreshes() const { return _refreshes; }

  private:
    long _tab = 0, _width = 0, _left = 0;
    int _origins = 0;
    std::string _refreshes;
};

class ScrollableRichView : public RichTextDocumentGraphicsObject
{
  public:
    ScrollableRichView(PRichTextDocument document, PGraphicsObjectBlock block)
        : RichTextDocumentGraphicsObject(document, block) {}

    bool Init() { return _FInit(); }
    long Horizontal() const { return _scrollPosition.horizontal; }
    long Vertical() const { return _scrollPosition.vertical; }
    long FirstLine() const { return _viewport.index; }
    long FirstCharacter() const { return _viewport.character; }
    long Top() const { return _viewport.top; }
    const MMTextSelection &Selection() const { return _selection; }
    int Reformats() const { return _reformats; }
    int PixelScrolls() const { return _pixelScrolls; }
    int ScrollRequests() const { return _scrollRequests; }
    void AttachRuler(PTextRuler ruler) { _ptrul = ruler; }
    bool TypingStyleMatches(const CHP &style) const
    {
        return _fValidChp && _chpIns.grfont == style.grfont && _chpIns.dypFont == style.dypFont;
    }
    void SetPromptSize(long size) { _promptSize = size; }
    void InvalCp(long at, long inserted, long deleted) override
    {
        ++_reformats;
        RichTextDocumentGraphicsObject::InvalCp(at, inserted, deleted);
    }
    void _ScrollDxpDyp(long dx, long dy) override
    {
        ++_pixelScrolls;
        RichTextDocumentGraphicsObject::_ScrollDxpDyp(dx, dy);
    }
    void _Scroll(long horizontal, long vertical, long x, long y) override
    {
        ++_scrollRequests;
        RichTextDocumentGraphicsObject::_Scroll(horizontal, vertical, x, y);
    }
    PT PointerAt(long character)
    {
        LegacyLong x, top, bottom;
        _GetXpYpFromCp(character, &top, &bottom, &x, nullptr);
        return {x + 1, top + (bottom - top) / 2};
    }
    long LineTop(long index)
    {
        LIN line;
        _FetchLin(index, &line);
        return line.dypTot;
    }
    bool CaretCoordinatesMatch(long character)
    {
        LIN line;
        LegacyLong docTop, docBottom, docX, docBaseline, top, bottom, x, baseline, verticalOnly;
        _FindCp(character, &line);
        _GetXpYpFromCp(character, &docTop, &docBottom, &docX, &docBaseline, false);
        _GetXpYpFromCp(character, &top, &bottom, &x, &baseline);
        _GetXpYpFromCp(character, nullptr, nullptr, nullptr, &verticalOnly);
        return docTop == line.dypTot && docBottom == line.dypTot + line.dyp &&
               docBaseline == line.dypTot + line.dypAscent && docX == line.xpLeft + _DxpFromCp(line.cpMin, character) &&
               top == docTop - _viewport.top && bottom == docBottom - _viewport.top &&
               baseline == docBaseline - _viewport.top && verticalOnly == baseline && x == docX - _scrollPosition.horizontal;
    }
    bool LastLineMatches(long expected, long lastCharacter)
    {
        LIN indexed, byHeight, byCharacter;
        long width, height, index, heightIndex, characterIndex;
        RC bounds;
        GetNaturalSize(&width, &height);
        GetRc(&bounds, cooLocal);
        _FetchLin(expected + 50, &indexed, &index);
        _FindDyp(indexed.dypTot + indexed.dyp + 100, &byHeight, &heightIndex);
        _FindCp(lastCharacter, &byCharacter, &characterIndex);
        return index == expected && heightIndex == expected && characterIndex == expected &&
               indexed.cpMin == lastCharacter - 1 && indexed.cpMin == byHeight.cpMin &&
               indexed.cpMin == byCharacter.cpMin && indexed.dypTot == byHeight.dypTot &&
               indexed.dypTot == byCharacter.dypTot && width == _DxpDoc() + 2 * kdxpIndentTxtg &&
               height == indexed.dypTot + indexed.dyp && _ScvMax(false) == LwMax(0, width - bounds.Dxp()) &&
               _ScvMax(true) == lastCharacter;
    }
    bool CaretIsVisible(long character)
    {
        RC bounds;
        LegacyLong top, bottom, x;
        GetRc(&bounds, cooLocal);
        _GetXpYpFromCp(character, &top, &bottom, &x, nullptr);
        return top >= bounds.ypTop && bottom <= bounds.ypBottom && x >= bounds.xpLeft && x <= bounds.xpRight;
    }
    bool CaretPixelsMatch()
    {
        RC bounds, caret;
        GetRc(&bounds, cooLocal);
        LegacyLong x;
        _GetXpYpFromCp(_selection.focus, &caret.ypTop, &caret.ypBottom, &x, nullptr);
        caret.xpLeft = x - 1;
        caret.xpRight = x + 1;
        if (!caret.FIntersect(&bounds))
            return false;
        GraphicsEnvironment graphics(this);
        return PaintPixels(Pgpt(), [&] { _InvertSel(&graphics); }, [&] { graphics.FillRc(&caret, kacrInvert); });
    }
    bool ClippedDrawPixelsMatch(achar character)
    {
        LIN first, second;
        _FetchLin(0, &first);
        _FetchLin(1, &second);
        RC clip(0, first.dyp, 64, first.dyp + second.dyp);
        CHP style;
        _FetchChp(second.cpMin, &style);
        GraphicsEnvironment actual(this), expected(this);
        return PaintPixels(Pgpt(), [&] { DrawLines(&actual, &clip, 4, 0, 0); }, [&] {
            expected.FillRc(&clip, _ptxtb->AcrBack());
            expected.SetFont(style.onn, style.grfont, style.dypFont, tahLeft, tavBaseline);
            expected.DrawRgch(&character, 1, 4 + second.xpLeft, first.dyp + second.dypAscent + style.dypOffset,
                              style.acrFore, style.acrBack);
        }, 0xffb0b0b0U);
    }
    bool CharacterHitsMatch(long first, bool shortDocument)
    {
        RC bounds;
        GetRc(&bounds, cooLocal);
        LegacyLong top, bottom, left, right;
        _GetXpYpFromCp(first, &top, &bottom, &left, nullptr);
        _GetXpYpFromCp(first + 1, nullptr, nullptr, &right, nullptr);
        if (right - left < 3)
            return false;
        const auto y = top + (bottom - top) / 2;
        long hit = -1;
        if (_FGetCpFromPt(left, y, &hit, false) || hit != first ||
            !_FGetCpFromPt(right - 1, y, &hit, false) || hit != first ||
            !_FGetCpFromPt(right - 1, y, &hit, true) || hit != first + 1)
            return false;
        hit = -1;
        if (_FGetCpFromPt(left + 1, bounds.ypBottom, &hit, true) || hit != -1)
            return false;
        return !shortDocument || (_FGetCpFromPt(left, bottom, &hit, false) && hit == _ptxtb->CpMac() - 1);
    }

  protected:
    bool _FGetOtherSize(long *size) override
    {
        if (!_promptSize)
            return false;
        *size = _promptSize;
        _promptSize = 0;
        return true;
    }

  private:
    int _reformats = 0, _pixelScrolls = 0, _scrollRequests = 0;
    long _promptSize = 0;
};

class RecordingLineTextView : public LineTextGraphicsDocument
{
  public:
    RecordingLineTextView(PPlainTextDocument document, PGraphicsObjectBlock block, long font, long size)
        : LineTextGraphicsDocument(document, block, font, fontBold, size, 4) {}

    bool Init() { return _FInit(); }
    int Reflows() const { return _reflows; }

    bool TabAndStyleMatch(long width)
    {
        CHP character;
        PAP paragraph;
        long charFirst, charLimit, paraFirst, paraLimit;
        const auto length = _ptxtb->CpMac();
        _FetchChp(length - 1, &character, &charFirst, &charLimit);
        _FetchPap(length - 1, &paragraph, &paraFirst, &paraLimit);
        return !charFirst && charLimit == length && !paraFirst && paraLimit == length &&
               character.grfont == fontBold && character.onn == vpappb->OnnDefFixed() &&
               character.dypFont == vpappb->DypTextDef() && !character.dypOffset &&
               character.acrFore == kacrBlack && character.acrBack == kacrWhite &&
               paragraph.jc == jcLeft && paragraph.nd == ndNone && paragraph.dxpTab == width &&
               paragraph.numLine == kdenLine && !paragraph.dypExtraLine &&
               paragraph.numAfter == kdenAfter && !paragraph.dypExtraAfter;
    }

    void InvalCp(long at, long inserted, long deleted) override
    {
        ++_reflows;
        LineTextGraphicsDocument::InvalCp(at, inserted, deleted);
    }

  private:
    int _reflows = 0;
};

static int CheckPlainLineTabs(PGraphicsObject root, PPlainTextDocument document, RC &bounds)
{
    const auto font = vpappb->OnnDefFixed();
    const auto size = vpappb->DypTextDef();
    GraphicsObjectBlock block(12405, root, fgobNil, ginNil, &bounds);
    auto view = NewObj RecordingLineTextView(document, &block, font, size);
    CHECK(view && view->Init());

    GraphicsEnvironment graphics(view);
    graphics.SetFont(font, fontNil, size);
    achar space = kchSpace;
    RC glyph;
    graphics.GetRcFromRgch(&glyph, &space, 1);
    const auto advance = glyph.Dxp();
    CHECK(advance > 0 && view->TabAndStyleMatch(4 * advance));

    const auto reflows = view->Reflows();
    view->SetDxpTab(5 * advance - 1);
    CHECK(view->Reflows() == reflows && view->TabAndStyleMatch(4 * advance));
    view->SetDxpTab(6 * advance - 1);
    CHECK(view->Reflows() == reflows + 1 && view->TabAndStyleMatch(5 * advance));
    view->SetDxpTab(0);
    CHECK(view->Reflows() == reflows + 2 && view->TabAndStyleMatch(advance));

    ReleasePpo(&view);
    return 0;
}

class ScrollableByteView : public TextDocumentByteStreamDisplay
{
  public:
    ScrollableByteView(PTextDocumentByteStream document, PGraphicsObjectBlock block)
        : TextDocumentByteStreamDisplay(document, block, document->Pbsf(), vpappb->OnnDefFixed(), fontNil,
                                        vpappb->DypTextDef()) {}

    bool Init() { return _FInit(); }
    long Horizontal() const { return _scrollPosition.horizontal; }
    long Vertical() const { return _scrollPosition.vertical; }
    long FirstByte() const { return mm_byte_text_line_at(&_byteText, 0, -1); }
    long RowStart(long row) const { return mm_byte_text_line_at(&_byteText, row, -1); }
    void RememberColumn() { _caretColumn = {17, 1}; }
    bool HasRememberedColumn() const { return _caretColumn.valid && _caretColumn.x == 17; }
    long PageLines() const { return LwMax(1, _viewport.whole - 1); }
    long VisibleRows() const { return _viewport.visible; }
    long WholeRows() const { return _viewport.whole; }
    long LineHeight() const { return _font.line_height; }
    long Delta() const { return _delta; }
    int PixelScrolls() const { return _pixelScrolls; }
    int ScrollRequests() const { return _scrollRequests; }
    const MMTextSelection &Selection() const { return _selection; }
    PT PointerAt(long byte)
    {
        return {static_cast<LegacyLong>(_XpFromIch(byte)),
                static_cast<LegacyLong>(RowForByte(byte) * LineHeight() + LineHeight() / 2)};
    }
    bool CaretIsVisible(long byte)
    {
        RC bounds;
        GetRc(&bounds, cooLocal);
        const auto x = _XpFromIch(byte);
        return FIn(RowForByte(byte), 0, _viewport.whole) && x >= bounds.xpLeft && x <= bounds.xpRight;
    }
    bool ClippedRangePixelsMatch(long first, long last, achar firstCharacter)
    {
        RC bounds;
        GetRc(&bounds, cooLocal);
        if (first != FirstByte() + 1 || RowForByte(last) < _viewport.visible || bounds.Dyp() <= LineHeight())
            return false;
        GraphicsEnvironment graphics(this);
        const auto origin = kdxpIndentTxdd - _scrollPosition.horizontal;
        RC leading(origin + GlyphWidth(&graphics, firstCharacter), bounds.ypTop, bounds.xpRight, LineHeight());
        RC body(origin, LineHeight(), bounds.xpRight, bounds.ypBottom);
        if (!leading.FIntersect(&bounds) || !body.FIntersect(&bounds))
            return false;
        return PaintPixels(Pgpt(), [&] { _InvertIchRange(&graphics, last, first, true); }, [&] {
            graphics.HiliteRc(&leading, kacrWhite);
            graphics.HiliteRc(&body, kacrWhite);
        });
    }
    bool ByteHitsMatch(long first, achar firstCharacter)
    {
        GraphicsEnvironment graphics(this);
        const auto left = kdxpIndentTxdd - _scrollPosition.horizontal;
        const auto right = left + GlyphWidth(&graphics, firstCharacter);
        const auto y = LineHeight() / 2;
        return right - left >= 3 && _IchFromPoint(left, y) == first &&
               _IchFromPoint(right - 1, y) == first + 1 && _IchFromPoint(right + 100, y) == first + 1 &&
               _IchFromPoint(left, y + LineHeight()) == first + 3;
    }
    bool TabPixelsMatch()
    {
        RC view;
        GetRc(&view, cooLocal);
        RC clip(0, 3, view.xpRight - 4, view.ypBottom - 3);
        GraphicsEnvironment actual(this), expected(this);
        expected.SetFont(vpappb->OnnDefFixed(), fontNil, vpappb->DypTextDef());
        achar space = kchSpace, a = 'A', b = 'B', c = 'C';
        RC glyph;
        expected.GetRcFromRgch(&glyph, &space, 1);
        const auto lineHeight = glyph.Dyp();
        const auto tabWidth = 4 * glyph.Dxp();
        if (lineHeight != LineHeight() || tabWidth <= 0 || tabWidth != _font.tab_width || _ScvMax(false) != 100 * tabWidth)
            return false;
        expected.GetRcFromRgch(&glyph, &a, 1);
        const auto origin = kdxpIndentTxdd - _scrollPosition.horizontal;
        const auto afterA = origin + glyph.Dxp();
        const auto tab = origin + (glyph.Dxp() / tabWidth + 1) * tabWidth;
        expected.GetRcFromRgch(&glyph, &b, 1);
        const auto afterB = tab + glyph.Dxp();
        expected.GetRcFromRgch(&glyph, &c, 1);
        const auto afterC = origin + glyph.Dxp();
        if (_byteText.lines.count != 2 || _selection.visible || FirstByte() != 0 || origin <= 0 ||
            afterB >= clip.xpRight || lineHeight * 2 >= clip.ypBottom)
            return false;
        const auto drawingMatches = PaintPixels(Pgpt(), [&] { Draw(&actual, &clip); }, [&] {
            const auto fill = [&](long left, long top, long right, long bottom) {
                RC rect(left, top, right, bottom);
                expected.FillRc(&rect, kacrWhite);
            };
            fill(0, 0, origin, lineHeight);
            expected.DrawRgch(&a, 1, origin, 0, kacrBlack, kacrWhite);
            fill(afterA, 0, tab, lineHeight);
            expected.DrawRgch(&b, 1, tab, 0, kacrBlack, kacrWhite);
            fill(afterB, 0, clip.xpRight, lineHeight);
            fill(0, lineHeight, origin, lineHeight * 2);
            expected.DrawRgch(&c, 1, origin, lineHeight, kacrBlack, kacrWhite);
            fill(afterC, lineHeight, clip.xpRight, lineHeight * 2);
            fill(0, lineHeight * 2, clip.xpRight, clip.ypBottom);
        }, 0xff804000U);
        RC selection(afterA, 0, tab, lineHeight);
        RC caret(tab - 1, 0, tab + 1, lineHeight);
        return drawingMatches &&
               PaintPixels(Pgpt(), [&] { _InvertIchRange(&actual, 2, 1, true); },
                           [&] { expected.HiliteRc(&selection, kacrWhite); }) &&
               PaintPixels(Pgpt(), [&] { _PaintSelection(&actual, 2, 2, true, true); },
                           [&] { expected.FillRc(&caret, kacrInvert); });
    }

  protected:
    void _Scroll(long horizontal, long vertical, long x, long y) override
    {
        ++_scrollRequests;
        TextDocumentByteStreamDisplay::_Scroll(horizontal, vertical, x, y);
    }

    void _ScrollDxpDyp(long dxp, long dyp) override
    {
        ++_pixelScrolls;
        _delta = dyp;
        TextDocumentByteStreamDisplay::_ScrollDxpDyp(dxp, dyp);
    }

  private:
    long RowForByte(long byte) const { return mm_byte_text_line_index(&_byteText, byte, _viewport.visible); }

    static long GlyphWidth(PGraphicsEnvironment graphics, achar character)
    {
        RC bounds;
        graphics->SetFont(vpappb->OnnDefFixed(), fontNil, vpappb->DypTextDef());
        graphics->GetRcFromRgch(&bounds, &character, 1);
        return bounds.Dxp();
    }

    long _delta = 0;
    int _pixelScrolls = 0, _scrollRequests = 0;
};

template<class View, class Paint>
static bool SelectionTransitions(View *view, Paint paint, long anchor)
{
    view->SetSel(anchor, anchor + 1, paint);
    Command idle{view, cidSelIdle, nullptr, {1, -1, 0, 0}};
    if (view->FCmdSelIdle(&idle) || idle.rglw[0] || !view->Selection().visible)
        return false;

    const auto timestamp = view->Selection().timestamp;
    Command selfIdle{view, cidSelIdle, nullptr, {0, view->Hid(), 0, 0}};
    if (view->FCmdSelIdle(&selfIdle) || !view->Selection().visible || view->Selection().timestamp != timestamp)
        return false;
    view->SetSel(anchor, anchor + 2, paint);
    if (view->Selection().anchor != anchor || view->Selection().focus != anchor + 2 ||
        view->Selection().timestamp != timestamp)
        return false;
    view->SetSel(anchor + 1, anchor + 1, paint);
    if (view->Selection().anchor != anchor + 1 || view->Selection().focus != anchor + 1 ||
        !view->Selection().visible)
        return false;
    return !view->FCmdSelIdle(&idle) && !view->Selection().visible;
}

template<class View>
static bool SelectPointer(View *view, LegacyLong command, PT point, LegacyLong modifiers, LegacyLong clicks = 1)
{
    CMD_MOUSE event{view, command, nullptr, point.xp, point.yp, modifiers, clicks};
    return view->FCmdTrackMouse(&event);
}

int main()
{
    auto &host = KauaiSDL::Main();
    CHECK(host.Create("Clipboard test", 64, 64, true));
    KauaiSDL::Event event;
    while (host.Poll(event))
    {
    }
#ifdef WIN
    vwig.hdcApp = GetDC(nullptr);
    CHECK(vwig.hdcApp);
#endif
    CHECK(vntl.FInit());
    auto app = NewObj ApplicationBase;
    CHECK(app);
    app->HideCurs();
    app->HideCurs();
    app->ShowCurs();
    CHECK(!host.Cursors().visible);
    app->ShowCurs();
    CHECK(host.Cursors().visible);
    auto document = RichTextDocument::PtxrdNew();
    achar sample[] = {'r', 'i', 'c', 'h', ' ', 't', 'e', 'x', 't'};
    CHECK(document && document->FReplaceRgch(sample, 9, 0, 0));
    vpclip->Set(document);
    Pump();
    std::string exported;
    CHECK(host.GetClipboardText(exported) && exported == "rich text" && host.OwnsClipboard());
    vpclip->Import();
    PDocumentBase same = nullptr;
    CHECK(vpclip->FGetFormat(kclsRichTextDocument, &same) && same == document);
    ReleasePpo(&same);

    achar caption[] = {'[', 'C', 'a', 'f', achar(0xe9), '\r', '\n', 'l', 'i', 'n', 'e', ']'};
    CHP style;
    document->FetchChp(0, &style);
    style.dypFont = 27;
    style.grfont = fontBold;
    CHECK(document->FReplaceRgch(caption, 12, 0, 9, &style));
    auto selection = NewObj TextClipboard(TextClipboard::Kind::Rich);
    CHECK(selection && selection->FCapture(document, 1, 10));
    vpclip->Set(selection);
    CHECK(vpclip->FDocIsClip(selection) && vpclip->FGetFormat(kclsTextDocumentBase));
    ReleasePpo(&selection);
    ReleasePpo(&document);
    Pump();
    CHECK(host.GetClipboardText(exported) && exported == "Caf\xC3\xA9\r\nline" && host.OwnsClipboard());
    vpclip->Import();
    CHECK(vpclip->FGetFormat(kclsTextClipboard, &same) && vpclip->FDocIsClip(same));
    ReleasePpo(&same);
    CHECK(vpclip->FGetFormat(kclsRichTextDocument, &same) && same->FIs(kclsRichTextDocument));
    auto rich = static_cast<PRichTextDocument>(same);
    rich->FetchChp(0, &style);
    CHECK(rich->CpMac() == 11 && style.dypFont == 27 && (style.grfont & fontBold));
    ReleasePpo(&same);

    const achar counted[] = {'A', 0, 'B'};
    CHECK(vpclip->FInitExport());
    auto buffer = vpclip->PvExport(sizeof(counted), kclfmText);
    CHECK(buffer);
    std::memcpy(buffer, counted, sizeof(counted));
    auto next = static_cast<achar *>(vpclip->PvExport(sizeof(achar), kclfmText));
    CHECK(next && host.GetClipboardText(exported) && exported == "A" && host.OwnsClipboard());
    *next = 'C';
    vpclip->EndExport();
    Pump();
    CHECK(host.GetClipboardText(exported) && exported == "C" && host.OwnsClipboard());

    CHECK(External("Caf\xC3\xA9\nsecond\r\nthird"));
    CHECK(vpclip->FGetFormat(kclsTextClipboard, &same) && vpclip->FDocIsClip(same));
    auto imported = static_cast<TextClipboard *>(same);
    CHECK(imported->FImported() && imported->FRichPaste() && !imported->Snapshot().properties);
    ReleasePpo(&same);
    CHECK(Contents("Caf\xE9\rsecond\rthird\r"));
    CHECK(External("\xff") && Contents("Caf\xE9\rsecond\rthird\r"));
    CHECK(External(std::string(1400, 'x')) && Contents(std::string(1400, 'x') + '\r'));
    CHECK(External("") && !vpclip->FGetFormat(kclsTextDocumentBase));

    // Exercise a deferred native clipboard import without touching the system clipboard.
    std::vector<achar> delayedText(1400, 'x');
    bool deferred = false;
    CHECK(app->FImportClip(kclfmText, delayedText.data(), delayedText.size() * sizeof(achar), &same, &deferred));
    CHECK(deferred && same->FIs(kclsTextClipboard) && same->FGetFormat(kclsRichTextDocument));
    auto placeholder = static_cast<TextClipboard *>(same);
    CHECK(placeholder->Snapshot().characters == 0);
    CHECK(app->FImportClip(kclfmText, delayedText.data(), delayedText.size() * sizeof(achar), &same));
    CHECK(same == placeholder && placeholder->Snapshot().characters == 1401);
    delayedText.front() = 'y';
    CHECK(placeholder->Snapshot().bytes.buffers[0].data[0] == 'x');
    ReleasePpo(&same);

    vpcex = GuiCommandExecutionManager::PgcexNew(20, 20);
    CHECK(vpcex && GraphicsObject::FInitScreen(fgobEnsureHwnd, kginDraw));
    auto root = GraphicsObject::PgobScreen();
    CHECK(root && root->Pgpt());
    CHECK(CheckDocumentViewLifetime(root) == 0);
    RC bounds(0, 0, 64, 64);
    auto plain = PlainTextDocument::PtxpdNew(nullptr);
    achar plainText[] = {'[', 'o', '\r', 'k', ']'};
    CHECK(plain && plain->FReplaceRgch(plainText, 5, 0, 0));
    CHECK(CheckPlainLineTabs(root, plain, bounds) == 0);
    GraphicsObjectBlock plainBlock(12345, root, fgobNil, ginNil, &bounds);
    auto plainView = static_cast<PLineTextGraphicsDocument>(plain->PddgNew(&plainBlock));
    CHECK(plainView);
    plainView->SetSel(4, 1);
    Command copy = {plainView, cidCopy};
    CHECK(plainView->FCmdClip(&copy));
    CHECK(vpclip->FGetFormat(kclsTextClipboard, &same) && vpclip->FDocIsClip(same));
    CHECK(!static_cast<TextClipboard *>(same)->FRichPaste());
    ReleasePpo(&same);
    CHECK(vpclip->FGetFormat(kclsPlainTextDocument) && !vpclip->FGetFormat(kclsRichTextDocument));
    CHECK(Contents("o\rk\r"));
    Pump();
    CHECK(host.GetClipboardText(exported) && exported == "o\rk");

    auto target = RichTextDocument::PtxrdNew();
    achar targetText[] = {'e', 'd', 'i', 't'};
    CHECK(target);
    target->FetchChp(0, &style);
    style.grfont = fontBold;
    CHECK(target->FReplaceRgch(targetText, 4, 0, 0, &style));
    target->SetCundbMax(5);
    GraphicsObjectBlock richBlock(12346, root, fgobNil, ginNil, &bounds);
    auto richView = NewObj ScrollableRichView(target, &richBlock);
    CHECK(richView && richView->Init());
    richView->Activate(true);
    richView->SetSel(0, 4);
    Command paste = {richView, cidPaste};
    CHECK(richView->FCmdClip(&paste));
    target->FetchChp(0, &style);
    CHECK((style.grfont & fontBold) && target->CpMac() == 4);

    CHECK(External("sys"));
    richView->SetSel(0, 3);
    CHECK(richView->FCmdClip(&paste));
    target->FetchChp(0, &style);
    CHECK(!(style.grfont & fontBold) && target->CpMac() == 4);
    CHECK(target->FUndo());
    target->FetchChp(0, &style);
    CHECK(style.grfont & fontBold);
    CHECK(target->FRedo());
    target->FetchChp(0, &style);
    CHECK(!(style.grfont & fontBold));
    CHECK(richView->CharacterHitsMatch(0, true));
    const auto widthReformats = richView->Reformats();
    richView->SetDxpDoc(200);
    CHECK(target->DxpDef() == 200 && richView->Reformats() == widthReformats + 1);
    richView->SetDxpDoc(200);
    CHECK(richView->Reformats() == widthReformats + 1);
    GraphicsObjectBlock rulerBlock(12350, root, fgobNil, ginNil, &bounds);
    auto ruler = NewObj RecordingRuler(&rulerBlock);
    CHECK(ruler);
    richView->AttachRuler(ruler);
    const auto firstPixelScroll = richView->PixelScrolls();
    Command scroll{richView, cidDoScroll, nullptr, {khidHScroll, scaPageDown, 0, 0}};
    CHECK(richView->FCmdScroll(&scroll) && richView->Horizontal() == 57);
    CHECK(ruler->Origins() == 1 && ruler->Left() == kdxpIndentTxtg - 57);
    CHECK(richView->PixelScrolls() == firstPixelScroll + 1);
    scroll.rglw[1] = scaLineUp;
    CHECK(richView->FCmdScroll(&scroll) && richView->Horizontal() == 51);
    scroll.rglw[1] = scaToVal;
    CHECK(richView->FCmdScroll(&scroll) && richView->Horizontal() == 51);
    scroll.cid = cidEndScroll;
    scroll.rglw[1] = 12;
    CHECK(richView->FCmdScroll(&scroll) && richView->Horizontal() == 12);
    CHECK(ruler->Origins() == 3 && ruler->Left() == kdxpIndentTxtg - 12);
    const auto afterHorizontalScroll = richView->PixelScrolls();
    CHECK(richView->FCmdScroll(&scroll) && ruler->Origins() == 4);
    CHECK(richView->PixelScrolls() == afterHorizontalScroll);
    scroll.rglw[0] = khidVScroll;
    scroll.rglw[1] = 0;
    CHECK(richView->FCmdScroll(&scroll) && richView->Horizontal() == 12);
    CHECK(ruler->Origins() == 4 && richView->PixelScrolls() == afterHorizontalScroll);
    richView->AttachRuler(nullptr);

    achar verticalText[] = {'a', '\r', 'b', '\r', 'c', '\r', 'd', '\r', 'e', '\r', 'f', '\r',
                            'g', '\r', 'h', '\r', 'i', '\r', 'j', '\r', 'k', '\r', 'l'};
    CHECK(target->FReplaceRgch(verticalText, sizeof(verticalText) / sizeof(verticalText[0]),
                               0, target->CpMac() - 1, &style));
    CHECK(richView->ClippedDrawPixelsMatch('b'));
    CHECK(richView->FCmdScroll(&scroll) && richView->FirstLine() == 0 && richView->Vertical() == 0);
    scroll.cid = cidDoScroll;
    scroll.rglw[1] = scaLineUp;
    CHECK(richView->FCmdScroll(&scroll) && richView->FirstLine() == 0 && richView->Top() == 0);
    scroll.rglw[1] = scaLineDown;
    CHECK(richView->FCmdScroll(&scroll) && richView->FirstLine() == 1 && richView->FirstCharacter() == 2);
    CHECK(richView->Top() == richView->LineTop(1) && richView->Vertical() == 2);
    scroll.rglw[1] = scaPageDown;
    CHECK(richView->FCmdScroll(&scroll));
    const auto down = richView->FirstLine();
    CHECK(down > 1 && richView->Top() == richView->LineTop(down) && richView->Vertical() == 2 * down);
    scroll.rglw[1] = scaPageUp;
    CHECK(richView->FCmdScroll(&scroll) && richView->FirstLine() < down);
    scroll.cid = cidEndScroll;
    scroll.rglw[1] = 13;
    CHECK(richView->FCmdScroll(&scroll) && richView->FirstLine() == 6 && richView->FirstCharacter() == 12);
    CHECK(richView->Vertical() == 12 && richView->Top() == richView->LineTop(6));
    CHECK(richView->CharacterHitsMatch(12, false));
    CHECK(richView->Horizontal() == 12 && richView->CaretCoordinatesMatch(13));

    const auto anchoredTop = richView->Top();
    const auto rowHeight = richView->LineTop(1);
    achar prefix[] = {'q', '\r'};
    richView->HideSel();
    CHECK(target->FReplaceRgch(prefix, 2, 0, 0, &style));
    CHECK(richView->FirstLine() == 7 && richView->FirstCharacter() == 14 && richView->Top() == anchoredTop + rowHeight);
    CHECK(richView->CharacterHitsMatch(14, false));
    CHECK(target->FReplaceRgch(pvNil, 0, 0, 2, &style));
    CHECK(richView->FirstLine() == 6 && richView->FirstCharacter() == 12 && richView->Top() == anchoredTop);

    auto end = target->CpMac() - 1;
    CHECK(richView->LastLineMatches(11, end));
    target->SetSel(end, 0);
    const auto richScrollRequests = richView->ScrollRequests();
    target->ShowSel();
    CHECK(richView->Vertical() == 0 && richView->CaretIsVisible(0));
    CHECK(!richView->CaretIsVisible(end) && richView->ScrollRequests() == richScrollRequests + 1);
    richView->SetSel(0, 0);
    target->ShowSel();
    CHECK(richView->ScrollRequests() == richScrollRequests + 1);
    CHECK(richView->CaretPixelsMatch());
    CMD_KEY cursor = {richView, cidKey, nullptr, chNil, kvkRight, 0, 1};
    CHECK(richView->FCmdKey(&cursor) && richView->Selection().focus == 1);
    cursor.vk = kvkDown;
    CHECK(richView->FCmdKey(&cursor) && richView->Selection().focus == 3);
    cursor.vk = kvkUp;
    CHECK(richView->FCmdKey(&cursor) && richView->Selection().focus == 1);
    cursor.vk = kvkPageDown;
    cursor.grfcust = fcustShift;
    CHECK(richView->FCmdKey(&cursor) && richView->Selection().anchor == 1 && richView->Selection().focus > 3);
    const auto pageFocus = richView->Selection().focus;
    cursor.vk = kvkPageUp;
    CHECK(richView->FCmdKey(&cursor) && richView->Selection().anchor == 1 && richView->Selection().focus < pageFocus);
    cursor.grfcust = fcustCmd;
    cursor.vk = kvkEnd;
    CHECK(richView->FCmdKey(&cursor) && richView->Selection().anchor == end && richView->Selection().focus == end);
    cursor.vk = kvkHome;
    CHECK(richView->FCmdKey(&cursor) && richView->Selection().anchor == 0 && richView->Selection().focus == 0);
    const auto richHomeScrolls = richView->ScrollRequests();
    CHECK(richView->FCmdKey(&cursor) && richView->ScrollRequests() == richHomeScrolls);
    richView->SetSel(0, end);
    richView->ShowSel();
    CHECK(richView->Vertical() > 0 && richView->CaretIsVisible(end));
    CHECK(!richView->CaretIsVisible(0));

    target->SetDxpDef(400);
    std::vector<achar> wideText(24, 'M');
    CHECK(target->FReplaceRgch(wideText.data(), wideText.size(), 0, target->CpMac() - 1, &style));
    end = target->CpMac() - 1;
    richView->SetSel(0, end);
    richView->ShowSel();
    CHECK(richView->Horizontal() > 0 && richView->CaretIsVisible(end));
    CHECK(!richView->CaretIsVisible(0));
    richView->SetSel(end, 0);
    richView->ShowSel();
    CHECK(richView->CaretIsVisible(0) && !richView->CaretIsVisible(end));

    char byteText[] = "a\r\nb\r\nc\r\nd\r\ne\r\nf\r\ng\r\nh\r\ni\r\nj\r\n"
                      "k\r\nl\r\nm\r\nn\r\no\r\np\r\nq\r\nr\ns\r\nMMMMMMMMMMMMMMMMMMMMMMMM";
    auto byteDocument = TextDocumentByteStream::PtxdcNew();
    CHECK(byteDocument && byteDocument->Pbsf()->FReplace(byteText, sizeof(byteText) - 1, 0, 0));
    GraphicsObjectBlock byteBlock(12347, root, fgobNil, ginNil, &bounds);
    auto byteView = NewObj ScrollableByteView(byteDocument, &byteBlock);
    CHECK(byteView && byteView->Init());
    const auto byteLineHeight = byteView->LineHeight();
    CHECK(byteLineHeight > 1);
    RC exactByteRows(0, 0, 64, byteLineHeight * 2);
    byteView->SetPos(&exactByteRows);
    CHECK(byteView->VisibleRows() == 2 && byteView->WholeRows() == 2);
    RC partialByteRows(0, 0, 64, byteLineHeight * 2 + 1);
    byteView->SetPos(&partialByteRows);
    CHECK(byteView->VisibleRows() == 3 && byteView->WholeRows() == 2);
    RC byteBounds(0, 0, 64, 60);
    byteView->SetPos(&byteBounds);
    byteView->Activate(true);
    CHECK(byteView->ByteHitsMatch(0, 'a'));
    Command byteScroll{byteView, cidDoScroll, nullptr, {khidVScroll, scaLineDown, 0, 0}};
    CHECK(byteView->FCmdScroll(&byteScroll) && byteView->Vertical() == 3 && byteView->FirstByte() == 3);
    CHECK(byteView->Delta() == byteView->LineHeight());
    const auto page = byteView->PageLines();
    byteScroll.rglw[1] = scaPageDown;
    CHECK(byteView->FCmdScroll(&byteScroll) && byteView->FirstByte() == 3 * (1 + page));
    CHECK(byteView->Delta() == page * byteView->LineHeight());
    byteScroll.rglw[1] = scaPageUp;
    CHECK(byteView->FCmdScroll(&byteScroll) && byteView->FirstByte() == 3 && byteView->Vertical() == 3);
    CHECK(byteView->Delta() == -page * byteView->LineHeight());
    byteScroll.cid = cidEndScroll;
    byteScroll.rglw[1] = 8;
    CHECK(byteView->FCmdScroll(&byteScroll) && byteView->FirstByte() == 6 && byteView->Vertical() == 6);
    CHECK(byteView->Delta() == byteView->LineHeight());
    CHECK(byteView->ByteHitsMatch(6, 'c'));
    Command byteHorizontalScroll{byteView, cidEndScroll, nullptr, {khidHScroll, 12, 0, 0}};
    const auto bytePixelScrolls = byteView->PixelScrolls();
    CHECK(byteView->FCmdScroll(&byteHorizontalScroll) && byteView->Horizontal() == 12 && byteView->Vertical() == 6);
    CHECK(byteView->Delta() == 0 && byteView->PixelScrolls() == bytePixelScrolls + 1);
    CHECK(byteView->FCmdScroll(&byteHorizontalScroll) && byteView->PixelScrolls() == bytePixelScrolls + 1);
    byteHorizontalScroll.rglw[1] = 0;
    CHECK(byteView->FCmdScroll(&byteHorizontalScroll) && byteView->Horizontal() == 0 && byteView->ByteHitsMatch(6, 'c'));

    const auto byteEnd = byteDocument->Pbsf()->IbMac();
    const auto lastLine = byteEnd - 24;
    byteView->SetSel(1, 1, false);
    CMD_KEY byteCursor{byteView, cidKey, nullptr, chNil, kvkRight, 0, 1};
    CHECK(byteView->FCmdKey(&byteCursor) && byteView->Selection().focus == 3);
    byteCursor.vk = kvkLeft;
    CHECK(byteView->FCmdKey(&byteCursor) && byteView->Selection().focus == 1);
    byteCursor.vk = kvkDown;
    CHECK(byteView->FCmdKey(&byteCursor) && byteView->Selection().focus == 4);
    byteCursor.vk = kvkPageDown;
    byteCursor.grfcust = fcustShift;
    CHECK(byteView->FCmdKey(&byteCursor) && byteView->Selection().anchor == 4 &&
          byteView->Selection().focus == 4 + page * 3);
    byteCursor.vk = kvkPageUp;
    CHECK(byteView->FCmdKey(&byteCursor) && byteView->Selection().anchor == 4 && byteView->Selection().focus == 4);
    byteView->SetSel(0, byteEnd, false);
    byteCursor.vk = kvkEnd;
    byteCursor.grfcust = fcustCmd;
    CHECK(byteView->FCmdKey(&byteCursor) && byteView->Selection().anchor == byteEnd &&
          byteView->Selection().focus == byteEnd);
    byteCursor.vk = kvkHome;
    CHECK(byteView->FCmdKey(&byteCursor) && byteView->Selection().anchor == 0 && byteView->Selection().focus == 0);
    const auto byteHomeScrolls = byteView->ScrollRequests();
    CHECK(byteView->FCmdKey(&byteCursor) && byteView->ScrollRequests() == byteHomeScrolls);
    byteScroll.rglw[1] = 0;
    CHECK(byteView->FCmdScroll(&byteScroll) && byteView->ClippedRangePixelsMatch(1, byteEnd, 'a'));
    byteView->SetSel(byteEnd, 0, false);
    byteView->ShowSel(false);
    CHECK(byteView->Vertical() == 0 && byteView->CaretIsVisible(0) && !byteView->CaretIsVisible(byteEnd));
    byteView->SetSel(0, 0, false);
    const auto byteScrollRequests = byteView->ScrollRequests();
    byteView->ShowSel(false);
    CHECK(byteView->ScrollRequests() == byteScrollRequests);
    byteView->SetSel(0, byteEnd, false);
    byteView->ShowSel(false);
    CHECK(byteView->Vertical() > 0 && byteView->CaretIsVisible(byteEnd) && !byteView->CaretIsVisible(0));
    CHECK(byteView->ScrollRequests() == byteScrollRequests + 1);
    CHECK(!byteView->CaretIsVisible(lastLine));
    byteView->SetSel(byteEnd, lastLine, false);
    byteView->ShowSel(false);
    CHECK(byteView->CaretIsVisible(lastLine) && !byteView->CaretIsVisible(byteEnd));
    byteView->SetSel(lastLine, byteEnd, false);
    byteView->ShowSel(false);
    CHECK(byteView->CaretIsVisible(byteEnd) && !byteView->CaretIsVisible(lastLine));

    CHECK(SelectionTransitions(richView, kginDraw, 0));
    CHECK(SelectionTransitions(byteView, true, byteEnd - 3));
    achar drawingText[] = {'A', '\t', 'B', '\r', '\n', 'C'};
    CHECK(byteView->FReplace(drawingText, sizeof(drawingText) / sizeof(drawingText[0]), 0, byteEnd, false));
    Command resetByteScroll{byteView, cidEndScroll, nullptr, {khidVScroll, 0, 0, 0}};
    CHECK(byteView->FCmdScroll(&resetByteScroll));
    resetByteScroll.rglw[0] = khidHScroll;
    CHECK(byteView->FCmdScroll(&resetByteScroll) && byteView->TabPixelsMatch());

    achar keyText[] = {'A', '\r', '\n', 'B'};
    CHECK(richView->FReplace(keyText, 4, 0, target->CpMac() - 1));
    richView->SetSel(0, 0);
    CMD_KEY richKey{richView, cidKey, nullptr, 'X', vkNil, 0, 2};
    vpcex->PushCid(cidKey, richView, nullptr, chNil, kvkBack, 0, 1);
    CHECK(richView->FCmdKey(&richKey) && target->CpMac() == 6 && richView->Selection().focus == 1);
    achar richAfter[6];
    target->FetchRgch(0, 6, richAfter);
    CHECK(richAfter[0] == 'X' && richAfter[1] == 'A' && richAfter[2] == '\r' && richAfter[3] == '\n');
    richView->SetSel(2, 2);
    richKey.ch = chNil;
    richKey.vk = kvkDelete;
    CHECK(richView->FCmdKey(&richKey) && target->CpMac() == 4 && richView->Selection().focus == 2);
    target->FetchRgch(0, 4, richAfter);
    CHECK(richAfter[0] == 'X' && richAfter[1] == 'A' && richAfter[2] == 'B' && richAfter[3] == '\r');
    richView->SetSel(3, 3);
    CHECK(richView->FCmdKey(&richKey) && target->CpMac() == 4);

    auto byteStream = byteDocument->Pbsf();
    CHECK(byteView->FReplace(keyText, 4, 0, byteStream->IbMac(), fTrue));
    byteView->SetSel(1, 1, fTrue);
    CMD_KEY byteKey{byteView, cidKey, nullptr, chNil, kvkDelete, 0, 1};
    CHECK(byteView->FCmdKey(&byteKey) && byteStream->IbMac() == 3);
    char byteAfter[4];
    byteStream->FetchRgb(0, 3, byteAfter);
    CHECK(byteAfter[0] == 'A' && byteAfter[1] == '\n' && byteAfter[2] == 'B');
    byteView->SetSel(2, 2, fTrue);
    byteKey.vk = kvkBack;
    CHECK(byteView->FCmdKey(&byteKey) && byteStream->IbMac() == 2 && byteView->Selection().focus == 1);
    byteView->SetSel(2, 2, fTrue);
    byteKey.vk = kvkDelete;
    CHECK(byteView->FCmdKey(&byteKey) && byteStream->IbMac() == 2);
    byteKey.vk = vkNil;
    byteKey.ch = kchReturn;
    vpcex->PushCid(cidKey, byteView, nullptr, chNil, kvkEnd, fcustCmd, 1);
    CHECK(byteView->FCmdKey(&byteKey));
#ifdef WIN
    CHECK(byteStream->IbMac() == 4);
    byteStream->FetchRgb(0, 4, byteAfter);
    CHECK(byteAfter[3] == '\n');
#else
    CHECK(byteStream->IbMac() == 3);
    byteStream->FetchRgb(0, 3, byteAfter);
#endif
    CHECK(byteAfter[0] == 'A' && byteAfter[1] == 'B' && byteAfter[2] == '\r');

    achar words[] = {'o', 'n', 'e', ' ', 't', 'w', 'o', '\r', 'a', '\r', 'b', '\r',
                     'c', '\r', 'd', '\r', 'e', '\r', 'f', '\r', 'g', '\r', 'h'};
    CHECK(richView->FReplace(words, sizeof(words) / sizeof(words[0]), 0, target->CpMac() - 1));
    scroll.rglw[0] = khidHScroll;
    scroll.rglw[1] = 0;
    CHECK(richView->FCmdScroll(&scroll));
    scroll.rglw[0] = khidVScroll;
    CHECK(richView->FCmdScroll(&scroll));
    CHECK(SelectPointer(richView, cidMouseDown, richView->PointerAt(5), fcustMouse, 2));
    CHECK(vpcex->PgobTracking() == richView && richView->Selection().visible &&
          richView->Selection().anchor == 4 && richView->Selection().focus == target->CpNext(4, true));
    CHECK(SelectPointer(richView, cidTrackMouse, richView->PointerAt(1), 0));
    CHECK(!vpcex->PgobTracking() && richView->Selection().anchor == 4 && richView->Selection().focus == 0);
    CHECK(SelectPointer(richView, cidMouseDown, richView->PointerAt(2), fcustShift, 2));
    CHECK(!vpcex->PgobTracking() && richView->Selection().anchor == 4 && richView->Selection().focus == 2);
    const auto richStart = richView->PointerAt(0);
    CHECK(SelectPointer(richView, cidMouseDown, richStart, fcustMouse));
    CHECK(richView->Selection().anchor == 0 && richView->Selection().focus == 0);
    CHECK(SelectPointer(richView, cidTrackMouse, {richStart.xp, bounds.ypBottom + 1}, 0));
    CHECK(!vpcex->PgobTracking() && richView->FirstLine() == 1 && richView->Selection().anchor == 0 &&
          richView->Selection().focus > 8);

    GraphicsObjectBlock richSiblingBlock(12349, root, fgobNil, ginNil, &bounds);
    auto richSibling = NewObj ScrollableRichView(target, &richSiblingBlock);
    CHECK(richSibling && richSibling->Init());
    CHECK(target->PddgActive() == richView && richView->Selection().visible);
    const auto firstSelection = richView->Selection();
    richSibling->Activate(true);
    CHECK(target->PddgActive() == richSibling && !richView->FActive() && !richView->Selection().visible);
    target->SetSel(2, 1, kginMark);
    CHECK(richSibling->Selection().anchor == 2 && richSibling->Selection().focus == 1);
    CHECK(richView->Selection().anchor == firstSelection.anchor && richView->Selection().focus == firstSelection.focus);
    CHECK(SelectPointer(richSibling, cidMouseDown, richSibling->PointerAt(5), fcustMouse, 2));
    CHECK(SelectPointer(richSibling, cidTrackMouse, richSibling->PointerAt(7), 0));
    CHECK(!vpcex->PgobTracking() && richSibling->Selection().visible);
    target->HideSel();
    CHECK(!richSibling->Selection().visible);
    richView->Activate(true);
    CHECK(target->PddgActive() == richView && !richSibling->FActive() && !richSibling->Selection().visible);
    richSibling->Activate(false);
    richSibling->SetSel(2, 3, kginMark);
    richSibling->AttachRuler(ruler);
    richView->HideSel();
    const auto firstReformats = richView->Reformats();
    const auto siblingReformats = richSibling->Reformats();
    target->SetDirty(false);
    target->InvalAllDdg(0, 0, 0, fdocNil);
    CHECK(target->FDirty() && richView->Reformats() == firstReformats && richSibling->Reformats() == siblingReformats);
    target->SetDirty(false);
    target->InvalAllDdg(0, 0, 0, fdocInval);
    CHECK(target->FDirty() && richView->Reformats() == firstReformats && richSibling->Reformats() == siblingReformats);
    target->InvalAllDdg(0, 0, 0, fdocUpdate | fdocInval);
    CHECK(richView->Reformats() == firstReformats + 1 && richSibling->Reformats() == siblingReformats + 1);
    CHECK(ruler->Refreshes() == "tw");
    achar letter = 'X';
    CHECK(richView->FReplace(&letter, 1, 1, 1));
    CHECK(richView->Reformats() == firstReformats + 2 && richSibling->Reformats() == siblingReformats + 2);
    CHECK(richSibling->Selection().anchor == 3 && richSibling->Selection().focus == 4);
    PAP rulerPap;
    target->FetchPap(3, &rulerPap);
    CHECK(ruler->Refreshes() == "twttw");
    CHECK(ruler->Tab() == rulerPap.dxpTab && ruler->Width() == target->DxpDef());
    richSibling->SetSel(4, 3, kginMark);
    CHECK(ruler->Refreshes() == "twttwt");
    richSibling->SetSel(4, 3, kginMark);
    CHECK(ruler->Refreshes() == "twttwt");
    richSibling->AttachRuler(nullptr);
    ReleasePpo(&ruler);
    ReleasePpo(&richSibling);

    achar sampleRuns[] = {'a', 'b', '\r', 'c', 'd'};
    CHECK(richView->FReplace(sampleRuns, 5, 0, target->CpMac() - 1));
    CHP original;
    target->FetchChp(0, &original);
    CHP typing = original;
    typing.grfont ^= fontBold;
    typing.dypFont += 2;
    richView->SetSel(0, 0);
    CHECK(richView->FApplyChp(&typing) && richView->TypingStyleMatches(typing));
    richView->SetSel(-8, -2);
    CHECK(richView->TypingStyleMatches(typing));
    richView->SetSel(1, 1);
    CHECK(!richView->TypingStyleMatches(typing));
    CHECK(richView->FApplyChp(&typing));
    CMD_KEY typed{richView, cidKey, nullptr, 'X', vkNil, 0, 1};
    CHECK(richView->FCmdKey(&typed) && richView->Selection().focus == 2 && richView->TypingStyleMatches(typing));
    typed.ch = 'Y';
    CHECK(richView->FCmdKey(&typed) && richView->Selection().focus == 3 && richView->TypingStyleMatches(typing));
    CHECK(richView->CaretIsVisible(3));
    for (long character = 1; character <= 2; ++character)
    {
        CHP applied;
        target->FetchChp(character, &applied);
        CHECK(applied.grfont == typing.grfont && applied.dypFont == typing.dypFont);
    }
    CHECK(richView->FReplace(&letter, 1, 0, 0));
    CHP outsideSelection;
    target->FetchChp(0, &outsideSelection);
    CHECK(outsideSelection.grfont == original.grfont && outsideSelection.dypFont == original.dypFont);
    CHECK(richView->Selection().anchor == 1 && richView->Selection().focus == 1 &&
          !richView->TypingStyleMatches(typing));

    CHP documentStyle;
    target->FetchChp(1, &documentStyle);
    CHP cachedStyle = original;
    cachedStyle.grfont = fontItalic | fontUnderline;
    cachedStyle.dypFont += 2;
    CHECK(richView->FApplyChp(&cachedStyle));
    CHP reference = original, changed = reference;
    reference.grfont = fontItalic;
    changed.grfont = fontItalic | fontBold;
    changed.dypFont += 4;
    CHECK(richView->FApplyChp(&changed, &reference));
    CHP merged = cachedStyle;
    merged.grfont |= fontBold;
    merged.dypFont = changed.dypFont;
    CHECK(richView->TypingStyleMatches(merged));
    CHP applied;
    target->FetchChp(1, &applied);
    CHECK(applied.grfont == documentStyle.grfont && applied.dypFont == documentStyle.dypFont);

    richView->SetSel(5, 2);
    CHECK(richView->FApplyChp(&merged));
    CHECK(richView->Selection().anchor == 5 && richView->Selection().focus == 2);
    target->FetchChp(4, &applied);
    CHECK(applied.grfont == merged.grfont && applied.dypFont == merged.dypFont);
    target->FetchChp(1, &applied);
    CHECK(applied.grfont == documentStyle.grfont && applied.dypFont == documentStyle.dypFont);

    PAP beforeParagraph;
    target->FetchPap(2, &beforeParagraph);
    PAP changedParagraph = beforeParagraph;
    changedParagraph.dxpTab += 4;
    CHECK(richView->FApplyPap(&changedParagraph, &beforeParagraph, true));
    CHECK(richView->Selection().anchor == 5 && richView->Selection().focus == 2);
    PAP appliedParagraph;
    target->FetchPap(0, &appliedParagraph);
    CHECK(appliedParagraph.dxpTab == changedParagraph.dxpTab);
    richView->SetSel(2, 2);
    changedParagraph.dxpTab += 4;
    CHECK(richView->FApplyPap(&changedParagraph, &appliedParagraph, true));
    CHECK(richView->Selection().anchor == 2 && richView->Selection().focus == 2);
    target->FetchPap(0, &appliedParagraph);
    CHECK(appliedParagraph.dxpTab == changedParagraph.dxpTab);

    Command property{richView, cidBold, nullptr, {0, 0, 0, 0}};
    ulong menuState = 0;
    CHECK(richView->FEnablePropCmd(&property, &menuState));
    const bool wasBold = (menuState & fedsCheck) != 0;
    CHECK(richView->FCmdApplyProperty(&property));
    CHECK(richView->FEnablePropCmd(&property, &menuState) && ((menuState & fedsCheck) != 0) != wasBold);
    property.cid = cidChooseFontSize;
    CHECK(richView->FCmdApplyProperty(&property) && property.rglw[0] == 0);
    richView->SetPromptSize(41);
    CHECK(richView->FCmdApplyProperty(&property) && property.rglw[0] == 41);
    CHECK(richView->FEnablePropCmd(&property, &menuState) && (menuState & fedsCheck));
    property.cid = cidChooseSubSuper;
    property.rglw[0] = (-2147483647L - 1) + 9;
    CHECK(richView->FCmdApplyProperty(&property));
    CHECK(richView->FEnablePropCmd(&property, &menuState) && (menuState & fedsCheck));
    property.cid = cidChooseFont;
    CHECK(richView->FEnablePropCmd(&property, &menuState) && menuState == (fedsEnable | fedsUncheck));
    property.cid = cidJustifyCenter;
    CHECK(richView->FCmdApplyProperty(&property));
    CHECK(richView->FEnablePropCmd(&property, &menuState) && (menuState & fedsCheck));
    richView->SetDxpTab(14);
    target->FetchPap(0, &appliedParagraph);
    CHECK(appliedParagraph.dxpTab == 18 && appliedParagraph.jc == jcCenter);
    CHECK(richView->Selection().anchor == 2 && richView->Selection().focus == 2);

    achar plainLetter = 'Z', plainAfter[4];
    CHECK(plainView->FReplace(&plainLetter, 1, 4, 1) && plain->CpMac() == 4);
    plain->FetchRgch(0, 4, plainAfter);
    CHECK(plainAfter[0] == '[' && plainAfter[1] == 'Z' && plainAfter[2] == ']' && plainAfter[3] == '\r');
    long plainAnchor, plainFocus;
    plainView->GetSel(&plainAnchor, &plainFocus);
    CHECK(plainAnchor == 2 && plainFocus == 2);

    std::vector<achar> byteRows(byteText, byteText + sizeof(byteText) - 1);
    CHECK(byteView->FReplace(byteRows.data(), byteRows.size(), 0, byteStream->IbMac(), true));
    CHECK(byteView->FCmdScroll(&resetByteScroll));
    resetByteScroll.rglw[0] = khidVScroll;
    CHECK(byteView->FCmdScroll(&resetByteScroll) && byteView->FirstByte() == 0);
    const auto byteStart = byteView->PointerAt(0);
    CHECK(SelectPointer(byteView, cidMouseDown, byteStart, fcustMouse, 2));
    CHECK(vpcex->PgobTracking() == byteView && byteView->Selection().visible &&
          byteView->Selection().anchor == 0 && byteView->Selection().focus == 0);
    CHECK(SelectPointer(byteView, cidTrackMouse, {byteStart.xp, byteBounds.ypBottom}, 0));
    const auto bottomRow = (byteBounds.ypBottom - 1) / byteView->LineHeight();
    CHECK(!vpcex->PgobTracking() && byteView->Selection().anchor == 0 &&
          byteView->Selection().focus == 3 * (bottomRow + 1));

    CHECK(byteView->FCmdScroll(&resetByteScroll));
    GraphicsObjectBlock siblingBlock(12348, root, fgobNil, ginNil, &byteBounds);
    auto sibling = NewObj ScrollableByteView(byteDocument, &siblingBlock);
    CHECK(sibling && sibling->Init());
    sibling->SetPos(&byteBounds);
    sibling->Activate(false);
    sibling->SetSel(8, 2, false);
    byteView->RememberColumn();
    sibling->RememberColumn();
    achar insertedLine[] = {'Z', 'z', '\r', '\n'};
    byteDocument->SetDirty(false);
    CHECK(byteView->FReplace(insertedLine, 4, 3, 3, true));
    CHECK(byteDocument->FDirty());
    CHECK(byteView->RowStart(2) == 7 && sibling->RowStart(2) == 7);
    CHECK(byteView->Selection().anchor == 7 && byteView->Selection().focus == 7 && !byteView->HasRememberedColumn());
    CHECK(sibling->Selection().anchor == 12 && sibling->Selection().focus == 2 && sibling->HasRememberedColumn());
    CHECK(byteView->FReplace(nullptr, 0, 3, 7, true));
    CHECK(byteView->RowStart(2) == 6 && sibling->RowStart(2) == 6);
    CHECK(sibling->Selection().anchor == 8 && sibling->Selection().focus == 2 && sibling->HasRememberedColumn());

    byteView->Activate(true);
    CHECK(byteDocument->PddgActive() == byteView);
    byteView->SetSel(1, 2, true);
    Command byteIdle{byteView, cidSelIdle, nullptr, {1, -1, 0, 0}};
    CHECK(!byteView->FCmdSelIdle(&byteIdle) && byteView->Selection().visible);
    sibling->Activate(true);
    CHECK(byteDocument->PddgActive() == sibling && !byteView->FActive() && !byteView->Selection().visible);
    CHECK(byteView->Selection().anchor == 1 && byteView->Selection().focus == 2);
    byteView->Activate(true);
    ReleasePpo(&sibling);

    byteView->Activate(false);
    ReleasePpo(&byteView);
    ReleasePpo(&byteDocument);
    richView->Activate(false);
    plainView->Activate(false);
    ReleasePpo(&richView);
    ReleasePpo(&plainView);
    ReleasePpo(&target);
    ReleasePpo(&plain);
    GraphicsObject::ShutDown();
    ReleasePpo(&vpcex);
    vpclip->Set();
    ReleasePpo(&app);
#ifdef WIN
    ReleaseDC(nullptr, vwig.hdcApp);
    vwig.hdcApp = nullptr;
#endif
    host.Close();
    std::puts("SDL clipboard: rich and plain spans, external import, delayed import, paste formatting and undo passed.");
    return 0;
}
