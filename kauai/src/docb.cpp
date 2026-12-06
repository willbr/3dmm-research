/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************
    Author: ShonK
    Project: Kauai
    Reviewed:
    Copyright (c) Microsoft Corporation

    Base document class and its supporting gobs.

***************************************************************************/
#include <exception>
#include <new>
#include "frame.h"
ASSERTNAME
#include "document_storage_host.h"
#include "document_undo_host.h"
#include "document_views_host.h"
#include "document_lifecycle_host.h"
#include "clipboard_view_host.h"

MMDocumentRegistry DocumentBase::_documents = {};

static MMPixelRect CorePaneRect(const RC &rect)
{
    return {rect.xpLeft, rect.ypTop, rect.xpRight, rect.ypBottom};
}

static RC NativePaneRect(const MMPixelRect &rect)
{
    return RC(rect.left, rect.top, rect.right, rect.bottom);
}

static long DragPaneOutline(PGraphicsObject object, const MMDocumentSplitDrag &drag)
{
    auto outline = NativePaneRect(drag.outline);
    const auto &limits = drag.limits;
    return object->ZpDragRc(&outline, limits.vertical != 0, limits.initial, limits.minimum, limits.limit,
                            limits.solid_minimum, limits.solid_limit);
}

BEGIN_CMD_MAP(DocumentDisplayGraphicsObject, GraphicsObject)
ON_CID_GEN(cidClose, &DocumentDisplayGraphicsObject::FCmdCloseDoc, pvNil)
ON_CID_GEN(cidSaveAndClose, &DocumentDisplayGraphicsObject::FCmdCloseDoc, pvNil)
ON_CID_GEN(cidSave, &DocumentDisplayGraphicsObject::FCmdSave, &DocumentDisplayGraphicsObject::FEnableDdgCmd)
ON_CID_GEN(cidSaveAs, &DocumentDisplayGraphicsObject::FCmdSave, pvNil)
ON_CID_GEN(cidSaveCopy, &DocumentDisplayGraphicsObject::FCmdSave, pvNil)
ON_CID_GEN(cidCut, &DocumentDisplayGraphicsObject::FCmdClip, &DocumentDisplayGraphicsObject::FEnableDdgCmd)
ON_CID_GEN(cidCopy, &DocumentDisplayGraphicsObject::FCmdClip, &DocumentDisplayGraphicsObject::FEnableDdgCmd)
ON_CID_GEN(cidPaste, &DocumentDisplayGraphicsObject::FCmdClip, &DocumentDisplayGraphicsObject::FEnableDdgCmd)
ON_CID_GEN(cidPasteSpecial, &DocumentDisplayGraphicsObject::FCmdClip, &DocumentDisplayGraphicsObject::FEnableDdgCmd)
ON_CID_GEN(cidClear, &DocumentDisplayGraphicsObject::FCmdClip, &DocumentDisplayGraphicsObject::FEnableDdgCmd)
ON_CID_GEN(cidUndo, &DocumentDisplayGraphicsObject::FCmdUndo, &DocumentDisplayGraphicsObject::FEnableDdgCmd)
ON_CID_GEN(cidRedo, &DocumentDisplayGraphicsObject::FCmdUndo, &DocumentDisplayGraphicsObject::FEnableDdgCmd)
END_CMD_MAP_NIL()

RTCLASS(DocumentBase)
RTCLASS(DocumentTreeEnumerator)
RTCLASS(DocumentDisplayGraphicsObject)
RTCLASS(DocumentMDIWindow)
RTCLASS(DocumentMainWindow)
RTCLASS(DocumentScrollGraphicsObject)
RTCLASS(DocumentScrollWindowSplitter)
RTCLASS(DocumentScrollSplitMover)
RTCLASS(UndoBase)

/***************************************************************************
    Constructor for DocumentBase
***************************************************************************/
DocumentBase::DocumentBase(PDocumentBase pdocb, ulong grfdoc) : CommandHandler(khidDoc)
{
    AssertNilOrPo(pdocb, 0);
    mm_document_register(&_documents, &_document, this, pdocb ? &pdocb->_document : nullptr, (grfdoc & fdocSibling) != 0);

    const auto undoAllocator = Group::CollectionAllocator();
    int undoTrash = 0;
#ifdef DEBUG
    undoTrash = 1;
#endif
    AssertDo(mm_document_undo_init(&_undoList, &undoAllocator, undoTrash), "invalid undo storage");
    AssertDo(mm_document_views_init(&_viewList, &undoAllocator, undoTrash), "invalid view storage");
    AssertThis(fobjAssertFull);
}

/***************************************************************************
    First calls Release on all direct child docb's of this DocumentBase.
    Finally calls delete on itself.
***************************************************************************/
void DocumentBase::Release(void)
{
    AssertThis(fobjAssertFull);
    LifecycleHost host;
    auto services = host.Services();
    mm_document_release(&_document, &services);
    host.Rethrow();
}

/***************************************************************************
    Close all DDGs on this DocumentBase.
***************************************************************************/
void DocumentBase::CloseAllDdg(void)
{
    LifecycleHost host;
    auto services = host.Services();
    mm_document_close_views(&_document, &services);
    host.Rethrow();
}

/***************************************************************************
    Destructor for the document class.
***************************************************************************/
DocumentBase::~DocumentBase(void)
{
    AssertThis(fobjAssertFull);
    Assert(_document.freeing, "Release not called first!");
    Assert(_document.child == nullptr, "docb still has children");
    Assert(_viewList.count == 0, "doc is still being displayed by a window");
    LifecycleHost host;
    auto services = host.Services();
    mm_document_finish(&_documents, &_document, &services);
    host.Rethrow();
}

/***************************************************************************
    Static method: calls FQueryClose on all open docs.
***************************************************************************/
bool DocumentBase::FQueryCloseAll(ulong grfdoc)
{
    LifecycleHost host;
    auto services = host.Services();
    int result = mm_document_query_all(&_documents, grfdoc, &services);
    host.Rethrow();
    return result > 0;
}

/***************************************************************************
    If the document is dirty, ask the user if they want to save changes
    (and save if they do).  Return false if the user cancels the operation.
    Don't allow cancel if fdocForceClose is set.  Don't ask about saving
    (assume yes) if fdocAssumeYes is set.  Doesn't assume doc is fni
    based (calls FSave() to perform the save).
***************************************************************************/
bool DocumentBase::FQueryClose(ulong grfdoc)
{
    LifecycleHost host;
    auto services = host.Services();
    int result = mm_document_query_close(&_document, grfdoc, &services);
    host.Rethrow();
    return result > 0;
}

/***************************************************************************
    Ask the user if they want to save the document before closing it.
***************************************************************************/
tribool DocumentBase::_TQuerySave(bool fForce)
{
    AssertThis(0);

    return vpappb->TQuerySaveDoc(this, fForce) ? tYes : tNo;
}

/***************************************************************************
    If the document is dirty, and this is the only DocumentMDIWindow displaying the doc,
    ask the user if they want to save changes (and save if they do).
    Return false if the user cancels the operation or the save fails.
***************************************************************************/
bool DocumentBase::FQueryCloseDmd(PDocumentMDIWindow pdmd)
{
    LifecycleHost host;
    auto services = host.Services();
    int result = mm_document_query_window(&_document, pdmd, &services);
    host.Rethrow();
    return result > 0;
}

/***************************************************************************
    Return whether this is an internal document.
***************************************************************************/
bool DocumentBase::FInternal(void)
{
    AssertThis(0);
    LifecycleHost host;
    auto services = host.Services();
    int result = mm_document_internal(&_document, &services);
    host.Rethrow();
    return result > 0;
}

/***************************************************************************
    Change this document's internal status.
***************************************************************************/
void DocumentBase::SetInternal(bool fInternal)
{
    AssertThis(0);
    _document.internal = FPure(fInternal);
}

/***************************************************************************
    Static method to return the DOC open on this fni (if there is one).
***************************************************************************/
PDocumentBase DocumentBase::PdocbFromFni(Filename *pfni)
{
    AssertPo(pfni, 0);
    LifecycleHost host;
    host.lookup = pfni;
    auto services = host.Services();
    MMDocumentNode *found;
    mm_document_find(&_documents, &found, &services);
    host.Rethrow();
    return _DocumentOwner(found);
}

/***************************************************************************
    Get the current Filename for the doc.  Return false if the doc is not
    currently based on an Filename (it's a new doc or an internal one).
***************************************************************************/
bool DocumentBase::FGetFni(Filename *pfni)
{
    return fFalse;
}

/***************************************************************************
    High level save.
***************************************************************************/
bool DocumentBase::FSave(long cid)
{
    LifecycleHost host;
    auto services = host.Services();
    int kind = cid == cidSave ? MM_DOC_SAVE : cid == cidSaveAs ? MM_DOC_SAVE_AS : cid == cidSaveCopy ? MM_DOC_SAVE_COPY : -1;
    int result = mm_document_save(&_document, kind, &services);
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
bool DocumentBase::FSaveToFni(Filename *pfni, bool fSetFni)
{
    return fFalse;
}

/***************************************************************************
    Ask the user what file they want to save to.  On Mac, assumes saving
    to a text file.
***************************************************************************/
bool DocumentBase::FGetFniSave(Filename *pfni)
{
    return FGetFniSaveMacro(pfni, 'TEXT',
                            "\x9"
                            "Save As: ",
                            "", PszLit("All files\0*.*\0"), (GraphicsObject::PgobScreen() ? GraphicsObject::PgobScreen()->Hwnd() : hNil));
}

/***************************************************************************
    Add the DocumentDisplayGraphicsObject to the list of DDGs displaying this document
***************************************************************************/
bool DocumentBase::FAddDdg(PDocumentDisplayGraphicsObject pddg)
{
    AssertThis(fobjAssertFull);
    AssertPo(pddg, 0);
    ViewHost host(this, true);
    auto services = host.Services();
    int result = mm_document_views_add(&_viewList, pddg, &services);
    host.Rethrow();
    return result > 0;
}

/***************************************************************************
    Find the position of the pddg in the DocumentBase's list.
***************************************************************************/
bool DocumentBase::_FFindDdg(PDocumentDisplayGraphicsObject pddg, long *pipddg)
{
    AssertThis(0);
    AssertVarMem(pipddg);
    MMI32 at;
    int result = mm_document_views_find(&_viewList, pddg, &at);
    if (result) *pipddg = at;
    else TrashVar(pipddg);
    return result != 0;
}

/***************************************************************************
    Remove the pddg from the list of DDGs for this doc.
***************************************************************************/
void DocumentBase::RemoveDdg(PDocumentDisplayGraphicsObject pddg)
{
    AssertThis(fobjAssertFull);
    ViewHost host(this);
    auto services = host.Services();
    mm_document_views_remove(&_viewList, pddg, &services);
}

/***************************************************************************
    Make this DocumentDisplayGraphicsObject the first one in the DocumentBase's list.
***************************************************************************/
void DocumentBase::MakeFirstDdg(PDocumentDisplayGraphicsObject pddg)
{
    AssertThis(0);
    ViewHost host(this);
    host.view = pddg;
    auto services = host.Services();
    mm_document_views_first(&_viewList, pddg, &services);
}

/***************************************************************************
    Return the iddg'th DocumentDisplayGraphicsObject displaying this doc.  If iddg is too big,
    return pvNil.
***************************************************************************/
PDocumentDisplayGraphicsObject DocumentBase::PddgGet(long iddg)
{
    AssertThis(0);
    AssertIn(iddg, 0, klwMax);
    auto view = static_cast<PDocumentDisplayGraphicsObject>(mm_document_views_get(&_viewList, iddg));
    AssertNilOrPo(view, 0);
    return view;
}

/***************************************************************************
    If there is an active DocumentDisplayGraphicsObject for this doc, return it.
***************************************************************************/
PDocumentDisplayGraphicsObject DocumentBase::PddgActive(void)
{
    AssertThis(0);
    ViewHost host(this);
    auto services = host.Services();
    void *view;
    mm_document_view_active(&_document, &view, &services);
    host.Rethrow();
    return static_cast<PDocumentDisplayGraphicsObject>(view);
}

/***************************************************************************
    Create a new mdi window for this document.
***************************************************************************/
PDocumentMDIWindow DocumentBase::PdmdNew(void)
{
    AssertThis(fobjAssertFull);
    return DocumentMDIWindow::PdmdNew(this);
}

/***************************************************************************
    If this DocumentBase has a DocumentMDIWindow, make it the activate hwnd.
***************************************************************************/
void DocumentBase::ActivateDmd(void)
{
    AssertThis(fobjAssertFull);
    ViewHost host(this);
    auto services = host.Services();
    mm_document_view_activate(&_document, &services);
    host.Rethrow();
}

/***************************************************************************
    Create a DocumentMainWindow for the document.
***************************************************************************/
PDocumentMainWindow DocumentBase::PdmwNew(PGraphicsObjectBlock pgcb)
{
    AssertThis(fobjAssertFull);
    return DocumentMainWindow::PdmwNew(this, pgcb);
}

/***************************************************************************
    Create a new DocumentScrollGraphicsObject for the doc in the given DocumentMainWindow.
***************************************************************************/
PDocumentScrollGraphicsObject DocumentBase::PdsgNew(PDocumentMainWindow pdmw, PDocumentScrollGraphicsObject pdsgSplit, ulong grfdsg, long rel)
{
    AssertThis(fobjAssertFull);
    return DocumentScrollGraphicsObject::PdsgNew(pdmw, pdsgSplit, grfdsg, rel);
}

/***************************************************************************
    Create a new DocumentDisplayGraphicsObject for the doc in the given DocumentScrollGraphicsObject.
***************************************************************************/
PDocumentDisplayGraphicsObject DocumentBase::PddgNew(PGraphicsObjectBlock pgcb)
{
    AssertThis(fobjAssertFull);
    return DocumentDisplayGraphicsObject::PddgNew(this, pgcb);
}

/***************************************************************************
    Get the name of a default (untitled) document.
***************************************************************************/
void DocumentBase::GetName(PString pstn)
{
    AssertThis(0);
    AssertPo(pstn, 0);
    ViewHost host(this);
    host.output = pstn;
    auto services = host.Services();
    mm_document_name(&_documents, &_document, &services);
    host.Rethrow();
}

/***************************************************************************
    Makes sure all windows displaying this document have the correct title.
***************************************************************************/
void DocumentBase::UpdateName(void)
{
    ViewHost host(this);
    auto services = host.Services();
    mm_document_titles(&_document, &services);
    host.Rethrow();
}

long DocumentBase::_UntitledNumber()
{
    return mm_document_untitled(&_documents, &_document);
}

bool DocumentBase::_FInitUndo()
{
    UndoHost host(this);
    auto services = host.Services();
    int result = mm_document_undo_prepare(&_undoList, &services);
    host.Rethrow();
    return result > 0;
}
PUndoBase DocumentBase::_PundbGet(long index)
{
    AssertIn(index, 0, _undoList.count);
    return static_cast<PUndoBase>(mm_document_undo_get(&_undoList, index));
}

/***************************************************************************
    Does a single Undo off the undo list.
***************************************************************************/
bool DocumentBase::FUndo()
{
    AssertThis(fobjAssertFull);
    UndoHost host(this);
    auto services = host.Services();
    int result = mm_document_undo_replay(&_undoList, 0, &services);
    host.Rethrow();
    return result > 0;
}

/***************************************************************************
    Redoes a single undo off the undo list.
***************************************************************************/
bool DocumentBase::FRedo()
{
    AssertThis(fobjAssertFull);
    UndoHost host(this);
    auto services = host.Services();
    int result = mm_document_undo_replay(&_undoList, 1, &services);
    host.Rethrow();
    return result > 0;
}

/***************************************************************************
    Adds a single undo to the undo list, removing any Redo items.  Increments
    the ref count on the pundb if we keep a reference to it.  Assumes
    the action has already been done.
***************************************************************************/
bool DocumentBase::FAddUndo(PUndoBase pundb)
{
    AssertThis(fobjAssertFull);
    UndoHost host(this);
    auto services = host.Services();
    int result = mm_document_undo_add(&_undoList, pundb, &services);
    host.Rethrow();
    return result > 0;
}

/***************************************************************************
    Delete all undo and redo records.
***************************************************************************/
void DocumentBase::ClearUndo(void)
{
    UndoHost host(this);
    auto services = host.Services();
    mm_document_undo_clear(&_undoList, &services);
    host.Rethrow();
}

/***************************************************************************
    Delete all redo records.
***************************************************************************/
void DocumentBase::ClearRedo(void)
{
    UndoHost host(this);
    auto services = host.Services();
    mm_document_undo_clear_redo(&_undoList, &services);
    host.Rethrow();
}

/***************************************************************************
    Set the maximum allowable number of undoable operations.
***************************************************************************/
void DocumentBase::SetCundbMax(long cundbMax)
{
    AssertThis(fobjAssertFull);
    AssertIn(cundbMax, 0, kcbMax);
    UndoHost host(this);
    auto services = host.Services();
    mm_document_undo_limit(&_undoList, cundbMax, &services);
    host.Rethrow();
}

/***************************************************************************
    Return the maximum number of undoable operations for this doc
***************************************************************************/
long DocumentBase::CundbMax(void)
{
    AssertThis(0);
    return _undoList.maximum;
}

/***************************************************************************
    Return the number of operations that can currently be undone.
***************************************************************************/
long DocumentBase::CundbUndo(void)
{
    AssertThis(0);
    return _undoList.done;
}

/***************************************************************************
    Return the number of operations that can currently be redone.
***************************************************************************/
long DocumentBase::CundbRedo(void)
{
    return mm_document_undo_redo_count(&_undoList);
}

/***************************************************************************
    Export this docb as the external clipboard.
***************************************************************************/
void DocumentBase::ExportFormats(PClipboardObject pclip)
{
    AssertThis(0);
    AssertPo(pclip, 0);
}

/***************************************************************************
    See if this document can be coerced to the given format.
***************************************************************************/
bool DocumentBase::FGetFormat(long cls, PDocumentBase *ppdocb)
{
    AssertThis(0);
    AssertNilOrVarMem(ppdocb);

    if (pvNil != ppdocb)
        *ppdocb = pvNil;
    return fFalse;
}

#ifdef DEBUG
/***************************************************************************
    Assert validity of a DocumentBase
***************************************************************************/
void DocumentBase::AssertValid(LegacyUlong grfdocb)
{
    long ipddg;
    PDocumentDisplayGraphicsObject pddg;
    long ipundb;
    PUndoBase pundb;

    DocumentBase_PAR::AssertValid(grfdocb & fobjAssertFull);

    if (!(grfdocb & fobjAssertFull))
        return;

    if (_viewList.ready)
    {
        Assert(_viewList.count * sizeof(void *) <= _viewList.storage.buffers[0].capacity, "view storage too small");
        for (const auto &buffer : _viewList.storage.buffers)
        {
            Assert((buffer.capacity == 0) == (buffer.data == nullptr), "view storage size/pointer mismatch");
            if (buffer.data) AssertPvAlloced(buffer.data, buffer.capacity);
        }
        for (ipddg = _viewList.count; ipddg-- != 0;)
        {
            pddg = static_cast<PDocumentDisplayGraphicsObject>(mm_document_views_get(&_viewList, ipddg));
            AssertBasePo(pddg, 0);
        }
    }

    if (_undoList.ready)
    {
        Assert(_undoList.count * sizeof(void *) <= _undoList.storage.buffers[0].capacity, "undo storage too small");
        for (const auto &buffer : _undoList.storage.buffers)
        {
            Assert((buffer.capacity == 0) == (buffer.data == nullptr), "undo storage size/pointer mismatch");
            if (buffer.data) AssertPvAlloced(buffer.data, buffer.capacity);
        }
        AssertIn(_undoList.done, 0, _undoList.count + 1);
        AssertIn(_undoList.count, 0, _undoList.maximum + 1);
        for (ipundb = _undoList.count; ipundb-- != 0;)
        {
            pundb = _PundbGet(ipundb);
            AssertPo(pundb, 0);
        }
    }
    else
    {
        Assert(_undoList.done == 0, 0);
        AssertIn(_undoList.maximum, 0, kcbMax);
    }
}

/***************************************************************************
    Mark the memory used by the DocumentBase
***************************************************************************/
void DocumentBase::MarkMem(void)
{
    long ipundb;
    PUndoBase pundb;

    AssertThis(fobjAssertFull);
    DocumentBase_PAR::MarkMem();
    MarkPv(_viewList.storage.buffers[0].data);
    MarkPv(_viewList.storage.buffers[1].data);
    if (_undoList.ready)
    {
        MarkPv(_undoList.storage.buffers[0].data);
        MarkPv(_undoList.storage.buffers[1].data);

        for (ipundb = _undoList.count; ipundb-- != 0;)
        {
            pundb = _PundbGet(ipundb);
            MarkMemObj(pundb);
        }
    }
}
#endif // DEBUG

/***************************************************************************
    Constructor for a document tree enumerator.
***************************************************************************/
DocumentTreeEnumerator::DocumentTreeEnumerator(void)
{
    mm_document_tree_init(&_tree, nullptr);
}

/***************************************************************************
    Initialize a document tree enumerator.
***************************************************************************/
void DocumentTreeEnumerator::Init(PDocumentBase pdocb)
{
    mm_document_tree_init(&_tree, pdocb ? &pdocb->_document : nullptr);
}

/***************************************************************************
    Goes to the next node in the sub tree being enumerated.  Returns false
    iff the enumeration is done.
***************************************************************************/
bool DocumentTreeEnumerator::FNextDoc(PDocumentBase *ppdocb, ulong *pgrfdteOut, ulong grfdte)
{
    MMDocumentNode *node;
    MMU32 flags;
    int result = mm_document_tree_next(&_tree, &node, &flags, grfdte);
    *pgrfdteOut = flags;
    if (result)
        *ppdocb = DocumentBase::_DocumentOwner(node);
    return result != 0;
}

/***************************************************************************
    Static method to create a new DocumentDisplayGraphicsObject.
***************************************************************************/
PDocumentDisplayGraphicsObject DocumentDisplayGraphicsObject::PddgNew(PDocumentBase pdocb, PGraphicsObjectBlock pgcb)
{
    auto view = _PddgFinishCreate(NewObj DocumentDisplayGraphicsObject(pdocb, pgcb));
    if (view)
    {
        AssertPo(view, 0);
    }
    return view;
}

/***************************************************************************
    Constructor for a DocumentDisplayGraphicsObject.  AddRef's the DocumentBase.
***************************************************************************/
DocumentDisplayGraphicsObject::DocumentDisplayGraphicsObject(PDocumentBase pdocb, PGraphicsObjectBlock pgcb) : GraphicsObject(pgcb)
{
    AssertBasePo(pdocb, 0);
    pdocb->AddRef();
    _pdocb = pdocb;
    _scrollPosition = {};
    AssertThis(fobjAssertFull);
}

struct DocumentDisplayGraphicsObject::LifecycleHost : DocumentStorageHost
{
    PrepareView prepare;
    void *context;

    explicit LifecycleHost(PrepareView prepare = nullptr, void *context = nullptr)
        : DocumentStorageHost(nullptr), prepare(prepare), context(context) {}

    MMDocumentDisplayServices Services() { return {this, Call, prepare ? Prepare : nullptr}; }

    static int Prepare(void *context, void *view)
    {
        auto &host = *static_cast<LifecycleHost *>(context);
        return host.Guard([&] {
            host.prepare(static_cast<PDocumentDisplayGraphicsObject>(static_cast<PGraphicsObject>(view)), host.context);
            return 1;
        });
    }

    static int Call(void *context, MMDocumentDisplayOperation operation, MMDocumentDisplayRequest *request)
    {
        auto &q = *request;
        auto object = static_cast<PGraphicsObject>(q.view);
        return static_cast<LifecycleHost *>(context)->Guard([&] {
            switch (operation)
            {
            case MM_DISPLAY_SET_CREATING:
                static_cast<PDocumentDisplayGraphicsObject>(object)->_fCreating = q.active != 0;
                break;
            case MM_DISPLAY_REGISTER_VIEW:
            {
                auto view = static_cast<PDocumentDisplayGraphicsObject>(object);
                return int(view->_pdocb->FAddDdg(view));
            }
            case MM_DISPLAY_FIND_ACTIVE:
                q.related = static_cast<PGraphicsObject>(static_cast<PDocumentDisplayGraphicsObject>(object)->_pdocb->PddgActive());
                break;
            case MM_DISPLAY_FIND_MDI:
                q.related = static_cast<PGraphicsObject>(static_cast<PDocumentDisplayGraphicsObject>(object)->Pdmd());
                break;
            case MM_DISPLAY_READ_PARENT:
                q.related = object->PgobPar();
                break;
            case MM_DISPLAY_RAISE:
                object->BringToFront();
                break;
            case MM_DISPLAY_MAKE_FIRST:
            {
                auto view = static_cast<PDocumentDisplayGraphicsObject>(object);
                view->_pdocb->MakeFirstDdg(view);
                break;
            }
            case MM_DISPLAY_APPLY_ACTIVE:
                static_cast<PDocumentDisplayGraphicsObject>(object)->_Activate(q.active != 0);
                break;
            case MM_DISPLAY_STORE_ACTIVE:
                static_cast<PDocumentDisplayGraphicsObject>(object)->_fActive = q.active != 0;
                break;
            case MM_DISPLAY_REMOVE_HANDLER:
                vpcex->RemoveCmh(object, 0);
                break;
            case MM_DISPLAY_ADD_HANDLER:
                return int(vpcex->FAddCmh(object, 0));
            case MM_DISPLAY_INIT_VIEW:
                return int(static_cast<PDocumentDisplayGraphicsObject>(object)->_FInit());
            case MM_DISPLAY_ACTIVATE_VIEW:
                static_cast<PDocumentDisplayGraphicsObject>(object)->Activate(q.active != 0);
                break;
            case MM_DISPLAY_RELEASE_VIEW:
                object->Release();
                break;
            case MM_DISPLAY_UNLINK_VIEW:
            {
                auto view = static_cast<PDocumentDisplayGraphicsObject>(object);
                view->_pdocb->RemoveDdg(view);
                break;
            }
            case MM_DISPLAY_READ_ACTIVE:
                q.active = static_cast<PDocumentDisplayGraphicsObject>(object)->_fActive;
                break;
            case MM_DISPLAY_ACTIVATE_NEXT:
            {
                auto window = static_cast<PDocumentMDIWindow>(static_cast<PGraphicsObject>(q.related));
                window->ActivateNext(static_cast<PDocumentDisplayGraphicsObject>(object));
                break;
            }
            case MM_DISPLAY_RELEASE_DOCUMENT:
                static_cast<PDocumentDisplayGraphicsObject>(object)->_pdocb->Release();
                break;
            case MM_DISPLAY_IS_VIEW:
                return int(object->FIs(kclsDocumentDisplayGraphicsObject));
            }
            return 1;
        });
    }
};

PDocumentDisplayGraphicsObject DocumentDisplayGraphicsObject::_PddgFinishCreate(PDocumentDisplayGraphicsObject view,
                                                                                PrepareView prepare, void *context)
{
    LifecycleHost host(prepare, context);
    const auto services = host.Services();
    const auto result = mm_document_display_create(static_cast<PGraphicsObject>(view), &services);
    host.Rethrow();
    return result > 0 ? view : nullptr;
}

/***************************************************************************
    Destructor for DocumentDisplayGraphicsObject - remove itself from the DocumentBase's list.  Releases
    the DocumentBase.
***************************************************************************/
DocumentDisplayGraphicsObject::~DocumentDisplayGraphicsObject(void)
{
    AssertBasePo(_pdocb, 0);
    LifecycleHost host;
    const auto services = host.Services();
    mm_document_display_destroy(static_cast<PGraphicsObject>(this), &services);
    host.Rethrow();
}

/***************************************************************************
    Initialize the DocumentDisplayGraphicsObject - including setting its position.
***************************************************************************/
bool DocumentDisplayGraphicsObject::_FInit(void)
{
    LifecycleHost host;
    const auto services = host.Services();
    const auto result = mm_document_display_register(static_cast<PGraphicsObject>(this), &services);
    host.Rethrow();
    return result > 0;
}

/***************************************************************************
    If this DocumentDisplayGraphicsObject is contained in a DocumentMDIWindow, return the DocumentMDIWindow.  Otherwise, return
    pvNil.
***************************************************************************/
PDocumentMDIWindow DocumentDisplayGraphicsObject::Pdmd(void)
{
    return (PDocumentMDIWindow)GraphicsObject::PgobParFromCls(kclsDocumentMDIWindow);
}

/***************************************************************************
    Make this the active DocumentDisplayGraphicsObject for the docb or deactivate it according to
    fActive.
***************************************************************************/
void DocumentDisplayGraphicsObject::Activate(bool fActive)
{
    AssertThis(fobjAssertFull);
    LifecycleHost host;
    const auto services = host.Services();
    const auto result = mm_document_display_activate(static_cast<PGraphicsObject>(this), _fActive, fActive, &services);
    host.Rethrow();
    if (result > 0)
    {
        AssertThis(fobjAssertFull);
    }
}

/***************************************************************************
    Default for a DocumentDisplayGraphicsObject - add/remove itself to the command handler list.
***************************************************************************/
void DocumentDisplayGraphicsObject::_Activate(bool fActive)
{
    LifecycleHost host;
    const auto services = host.Services();
    mm_document_display_handlers(static_cast<PGraphicsObject>(this), fActive, &services);
    host.Rethrow();
}

static int DocumentEditCommand(long command)
{
    switch (command)
    {
    case cidSave: return MM_DOC_COMMAND_SAVE;
    case cidCut: return MM_DOC_COMMAND_CUT;
    case cidCopy: return MM_DOC_COMMAND_COPY;
    case cidClear: return MM_DOC_COMMAND_CLEAR;
    case cidPaste: return MM_DOC_COMMAND_PASTE;
    case cidPasteSpecial: return MM_DOC_COMMAND_PASTE_SPECIAL;
    case cidUndo: return MM_DOC_COMMAND_UNDO;
    case cidRedo: return MM_DOC_COMMAND_REDO;
    default: return MM_DOC_COMMAND_UNKNOWN;
    }
}

struct DocumentDisplayGraphicsObject::EditCommandHost : ClipboardViewHost
{
    PDocumentDisplayGraphicsObject view;
    PCommand command;

    EditCommandHost(PDocumentDisplayGraphicsObject view, PCommand command) : view(view), command(command) {}

    static EditCommandHost &Get(void *context) { return *static_cast<EditCommandHost *>(context); }

    MMDocumentEditServices Services()
    {
        MMDocumentEditServices s = {};
        s.context = this;
        s.dirty = [](void *p) {
            auto &host = Get(p);
            return host.Guard([&] { return host.view->_pdocb->FDirty(); });
        };
        s.has_history = [](void *p, int redo) {
            auto &host = Get(p);
            return host.Guard([&] {
                auto document = host.view->_pdocb;
                return (redo ? document->CundbRedo() : document->CundbUndo()) > 0;
            });
        };
        s.copy = [](void *p, void **owned) {
            auto &host = Get(p);
            return host.Guard([&] {
                PDocumentBase document = nullptr;
                bool result = host.view->_FCopySel(owned ? &document : nullptr);
                if (owned && result)
                    *owned = document;
                return result;
            });
        };
        s.clipboard_empty = [](void *p) {
            return Get(p).Guard([] { return vpclip->FDocIsClip(pvNil); });
        };
        s.clipboard_is_self = [](void *p) {
            auto &host = Get(p);
            return host.Guard([&] { return vpclip->FDocIsClip(host.view->_pdocb); });
        };
        s.publish = [](void *p, void *document) {
            return Get(p).Guard([&] { vpclip->Set(static_cast<PDocumentBase>(document)); return 1; });
        };
        s.release = [](void *p, void *document) {
            return Get(p).Guard([&] {
                if (document)
                    static_cast<PDocumentBase>(document)->Release();
                return 1;
            });
        };
        s.clear = [](void *p) {
            auto &host = Get(p);
            return host.Guard([&] { host.view->_ClearSel(); return 1; });
        };
        s.paste = [](void *p, int apply, int command) {
            auto &host = Get(p);
            return host.Guard([&] {
                return host.view->_FPaste(vpclip, apply != 0,
                                          command == MM_DOC_COMMAND_PASTE_SPECIAL ? cidPasteSpecial : cidPaste);
            });
        };
        s.unknown = [](void *p) { BugVar("unhandled cid in FEnableDdgCmd", &Get(p).command->cid); };
        return s;
    }
};

bool DocumentDisplayGraphicsObject::FEnableDdgCmd(PCommand pcmd, ulong *pgrfeds)
{
    AssertThis(0);
    EditCommandHost host(this, pcmd);
    const auto services = host.Services();
    const int enabled = host.Check(mm_document_edit_enabled(DocumentEditCommand(pcmd->cid), &services));
    *pgrfeds = enabled ? fedsEnable : fedsDisable;
    return fTrue;
}

bool DocumentDisplayGraphicsObject::FCmdClip(PCommand pcmd)
{
    AssertThis(fobjAssertFull);
    AssertVarMem(pcmd);
    EditCommandHost host(this, pcmd);
    const auto services = host.Services();
    return host.Check(mm_document_edit_clipboard(DocumentEditCommand(pcmd->cid), &services)) > 0;
}

/***************************************************************************
    Default for copying a selection.  Just returns false so the Cut, Copy
    and Clear edit menu items are disabled.
***************************************************************************/
bool DocumentDisplayGraphicsObject::_FCopySel(PDocumentBase *ppdocb)
{
    return fFalse;
}

/***************************************************************************
    Default for clearing (deleting) a selection.
***************************************************************************/
void DocumentDisplayGraphicsObject::_ClearSel(void)
{
}

/***************************************************************************
    Default for pasting over a selection.  Just returns false so the Paste
    edit menu item is disabled.
***************************************************************************/
bool DocumentDisplayGraphicsObject::_FPaste(PClipboardObject pclip, bool fDoIt, long cid)
{
    return fFalse;
}

/***************************************************************************
    Handle a close command.
***************************************************************************/
bool DocumentDisplayGraphicsObject::FCmdCloseDoc(PCommand pcmd)
{
    if (_pdocb->FQueryClose(pcmd->cid == cidSaveAndClose ? fdocAssumeYes : fdocNil))
        _pdocb->CloseAllDdg();
    return fTrue;
}

/***************************************************************************
    Handle a save, save as or save a copy command.
***************************************************************************/
bool DocumentDisplayGraphicsObject::FCmdSave(PCommand pcmd)
{
    _pdocb->FSave(pcmd->cid);
    return fTrue;
}

/***************************************************************************
    Handle a save, save as or save a copy command.
***************************************************************************/
bool DocumentDisplayGraphicsObject::FCmdUndo(PCommand pcmd)
{
    if (pcmd->cid == cidUndo)
        _pdocb->FUndo();
    else
        _pdocb->FRedo();
    return fTrue;
}

/***************************************************************************
    Default for a DocumentDisplayGraphicsObject - for frame testing only.
***************************************************************************/
void DocumentDisplayGraphicsObject::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    AssertThis(0);
    pgnv->FillRc(prcClip, _fActive ? kacrBlue : kacrMagenta);
}

/***************************************************************************
    Activate the selection.  Default activates the DocumentDisplayGraphicsObject.
***************************************************************************/
bool DocumentDisplayGraphicsObject::FCmdActivateSel(PCommand pcmd)
{
    Activate(fTrue);
    return fTrue;
}

static_assert(cidDoScroll == MM_DOC_SCROLL_STEP && cidEndScroll == MM_DOC_SCROLL_END &&
              khidVScroll == MM_DOC_SCROLL_VERTICAL_CONTROL, "document scroll command IDs");

struct DocumentDisplayGraphicsObject::ScrollHost : DocumentStorageHost
{
    PDocumentDisplayGraphicsObject view;
    PGraphicsObject pane;

    explicit ScrollHost(PDocumentDisplayGraphicsObject view, PGraphicsObject pane = nullptr)
        : DocumentStorageHost(nullptr), view(view), pane(pane)
    {
    }

    static int Apply(void *context, MMI32 horizontal, MMI32 vertical, MMI32 x, MMI32 y)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] {
            host.view->_Scroll(horizontal, vertical, x, y);
            return 1;
        });
    }

    static int Find(void *context, int axis, void **bar)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] {
            *bar = host.pane->PgobFromHid(axis == MM_DOC_SCROLL_VERTICAL ? khidVScroll : khidHScroll);
            return *bar ? 1 : 0;
        });
    }

    static int Maximum(void *context, int axis, MMI32 *maximum)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        return host.Guard([&] {
            *maximum = host.view->_ScvMax(axis == MM_DOC_SCROLL_VERTICAL);
            return 1;
        });
    }

    static int Update(void *context, void *bar, MMI32 value, MMI32 minimum, MMI32 maximum)
    {
        return static_cast<ScrollHost *>(context)->Guard([&] {
            static_cast<PScrollBar>(bar)->SetValMinMax(value, minimum, maximum);
            return 1;
        });
    }
};

bool DocumentDisplayGraphicsObject::FCmdScroll(PCommand pcmd)
{
    ScrollHost host(this);
    const auto result = mm_document_scroll_command(pcmd->cid, pcmd->rglw[0], pcmd->rglw[1], &host, ScrollHost::Apply);
    host.Rethrow();
    return result > 0;
}

bool DocumentDisplayGraphicsObject::_FScrollHorizontal(long action, long width, long value, long *delta)
{
    ScrollHost host(this);
    MMI32 moved = 0;
    const auto result = mm_document_scroll_horizontal(&_scrollPosition, action, width, value, &host, ScrollHost::Maximum, &moved);
    host.Rethrow();
    *delta = moved;
    return result > 0;
}

/***************************************************************************
    Scroll with the given scrolling actions.  Sets the scroll bar values
    accordingly.
***************************************************************************/
void DocumentDisplayGraphicsObject::_Scroll(long scaHorz, long scaVert, long scvHorz, long scvVert)
{
    _SetScrollValues();
}

void DocumentDisplayGraphicsObject::_SetScrollValues(void)
{
    const auto pane = PgobPar();
    if (!pane || !pane->FIs(kclsDocumentScrollGraphicsObject))
        return;

    static const MMDocumentScrollBars services{ScrollHost::Find, ScrollHost::Maximum, ScrollHost::Update};
    ScrollHost host(this, pane);
    mm_document_scroll_bars(&_scrollPosition, &host, &services);
    host.Rethrow();
}

/***************************************************************************
    Move the pixels after updating the document scroll position.
***************************************************************************/
void DocumentDisplayGraphicsObject::_ScrollDxpDyp(long dxp, long dyp)
{
    Scroll(pvNil, -dxp, -dyp, kginDraw);
}

/***************************************************************************
    Return the scroll bound.
***************************************************************************/
long DocumentDisplayGraphicsObject::_ScvMax(bool fVert)
{
    return 0;
}

/***************************************************************************
    The DocumentDisplayGraphicsObject has changed sizes, reset the scroll bounds.
***************************************************************************/
void DocumentDisplayGraphicsObject::_NewRc(void)
{
    _SetScrollValues();
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of a DocumentDisplayGraphicsObject.
***************************************************************************/
void DocumentDisplayGraphicsObject::AssertValid(LegacyUlong grfobj)
{
    DocumentDisplayGraphicsObject_PAR::AssertValid(grfobj | fobjAllocated);
    AssertPo(_pdocb, grfobj & fobjAssertFull);
}

/***************************************************************************
    Mark memory for the DocumentDisplayGraphicsObject.
***************************************************************************/
void DocumentDisplayGraphicsObject::MarkMem(void)
{
    AssertValid(fobjAssertFull);
    DocumentDisplayGraphicsObject_PAR::MarkMem();
    MarkMemObj(_pdocb);
}
#endif // DEBUG

struct DocumentMDIWindow::LifecycleHost : DocumentStorageHost
{
    PString title;
    PCommand close;

    explicit LifecycleHost(PString title = nullptr, PCommand close = nullptr)
        : DocumentStorageHost(nullptr), title(title), close(close) {}

    MMDocumentMdiServices Services() { return {this, Call}; }

    static int Call(void *context, MMDocumentMdiOperation operation, MMDocumentMdiRequest *request)
    {
        auto &host = *static_cast<LifecycleHost *>(context);
        auto document = static_cast<PDocumentBase>(request->document);
        auto window = static_cast<PGraphicsObject>(request->window);
        auto display = static_cast<PDocumentDisplayGraphicsObject>(request->display);
        return host.Guard([&] {
            switch (operation)
            {
            case MM_MDI_ALLOCATE:
            {
                GraphicsObjectBlock block(khidDmd, GraphicsObject::PgobScreen());
                request->window = static_cast<PGraphicsObject>(NewObj DocumentMDIWindow(document, &block));
                return int(request->window != nullptr);
            }
            case MM_MDI_GET_TITLE:
                document->GetName(host.title);
                break;
            case MM_MDI_ATTACH:
                return int(window->FCreateAndAttachMdi(host.title));
            case MM_MDI_ADD_SIZE_BOX:
                return int(WindowSizeBox::PwsbNew(window, fgobNil) != nullptr);
            case MM_MDI_ADD_MAIN_WINDOW:
            {
                auto absolute = NativePaneRect(request->absolute);
                auto relative = NativePaneRect(request->relative);
                GraphicsObjectBlock block(khidDmw, window, fgobNil, kginDefault, &absolute, &relative);
                return int(document->PdmwNew(&block) != nullptr);
            }
            case MM_MDI_RELEASE:
                window->Release();
                break;
            case MM_MDI_FIND_ACTIVE:
                request->window = GraphicsObject::PgobMdiActive();
                break;
            case MM_MDI_IS_WINDOW:
                AssertPo(window, 0);
                return int(window->FIs(kclsDocumentMDIWindow));
            case MM_MDI_FIND_DISPLAY:
                request->display = static_cast<PDocumentDisplayGraphicsObject>(window->PgobFromCls(kclsDocumentDisplayGraphicsObject));
                break;
            case MM_MDI_DISPLAY_IS_ACTIVE:
                return int(display->FActive());
            case MM_MDI_ACTIVATE_DISPLAY:
                display->Activate(request->active != 0);
                break;
            case MM_MDI_QUERY_CLOSE:
            {
                auto mdi = static_cast<PDocumentMDIWindow>(window);
                return int(mdi->_pdocb->FQueryCloseDmd(mdi));
            }
            case MM_MDI_CANCEL_CLOSE:
                host.close->cid = cidNil;
                break;
            }
            return 1;
        });
    }
};

/***************************************************************************
    Static method: create a new Document MDI window.  Put a size box in
    it and add a DocumentMainWindow.
***************************************************************************/
PDocumentMDIWindow DocumentMDIWindow::PdmdNew(PDocumentBase pdocb)
{
    AssertPo(pdocb, 0);
    String title;
    LifecycleHost host(&title);
    const auto services = host.Services();
    void *window;
    const auto result = mm_document_mdi_create(pdocb, &window, &services);
    host.Rethrow();
    if (result <= 0)
        return pvNil;
    auto mdi = static_cast<PDocumentMDIWindow>(static_cast<PGraphicsObject>(window));
    AssertPo(mdi, 0);
    return mdi;
}

/***************************************************************************
    Static method: returns the currently active DocumentMDIWindow (if there is one).
***************************************************************************/
PDocumentMDIWindow DocumentMDIWindow::PdmdTop(void)
{
    LifecycleHost host;
    const auto services = host.Services();
    void *window;
    const auto result = mm_document_mdi_active(&window, &services);
    host.Rethrow();
    if (result <= 0)
        return pvNil;
    auto mdi = static_cast<PDocumentMDIWindow>(static_cast<PGraphicsObject>(window));
    AssertPo(mdi, 0);
    return mdi;
}

/***************************************************************************
    Constructor for document mdi window.
***************************************************************************/
DocumentMDIWindow::DocumentMDIWindow(PDocumentBase pdocb, PGraphicsObjectBlock pgcb) : GraphicsObject(pgcb)
{
    AssertPo(pdocb, 0);
    _pdocb = pdocb;
}

/***************************************************************************
    Activate the next DocumentDisplayGraphicsObject (after the given one).
***************************************************************************/
void DocumentMDIWindow::ActivateNext(PDocumentDisplayGraphicsObject pddg)
{
    AssertThis(fobjAssertFull);
    DocumentDisplayGraphicsObject::LifecycleHost host;
    const auto services = host.Services();
    mm_document_display_activate_next(_TreeNode(), static_cast<PGraphicsObject>(pddg), &services);
    host.Rethrow();
}

/***************************************************************************
    Handle activation/deactivation of the hwnd.
***************************************************************************/
void DocumentMDIWindow::_ActivateHwnd(bool fActive)
{
    AssertThis(0);
    LifecycleHost host;
    const auto services = host.Services();
    mm_document_mdi_activate(static_cast<PGraphicsObject>(this), fActive, &services);
    host.Rethrow();
}

/***************************************************************************
    Handles cidCloseWnd.
***************************************************************************/
bool DocumentMDIWindow::FCmdCloseWnd(PCommand pcmd)
{
    LifecycleHost host(nullptr, pcmd);
    const auto services = host.Services();
    mm_document_mdi_close(static_cast<PGraphicsObject>(this), &services);
    host.Rethrow();
    return fTrue;
}

struct DocumentMainWindow::LifecycleHost : DocumentStorageHost
{
    LifecycleHost() : DocumentStorageHost(nullptr) {}

    MMDocumentPaneServices Services() { return {this, Call}; }

    static int Call(void *context, MMDocumentPaneOperation operation, const MMDocumentPaneRequest *request)
    {
        auto window = static_cast<PDocumentMainWindow>(static_cast<PGraphicsObject>(request->owner));
        return static_cast<LifecycleHost *>(context)->Guard([&] {
            switch (operation)
            {
            case MM_PANE_INIT_OWNER:
                return int(window->_FInit());
            case MM_PANE_RELEASE_OWNER:
                window->Release();
                break;
            case MM_PANE_SET_CREATING:
                window->_fCreating = request->creating != 0;
                break;
            case MM_PANE_NEW_INITIAL:
                static_assert(krelOne == MM_GRAPHICS_RELATIVE_ONE && fdsgNil == 0, "initial pane flags and fraction");
                return int(window->_pdocb->PdsgNew(window, static_cast<PDocumentScrollGraphicsObject>(request->split),
                                                  request->flags, request->relative) != nullptr);
            case MM_PANE_VERIFY_INITIAL:
                Assert(window->Cdsg() == 1, "the initial document pane was not registered");
                break;
            case MM_PANE_RECURSIVE_RELEASE:
                Assert(false, "we're recursing into the destructor!");
                break;
            case MM_PANE_DISPOSE_TREE:
            {
                DocumentStorageHost storage(&window->_panes.storage);
                AssertDo(mm_document_panes_dispose(&window->_panes), "invalid document pane storage");
                storage.Rethrow();
                break;
            }
            case MM_PANE_RELEASE_GRAPHICS:
                window->DocumentMainWindow_PAR::Release();
                break;
            default:
                return 0;
            }
            return 1;
        });
    }
};

/***************************************************************************
    Static method to create a new DocumentMainWindow (document window) based on the given
    document.
***************************************************************************/
PDocumentMainWindow DocumentMainWindow::PdmwNew(PDocumentBase pdocb, PGraphicsObjectBlock pgcb)
{
    auto window = NewObj DocumentMainWindow(pdocb, pgcb);
    LifecycleHost host;
    const auto services = host.Services();
    const auto result = mm_document_pane_create(static_cast<PGraphicsObject>(window), nullptr, 0, 0, &services);
    host.Rethrow();
    if (result <= 0)
        return pvNil;
    AssertPo(window, 0);
    return window;
}

/***************************************************************************
    Constructor for document window class
***************************************************************************/
DocumentMainWindow::DocumentMainWindow(PDocumentBase pdocb, PGraphicsObjectBlock pgcb) : GraphicsObject(pgcb)
{
    AssertPo(pdocb, 0);
    _pdocb = pdocb;
    const auto allocator = Group::CollectionAllocator();
    int trash = 0;
#ifdef DEBUG
    trash = 1;
#endif
    AssertDo(mm_document_panes_init(&_panes, &allocator, trash), "invalid document pane storage");
    AssertThis(fobjAssertFull);
}

/***************************************************************************
    Discard the borrowed pane tree before GraphicsObject releases the children.
***************************************************************************/
void DocumentMainWindow::Release(void)
{
    AssertThis(fobjAssertFull);
    LifecycleHost host;
    const auto services = host.Services();
    mm_document_pane_window_release(_TreeNode(), &_references, &services);
    host.Rethrow();
}

/***************************************************************************
    Create the actual mdi window, etc.
***************************************************************************/
bool DocumentMainWindow::_FInit(void)
{
    LifecycleHost host;
    const auto services = host.Services();
    const auto result = mm_document_pane_window_init(static_cast<PGraphicsObject>(this), &services);
    host.Rethrow();
    return result > 0;
}

/***************************************************************************
    The DocumentMainWindow has been resized, make sure no DSGs are too small.
***************************************************************************/
void DocumentMainWindow::_NewRc(void)
{
    AssertThis(0);
    _Layout(_panes.root);
}

/***************************************************************************
    Add the dsg to the dmw (the dsg is already a child gob - we now promote
    it to a full fledged child dsg).
***************************************************************************/
bool DocumentMainWindow::FAddDsg(PDocumentScrollGraphicsObject pdsg, PDocumentScrollGraphicsObject pdsgSplit, ulong grfdsg, long rel)
{
    AssertThis(fobjAssertFull);
    AssertIn(rel, 0, krelOne + 1);
    const auto split = pdsgSplit ? pdsgSplit->_paneIndex : MM_DOCUMENT_PANE_NONE;

    MMI32 start;
    {
        DocumentStorageHost host(&_panes.storage);
        const auto result = mm_document_pane_register(&_panes, pdsg, pdsgSplit, split, (grfdsg & fdsgAfter) != 0,
                                                      (grfdsg & fdsgVert) != 0, rel, &pdsg->_paneIndex, &start);
        host.Rethrow();
        if (result < 0)
        {
            Bug("cannot split an unregistered document pane");
            return fFalse;
        }
        if (!result)
            return fFalse;
    }
    _Layout(start, pdsg);
    AssertThis(fobjAssertFull);
    return pdsg->_paneIndex != MM_DOCUMENT_PANE_NONE;
}

/***************************************************************************
    Remove the dsg from the list of active DSGs.
***************************************************************************/
void DocumentMainWindow::RemoveDsg(PDocumentScrollGraphicsObject pdsg)
{
    MMI32 start;
    const auto result = mm_document_pane_unregister(&_panes, pdsg, FFreeing(), &pdsg->_paneIndex, &start);
    if (result < 0)
    {
        Bug("cannot remove an unregistered document pane");
        return;
    }
    if (result > 0)
        _Layout(start);
}

void DocumentMainWindow::_Layout(MMI32 start, PDocumentScrollGraphicsObject pending)
{
    AssertThis(0);
    struct LayoutHost
    {
        PDocumentMainWindow window;
        DocumentStorageHost errors;
        explicit LayoutHost(PDocumentMainWindow window) : window(window), errors(nullptr) {}
    };
    static const MMDocumentPaneLayoutServices services{
        [](void *context) {
            RC bounds;
            static_cast<LayoutHost *>(context)->window->GetRc(&bounds, cooLocal);
            return MMPixelPoint{bounds.Dxp(), bounds.Dyp()};
        },
        [](void *context, void *view, MMPixelPoint *minimum) {
            return static_cast<LayoutHost *>(context)->errors.Guard([&] {
                const auto pane = static_cast<PDocumentScrollGraphicsObject>(view);
                AssertPo(pane, 0);
                RC limits;
                pane->GetMinMax(&limits);
                *minimum = MMPixelPoint{limits.xpLeft, limits.ypTop};
                return 1;
            });
        },
        [](void *context, void *view, int release) {
            return static_cast<LayoutHost *>(context)->errors.Guard([&] {
                auto pane = static_cast<PDocumentScrollGraphicsObject>(view);
                pane->_paneIndex = MM_DOCUMENT_PANE_NONE;
                if (release)
                    pane->Release();
                return 1;
            });
        },
        [](void *context, void *view, const MMPixelRect *bounds) {
            return static_cast<LayoutHost *>(context)->errors.Guard([&] {
                const auto pane = static_cast<PDocumentScrollGraphicsObject>(view);
                AssertPo(pane, 0);
                RC previous;
                auto relative = NativePaneRect(*bounds);
                pane->GetPos(nullptr, &previous);
                if (previous != relative)
                    pane->SetPos(nullptr, &relative);
                return 1;
            });
        }};
    LayoutHost host(this);
    const auto result = mm_document_panes_layout(&_panes, start, pending, &services, &host);
    host.errors.Rethrow();
    if (!result)
        Bug("corrupt document pane tree");
    AssertThis(0);
}

/***************************************************************************
    Return the number of DSGs.
***************************************************************************/
long DocumentMainWindow::Cdsg(void)
{
    AssertThis(0);
    return mm_document_panes_count(&_panes);
}

/***************************************************************************
    Get the rectangles for the split associated with pdsg and for the area
    that the split affects.
***************************************************************************/
void DocumentMainWindow::GetRcSplit(PDocumentScrollGraphicsObject pdsg, RC *prcBounds, RC *prcSplit)
{
    AssertThis(0);
    AssertPo(pdsg, 0);
    const auto edge = mm_document_pane_edge(&_panes, pdsg->_paneIndex);
    if (edge == MM_DOCUMENT_PANE_NONE)
    {
        prcBounds->Zero();
        prcSplit->Zero();
        return;
    }

    RC window;
    GetRc(&window, cooLocal);
    MMPixelRect bounds, divider;
    const MMPixelPoint size{window.xpRight, window.ypBottom};
    const MMPixelPoint scrollbar{static_cast<MMI32>(ScrollBar::DxpNormal()), static_cast<MMI32>(ScrollBar::DypNormal())};
    mm_document_pane_divider(mm_document_pane_at(&_panes, edge), size, scrollbar, &bounds, &divider);
    *prcBounds = NativePaneRect(bounds);
    *prcSplit = NativePaneRect(divider);
}

/***************************************************************************
    Move the split corresponding to the given DocumentScrollGraphicsObject.
***************************************************************************/
void DocumentMainWindow::MoveSplit(PDocumentScrollGraphicsObject pdsg, long relNew)
{
    AssertThis(fobjAssertFull);
    AssertPo(pdsg, 0);
    AssertIn(relNew, 0, krelOne + 1);
    const auto edge = mm_document_pane_edge(&_panes, pdsg->_paneIndex);
    const auto pane = mm_document_pane_at(&_panes, edge);
    if (!pane)
    {
        Bug("split can't be moved");
        return;
    }

    pane->divider = relNew;
    _Layout(edge);
    AssertThis(fobjAssertFull);
}

/***************************************************************************
    Determine whether the split corresponding to pdsg is vertical,
    horizontal or inactive.
***************************************************************************/
tribool DocumentMainWindow::TVert(PDocumentScrollGraphicsObject pdsg)
{
    AssertThis(0);
    AssertPo(pdsg, 0);
    const auto edge = mm_document_pane_edge(&_panes, pdsg->_paneIndex);
    const auto pane = mm_document_pane_at(&_panes, edge);
    return pane ? (pane->vertical ? tYes : tNo) : tMaybe;
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of the DocumentMainWindow.
***************************************************************************/
void DocumentMainWindow::AssertValid(LegacyUlong grfobj)
{
    DocumentMainWindow_PAR::AssertValid(grfobj);
    AssertPo(_pdocb, grfobj & fobjAssertFull);
    if (!(grfobj & fobjAssertFull))
        return;

    Assert(mm_document_panes_valid(&_panes), "invalid document pane tree");
    for (MMU32 index = 0; index < _panes.slots; ++index)
    {
        const auto pane = mm_document_pane_at(&_panes, index);
        if (!pane || !pane->view)
            continue;
        const auto view = static_cast<PDocumentScrollGraphicsObject>(pane->view);
        AssertPo(view, 0);
        Assert(view->_paneIndex == static_cast<MMI32>(index), "invalid document pane ID");
    }
}

/***************************************************************************
    Mark memory used by the DocumentMainWindow.
***************************************************************************/
void DocumentMainWindow::MarkMem(void)
{
    DocumentMainWindow_PAR::MarkMem();
    for (const auto &buffer : _panes.storage.buffers)
        MarkPv(buffer.data);
}
#endif // DEBUG

BEGIN_CMD_MAP(DocumentScrollGraphicsObject, GraphicsObject)
ON_CID_ME(cidDoScroll, &DocumentScrollGraphicsObject::FCmdScroll, pvNil)
ON_CID_ME(cidEndScroll, &DocumentScrollGraphicsObject::FCmdScroll, pvNil)
END_CMD_MAP_NIL()

struct DocumentScrollGraphicsObject::LifecycleHost : DocumentStorageHost
{
    GraphicsObjectBlock block;
    PDocumentMainWindow window = nullptr;

    LifecycleHost() : DocumentStorageHost(nullptr) {}

    MMDocumentPaneServices Services() { return {this, Call}; }

    static int Call(void *context, MMDocumentPaneOperation operation, const MMDocumentPaneRequest *request)
    {
        auto &host = *static_cast<LifecycleHost *>(context);
        auto pane = static_cast<PDocumentScrollGraphicsObject>(static_cast<PGraphicsObject>(request->owner));
        auto split = static_cast<PDocumentScrollGraphicsObject>(request->split);
        auto &block = host.block;
        return host.Guard([&] {
            switch (operation)
            {
            case MM_PANE_INIT_OWNER:
                return int(pane->_FInit(split, request->flags, request->relative));
            case MM_PANE_RELEASE_OWNER:
                pane->Release();
                break;
            case MM_PANE_SET_CREATING:
                pane->_fCreating = request->creating != 0;
                break;
            case MM_PANE_NEW_MOVER:
                return int(DocumentScrollSplitMover::PdssmNew(pane) != nullptr);
            case MM_PANE_NEW_SCROLLBAR:
            {
                const auto axis = request->vertical ? fscbVert : fscbHorz;
                if (request->vertical)
                    block.Set(khidVScroll, pane);
                else
                    block._hid = khidHScroll;
                const auto inset = request->vertical ? DocumentScrollWindowSplitter::DypNormal()
                                                    : DocumentScrollWindowSplitter::DxpNormal();
                ScrollBar::GetStandardRc(axis | fscbShowBottom | fscbShowRight, &block._rcAbs, &block._rcRel, inset);
                return int(ScrollBar::PscbNew(&block, axis) != nullptr);
            }
            case MM_PANE_NEW_SPLITTER:
                return int(DocumentScrollWindowSplitter::PdsspNew(pane, request->vertical ? fdsspVert : fdsspHorz) != nullptr);
            case MM_PANE_NEW_DISPLAY:
            {
                host.window = pane->Pdmw();
                AssertBasePo(host.window, 0);
                auto document = host.window->Pdocb();
                AssertBasePo(document, 0);
                block._hid = khidDdg;
                ScrollBar::GetClientRc(fscbHorz | fscbVert | fscbShowBottom | fscbShowRight, &block._rcAbs, &block._rcRel);
                pane->_pddg = document->PddgNew(&block);
                return int(pane->_pddg != nullptr);
            }
            case MM_PANE_REGISTER:
                return int(host.window->FAddDsg(pane, split, request->flags, request->relative));
            default:
                return 0;
            }
            return 1;
        });
    }
};

/***************************************************************************
    Static method to create a new DocumentScrollGraphicsObject.
***************************************************************************/
PDocumentScrollGraphicsObject DocumentScrollGraphicsObject::PdsgNew(PDocumentMainWindow pdmw, PDocumentScrollGraphicsObject pdsgSplit, ulong grfdsg, long rel)
{
    AssertPo(pdmw, 0);
    Assert(pvNil != pdsgSplit || pdmw->Cdsg() == 0, "must split an existing DocumentScrollGraphicsObject");
    GraphicsObjectBlock gcb(khidDsg, pdmw);
    auto pane = NewObj DocumentScrollGraphicsObject(&gcb);
    LifecycleHost host;
    const auto services = host.Services();
    const auto result = mm_document_pane_create(static_cast<PGraphicsObject>(pane), pdsgSplit, grfdsg, rel, &services);
    host.Rethrow();
    if (result <= 0)
        return pvNil;
    AssertPo(pane, 0);
    return pane;
}

/***************************************************************************
    Constructor for DocumentScrollGraphicsObject.
***************************************************************************/
DocumentScrollGraphicsObject::DocumentScrollGraphicsObject(PGraphicsObjectBlock pgcb) : GraphicsObject(pgcb)
{
    _paneIndex = MM_DOCUMENT_PANE_NONE;
    AssertThis(fobjAssertFull);
}

/***************************************************************************
    Destructor for DocumentScrollGraphicsObject - remove ourselves from the DocumentMainWindow.
***************************************************************************/
DocumentScrollGraphicsObject::~DocumentScrollGraphicsObject(void)
{
    Pdmw()->RemoveDsg(this);
}

/***************************************************************************
    Create the scroll bars, the DocumentDisplayGraphicsObject and do any other DocumentScrollGraphicsObject initialization.
***************************************************************************/
bool DocumentScrollGraphicsObject::_FInit(PDocumentScrollGraphicsObject pdsgSplit, ulong grfdsg, long rel)
{
    Assert(pvNil != pdsgSplit || Pdmw()->Cdsg() == 0, "must split an existing DocumentScrollGraphicsObject");
    LifecycleHost host;
    const auto services = host.Services();
    const auto result = mm_document_pane_scroll_init(static_cast<PGraphicsObject>(this), pdsgSplit, grfdsg, rel, &services);
    host.Rethrow();
    return result > 0;
}

/***************************************************************************
    Get the min and max sizes for the DocumentScrollGraphicsObject.
***************************************************************************/
void DocumentScrollGraphicsObject::GetMinMax(RC *prcMinMax)
{
    AssertThis(0);
    const MMPixelPoint scrollbar{static_cast<MMI32>(ScrollBar::DxpNormal()), static_cast<MMI32>(ScrollBar::DypNormal())};

    AssertPo(_pddg, 0);
    _pddg->GetMinMax(prcMinMax);
    const MMPixelPoint splitter{static_cast<MMI32>(DocumentScrollWindowSplitter::DxpNormal()),
                                static_cast<MMI32>(DocumentScrollWindowSplitter::DypNormal())};
    auto limits = CorePaneRect(*prcMinMax);
    mm_document_pane_limits(&limits, scrollbar, splitter);
    *prcMinMax = NativePaneRect(limits);
}

/***************************************************************************
    Split the DocumentScrollGraphicsObject into two dsg's.
***************************************************************************/
void DocumentScrollGraphicsObject::Split(ulong grfdsg, long rel)
{
    AssertThis(fobjAssertFull);
    PDocumentMainWindow pdmw;
    PDocumentBase pdocb;

    Assert(_paneIndex != MM_DOCUMENT_PANE_NONE, "why are we splitting an unattached DocumentScrollGraphicsObject?");
    pdmw = Pdmw();
    pdocb = pdmw->Pdocb();
    pdocb->PdsgNew(pdmw, this, grfdsg, rel);
}

/***************************************************************************
    A scroll bar has been hit.  Do the scroll.
***************************************************************************/
bool DocumentScrollGraphicsObject::FCmdScroll(PCommand pcmd)
{
    // just pass it on to the DocumentDisplayGraphicsObject
    AssertThis(0);
    Command cmd = *pcmd;

    cmd.pcmh = _pddg;
    cmd.pgg = pvNil;
    return _pddg->FCmdScroll(&cmd);
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of the DocumentScrollGraphicsObject.
***************************************************************************/
void DocumentScrollGraphicsObject::AssertValid(LegacyUlong grfobj)
{
    PDocumentMainWindow pdmw;

    DocumentScrollGraphicsObject_PAR::AssertValid(grfobj);
    pdmw = (PDocumentMainWindow)PgobPar();
    AssertBasePo(pdmw, 0);
}
#endif // DEBUG

/***************************************************************************
    Constructor for the splitter.
***************************************************************************/
DocumentScrollWindowSplitter::DocumentScrollWindowSplitter(PGraphicsObjectBlock pgcb) : GraphicsObject(pgcb)
{
    AssertThis(0);
}

/***************************************************************************
    Static method to create a new split box.
***************************************************************************/
PDocumentScrollWindowSplitter DocumentScrollWindowSplitter::PdsspNew(PDocumentScrollGraphicsObject pdsg, ulong grfdssp)
{
    Assert(FPure(grfdssp & fdsspHorz) != FPure(grfdssp & fdsspVert),
           "must specify exactly one of (fdsspVert,fdsspHorz)");
    AssertPo(pdsg, 0);
    const bool vertical = (grfdssp & fdsspVert) != 0;
    GraphicsObjectBlock gcb(vertical ? khidDsspVert : khidDsspHorz, pdsg);
    const MMPixelPoint scrollbar{static_cast<MMI32>(ScrollBar::DxpNormal()), static_cast<MMI32>(ScrollBar::DypNormal())};
    const MMPixelPoint splitter{static_cast<MMI32>(DxpNormal()), static_cast<MMI32>(DypNormal())};
    MMPixelRect absolute, relative;
    mm_document_pane_control(vertical ? MM_DOCUMENT_SPLIT_VERTICAL : MM_DOCUMENT_SPLIT_HORIZONTAL,
                             scrollbar, splitter, &absolute, &relative);
    gcb._rcAbs = NativePaneRect(absolute);
    gcb._rcRel = NativePaneRect(relative);
    return NewObj DocumentScrollWindowSplitter(&gcb);
}

/***************************************************************************
    Draw the split box.
***************************************************************************/
void DocumentScrollWindowSplitter::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    AssertThis(0);
    RC rc;

    pgnv->GetRcSrc(&rc);
    pgnv->FillRc(&rc, kacrBlack);
}

/***************************************************************************
    See if the parent DocumentScrollGraphicsObject can be split.  If so, track the mouse and draw
    the gray outline until the user releases the mouse.
***************************************************************************/
void DocumentScrollWindowSplitter::MouseDown(long xp, long yp, long cact, ulong grfcust)
{
    AssertThis(0);

    const bool vertical = Hid() == khidDsspVert;
    const auto pane = static_cast<PDocumentScrollGraphicsObject>(PgobPar());
    PT pointer(xp, yp);
    RC limits, bounds;
    MapPt(&pointer, cooLocal, cooParent);
    pane->GetMinMax(&limits);
    pane->GetRc(&bounds, cooLocal);
    const auto pixels = CorePaneRect(bounds);
    const MMPixelPoint minimum{limits.xpLeft, limits.ypTop}, hit{pointer.xp, pointer.yp};
    const MMPixelPoint splitter{static_cast<MMI32>(DxpNormal()), static_cast<MMI32>(DypNormal())};
    MMDocumentSplitDrag drag;
    if (!mm_document_split_begin(&pixels, minimum, hit, splitter, vertical, &drag))
        return;
    const auto position = static_cast<MMI32>(DragPaneOutline(pane, drag));
    MMI32 relative;
    if (mm_document_split_result(&drag, position, 0, &relative))
        pane->Split(vertical, relative);
}

/***************************************************************************
    Constructor for the split mover.
***************************************************************************/
DocumentScrollSplitMover::DocumentScrollSplitMover(PGraphicsObjectBlock pgcb) : GraphicsObject(pgcb)
{
}

/***************************************************************************
    Static method to create a new split mover.
***************************************************************************/
PDocumentScrollSplitMover DocumentScrollSplitMover::PdssmNew(PDocumentScrollGraphicsObject pdsg)
{
    AssertPo(pdsg, 0);
    GraphicsObjectBlock gcb(khidDssm, pdsg);
    const MMPixelPoint scrollbar{static_cast<MMI32>(ScrollBar::DxpNormal()), static_cast<MMI32>(ScrollBar::DypNormal())};
    MMPixelRect absolute, relative;
    mm_document_pane_control(MM_DOCUMENT_SPLIT_MOVER, scrollbar, {0, 0}, &absolute, &relative);
    gcb._rcAbs = NativePaneRect(absolute);
    gcb._rcRel = NativePaneRect(relative);
    return NewObj DocumentScrollSplitMover(&gcb);
}

/***************************************************************************
    Draw the split mover.
***************************************************************************/
void DocumentScrollSplitMover::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    AssertThis(0);
    RC rc;
    tribool tVert;

    tVert = TVert();
    if (tMaybe == tVert)
        return;

    // REVIEW shonk: split mover: need an appropriate icon
    GetRc(&rc, cooLocal);
    pgnv->FrameRc(&rc, kacrBlack);
    rc.Inset(1, 1);
    pgnv->FillRc(&rc, tVert == tYes ? kacrGreen : kacrRed);
}

/***************************************************************************
    Track the mouse and change the split location.
***************************************************************************/
void DocumentScrollSplitMover::MouseDown(long xp, long yp, long cact, ulong grfcust)
{
    AssertThis(0);
    const auto orientation = TVert();
    if (tMaybe == orientation)
        return;

    const auto pane = static_cast<PDocumentScrollGraphicsObject>(PgobPar());
    AssertPo(pane, 0);
    RC limits, bounds, divider;
    pane->GetMinMax(&limits);
    const auto window = pane->Pdmw();
    AssertPo(window, 0);
    PT pointer(xp, yp);
    MapPt(&pointer, cooLocal, cooGlobal);
    window->MapPt(&pointer, cooGlobal, cooLocal);
    window->GetRcSplit(pane, &bounds, &divider);
    const auto pixels = CorePaneRect(bounds), dividerPixels = CorePaneRect(divider);
    const MMPixelPoint minimum{limits.xpLeft, limits.ypTop}, hit{pointer.xp, pointer.yp};
    MMDocumentSplitDrag drag;
    if (!mm_document_split_move_begin(&pixels, &dividerPixels, minimum, hit, orientation == tYes, &drag))
        return;
    const auto position = static_cast<MMI32>(DragPaneOutline(window, drag));
    MMI32 relative;
    if (mm_document_split_result(&drag, position, 1, &relative))
        window->MoveSplit(pane, relative);
}

/***************************************************************************
    Determine if we are disabled (tMaybe) or if not whether we are vertical
    (tYes) or horizontal (tNo).
***************************************************************************/
tribool DocumentScrollSplitMover::TVert(void)
{
    PDocumentScrollGraphicsObject pdsg;
    PDocumentMainWindow pdmw;

    pdsg = (PDocumentScrollGraphicsObject)PgobPar();
    pdmw = pdsg->Pdmw();
    return pdmw->TVert(pdsg);
}
