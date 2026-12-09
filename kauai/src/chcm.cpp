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

PZString _mpertpsz[] = {
    PszLit("no error"),
    PszLit("Internal allocation error"),                      // ertOom
    PszLit("Can't open the given file"),                      // ertOpenFile
    PszLit("Can't read the given metafile"),                  // ertReadMeta
    PszLit("Number not in range for BYTE"),                   // ertRangeByte
    PszLit("Number not in range for SHORT"),                  // ertRangeShort
    PszLit("Invalid data before atomic chunk"),               // ertBufData
    PszLit("Open parenthesis '(' expected"),                  // ertParenOpen
    PszLit("Unexpected end of file"),                         // ertEof
    PszLit("String expected"),                                // ertNeedString
    PszLit("Numeric value expected"),                         // ertNeedNumber
    PszLit("Unexpected Token"),                               // ertBadToken
    PszLit("Close parenthesis ')' expected"),                 // ertParenClose
    PszLit("Invalid CHUNK declaration"),                      // ertChunkHead
    PszLit("Duplicate CHUNK declaration"),                    // ertDupChunk
    PszLit("Invalid CHILD declaration"),                      // ertBodyChildHead
    PszLit("Child chunk doesn't exist"),                      // ertChildMissing
    PszLit("A cycle would be created by this adoption"),      // ertCycle
    PszLit("Invalid PARENT declaration"),                     // ertBodyParentHead
    PszLit("Parent chunk doesn't exist"),                     // ertParentMissing
    PszLit("Alignment parameter out of range"),               // ertBodyAlignRange
    PszLit("File name expected"),                             // ertBodyFile
    PszLit("ENDCHUNK expected"),                              // ertNeedEndChunk
    PszLit("Invalid DynamicArray or AllocatedArray declaration"),                   // ertListHead
    PszLit("Invalid size for list entries"),                  // ertListEntrySize
    PszLit("Variable undefined"),                             // ertVarUndefined
    PszLit("Too much data for item"),                         // ertItemOverflow
    PszLit("Can't have a free item in a general collection"), // ertBadFree
    PszLit("Syntax error"),                                   // ertSyntax
    PszLit("Invalid GeneralGroup or AllocatedGroup declaration"),                   // ertGroupHead
    PszLit("Invalid size for fixed group data"),              // ertGroupEntrySize
    PszLit("Invalid StringTable_GST or AllocatedStringTable declaration"),                 // ertGstHead
    PszLit("Invalid size for extra string table data"),       // ertGstEntrySize
    PszLit("Script compilation failed"),                      // ertScript
    PszLit("Invalid ADOPT declaration"),                      // ertAdoptHead
    PszLit("CHUNK declaration expected"),                     // ertNeedChunk
    PszLit("Invalid BITMAP declaration"),                     // ertBodyBitmapHead
    PszLit("Can't read the given bitmap file"),               // ertReadBitmap
    PszLit("Disassembling the script failed"),                // ertBadScript
    PszLit("Can't read the given cursor file"),               // ertReadCursor
    PszLit("Can't read given file as a packed file"),         // ertPackedFile
    PszLit("Can't read the given midi file"),                 // ertReadMidi
    PszLit("Bad pack format"),                                // ertBadPackFmt
    PszLit("Illegal LONER primitive in SUBFILE"),             // ertLonerInSub
    PszLit("Unterminated SUBFILE"),                           // ertNoEndSubFile
    PszLit("Can't read the source file"),                     // ertReadSource
};
static_assert(CvFromRgv(_mpertpsz) == ertLim, "chunky source diagnostics");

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
    if (_compile && !_ownedArchive)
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
        if (_ownedArchive)
        {
            if (auto root = static_cast<MMChunkArchive *>(_compile->root))
            {
                const auto &reader = *mm_chunk_archive_reader(root);
                const auto &files = reader.storage->owner->files;
                KauaiMarkChunkOwner(reader);
                KauaiMarkBlockFile(reader.payloads.files, files.main_file);
                KauaiMarkBlockFile(reader.payloads.files, files.extra_file);
            }
        }
        else
            MarkMemObj(static_cast<PChunkyFile>(_compile->root));
        MarkPv(_compile->input.lexer.storage.buffers[0].data);
        MarkPv(_compile->input.lexer.storage.buffers[1].data);
    }
}
#endif // DEBUG

/***************************************************************************
    Registers an error, prints error message with filename and line number.
    pszMessage may be nil.
***************************************************************************/
void Compiler::_Error(LegacyLong ert, PZString pszMessage)
{
    AssertThis(0);
    AssertIn(ert, ertNil, ertLim);
    const auto &lexer = *_compile->input.base;
    const LegacyLong line = mm_signed_word(lexer.line);
    const LegacyLong column = lexer.column;
    String stnFile;
    String stn;

    KauaiLexerSourceName(lexer, _stnSource, &stnFile);
    if (ertNil == ert)
    {
        stn.FFormatSz(pszMessage == pvNil ? PszLit("%s(%d:%d) : warning") : PszLit("%s(%d:%d) : warning : %z"),
                      &stnFile, line, column, pszMessage);
    }
    else
    {
        _cactError++;
        stn.FFormatSz(pszMessage == pvNil ? PszLit("%s(%d:%d) : error : %z") : PszLit("%s(%d:%d) : error : %z : %z"),
                      &stnFile, line, column, _mpertpsz[ert], pszMessage);
    }

    _pmsnkError->ReportLine(stn.Psz());
}

void *Compiler::_CompileSource(const MMReadStream *stream, MMFilenameValue *file, String &name,
                               MMFilenameValue &destination, PMSNK pmsnk, bool ownedArchive)
{
    MMChunkyCompileHost compile{};
    compile.lexer_allocator = KauaiCopyAllocator();
    compile.unit_bytes = sizeof(achar);
    compile.format = {smStz, size(LegacyLong), kboCur, koskCur};
    compile.codes = {MacWin(kboCur, kboOther), MacWin(kboOther, kboCur), koskMac, koskWin};
    compile.report = [](void *context, int error) {
        auto compiler = static_cast<Compiler *>(context);
        if (error == ertBodyAlignRange)
        {
            String format;
            format.FFormatSz(PszLit("legal range for alignment is (%d, %d)"),
                             static_cast<LegacyLong>(MM_CHUNKY_ALIGN_MIN), static_cast<LegacyLong>(MM_CHUNKY_ALIGN_MAX));
            compiler->_Error(error, format.Psz());
        }
        else
            compiler->_Error(error);
    };
    compile.setup_error = [](void *context, int issue) {
        const auto sink = static_cast<Compiler *>(context)->_pmsnkError;
        switch (issue)
        {
        case MM_CHUNKY_COMPILE_SOURCE_SETUP:
            sink->ReportLine(PszLit("Memory failure"));
            break;
        case MM_CHUNKY_COMPILE_DESTINATION_CREATE:
            sink->ReportLine(PszLit("Couldn't create destination file"));
            break;
        case MM_CHUNKY_COMPILE_SOURCE_OPEN:
            sink->ReportLine(PszLit("opening source file failed"));
            break;
        case MM_CHUNKY_COMPILE_SOURCE_TRANSLATION_SIZE:
            Bug("why did CchTranslateRgb fail?");
            break;
        }
    };
    if (ownedArchive)
    {
        compile.create_destination = [](void *, void *path) -> MMChunkyDestination {
            const auto profile = KauaiChunkArchiveProfile();
            auto archive = mm_chunk_archive_create_named(&profile, path, 0, nullptr, KauaiReportChunkConstructionIssue);
            return {archive, archive ? mm_chunk_archive_reader(archive) : nullptr};
        };
        compile.release_destination = [](void *, void *owner) {
            mm_chunk_archive_close(static_cast<MMChunkArchive *>(owner));
        };
    }
    else
    {
        compile.create_destination = [](void *, void *path) -> MMChunkyDestination {
            const auto name = static_cast<MMFilenameValue *>(path);
            auto archive = ChunkyFile::PcflCreate(static_cast<PFilename>(name->owner), fcflWriteEnable);
            return {archive, archive ? archive->ReadOwner() : nullptr};
        };
        compile.release_destination = [](void *, void *owner) {
            static_cast<PChunkyFile>(owner)->Release();
        };
    }
    compile.delete_destination = [](void *, void *path) {
        const auto paths = KauaiFilenamePathHost();
        mm_filename_delete(static_cast<MMFilenameValue *>(path), &paths);
    };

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
    host.error_count = [](void *context) -> MMU32 {
        return static_cast<Compiler *>(context)->_cactError;
    };
    host.error_detail = [](void *context, int error, const char *ascii) {
        String detail;
        detail.SetSzs(reinterpret_cast<PSZS>(const_cast<char *>(ascii)));
        static_cast<Compiler *>(context)->_Error(error, detail.Psz());
    };
    host.error_limit = [](void *context) {
        static_cast<Compiler *>(context)->_pmsnkError->ReportLine(PszLit("Too many errors - compilation aborted"));
    };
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
    host.script_options.diagnostic_context = this;
    host.script_options.diagnostic = [](void *context, int reason) {
        auto compiler = static_cast<Compiler *>(context);
        const auto &lexer = *compiler->_compile->input.base;
        String file;
        KauaiLexerSourceName(lexer, compiler->_stnSource, &file);
        ReportScriptCompileError(&file, mm_signed_word(lexer.line), lexer.column, compiler->_pmsnkError, reason);
    };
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
        return {&path->value, &path->name};
    };
    host.import_path_error = [](void *context, int error, void *filename) {
        String path;
        static_cast<PFilename>(filename)->GetStnPath(&path);
        static_cast<Compiler *>(context)->_Error(error, path.Psz());
    };
    host.bitmap_host = [](void *) { return KauaiBitmapImportHost(); };
    host.picture_host = &KauaiPictureImportHost();
    host.save_error = [](void *, int missing_main) {
        KauaiReportChunkSaveFailure(missing_main);
    };
    host.subfile_issue = KauaiReportChunkConstructionIssue;

    MMChunkyCompileWorkspace workspace{};
    _ownedArchive = ownedArchive;
    _compile = &workspace;
    _stnSource = name;
    _pmsnkError = pmsnk;
    void *archive;
    if (file)
        archive = mm_chunky_compile_file(&workspace, file, &destination, KauaiFileTextConverter(), &compile);
    else
        archive = mm_chunky_compile(&workspace, stream, &destination, &compile);
    _pmsnkError = pvNil;
    _compile = nullptr;
    return archive;
}

/***************************************************************************
    Compile the given file.
***************************************************************************/
void *Compiler::_CompileFile(MMFilenameValue &source, MMFilenameValue &destination, PMSNK pmsnk, bool ownedArchive)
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
    return _CompileSource(nullptr, &source, name, destination, pmsnk, ownedArchive);
}

PChunkyFile Compiler::PcflCompile(PFilename pfniSrc, PFilename pfniDst, PMSNK pmsnk)
{
    auto source = pfniSrc->CoreValue();
    auto destination = pfniDst->CoreValue();
    return static_cast<PChunkyFile>(_CompileFile(source, destination, pmsnk, false));
}

bool Compiler::FCompileFile(MMFilenameValue &source, MMFilenameValue &destination, PMSNK pmsnk)
{
    auto archive = static_cast<MMChunkArchive *>(_CompileFile(source, destination, pmsnk, true));
    return archive && mm_chunk_archive_close(archive) == MM_CHUNK_OK;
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
    auto archive = static_cast<PChunkyFile>(_CompileSource(&stream, nullptr, *pstnFile, destination, pmsnk, false));
    ReleasePpo(&_editorSource);
    return archive;
}

} // end of namespace Chunky
