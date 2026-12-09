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

struct MMChunkyCompileWorkspace;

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
    PFileByteStream _editorSource = pvNil;
    String _stnSource;
    MMChunkyCompileWorkspace *_compile = nullptr;
    bool _ownedArchive = false;
    PMSNK _pmsnkError; // error message sink
    LegacyLong _cactError;   // how many errors we've encountered

  protected:
    void *_CompileSource(const MMReadStream *, PFilename source, String &, PFilename destination, PMSNK,
                         bool ownedArchive);
    void *_CompileFile(PFilename source, PFilename destination, PMSNK, bool ownedArchive);
    void _Error(LegacyLong ert, PZString pszMessage = pvNil);

  public:
    Compiler(void);

    bool FError(void)
    {
        return _cactError > 0;
    }

    PChunkyFile PcflCompile(PFilename pfniSrc, PFilename pfniDst, PMSNK pmsnk);
    PChunkyFile PcflCompile(PFileByteStream pbsfSrc, PString pstnFile, PFilename pfniDst, PMSNK pmsnk);
    bool FCompileFile(PFilename pfniSrc, PFilename pfniDst, PMSNK pmsnk);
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
