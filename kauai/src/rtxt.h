/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************
    Author: ShonK
    Project: Kauai
    Reviewed:
    Copyright (c) Microsoft Corporation

    Rich text document and supporting views.

***************************************************************************/
#ifndef RTXT_H
#define RTXT_H
#include "rich_text_data.h"
#include "mm/rich_text_cache.h"
#include "mm/text_access.h"
#include "mm/text_copy.h"
#include "mm/text_document.h"
#include "mm/text_format.h"
#include "mm/text_selection.h"
#include "mm/text_store.h"
#include "mm/text_undo.h"

using namespace Chunky;

/***************************************************************************
    Character properties - if you change this, make sure to update
    FetchChp and _TGetLwFromChp.
***************************************************************************/
struct CHP
{
    ulong grfont;   // bold, italic, etc
    LegacyLong onn;       // which font
    long dypFont;   // size of the font
    long dypOffset; // sub/superscript (-128 to 127)
    AbstractColor acrFore;    // text color
    AbstractColor acrBack;    // background color

    void Clear(void)
    {
        ClearPb(this, offset(CHP, acrFore));
        acrFore = kacrBlack;
        acrBack = kacrBlack;
    }
};
typedef CHP *PCHP;

/***************************************************************************
    Paragraph properties - if you change these, make sure to update
    FetchPap and _TGetLwFromPap.  The dypExtraLine and numLine fields are
    used to change the height of lines from their default.  The line height
    used is calculated as (numLine / 256) * dyp + dypExtraLine, where dyp
    is the natural height of the line.
***************************************************************************/
enum
{
    jcMin,
    jcLeft = jcMin,
    jcRight,
    jcCenter,
    jcLim
};

enum
{
    ndMin,
    ndNone = ndMin,
    ndFirst, // just on the left
    ndRest,  // just on the left
    ndAll,   // on both sides
    ndLim
};

struct PAP
{
    byte jc;
    byte nd;
    short dxpTab;
    short numLine;
    short dypExtraLine;
    short numAfter;
    short dypExtraAfter;
};
typedef PAP *PPAP;
const short kdenLine = 256;
const short kdenAfter = 256;
const short kdxpTabDef = (kdzpInch / 4);
const short kdxpDocDef = (kdzpInch * 6);

const achar kchObject = 1;

/***************************************************************************
    Generic text document base class
***************************************************************************/
typedef class TextDocumentBase *PTextDocumentBase;
#define TextDocumentBase_PAR DocumentBase
#define kclsTextDocumentBase 'TXTB'
class TextDocumentBase : public TextDocumentBase_PAR
{
    RTCLASS_DEC
    ASSERT
    MARKMEM

  protected:
    struct DocumentHost;
    struct AccessHost;
    struct ReplaceHost;
    PFileObject _pfil;
    PFileByteStream _pbsf;
    AbstractColor _acrBack;
    long _dxpDef; // default width of the document
    achar _rgchCache[MM_TEXT_CACHE_UNITS];
    MMTextCache _textCache;

    MMTextUndoControl _textUndo;

    TextDocumentBase(PDocumentBase pdocb = pvNil, ulong grfdoc = fdocNil);
    ~TextDocumentBase(void);
    virtual bool _FInit(PFilename pfni = pvNil, PFileByteStream pbsf = pvNil, short osk = koskCur);
    virtual bool _FLoad(short osk = koskCur);
    virtual achar _ChFetch(long cp);
    virtual void _CacheRange(long cpMin, long cpLim);
    virtual void _InvalCache(long cp, long ccpIns, long ccpDel);
    int _WithBackground(AbstractColor, ulong flags, MMTextDocumentBackgroundApply);

  public:
    virtual void InvalAllDdg(long cp, long ccpIns, long ccpDel, ulong grfdoc = fdocUpdate);

    // REVIEW shonk: this is needed for using a text document as input to a lexer.
    // The bsf returned is read-only!!!!
    PFileByteStream Pbsf(void)
    {
        AssertThis(0);
        return _pbsf;
    }

    long CpMac(void);
    bool FMinPara(long cp);
    long CpMinPara(long cp);
    long CpLimPara(long cp);
    long CpPrev(long cp, bool fWord = fFalse);
    long CpNext(long cp, bool fWord = fFalse);
    AbstractColor AcrBack(void)
    {
        return _acrBack;
    }
    void SetAcrBack(AbstractColor acr, ulong grfdoc = fdocUpdate);
    long DxpDef(void)
    {
        return _dxpDef;
    }
    virtual void SetDxpDef(long dxp);

    virtual void FetchRgch(long cp, long ccp, achar *prgch);
    virtual bool FReplaceRgch(void *prgch, long ccpIns, long cp, long ccpDel, ulong grfdoc = fdocUpdate);
    virtual bool FReplaceFlo(PFileLocation pflo, bool fCopy, long cp, long ccpDel, short osk = koskCur,
                             ulong grfdoc = fdocUpdate);
    virtual bool FReplaceBsf(PFileByteStream pbsfSrc, long cpSrc, long ccpSrc, long cpDst, long ccpDel, ulong grfdoc = fdocUpdate);
    virtual bool FReplaceTxtb(PTextDocumentBase ptxtbSrc, long cpSrc, long ccpSrc, long cpDst, long ccpDel,
                              ulong grfdoc = fdocUpdate);
    virtual bool FGetObjectRc(long cp, PGraphicsEnvironment pgnv, PCHP pchp, RC *prc);
    virtual bool FDrawObject(long cp, PGraphicsEnvironment pgnv, long *pxp, long yp, PCHP pchp, RC *prcClip);

    virtual bool FGetFni(Filename *pfni);

    virtual void HideSel(void);
    virtual void SetSel(long cp1, long cp2, long gin = kginDraw);
    virtual void ShowSel(void);

    virtual void SuspendUndo(void);
    virtual void ResumeUndo(void);
    virtual bool FSetUndo(long cp1, long cp2, long ccpIns);
    virtual void CancelUndo(void);
    virtual void CommitUndo(void);
    virtual void BumpCombineUndo(void);

    virtual bool FFind(achar *prgch, long cch, long cpStart, long *pcpMin, long *pcpLim, bool fCaseSensitive = fFalse);

    virtual void ExportFormats(PClipboardObject pclip);
};

/***************************************************************************
    Plain text document class
***************************************************************************/
typedef class PlainTextDocument *PPlainTextDocument;
#define PlainTextDocument_PAR TextDocumentBase
#define kclsPlainTextDocument 'TXPD'
class PlainTextDocument : public PlainTextDocument_PAR
{
    RTCLASS_DEC

  protected:
    PlainTextDocument(PDocumentBase pdocb = pvNil, ulong grfdoc = fdocNil);

  public:
    static PPlainTextDocument PtxpdNew(PFilename pfni = pvNil, PFileByteStream pbsf = pvNil, short osk = koskCur, PDocumentBase pdocb = pvNil,
                          ulong grfdoc = fdocNil);

    virtual PDocumentDisplayGraphicsObject PddgNew(PGraphicsObjectBlock pgcb);
    virtual bool FSaveToFni(Filename *pfni, bool fSetFni);
};

/***************************************************************************
    Rich text document class.
***************************************************************************/
const long kcpMaxTxrd = 0x00800000; // 8MB
typedef class RichTextUndo *PRichTextUndo;

typedef class RichTextDocument *PRichTextDocument;
#define RichTextDocument_PAR TextDocumentBase
#define kclsRichTextDocument 'TXRD'
class RichTextDocument : public RichTextDocument_PAR
{
    friend class TextClipboard;
    RTCLASS_DEC
    ASSERT
    MARKMEM

  protected:
    struct DocumentHost;
    struct MaterializeHost;
    struct PropertyHost;
    struct FormatHost;
    struct CopyHost;
    struct ReplaceHost;
    // WARNING: changing these values affects the file format
    // NOTE: Originally, _FSprmInAg was a virtual RichTextDocument method called to
    // determine if a sprm stored its value in the AllocatedGroup. This didn't work
    // well when a subclass had a sprm in an AllocatedGroup (it broke undo for that
    // sprm). To fix this I (shonk) made _FSprmInAg static and made it
    // know exactly which sprms use the AllocatedGroup. For sprms in the client range
    // or above sprmMinObj, odd ones are _not_ in the AllocatedGroup and even ones _are_
    // in the AllocatedGroup. I couldn't just use the odd/even rule throughout the
    // range, because that would have required changing values of old
    // sprms, which would have broken existing rich text documents.
    enum
    {
        sprmNil = 0,

        // character properties
        sprmMinChp = 1,
        sprmStyle = 1,     // bold, italic, etc, font size, dypOffset
        sprmFont = 2,      // font - in the AllocatedGroup
        sprmForeColor = 3, // foreground color
        sprmBackColor = 4, // background color
        sprmLimChp,

        // client character properties start at 64
        sprmMinChpClient = 64, // for subclassed character properties

        // paragraph properties
        sprmMinPap = 128,
        sprmHorz = 128,  // justification, indenting and dxpTab
        sprmVert = 129,  // numLine and dypExtraLine
        sprmAfter = 130, // numAfter and dypExtraAfter
        sprmLimPap,

        // client paragraph properties
        sprmMinPapClient = 160, // for subclassed paragraph properties

        // objects - these apply to a single character, not a range
        sprmMinObj = 192,
        sprmObject = 192,
    };

    // map property entry
    struct MPE
    {
        LegacyUlong spcp;
        LegacyLong lw;
    };
    static_assert(sizeof(MPE) == sizeof(RichTextPropertyEntry), "rich text property map layout drift");

    // sprm, value, mask triple
    struct SPVM
    {
        byte sprm;
        LegacyLong lw;
        LegacyLong lwMask;
    };

    // rich text document properties
    using RDOP = RichTextProperties;

    PChunkyFile _pcfl;
    MMTextCollection *_properties = nullptr;
    MMTextCollection *_arguments = nullptr;

    long _onnDef; // default font and font size
    long _dypFontDef;
    short _oskFont;  // osk for the default font
    String _stnFontDef; // name of default font

    // cached CHP and PAP (from FetchChp and FetchPap)
    CHP _chp;
    PAP _pap;
    MMTextFormatRanges _formatRanges{};

    struct UndoHost;

    RichTextDocument(PDocumentBase pdocb = pvNil, ulong grfdoc = fdocNil);
    ~RichTextDocument(void);
    bool _FInit(PFilename pfni = pvNil, ChunkTagOrType ctg = kctgRichText);
    virtual bool _FReadChunk(PChunkyFile pcfl, ChunkTagOrType ctg, ChunkNumber cno, bool fCopyText);
    // TEXT extents must use the document's native file provider.
    bool _FReadArchive(const struct MMMovieArchiveEditor &, MMChunkOwnerRead *,
                       ChunkTagOrType, ChunkNumber, bool copyText);
    void _BindLiveSave(struct MMRichTextLiveSource *);
    bool _WithSnapshotCopy(const MMTextCopySnapshot &, MMU32 flags, MMTextCopySnapshotApply);
    bool _WithSnapshotRestore(const MMTextCopySnapshot &, MMTextCopySnapshotRestore);
    virtual bool _FOpenArg(long icact, byte sprm, short bo, short osk);

    ulong _SpcpFromSprmCp(byte sprm, long cp)
    {
        return ((ulong)sprm << 24) | (cp & 0x00FFFFFF);
    }
    byte _SprmFromSpcp(ulong spcp)
    {
        return B3Lw(spcp);
    }
    long _CpFromSpcp(ulong spcp)
    {
        return (long)(spcp & 0x00FFFFFF);
    }
    bool _FFindMpe(ulong spcp, MPE *pmpe, long *pcpLim = pvNil, long *pimpe = pvNil);
    bool _FFetchProp(long impe, byte *psprm, long *plw = pvNil, long *pcpMin = pvNil, long *pcpLim = pvNil);
    bool _FEnsureInAg(byte sprm, void *pv, long cb, LegacyLong *pjv);
    void _ReleaseInAg(long jv);
    void _AddRefInAg(long jv);
    void _ReleaseSprmLw(byte sprm, long lw);
    void _AddRefSprmLw(byte sprm, long lw);
    tribool _TGetLwFromChp(byte sprm, PCHP pchpNew, PCHP pchpOld, LegacyLong *plw, LegacyLong *plwMask);
    tribool _TGetLwFromPap(byte sprm, PPAP ppapNew, PPAP ppapOld, LegacyLong *plw, LegacyLong *plwMask);
    bool _FGetRgspvmFromChp(PCHP pchp, PCHP pchpDiff, SPVM *prgspvm, long *pcspvm);
    bool _FGetRgspvmFromPap(PPAP ppap, PPAP ppapDiff, SPVM *prgspvm, long *pcspvm);
    void _ReleaseRgspvm(SPVM *prgspvm, long cspvm);
    void _ApplyRgspvm(long cp, long ccp, SPVM *prgspvm, long cspvm);
    void _GetParaBounds(long *pcpMin, long *pccp, bool fExpand);
    void _AdjustMpe(long cp, long ccpIns, long ccpDel);
    void _CopyProps(PRichTextDocument ptxrd, long cpSrc, long cpDst, long ccpSrc, long ccpDst, byte sprmMin, byte sprmLim);

    virtual bool _FGetObjectRc(long icact, byte sprm, PGraphicsEnvironment pgnv, PCHP pchp, RC *prc);
    virtual bool _FDrawObject(long icact, byte sprm, PGraphicsEnvironment pgnv, long *pxp, long yp, PCHP pchp, RC *prcClip);

    bool _FReplaceCore(void *prgch, PFileLocation pflo, bool fCopy, PFileByteStream pbsf, long cpSrc, long ccpIns, long cp, long ccpDel,
                       PCHP pchp, PPAP ppap, ulong grfdoc);

    static bool _FSprmInAg(byte sprm);

  public:
    static PRichTextDocument PtxrdNew(PFilename pfni = pvNil);
    static PRichTextDocument PtxrdReadChunk(PChunkyFile pcfl, ChunkTagOrType ctg, ChunkNumber cno, bool fCopyText = fTrue);

    virtual PDocumentDisplayGraphicsObject PddgNew(PGraphicsObjectBlock pgcb);

    void FetchChp(long cp, PCHP pchp, long *pcpMin = pvNil, long *pcpLim = pvNil);
    void FetchPap(long cp, PPAP ppap, long *pcpMin = pvNil, long *pcpLim = pvNil);

    bool FApplyChp(long cp, long ccp, PCHP pchp, PCHP pchpDiff = pvNil, ulong grfdoc = fdocUpdate);
    bool FApplyPap(long cp, long ccp, PPAP ppap, PPAP ppapDiff, long *pcpMin = pvNil, long *pcpLim = pvNil,
                   bool fExpand = fTrue, ulong grfdoc = fdocUpdate);

    virtual bool FReplaceRgch(void *prgch, long ccpIns, long cp, long ccpDel, ulong grfdoc = fdocUpdate);
    virtual bool FReplaceFlo(PFileLocation pflo, bool fCopy, long cp, long ccpDel, short osk = koskCur,
                             ulong grfdoc = fdocUpdate);
    virtual bool FReplaceBsf(PFileByteStream pbsfSrc, long cpSrc, long ccpSrc, long cpDst, long ccpDel, ulong grfdoc = fdocUpdate);
    virtual bool FReplaceTxtb(PTextDocumentBase ptxtbSrc, long cpSrc, long ccpSrc, long cpDst, long ccpDel,
                              ulong grfdoc = fdocUpdate);
    bool FReplaceRgch(void *prgch, long ccpIns, long cp, long ccpDel, PCHP pchp, PPAP ppap = pvNil,
                      ulong grfdoc = fdocUpdate);
    bool FReplaceFlo(PFileLocation pflo, bool fCopy, long cp, long ccpDel, PCHP pchp, PPAP ppap = pvNil, short osk = koskCur,
                     ulong grfdoc = fdocUpdate);
    bool FReplaceBsf(PFileByteStream pbsfSrc, long cpSrc, long ccpSrc, long cpDst, long ccpDel, PCHP pchp, PPAP ppap = pvNil,
                     ulong grfdoc = fdocUpdate);
    bool FReplaceTxtb(PTextDocumentBase ptxtbSrc, long cpSrc, long ccpSrc, long cpDst, long ccpDel, PCHP pchp, PPAP ppap = pvNil,
                      ulong grfdoc = fdocUpdate);
    bool FReplaceTxrd(PRichTextDocument ptxrd, long cpSrc, long ccpSrc, long cpDst, long ccpDel, ulong grfdoc = fdocUpdate);
    bool FCaptureSpan(long first, long count, MMTextCopySnapshot *);
    bool FReplaceSpan(const MMTextCopySnapshot &, long at, long deleted, ulong flags = fdocUpdate);

    bool FFetchObject(long cpMin, long *pcp, void **ppv = pvNil, long *pcb = pvNil);
    virtual bool FInsertObject(void *pv, long cb, long cp, long ccpDel, PCHP pchp = pvNil, ulong grfdoc = fdocUpdate);
    virtual bool FApplyObjectProps(void *pv, long cb, long cp, ulong grfdoc = fdocUpdate);

    virtual bool FGetObjectRc(long cp, PGraphicsEnvironment pgnv, PCHP pchp, RC *prc);
    virtual bool FDrawObject(long cp, PGraphicsEnvironment pgnv, long *pxp, long yp, PCHP pchp, RC *prcClip);

    virtual bool FGetFni(Filename *pfni);
    virtual bool FGetFniSave(Filename *pfni);
    virtual bool FSaveToFni(Filename *pfni, bool fSetFni);
    virtual bool FSaveToChunk(PChunkyFile pcfl, ChunkIdentification *pcki, bool fRedirectText = fFalse);
    // Redirected text pieces must use the document's file provider.
    bool FSaveToArchive(const struct MMMovieArchiveEditor &, const MMArchiveWriter &, ChunkIdentification *,
                        bool redirectText = false);

    virtual bool FSetUndo(long cp1, long cp2, long ccpIns);
    virtual void CancelUndo(void);
    virtual void CommitUndo(void);
};

// DocumentBase handle for a native text payload carried by the clipboard service.
#define TextClipboard_PAR DocumentBase
#define kclsTextClipboard 'TXCP'
class TextClipboard : public TextClipboard_PAR
{
    RTCLASS_DEC

  public:
    enum class Kind
    {
        Plain = MM_TEXT_PAYLOAD_PLAIN,
        Rich = MM_TEXT_PAYLOAD_RICH,
        Imported = MM_TEXT_PAYLOAD_IMPORTED
    };

  private:
    struct DocumentHost;
    MMTextClipboardPayload _payload;

  public:
    explicit TextClipboard(Kind kind) : _payload{static_cast<MMTextClipboardPayloadKind>(kind), {}} {}
    ~TextClipboard() override;
    bool FCapture(PTextDocumentBase document, long first, long count);
    bool FImport(const void *bytes, long count);
    bool FImported() const { return _payload.kind == MM_TEXT_PAYLOAD_IMPORTED; }
    bool FRichPaste() const { return mm_text_clipboard_payload_is_rich(&_payload) != 0; }
    const MMTextCopySnapshot &Snapshot() const { return _payload.snapshot; }
    PDocumentBase PdocbCopy() const;
    bool FGetFormat(long cls, PDocumentBase *output = nullptr) override;
    void ExportFormats(PClipboardObject) override;
};

/***************************************************************************
    Rich text undo object.
***************************************************************************/
typedef class RichTextUndo *PRichTextUndo;
#define RichTextUndo_PAR UndoBase
#define kclsRichTextUndo 'RTUN'
class RichTextUndo : public RichTextUndo_PAR
{
    RTCLASS_DEC
    ASSERT

  protected:
    struct UndoHost;
    MMTextUndoRecord _undo = {};

  public:
    static PRichTextUndo PrtunNew(long cactCombine, PRichTextDocument ptxrd, long cp1, long cp2, long ccpIns);
    ~RichTextUndo(void);

    virtual bool FUndo(PDocumentBase pdocb);
    virtual bool FDo(PDocumentBase pdocb);

    bool FCombine(PRichTextUndo prtun);
};

/***************************************************************************
    Text document display GraphicsObject - DocumentDisplayGraphicsObject for a TextDocumentBase.
***************************************************************************/
const long kdxpIndentTxtg = (kdzpInch / 8);
const long kcchMaxLineTxtg = 512;
typedef class TextRuler *PTextRuler;

enum
{
    ftxtgNil = 0,
    ftxtgNoColor = 1,
};

typedef class TextDocumentGraphicsObject *PTextDocumentGraphicsObject;
#define TextDocumentGraphicsObject_PAR DocumentDisplayGraphicsObject
#define kclsTextDocumentGraphicsObject 'TXTG'
class TextDocumentGraphicsObject : public TextDocumentGraphicsObject_PAR
{
    RTCLASS_DEC
    ASSERT
    MARKMEM

  protected:
    struct LayoutHost;
    struct LifecycleHost;
    struct CacheHost;
    struct HitHost;
    struct DrawHost;
    struct ClipboardHost;
    struct ScrollHost;
    struct SelectionHost;
    struct EditViewHost;
    struct ReplaceViewHost;
    using LIN = MMRichTextLine;

    PTextDocumentBase _ptxtb;
    MMRichTextLineCache _lineCache{};
    MMRichTextViewport _viewport{};
    PGraphicsEnvironment _pgnv;

    // the selection
    MMTextSelection _selection{};
    MMTextCaretColumn _caretColumn{};
    int _selectByWord = 0;
    bool _fMark : 1;
    bool _fClear : 1;

    // the ruler
    PTextRuler _ptrul;

    TextDocumentGraphicsObject(PTextDocumentBase ptxtb, PGraphicsObjectBlock pgcb);
    ~TextDocumentGraphicsObject(void);

    virtual bool _FInit(void);
    virtual void _Activate(bool fActive);

    virtual long _DxpDoc(void);
    virtual void _FetchChp(long cp, PCHP pchp, long *pcpMin = pvNil, long *pcpLim = pvNil) = 0;
    virtual void _FetchPap(long cp, PPAP ppap, long *pcpMin = pvNil, long *pcpLim = pvNil) = 0;

    void _CalcLine(long cpMin, long dyp, LIN *plin);
    MMRichTextReflow _Reformat(long cp, long ccpIns, long ccpDel);
    void _ReformatAndDraw(long cp, long ccpIns, long ccpDel);

    void _FetchLin(long ilin, LIN *plin, long *pilinActual = pvNil);
    void _FindCp(long cpFind, LIN *plin, long *pilin = pvNil, bool fCalcLines = fTrue);
    void _FindDyp(long dypFind, LIN *plin, long *pilin = pvNil, bool fCalcLines = fTrue);

    bool _FGetCpFromPt(long xp, long yp, long *pcp, bool fClosest = fTrue);
    void _GetXpYpFromCp(long cp, LegacyLong *pypMin, LegacyLong *pypLim, LegacyLong *pxp, LegacyLong *pdypBaseLine = pvNil, bool fView = fTrue);
    long _DxpFromCp(long cpLine, long cp);
    void _SwitchSel(bool fOn, long gin = kginDraw);
    void _InvertSel(PGraphicsEnvironment pgnv, long gin = kginDraw);
    void _InvertCpRange(PGraphicsEnvironment pgnv, long cp1, long cp2, long gin = kginDraw);
    void _PaintSelection(PGraphicsEnvironment pgnv, long cp1, long cp2, bool drawCaret, long gin);

    virtual long _ScvMax(bool fVert);
    virtual void _Scroll(long scaHorz, long scaVert, long scvHorz = 0, long scvVert = 0);
    virtual void _ScrollDxpDyp(long dxp, long dyp);
    virtual long _DypTrul(void);
    virtual PTextRuler _PtrulNew(PGraphicsObjectBlock pgcb);
    virtual void _DrawLinExtra(PGraphicsEnvironment pgnv, RC *prcClip, LIN *plin, long dxp, long yp, ulong grftxtg);

    bool _FCopySel(PDocumentBase *ppdocb = pvNil) override;
    void _ClearSel() override;
    bool _FPaste(PClipboardObject pclip, bool fDoIt, long cid) override;

  public:
    virtual void DrawLines(PGraphicsEnvironment pgnv, RC *prcClip, long dxp, long dyp, long ilinMin, long ilinLim = klwMax,
                           ulong grftxtg = ftxtgNil);

    virtual void Draw(PGraphicsEnvironment pgnv, RC *prcClip);
    virtual bool FCmdTrackMouse(PCMD_MOUSE pcmd);
    virtual bool FCmdKey(PCMD_KEY pcmd);
    virtual bool FCmdSelIdle(PCommand pcmd);
    virtual void InvalCp(long cp, long ccpIns, long ccpDel);

    virtual void HideSel(void);
    virtual void GetSel(long *pcpAnchor, long *pcpOther);
    virtual void SetSel(long cpAnchor, long cpOther, long gin = kginDraw);
    virtual bool FReplace(achar *prgch, long cch, long cp1, long cp2);
    void ShowSel(void);
    PTextDocumentBase Ptxtb(void)
    {
        return _ptxtb;
    }

    virtual void ShowRuler(bool fShow = fTrue);
    virtual void SetDxpTab(long dxp);
    virtual void SetDxpDoc(long dxp);
    virtual void GetNaturalSize(long *pdxp, long *pdyp);
};

/***************************************************************************
    Line text document display gob
***************************************************************************/
typedef class LineTextGraphicsDocument *PLineTextGraphicsDocument;
#define LineTextGraphicsDocument_PAR TextDocumentGraphicsObject
#define kclsLineTextGraphicsDocument 'TXLG'
class LineTextGraphicsDocument : public LineTextGraphicsDocument_PAR
{
    RTCLASS_DEC

  protected:
    // the font
    long _onn;
    ulong _grfont;
    long _dypFont;
    long _dxpChar;
    long _cchTab;

    LineTextGraphicsDocument(PTextDocumentBase ptxtb, PGraphicsObjectBlock pgcb, long onn, ulong grfont, long dypFont, long cchTab);

    virtual long _DxpDoc(void);
    virtual void _FetchChp(long cp, PCHP pchp, long *pcpMin = pvNil, long *pcpLim = pvNil);
    virtual void _FetchPap(long cp, PPAP ppap, long *pcpMin = pvNil, long *pcpLim = pvNil);

  public:
    static PLineTextGraphicsDocument PtxlgNew(PTextDocumentBase ptxtb, PGraphicsObjectBlock pgcb, long onn, ulong grfont, long dypFont, long cchTab);

    virtual void SetDxpTab(long dxp);
    virtual void SetDxpDoc(long dxp);
};

/***************************************************************************
    Rich text document display gob
***************************************************************************/
typedef class RichTextDocumentGraphicsObject *PRichTextDocumentGraphicsObject;
#define RichTextDocumentGraphicsObject_PAR TextDocumentGraphicsObject
#define kclsRichTextDocumentGraphicsObject 'TXRG'
class RichTextDocumentGraphicsObject : public RichTextDocumentGraphicsObject_PAR
{
    RTCLASS_DEC
    CMD_MAP_DEC(RichTextDocumentGraphicsObject)
    ASSERT

  protected:
    friend struct TextDocumentGraphicsObject::ClipboardHost;
    friend struct TextDocumentGraphicsObject::ReplaceViewHost;
    struct FormatViewHost;
    struct PropertyCommandHost;
    RichTextDocumentGraphicsObject(PRichTextDocument ptxrd, PGraphicsObjectBlock pgcb);

    CHP _chpIns;
    int _fValidChp = 0;

    virtual void _FetchChp(long cp, PCHP pchp, long *pcpMin = pvNil, long *pcpLim = pvNil);
    virtual void _FetchPap(long cp, PPAP ppap, long *pcpMin = pvNil, long *pcpLim = pvNil);

    virtual bool _FGetOtherSize(long *pdypFont);
    virtual bool _FGetOtherSubSuper(long *pdypOffset);

    void _EnsureChpIns(void);

  public:
    static PRichTextDocumentGraphicsObject PtxrgNew(PRichTextDocument ptxrd, PGraphicsObjectBlock pgcb);

    virtual void SetSel(long cpAnchor, long cpOther, long gin = kginDraw);
    virtual bool FReplace(achar *prgch, long cch, long cp1, long cp2);
    virtual bool FApplyChp(PCHP pchp, PCHP pchpDiff = pvNil);
    virtual bool FApplyPap(PPAP ppap, PPAP ppapDiff = pvNil, bool fExpand = fTrue);

    virtual bool FCmdApplyProperty(PCommand pcmd);
    virtual bool FEnablePropCmd(PCommand pcmd, ulong *pgrfeds);
    bool FSetColor(AbstractColor *pacrFore, AbstractColor *pacrBack);

    virtual void SetDxpTab(long dxp);
};

/***************************************************************************
    The ruler for a rich text document.
***************************************************************************/
typedef class TextRuler *PTextRuler;
#define TextRuler_PAR GraphicsObject
#define kclsTextRuler 'TRUL'
class TextRuler : public TextRuler_PAR
{
    RTCLASS_DEC

  protected:
    TextRuler(GraphicsObjectBlock *pgcb) : TextRuler_PAR(pgcb)
    {
    }

  public:
    virtual void SetDxpTab(long dxpTab) = 0;
    virtual void SetDxpDoc(long dxpDoc) = 0;
    virtual void SetXpLeft(long xpLeft) = 0;
};

#endif //! RTXT_H
