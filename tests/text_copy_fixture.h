#ifndef TEXT_COPY_FIXTURE_H
#define TEXT_COPY_FIXTURE_H
#pragma push_macro("size")
#undef size
struct CopyProbe : FormatProbe
{
    bool SeedCopy(bool source)
    {
        if (!Init())
            return false;
        _dypFontDef = source ? 18 : 24;
        LegacyLong ref;
        static const byte client[] = {4, 0, 7, 9};
        if (!Apply(0, 3, 1, source ? 0x00020003 : 0x00040001) || !Apply(3, 3, 1, source ? 0x00050001 : 0x00010002) ||
            !Apply(1, 6, 3, source ? 0x00010203 : 0x00040302) || !Argument(64, "client", &ref) ||
            !Apply(1, 5, 64, ref) || !_FEnsureInAg(160, const_cast<byte *>(client), sizeof(client), &ref) ||
            !Apply(0, 6, 160, ref) || !Apply(0, 3, 128, 0x01010002) || !Apply(3, 3, 128, 0x02020004) ||
            !Apply(3, 3, 129, 0x00400003))
            return false;
        return true;
    }
    void Copy(CopyProbe *source, long from, long at, long sourceSpan, long destinationSpan, byte first, byte end)
    {
        _CopyProps(source, from, at, sourceSpan, destinationSpan, first, end);
    }
    bool AddCustom(byte kind, long cp, const char *bytes)
    {
        LegacyLong ref;
        if (!Argument(kind, bytes, &ref))
            return false;
        const MMU32 row[2] = {static_cast<MMU32>(_SpcpFromSprmCp(kind, cp)), static_cast<MMU32>(ref)};
        MMU32 i = 0;
        while (i < mm_text_collection_count(_properties))
        {
            MMU32 old[2];
            if (!mm_text_collection_property(_properties, i, old))
                return false;
            if (old[0] > row[0])
                break;
            ++i;
        }
        achar marker = kchObject;
        if (!_pbsf->FReplace(&marker, sizeof(marker), cp * sizeof(achar), sizeof(achar)) ||
            !mm_text_collection_put_property(_properties, i, row, 1))
            return false;
        _textCache.first = _textCache.end = 0;
        return true;
    }
    bool ObjectQueries(LiveTextTrace &t)
    {
        for (long cp = 0; cp < CpMac(); ++cp)
        {
            long at = -1, bytes = -1;
            void *data = nullptr;
            bool ok = FFetchObject(cp, &at, &data, &bytes);
            if (!t.Word(ok) || !t.Word(at) || !t.Word(bytes) ||
                (ok && (!t.Word(data != nullptr) || (data && !t.Raw(data, bytes)))))
                return false;
            FreePpv(&data);
            long a = -1;
            bool same = FFetchObject(cp, &a, nullptr, nullptr);
            if (ok != same || at != a)
                return false;
        }
        return true;
    }
    bool Values(LiveTextTrace &t)
    {
        for (long cp = 0; cp < CpMac(); ++cp)
        {
            CHP chp;
            PAP pap;
            long first, end;
            FetchChp(cp, &chp, &first, &end);
            if (!Character(t, chp) || !t.Word(first) || !t.Word(end))
                return false;
            FetchPap(cp, &pap, &first, &end);
            if (!Paragraph(t, pap) || !t.Word(first) || !t.Word(end))
                return false;
        }
        return t.Word(_dypFontDef) && State(t) && ObjectQueries(t);
    }
    bool Objects(LiveTextTrace &t)
    {
        static byte first[] = {1, 0, 3, 5, 7}, second[] = {2, 4, 0, 6};
        CHP chp = Chp(1);
        if (!FInsertObject(first, sizeof(first), 2, 1, &chp, fdocNil) || !Values(t) ||
            !FInsertObject(first, sizeof(first), 6, 0, nullptr, fdocNil) || !Values(t) ||
            !FApplyObjectProps(second, sizeof(second), 2, fdocNil) || !Values(t) ||
            !FApplyObjectProps(second, sizeof(second), 2, fdocNil) || !Values(t))
            return false;
        failUndo = true;
        if (FInsertObject(first, sizeof(first), 3, 0, &chp, fdocNil) ||
            FApplyObjectProps(first, sizeof(first), 2, fdocNil) || !Values(t))
            return false;
        failUndo = false;
        return true;
    }
};

static bool TestClipboardMaterialization()
{
    const auto release = [](DocumentBase *document) { document->Release(); };
    const std::unique_ptr<CopyProbe, decltype(release)> source(NewObj CopyProbe, release);
    if (!source || !source->SeedCopy(true))
        return false;
    achar expected[4], actual[4];
    source->FetchRgch(0, 3, expected);
    expected[3] = kchReturn;
    CHP sourceProperties;
    source->FetchChp(0, &sourceProperties);
    for (auto kind : {TextClipboard::Kind::Rich, TextClipboard::Kind::Imported})
    {
        const std::unique_ptr<TextClipboard, decltype(release)> clipboard(NewObj TextClipboard(kind), release);
        if (!clipboard || !(clipboard->FImported() ? clipboard->FImport(expected, 3)
                                                   : clipboard->FCapture(source.get(), 0, 3)))
            return false;
        const std::unique_ptr<DocumentBase, decltype(release)> document(clipboard->PdocbCopy(), release);
        if (!document || !document->FIs(kclsRichTextDocument) || !document->FDirty())
            return false;
        const auto copy = static_cast<PRichTextDocument>(document.get());
        if (copy->CpMac() != 4)
            return false;
        copy->FetchRgch(0, 4, actual);
        if (std::memcmp(expected, actual, sizeof(expected)) != 0)
            return false;
        CHP properties;
        copy->FetchChp(0, &properties);
        if (properties.grfont != (clipboard->FImported() ? 0 : sourceProperties.grfont))
            return false;
    }
    return true;
}

static bool TestClipboardImportIntoDocument()
{
    const auto release = [](TextDocumentBase *text) { text->Release(); };
    std::vector<achar> imported(1100, 'x');
    imported.front() = 'I';
    imported[50] = kchReturn;
    const long count = static_cast<long>(imported.size());
    const long bytes = count * sizeof(achar);
    for (bool rich : {false, true})
    {
        const std::unique_ptr<TextDocumentBase, decltype(release)> text(
            rich ? static_cast<PTextDocumentBase>(RichTextDocument::PtxrdNew()) : PlainTextDocument::PtxpdNew(nullptr),
            release);
        if (!text)
            return false;
        achar seed = 'o';
        text->SetCundbMax(5);
        if (!text->FReplaceRgch(&seed, 1, 0, 0))
            return false;
        const long previousUndo = text->CundbUndo();
        PDocumentBase destination = text.get();
        bool deferred = false;
        achar original[2];
        if (!vpappb->FImportClip(kclfmText, imported.data(), bytes, &destination, &deferred) || !deferred ||
            destination != text.get() || text->CpMac() != 2)
            return false;
        text->FetchRgch(0, 2, original);
        if (original[0] != seed || original[1] != kchReturn)
            return false;
        if (!vpappb->FImportClip(kclfmText, imported.data(), bytes, &destination) || destination != text.get() ||
            text->CpMac() != count + 1 || text->CundbUndo() != previousUndo)
            return false;
        text->BumpCombineUndo();
        achar suffix = '!';
        if (rich && (!text->FReplaceRgch(&suffix, 1, count, 0) || text->CundbUndo() != previousUndo + 1 ||
                     !text->FUndo() || text->CpMac() != count + 1))
            return false;
        std::vector<achar> actual(count + 1);
        text->FetchRgch(0, count + 1, actual.data());
        if (!std::equal(imported.begin(), imported.end(), actual.begin()) || actual.back() != kchReturn)
            return false;
    }
    return true;
}

static bool TestTextCopy()
{
    LiveTextTrace t("MM_TEXT_COPY_SNAPSHOT");
    const long ranges[][6] = {
        {0, 1, 6, 7, 0, 128}, {1, 2, 5, 6, 0, 192}, {3, 0, 3, 5, 128, 192}, {0, 0, 6, 9, 64, 128}};
    for (const auto &r : ranges)
    {
        auto source = NewObj CopyProbe;
        auto target = NewObj CopyProbe;
        if (!source || !target || !source->SeedCopy(true) || !target->SeedCopy(false) || !source->Values(t) ||
            !target->Values(t))
            return false;
        target->Copy(source, r[0], r[1], r[2], r[3], byte(r[4]), byte(r[5]));
        if (!target->Values(t) || !source->Values(t))
            return false;
        ReleasePpo(&source);
        ReleasePpo(&target);
    }
    const long pastes[][4] = {{1, 4, 2, 2}, {3, 3, 0, 0}, {0, 9, 0, 9}, {8, 1, 8, 1}, {0, 0, 1, 0}};
    for (const auto &r : pastes)
    {
        auto source = NewObj CopyProbe;
        auto target = NewObj CopyProbe;
        static byte payload[] = {9, 0, 1, 2, 3};
        if (!source || !target || !source->SeedCopy(true) || !target->SeedCopy(false) ||
            !source->FInsertObject(payload, sizeof(payload), 4, 1, nullptr, fdocNil) ||
            !source->AddCustom(193, 1, "odd object") || !source->AddCustom(194, 7, "custom object") ||
            !source->Values(t))
            return false;
        bool ok = target->FReplaceTxrd(source, r[0], r[1], r[2], r[3], fdocNil);
        if (!ok || !target->Values(t) || !source->Values(t))
            return false;
        ReleasePpo(&source);
        ReleasePpo(&target);
    }
    auto p = NewObj CopyProbe;
    if (!p || !p->SeedCopy(false) || !p->Objects(t))
        return false;
    ReleasePpo(&p);
    bool golden = true;
#ifdef _WIN64
#ifdef KAUAI_SDL3
    golden = t.bytes == 36132 && t.hash == 0x83E2797BU;
#else
    golden = t.bytes == 36132 && t.hash == 0x9100DDD3U;
#endif
#endif
    return t.Finish("Text copy", false) && golden && TestClipboardMaterialization() && TestClipboardImportIntoDocument();
}
#pragma pop_macro("size")
#endif
