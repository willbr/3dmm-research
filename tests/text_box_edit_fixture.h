#ifndef TEXT_BOX_EDIT_FIXTURE_H
#define TEXT_BOX_EDIT_FIXTURE_H
#pragma push_macro("size")
#undef size
// Register a viewless, invisible document without running the scene's visible
// Add command. This isolates document transactions from window construction.
struct TextBoxEditScene : Scene
{
    static bool Register(PScene scene, PTBOX box)
    {
        auto &owner = scene->*&TextBoxEditScene::_owner;
        if (!mm_scene_member_append(&owner, MM_SCENE_TEXTS, box)) return false;
        box->AddRef();
        return true;
    }
    static void Unregister(PScene scene, PTBOX box)
    {
        scene->Pmvie()->ClearUndo();
        scene->SelectTbox(nullptr);
        auto &owner = scene->*&TextBoxEditScene::_owner;
        for (MMI32 i = 0; i < mm_scene_member_count(&owner, MM_SCENE_TEXTS); ++i)
            if (mm_scene_member_at(&owner, MM_SCENE_TEXTS, i) == box)
            {
                mm_scene_member_remove(&owner, MM_SCENE_TEXTS, i);
                box->Release();
                break;
            }
    }
};
static bool TestTextBoxEdit(PScene scene, PChunkyFile file)
{
    LiveTextTrace trace("MM_TEXT_BOX_EDIT_SNAPSHOT");
    auto snapshot = [&](PTBOX box) {
        RC bounds; box->GetRc(&bounds);
        CHP style; box->FetchChp(0, &style);
        std::vector<achar> text(box->CpMac()); box->FetchRgch(0, box->CpMac(), text.data());
        return trace.Word(box->CpMac()) && trace.Raw(text.data(), text.size() * sizeof(achar)) &&
            trace.Word(box->Pscen() != nullptr) && trace.Word(box->FStory()) && trace.Word(box->FSelected()) &&
            trace.Word(box->NfrmFirst()) && trace.Word(box->nfrmMax()) && trace.Word(box->AcrBack().LwGet()) &&
            trace.Word(bounds.xpLeft) && trace.Word(bounds.ypTop) && trace.Word(bounds.xpRight) &&
            trace.Word(bounds.ypBottom) && trace.Word(style.grfont) && trace.Word(style.dypFont) &&
            trace.Word(style.dypOffset) && trace.Word(style.acrFore.LwGet());
    };
    bool ok = true;
    for (int variant = 0; variant < 4 && ok; ++variant)
    {
        RC bounds(-7,3,120 + variant,90);
        auto source = TextBox::PtboxNew(nullptr, &bounds, variant % 2 != 0);
        PTBOX copy = nullptr;
        if (!source) return false;
        ok = source->Itbox() == -1 && !source->FSetType(!source->FStory());
        source->SuspendUndo();
        achar text[] = {'A', achar(0xe9), 0, '\r', '\n', 'V'};
        ok = ok && source->FReplaceRgch(text, variant + 2, 0, 0);
        source->ResumeUndo();
        source->SetDypFontDef(17 + variant);
        source->SetAcrBack(variant % 2 ? kacrYellow : kacrBlue, fdocNil);
        ok = ok && snapshot(source) && source->FDup(&copy) && copy && snapshot(copy);
        if (copy)
        {
            ok = ok && copy->FSetType(copy->FStory());
            CHP value = {};
            ulong flags = 99;
            copy->FetchChpSel(&value, &flags);
            ok = ok && trace.Word(flags) && trace.Word(copy->FSetAcrText(kacrRed)) &&
                trace.Word(copy->FSetDypFontText(20)) && trace.Word(copy->FSetStyleText(fontBold)) &&
                trace.Word(copy->FSetOnnText(0));
            void *document = nullptr;
            auto created = TextBoxClipboard::WithCreate(copy, mm_text_box_clipboard_create, &document);
            auto clipboard = static_cast<PDocumentBase>(document);
            ok = ok && created > 0 && clipboard && trace.Word(clipboard->FIs(kclsTextBoxClipboard));
            ReleasePpo(&clipboard);
        }
        ReleasePpo(&copy); ReleasePpo(&source);
    }
    // Invalid lifetime keeps this registered document invisible during undo.
    auto resources = ChunkyResourceFile::PcrfNew(file, 0);
    auto box = LiveCaptionInput(scene, file, {'x','y'}, 0);
    if (!resources || !box) { ReleasePpo(&resources); ReleasePpo(&box); return false; }
    // HideCore sets end to first-1; moving first forward leaves an invalid lifetime.
    box->HideCore(); box->SetStartFrame(scene->Nfrm() + 10);
    if (!TextBoxEditScene::Register(scene, box)) { ReleasePpo(&resources); ReleasePpo(&box); return false; }
    auto movie = scene->Pmvie();
    const auto editFrame = scene->Nfrm();
    auto replay = [&](bool undo) {
        return scene->FGotoFrm(editFrame + (undo ? 2 : 4)) && (undo ? movie->FUndo() : movie->FRedo()) &&
               scene->Nfrm() == editFrame;
    };
    movie->ClearUndo();
    ok = ok && snapshot(box) && box->FSetType(false) && snapshot(box);
    ok = ok && replay(true) && snapshot(box) && replay(false) && snapshot(box);
    movie->ClearUndo();
    ok = ok && box->FSetAcrBack(kacrRed) && snapshot(box);
    ok = ok && replay(true) && snapshot(box) && replay(false) && snapshot(box);
    movie->ClearUndo();
    achar inserted = 'Z';
    ok = ok && box->FReplaceRgch(&inserted, 1, 0, 0) && snapshot(box);
    ok = ok && replay(true) && snapshot(box) && replay(false) && snapshot(box);
    TextBoxEditScene::Unregister(scene, box);
    ReleasePpo(&box); ReleasePpo(&resources);
    std::printf("Text-box edit trace: bytes=%u fingerprint=%08X\n", trace.bytes, trace.hash);
    return ok && trace.bytes == 1244 && trace.hash == 0xE86E47B5U;
}
#pragma pop_macro("size")
#endif
