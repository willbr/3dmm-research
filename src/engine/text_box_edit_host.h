/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef TEXT_BOX_EDIT_HOST_H
#define TEXT_BOX_EDIT_HOST_H
// Typed allocation, document, scene and view primitives. Policy lives in C89.
struct TextBoxEditHost
{
    PTBOX box = nullptr;
    PTextBoxGobject editView = nullptr;
    PScene scene = nullptr;
    const RC *bounds = nullptr;
    PTBOX *boxOutput = nullptr;
    PTextBoxUndoEdit *undoOutput = nullptr;
    PCHP characterOutput = nullptr;
    ulong *maskOutput = nullptr;
    std::exception_ptr exception;
    int Check(int result) { if (exception) std::rethrow_exception(exception); return result; }
    template <class Operation> int Guard(Operation operation)
    {
        try { return operation(); }
        catch (const std::bad_alloc &) { exception = std::current_exception(); return -1; }
        catch (...) { exception = std::current_exception(); return -2; }
    }
    int Apply(MMTextBoxEditApply operation, void *data)
    {
        const auto services = Services();
        return Check(operation(box, &services, data));
    }
    static RC Bounds(const MMTextBoxBounds &b) { return RC(b.left, b.top, b.right, b.bottom); }
    static MMTextBoxBounds Bounds(const RC &b) { return {b.xpLeft, b.ypTop, b.xpRight, b.ypBottom}; }
    static const MMSceneOwner *SceneOwner(PScene scene) { return scene ? &scene->_owner : nullptr; }
    static int WithScene(PTBOX caption, MMTextBoxSceneApply apply, void *data, std::exception_ptr &error,
                         PScene destination = nullptr)
    {
        try
        {
            const auto scene = (destination ? destination : caption->Pscen())->_ContentServices();
            return apply(caption, &scene, data);
        }
        catch (...)
        {
            error = std::current_exception();
            return -1;
        }
    }
    int WithSelection(PScene scene, void *caption, MMTextBoxSelectionApply apply)
    {
        return Guard([&] {
            const auto services = scene->_SelectionServices();
            apply(caption, &services);
            return 1;
        });
    }
    static MMTextBoxUndo *Undo(void *, void *object)
    {
        auto p = static_cast<PMovieUndo>(object);
        if (p->FIs(kclsTextBoxUndoType)) return static_cast<PTextBoxUndoType>(p)->Backend();
        if (p->FIs(kclsTextBoxUndoSize)) return static_cast<PTextBoxUndoSize>(p)->Backend();
        if (p->FIs(kclsTextBoxUndoHide)) return static_cast<PTextBoxUndoHide>(p)->Backend();
        if (p->FIs(kclsTextBoxUndoEdit)) return static_cast<PTextBoxUndoEdit>(p)->Backend();
        return static_cast<PTextBoxUndoColor>(p)->Backend();
    }
    MMTextBoxEditServices Services()
    {
        MMTextBoxEditServices s = {};
        s.context = this; s.call = Call;
        s.state = [](void *, void *p) { return &static_cast<PTBOX>(p)->_data; };
        s.runtime = [](void *, void *p) { return &static_cast<PTBOX>(p)->_runtime; };
        s.scene_owner = [](void *, void *p) { return SceneOwner(static_cast<PTBOX>(p)->Pscen()); };
        s.with_runtime = [](void *context, void *box, MMTextBoxRuntimeApply apply, void *operationContext) {
            auto &host = *static_cast<TextBoxEditHost *>(context);
            return host.Guard([&] { return TextBox::_WithRuntime(box, apply, operationContext); });
        };
        s.with_selection = [](void *context, void *caption, MMTextBoxSelectionApply apply) {
            auto &host = *static_cast<TextBoxEditHost *>(context);
            return host.WithSelection(host.scene, caption, apply);
        };
        s.with_scene = [](void *context, void *caption, MMTextBoxSceneApply apply, void *data) {
            auto &host = *static_cast<TextBoxEditHost *>(context);
            return WithScene(static_cast<PTBOX>(caption), apply, data, host.exception, host.scene);
        };
        s.with_snapshot_source = [](void *context, void *text, MMTextBoxSnapshotCapture capture,
                                    MMTextCopySnapshot *snapshot) -> int {
            auto &host = *static_cast<TextBoxEditHost *>(context);
            auto box = static_cast<PTBOX>(text);
            return host.Guard([&] {
                return capture(snapshot, box->_pbsf->CorePieces(), box->_properties, box->_arguments, sizeof(achar));
            });
        };
        s.with_snapshot_copy = [](void *context, void *text, const MMTextCopySnapshot *snapshot, MMU32 flags,
                                  MMTextCopySnapshotApply apply) {
            auto &host = *static_cast<TextBoxEditHost *>(context);
            return host.Guard([&] { return static_cast<PTBOX>(text)->_WithSnapshotCopy(*snapshot, flags, apply); });
        };
        s.with_snapshot_restore = [](void *context, void *text, const MMTextCopySnapshot *snapshot,
                                     MMTextCopySnapshotRestore restore) {
            auto &host = *static_cast<TextBoxEditHost *>(context);
            return host.Guard([&] { return static_cast<PTBOX>(text)->_WithSnapshotRestore(*snapshot, restore); });
        };
        s.read_revision_metadata = [](void *context, void *text, MMTextBoxRevisionMetadata *metadata) {
            auto &host = *static_cast<TextBoxEditHost *>(context);
            auto box = static_cast<PTBOX>(text);
            return host.Guard([&] {
                metadata->width = box->_dxpDef;
                metadata->font_system = box->_oskFont;
                metadata->font_name = box->_stnFontDef.Prgch();
                metadata->font_count = box->_stnFontDef.Cch();
                metadata->font_unit = sizeof(achar);
                return 1;
            });
        };
        s.apply_revision_metadata = [](void *context, void *text, const MMTextBoxRevisionMetadata *metadata) {
            auto &host = *static_cast<TextBoxEditHost *>(context);
            auto box = static_cast<PTBOX>(text);
            return host.Guard([&] {
                if (metadata->font_unit != sizeof(achar))
                    return 0;
                box->_dxpDef = metadata->width;
                box->_oskFont = static_cast<short>(metadata->font_system);
                box->_stnFontDef.SetRgch(const_cast<achar *>(static_cast<const achar *>(metadata->font_name)),
                                        metadata->font_count);
                return 1;
            });
        };
        s.read_font_defaults = [](void *, void *text, MMTextFontDefaults *defaults) {
            auto box = static_cast<PTBOX>(text);
            defaults->font = box->_onnDef;
            defaults->height = box->_dypFontDef;
            return 1;
        };
        s.write_font_defaults = [](void *, void *text, const MMTextFontDefaults *defaults) {
            auto box = static_cast<PTBOX>(text);
            box->_onnDef = defaults->font;
            box->_dypFontDef = defaults->height;
            return 1;
        };
        s.set_initial_width = [](void *, void *text, MMI32 width) {
            static_cast<PTBOX>(text)->_dxpDef = width;
            return 1;
        };
        s.read_background = [](void *, void *text, MMU32 *color) {
            *color = static_cast<MMU32>(static_cast<PTBOX>(text)->AcrBack().LwGet());
            return 1;
        };
        s.with_background = [](void *context, void *text, MMU32 color, MMU32 flags, MMTextDocumentBackgroundApply apply) {
            auto &host = *static_cast<TextBoxEditHost *>(context);
            return host.Guard([&] {
                AbstractColor value;
                value.SetFromLw(static_cast<long>(color));
                return static_cast<PTBOX>(text)->_WithBackground(value, flags, apply);
            });
        };
        s.undo = Undo;
        s.allocate_clipboard = [](void *context, void **document, MMTextBoxClipboard **payload) -> int {
            auto &host = *static_cast<TextBoxEditHost *>(context);
            return host.Guard([&] {
                auto clipboard = NewObj TextBoxClipboard;
                if (!clipboard)
                    return 0;
                *document = static_cast<PDocumentBase>(clipboard);
                *payload = &clipboard->_clipboard;
                return 1;
            });
        };
        s.black = static_cast<MMU32>(kacrBlack.LwGet()); s.clear = static_cast<MMU32>(kacrClear.LwGet());
        s.update = fdocUpdate;
        return s;
    }
    static int Call(void *context, MMTextBoxEditOperation op, MMTextBoxEditRequest *q)
    {
        auto &h = *static_cast<TextBoxEditHost *>(context);
        return h.Guard([&]() -> int {
            switch (op)
            {
            case MM_BOX_ALLOCATE: q->object = NewObj TextBox; break;
            case MM_BOX_INITIALIZE: return static_cast<PTBOX>(q->object)->_FInit(nullptr);
            case MM_BOX_RELEASE: static_cast<BASE *>(q->object)->Release(); break;
            case MM_BOX_RETAIN: static_cast<BASE *>(q->object)->AddRef(); break;
            case MM_BOX_INPUT_BOUNDS:
                q->value = h.bounds != nullptr;
                if (h.bounds) q->bounds = Bounds(*h.bounds);
                break;
            case MM_BOX_UNDO_MAXIMUM: q->value = static_cast<PScene>(q->other)->Pmvie()->CundbMax(); break;
            case MM_BOX_SET_UNDO_LIMIT: static_cast<PTBOX>(q->object)->SetCundbMax(q->value); break;
            case MM_BOX_PUBLISH:
                if (h.boxOutput) *h.boxOutput = static_cast<PTBOX>(q->object);
                if (h.undoOutput) *h.undoOutput = static_cast<PTextBoxUndoEdit>(q->object);
                break;
            case MM_BOX_DIAGNOSTIC:
                switch (q->value)
                {
                case MM_BOX_UNDO_LIMIT: Assert(false, "TextBoxUndoEdit assumes there is one level of undo!"); break;
                case MM_BOX_BAD_TEXT_VIEW: Bug("DocumentDisplayGraphicsObject isn't a text view"); break;
                }
                break;
            case MM_BOX_SUSPEND_UNDO: static_cast<PTBOX>(q->object)->SuspendUndo(); break;
            case MM_BOX_RESUME_UNDO: static_cast<PTBOX>(q->object)->ResumeUndo(); break;
            case MM_BOX_CHARACTERS: q->value = static_cast<PTBOX>(q->object)->CpMac(); break;
            case MM_BOX_REPLACE:
                return static_cast<PTBOX>(q->object)->FReplaceTxrd(static_cast<PTBOX>(q->other), 0, q->value, 0, q->second);
            case MM_BOX_ALLOCATE_UNDO:
                switch (q->value)
                {
                case MM_BOX_UNDO_TYPE: q->object = NewObj TextBoxUndoType; break;
                case MM_BOX_UNDO_SIZE: q->object = NewObj TextBoxUndoSize; break;
                case MM_BOX_UNDO_HIDE: q->object = NewObj TextBoxUndoHide; break;
                case MM_BOX_UNDO_EDIT: q->object = NewObj TextBoxUndoEdit; break;
                default: q->object = NewObj TextBoxUndoColor; break;
                }
                break;
            case MM_BOX_ADD_UNDO:
                return static_cast<PTBOX>(q->other)->Pscen()->Pmvie()->FAddUndo(static_cast<PMovieUndo>(q->object));
            case MM_BOX_PARENT_ADD_UNDO:
                return static_cast<PTBOX>(q->object)->TextBox_PAR::FAddUndo(static_cast<PUndoBase>(q->other));
            case MM_BOX_PARENT_CLEAR_UNDO: static_cast<PTBOX>(q->object)->ParClearUndo(); break;
            case MM_BOX_CLEAR_UNDO:
                (h.scene ? h.scene : h.box->Pscen())->Pmvie()->ClearUndo(); break;
            case MM_BOX_REMOVE: return -1;
            case MM_BOX_VIEW:
                q->object = h.editView && q->object == h.box
                                ? h.editView
                                : static_cast<PTextBoxGobject>(static_cast<PTBOX>(q->object)->PddgGet(0));
                AssertNilOrPo(static_cast<PTextBoxGobject>(q->object), 0); break;
            case MM_BOX_ACTIVE_VIEW: q->object = static_cast<PTBOX>(q->object)->PddgActive(); break;
            case MM_BOX_CHECK_TEXT_VIEW:
                q->value = static_cast<PDocumentDisplayGraphicsObject>(q->object)->FIs(
                    q->value ? kclsTextBoxGobject : kclsTextDocumentGraphicsObject); break;
            case MM_BOX_APPLY_CHARACTER:
            {
                auto value = KauaiTextFormat::UnpackCharacter(q->character);
                auto difference = KauaiTextFormat::UnpackCharacter(q->difference);
                return static_cast<PTextBoxGobject>(q->object)->FApplyChp(&value, &difference);
            }
            case MM_BOX_SELECTION:
            {
                long first, end;
                static_cast<PTextDocumentGraphicsObject>(q->object)->GetSel(&first, &end);
                q->value = first; q->second = end; break;
            }
            case MM_BOX_FETCH_CHARACTER:
            {
                CHP value; long first, end;
                static_cast<PTBOX>(q->object)->FetchChp(q->value, &value, &first, &end);
                q->character = KauaiTextFormat::PackCharacter(value); q->second = end; break;
            }
            case MM_BOX_PUBLISH_CHARACTER: *h.characterOutput = KauaiTextFormat::UnpackCharacter(q->character); break;
            case MM_BOX_PUBLISH_MASK: *h.maskOutput = q->word; break;
            case MM_BOX_WORKSPACE:
                q->value = h.scene->Pmvie()->Pmcc()->Dxp(); q->second = h.scene->Pmvie()->Pmcc()->Dyp(); break;
            default: return -2;
            }
            return 1;
        });
    }
};
struct TextBoxUndoHost : TextBoxEditHost
{
    PMovieUndo owner = nullptr;
    MMTextBoxEditServices Services()
    {
        auto services = TextBoxEditHost::Services(); services.context = this; services.call = Call;
        services.scene_owner = [](void *context, void *) {
            auto movie = static_cast<TextBoxUndoHost *>(context)->owner->Pmvie();
            return SceneOwner(movie ? movie->Pscen() : nullptr);
        };
        services.with_selection = [](void *context, void *caption, MMTextBoxSelectionApply apply) {
            auto &host = *static_cast<TextBoxUndoHost *>(context);
            return host.WithSelection(host.owner->Pmvie()->Pscen(), caption, apply);
        };
        services.with_scene_runtime = [](void *context, MMSceneRuntimeApply apply, void *request) {
            auto &host = *static_cast<TextBoxUndoHost *>(context);
            return host.Guard([&] {
                MMSceneRuntimeServices runtime;
                Scene::_BindRuntime(host.owner->Pmvie()->Pscen(), &runtime);
                return apply(request, &runtime);
            });
        };
        return services;
    }
    static int Call(void *context, MMTextBoxEditOperation op, MMTextBoxEditRequest *q)
    {
        auto &h = *static_cast<TextBoxUndoHost *>(context);
        try
        {
            switch (op)
            {
            case MM_BOX_UNDO_SCENE: q->value = h.owner->Iscen(); break;
            case MM_BOX_UNDO_FRAME: q->value = h.owner->Nfrm(); break;
            case MM_BOX_CURRENT_SCENE: q->value = h.owner->Pmvie()->Iscen(); break;
            case MM_BOX_SWITCH_SCENE: return h.owner->Pmvie()->FSwitchScen(q->value);
            case MM_BOX_FLUSH: mm_frame_sound_queue_clear(h.owner->Pmvie()->SoundQueue()); break;
            case MM_BOX_CLEAR_UNDO: h.owner->Pmvie()->ClearUndo(); break;
            case MM_BOX_POSITION_VIEW:
            {
                RC bounds = Bounds(q->bounds);
                auto view = static_cast<PTextBoxGobject>(static_cast<PTBOX>(q->object)->PddgGet(0));
                AssertPo(view, 0); view->Ptbxb()->SetPos(&bounds); break;
            }
            case MM_BOX_REPLAY_EDIT:
                return q->value ? static_cast<PUndoBase>(q->object)->FUndo(static_cast<PTBOX>(q->other))
                                : static_cast<PUndoBase>(q->object)->FDo(static_cast<PTBOX>(q->other));
            default: return TextBoxEditHost::Call(&h, op, q);
            }
            return 1;
        }
        catch (const std::bad_alloc &) { h.exception = std::current_exception(); return -1; }
        catch (...) { h.exception = std::current_exception(); return -2; }
    }
};
static_assert(kdzpBorderTbox == 5 && kxpDefaultTbox == MM_BOX_DEFAULT_LEFT && kypDefaultTbox == MM_BOX_DEFAULT_TOP &&
              fontBold == 1 && fontItalic == 2 && kgrfchpAll == 15, "C89 text-box policy constants");
#endif
