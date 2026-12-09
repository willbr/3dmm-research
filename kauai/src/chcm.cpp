/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************
    Author: ShonK
    Project: Kauai
    Copyright (c) Microsoft Corporation

    Chunky file compiler and decompiler class implementations.

***************************************************************************/
#include "kidframe.h"
#include "handle_services.h"
#include "private_archive_host.h"
#include "script_resource_host.h"
#include "mm/chunky_assembly.h"
#include "mm/chunky_decompile.h"
#ifdef WIN
#include "picture_gdi.h"
#endif
ASSERTNAME

namespace Chunky {

namespace
{
bool ResolveImportFilename(const MMLexText &text, PFilename filename)
{
    String path;
    KauaiCopyLexText(text, &path);
#ifdef WIN
    static achar include[1024];
    ZString found;
    if (include[0] == 0)
        GetEnvironmentVariable(PszLit("include"), include, CvFromRgv(include) - 1);
    if (SearchPath(include, path.Psz(), pvNil, kcchMaxSz, found, pvNil) != 0)
        path = found;
    return filename->FBuildFromPath(&path);
#elif defined(MAC)
    return filename->FBuild(0, 0, &path, kftgText);
#else
    return filename->FBuildFromPath(&path) && filename->FResolveCase();
#endif
}

int PackChunkBlock(void *, void **handle)
{
    LegacyLong format = cfmtNil;
    return KauaiPackBlockHandle(&format, handle);
}
}

RTCLASS(Compiler)

/***************************************************************************
    Constructor for the Compiler class.
***************************************************************************/
Compiler::Compiler(void)
{
    _pmsnkError = pvNil;
    _cactError = 0;
    AssertThis(0);
}

#ifdef DEBUG
/***************************************************************************
    Assert that the Compiler is a valid object.
***************************************************************************/
void Compiler::AssertValid(LegacyUlong grf)
{
    Compiler_PAR::AssertValid(grf);
    if (_compile)
        AssertNilOrPo(static_cast<PChunkyFile>(_compile->root), 0);
    AssertNilOrPo(_editorSource, 0);
    AssertNilOrPo(_pmsnkError, 0);
}

/***************************************************************************
    Mark memory for the Compiler object.
***************************************************************************/
void Compiler::MarkMem(void)
{
    AssertThis(0);

    Compiler_PAR::MarkMem();
    MarkMemObj(_editorSource);
    if (_compile)
    {
        if (auto source = _compile->source_file)
            KauaiMarkBlockFile(source->files, source->extent.file);
        if (_compile->root)
            MarkMemObj(static_cast<PChunkyFile>(_compile->root));
        else if (const auto reader = _compile->reader)
        {
            const auto &files = reader->storage->owner->files;
            KauaiMarkChunkOwner(*reader);
            KauaiMarkBlockFile(reader->payloads.files, files.main_file);
            KauaiMarkBlockFile(reader->payloads.files, files.extra_file);
        }
        MarkPv(_compile->input.lexer.storage.buffers[0].data);
        MarkPv(_compile->input.lexer.storage.buffers[1].data);
    }
}
#endif // DEBUG

bool Compiler::_CompileSource(const MMReadStream *stream, MMFilenameValue *file, String &name,
                              MMFilenameValue &destination, PMSNK pmsnk, PChunkyFile *editorArchive)
{
    MMChunkyCompileHost compile{};
    compile.lexer_allocator = KauaiCopyAllocator();
    compile.unit_bytes = sizeof(achar);
    compile.format = {smStz, size(LegacyLong), kboCur, koskCur};
    compile.codes = {MacWin(kboCur, kboOther), MacWin(kboOther, kboCur), koskMac, koskWin};
    const MMChunkyCompileDiagnostics diagnostics = {
        {name.Pst(), sizeof(achar), nullptr, nullptr}, &_cactError, pmsnk,
        [](void *context, const void *line) {
            static_cast<PMSNK>(context)->ReportLine(const_cast<PSTZ>(static_cast<const achar *>(line)));
        }
    };
    compile.diagnostics = &diagnostics;
    compile.setup_error = [](void *, int issue) {
        if (issue == MM_CHUNKY_COMPILE_SOURCE_TRANSLATION_SIZE)
            Bug("why did CchTranslateRgb fail?");
    };
    if (editorArchive)
    {
        compile.create_destination = [](void *, void *path) -> MMChunkyDestination {
            const auto name = static_cast<MMFilenameValue *>(path);
            auto archive = ChunkyFile::PcflCreate(static_cast<PFilename>(name->owner), fcflWriteEnable);
            return {archive, archive ? archive->ReadOwner() : nullptr};
        };
        compile.release_destination = [](void *, void *owner) {
            static_cast<PChunkyFile>(owner)->Release();
        };
        compile.delete_destination = [](void *, void *path) {
            const auto paths = KauaiFilenamePathHost();
            mm_filename_delete(static_cast<MMFilenameValue *>(path), &paths);
        };
    }

    const auto allocator = Group::CollectionAllocator();
    static const MMPieceBlockFiles files = {
        KauaiWorkingFileServices(), KauaiCopyAllocator(), [] { Warn("read failed in fetch"); }};
    MMNativeFilename temporary;
    auto scratch = mm_native_filename_view(&temporary);
    mm_filename_owned_init(&scratch, nullptr);
    struct ImportPath
    {
        Filename name;
        MMFilenameValue value;
    } import_path{};
    auto &host = compile.assembly;
    host.context = this;
    host.allocator = &allocator;
    host.payload_files = &files;
    host.creator = kctgChkCmp;
    host.archive_path_scratch = &scratch;
    host.subfile_io = KauaiChunkOwnerFileIO();
#ifdef DEBUG
    host.trash_unused = 1;
#endif
    host.pack_format = [](void *, MMI32 format) -> int {
        if (!vpcodmUtil->FCanDo(format, fTrue))
            return 0;
        vpcodmUtil->SetCfmtDefault(format);
        return 1;
    };
    host.pack = PackChunkBlock;
    host.script_host = &ScriptHost();
    host.script_options.version = ScriptCompiler::kswCurSccg;
    host.script_options.compatible = ScriptCompiler::kswBackSccg;
#if !defined(WIN) && !defined(MAC)
    // Portable builds accept the separators used by authored Windows paths.
    compile.import_separator = KauaiFiles::Separator();
#endif
    compile.import_filename_workspace = &import_path;
    compile.resolve_import_filename = [](void *workspace, const MMLexText *text) -> MMChunkyImportPath {
        auto path = static_cast<ImportPath *>(workspace);
        if (!ResolveImportFilename(*text, &path->name))
            return {};
        path->value = path->name.CoreValue();
        return {&path->value, &path->name, &path->value.path};
    };
    if (editorArchive)
    {
        host.bitmap_host = [](void *) { return KauaiBitmapImportHost(); };
        host.picture_host = &KauaiPictureImportHost();
    }
    host.save_error = [](void *, int missing_main) {
        KauaiReportChunkSaveFailure(missing_main);
    };
    host.subfile_issue = KauaiReportChunkConstructionIssue;

    MMChunkyCompileWorkspace workspace{};
    _compile = &workspace;
    _pmsnkError = pmsnk;
    bool compiled;
    if (editorArchive)
    {
        void *archive = file ? mm_chunky_compile_file(&workspace, file, &destination, KauaiFileTextConverter(), &compile)
                             : mm_chunky_compile(&workspace, stream, &destination, &compile);
        *editorArchive = static_cast<PChunkyFile>(archive);
        compiled = archive != nullptr;
    }
    else
    {
        const auto profile = KauaiChunkArchiveProfile();
        const auto paths = KauaiFilenamePathHost();
        const auto bitmap_diagnostics = KauaiBitmapImportDiagnostics();
        host.bitmap_diagnostics = &bitmap_diagnostics;
#ifdef WIN
        const auto pictures = mm_gdi_metafile_import_host(files.files);
        host.registered_picture_host = &pictures;
#elif defined(MAC)
        host.picture_host = &KauaiPictureImportHost();
#else
        host.registered_picture_host = &KauaiPictureImportHost();
#endif
        const MMChunkyArchiveOutput output = {&profile, &paths, KauaiReportChunkConstructionIssue};
        compiled = mm_chunky_compile_archive_file(&workspace, file, &destination, KauaiFileTextConverter(), &compile,
                                                  &output) != 0;
    }
    _pmsnkError = pvNil;
    _compile = nullptr;
    return compiled;
}

/***************************************************************************
    Compile the given file.
***************************************************************************/
bool Compiler::_CompileFile(MMFilenameValue &source, MMFilenameValue &destination, PMSNK pmsnk, PChunkyFile *editorArchive)
{
    AssertThis(0);
#ifdef DEBUG
    const auto paths = KauaiFilenamePathHost();
    paths.value.validate(paths.value.context, &source, MM_FILENAME_FILE);
    paths.value.validate(paths.value.context, &destination, MM_FILENAME_FILE);
#endif
    AssertPo(pmsnk, 0);
    String name;
    const MMStringValue text = {name.Pst(), sizeof(achar), nullptr, nullptr};
    mm_filename_owned_export(&source, &text, nullptr);
    return _CompileSource(nullptr, &source, name, destination, pmsnk, editorArchive);
}

PChunkyFile Compiler::PcflCompile(PFilename pfniSrc, PFilename pfniDst, PMSNK pmsnk)
{
    auto source = pfniSrc->CoreValue();
    auto destination = pfniDst->CoreValue();
    PChunkyFile archive;
    _CompileFile(source, destination, pmsnk, &archive);
    return archive;
}

bool Compiler::FCompileFile(MMFilenameValue &source, MMFilenameValue &destination, PMSNK pmsnk)
{
    return _CompileFile(source, destination, pmsnk, nullptr);
}

/***************************************************************************
    Compile the given FileByteStream, using initial file name given by pstnFile.
***************************************************************************/
PChunkyFile Compiler::PcflCompile(PFileByteStream pbsfSrc, PString pstnFile, PFilename pfniDst, PMSNK pmsnk)
{
    AssertThis(0);
    AssertPo(pbsfSrc, ffniFile);
    AssertPo(pstnFile, 0);
    AssertPo(pfniDst, ffniFile);
    AssertPo(pmsnk, 0);
    _editorSource = pbsfSrc;
    _editorSource->AddRef();
    const MMReadStream stream{pbsfSrc->CorePieces(), static_cast<MMU32>(pbsfSrc->IbMac()),
        [](void *context, MMU32 offset, void *bytes, size_t count) -> int {
            return mm_piece_table_read(static_cast<MMPieceTable *>(context), offset, bytes,
                                       static_cast<MMU32>(count)) == MM_DATA_OK;
        }};
    auto destination = pfniDst->CoreValue();
    PChunkyFile archive;
    _CompileSource(&stream, nullptr, *pstnFile, destination, pmsnk, &archive);
    ReleasePpo(&_editorSource);
    return archive;
}

} // end of namespace Chunky
