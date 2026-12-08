/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

//
//  tbox.cpp
//
//  Author: Sean Selitrennikoff
//
//  Status: All changes must be code reviewed.
//
//  Date: November, 1994
//
//  This file contains all functionality for text box manipulation.
//
#include <exception>
#include <new>
#include "soc.h"
#include "movie_archive_host.h"
ASSERTNAME
#include "mm/text_live.h"
#include "text_box_runtime_host.h"
#include "text_format_values.h"
#include "mm/text_box_undo.h"

RTCLASS(TextBox)
RTCLASS(TextBoxGobject)
RTCLASS(TextBoxBase)
RTCLASS(TextBoxClipboard)

//
//
// UNDO objects for text boxes
//
//

//
// Undoes changing textbox type operations
//
typedef class TextBoxUndoType *PTextBoxUndoType;

#define TextBoxUndoType_PAR MovieUndo
#define kclsTextBoxUndoType 'TUNT'
class TextBoxUndoType : public TextBoxUndoType_PAR
{
    RTCLASS_DEC
    MARKMEM
    ASSERT

  protected:
    MMTextBoxUndo _undo = {MM_BOX_UNDO_TYPE};
    TextBoxUndoType(void)
    {
    }

  public:
    friend struct TextBoxEditHost;
    MMTextBoxUndo *Backend() { return &_undo; }
    static PTextBoxUndoType PtuntNew(void);
    ~TextBoxUndoType(void);

    void SetType(bool fStory)
    {
        _undo.story = fStory;
    }
    void SetItbox(long itbox)
    {
        _undo.index = itbox;
    }

    virtual bool FDo(PDocumentBase pdocb);
    virtual bool FUndo(PDocumentBase pdocb);
};

RTCLASS(TextBoxUndoType)

//
// Undoes sizing operations
//
typedef class TextBoxUndoSize *PTextBoxUndoSize;

#define TextBoxUndoSize_PAR MovieUndo
#define kclsTextBoxUndoSize 'TUNS'
class TextBoxUndoSize : public TextBoxUndoSize_PAR
{
    RTCLASS_DEC
    MARKMEM
    ASSERT

  protected:
    MMTextBoxUndo _undo = {MM_BOX_UNDO_SIZE};
    TextBoxUndoSize(void)
    {
    }

  public:
    friend struct TextBoxEditHost;
    MMTextBoxUndo *Backend() { return &_undo; }
    static PTextBoxUndoSize PtunsNew(void);
    ~TextBoxUndoSize(void);

    virtual bool FDo(PDocumentBase pdocb);
    virtual bool FUndo(PDocumentBase pdocb);
};

RTCLASS(TextBoxUndoSize)

//
// Undoes hiding/showing operations
//
typedef class TextBoxUndoHide *PTextBoxUndoHide;

#define TextBoxUndoHide_PAR MovieUndo
#define kclsTextBoxUndoHide 'TUNH'
class TextBoxUndoHide : public TextBoxUndoHide_PAR
{
    RTCLASS_DEC
    MARKMEM
    ASSERT

  protected:
    MMTextBoxUndo _undo = {MM_BOX_UNDO_HIDE};
    TextBoxUndoHide(void)
    {
    }

  public:
    friend struct TextBoxEditHost;
    MMTextBoxUndo *Backend() { return &_undo; }
    static PTextBoxUndoHide PtunhNew(void);
    ~TextBoxUndoHide(void);

    void SetFrmFirst(long nfrmFirst)
    {
        _undo.first = nfrmFirst;
    }
    void SetFrmLast(long nfrmMax)
    {
        _undo.end = nfrmMax;
    }
    void SetItbox(long itbox)
    {
        _undo.index = itbox;
    }

    virtual bool FDo(PDocumentBase pdocb);
    virtual bool FUndo(PDocumentBase pdocb);
};

RTCLASS(TextBoxUndoHide)

//
// Undoes all editing operations
//
typedef class TextBoxUndoEdit *PTextBoxUndoEdit;

#define TextBoxUndoEdit_PAR MovieUndo
#define kclsTextBoxUndoEdit 'TUND'
class TextBoxUndoEdit : public TextBoxUndoEdit_PAR
{
    RTCLASS_DEC
    MARKMEM
    ASSERT

  protected:
    MMTextBoxUndo _undo = {MM_BOX_UNDO_EDIT};
    TextBoxUndoEdit(void)
    {
    }

  public:
    friend struct TextBoxEditHost;
    MMTextBoxUndo *Backend() { return &_undo; }
    static PTextBoxUndoEdit PtundNew(PUndoBase pundb);
    ~TextBoxUndoEdit(void);

    void SetItbox(long itbox)
    {
        _undo.index = itbox;
    }

    virtual bool FDo(PDocumentBase pdocb);
    virtual bool FUndo(PDocumentBase pdocb);
};

RTCLASS(TextBoxUndoEdit)

//
// Undoes coloring background operations
//
typedef class TextBoxUndoColor *PTextBoxUndoColor;

#define TextBoxUndoColor_PAR MovieUndo
#define kclsTextBoxUndoColor 'TUNC'
class TextBoxUndoColor : public TextBoxUndoColor_PAR
{
    RTCLASS_DEC
    MARKMEM
    ASSERT

  protected:
    MMTextBoxUndo _undo = {MM_BOX_UNDO_COLOR};
    TextBoxUndoColor(void)
    {
    }

  public:
    friend struct TextBoxEditHost;
    MMTextBoxUndo *Backend() { return &_undo; }
    static PTextBoxUndoColor PtuncNew(void);
    ~TextBoxUndoColor(void);

    void SetItbox(long itbox)
    {
        _undo.index = itbox;
    }
    void SetAcrBack(AbstractColor acr)
    {
        _undo.color = static_cast<MMU32>(acr.LwGet());
    }

    virtual bool FDo(PDocumentBase pdocb);
    virtual bool FUndo(PDocumentBase pdocb);
};

RTCLASS(TextBoxUndoColor)

#include "text_box_edit_host.h"

//
//
// BEGIN TextBoxBase and TextBoxGobject
//
//
struct TextBoxViewLifecycleHost
{
    PTBOX box;
    PGraphicsObjectBlock block = nullptr;
    PTextBoxBase border = nullptr;
    PTextBoxGobject view = nullptr;
    std::exception_ptr exception;

    explicit TextBoxViewLifecycleHost(PTBOX box) : box(box) {}

    MMTextBoxViewLifecycleServices Services() { return {this, Call}; }

    void Rethrow() const
    {
        if (exception)
            std::rethrow_exception(exception);
    }

    static int Call(void *context, MMTextBoxViewLifecycleOperation operation, MMTextBoxViewLifecycleRequest *request)
    {
        auto &host = *static_cast<TextBoxViewLifecycleHost *>(context);
        auto &q = *request;
        auto object = static_cast<PGraphicsObject>(q.object);
        try
        {
            switch (operation)
            {
            case MM_BOX_VIEW_NEW_BORDER:
                q.object = static_cast<PGraphicsObject>(NewObj TextBoxBase(host.box, host.block));
                break;
            case MM_BOX_VIEW_NEW_CHILD:
            {
                auto block = host.block;
                RC absolute(q.absolute.left, q.absolute.top, q.absolute.right, q.absolute.bottom);
                RC relative(q.relative.left, q.relative.top, q.relative.right, q.relative.bottom);
                block->Set(block->_hid, object, block->_grfgob, block->_gin, &absolute, &relative);
                q.child = static_cast<PGraphicsObject>(host.box->PddgNew(block));
                break;
            }
            case MM_BOX_VIEW_LINK_BORDER:
            {
                auto view = static_cast<PTextBoxGobject>(static_cast<PGraphicsObject>(q.child));
                view->SetTbxb(static_cast<PTextBoxBase>(object));
                break;
            }
            case MM_BOX_VIEW_NEW_TEXT:
                q.object = static_cast<PGraphicsObject>(NewObj TextBoxGobject(host.box, host.block));
                break;
            case MM_BOX_VIEW_INIT_TEXT:
                return static_cast<PTextBoxGobject>(object)->_FInit();
            case MM_BOX_VIEW_STORE_WIDTH:
            {
                RC bounds;
                auto view = static_cast<PTextBoxGobject>(object);
                view->GetRc(&bounds, cooLocal);
                view->_viewportWidth = bounds.Dxp();
                break;
            }
            case MM_BOX_VIEW_RELEASE:
                object->Release();
                break;
            case MM_BOX_VIEW_FIND_CHILD:
            {
                auto child = host.box->PddgGet(0);
                AssertPo(child, 0);
                q.object = static_cast<PGraphicsObject>(child);
                break;
            }
            case MM_BOX_VIEW_ACTIVATE_CHILD:
                static_cast<PDocumentDisplayGraphicsObject>(object)->Activate(q.active != 0);
                break;
            case MM_BOX_VIEW_RAISE_BORDER:
                host.border->BringToFront();
                break;
            case MM_BOX_VIEW_SELECT_SCENE:
                host.box->Pscen()->SelectTbox(host.box);
                break;
            case MM_BOX_VIEW_ACTIVATE_TEXT:
                host.view->TextBoxGobject_PAR::Activate(q.active != 0);
                break;
            case MM_BOX_VIEW_SELECT_DOCUMENT:
                host.box->Select(q.active != 0);
                break;
            }
            return 1;
        }
        catch (...)
        {
            host.exception = std::current_exception();
            return -1;
        }
    }
};

/****************************************************
 *
 * Creates a textbox display area.
 *
 * Parameters:
 *	ptbox - The owning text box for this view.
 *	pgcb - Creation block.
 *
 * Returns:
 *  A pointer to the view, else pvNil.
 *
 ****************************************************/
PTextBoxBase TextBoxBase::PtbxbNew(PTBOX ptbox, PGraphicsObjectBlock pgcb)
{
    AssertPo(ptbox, 0);
    AssertPvCb(pgcb, size(GraphicsObjectBlock));

    TextBoxViewLifecycleHost host(ptbox);
    host.block = pgcb;
    const auto services = host.Services();
    void *border;
    mm_text_box_view_create_border(&border, &services);
    host.Rethrow();
    return static_cast<PTextBoxBase>(static_cast<PGraphicsObject>(border));
}

static_assert(toolTboxUpDown == MM_BOX_TOOL_VERTICAL && toolTboxLeftRight == MM_BOX_TOOL_HORIZONTAL &&
                  toolTboxFalling == MM_BOX_TOOL_FALLING && toolTboxRising == MM_BOX_TOOL_RISING,
              "Studio text-box border cursor IDs must agree");
static_assert(MM_BOX_BORDER_MIN_WIDTH == (kdxpMinTbox) + 2 * kdzpBorderTbox &&
                  MM_BOX_BORDER_MIN_HEIGHT == kdypMinTbox + 2 * kdzpBorderTbox,
              "text-box minimum bounds must include the border");

struct TextBoxBase::BorderHost
{
    PTextBoxBase border;
    PTBOX box;
    PMovieView view;
    PCMD_MOUSE command;
    std::exception_ptr exception;

    BorderHost(PTextBoxBase border, PCMD_MOUSE command = nullptr)
        : border(border), box(border->_ptbox), view(static_cast<PMovieView>(Movie()->PddgGet(0))), command(command)
    {
        AssertPo(view, 0);
    }

    PMovie Movie() const { return box->Pscen()->Pmvie(); }
    MMTextBoxBorderServices Services() { return {this, Call, WithRuntime, WithScene, WithClipboard}; }

    int Check(int status) const
    {
        if (exception)
            std::rethrow_exception(exception);
        return status;
    }

    static MMTextBoxBounds Pack(const RC &rc) { return {rc.xpLeft, rc.ypTop, rc.xpRight, rc.ypBottom}; }
    static RC Unpack(const MMTextBoxBounds &rc) { return RC(rc.left, rc.top, rc.right, rc.bottom); }
    static int WithRuntime(void *context, MMTextBoxRuntimeApply apply, void *data)
    {
        auto &host = *static_cast<BorderHost *>(context);
        try
        {
            return TextBox::_WithRuntime(host.box, apply, data);
        }
        catch (...)
        {
            host.exception = std::current_exception();
            return -1;
        }
    }
    static int WithScene(void *context, MMTextBoxSceneApply apply, void *data)
    {
        auto &host = *static_cast<BorderHost *>(context);
        return TextBoxEditHost::WithScene(host.box, apply, data, host.exception);
    }
    static int WithClipboard(void *context, MMTextBoxClipboardDispatch dispatch, int action, int inlineText)
    {
        auto &host = *static_cast<BorderHost *>(context);
        try
        {
            auto view = static_cast<PTextBoxGobject>(host.box->PddgGet(0));
            return TextBoxGobject::_WithClipboard(view, dispatch, action, inlineText);
        }
        catch (...)
        {
            host.exception = std::current_exception();
            return -1;
        }
    }

    static int Call(void *context, MMTextBoxBorderOperation operation, MMTextBoxBorderRequest *request)
    {
        auto &host = *static_cast<BorderHost *>(context);
        auto &q = *request;
        auto border = host.border;
        try
        {
            switch (operation)
            {
            case MM_BOX_BORDER_TOOL:
                q.value = host.view->Tool();
                break;
            case MM_BOX_BORDER_PARENT:
            case MM_BOX_BORDER_LOCAL:
            {
                RC rc;
                border->GetRc(&rc, operation == MM_BOX_BORDER_PARENT ? cooParent : cooLocal);
                q.bounds = Pack(rc);
                break;
            }
            case MM_BOX_BORDER_EXPECT_CAPTURE:
                if (q.value)
                {
                    Assert(vpcex->PgobTracking() == border, "not tracking mouse!");
                    Assert(host.command->cid == cidTrackMouse, 0);
                }
                else
                {
                    Assert(vpcex->PgobTracking() == pvNil, "mouse already being tracked!");
                }
                break;
            case MM_BOX_BORDER_CLICK:
                vpcex->EnqueueCid(cidTboxClicked, pvNil, pvNil, q.index, q.value != 0);
                break;
            case MM_BOX_BORDER_DELETE_SOUND:
                host.Movie()->Pmcc()->PlayUISound(toolActorNuke, fcustShift);
                break;
            case MM_BOX_BORDER_WARP:
                vpappb->PositionCurs(border->PgobPar(), q.x, q.y);
                break;
            case MM_BOX_BORDER_CAPTURE:
                vpcex->TrackMouse(border);
                break;
            case MM_BOX_BORDER_END_CAPTURE:
                vpcex->EndMouseTracking();
                break;
            case MM_BOX_BORDER_HIDE_CURSOR:
                vpappb->HideCurs();
                break;
            case MM_BOX_BORDER_SHOW_CURSOR:
                vpappb->ShowCurs();
                break;
            case MM_BOX_BORDER_MINIMIZED:
                return host.Movie()->Pmcc()->FMinimized();
            case MM_BOX_BORDER_POSITION_VIEW:
            {
                RC rc = Unpack(q.bounds);
                border->SetPos(&rc);
                break;
            }
            case MM_BOX_BORDER_SET_BOUNDS:
            case MM_BOX_BORDER_SELECTED:
            case MM_BOX_BORDER_SELECT:
            case MM_BOX_BORDER_INDEX:
            case MM_BOX_BORDER_REMOVE:
                return -1;
            case MM_BOX_BORDER_ENABLE_MOVE:
                host.view->SetTool(toolTboxMove);
                host.Movie()->Pmcc()->ChangeTool(toolTboxMove);
                break;
            case MM_BOX_BORDER_NEW_UNDO:
                q.undo = TextBoxUndoSize::PtunsNew();
                break;
            case MM_BOX_BORDER_ADD_UNDO:
            {
                auto undo = static_cast<PTextBoxUndoSize>(q.undo);
                undo->Backend()->index = q.index;
                undo->Backend()->bounds = q.bounds;
                return host.Movie()->FAddUndo(undo);
            }
            case MM_BOX_BORDER_UNDO_ERROR:
                PushErc(ercSocNotUndoable);
                break;
            case MM_BOX_BORDER_CLEAR_UNDO:
                host.Movie()->ClearUndo();
                break;
            case MM_BOX_BORDER_RELEASE_UNDO:
                static_cast<PTextBoxUndoSize>(q.undo)->Release();
                break;
            }
            return 1;
        }
        catch (...)
        {
            host.exception = std::current_exception();
            return -1;
        }
    }
};

void TextBoxBase::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    AssertThis(0);
    AssertPo(pgnv, 0);
    AssertPvCb(prcClip, size(RC));
    Assert(_ptbox->FIsVisible(), "DocumentDisplayGraphicsObject existing for invisible tbox");

    if (!_ptbox->FSelected())
        return;

    RC source;
    pgnv->GetRcSrc(&source);
    const auto bounds = BorderHost::Pack(source);
    MMTextBoxBounds outline, handles[8];
    mm_text_box_border_geometry(&bounds, &outline, handles);
    RC frame = BorderHost::Unpack(outline);
    pgnv->FrameRcApt(&frame, &vaptLtGray, _ptbox->FStory() ? kacrBlack : kacrYellow, kacrClear);

    for (const auto &handle : handles)
    {
        RC rectangle = BorderHost::Unpack(handle);
        if (rectangle.FIntersect(prcClip))
        {
            pgnv->FillRc(&rectangle, kacrWhite);
            pgnv->FrameRc(&rectangle, kacrBlack);
        }
    }
}

bool TextBoxBase::FCmdTrackMouse(PCMD_MOUSE pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    auto client = _ptbox->Pscen()->Pmvie()->Pmcc();
    const MMTextBoxBounds workspace{0, 0, client->Dxp(), client->Dyp()};
    BorderHost host(this, pcmd);
    PT point(pcmd->xp, pcmd->yp);
    MapPt(&point, cooLocal, cooParent);
    const int pointer = (pcmd->cid == cidMouseDown ? MM_BOX_POINTER_DOWN : 0) |
                        (pcmd->grfcust & fcustMouse ? MM_BOX_POINTER_HELD : 0);
    const MMTextBoxBorderInput input{workspace, pcmd->xp, pcmd->yp, point.xp, point.yp, pointer};
    const auto services = host.Services();
    static MMI32 pressedIndex = ivNil; // The command dispatcher captures one border at a time.
    return host.Check(mm_text_box_border_track(&_border, &pressedIndex, &input, &services)) > 0;
}

bool TextBoxBase::FCmdMouseMove(PCMD_MOUSE pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    BorderHost host(this);
    RC local;
    GetRc(&local, cooLocal);
    const auto bounds = BorderHost::Pack(local);
    const auto cursor = mm_text_box_border_cursor(host.view->Tool(), &bounds, pcmd->xp, pcmd->yp);
    host.Movie()->Pmcc()->SetCurs(cursor);
    return fTrue;
}

/***************************************************************************
 *
 * Callback for when this text box window gets activated
 *
 * Parameters:
 *  fActive - Is this the active window?
 *
 * Returns:
 *  None.
 *
 **************************************************************************/
void TextBoxBase::Activate(bool fActive)
{
    TextBoxViewLifecycleHost host(_ptbox);
    host.border = this;
    const auto services = host.Services();
    mm_text_box_view_activate_border(fActive, &services);
    host.Rethrow();
}

bool TextBoxBase::FPtIn(long xp, long yp)
{
    AssertThis(0);
    BorderHost host(this);
    return mm_text_box_border_hits(host.view->Tool(), host.view->FTextMode(), _ptbox->Pscen()->PtboxSelected() == _ptbox) &&
           TextBoxBase_PAR::FPtIn(xp, yp);
}

void TextBoxBase::AttachToMouse(void)
{
    AssertThis(0);
    BorderHost host(this);
    const auto services = host.Services();
    host.Check(mm_text_box_border_attach(&_border, &services));
}

#ifdef DEBUG

/****************************************************
 * Mark memory used by the TextBoxBase
 *
 * Parameters:
 * 	None.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void TextBoxBase::MarkMem(void)
{
    AssertThis(0);
    TextBoxBase_PAR::MarkMem();
}

/***************************************************************************
 *
 * Assert the validity of the TextBoxBase.
 *
 * Parameters:
 *	grf - Bit field of options
 *
 * Returns:
 *  None.
 *
 **************************************************************************/
void TextBoxBase::AssertValid(LegacyUlong grf)
{
    TextBoxBase_PAR::AssertValid(fobjAllocated);
}

#endif

//
// Disable the some default rich text functionality,
// and then intercept other commands.
//
BEGIN_CMD_MAP(TextBoxGobject, DocumentDisplayGraphicsObject)
ON_CID_GEN(cidSave, pvNil, pvNil)
ON_CID_GEN(cidClose, pvNil, pvNil)
ON_CID_GEN(cidSaveAndClose, pvNil, pvNil)
ON_CID_GEN(cidSaveAs, pvNil, pvNil)
ON_CID_GEN(cidSaveCopy, pvNil, pvNil)
ON_CID_GEN(cidCutTool, &TextBoxGobject::FCmdClip, &TextBoxGobject::FEnableDdgCmd)
ON_CID_GEN(cidCopyTool, &TextBoxGobject::FCmdClip, &TextBoxGobject::FEnableDdgCmd)
ON_CID_GEN(cidPasteTool, &TextBoxGobject::FCmdClip, &TextBoxGobject::FEnableDdgCmd)
ON_CID_GEN(cidPaste, &TextBoxGobject::FCmdClip, &TextBoxGobject::FEnableDdgCmd)
ON_CID_GEN(cidCut, &TextBoxGobject::FCmdClip, pvNil)
ON_CID_GEN(cidCopy, &TextBoxGobject::FCmdClip, pvNil)
ON_CID_GEN(cidUndo, pvNil, pvNil)
ON_CID_GEN(cidRedo, pvNil, pvNil)
END_CMD_MAP_NIL()

/****************************************************
 *
 * Destructor for text box DDGs.
 *
 ****************************************************/
TextBoxGobject::~TextBoxGobject()
{
}

/****************************************************
 *
 * Creates a textbox display area.
 *
 * Parameters:
 *	ptbox - The owning text box for this view.
 *	pgcb - Creation block.
 *
 * Returns:
 *  A pointer to the view, else pvNil.
 *
 ****************************************************/
PTextBoxGobject TextBoxGobject::PtbxgNew(PTBOX ptbox, PGraphicsObjectBlock pgcb)
{
    AssertPo(ptbox, 0);
    AssertPvCb(pgcb, size(GraphicsObjectBlock));

    TextBoxViewLifecycleHost host(ptbox);
    host.block = pgcb;
    const auto services = host.Services();
    void *view;
    mm_text_box_view_create_text(&view, &services);
    host.Rethrow();
    return static_cast<PTextBoxGobject>(static_cast<PGraphicsObject>(view));
}

struct TextBoxGobject::ViewportHost
{
    PTextBoxGobject view;
    std::exception_ptr exception;

    explicit ViewportHost(PTextBoxGobject view) : view(view) {}

    MMTextBoxViewServices Services() { return {this, Call}; }
    int Check(int result) const
    {
        if (exception)
            std::rethrow_exception(exception);
        return result;
    }

    static MMPixelRect Pack(const RC &rc) { return {rc.xpLeft, rc.ypTop, rc.xpRight, rc.ypBottom}; }
    static RC Unpack(const MMPixelRect &rc) { return RC(rc.left, rc.top, rc.right, rc.bottom); }

    static int Call(void *context, MMTextBoxViewOperation operation, MMTextBoxViewRequest *request)
    {
        auto &host = *static_cast<ViewportHost *>(context);
        auto &q = *request;
        try
        {
            switch (operation)
            {
            case MM_BOX_VIEW_RESIZE_SCROLL:
                host.view->TextBoxGobject_PAR::_NewRc();
                break;
            case MM_BOX_VIEW_TEXT_LENGTH:
                q.value = host.view->_ptxtb->CpMac();
                break;
            case MM_BOX_VIEW_REFLOW:
                host.view->_Reformat(0, q.value, q.value);
                break;
            case MM_BOX_VIEW_NATURAL_HEIGHT:
            {
                long height;
                host.view->GetNaturalSize(pvNil, &height);
                q.value = height;
                break;
            }
            case MM_BOX_VIEW_SCROLL_TOP:
                q.value = host.view->_viewport.top;
                break;
            case MM_BOX_VIEW_HEIGHT:
            {
                RC bounds;
                host.view->GetRc(&bounds, cooLocal);
                q.value = bounds.Dyp();
                break;
            }
            case MM_BOX_VIEW_RESET_SCROLL:
                host.view->_Scroll(scaToVal, scaToVal, 0, 0);
                break;
            case MM_BOX_VIEW_GET_POSITION:
            {
                RC absolute, relative;
                host.view->GetPos(&absolute, &relative);
                q.absolute = Pack(absolute);
                q.relative = Pack(relative);
                break;
            }
            case MM_BOX_VIEW_SET_POSITION:
            {
                RC absolute = Unpack(q.absolute), relative = Unpack(q.relative);
                host.view->SetPos(&absolute, &relative);
                break;
            }
            }
            return 1;
        }
        catch (...)
        {
            host.exception = std::current_exception();
            return -1;
        }
    }
};

/****************************************************
 *
 * Draws a textbox innards
 *
 * Parameters:
 *	pgnv - The graphic environment describing the draw.
 *	prcClip - the clipping rectangle to draw into.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void TextBoxGobject::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    AssertThis(0);
    AssertPo(pgnv, 0);
    AssertPvCb(prcClip, size(RC));

    RC bounds;
    GetRc(&bounds, cooParent);
    const auto view = ViewportHost::Pack(bounds);
    const auto clip = ViewportHost::Pack(*prcClip);
    MMPixelRect visible;
    mm_text_box_view_clip(&view, &clip, &visible);
    RC local = ViewportHost::Unpack(visible);
    pgnv->ClipRc(&local);
    TextBoxGobject_PAR::Draw(pgnv, &local);
}

/***************************************************************************
 *
 * Callback for when this text box window gets activated
 *
 * Parameters:
 *  fActive - Is this the active window?
 *
 * Returns:
 *  None.
 *
 **************************************************************************/
void TextBoxGobject::Activate(bool fActive)
{
    AssertThis(0);
    auto box = static_cast<PTBOX>(_pdocb);
    AssertPo(box, 0);

    TextBoxViewLifecycleHost host(box);
    host.view = this;
    const auto services = host.Services();
    mm_text_box_view_activate_text(fActive, &services);
    host.Rethrow();
}

static_assert(toolCopyObject == MM_BOX_TOOL_COPY_OBJECT && toolCutObject == MM_BOX_TOOL_CUT_OBJECT &&
                  toolPasteObject == MM_BOX_TOOL_PASTE_OBJECT && toolTboxMove == MM_BOX_TOOL_MOVE &&
                  toolSceneNuke == MM_BOX_TOOL_DELETE_SCENE && toolIBeam == MM_BOX_TOOL_IBEAM &&
                  toolSceneChop == MM_BOX_TOOL_CHOP_SCENE && toolSceneChopBack == MM_BOX_TOOL_CHOP_BACK &&
                  toolCutText == MM_BOX_TOOL_CUT_TEXT && toolCopyText == MM_BOX_TOOL_COPY_TEXT &&
                  toolPasteText == MM_BOX_TOOL_PASTE_TEXT && toolActorNuke == MM_BOX_TOOL_DELETE &&
                  toolTboxPaintText == MM_BOX_TOOL_PAINT && toolTboxFillBkgd == MM_BOX_TOOL_FILL &&
                  toolTboxStory == MM_BOX_TOOL_STORY && toolTboxCredit == MM_BOX_TOOL_CREDIT &&
                  toolTboxFont == MM_BOX_TOOL_FONT && toolTboxStyle == MM_BOX_TOOL_STYLE &&
                  toolTboxSize == MM_BOX_TOOL_SIZE,
              "Studio text-box tool IDs must agree");

struct TextBoxGobject::ToolHost
{
    PTextBoxGobject view;
    PTBOX box;
    PMovieView movieView;
    PCMD_MOUSE command;
    std::exception_ptr exception;

    ToolHost(PTextBoxGobject view, PCMD_MOUSE command = nullptr)
        : view(view), box(static_cast<PTBOX>(view->_pdocb)), command(command)
    {
        AssertPo(box, 0);
        movieView = static_cast<PMovieView>(Movie()->PddgGet(0));
        AssertPo(movieView, 0);
    }

    PMovie Movie() const { return box->Pscen()->Pmvie(); }
    MMTextBoxToolServices Services()
    {
        return {this, static_cast<MMU32>(kacrBlack.LwGet()), Call, WithClipboard, WithScene, WithEdit};
    }

    int Check(int status) const
    {
        if (exception)
            std::rethrow_exception(exception);
        return status;
    }

    static int WithClipboard(void *context, MMTextBoxClipboardDispatch dispatch, int action, int inlineText)
    {
        auto &host = *static_cast<ToolHost *>(context);
        try
        {
            return TextBoxGobject::_WithClipboard(host.view, dispatch, action, inlineText);
        }
        catch (...)
        {
            host.exception = std::current_exception();
            return -1;
        }
    }
    static int WithScene(void *context, MMTextBoxSceneApply apply, void *data)
    {
        auto &host = *static_cast<ToolHost *>(context);
        return TextBoxEditHost::WithScene(host.box, apply, data, host.exception);
    }
    static int WithEdit(void *context, MMTextBoxEditApply apply, void *data)
    {
        auto &host = *static_cast<ToolHost *>(context);
        try
        {
            return TextBox::_WithEdit(host.box, apply, data);
        }
        catch (...)
        {
            host.exception = std::current_exception();
            return -1;
        }
    }

    static int Call(void *context, MMTextBoxToolOperation operation, MMTextBoxToolRequest *request)
    {
        auto &host = *static_cast<ToolHost *>(context);
        auto &q = *request;
        try
        {
            switch (operation)
            {
            case MM_BOX_TOOL_SET_VIEW:
                host.movieView->SetTool(q.value);
                break;
            case MM_BOX_TOOL_SET_STUDIO:
                host.Movie()->Pmcc()->ChangeTool(q.value);
                break;
            case MM_BOX_TOOL_TRACK_SELECTION:
                host.view->TextBoxGobject_PAR::FCmdTrackMouse(host.command);
                break;
            case MM_BOX_TOOL_POINTER:
                q.value = (host.command->cid == cidMouseDown ? MM_BOX_POINTER_DOWN : 0) |
                          (host.command->grfcust & fcustMouse ? MM_BOX_POINTER_HELD : 0);
                break;
            case MM_BOX_TOOL_CLICKED:
                vpcex->EnqueueCid(cidTboxClicked, pvNil, pvNil, q.index, q.value != 0);
                break;
            case MM_BOX_TOOL_READ_TOOL:
                q.value = host.movieView->Tool();
                break;
            case MM_BOX_TOOL_SOUND:
                host.Movie()->Pmcc()->PlayUISound(q.value, q.word ? fcustShift : 0);
                break;
            case MM_BOX_TOOL_READ_FORMAT:
                switch (q.value)
                {
                case MM_BOX_TEXT_COLOR: q.word = host.movieView->AcrPaint().LwGet(); break;
                case MM_BOX_TEXT_FONT: q.word = host.movieView->OnnTextCur(); break;
                case MM_BOX_TEXT_STYLE: q.word = host.movieView->GrfontStyleTextCur(); break;
                case MM_BOX_TEXT_HEIGHT: q.word = host.movieView->DypFontTextCur(); break;
                }
                break;
            case MM_BOX_TOOL_SELECTION:
                return host.view->FTextSelected();
            case MM_BOX_TOOL_FORMAT:
            {
                auto character = KauaiTextFormat::UnpackCharacter(q.character);
                auto difference = KauaiTextFormat::UnpackCharacter(q.difference);
                return host.view->FApplyChp(&character, &difference);
            }
            }
            return 1;
        }
        catch (...)
        {
            host.exception = std::current_exception();
            return -1;
        }
    }
};

void TextBoxGobject::InvalCp(long cp, long ccpIns, long ccpDel)
{
    ToolHost host(this);
    const auto services = host.Services();
    host.Check(mm_text_box_tool_edit(host.movieView->Tool(), ccpIns, ccpDel, &services));
    TextBoxGobject_PAR::InvalCp(cp, ccpIns, ccpDel);
}

bool TextBoxGobject::FCmdMouseMove(PCMD_MOUSE pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    ToolHost host(this);
    host.Movie()->Pmcc()->SetCurs(mm_text_box_tool_cursor(host.movieView->Tool()));
    return fTrue;
}

bool TextBoxGobject::FCmdTrackMouse(PCMD_MOUSE pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    ToolHost host(this, pcmd);
    const auto services = host.Services();
    return host.Check(mm_text_box_tool_track(host.movieView->Tool(), &services)) > 0;
}

bool TextBoxGobject::FPtIn(long xp, long yp)
{
    AssertThis(0);
    ToolHost host(this);
    return mm_text_box_tool_hits(host.movieView->Tool(), host.movieView->FTextMode()) &&
           TextBoxGobject_PAR::FPtIn(xp, yp);
}


/***************************************************************************
 *
 * Used for resizing.  We don't actually change the width of the
 * document, only the size of the view.
 *
 * NOTE: Do not AssertThis(0) in this routine, as this routine
 * is called during a time the doc is invalid.
 *
 * Parameters:
 *  None.
 *
 * Returns:
 *	Width in pixels.
 *
 **************************************************************************/
long TextBoxGobject::_DxpDoc()
{
    AssertBaseThis(0);
    static_assert(kdxpIndentTxtg == MM_BOX_TEXT_INDENT, "caption and rich-text insets must agree");

    RC rc;
    GetRc(&rc, cooLocal);
    return mm_text_box_view_width(rc.Dxp());
}

/***************************************************************************
 *
 * Notification that there is a new rectangle.  Here we reformat the text
 * to fit into the new rectangle.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 * 	None.
 *
 **************************************************************************/
void TextBoxGobject::_NewRc(void)
{
    AssertBaseThis(0);

    RC rc;
    GetRc(&rc, cooLocal);
    ViewportHost host(this);
    const auto services = host.Services();
    host.Check(mm_text_box_view_resize(&_viewportWidth, rc.Dxp(), &services));
}

static int TextBoxClipboardCommand(long command)
{
    switch (command)
    {
    case cidCut: return MM_BOX_CLIP_CUT;
    case cidCopy: return MM_BOX_CLIP_COPY;
    case cidPaste: return MM_BOX_CLIP_PASTE;
    case cidCutTool: return MM_BOX_CLIP_CUT_TOOL;
    case cidCopyTool: return MM_BOX_CLIP_COPY_TOOL;
    case cidPasteTool: return MM_BOX_CLIP_PASTE_TOOL;
    default: return MM_BOX_CLIP_UNKNOWN;
    }
}

struct TextBoxGobject::ClipboardHost
{
    PTextBoxGobject view;
    PTBOX box;
    PMovie movie;
    PCommand command;
    std::exception_ptr exception;

    ClipboardHost(PTextBoxGobject view, PCommand command = nullptr)
        : view(view), box(static_cast<PTBOX>(view->_pdocb)),
          movie(box->Pscen() ? box->Pscen()->Pmvie() : nullptr), command(command)
    {
    }

    MMTextBoxClipboardServices Services() { return {this, Call}; }

    int Check(int result)
    {
        if (exception)
            std::rethrow_exception(exception);
        return result;
    }

    static long CommandId(int action)
    {
        switch (action)
        {
        case MM_BOX_CLIP_CUT: return cidCut;
        case MM_BOX_CLIP_COPY: return cidCopy;
        default: return cidPaste;
        }
    }

    static long SoundTool(int action, bool inlineText)
    {
        switch (action)
        {
        case MM_BOX_CLIP_CUT: return inlineText ? toolCutText : toolCutObject;
        case MM_BOX_CLIP_COPY: return inlineText ? toolCopyText : toolCopyObject;
        default: return inlineText ? toolPasteText : toolPasteObject;
        }
    }

    static int Call(void *context, MMTextBoxClipboardOperation operation, MMTextBoxClipboardRequest *request)
    {
        auto &host = *static_cast<ClipboardHost *>(context);
        auto &q = *request;
        try
        {
            switch (operation)
            {
            case MM_BOX_CLIP_BOX_SELECTED: return host.box->FSelected();
            case MM_BOX_CLIP_TEXT_SELECTED: return host.view->FTextSelected();
            case MM_BOX_CLIP_EMPTY: return vpclip->FDocIsClip(pvNil);
            case MM_BOX_CLIP_CAN_PASTE_TEXT: return host.view->_FPaste(vpclip, fFalse, cidPaste);
            case MM_BOX_CLIP_HAS_ACTOR: return vpclip->FGetFormat(kclsActorClipboard);
            case MM_BOX_CLIP_HAS_BOX: return vpclip->FGetFormat(kclsTextBoxClipboard);
            case MM_BOX_CLIP_GET_ACTOR:
            case MM_BOX_CLIP_GET_BOX:
            {
                PDocumentBase document;
                long kind = operation == MM_BOX_CLIP_GET_ACTOR ? kclsActorClipboard : kclsTextBoxClipboard;
                if (!vpclip->FGetFormat(kind, &document))
                    return 0;
                q.object = document;
                break;
            }
            case MM_BOX_CLIP_ROUTE_ONLY:
                return static_cast<PActorClipboard>(static_cast<PDocumentBase>(q.object))->FRouteOnly();
            case MM_BOX_CLIP_RELEASE: static_cast<PDocumentBase>(q.object)->Release(); break;
            case MM_BOX_CLIP_CREATE:
                q.object = static_cast<PDocumentBase>(TextBoxClipboard::PtclpNew(host.box));
                return q.object != nullptr;
            case MM_BOX_CLIP_HIDE: return host.movie->FHideTbox();
            case MM_BOX_CLIP_PUBLISH: vpclip->Set(static_cast<PDocumentBase>(q.object)); break;
            case MM_BOX_CLIP_PASTE_BOX:
            {
                auto scene = host.box->Pscen();
                auto document = static_cast<PTextBoxClipboard>(static_cast<PDocumentBase>(q.object));
                return scene && document->FPaste(scene);
            }
            case MM_BOX_CLIP_EDIT_TEXT:
            {
                Command cmd = {};
                cmd.cid = CommandId(q.action);
                return host.view->TextBoxGobject_PAR::FCmdClip(&cmd);
            }
            case MM_BOX_CLIP_COLLAPSE:
                host.view->SetSel(host.view->_selection.focus, host.view->_selection.focus);
                break;
            case MM_BOX_CLIP_CUE:
                if (host.movie)
                    host.movie->Pmcc()->PlayUISound(SoundTool(q.action, q.inline_text != 0));
                break;
            case MM_BOX_CLIP_FORWARD:
            {
                Command cmd = *host.command;
                cmd.pcmh = host.movie->PddgGet(0);
                vpcex->EnqueueCmd(&cmd);
                break;
            }
            case MM_BOX_CLIP_DIAGNOSTIC:
                switch (q.action)
                {
                case MM_BOX_CLIP_UNSUPPORTED: PushErc(ercSocCannotPasteThatHere); break;
                case MM_BOX_CLIP_NOTHING: PushErc(ercSocNothingToPaste); break;
                default: Bug("Unknown tool type"); break;
                }
                break;
            }
            return 1;
        }
        catch (...)
        {
            host.exception = std::current_exception();
            return -1;
        }
    }
};

bool TextBoxGobject::FCmdClip(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    ClipboardHost host(this, pcmd);
#ifdef DEBUG
    auto view = static_cast<PMovieView>(host.movie->PddgGet(0));
    AssertPo(view, 0);
    Assert(view->FTextMode(), "Bad mode");
#endif
    const auto services = host.Services();
    return host.Check(mm_text_box_clipboard_command(TextBoxClipboardCommand(pcmd->cid), &services)) > 0;
}

bool TextBoxGobject::FEnableDdgCmd(PCommand pcmd, ulong *pgrfeds)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    AssertVarMem(pgrfeds);

    ClipboardHost host(this);
    const auto services = host.Services();
    *pgrfeds = fedsEnable;
    const int result = host.Check(mm_text_box_clipboard_enable(TextBoxClipboardCommand(pcmd->cid), &services));
    if (result == MM_BOX_CLIP_USE_PARENT)
        return TextBoxGobject_PAR::FEnableDdgCmd(pcmd, pgrfeds);
    if (result == MM_BOX_CLIP_DISABLED)
        *pgrfeds = fedsDisable;
    return fTrue;
}

int TextBoxGobject::_WithClipboard(PTextBoxGobject view, MMTextBoxClipboardDispatch dispatch, int action, int inlineText)
{
    AssertPo(view, 0);
    ClipboardHost host(view);
    const auto services = host.Services();
    return host.Check(dispatch(action, inlineText, &services));
}

/****************************************************
 *
 * Decides if a text box needs to scroll right now.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  fTrue if yes, else fFalse.
 *
 ****************************************************/
bool TextBoxGobject::FNeedToScroll()
{
    AssertThis(0);
    ViewportHost host(this);
    const auto services = host.Services();
    return host.Check(mm_text_box_view_needs_scroll(&services)) > 0;
}

/****************************************************
 *
 * Scrolls up by one pixel, or to the beginning of the text.
 *
 * Parameters:
 *	scaVert - How to scroll vertically, scaNil == go to top,
 *		anything else scrolls down by 1 pixel.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void TextBoxGobject::Scroll(long scaVert)
{
    AssertThis(0);
    ViewportHost host(this);
    const auto services = host.Services();
    host.Check(mm_text_box_view_scroll(scaVert, &services));
}

void TextBoxGobject::_RestoreAuthoringBounds()
{
    AssertThis(0);
    ViewportHost host(this);
    const auto services = host.Services();
    host.Check(mm_text_box_view_restore_bounds(&services));
}

/****************************************************
 *
 * Tells if any text is selected or not.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
bool TextBoxGobject::FTextSelected(void)
{
    AssertThis(0);
    return (_selection.anchor != _selection.focus);
}

/****************************************************
 *
 * Get the character properties for displaying the given cp.
 *
 * Parameters:
 *	cp - Character position.
 *	pchp - Destination chp.
 *	pcpMin - Starting character position.
 *	pcpLim - Ending character position.
 *
 * Returns:
 * 	None.
 *
 ****************************************************/
void TextBoxGobject::_FetchChp(long cp, PCHP pchp, long *pcpMin, long *pcpLim)
{
    TextBoxGobject_PAR::_FetchChp(cp, pchp, pcpMin, pcpLim);
    static_assert(kbRgbAcr == 1, "caption RGB words must use the native tag");
    const auto foreground = static_cast<MMU32>(pchp->acrFore.LwGet());
    const auto display = mm_text_box_view_foreground(foreground);
    if (display != foreground)
        pchp->acrFore.SetFromLw(display);
}

#ifdef DEBUG

/****************************************************
 * Mark memory used by the TextBoxGobject
 *
 * Parameters:
 * 	None.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void TextBoxGobject::MarkMem(void)
{
    AssertThis(0);
    TextBoxGobject_PAR::MarkMem();
    MarkMemObj(_ptbxb);
}

/***************************************************************************
 *
 * Assert the validity of the TextBoxGobject.
 *
 * Parameters:
 *	grf - Bit field of options
 *
 * Returns:
 *  None.
 *
 **************************************************************************/
void TextBoxGobject::AssertValid(LegacyUlong grf)
{
    TextBoxGobject_PAR::AssertValid(fobjAllocated);
    AssertPo(_ptbxb, 0);
}

#endif // DEBUG

//
//
// BEGIN TextBox
//
//

/****************************************************
 *
 * Creates a textbox
 *
 * Parameters:
 *	pscen - Scene which owns this textbox.
 *	prcRel - The bounding rectangle of the DocumentDisplayGraphicsObject for the text box within the
 *		the owning MovieView.
 *	fStory - Is this a story text box?
 *
 * Returns:
 *  None.
 *
 ****************************************************/
PTBOX TextBox::PtboxNew(PScene pscen, RC *prcRel, bool fStory)
{
    AssertNilOrPo(pscen, 0); AssertPvCb(prcRel, size(RC));
    PTBOX result = nullptr;
    TextBoxEditHost host;
    host.bounds = prcRel; host.boxOutput = &result;
    auto services = host.Services();
    host.Check(mm_text_box_create(pscen, fStory, &services));
    return result;
}

bool TextBox::FCaptureRevision(MMTextBoxRevision *revision)
{
    TextBoxEditHost host;
    const auto services = host.Services();
    return mm_text_box_revision_capture(this, revision, &services) > 0;
}

PTBOX TextBox::PtboxFromRevision(const MMTextBoxRevision &revision)
{
    TextBoxEditHost host;
    const auto services = host.Services();
    void *result;
    return mm_text_box_revision_rebuild(&revision, &result, &services) > 0 ? static_cast<PTBOX>(result) : nullptr;
}

/****************************************************
 *
 * Sets the dirty flag on the movie.
 *
 * Parameters:
 *	fDirty - To dirty, or not to dirty, that is the question.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void TextBox::SetDirty(bool fDirty)
{
    AssertThis(0);
    TextBoxRuntimeHost host = {this};
    auto services = host.Services();
    host.Check(mm_text_box_dirty(&_runtime, fDirty, &services));
}

/****************************************************
 *
 * Reads a textbox
 *
 * Parameters:
 *	pcfl - Chunky file to read from.
 *	cno - The chunk number to read.
 *	pscen - Scene which owns this textbox.
 *
 * Returns:
 *  Pointer to a new tbox, else pvNil.
 *
 ****************************************************/
MMTextBoxLoadServices TextBox::_SceneLoadServices(void *exception)
{
    MMTextBoxLoadServices services = {};
    services.context = exception;
    services.create = [](void *context, MMTextBoxLoadTarget *out) -> int {
        try
        {
            auto box = NewObj TextBox;
            if (!box)
                return 0;
            *out = {box, &box->_data, &box->_runtime};
            return 1;
        }
        catch (const std::bad_alloc &) { *static_cast<std::exception_ptr *>(context) = std::current_exception(); return -1; }
        catch (...) { *static_cast<std::exception_ptr *>(context) = std::current_exception(); return -2; }
    };
    services.materialize = [](void *context, void *document, const MMMovieArchiveEditor *editor,
                              MMChunkOwnerRead *reader, const MMTextChunk *chunk) -> int {
        try
        {
            return static_cast<PTBOX>(document)->_FReadArchive(*editor, reader, chunk->type, chunk->number, true);
        }
        catch (const std::bad_alloc &) { *static_cast<std::exception_ptr *>(context) = std::current_exception(); return -1; }
        catch (...) { *static_cast<std::exception_ptr *>(context) = std::current_exception(); return -2; }
    };
    services.release = [](void *, void *document) { static_cast<PTBOX>(document)->Release(); };
    services.bad_file = [](void *) { PushErc(ercSocBadFile); };
    return services;
}

PTBOX TextBox::PtboxRead(MMResourceCache *cache, ChunkNumber number, PScene scene)
{
    AssertVarMem(cache);
    AssertNilOrPo(scene, 0);
    std::exception_ptr exception;
    const auto services = _SceneLoadServices(&exception);
    const auto text = KauaiMovieArchiveText();
    void *result;
    mm_text_box_read_cache(scene, number, cache, &text, &services, &result);
    if (exception)
        std::rethrow_exception(exception);
    return static_cast<PTBOX>(result);
}

/****************************************************
 *
 * Writes the text box to a specifc chunk number
 *
 * Parameters:
 *	pcfl - The chunky file to write to.
 *	cno - The chunk number to write to.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 ****************************************************/
bool TextBox::FWrite(PChunkyFile pcfl, ChunkNumber cno)
{
    AssertPo(pcfl, 0);
    MovieArchiveHost archive{pcfl};
    return FWrite(archive.Editor(), archive.Writer(), cno);
}

void TextBox::_BindSceneStore(MMTextBoxLiveStore *store)
{
    AssertThis(0);
    store->box = &_data;
    _BindLiveSave(&store->rich_text);
}

bool TextBox::FWrite(const MMMovieArchiveEditor &editor, const MMArchiveWriter &writer, ChunkNumber cno)
{
    MMTextBoxLiveStore store;
    _BindSceneStore(&store);
    return mm_text_box_store_live(cno, &store, &editor, &writer) > 0;
}

/****************************************************
 *
 * Sets the owning scene of the textbox.
 *
 * Parameters:
 *	pscen - The owning scene of the textbox.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void TextBox::SetScen(PScene pscen)
{
    AssertThis(0); AssertPo(pscen, 0);
    TextBoxRuntimeHost host = {this};
    auto services = host.Services();
    host.Check(mm_text_box_attach(&_data, &_runtime, pscen, &services));
}

/****************************************************
 *
 * Sets the type of the textbox.
 *
 * Parameters:
 *	fStory - fTrue if it is to become a story textbox,
 *		else fFalse.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void TextBox::SetTypeCore(bool fStory)
{
    AssertThis(0);
    TextBoxRuntimeHost host = {this};
    auto services = host.Services();
    host.Check(mm_text_box_set_type(&_data, fStory, &services));
}

/****************************************************
 *
 * Attaches the textbox to the mouse.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void TextBox::AttachToMouse(void)
{
    AssertThis(0);
    TextBoxRuntimeHost host = {this};
    auto services = host.Services();
    host.Check(mm_text_box_attach_mouse(&services));
}

/****************************************************
 *
 * Sets the type of the textbox and creates an undo object
 *
 * Parameters:
 *	fStory - fTrue if it is to become a story textbox,
 *		else fFalse.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 ****************************************************/
bool TextBox::FSetType(bool fStory)
{
    AssertThis(0);
    TextBoxEditHost host; host.box = this;
    auto services = host.Services();
    return host.Check(mm_text_box_change(this, MM_BOX_UNDO_TYPE, fStory, &services)) > 0;
}

/****************************************************
 *
 * Sets the bounding rectangle of the textbox.
 *
 * Parameters:
 *	prc - The new rectangle
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void TextBox::SetRc(RC *prc)
{
    AssertThis(0); AssertPvCb(prc, size(RC));
    MMTextBoxBounds bounds = {prc->xpLeft, prc->ypTop, prc->xpRight, prc->ypBottom};
    TextBoxRuntimeHost host = {this};
    host.nativeBounds = prc;
    host.liveBounds = &bounds;
    auto services = host.Services();
    host.Check(mm_text_box_set_bounds(&_data, &_runtime, &bounds, &services));
}

/****************************************************
 *
 * Returns if the text box is currently visible or not.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  fTrue if visible, else fFalse.
 *
 ****************************************************/
bool TextBox::FIsVisible(void)
{
    AssertThis(0);
    return mm_text_box_visible(&_data) != 0;
}

/***************************************************************************
 *
 * Returns the starting and ending frames the text box appears in.
 *
 * Parameters:
 *  pnfrmStart - Pointer to storage for first frame.
 *  pnfrmLast - Pointer to storage for final frame.
 *
 * Returns:
 *  fTrue if the lifetime is valid, else fFalse.
 *
 **************************************************************************/
bool TextBox::FGetLifetime(long *pnfrmStart, long *pnfrmLast)
{
    AssertThis(0); AssertVarMem(pnfrmStart); AssertVarMem(pnfrmLast);
    TextBoxRuntimeHost host = {this};
    auto services = host.Services();
    MMTextBoxLifetime value = {};
    int result = mm_text_box_lifetime(&_data, &value, &services);
    if (value.published & 1) *pnfrmStart = value.first;
    if (value.published & 2) *pnfrmLast = value.last;
    return host.Check(result) > 0;
}

/****************************************************
 *
 * Selects/Deselects a text box.
 *
 * Parameters:
 *	fSel - fTrue if the text box is to be selected, else
 *		fFalse.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void TextBox::Select(bool fSel)
{
    AssertThis(0);
    TextBoxRuntimeHost host = {this};
    auto services = host.Services();
    host.Check(mm_text_box_select(&_runtime, fSel, &services));
}

/****************************************************
 *
 * Makes a text box goto a certain frame.
 *
 * Parameters:
 *	nfrm - The destination frame number.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 ****************************************************/
bool TextBox::FGotoFrame(long nfrm)
{
    AssertThis(0);
    TextBoxRuntimeHost host = {this};
    auto services = host.Services();
    return host.Check(mm_text_box_goto(&_data, nfrm, &services)) > 0;
}

int TextBox::_WithRuntime(void *object, MMTextBoxRuntimeApply operation, void *context)
{
    auto caption = static_cast<PTBOX>(object);
    AssertPo(caption, 0);
    TextBoxRuntimeHost host = {caption};
    const auto runtime = host.Services();
    return host.Check(operation(context, &caption->_data, &caption->_runtime, &runtime));
}

/****************************************************
 *
 * Makes a text box visible at a certain frame.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 ****************************************************/
bool TextBox::FShowCore(void)
{
    AssertThis(0);
    TextBoxRuntimeHost host = {this};
    auto services = host.Services();
    return host.Check(mm_text_box_show(&_data, &services)) > 0;
}

/****************************************************
 *
 * Makes a text box visible at a certain frame and an undo.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 ****************************************************/
bool TextBox::FShow(void)
{
    AssertThis(0);
    TextBoxEditHost host; host.box = this;
    auto services = host.Services();
    return host.Check(mm_text_box_show_edit(this, &services)) > 0;
}

/****************************************************
 *
 * Removes a text box at a certain frame.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 ****************************************************/
void TextBox::HideCore(void)
{
    AssertThis(0);
    TextBoxRuntimeHost host = {this};
    auto services = host.Services();
    host.Check(mm_text_box_hide(&_data, &services));
}

int TextBox::_WithEdit(void *object, MMTextBoxEditApply operation, void *context)
{
    auto caption = static_cast<PTBOX>(object);
    AssertPo(caption, 0);
    TextBoxEditHost host;
    host.box = caption;
    const auto services = host.Services();
    return host.Check(operation(caption, &services, context));
}

/****************************************************
 *
 * Copies an entire text box.
 *
 * Parameters:
 *	pptbox - Place to store the new text box.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 ****************************************************/
bool TextBox::FDup(PTBOX *pptbox)
{
    AssertThis(0);
    TextBoxEditHost host; host.box = this; host.boxOutput = pptbox;
    auto services = host.Services();
    return host.Check(mm_text_box_duplicate(this, &services)) > 0;
}

/****************************************************
 *
 * Sets the background color of the text box.
 *
 * Parameters:
 *	acr - The color for the background.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 ****************************************************/
bool TextBox::FSetAcrBack(AbstractColor acr)
{
    AssertThis(0);
    TextBoxEditHost host; host.box = this;
    auto services = host.Services();
    return host.Check(mm_text_box_change(this, MM_BOX_UNDO_COLOR, static_cast<MMU32>(acr.LwGet()), &services)) > 0;
}

/****************************************************
 *
 * Sets the color for text in the text box.
 *
 * Parameters:
 *	acr - The color for the text.
 *
 * Returns:
 *  fTrue if possible, else fFalse.
 *
 ****************************************************/
bool TextBox::FSetAcrText(AbstractColor acr)
{
    AssertThis(0);
    TextBoxEditHost host; host.box = this;
    auto services = host.Services();
    return host.Check(mm_text_box_apply_selection(this, MM_BOX_TEXT_COLOR, static_cast<MMU32>(acr.LwGet()), &services)) > 0;
}

/******************************************************************************
    FSetDypFontText
        Sets the font size for the current selection of the textbox

    Arguments:
        long dypFont  --  The new font size

    Returns:  fTrue if it succeeds

************************************************************ PETED ***********/
bool TextBox::FSetDypFontText(long dypFont)
{
    AssertThis(0);
    TextBoxEditHost host; host.box = this;
    auto services = host.Services();
    return host.Check(mm_text_box_apply_selection(this, MM_BOX_TEXT_HEIGHT, static_cast<MMU32>(dypFont), &services)) > 0;
}

/******************************************************************************
    FSetStyleText
        Sets the font style for the current selection of the textbox

    Arguments:
        long grfont  --  The new font style

    Returns:  fTrue if it succeeds

************************************************************ PETED ***********/
bool TextBox::FSetStyleText(ulong grfont)
{
    AssertThis(0);
    TextBoxEditHost host; host.box = this;
    auto services = host.Services();
    return host.Check(mm_text_box_apply_selection(this, MM_BOX_TEXT_STYLE, grfont, &services)) > 0;
}

/******************************************************************************
    FSetOnnText
        Sets the font face for the current selection of the textbox

    Arguments:
        long onn  --  the new font face

    Returns:  fTrue if it succeeds

************************************************************ PETED ***********/
bool TextBox::FSetOnnText(long onn)
{
    AssertThis(0);
    TextBoxEditHost host; host.box = this;
    auto services = host.Services();
    return host.Check(mm_text_box_apply_selection(this, MM_BOX_TEXT_FONT, static_cast<MMU32>(onn), &services)) > 0;
}

/******************************************************************************
    FetchChpSel
        Gets the character formatting for the current selection of the active
        DocumentDisplayGraphicsObject for this TextBox.  Returns the formatting of the first character of
        the selection in the CHP, and sets the corresponding bit in *pgrfchp
        if that particular formatting holds for the entire selection.

    Arguments:
        PCHP pchp       --  the CHP to take the formatting info
        ulong *pgrfchp  --  bitfield that indicates which formatting attributes
            hold for the entire selection.
************************************************************ PETED ***********/
void TextBox::FetchChpSel(PCHP pchp, ulong *pgrfchp)
{
    AssertVarMem(pchp); AssertVarMem(pgrfchp);
    TextBoxEditHost host; host.box = this; host.characterOutput = pchp; host.maskOutput = pgrfchp;
    auto services = host.Services();
    host.Check(mm_text_box_fetch_selection(this, &services));
}

/****************************************************
 *
 * Decides if a text box needs to scroll right now.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  fTrue if yes, else fFalse.
 *
 ****************************************************/
bool TextBox::FNeedToScroll(void)
{
    AssertThis(0);
    TextBoxRuntimeHost host = {this};
    auto services = host.Services();
    return host.Check(mm_text_box_needs_scroll(&_data, &services)) > 0;
}

/****************************************************
 *
 * Tells if any text is selected or not.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
bool TextBox::FTextSelected(void)
{
    AssertThis(0);
    TextBoxRuntimeHost host = {this};
    auto services = host.Services();
    return host.Check(mm_text_box_text_selected(&_data, &services)) > 0;
}

/****************************************************
 *
 * Sets the starting frame number for a text box.
 *
 * Parameters:
 *	nfrm - The new starting frame number.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void TextBox::SetStartFrame(long nfrm)
{
    AssertThis(0);
    _data.first = nfrm;
}

/****************************************************
 *
 * Adds an undo object to the movie.
 *
 * Parameters:
 *	pundb - The undo object to do.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 ****************************************************/
bool TextBox::FAddUndo(PUndoBase pundb)
{
    AssertThis(0); AssertPo(Pscen(), 0);
    TextBoxEditHost host; host.box = this;
    auto services = host.Services();
    return host.Check(mm_text_box_add_edit_undo(this, pundb, &services)) > 0;
}

/****************************************************
 *
 * Clears the undo buffer.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void TextBox::ClearUndo()
{
    AssertThis(0);
    TextBoxEditHost host; host.box = this;
    auto services = host.Services();
    host.Check(mm_text_box_clear_edit_undo(this, &services));
}

/****************************************************
 *
 * Get the Itbox number for this tbox.
 *
 * Parameters:
 * 	None.
 *
 * Returns:
 *  Itbox.
 *
 ****************************************************/
long TextBox::Itbox(void)
{
    AssertThis(0);
    TextBoxEditHost host; host.box = this;
    auto services = host.Services();
    MMI32 index = -1;
    host.Check(mm_text_box_index(this, &index, &services));
    return index;
}

#ifdef DEBUG

/****************************************************
 * Mark memory used by the TextBox
 *
 * Parameters:
 * 	None.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void TextBox::MarkMem(void)
{
    AssertThis(0);
    TextBox_PAR::MarkMem();
}

/***************************************************************************
 *
 * Assert the validity of the TextBox.
 *
 * Parameters:
 *	grf - Bit field of options
 *
 * Returns:
 *  None.
 *
 **************************************************************************/
void TextBox::AssertValid(LegacyUlong grf)
{
    TextBox_PAR::AssertValid(fobjAllocated);
    if (PddgGet(0) != pvNil)
    {
        AssertPo(PddgGet(0), 0);
    }
}

#endif // DEBUG

//
//
//
// BEGIN UNDO STUFF
//
//
//

/****************************************************
 *
 * Public constructor for textbox undo objects.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  pvNil if failure, else a pointer to the movie undo.
 *
 ****************************************************/
PTextBoxUndoType TextBoxUndoType::PtuntNew()
{
    PTextBoxUndoType ptunt;
    ptunt = NewObj TextBoxUndoType();
    return (ptunt);
}

/****************************************************
 *
 * Destructor for text box undo objects
 *
 ****************************************************/
TextBoxUndoType::~TextBoxUndoType(void)
{
}

/****************************************************
 *
 * Does a command stored in an undo object.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 ****************************************************/
bool TextBoxUndoType::FDo(PDocumentBase pdocb)
{
    AssertThis(0); AssertPo(pdocb, 0);
    TextBoxUndoHost host; host.owner = this;
    auto services = host.Services();
    return host.Check(mm_text_box_undo_replay(&_undo, 0, &services)) > 0;
}

/****************************************************
 *
 * Undoes a command stored in an undo object.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 ****************************************************/
bool TextBoxUndoType::FUndo(PDocumentBase pdocb)
{
    AssertThis(0); AssertPo(pdocb, 0);
    TextBoxUndoHost host; host.owner = this;
    auto services = host.Services();
    return host.Check(mm_text_box_undo_replay(&_undo, 1, &services)) > 0;
}

#ifdef DEBUG
/****************************************************
 * Mark memory used by the TextBoxUndoType
 *
 * Parameters:
 * 	None.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void TextBoxUndoType::MarkMem(void)
{
    AssertThis(0);
    TextBoxUndoType_PAR::MarkMem();
}

/***************************************************************************
    Assert the validity of the TextBoxUndoType.
***************************************************************************/
void TextBoxUndoType::AssertValid(LegacyUlong grf)
{
    TextBoxUndoType_PAR::AssertValid(fobjAllocated);
}
#endif

/****************************************************
 *
 * Public constructor for textbox undo objects.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  pvNil if failure, else a pointer to the movie undo.
 *
 ****************************************************/
PTextBoxUndoSize TextBoxUndoSize::PtunsNew()
{
    PTextBoxUndoSize ptuns;
    ptuns = NewObj TextBoxUndoSize();
    return (ptuns);
}

/****************************************************
 *
 * Destructor for text box undo objects
 *
 ****************************************************/
TextBoxUndoSize::~TextBoxUndoSize(void)
{
}

/****************************************************
 *
 * Does a command stored in an undo object.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 ****************************************************/
bool TextBoxUndoSize::FDo(PDocumentBase pdocb)
{
    AssertThis(0); AssertPo(pdocb, 0);
    TextBoxUndoHost host; host.owner = this;
    auto services = host.Services();
    return host.Check(mm_text_box_undo_replay(&_undo, 0, &services)) > 0;
}

/****************************************************
 *
 * Undoes a command stored in an undo object.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 ****************************************************/
bool TextBoxUndoSize::FUndo(PDocumentBase pdocb)
{
    AssertThis(0); AssertPo(pdocb, 0);
    TextBoxUndoHost host; host.owner = this;
    auto services = host.Services();
    return host.Check(mm_text_box_undo_replay(&_undo, 1, &services)) > 0;
}

#ifdef DEBUG
/****************************************************
 * Mark memory used by the TextBoxUndoSize
 *
 * Parameters:
 * 	None.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void TextBoxUndoSize::MarkMem(void)
{
    AssertThis(0);
    TextBoxUndoSize_PAR::MarkMem();
}

/***************************************************************************
    Assert the validity of the TextBoxUndoSize.
***************************************************************************/
void TextBoxUndoSize::AssertValid(LegacyUlong grf)
{
    TextBoxUndoSize_PAR::AssertValid(fobjAllocated);
}
#endif

/****************************************************
 *
 * Public constructor for textbox undo objects.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  pvNil if failure, else a pointer to the movie undo.
 *
 ****************************************************/
PTextBoxUndoHide TextBoxUndoHide::PtunhNew()
{
    PTextBoxUndoHide ptunh;
    ptunh = NewObj TextBoxUndoHide();
    return (ptunh);
}

/****************************************************
 *
 * Destructor for text box undo objects
 *
 ****************************************************/
TextBoxUndoHide::~TextBoxUndoHide(void)
{
    AssertBaseThis(0);
}

/****************************************************
 *
 * Does a command stored in an undo object.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 ****************************************************/
bool TextBoxUndoHide::FDo(PDocumentBase pdocb)
{
    AssertThis(0); AssertPo(pdocb, 0);
    TextBoxUndoHost host; host.owner = this;
    auto services = host.Services();
    return host.Check(mm_text_box_undo_replay(&_undo, 0, &services)) > 0;
}

/****************************************************
 *
 * Undoes a command stored in an undo object.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 ****************************************************/
bool TextBoxUndoHide::FUndo(PDocumentBase pdocb)
{
    AssertThis(0); AssertPo(pdocb, 0);
    TextBoxUndoHost host; host.owner = this;
    auto services = host.Services();
    return host.Check(mm_text_box_undo_replay(&_undo, 1, &services)) > 0;
}

#ifdef DEBUG
/****************************************************
 * Mark memory used by the TextBoxUndoHide
 *
 * Parameters:
 * 	None.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void TextBoxUndoHide::MarkMem(void)
{
    AssertThis(0);
    TextBoxUndoHide_PAR::MarkMem();
}

/***************************************************************************
    Assert the validity of the TextBoxUndoHide.
***************************************************************************/
void TextBoxUndoHide::AssertValid(LegacyUlong grf)
{
    TextBoxUndoHide_PAR::AssertValid(fobjAllocated);
}
#endif

/****************************************************
 *
 * Public constructor for textbox undo objects which
 * are the result of the document changing.
 *
 * Parameters:
 *	pundb - the undo object to encapsulate.
 *
 * Returns:
 *  pvNil if failure, else a pointer to the movie undo.
 *
 ****************************************************/
PTextBoxUndoEdit TextBoxUndoEdit::PtundNew(PUndoBase pundb)
{
    AssertPo(pundb, 0);
    PTextBoxUndoEdit result = nullptr;
    TextBoxEditHost host; host.undoOutput = &result;
    auto services = host.Services();
    host.Check(mm_text_box_wrap_undo(pundb, &services));
    return result;
}

/****************************************************
 *
 * Destructor for text box undo objects
 *
 ****************************************************/
TextBoxUndoEdit::~TextBoxUndoEdit(void)
{
    AssertBaseThis(0);
    TextBoxUndoHost host; host.owner = this;
    auto services = host.Services();
    host.Check(mm_text_box_undo_dispose(&_undo, &services));
}

/****************************************************
 *
 * Does a command stored in an undo object.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 ****************************************************/
bool TextBoxUndoEdit::FDo(PDocumentBase pdocb)
{
    AssertThis(0); AssertPo(pdocb, 0);
    TextBoxUndoHost host; host.owner = this;
    auto services = host.Services();
    return host.Check(mm_text_box_undo_replay(&_undo, 0, &services)) > 0;
}

/****************************************************
 *
 * Undoes a command stored in an undo object.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 ****************************************************/
bool TextBoxUndoEdit::FUndo(PDocumentBase pdocb)
{
    AssertThis(0); AssertPo(pdocb, 0);
    TextBoxUndoHost host; host.owner = this;
    auto services = host.Services();
    return host.Check(mm_text_box_undo_replay(&_undo, 1, &services)) > 0;
}

#ifdef DEBUG
/****************************************************
 * Mark memory used by the TextBoxUndoEdit
 *
 * Parameters:
 * 	None.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void TextBoxUndoEdit::MarkMem(void)
{
    AssertThis(0);
    TextBoxUndoEdit_PAR::MarkMem();
    MarkMemObj(static_cast<PUndoBase>(_undo.edit));
}

/***************************************************************************
    Assert the validity of the TextBoxUndoEdit.
***************************************************************************/
void TextBoxUndoEdit::AssertValid(LegacyUlong grf)
{
    AssertBaseThis(0);
}
#endif

/****************************************************
 *
 * Public constructor for textbox undo objects which
 * are the result of background color changing.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  pvNil if failure, else a pointer to the movie undo.
 *
 ****************************************************/
PTextBoxUndoColor TextBoxUndoColor::PtuncNew(void)
{
    PTextBoxUndoColor ptunc;

    ptunc = NewObj TextBoxUndoColor();
    return (ptunc);
}

/****************************************************
 *
 * Destructor for text box undo objects
 *
 ****************************************************/
TextBoxUndoColor::~TextBoxUndoColor(void)
{
    AssertBaseThis(0);
}

/****************************************************
 *
 * Does a command stored in an undo object.
 *
 * Parameters:
 *	pdocb - The owning docb.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 ****************************************************/
bool TextBoxUndoColor::FDo(PDocumentBase pdocb)
{
    AssertThis(0); AssertPo(pdocb, 0);
    TextBoxUndoHost host; host.owner = this;
    auto services = host.Services();
    return host.Check(mm_text_box_undo_replay(&_undo, 0, &services)) > 0;
}

/****************************************************
 *
 * Undoes a command stored in an undo object.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 ****************************************************/
bool TextBoxUndoColor::FUndo(PDocumentBase pdocb)
{
    AssertThis(0); AssertPo(pdocb, 0);
    TextBoxUndoHost host; host.owner = this;
    auto services = host.Services();
    return host.Check(mm_text_box_undo_replay(&_undo, 1, &services)) > 0;
}

#ifdef DEBUG
/****************************************************
 * Mark memory used by the TextBoxUndoColor
 *
 * Parameters:
 * 	None.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void TextBoxUndoColor::MarkMem(void)
{
    AssertThis(0);
    TextBoxUndoColor_PAR::MarkMem();
}

/***************************************************************************
    Assert the validity of the TextBoxUndoColor.
***************************************************************************/
void TextBoxUndoColor::AssertValid(LegacyUlong grf)
{
    AssertBaseThis(0);
}
#endif

//
//
//
//
// BEGIN TextBoxClipboard
//
//
//
//

/***************************************************************************
 *
 * Destructor for text box clipboard documents
 *
 **************************************************************************/
TextBoxClipboard::~TextBoxClipboard(void)
{
    mm_text_box_clipboard_dispose(&_clipboard);
}

/***************************************************************************
 *
 * Destructor for text box clipboard documents
 *
 * Parameters:
 *	ptbox - The tbox to associate with the clipboard.
 *
 * Returns:
 *  Pointer to a clipboard document, or pvNil if failure.
 *
 **************************************************************************/
PTextBoxClipboard TextBoxClipboard::PtclpNew(PTBOX ptbox)
{
    AssertPo(ptbox, 0);
    PTextBoxClipboard result = nullptr;
    TextBoxEditHost host; host.clipboardOutput = &result;
    auto services = host.Services();
    host.Check(mm_text_box_clipboard_create(ptbox, &services));
    return result;
}

/***************************************************************************
 *
 * Pastes the text box associated with this clipboard object to the
 * current frame.
 *
 * Parameters:
 *	pscen - The scene to paste into.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 **************************************************************************/
bool TextBoxClipboard::FPaste(PScene pscen)
{
    AssertThis(0); AssertPo(pscen, 0);
    TextBoxEditHost host; host.scene = pscen;
    auto services = host.Services();
    return host.Check(mm_text_box_clipboard_paste(&_clipboard, &services)) > 0;
}

#ifdef DEBUG

/****************************************************
 * Assert the validity of the TextBoxClipboard.
 *
 * Parameters:
 * 	None.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void TextBoxClipboard::AssertValid(LegacyUlong)
{
    TextBoxClipboard_PAR::AssertValid(fobjAllocated);
    Assert(_clipboard.text.characters > 0, "Missing clipboard text");
}

#endif // DEBUG
