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
#include "script_resource_host.h"
#include "mm/chunky_assembly.h"
#include "mm/chunky_collection.h"
#include "mm/chunky_decompile.h"
#include "mm/file_ops.h"
#include <cstring>
ASSERTNAME

namespace Chunky {

namespace
{
bool OpenCompilerInput(Filename &name, const MMBlockFileServices *files, MMBlockFile &input)
{
    auto path = name.CoreValue();
    return mm_block_file_open_extent(files, &path, MM_FILE_DENY_WRITE, &input) != 0;
}

int PackChunkBlock(void *, void **handle)
{
    LegacyLong format = cfmtNil;
    return KauaiPackBlockHandle(&format, handle);
}
}

RTCLASS(Compiler)
RTCLASS(Decompiler)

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
    _pcfl = pvNil;
    _pmsnkError = pvNil;
    _cactError = 0;
    AssertThis(0);
}

/***************************************************************************
    Destructor for the Compiler class.
***************************************************************************/
Compiler::~Compiler(void)
{
    ReleasePpo(&_pcfl);
    mm_chunky_input_dispose(&_input);
}

#ifdef DEBUG
/***************************************************************************
    Assert that the Compiler is a valid object.
***************************************************************************/
void Compiler::AssertValid(LegacyUlong grf)
{
    Compiler_PAR::AssertValid(grf);
    AssertNilOrPo(_pcfl, 0);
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
    MarkMemObj(_pcfl);
    MarkMemObj(_editorSource);
    if (_fileSource)
        KauaiMarkBlockFile(_fileSource->files, _fileSource->extent.file);
    MarkPv(_input.lexer.storage.buffers[0].data);
    MarkPv(_input.lexer.storage.buffers[1].data);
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
    const auto &lexer = *_input.base;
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

MMChunkySource Compiler::_ChunkySource()
{
    MMChunkySource source{};
    source.context = this;
    source.next = [](void *context, MMChunkySourceToken *out, int mode) -> int {
        return mm_chunky_input_next(&static_cast<Compiler *>(context)->_input, out, mode);
    };
    source.report = [](void *context, int error) {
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
    source.has_error = [](void *context) -> int {
        return static_cast<Compiler *>(context)->FError();
    };
    source.open_file = [](void *context, MMBlockFile *extent) -> int {
        Filename name;
        if (!static_cast<Compiler *>(context)->_FGetPath(&name))
            return MM_CHUNKY_FILE_BAD_PATH;
        return OpenCompilerInput(name, KauaiWorkingFileServices(), *extent) ? MM_CHUNKY_FILE_OPENED
                                                                            : MM_CHUNKY_FILE_OPEN_FAILED;
    };
    source.format = &_input.format;
    source.unit_bytes = sizeof(achar);
    source.native_encoding = koskCur;
    source.native_order = kboCur;
    return source;
}

/***************************************************************************
    Skip tokens until we encounter the given token type.
***************************************************************************/
void Compiler::_SkipPastTok(LegacyLong tt)
{
    AssertThis(0);
    MMChunkySourceToken tok;

    while (mm_chunky_input_next(&_input, &tok, MM_CHUNKY_READ_CLEAN) && tt != tok.kind)
        ;
}

/***************************************************************************
    Parse a parenthesized header from the source file.
***************************************************************************/
bool Compiler::_FParseParenHeader(PHP *prgphp, LegacyLong cphpMax, LegacyLong *pcphp)
{
    AssertThis(0);
    AssertIn(cphpMax, 1, kcbMax);
    AssertPvCb(prgphp, LwMul(cphpMax, size(PHP)));
    AssertVarMem(pcphp);

    const auto source = _ChunkySource();
    const MMI32 count = mm_chunky_parse_header(&source, prgphp, cphpMax);
    if (count < 0)
    {
        TrashVar(pcphp);
        return fFalse;
    }
    *pcphp = count;
    return fTrue;
}

bool Compiler::_FWriteResource(bool pack, MMU32 bytes, MMChunkRecordKey key, void *resource,
                                bool (*write)(void *, PDataBlock))
{
    AssertThis(0);
    DataBlock block;
    struct ResourceWrite
    {
        PDataBlock block;
        void *resource;
        bool (*write)(void *, PDataBlock);
    } transfer{&block, resource, write};
    const auto archive = _pcfl->WriteOwnerIndex();
    const MMArchivePayloadOptions options{pack ? PackChunkBlock : nullptr, nullptr, 0};
    return mm_archive_write_block(&archive, key, bytes, &options, block.CoreBlock(),
        [](void *context, MMOwnedBlock *) -> int {
            auto output = static_cast<ResourceWrite *>(context);
            return output->write(output->resource, output->block);
        }, &transfer) == MM_CHUNK_OK;
}

/***************************************************************************
    Parse a metafile import command from the source file.
***************************************************************************/
void Compiler::_ParseBodyMeta(bool fPack, ChunkTagOrType ctg, ChunkNumber cno)
{
    AssertThis(0);
    Filename fni;
    PPicture ppic;
    MMChunkySourceToken tok;

    if (!_FGetPath(&fni))
    {
        _Error(ertBodyFile);
        _SkipPastTok(ttEndChunk);
        return;
    }

    if (pvNil == (ppic = Picture::PpicReadNative(&fni)))
    {
        _Error(ertReadMeta);
        return;
    }

    if (!FError())
    {
        if (!_FWriteResource(fPack, ppic->CbOnFile(), {ctg, cno}, ppic,
            [](void *value, PDataBlock block) { return static_cast<PPicture>(value)->FWrite(block); }))
        {
            _Error(ertOom);
        }
    }
    ReleasePpo(&ppic);

    if (mm_chunky_input_next(&_input, &tok, MM_CHUNKY_READ_CLEAN) && ttEndChunk != tok.kind)
    {
        _Error(ertNeedEndChunk);
        _SkipPastTok(ttEndChunk);
    }
}

/***************************************************************************
    Parse a bitmap import command from the source file.
***************************************************************************/
void Compiler::_ParseBodyBitmap(bool fPack, bool fMask, ChunkTagOrType ctg, ChunkNumber cno)
{
    AssertThis(0);
    Filename fni;
    MMChunkySourceToken tok;
    PHP rgphp[3];
    LegacyLong cphp;
    PMaskedBitmapMBMP pmbmp = pvNil;

    ClearPb(rgphp, size(rgphp));
    if (!_FParseParenHeader(rgphp, 3, &cphp))
    {
        _Error(ertBodyBitmapHead);
        return;
    }

    if (!_FGetPath(&fni))
    {
        _Error(ertBodyFile);
        goto LFail;
    }

    if (pvNil == (pmbmp = ImportMaskedBitmap(&fni, (byte)rgphp[0].number, rgphp[1].number, rgphp[2].number,
                                                fMask ? fmbmpMask : fmbmpNil)))
    {
        String stn;
        fni.GetStnPath(&stn);
        _Error(ertReadBitmap, stn.Psz());
        goto LFail;
    }

    if (!FError())
    {
        if (!_FWriteResource(fPack, MaskedBitmapSize(pmbmp), {ctg, cno}, pmbmp,
            [](void *value, PDataBlock block) { return WriteMaskedBitmap(static_cast<PMaskedBitmapMBMP>(value), block); }))
        {
            _Error(ertOom);
        }
    }
    ReleaseMaskedBitmap(&pmbmp);

    if (mm_chunky_input_next(&_input, &tok, MM_CHUNKY_READ_CLEAN) && ttEndChunk != tok.kind)
    {
        _Error(ertNeedEndChunk);
    LFail:
        _SkipPastTok(ttEndChunk);
    }
}

/***************************************************************************
    Parse a palette import command from the source file.
***************************************************************************/
void Compiler::_ParseBodyPalette(bool fPack, ChunkTagOrType ctg, ChunkNumber cno)
{
    AssertThis(0);
    Filename fni;
    MMChunkySourceToken tok;
    PDynamicArray pglclr;

    if (!_FGetPath(&fni))
    {
        _Error(ertBodyFile);
        goto LFail;
    }

    if (!FReadBitmap(&fni, pvNil, &pglclr, pvNil, pvNil, pvNil))
    {
        _Error(ertReadBitmap);
        goto LFail;
    }

    if (!FError())
    {
        if (!_FWriteResource(fPack, pglclr->CbOnFile(), {ctg, cno}, pglclr,
            [](void *value, PDataBlock block) { return static_cast<PDynamicArray>(value)->FWrite(block); }))
        {
            _Error(ertOom);
        }
    }
    ReleasePpo(&pglclr);

    if (mm_chunky_input_next(&_input, &tok, MM_CHUNKY_READ_CLEAN) && ttEndChunk != tok.kind)
    {
        _Error(ertNeedEndChunk);
    LFail:
        _SkipPastTok(ttEndChunk);
    }
}

/***************************************************************************
    Parse a midi import command from the source file.
***************************************************************************/
void Compiler::_ParseBodyMidi(bool fPack, ChunkTagOrType ctg, ChunkNumber cno)
{
    AssertThis(0);
    Filename fni;
    MMChunkySourceToken tok;
    PMidiStream pmids;

    if (!_FGetPath(&fni))
    {
        _Error(ertBodyFile);
        goto LFail;
    }

    if (pvNil == (pmids = MidiStream::PmidsReadNative(&fni)))
    {
        _Error(ertReadMidi);
        goto LFail;
    }

    if (!FError())
    {
        if (!_FWriteResource(fPack, pmids->CbOnFile(), {ctg, cno}, pmids,
            [](void *value, PDataBlock block) { return static_cast<PMidiStream>(value)->FWrite(block); }))
        {
            _Error(ertOom);
        }
    }
    ReleasePpo(&pmids);

    if (mm_chunky_input_next(&_input, &tok, MM_CHUNKY_READ_CLEAN) && ttEndChunk != tok.kind)
    {
        _Error(ertNeedEndChunk);
    LFail:
        _SkipPastTok(ttEndChunk);
    }
}

/***************************************************************************
    Parse a cursor import command from the source file.
***************************************************************************/
void Compiler::_ParseBodyCursor(bool fPack, ChunkTagOrType ctg, ChunkNumber cno)
{
    // These are for parsing a Windows cursor file
    struct CURDIR
    {
        byte dxp;
        byte dyp;
        byte bZero1;
        byte bZero2;
        short xp;
        short yp;
        LegacyLong cb;
        LegacyLong bv;
    };

    struct CURH
    {
        LegacyLong cbCurh;
        LegacyLong dxp;
        LegacyLong dyp;
        short swOne1;
        short swOne2;
        LegacyLong lwZero1;
        LegacyLong lwZero2;
        LegacyLong lwZero3;
        LegacyLong lwZero4;
        LegacyLong lwZero5;
        LegacyLong lwZero6;
        LegacyLong lw1;
        LegacyLong lw2;
    };

    AssertThis(0);
    Filename fni;
    MMBlockFile input = {};
    const auto files = KauaiWorkingFileServices();
    MMChunkySourceToken tok;
    LegacyLong ccurdir, cbBits, cbSrc;
    CursorOnFile curf;
    short rgsw[3];
    byte *prgb;
    CURDIR *pcurdir;
    CURH *pcurh;
    PGeneralGroup pggcurf = pvNil;
    HQ hq = hqNil;

    if (!_FGetPath(&fni))
    {
        _Error(ertBodyFile);
        _SkipPastTok(ttEndChunk);
        return;
    }

    if (!OpenCompilerInput(fni, files, input))
    {
        _Error(ertReadCursor);
        goto LFail;
    }

    cbSrc = static_cast<LegacyLong>(input.length);
    if (cbSrc < size(rgsw) + size(CURDIR) + size(CURH) + 128 ||
        !files->read(files->context, input.file, 0, rgsw, sizeof(rgsw)) ||
        rgsw[0] != 0 || rgsw[1] != 2 || !FIn(ccurdir = rgsw[2], 1, (cbSrc - size(rgsw)) / size(CURDIR)))
    {
        _Error(ertReadCursor);
        goto LFail;
    }

    cbSrc -= size(rgsw);
    {
        auto io = mm_registered_file_block(static_cast<MMRegisteredFile *>(input.file), sizeof(rgsw), cbSrc);
        io.handles = KauaiHandleServices();
        if (mm_block_read_handle(&io, 0, cbSrc, true, &hq) != MM_DATA_OK)
        {
            _Error(ertOom);
            goto LFail;
        }
    }
    files->release(files->context, input.file);
    input.file = nullptr;

    prgb = (byte *)PvLockHq(hq);
    pcurdir = (CURDIR *)prgb;
    if (pvNil == (pggcurf = GeneralGroup::PggNew(size(CursorOnFile), ccurdir)))
    {
        _Error(ertOom);
        goto LFail;
    }
    while (ccurdir-- > 0)
    {
        cbBits = pcurdir->dxp == 32 ? 256 : 128;
        if (pcurdir->dxp != pcurdir->dyp || pcurdir->dxp != 16 && pcurdir->dxp != 32 || pcurdir->bZero1 != 0 ||
            pcurdir->bZero2 != 0 || pcurdir->cb != size(CURH) + cbBits ||
            !FIn(pcurdir->bv -= size(rgsw), LwMul(rgsw[2], size(CURDIR)), cbSrc - pcurdir->cb + 1) ||
            CbRoundToLong(pcurdir->bv) != pcurdir->bv)
        {
            _Error(ertReadCursor);
            goto LFail;
        }
        curf.curt = curtMonochrome;
        curf.xp = (byte)pcurdir->xp;
        curf.yp = (byte)pcurdir->yp;
        curf.dxp = pcurdir->dxp;
        curf.dyp = pcurdir->dyp;

        pcurh = (CURH *)PvAddBv(prgb, pcurdir->bv);
        if (pcurh->cbCurh != size(CURH) - 2 * size(LegacyLong) || pcurh->dxp != pcurdir->dxp ||
            pcurh->dyp != 2 * pcurdir->dyp || pcurh->swOne1 != 1 || pcurh->swOne2 != 1 || pcurh->lwZero1 != 0 ||
            (pcurh->lwZero2 != 0 && pcurh->lwZero2 != pcurdir->cb - size(CURH)) || pcurh->lwZero3 != 0 ||
            pcurh->lwZero4 != 0 || pcurh->lwZero5 != 0 || pcurh->lwZero6 != 0)
        {
            _Error(ertReadCursor);
            goto LFail;
        }

        // The bits are stored in upside down DIB order!
        ReversePb(pcurh + 1, pcurdir->cb - size(CURH));
        SwapBytesRglw(pcurh + 1, (pcurdir->cb - size(CURH)) / size(int32_t));

        if (pcurdir->dxp == 16)
        {
            // need to consolidate the bits, because they are stored 4 bytes per
            // row (2 bytes wasted) instead of 2 bytes per row.
            LegacyLong csw = 32;
            short *pswSrc, *pswDst;

            pswSrc = pswDst = (short *)(pcurh + 1);
            while (csw-- != 0)
            {
                *pswDst++ = *pswSrc++;
                pswSrc++;
            }
        }

        if (!pggcurf->FInsert(pggcurf->IvMac(), (LegacyLong)curf.dxp * curf.dyp / 4, pcurh + 1, &curf))
        {
            _Error(ertOom);
            goto LFail;
        }
        pcurdir++;
    }

LFail:
    // success comes through here also
    if (input.file)
        files->release(files->context, input.file);
    if (hqNil != hq)
    {
        UnlockHq(hq);
        FreePhq(&hq);
    }

    if (!FError())
    {
        if (!_FWriteResource(fPack, pggcurf->CbOnFile(), {ctg, cno}, pggcurf,
            [](void *value, PDataBlock block) { return static_cast<PGeneralGroup>(value)->FWrite(block); }))
        {
            _Error(ertOom);
        }
    }
    ReleasePpo(&pggcurf);

    if (mm_chunky_input_next(&_input, &tok, MM_CHUNKY_READ_CLEAN) && ttEndChunk != tok.kind)
    {
        _Error(ertNeedEndChunk);
        _SkipPastTok(ttEndChunk);
    }
}

void Compiler::_ParseBodyCollection(bool pack, int kind, MMChunkRecordKey key, const MMChunkySource *source,
                                    MMPieceTable *payload)
{
    AssertThis(0);
    struct Target
    {
        MMArchiveWriter archive;
        MMArchivePayloadOptions options;
        MMChunkRecordKey key;
    } target{_pcfl->WriteOwnerIndex(), {pack ? PackChunkBlock : nullptr, nullptr, 0}, key};

    const auto allocator = Group::CollectionAllocator();
    MMChunkyCollectionHost host{};
    host.context = &target;
    host.allocator = &allocator;
#ifdef DEBUG
    host.trash_unused = 1;
#endif
    host.save = [](void *context, MMU32 bytes, MMChunkyCollectionWrite write, void *collection) -> int {
        auto out = static_cast<Target *>(context);
        return mm_archive_write_payload(&out->archive, out->key, bytes, &out->options, write, collection) == MM_CHUNK_OK;
    };
    mm_chunky_parse_collection(source, payload, &host, kind);
}

/***************************************************************************
    Parse a script from the source file.
***************************************************************************/
void Compiler::_ParseBodyScript(bool fPack, bool fInfix, ChunkTagOrType ctg, ChunkNumber cno)
{
    AssertThis(0);
    const MMScriptInput input{&_input, mm_chunky_input_script, MM_SCRIPT_KIDSPACE};
    const MMScriptCompileOptions options{ScriptCompiler::kswCurSccg, ScriptCompiler::kswBackSccg, fInfix, ttEndChunk,
        [](void *context, int reason) {
            auto compiler = static_cast<Compiler *>(context);
            const auto &lexer = *compiler->_input.base;
            String file;
            KauaiLexerSourceName(lexer, compiler->_stnSource, &file);
            ReportScriptCompileError(&file, mm_signed_word(lexer.line), lexer.column, compiler->_pmsnkError, reason);
        }, this};
    const auto writer = _pcfl->WriteOwnerIndex();
    switch (mm_script_compile_archive(&ScriptHost(), &input, &options, &writer, ctg, cno,
                                      fPack ? PackChunkBlock : nullptr, nullptr))
    {
    case MM_SCRIPT_ARCHIVE_COMPILE_FAILED: _Error(ertScript); break;
    case MM_SCRIPT_ARCHIVE_SAVE_FAILED: _Error(ertOom); break;
    }
}

bool Compiler::_FWriteSubfile(PChunkyFile parent, bool fPack, ChunkTagOrType ctg, ChunkNumber cno)
{
    return mm_chunk_reader_write_subfile(_pcfl->ReadOwner(), parent->ReadOwner(), {ctg, cno},
                                         fPack ? PackChunkBlock : nullptr, nullptr) == MM_CHUNK_OK;
}

bool Compiler::_FFinishChunkData(bool pack, bool prepacked, MMChunkRecordKey key, MMPieceTable *payload)
{
    const auto archive = _pcfl->WriteOwnerIndex();
    const MMArchivePayloadOptions options{pack ? PackChunkBlock : nullptr, nullptr,
                                          prepacked ? static_cast<MMU32>(MM_CHUNK_PACKED) : 0};
    return mm_archive_write_block(&archive, key, payload->length, &options, nullptr,
        [](void *context, MMOwnedBlock *block) -> int {
            return mm_piece_table_write(static_cast<MMPieceTable *>(context), 0, block, KauaiCopyAllocator()) ==
                   MM_DATA_OK;
        }, payload) == MM_CHUNK_OK;
}

void Compiler::_ParseSpecialBody(int kind, bool pack, MMChunkRecordKey key, const MMChunkySource *source, MMPieceTable *payload)
{
    switch (kind)
    {
    case ttMeta: _ParseBodyMeta(pack, key.ctg, key.cno); break;
    case ttBitmap:
    case ttMask: _ParseBodyBitmap(pack, kind == ttMask, key.ctg, key.cno); break;
    case ttPalette: _ParseBodyPalette(pack, key.ctg, key.cno); break;
    case ttMidi: _ParseBodyMidi(pack, key.ctg, key.cno); break;
    case ttCursor: _ParseBodyCursor(pack, key.ctg, key.cno); break;
    case ttAl:
    case ttGl:
    case ttAg:
    case ttGg:
    case ttAst:
    case ttGst: _ParseBodyCollection(pack, kind, key, source, payload); break;
    case ttScript:
    case ttScriptP: _ParseBodyScript(pack, kind == ttScript, key.ctg, key.cno); break;
    default: Bug("bad special chunk body"); break;
    }
}

void Compiler::_Assemble(void)
{
    const auto source = _ChunkySource();
    const auto allocator = Group::CollectionAllocator();
    static const MMPieceBlockFiles files = {
        KauaiWorkingFileServices(), KauaiCopyAllocator(), [] { Warn("read failed in fetch"); }};
    MMChunkyAssemblyHost host{};
    host.context = this;
    host.allocator = &allocator;
    host.payload_files = &files;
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
    host.exists = [](void *context, MMChunkRecordKey key) -> int {
        return static_cast<Compiler *>(context)->_pcfl->FFind(key.ctg, key.cno);
    };
    host.create = [](void *context, MMChunkRecordKey key) -> int {
        return static_cast<Compiler *>(context)->_pcfl->FPutPv(pvNil, 0, key.ctg, key.cno);
    };
    host.set_name = [](void *context, MMChunkRecordKey key, const MMLexText *text) -> int {
        auto compiler = static_cast<Compiler *>(context);
        achar chars[MM_LEX_TEXT_CAPACITY];
        std::memcpy(chars, &text->units, text->length * sizeof(achar));
        String name;
        name.SetRgch(chars, text->length);
        return compiler->_pcfl->FSetName(key.ctg, key.cno, &name);
    };
    host.reaches = [](void *context, MMChunkRecordKey child, MMChunkRecordKey parent) -> int {
        return static_cast<Compiler *>(context)->_pcfl->TIsDescendent(child.ctg, child.cno, parent.ctg, parent.cno) != tNo;
    };
    host.adopt = [](void *context, MMChunkRecordKey parent, MMChunkRecordKey child, MMU32 slot) -> int {
        return static_cast<Compiler *>(context)->_pcfl->FAdoptChild(parent.ctg, parent.cno, child.ctg, child.cno, slot, fTrue);
    };
    host.set_loner = [](void *context, MMChunkRecordKey key) {
        static_cast<Compiler *>(context)->_pcfl->SetLoner(key.ctg, key.cno, fTrue);
    };
    host.pack_format = [](void *, MMI32 format) -> int {
        if (!vpcodmUtil->FCanDo(format, fTrue))
            return 0;
        vpcodmUtil->SetCfmtDefault(format);
        return 1;
    };
    host.finish_data = [](void *context, MMChunkRecordKey key, int pack, int prepacked, MMPieceTable *payload) -> int {
        return static_cast<Compiler *>(context)->_FFinishChunkData(pack != 0, prepacked != 0, key, payload);
    };
    host.special_body = [](void *context, MMChunkRecordKey key, int kind, int pack,
                           const MMChunkySource *source, MMPieceTable *payload) {
        static_cast<Compiler *>(context)->_ParseSpecialBody(kind, pack != 0, key, source, payload);
    };
    host.finish_archive = [](void *context) -> int {
        return static_cast<Compiler *>(context)->_pcfl->FSave(kctgChkCmp, pvNil);
    };
    host.create_subfile = [](void *) -> void * {
        return ChunkyFile::PcflCreateTemp();
    };
    host.activate = [](void *context, void *file) {
        static_cast<Compiler *>(context)->_pcfl = static_cast<PChunkyFile>(file);
    };
    host.release = [](void *, void *file) {
        static_cast<PChunkyFile>(file)->Release();
    };
    host.finish_subfile = [](void *context, void *parent, MMChunkRecordKey key, int pack) -> int {
        return static_cast<Compiler *>(context)->_FWriteSubfile(static_cast<PChunkyFile>(parent), pack != 0, key.ctg, key.cno);
    };
    mm_chunky_assemble(&source, &host, _pcfl);
}

/***************************************************************************
    Compile the given file.
***************************************************************************/
PChunkyFile Compiler::PcflCompile(PFilename pfniSrc, PFilename pfniDst, PMSNK pmsnk)
{
    AssertThis(0);
    AssertPo(pfniSrc, ffniFile);
    AssertPo(pfniDst, ffniFile);
    AssertPo(pmsnk, 0);
    MMChunkyFileInput input{};
    input.view.files = KauaiWorkingFileServices();

    if (!OpenCompilerInput(*pfniSrc, input.view.files, input.view.extent))
    {
        pmsnk->ReportLine(PszLit("opening source file failed"));
        return pvNil;
    }

    _fileSource = &input.view;
    const int translated = KauaiTranslateFileText(&input.view.extent, input.view.files, oskNil);
    if (translated == MM_DATA_WRONG_SIZE)
        Bug("why did CchTranslateRgb fail?");

    PChunkyFile archive = pvNil;
    MMReadStream stream;
    if (translated == MM_DATA_OK && mm_chunky_file_stream(&input, &stream) == MM_DATA_OK)
    {
        String name;
        pfniSrc->GetStnPath(&name);
        archive = _CompileSource(stream, name, pfniDst, pmsnk);
    }
    mm_chunky_file_dispose(&input);
    _fileSource = nullptr;
    return archive;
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
    auto archive = _CompileSource(stream, *pstnFile, pfniDst, pmsnk);
    ReleasePpo(&_editorSource);
    return archive;
}

PChunkyFile Compiler::_CompileSource(const MMReadStream &stream, String &name, PFilename pfniDst, PMSNK pmsnk)
{
    MMLexer lexer;
    if (!mm_lexer_init(&lexer, &stream, sizeof(achar), fTrue) ||
        !mm_chunky_input_init(&_input, &lexer, KauaiCopyAllocator()))
    {
        pmsnk->ReportLine(PszLit("Memory failure"));
        return pvNil;
    }

    if (pvNil == (_pcfl = ChunkyFile::PcflCreate(pfniDst, fcflWriteEnable)))
    {
        pmsnk->ReportLine(PszLit("Couldn't create destination file"));
        mm_chunky_input_dispose(&_input);
        return pvNil;
    }

    _stnSource = name;
    _pmsnkError = pmsnk;
    _input.format = {smStz, size(LegacyLong), kboCur, koskCur};
    _input.codes = {MacWin(kboCur, kboOther), MacWin(kboOther, kboCur), koskMac, koskWin};
    _input.context = this;
    _input.report = [](void *context, int error) { static_cast<Compiler *>(context)->_Error(error); };

    _Assemble();

    if (FError())
    {
        ReleasePpo(&_pcfl);
        pfniDst->FDelete();
    }
    mm_chunky_input_dispose(&_input);

    auto archive = _pcfl;
    _pcfl = pvNil;
    _pmsnkError = pvNil;
    return archive;
}

/***************************************************************************
    Reads a path and builds an Filename.
***************************************************************************/
bool Compiler::_FGetPath(Filename *pfni)
{
    AssertThis(0);
    AssertPo(pfni, 0);
    MMLexText text;
    if (!mm_lexer_path(_input.base, &text) || _input.base->read_failed)
        return fFalse;
    String stn;
    KauaiCopyLexText(text, &stn);

#ifdef WIN
    static achar _szInclude[1024];
    ZString szT;

    if (_szInclude[0] == 0)
    {
        GetEnvironmentVariable(PszLit("include"), _szInclude, CvFromRgv(_szInclude) - 1);
    }

    if (0 != SearchPath(_szInclude, stn.Psz(), pvNil, kcchMaxSz, szT, pvNil))
        stn = szT;
    return pfni->FBuildFromPath(&stn);
#endif // WIN
#ifdef MAC
    return pfni->FBuild(0, 0, &stn, kftgText);
#endif // MAC
#if !defined(WIN) && !defined(MAC)
    // Authored chunky sources use Windows separators on every host. Resolve
    // them through the selected file backend, not a Windows-only lexer path.
    for (LegacyLong i = 0; i < stn.Cch(); ++i)
        if (stn.Prgch()[i] == '\\') stn.Prgch()[i] = KauaiFiles::Separator();
    return pfni->FBuildFromPath(&stn) && pfni->FResolveCase();
#endif
}

#ifdef DEBUG
void Decompiler::AssertValid(LegacyUlong grf)
{
    Decompiler_PAR::AssertValid(0);
    AssertPo(&_chse, 0);
}

void Decompiler::MarkMem(void)
{
    AssertValid(0);
    Decompiler_PAR::MarkMem();
    MarkMemObj(&_chse);
}
#endif // DEBUG

bool Decompiler::FDecompile(PChunkyFile pcflSrc, PMSNK pmsnk, PMSNK pmsnkError)
{
    AssertThis(0);
    AssertPo(pcflSrc, 0);
    _chse.Init(pmsnk, pmsnkError);
    _fError = !_chse.FDumpArchive(pcflSrc, nullptr, true);
    _chse.Uninit();
    return !_fError;
}

} // end of namespace Chunky
