/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

    Status: All changes must be code reviewed.

    Textbox Class

        Textbox (TextBox)

            RichTextDocument ---> TextBox

    Drawing stuff

        Textbox border (TextBoxBase)

            GraphicsObject  ---> TextBoxBase

        Textbox Ddg (TextBoxGobject)

            RichTextDocumentGraphicsObject ---> TextBoxGobject  (created as a child Gob of a TextBoxBase)

    Cut/Copy/Paste Stuff

        Clipboard object (TextBoxClipboard)

            DocumentBase ---> TextBoxClipboard

***************************************************************************/

#ifndef TBOX_H
#define TBOX_H
#include "mm/text_box_edit.h"

//
// Defines for global text box constant values
//
#define kdzpBorderTbox 5                    // Width of the border in pixels
#define kdxpMinTbox 16 + 2 * kdxpIndentTxtg // Minimum Width of a tbox in pixels
#define kdypMinTbox 12                      // Minimum Height of a tbox in pixels
#define kxpDefaultTbox 177                  // Default location of a tbox
#define kypDefaultTbox 78                   // Default location of a tbox
#define kdxpDefaultTbox 140                 // Default width of a tbox
#define kdypDefaultTbox 100                 // Default height of a tbox

//
//
// The border for a single textbox (TextBoxBase)
//
//

//
// Definitions for each of the anchor points in a border
//
enum TBXT
{
    tbxtUp,
    tbxtUpRight,
    tbxtRight,
    tbxtDownRight,
    tbxtDown,
    tbxtDownLeft,
    tbxtLeft,
    tbxtUpLeft,
    tbxtMove
};

#define TextBoxBase_PAR GraphicsObject

typedef class TextBoxBase *PTextBoxBase;
#define kclsTextBoxBase 'TBXB'
class TextBoxBase : public TextBoxBase_PAR
{
    RTCLASS_DEC
    ASSERT
    MARKMEM

  private:
    PTBOX _ptbox;         // Owning text box.
    bool _fTrackingMouse; // Are we tracking the mouse.
    TBXT _tbxt;           // The anchor point being dragged.
    long _xpPrev;         // Previous x coord of the mouse.
    long _ypPrev;         // Previous y coord of the mouse.
    RC _rcOrig;           // Original size of the border.

    TextBoxBase(PTBOX ptbox, PGraphicsObjectBlock pgcb) : GraphicsObject(pgcb)
    {
        _ptbox = ptbox;
    }

    TBXT _TbxtAnchor(long xp, long yp); // Returns the anchor point the mouse is at.

  public:
    //
    // Creates a text box with border
    //
    static PTextBoxBase PtbxbNew(PTBOX ptbox, PGraphicsObjectBlock pgcb);

    //
    // Overridden routines
    //
    void Draw(PGraphicsEnvironment pgnv, RC *prcClip);
    void Activate(bool fActive);
    virtual bool FPtIn(long xp, long yp);
    virtual bool FCmdMouseMove(PCMD_MOUSE pcmd);
    virtual bool FCmdTrackMouse(PCMD_MOUSE pcmd);

    void AttachToMouse(void);
};

//
//
// The DocumentDisplayGraphicsObject for a single textbox (TextBoxGobject).
//
//

#define TextBoxGobject_PAR RichTextDocumentGraphicsObject

typedef class TextBoxGobject *PTextBoxGobject;
#define kclsTextBoxGobject 'TBXG'
class TextBoxGobject : public TextBoxGobject_PAR
{
    RTCLASS_DEC
    ASSERT
    MARKMEM
    CMD_MAP_DEC(TextBoxGobject)

  private:
    PTextBoxBase _ptbxb; // Enclosing border.
    RC _rcOld;    // Old rectangle for the ddg.
    struct ClipboardHost;
    struct ToolHost;

    TextBoxGobject(PRichTextDocument ptxrd, PGraphicsObjectBlock pgcb) : RichTextDocumentGraphicsObject(ptxrd, pgcb)
    {
    }
    ~TextBoxGobject(void);

  public:
    //
    // Creation function
    //
    static PTextBoxGobject PtbxgNew(PTBOX ptbox, PGraphicsObjectBlock pgcb);

    //
    // Accessors
    //
    void SetTbxb(PTextBoxBase ptbxb)
    {
        _ptbxb = ptbxb;
    }
    PTextBoxBase Ptbxb(void)
    {
        return _ptbxb;
    }

    //
    // Scrolling
    //
    bool FNeedToScroll(void);  // Does this text box need to scroll anything
    void Scroll(long scaVert); // Scrolls to beginning or a single pixel only.

    //
    // Overridden routines
    //
    virtual bool FPtIn(long xp, long yp);
    virtual bool FCmdMouseMove(PCMD_MOUSE pcmd);
    virtual bool FCmdTrackMouse(PCMD_MOUSE pcmd);
    virtual bool FCmdClip(PCommand pcmd);
    virtual bool FEnableDdgCmd(PCommand pcmd, ulong *pgrfeds);
    virtual void Draw(PGraphicsEnvironment pgnv, RC *prcClip);
    virtual long _DxpDoc(void);
    virtual void _NewRc(void);
    virtual void InvalCp(long cp, long ccpIns, long ccpDel);
    void Activate(bool fActive);
    virtual void _FetchChp(long cp, PCHP pchp, long *pcpMin = pvNil, long *pcpLim = pvNil);

    //
    // Status
    //
    bool FTextSelected(void);

    //
    // Only for TextBoxBase
    //
    bool _FDoClip(int action, bool inlineText = false);
};

enum
{
    grfchpNil = 0,
    kfchpOnn = 0x01,
    kfchpDypFont = 0x02,
    kfchpBold = 0x04,
    kfchpItalic = 0x08
};
const ulong kgrfchpAll = (kfchpOnn | kfchpDypFont | kfchpBold | kfchpItalic);

//
//
// Text box document class (TextBox).
//
//
typedef class TextBox *PTBOX;

#define TextBox_PAR RichTextDocument
#define kclsTextBox 'TBOX'
class TextBox : public TextBox_PAR
{
    friend struct TextBoxEditHost;
    friend class Scene;
    RTCLASS_DEC
    ASSERT
    MARKMEM

  private:
    MMTextBoxState _data = {}; // Stored bounds/lifetime/type, independent of views.
    MMTextBoxRuntime _runtime = {}; // Borrowed scene and selection state.

    TextBox(void) : RichTextDocument()
    {
    }
    bool FCaptureRevision(MMTextBoxRevision *revision);
    static PTBOX PtboxFromRevision(const MMTextBoxRevision &revision);

  public:
    //
    // Creation routines
    //
    static PTBOX PtboxNew(PScene pscen = pvNil, RC *prcRel = pvNil, bool fStory = fTrue);
    PDocumentDisplayGraphicsObject PddgNew(PGraphicsObjectBlock pgcb)
    {
        return TextBoxGobject::PtbxgNew(this, pgcb);
    }
    static PTBOX PtboxRead(MMResourceCache *pcrf, ChunkNumber cno, PScene pscen);
    bool FWrite(PChunkyFile pcfl, ChunkNumber cno);
    bool FWrite(const struct MMMovieArchiveEditor &, const MMArchiveWriter &, ChunkNumber cno);
    bool FDup(PTBOX *pptbox);

    //
    // Movie specific functions
    //
    void SetScen(PScene pscen);
    bool FIsVisible(void);
    bool FGotoFrame(long nfrm);
    void Select(bool fSel);
    bool FSelected(void)
    {
        return _runtime.selected != 0;
    }
    bool FGetLifetime(long *pnfrmStart, long *pnfrmLast);
    bool FShowCore(void);
    bool FShow(void);
    void HideCore(void);
    bool FHide(void);
    bool FStory(void)
    {
        return _data.story;
    }
    void SetTypeCore(bool fStory);
    bool FSetType(bool fStory);
    bool FNeedToScroll(void);
    void Scroll(void);
    PScene Pscen(void)
    {
        return static_cast<PScene>(_runtime.scene);
    }
    bool FTextSelected(void);
    bool FSetAcrBack(AbstractColor acr);
    bool FSetAcrText(AbstractColor acr);
    bool FSetOnnText(long onn);
    bool FSetDypFontText(long dypFont);
    bool FSetStyleText(ulong grfont);
    void SetStartFrame(long nfrm);
    void SetOnnDef(long onn)
    {
        _onnDef = onn;
    }
    void SetDypFontDef(long dypFont)
    {
        _dypFontDef = dypFont;
    }
    void FetchChpSel(PCHP pchp, ulong *pgrfchp);
    void AttachToMouse(void);

    //
    // Overridden functions
    //
    void SetDirty(bool fDirty = fTrue);
    virtual bool FAddUndo(PUndoBase pundb);
    virtual void ClearUndo(void);
    void ParClearUndo(void)
    {
        TextBox_PAR::ClearUndo();
    }

    //
    // TextBoxGobject/TextBoxBase specific funtions
    //
    void GetRc(RC *prc)
    {
        prc->Set(_data.left, _data.top, _data.right, _data.bottom);
    }
    void SetRc(RC *prc);
    void CleanDdg(void);
    long Itbox(void);

    //
    // Undo access functions, not for use by anyone but tbox.cpp
    //
    long NfrmFirst(void)
    {
        return _data.first;
    }
    long nfrmMax(void)
    {
        return _data.end;
    }
};

//
//
// Textbox document for clipping
//
//
typedef class TextBoxClipboard *PTextBoxClipboard;

#define TextBoxClipboard_PAR DocumentBase
#define kclsTextBoxClipboard 'TCLP'
class TextBoxClipboard : public TextBoxClipboard_PAR
{
    friend struct TextBoxEditHost;
    RTCLASS_DEC
    ASSERT

  protected:
    MMTextBoxClipboard _clipboard = {};
    TextBoxClipboard(void)
    {
    }

  public:
    //
    // Constructors and destructors
    //
    static PTextBoxClipboard PtclpNew(PTBOX ptbox);
    ~TextBoxClipboard(void);

    //
    // Pasting
    //
    bool FPaste(PScene pscen);
};

#endif
