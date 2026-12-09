/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************
    Author: ShonK
    Project: Kauai
    Reviewed:
    Copyright (c) Microsoft Corporation

    Header file for the chunky compiler and decompiler.

***************************************************************************/
#ifndef CHCM_H
#define CHCM_H
#include "mm/chunky_source.h"

namespace Chunky {

// Lookup table for keywords used by the SoftImage importer.
struct LexerKeywordEntry
{
    PZString pszKeyword;
    LegacyLong tt;
};

/***************************************************************************
    Base chunky compiler class
***************************************************************************/
typedef class Compiler *PCompiler;
#define Compiler_PAR BASE
#define kclsCompiler 'CHCM'
class Compiler : public Compiler_PAR
{
    RTCLASS_DEC
    ASSERT
    MARKMEM
    NOCOPY(Compiler)

  protected:
    PChunkyFile _pcfl;       // current sub file

    const MMBlockFileView *_fileSource = nullptr;
    PFileByteStream _editorSource = pvNil;
    String _stnSource;
    MMChunkyInput _input{};
    PMSNK _pmsnkError; // error message sink
    LegacyLong _cactError;   // how many errors we've encountered

  protected:
    using PHP = MMChunkyHeaderField;

    MMChunkySource _ChunkySource();
    PChunkyFile _CompileSource(const MMReadStream &, String &, PFilename, PMSNK);
    void _Error(LegacyLong ert, PZString pszMessage = pvNil);
    bool _FParseParenHeader(PHP *prgphp, LegacyLong cphpMax, LegacyLong *pcphp);
    bool _FGetPath(Filename *pfni);
    void _SkipPastTok(LegacyLong tt);

    void _Assemble(void);
    bool _FWriteSubfile(PChunkyFile parent, bool fPack, ChunkTagOrType ctg, ChunkNumber cno);
    bool _FFinishChunkData(bool pack, bool prepacked, MMChunkRecordKey, MMPieceTable *payload);
    void _ParseSpecialBody(int kind, bool pack, MMChunkRecordKey, const MMChunkySource *, MMPieceTable *payload);

    void _ParseBodyMeta(bool fPack, ChunkTagOrType ctg, ChunkNumber cno);
    void _ParseBodyBitmap(bool fPack, bool fMask, ChunkTagOrType ctg, ChunkNumber cno);
    void _ParseBodyPalette(bool fPack, ChunkTagOrType ctg, ChunkNumber cno);
    void _ParseBodyMidi(bool fPack, ChunkTagOrType ctg, ChunkNumber cno);
    void _ParseBodyCursor(bool fPack, ChunkTagOrType ctg, ChunkNumber cno);
    void _ParseBodyCollection(bool pack, int kind, MMChunkRecordKey, const MMChunkySource *, MMPieceTable *payload);
    void _ParseBodyScript(bool fPack, bool fInfix, ChunkTagOrType ctg, ChunkNumber cno);

    bool _FWriteResource(bool pack, MMU32 bytes, MMChunkRecordKey, void *resource, bool (*write)(void *, PDataBlock));

  public:
    Compiler(void);
    ~Compiler(void);

    bool FError(void)
    {
        return _cactError > 0;
    }

    PChunkyFile PcflCompile(PFilename pfniSrc, PFilename pfniDst, PMSNK pmsnk);
    PChunkyFile PcflCompile(PFileByteStream pbsfSrc, PString pstnFile, PFilename pfniDst, PMSNK pmsnk);
};

/***************************************************************************
    Chunky decompiler class.
***************************************************************************/
typedef class Decompiler *PDecompiler;
#define Decompiler_PAR BASE
#define kclsDecompiler 'CHDC'
class Decompiler : public Decompiler_PAR
{
    RTCLASS_DEC
    ASSERT
    MARKMEM
    NOCOPY(Decompiler)

  protected:
    bool _fError = false;
    SourceEmitter _chse;

  public:
    bool FError(void) const { return _fError; }

    bool FDecompile(PChunkyFile pcflSrc, PMSNK pmsnk, PMSNK pmsnkError);
};

} // end of namespace Chunky
#endif // CHCM_H
