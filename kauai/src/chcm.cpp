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
#include "mm/native_chunky_compile.h"
#include "mm/native_chunky_import.h"
#include "mm/native_file_text.h"
#ifdef WIN
#include "picture_gdi.h"
#endif
ASSERTNAME

namespace Chunky {

namespace
{
#ifdef MAC
MMChunkyImportPath ResolveMacImportFilename(void *workspace, const MMLexText *text)
{
    auto view = static_cast<MMFilenameValue *>(workspace);
    auto filename = static_cast<PFilename>(view->owner);
    String path;
    KauaiCopyLexText(*text, &path);
    if (!filename->FBuild(0, 0, &path, kftgText))
        return {};
    *view = filename->CoreValue();
    return {view, filename, &view->path};
}
#endif

int PackChunkBlock(void *, void **handle)
{
    LegacyLong format = cfmtNil;
    return KauaiPackBlockHandle(&format, handle);
}

void ReportCompilerLine(void *context, const void *line)
{
    static_cast<PMSNK>(context)->ReportLine(const_cast<PSTZ>(static_cast<const achar *>(line)));
}

void ReportCompilerSetupError(void *, int issue)
{
    if (issue == MM_CHUNKY_COMPILE_SOURCE_TRANSLATION_SIZE)
        Bug("why did CchTranslateRgb fail?");
}

void ReportCompilerReadFailure()
{
    Warn("read failed in fetch");
}

void ReportCompilerSaveFailure(void *, int missingMain)
{
    KauaiReportChunkSaveFailure(missingMain);
}

}

int KauaiCompileChunkyFile(const MMChunkArchiveProfile &profile, const MMFilenamePathHost &paths,
                          MMFilenameValue *source, MMFilenameValue *destination, PMSNK errors)
{
    const MMChunkyArchiveOutput output = {&profile, &paths, KauaiReportChunkConstructionIssue, KauaiReportCodecIssue};
    const auto bitmap = KauaiBitmapImportDiagnostics();
    MMNativeChunkyCompileHost host{};
    host.output = &output;
    host.context = errors;
    host.write_line = ReportCompilerLine;
    host.setup_error = ReportCompilerSetupError;
    host.read_failed = ReportCompilerReadFailure;
    host.save_error = ReportCompilerSaveFailure;
    host.bitmap = &bitmap;
#ifdef WIN
    const auto picture = mm_gdi_metafile_import_host(profile.payloads->files);
    host.picture = &picture;
    host.include_search = 1;
#else
    host.picture = &KauaiPictureImportHost();
#ifdef MAC
    Filename filename;
    auto import = filename.CoreValue();
    host.import_workspace = &import;
    host.resolve_import = ResolveMacImportFilename;
#endif
#endif
    return mm_native_chunky_compile(source, destination, &host);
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
        MarkMemObj(static_cast<PChunkyFile>(_compile->root));
        const auto &storage = _compile->input.lexer.storage;
        if (storage.allocator.resize == KauaiCopyAllocator()->resize)
        {
            MarkPv(storage.buffers[0].data);
            MarkPv(storage.buffers[1].data);
        }
    }
}
#endif // DEBUG

PChunkyFile Compiler::_CompileSource(const MMReadStream *stream, MMFilenameValue *file, String &name,
                                    MMFilenameValue &destination, PMSNK pmsnk)
{
    MMChunkyCompileHost compile{};
    compile.unit_bytes = sizeof(achar);
    compile.format = {smStz, size(LegacyLong), kboCur, koskCur};
    compile.codes = {MacWin(kboCur, kboOther), MacWin(kboOther, kboCur), koskMac, koskWin};
    const auto converter = mm_native_file_text_converter(compile.format.os_kind);
    const MMChunkyCompileDiagnostics diagnostics = {
        {name.Pst(), sizeof(achar), nullptr, nullptr}, &_cactError, pmsnk, ReportCompilerLine
    };
    compile.diagnostics = &diagnostics;
    compile.setup_error = ReportCompilerSetupError;
    compile.lexer_allocator = KauaiCopyAllocator();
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

    const MMPieceBlockFiles files = {KauaiWorkingFileServices(), KauaiCopyAllocator(), ReportCompilerReadFailure};
    MMNativeFilename temporary;
    auto scratch = mm_native_filename_view(&temporary);
    mm_filename_owned_init(&scratch, nullptr);
    Filename filename;
#ifdef MAC
    auto importPath = filename.CoreValue();
    compile.import_filename_workspace = &importPath;
    compile.resolve_import_filename = ResolveMacImportFilename;
#else
    static_assert(sizeof(achar) == sizeof(MMNativePathChar), "native compiler path width");
    MMNativeChunkyImport importPath{};
    importPath.filename = filename.CoreValue();
    importPath.lookup = mm_native_filename_case_host();
    importPath.lookup.path = KauaiFilenamePathHost();
#ifdef WIN
    importPath.include_search = 1;
#else
    compile.import_separator = mm_native_separator();
#endif
    compile.import_filename_workspace = &importPath;
    compile.resolve_import_filename = mm_native_chunky_resolve_import;
#endif
    const auto allocator = Group::CollectionAllocator();
    auto &host = compile.assembly;
    host.context = this;
    host.allocator = &allocator;
    host.payload_files = &files;
    host.creator = MM_CHUNKY_COMPILER_CREATOR;
    host.archive_path_scratch = &scratch;
    host.subfile_io = KauaiChunkOwnerFileIO();
#ifdef DEBUG
    host.trash_unused = 1;
#endif
    host.script_host = &ScriptHost();
    host.script_options.version = ScriptCompiler::kswCurSccg;
    host.script_options.compatible = ScriptCompiler::kswBackSccg;
    host.save_error = ReportCompilerSaveFailure;
    host.subfile_issue = KauaiReportChunkConstructionIssue;
    host.pack_format = [](void *, MMI32 format) -> int {
        if (!vpcodmUtil->FCanDo(format, fTrue))
            return 0;
        vpcodmUtil->SetCfmtDefault(format);
        return 1;
    };
    host.pack = PackChunkBlock;
    host.bitmap_host = [](void *) { return KauaiBitmapImportHost(); };
    host.picture_host = &KauaiPictureImportHost();

    MMChunkyCompileWorkspace workspace{};
    _compile = &workspace;
    _pmsnkError = pmsnk;
    void *archive = file ? mm_chunky_compile_file(&workspace, file, &destination, &converter, &compile)
                         : mm_chunky_compile(&workspace, stream, &destination, &compile);
    _pmsnkError = pvNil;
    _compile = nullptr;
    return static_cast<PChunkyFile>(archive);
}

/***************************************************************************
    Compile the given file.
***************************************************************************/
PChunkyFile Compiler::PcflCompile(PFilename pfniSrc, PFilename pfniDst, PMSNK pmsnk)
{
    AssertThis(0);
    auto source = pfniSrc->CoreValue();
    auto destination = pfniDst->CoreValue();
#ifdef DEBUG
    const auto paths = KauaiFilenamePathHost();
    paths.value.validate(paths.value.context, &source, MM_FILENAME_FILE);
    paths.value.validate(paths.value.context, &destination, MM_FILENAME_FILE);
#endif
    AssertPo(pmsnk, 0);
    String name;
    const MMStringValue text = {name.Pst(), sizeof(achar), nullptr, nullptr};
    mm_filename_owned_export(&source, &text, nullptr);
    return _CompileSource(nullptr, &source, name, destination, pmsnk);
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
    auto archive = _CompileSource(&stream, nullptr, *pstnFile, destination, pmsnk);
    ReleasePpo(&_editorSource);
    return archive;
}

} // end of namespace Chunky
